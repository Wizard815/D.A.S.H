package dash.app.watch

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.os.Handler
import android.os.Looper
import dash.app.ble.BleIds
import dash.app.ble.LinkState
import dash.app.ble.bleProblem
import dash.app.ble.enableNotify
import dash.app.ble.writeValue
import dash.core.Frame
import dash.core.WatchMod
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.TimeZone
import java.util.UUID

/** What this phone remembers about its watch. Nothing here is secret: the bond key stays with Android. */
class WatchPrefs(ctx: Context) {
    private val p = ctx.applicationContext.getSharedPreferences("watch", Context.MODE_PRIVATE)

    var address: String?
        get() = p.getString("address", null)
        set(v) = p.edit().putString("address", v).apply()

    var face: WatchMod.Face
        get() = WatchMod.Face(
            WatchMod.Style.entries.firstOrNull { it.word == p.getString("style", null) } ?: WatchMod.Style.DARK,
            p.getBoolean("seconds", true), p.getBoolean("art", true))
        set(f) = p.edit().putString("style", f.style.word).putBoolean("seconds", f.seconds).putBoolean("art", f.art).apply()

    /** Off until switched on: message text is private. */
    var messages: Boolean
        get() = p.getBoolean("messages", false)
        set(v) = p.edit().putBoolean("messages", v).apply()
}

/**
 * The one connection to the watch. It lives in the app's process, which Android
 * keeps running while the notification or call service is bound, so calls and
 * messages get through with the app closed. Android reconnects by itself.
 */
@SuppressLint("MissingPermission") // connect() checks bleProblem() first
object WatchLink {
    private val SERVICE = UUID.fromString("6a7c0201-4a1e-4d4b-9a54-44415348aa02")
    private val TO_WATCH = UUID.fromString("6a7c0202-4a1e-4d4b-9a54-44415348aa02")
    private val FROM_WATCH = UUID.fromString("6a7c0203-4a1e-4d4b-9a54-44415348aa02")
    val serviceUuid: UUID get() = SERVICE

    private val main = Handler(Looper.getMainLooper())
    private val _state = MutableStateFlow(LinkState(false, "No watch yet"))
    val state: StateFlow<LinkState> = _state.asStateFlow()
    private val _battery = MutableStateFlow<Int?>(null)
    val battery: StateFlow<Int?> = _battery.asStateFlow()

    /** Taps on the watch's call screen. Set by the call service while a call is on. */
    var onCall: ((WatchMod.CallDo) -> Unit)? = null

    /** Sent again after a reconnect, so a call that is ringing still shows. */
    var ringing: String? = null

    private var app: Context? = null
    private var gatt: BluetoothGatt? = null
    private var ready = false
    private var writing = false
    private val outbox = ArrayDeque<String>()
    private var bondReceiver: BroadcastReceiver? = null

