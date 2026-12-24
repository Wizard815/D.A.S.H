package dash.app

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import dash.app.ble.AtlasBle
import dash.app.brain.BrainService
import dash.app.brain.BrainSetup
import dash.app.brain.PhoneMic
import dash.app.brain.TermuxBrain
import dash.core.BrainMod
import dash.core.PhoneWhisper
import dash.app.ble.LinkState
import dash.app.ble.ReportsBle
import dash.core.ApiResult
import dash.core.AskFrom
import dash.core.BrainMsg
import dash.core.Atlas
import dash.core.AtlasOwner
import dash.core.FOB_EXP_AHEAD_S
import dash.core.FallbackAtlas
import dash.core.FallbackTitan
import dash.core.FobCommand
import dash.core.FobStatus
import dash.core.Gateway
import dash.core.Glance
import dash.core.Lights
import dash.core.Nonce
import dash.core.RemoteStart
import dash.core.ReportStore
import dash.core.TitanBoard
import dash.core.TitanHttp
import dash.core.Truckd
import dash.core.UrlConnectionHttp
import dash.core.Via
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** A fetched thing, its words when it failed, and whether a fetch is running. */
data class Fetched<T>(val value: T? = null, val error: String = "", val busy: Boolean = false, val via: String = "")

/** FAITH's /api/health, in words. */
data class FaithState(val up: Boolean? = null, val words: String = "Not checked yet")

class DashModel(app: Application) : AndroidViewModel(app) {
    private val store = SettingsStore(app)
    private val http = UrlConnectionHttp()

    private val _settings = MutableStateFlow(store.load())
    val settings: StateFlow<Settings> = _settings.asStateFlow()

    /** What's typed on the Settings tab and not saved yet. Kept here, not in the screen,
     *  so switching tabs doesn't throw it away. Saving (or a new load) replaces it. */
    private val _draft = MutableStateFlow(_settings.value)
    val draft: StateFlow<Settings> = _draft.asStateFlow()
    fun edit(s: Settings) { _draft.value = s }

    val reports: ReportStore = Shared.reports
    private val reportsBle = ReportsBle(app) { onBleFrame(it) }
    val link: StateFlow<LinkState> = reportsBle.state

    private val _titan = MutableStateFlow(Fetched<Glance>())
    val titan: StateFlow<Fetched<Glance>> = _titan.asStateFlow()

    private val _fob = MutableStateFlow(Fetched<FobStatus>())
    val fob: StateFlow<Fetched<FobStatus>> = _fob.asStateFlow()

    /** The last fob or remote start result, in words. */
    private val _fobMsg = MutableStateFlow("")
    val fobMsg: StateFlow<String> = _fobMsg.asStateFlow()

    /** The last Level here result, in words. */
    private val _tiltMsg = MutableStateFlow("")
    val tiltMsg: StateFlow<String> = _tiltMsg.asStateFlow()

    private val _faith = MutableStateFlow(FaithState())
    val faith: StateFlow<FaithState> = _faith.asStateFlow()

    private val _gatewayWords = MutableStateFlow("")
    val gatewayWords: StateFlow<String> = _gatewayWords.asStateFlow()

    private var poller: Job? = null

    /** The offline brain's state, in words. */
    val brainStatus: StateFlow<String> = Shared.brainStatus.asStateFlow()

    /** "Ask the truck" on the Atlas screen: the conversation, newest last. */
    private val _brainChat = MutableStateFlow<List<BrainMsg>>(emptyList())
    val brainChat: StateFlow<List<BrainMsg>> = _brainChat.asStateFlow()
    private val _brainBusy = MutableStateFlow(false)
    val brainBusy: StateFlow<Boolean> = _brainBusy.asStateFlow()

    fun save(s: Settings) {
        store.save(s)
        _settings.value = store.load()
        _draft.value = _settings.value
        if (_settings.value.brainOn) BrainService.start(getApplication()) else BrainService.stop(getApplication())
        refreshAll()
    }

