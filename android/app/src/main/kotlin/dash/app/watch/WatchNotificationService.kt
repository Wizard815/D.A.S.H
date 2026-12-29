package dash.app.watch

import android.app.Notification
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import dash.core.WatchMod

/**
 * Sends new chat and text messages to the watch, only when "Show messages on
 * the watch" is on and Android's notification access is given. Nothing is kept
 * or logged.
 */
class WatchNotificationService : NotificationListenerService() {
    private val seen = LinkedHashMap<String, Int>()

    override fun onListenerConnected() = WatchLink.start(this)

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        if (!WatchPrefs(this).messages || sbn.packageName == packageName) return
        val n = sbn.notification
        val skip = Notification.FLAG_ONGOING_EVENT or Notification.FLAG_GROUP_SUMMARY
        if (n.flags and skip != 0 || n.visibility == Notification.VISIBILITY_SECRET) return
        val chat = n.category == Notification.CATEGORY_MESSAGE ||
            n.extras.getString(Notification.EXTRA_TEMPLATE)?.endsWith("MessagingStyle") == true
        if (!chat) return
        val from = n.extras.getCharSequence(Notification.EXTRA_TITLE)?.toString() ?: return
        val text = n.extras.getCharSequence(Notification.EXTRA_TEXT)?.toString() ?: return
        // Apps post the same notification again for receipts and the like.
        val hash = (from to text).hashCode()
        if (seen.put(sbn.key, hash) == hash) return
        if (seen.size > 50) seen.remove(seen.keys.first())
        WatchLink.start(this)
        WatchLink.send(WatchMod.message(from, text))
    }
}