    /** Connect to the remembered watch, if there is one. Safe to call often. */
    fun start(ctx: Context) {
        val c = ctx.applicationContext
        main.post {
            app = c
            val address = WatchPrefs(c).address ?: return@post
            if (gatt != null) return@post
            bleProblem(c)?.let { _state.value = LinkState(false, it); return@post }
            val adapter = (c.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
            val device = runCatching { adapter.getRemoteDevice(address) }.getOrNull() ?: return@post
            if (device.bondState == BluetoothDevice.BOND_BONDED) connect(c, device) else bond(c, device)
        }
    }

    /** A watch picked in the phone's pairing window. */
    fun adopt(ctx: Context, address: String) {
        forget(ctx)
        WatchPrefs(ctx).address = address
        start(ctx)
    }

    fun forget(ctx: Context) {
        val c = ctx.applicationContext
        main.post {
            unregisterBond(c)
            drop()
            _state.value = LinkState(false, "No watch yet")
        }
        WatchPrefs(c).address = null
    }

    /** One frame, if the watch is connected. Old news is not worth keeping for later. */
    fun send(frame: String) {
        main.post {
            if (!ready) return@post
            if (outbox.size >= 8) outbox.removeFirst()
            outbox.addLast(frame)
            if (!writing) writeNext()
        }
    }

    private fun writeNext() {
        val g = gatt
        val ch = g?.getService(SERVICE)?.getCharacteristic(TO_WATCH)
        val next = outbox.removeFirstOrNull()
        writing = g != null && ch != null && next != null && g.writeValue(ch, next.toByteArray(Charsets.UTF_8))
    }

    private fun drop() {
        ready = false
        writing = false
        outbox.clear()
        gatt?.close()
        gatt = null
        _battery.value = null
    }

    private fun connect(c: Context, device: BluetoothDevice) {
        _state.value = LinkState(false, "Waiting for the watch...")
        // autoConnect: Android connects whenever the watch comes into range.
        gatt = device.connectGatt(c, true, callback, BluetoothDevice.TRANSPORT_LE)
    }

    private fun bond(c: Context, device: BluetoothDevice) {
        _state.value = LinkState(false, "Pairing: type the 6-digit code the watch shows")
        unregisterBond(c)
        val receiver = object : BroadcastReceiver() {
            override fun onReceive(context: Context, intent: Intent) {
                @Suppress("DEPRECATION")
                val d: BluetoothDevice? = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE)
                if (d?.address != device.address) return
                when (intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.ERROR)) {
                    BluetoothDevice.BOND_BONDED -> { unregisterBond(c); if (gatt == null) connect(c, device) }
                    BluetoothDevice.BOND_NONE -> {
                        unregisterBond(c)
                        _state.value = LinkState(false, "Pairing failed. Tap Connect to try again")
                    }
                }
            }
        }
        bondReceiver = receiver
        val filter = IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) c.registerReceiver(receiver, filter, Context.RECEIVER_EXPORTED)
        else c.registerReceiver(receiver, filter)
        if (!device.createBond()) {
            unregisterBond(c)
            connect(c, device)
        }
    }

    private fun unregisterBond(c: Context) {
        bondReceiver?.let { runCatching { c.unregisterReceiver(it) } }
        bondReceiver = null
    }

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            main.post {
                if (g !== gatt) return@post
                if (newState == BluetoothProfile.STATE_CONNECTED) {
                    if (!g.requestMtu(BleIds.MTU)) g.discoverServices()
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                    drop()
                    _state.value = LinkState(false, "Watch out of reach")
                    main.postDelayed({ app?.let { start(it) } }, 5_000)
                }
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            g.discoverServices()
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            val ch = g.getService(SERVICE)?.getCharacteristic(FROM_WATCH)
            if (ch == null || !g.enableNotify(ch)) {
                _state.value = LinkState(false, "The watch didn't answer. Turn its Bluetooth off and on, then tap Connect")
            }
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
            main.post {
                if (g !== gatt) return@post
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    _state.value = LinkState(false, "The watch refused ($status). Forget it and pair again")
                    return@post
                }
                ready = true
                _state.value = LinkState(true, "Connected")
                sendTime()
                ringing?.let { send(it) }
            }
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, ch: BluetoothGattCharacteristic, status: Int) {
            main.post { if (g === gatt) writeNext() }
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, ch: BluetoothGattCharacteristic, value: ByteArray) = receive(value)

        @Deprecated("Android 12 and older")
        override fun onCharacteristicChanged(g: BluetoothGatt, ch: BluetoothGattCharacteristic) {
            @Suppress("DEPRECATION")
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) receive(ch.value ?: return)
        }
    }

    private fun receive(value: ByteArray) {
        val frame = Frame.parse(value.toString(Charsets.UTF_8)) ?: return
        main.post {
            WatchMod.battery(frame)?.let { _battery.value = it }
            WatchMod.callDo(frame)?.let { onCall?.invoke(it) }
        }
    }

    fun sendTime() {
        val now = System.currentTimeMillis()
        send(WatchMod.time(now / 1000, TimeZone.getDefault().getOffset(now) / 60_000))
    }
}