    private fun chain(): dash.core.BrainChain = BrainSetup.chain(
        _settings.value, UrlConnectionHttp(connectMs = 2500, readMs = 120_000), http, reports)

    /** Ask the truck brain from this screen: home, this phone, then the cloud if allowed. No truckd needed. */
    fun askTruck(question: String) {
        val q = question.trim()
        if (q.isEmpty() || _brainBusy.value) return
        val before = _brainChat.value
        _brainChat.value = before + BrainMsg("user", q)
        _brainBusy.value = true
        viewModelScope.launch {
            val r = withContext(Dispatchers.IO) { chain().ask(q, before, AskFrom.PHONE) }
            val by = r.kind?.let { " (${it.words})" } ?: ""
            _brainChat.value = (_brainChat.value + BrainMsg("assistant", r.answer.text + by)).takeLast(12)
            _brainBusy.value = false
        }
    }

    /** Hold to talk: records while held, then Whisper on this phone turns it into the question. */
    private val _voiceMsg = MutableStateFlow("")
    val voiceMsg: StateFlow<String> = _voiceMsg.asStateFlow()

    fun talkStart() {
        if (PhoneMic.listening || _brainBusy.value) return
        if (!PhoneMic.allowed(getApplication())) { _voiceMsg.value = "Allow the microphone first"; return }
        PhoneMic.listening = true
        _voiceMsg.value = "Listening... let go when you're done"
        viewModelScope.launch {
            val wav = PhoneMic.record()
            if (wav == null) { _voiceMsg.value = "Didn't hear anything. Hold the button while you speak"; return@launch }
            _voiceMsg.value = "Working out what you said..."
            when (val t = withContext(Dispatchers.IO) { PhoneWhisper(_settings.value.whisperUrl).transcribe(wav) }) {
                is ApiResult.Ok -> { _voiceMsg.value = ""; askTruck(t.value) }
                is ApiResult.Err -> _voiceMsg.value = t.words
            }
        }
    }

    fun talkEnd() { PhoneMic.listening = false }

    /** Frames from DASH: reports, and Brain mod questions it asks this phone directly (docs/mods/brain.md). */
    private fun onBleFrame(text: String) {
        reports.accept(text, Via.BLE)
        val ask = dash.core.Frame.parse(text)?.let { BrainMod.ask(it) } ?: return
        viewModelScope.launch {
            val r = withContext(Dispatchers.IO) { chain().ask(ask.q, emptyList(), ask.from) }
            reportsBle.send(BrainMod.answerFrames(ask.id, r.answer))
        }
    }

    /** Start or stop the model in Termux by hand. Null when sent, else what's missing. */
    fun termux(arg: String): String? = TermuxBrain.run(getApplication(), _settings.value.termuxScript, arg)

    /** Bluetooth reports from DASH. Call after the permission is given. */
    fun startBluetooth() = reportsBle.start()

    fun stopBluetooth() = reportsBle.stop()

    /** While the app is in front: T.I.T.A.N every minute, gateway reports every 30 s when DASH isn't connected. */
    fun resume() {
        if (poller?.isActive == true) return
        poller = viewModelScope.launch {
            var tick = 0
            while (isActive) {
                if (tick % 2 == 0) {
                    refreshTitan()
                    checkFaith()
                }
                if (!link.value.connected) pullGateway()
                tick++
                delay(30_000)
            }
        }
    }

    fun pause() {
        poller?.cancel()
        poller = null
        stopCam()
    }

    fun refreshAll() {
        viewModelScope.launch {
            refreshTitan()
            refreshFob()
            checkFaith()
            if (!link.value.connected) pullGateway()
        }
    }

    private fun gateway(): Gateway? {
        val s = _settings.value
        if (s.gatewayUrl.isBlank() || s.gatewayToken.isBlank()) return null
        return runCatching { Gateway(s.gatewayUrl, s.gatewayToken, http) }.getOrNull()
    }

