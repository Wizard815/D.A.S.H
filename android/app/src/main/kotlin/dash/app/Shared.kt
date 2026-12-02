package dash.app

import dash.core.ReportStore
import kotlinx.coroutines.flow.MutableStateFlow

/** What the screens and the offline brain service share in this app's process. */
object Shared {
    /** Reports from DASH (Bluetooth) and the gateway; the brain's truck tools read them. */
    val reports = ReportStore()

    /** The offline brain's state in words, for the Atlas screen and the notification. */
    val brainStatus = MutableStateFlow("Off")
}
