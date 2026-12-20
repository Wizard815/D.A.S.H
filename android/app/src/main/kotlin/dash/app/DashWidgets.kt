package dash.app

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.widget.RemoteViews
import dash.core.ApiResult
import dash.core.FallbackTitan
import dash.core.Gateway
import dash.core.TitanHttp
import dash.core.UrlConnectionHttp
import dash.core.ageWords
import kotlin.concurrent.thread

/**
 * Home screen widgets (docs/widgets.md): Truck (Atlas's last word, from the
 * app's reports) and Home (T.I.T.A.N's glance). Each shows one line, how old
 * it is, and opens its tab when tapped. Nothing on them changes anything.
 */
object DashWidgets {
    const val EXTRA_TAB = "dash.tab"
    private const val PREFS = "dash_widgets"

    /** What a widget shows: the line, whether it needs a look, and when it was true (ms, 0 = never). */
    data class Snap(val line: String, val warn: Boolean, val at: Long)

    private fun prefs(c: Context) = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun load(c: Context, kind: String): Snap? {
        val p = prefs(c)
        val line = p.getString("${kind}_line", null) ?: return null
        return Snap(line, p.getBoolean("${kind}_warn", false), p.getLong("${kind}_at", 0))
    }

    /** Saves and redraws only when the line or its warning changed, or the old one is a minute stale. */
    fun save(c: Context, kind: String, snap: Snap) {
        val old = load(c, kind)
        if (old != null && old.line == snap.line && old.warn == snap.warn && snap.at - old.at < 60_000) return
        prefs(c).edit().putString("${kind}_line", snap.line).putBoolean("${kind}_warn", snap.warn).putLong("${kind}_at", snap.at).apply()
        draw(c, kind)
    }

    /** "Heard 5 min ago"; "Not heard yet" without a time. */
    fun ageLine(prefix: String, at: Long, now: Long): String =
        if (at <= 0) "Not heard yet" else "$prefix ${ageWords(((now - at) / 1000).coerceAtLeast(0))}"

    fun draw(c: Context, kind: String) {
        val provider = if (kind == "truck") TruckWidgetProvider::class.java else HomeWidgetProvider::class.java
        val manager = AppWidgetManager.getInstance(c)
        for (id in manager.getAppWidgetIds(ComponentName(c, provider))) manager.updateAppWidget(id, views(c, kind))
    }

    fun views(c: Context, kind: String): RemoteViews {
        val truck = kind == "truck"
        val snap = load(c, kind)
        val v = RemoteViews(c.packageName, R.layout.widget_dash)
        v.setTextViewText(R.id.widget_title, if (truck) "🚙  Truck" else "🏠  Home")
        v.setTextViewText(R.id.widget_line, snap?.line ?: if (truck) "Open DASH near the truck to hear from Atlas." else "Set up T.I.T.A.N in DASH's Settings.")
        v.setTextViewText(R.id.widget_age, ageLine(if (truck) "Heard" else "Checked", snap?.at ?: 0, System.currentTimeMillis()))
        v.setInt(R.id.widget_bg, "setColorFilter", if (snap?.warn == true) 0xFF7A1F2B.toInt() else 0xFF1B2733.toInt())
        val open = Intent(c, MainActivity::class.java).putExtra(EXTRA_TAB, if (truck) "ATLAS" else "TITAN")
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP)
        v.setOnClickPendingIntent(R.id.widget_root, PendingIntent.getActivity(c, if (truck) 1 else 2, open, PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE))
        return v
    }

    /** Ask T.I.T.A.N (or the gateway) for its glance, off the main thread. */
    fun checkHome(c: Context, done: () -> Unit = {}) {
        val app = c.applicationContext
        thread(name = "dash-home-widget") {
            try {
                val s = SettingsStore(app).load()
                val http = UrlConnectionHttp()
                val gateway = if (s.gatewayUrl.isNotBlank() && s.gatewayToken.isNotBlank()) runCatching { Gateway(s.gatewayUrl, s.gatewayToken, http) }.getOrNull() else null
                val local = if (s.titanUrl.isNotBlank() && s.titanToken.isNotBlank()) TitanHttp(s.titanUrl, s.titanToken, http) else null
                if (local != null || gateway != null) {
                    when (val r = FallbackTitan(local, gateway).glance()) {
                        is ApiResult.Ok -> save(app, "home", Snap(r.value.summary, r.value.down > 0, System.currentTimeMillis()))
                        is ApiResult.Err -> draw(app, "home")
                    }
                } else draw(app, "home")
            } catch (_: Exception) { } finally { done() }
        }
    }
}

class TruckWidgetProvider : AppWidgetProvider() {
    override fun onUpdate(context: Context, appWidgetManager: AppWidgetManager, appWidgetIds: IntArray) = DashWidgets.draw(context, "truck")
}

class HomeWidgetProvider : AppWidgetProvider() {
    override fun onUpdate(context: Context, appWidgetManager: AppWidgetManager, appWidgetIds: IntArray) {
        DashWidgets.draw(context, "home")
        val pending = goAsync()
        DashWidgets.checkHome(context) { pending.finish() }
    }
}
