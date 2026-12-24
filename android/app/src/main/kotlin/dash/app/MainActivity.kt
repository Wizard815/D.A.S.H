package dash.app

import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import dash.app.ui.DashApp
import dash.app.ui.DashTheme
import dash.app.ui.Tab

class MainActivity : ComponentActivity() {
    private val model: DashModel by viewModels()
    /** The tab a home screen widget asked for (DashWidgets.EXTRA_TAB). */
    private var startTab by mutableStateOf<Tab?>(null)
    private fun tabOf(i: Intent?): Tab? = i?.getStringExtra(DashWidgets.EXTRA_TAB)?.let { name -> Tab.entries.firstOrNull { it.name == name } }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        startTab = tabOf(intent)
        setContent { DashTheme { DashApp(model, startTab) { startTab = null } } }
    }

    override fun onNewIntent(intent: Intent) { super.onNewIntent(intent); startTab = tabOf(intent) }

    override fun onResume() {
        super.onResume()
        model.resume()
    }

    override fun onPause() {
        model.pause()
        super.onPause()
    }
}