    private fun atlas(): AtlasOwner {
        val s = _settings.value
        val local = if (s.truckdHost.isNotBlank() && s.ownerToken.isNotBlank()) Truckd(s.truckdHost, s.ownerToken, http) else null
        return FallbackAtlas(local, gateway())
    }

    private fun titanBoard(): TitanBoard {
        val s = _settings.value
        val local = if (s.titanUrl.isNotBlank() && s.titanToken.isNotBlank()) TitanHttp(s.titanUrl, s.titanToken, http) else null
        return FallbackTitan(local, gateway())
    }

    suspend fun refreshTitan() {
        _titan.value = _titan.value.copy(busy = true)
        val r = withContext(Dispatchers.IO) { titanBoard().glance() }
        _titan.value = when (r) {
            is ApiResult.Ok -> Fetched(r.value, via = r.path.words).also { DashWidgets.save(getApplication(), "home", DashWidgets.Snap(r.value.summary, r.value.down > 0, System.currentTimeMillis())) }
            is ApiResult.Err -> _titan.value.copy(error = r.words, busy = false)
        }
    }

    fun refreshTitanNow() {
        viewModelScope.launch { refreshTitan() }
    }

    suspend fun refreshFob() {
        _fob.value = _fob.value.copy(busy = true)
        val r = withContext(Dispatchers.IO) { atlas().fobStatus() }
        _fob.value = when (r) {
            is ApiResult.Ok -> Fetched(r.value, via = r.path.words)
            is ApiResult.Err -> _fob.value.copy(error = r.words, busy = false)
        }
    }

    fun refreshFobNow() {
        viewModelScope.launch { refreshFob() }
    }

    /** Lock, unlock or start over truckd's HTTP API (or the gateway). Start is confirmed in the UI first. */
    fun fobCommand(cmd: FobCommand) {
        viewModelScope.launch {
            val now = System.currentTimeMillis() / 1000
            if (now < 1_700_000_000L) {
                _fobMsg.value = "The phone's clock looks wrong. Set the date and time first"
                return@launch
            }
            _fobMsg.value = "Sending ${cmd.words}..."
            val r = withContext(Dispatchers.IO) { atlas().fobCommand(cmd, Nonce.make(), now + FOB_EXP_AHEAD_S) }
            _fobMsg.value = when (r) {
                is ApiResult.Ok -> r.value
                is ApiResult.Err -> r.words
            }
            delay(12_000) // the fob module answers within about 10 s
            refreshFob()
        }
    }

    /** Level here: zero the tilt sensor while parked on flat ground. Confirmed in the UI first. */
    fun levelTilt() {
        viewModelScope.launch {
            _tiltMsg.value = "Levelling..."
            val r = withContext(Dispatchers.IO) { atlas().levelTilt() }
            _tiltMsg.value = when (r) {
                is ApiResult.Ok -> r.value
                is ApiResult.Err -> r.words
            }
        }
    }

    /** truckd's answer to the last light change, with when it came (phone ms). */
    private val _lightsReply = MutableStateFlow<Pair<Long, Lights>?>(null)
    val lightsReply: StateFlow<Pair<Long, Lights>?> = _lightsReply.asStateFlow()
    private val _lightsMsg = MutableStateFlow("")
    val lightsMsg: StateFlow<String> = _lightsMsg.asStateFlow()

    /** Lights: truckd keeps the rules (speed lock, parked timer) and says why it refused. */
    fun setLight(ch: Int, on: Boolean, level: Int?) {
        viewModelScope.launch {
            _lightsMsg.value = "Sending..."
            when (val r = withContext(Dispatchers.IO) { atlas().setLight(ch, on, level) }) {
                is ApiResult.Ok -> {
                    _lightsReply.value = System.currentTimeMillis() to r.value
                    _lightsMsg.value = ""
                }
                is ApiResult.Err -> _lightsMsg.value = r.words
            }
        }
    }

    private val _cam = MutableStateFlow(Fetched<ByteArray>())
    val cam: StateFlow<Fetched<ByteArray>> = _cam.asStateFlow()
    private var camJob: Job? = null

