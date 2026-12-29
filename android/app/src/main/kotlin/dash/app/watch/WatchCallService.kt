package dash.app.watch

import android.os.Build
import android.telecom.Call
import android.telecom.CallAudioState
import android.telecom.InCallService
import android.telecom.VideoProfile
import dash.core.WatchMod

/**
 * Tells the watch who is calling and does what is tapped there. Android binds
 * this for a companion watch app (MANAGE_ONGOING_CALLS, granted when the watch
 * is added in the phone's pairing window). The phone's own call screen stays as it is.
 */
class WatchCallService : InCallService() {
    private var current: Call? = null
    private var wantSpeaker = false

    private val callback = object : Call.Callback() {
        override fun onStateChanged(call: Call, state: Int) = show(call)
        override fun onDetailsChanged(call: Call, details: Call.Details) = show(call)
    }

    override fun onCallAdded(call: Call) {
        WatchLink.start(this)
        // A second call while one is up: show the new one.
        current?.unregisterCallback(callback)
        current = call
        call.registerCallback(callback)
        WatchLink.onCall = ::act
        show(call)
    }

    override fun onCallRemoved(call: Call) {
        call.unregisterCallback(callback)
        if (call != current) return
        current = calls.firstOrNull { it != call }?.also { it.registerCallback(callback) }
        current?.let { show(it) } ?: run {
            WatchLink.ringing = null
            WatchLink.onCall = null
            wantSpeaker = false
            WatchLink.send(WatchMod.call(WatchMod.CallState.END, ""))
        }
    }

    @Suppress("DEPRECATION")
    private fun stateOf(call: Call): Int = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) call.details.state else call.state

    private fun who(call: Call): String {
        val d = call.details
        val name = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) d.contactDisplayName else null
        return name ?: d.callerDisplayName?.takeIf { it.isNotBlank() } ?: d.handle?.schemeSpecificPart ?: ""
    }

    private fun show(call: Call) {
        if (call != current) return
        val state = when (stateOf(call)) {
            Call.STATE_RINGING -> WatchMod.CallState.RING
            Call.STATE_ACTIVE, Call.STATE_DIALING, Call.STATE_HOLDING -> WatchMod.CallState.ACTIVE
            else -> return
        }
        val frame = WatchMod.call(state, who(call))
        if (frame != WatchLink.ringing) {
            WatchLink.ringing = frame
            WatchLink.send(frame)
        }
        if (wantSpeaker && state == WatchMod.CallState.ACTIVE) {
            wantSpeaker = false
            speaker(true)
        }
    }

    // setAudioRoute still works on new Android; its replacement needs API 34.
    @Suppress("DEPRECATION")
    private fun speaker(on: Boolean) =
        setAudioRoute(if (on) CallAudioState.ROUTE_SPEAKER else CallAudioState.ROUTE_WIRED_OR_EARPIECE)

    @Suppress("DEPRECATION")
    private fun act(what: WatchMod.CallDo) {
        val call = current ?: return
        val ringing = stateOf(call) == Call.STATE_RINGING
        when (what) {
            WatchMod.CallDo.ANSWER -> if (ringing) call.answer(VideoProfile.STATE_AUDIO_ONLY)
            WatchMod.CallDo.LOUD -> if (ringing) { wantSpeaker = true; call.answer(VideoProfile.STATE_AUDIO_ONLY) }
            WatchMod.CallDo.DECLINE -> if (ringing) call.reject(false, null) else call.disconnect()
            WatchMod.CallDo.SPEAKER -> speaker(callAudioState?.route != CallAudioState.ROUTE_SPEAKER)
        }
    }
}
