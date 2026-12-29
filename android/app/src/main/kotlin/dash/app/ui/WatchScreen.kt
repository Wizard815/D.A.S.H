package dash.app.ui

import android.Manifest
import android.app.Activity
import android.bluetooth.BluetoothDevice
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.companion.AssociationRequest
import android.companion.BluetoothLeDeviceFilter
import android.companion.CompanionDeviceManager
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.IntentSender
import android.os.Build
import android.os.ParcelUuid
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.IntentSenderRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dash.app.ble.BlePermissions
import dash.app.watch.WatchLink
import dash.app.watch.WatchNotificationService
import dash.app.watch.WatchPrefs
import dash.core.WatchMod

/** Pair the watch, choose its face, and turn calls and messages on. */
@Composable
fun WatchScreen(padding: PaddingValues, back: () -> Unit) {
    val ctx = LocalContext.current
    val prefs = remember { WatchPrefs(ctx) }
    val link by WatchLink.state.collectAsStateWithLifecycle()
    val battery by WatchLink.battery.collectAsStateWithLifecycle()
    var paired by remember { mutableStateOf(prefs.address != null) }
    var face by remember { mutableStateOf(prefs.face) }
    var messages by remember { mutableStateOf(prefs.messages) }
    var note by remember { mutableStateOf("") }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.StartIntentSenderForResult()) { result ->
        val address = if (result.resultCode == Activity.RESULT_OK) pickedAddress(result.data) else null
        if (address == null) {
            note = "No watch picked"
        } else {
            WatchLink.adopt(ctx, address)
            paired = true
            note = ""
        }
    }
    val pick = {
        note = "Looking for the watch..."
        associate(ctx, { picker.launch(IntentSenderRequest.Builder(it).build()) }) { note = it }
    }
    val askBle = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { got ->
        if (got.values.all { it }) { pick() } else { note = "Bluetooth permission is needed to find the watch" }
    }
    val askContacts = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok ->
        note = if (ok) "Caller names are on" else "Without contacts the watch may show only the number"
    }
    val send = { f: WatchMod.Face ->
        face = f
        prefs.face = f
        WatchLink.send(WatchMod.face(f))
    }

    Screen("Watch", padding) {
        item {
            InfoCard("Connection") {
                Text(link.words + (battery?.let { ", battery $it%" } ?: ""))
                StatusText(note)
                if (!paired) {
                    Button(
                        onClick = { if (BlePermissions.granted(ctx)) pick() else askBle.launch(BlePermissions.needed) },
                        modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
                    ) { Text("Add my watch") }
                } else {
                    if (!link.connected) {
                        Button(onClick = { WatchLink.start(ctx) }, modifier = Modifier.heightIn(min = 48.dp)) { Text("Connect") }
                    }
                    OutlinedButton(
                        onClick = { WatchLink.forget(ctx); paired = false },
                        modifier = Modifier.heightIn(min = 48.dp),
                    ) { Text("Forget this watch") }
                }
            }
        }
        item {
            InfoCard("Face") {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    WatchMod.Style.entries.forEach { s ->
                        FilterChip(
                            selected = face.style == s,
                            onClick = { send(face.copy(style = s)) },
                            label = { Text(s.word.replaceFirstChar { it.uppercase() }) },
                        )
                    }
                }
                Toggle("Show seconds", face.seconds) { send(face.copy(seconds = it)) }
                Toggle("Show the drawing", face.art) { send(face.copy(art = it)) }
                if (!link.connected) Text("The watch must be connected for a change to reach it.")
                else OutlinedButton(onClick = { send(face) }, modifier = Modifier.heightIn(min = 48.dp)) { Text("Send again") }
            }
        }
        item {
            InfoCard("Calls") {
                Text("The watch shows who is calling, and can answer, decline or switch to speaker. The sound stays on the phone.")
                OutlinedButton(
                    onClick = { askContacts.launch(Manifest.permission.READ_CONTACTS) },
                    modifier = Modifier.heightIn(min = 48.dp),
                ) { Text("Show caller names") }
            }
        }
        item {
            InfoCard("Messages") {
                Toggle("Show messages on the watch", messages) {
                    messages = it
                    prefs.messages = it
                }
                if (messages && !listening(ctx)) Text("Android also needs notification access for DASH.")
                OutlinedButton(
                    onClick = { ctx.startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) },
                    modifier = Modifier.heightIn(min = 48.dp),
                ) { Text("Open notification access") }
            }
        }
        item {
            OutlinedButton(onClick = back, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) { Text("Back") }
        }
    }
}

@Composable
private fun Toggle(label: String, on: Boolean, change: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(label, modifier = Modifier.weight(1f))
        Switch(checked = on, onCheckedChange = change)
    }
}

private fun listening(ctx: Context): Boolean {
    val me = ComponentName(ctx, WatchNotificationService::class.java).flattenToString()
    return Settings.Secure.getString(ctx.contentResolver, "enabled_notification_listeners")?.split(':')?.contains(me) == true
}

/**
 * Android's own pairing window. Adding the watch as a "watch" companion is what
 * lets DASH see and answer calls.
 */
private fun associate(ctx: Context, open: (IntentSender) -> Unit, say: (String) -> Unit) {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
    val manager = ctx.getSystemService(Context.COMPANION_DEVICE_SERVICE) as CompanionDeviceManager
    val filter = BluetoothLeDeviceFilter.Builder()
        .setScanFilter(ScanFilter.Builder().setServiceUuid(ParcelUuid(WatchLink.serviceUuid)).build())
        .build()
    val request = AssociationRequest.Builder().addDeviceFilter(filter).apply {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) setDeviceProfile(AssociationRequest.DEVICE_PROFILE_WATCH)
    }.build()
    val callback = object : CompanionDeviceManager.Callback() {
        // Android 13 renamed this call; open the window once, whichever comes.
        private var opened = false
        private fun once(window: IntentSender) {
            if (!opened) open(window)
            opened = true
        }

        override fun onAssociationPending(intentSender: IntentSender) = once(intentSender)

        @Deprecated("Android 12 and older")
        override fun onDeviceFound(intentSender: IntentSender) = once(intentSender)

        override fun onFailure(error: CharSequence?) = say("Couldn't find the watch. Is it on and nearby?")
    }
    runCatching { manager.associate(request, callback, null) }.onFailure { say("This phone can't add a watch: ${it.message}") }
}

private fun pickedAddress(data: Intent?): String? {
    @Suppress("DEPRECATION")
    return when (val picked = data?.getParcelableExtra<android.os.Parcelable>(CompanionDeviceManager.EXTRA_DEVICE)) {
        is ScanResult -> picked.device.address
        is BluetoothDevice -> picked.address
        else -> null
    }
}