    /** Fetches snapshots of one trail cam over and over until [stopCam]. */
    fun watchCam(id: String) {
        camJob?.cancel()
        _cam.value = Fetched(busy = true)
        camJob = viewModelScope.launch {
            while (isActive) {
                val r = withContext(Dispatchers.IO) { atlas().camSnapshot(id, 640) }
                _cam.value = when (r) {
                    is ApiResult.Ok -> Fetched(r.value, via = r.path.words)
                    is ApiResult.Err -> _cam.value.copy(error = r.words, busy = false)
                }
                // A few a second near the truck; slower through the gateway or after an error.
                delay(if (r is ApiResult.Ok && r.path == dash.core.Path.LOCAL) 300 else 2000)
            }
        }
    }

    fun stopCam() {
        camJob?.cancel()
        camJob = null
    }

    private val _emergMsg = MutableStateFlow("")
    val emergMsg: StateFlow<String> = _emergMsg.asStateFlow()

    /**
     * Emergency mode over Bluetooth, straight to the bridge, for when the Pi is
     * already off on a flat reserve: it then wakes Atlas briefly every 30 min
     * down to 3 %. Signed with the start key like a remote start.
     */
    fun bluetoothEmergency() {
        val key = _settings.value.startKey
        if (!RemoteStart.keyValid(key)) {
            _emergMsg.value = "Set the 64-character start key in Settings first"
            return
        }
        viewModelScope.launch {
            val req = RemoteStart.request(key, System.currentTimeMillis() / 1000, what = RemoteStart.EMERGENCY)
            val answer = AtlasBle(getApplication()).start(req) { _emergMsg.value = it }
            _emergMsg.value = "Bridge: $answer"
        }
    }

    /** Remote start over Bluetooth to the Atlas bridge, for when there's no Wi-Fi. */
    fun bluetoothStart() {
        val key = _settings.value.startKey
        if (!RemoteStart.keyValid(key)) {
            _fobMsg.value = "Set the 64-character start key in Settings first"
            return
        }
        viewModelScope.launch {
            val req = RemoteStart.request(key, System.currentTimeMillis() / 1000)
            val answer = AtlasBle(getApplication()).start(req) { _fobMsg.value = it }
            _fobMsg.value = "Bridge: $answer"
        }
    }

    private suspend fun pullGateway() {
        val g = gateway() ?: run {
            _gatewayWords.value = if (_settings.value.gatewayUrl.isNotBlank() && !_settings.value.gatewayUrl.startsWith("https://"))
                "The gateway address must start with https://" else ""
            return
        }
        val since = reports.state.value.heardAtMs.values.maxOrNull()?.let { it / 1000 }
        when (val r = withContext(Dispatchers.IO) { g.recent(since) }) {
            is ApiResult.Ok -> {
                r.value.forEach { reports.add(it, Via.GATEWAY) }
                _gatewayWords.value = "Gateway: ${r.value.size} new reports"
            }
            is ApiResult.Err -> _gatewayWords.value = "Gateway: ${r.words}"
        }
    }

    private suspend fun checkFaith() {
        val url = _settings.value.faithUrl.trim().trimEnd('/')
        if (url.isEmpty()) {
            _faith.value = FaithState(null, "Not set up. Add FAITH's address in Settings")
            return
        }
        val (ok, words) = withContext(Dispatchers.IO) { dash.core.FaithHttp.status(url, _settings.value.faithToken, http) }
        _faith.value = FaithState(ok, words)
    }

    init {
        if (_settings.value.brainOn) runCatching { BrainService.start(app) }
        // The Truck widget shows Atlas's last word; saved when it changes (DashWidgets.kt).
        viewModelScope.launch {
            reports.state.collect { r ->
                val heard = r.heardAtMs["atlas"] ?: return@collect
                val (line, warn) = Atlas.summary(r, System.currentTimeMillis(), _settings.value.units)
                DashWidgets.save(app, "truck", DashWidgets.Snap(line, warn, heard))
            }
        }
    }

    override fun onCleared() {
        reportsBle.stop()
    }
}
