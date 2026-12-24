package dash.app

import org.junit.Assert.assertEquals
import org.junit.Test

/** The home screen widgets' age line (DashWidgets.kt). */
class DashWidgetsTest {
    @Test fun ageLine() {
        assertEquals("Not heard yet", DashWidgets.ageLine("Heard", 0, 1_000_000))
        assertEquals("Heard 5 min ago", DashWidgets.ageLine("Heard", 1_000_000, 1_000_000 + 5 * 60_000))
        assertEquals("Checked just now", DashWidgets.ageLine("Checked", 1_000_000, 1_000_000))
    }
}
