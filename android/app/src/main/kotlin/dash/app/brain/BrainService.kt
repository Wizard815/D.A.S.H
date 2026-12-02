package dash.app.brain

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import dash.app.R
import dash.app.SettingsStore
import dash.app.Shared
import dash.core.ApiResult
import dash.core.LeanTruckAgent
import dash.core.PhoneModel
import dash.core.TruckTools
import dash.core.Truckd
import dash.core.TruckdBrainLink
import dash.core.UrlConnectionHttp
import dash.core.serveOnce
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * The offline truck brain, while it's switched on: a foreground service (so
 * Android doesn't stop it in a pocket) that long-polls truckd for questions
 * and answers them with the phone's model.
 *
 * - truckd answers (the phone is on the truck's Wi-Fi): the model is started in
 *   Termux if it isn't running, and questions are answered.
 * - truckd doesn't answer for 10 minutes: the model is stopped again, if this
 *   service started it. Polls slow down to once a minute.
 */
class BrainService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        channel()
        val type = if (Build.VERSION.SDK_INT >= 34) ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE else 0
        ServiceCompat.startForeground(this, NOTE_ID, note("Starting"), type)
        if (!running) {
            running = true
            scope.launch { loop() }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        running = false
        scope.cancel()
        Shared.brainStatus.value = "Off"
        super.onDestroy()
    }

    private suspend fun loop() {
        val store = SettingsStore(this)
        val modelHttp = UrlConnectionHttp(connectMs = 2000, readMs = 120_000) // a phone model can take a minute
        val pollHttp = UrlConnectionHttp(connectMs = 3000, readMs = 40_000)  // long poll: truckd holds it up to 25 s
        var startedModel = false
        var lastStartMs = 0L
        var awaySinceMs = 0L
        while (scope.isActive) {
            val s = store.load()
            if (!s.brainOn) { stopSelf(); return }
            if (s.truckdHost.isBlank() || s.ownerToken.isBlank()) {
                status("Set the truckd host and owner token in Settings")
                delay(60_000)
                continue
            }
            val model = PhoneModel(s.brainUrl, s.brainKey, s.brainModel, modelHttp)
            val truckd = Truckd(s.truckdHost, s.ownerToken, pollHttp)
            val tools = TruckTools.all({ Shared.reports.state.value }, s.units, { truckd.fobStatus() })
            val agent = LeanTruckAgent(model, tools)
            val link = TruckdBrainLink(s.truckdHost, s.ownerToken, pollHttp)

            val up = model.healthy()
            when (val r = serveOnce(link, agent, if (up) 25 else 1, s.brainModel.ifBlank { "phone" })) {
                is ApiResult.Ok -> {
                    awaySinceMs = 0L
                    // truckd answers, so the truck is near: warm the model up before the first real question.
                    if (!up && System.currentTimeMillis() - lastStartMs > 120_000) {
                        lastStartMs = System.currentTimeMillis()
                        val why = TermuxBrain.run(this, s.termuxScript, "start")
                        if (why == null) startedModel = true
                        status(why ?: "Near the truck: starting the phone's model in Termux")
                    } else {
                        status(r.value ?: if (up) "Ready: the truck can ask this phone" else "Waiting for the phone's model to load")
                    }
                    if (!up) delay(5_000)
                }
                is ApiResult.Err -> {
                    if (awaySinceMs == 0L) awaySinceMs = System.currentTimeMillis()
                    status("Not near the truck (${r.words}). Checking again in a minute")
                    if (startedModel && System.currentTimeMillis() - awaySinceMs > 10 * 60_000) {
                        TermuxBrain.run(this, s.termuxScript, "stop")
                        startedModel = false
                    }
                    delay(60_000)
                }
            }
        }
    }

    private fun status(words: String) {
        if (Shared.brainStatus.value == words) return
        Shared.brainStatus.value = words
        getSystemService(NotificationManager::class.java)?.notify(NOTE_ID, note(words))
    }

    private fun channel() {
        val nm = getSystemService(NotificationManager::class.java) ?: return
        nm.createNotificationChannel(NotificationChannel(CHANNEL, "Offline truck brain", NotificationManager.IMPORTANCE_LOW))
    }

    private fun note(words: String): Notification = NotificationCompat.Builder(this, CHANNEL)
        .setSmallIcon(R.drawable.ic_truck)
        .setContentTitle("Offline truck brain")
        .setContentText(words)
        .setOngoing(true)
        .setOnlyAlertOnce(true)
        .build()

    companion object {
        private const val CHANNEL = "brain"
        private const val NOTE_ID = 41

        @Volatile
        private var running = false

        fun start(ctx: Context) = ContextCompat.startForegroundService(ctx, Intent(ctx, BrainService::class.java))

        fun stop(ctx: Context) {
            ctx.stopService(Intent(ctx, BrainService::class.java))
        }
    }
}
