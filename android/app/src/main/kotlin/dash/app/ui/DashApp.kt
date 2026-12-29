package dash.app.ui

import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.unit.dp
import dash.app.DashModel
import dash.app.R
import dash.app.ble.BlePermissions
import dash.app.watch.WatchLink

enum class Tab(val label: String, val icon: Int) {
    HOME("Home", R.drawable.ic_home),
    ATLAS("Atlas", R.drawable.ic_truck),
    TITAN("T.I.T.A.N", R.drawable.ic_server),
    FAITH("FAITH", R.drawable.ic_family),
    SETTINGS("Settings", R.drawable.ic_settings),
}

@Composable
fun DashApp(model: DashModel, startTab: Tab? = null, opened: () -> Unit = {}) {
    var tab by rememberSaveable { mutableStateOf(Tab.HOME) }
    // A home screen widget opens its own tab.
    LaunchedEffect(startTab) { if (startTab != null) { tab = startTab; opened() } }
    val ctx = LocalContext.current
    val askBle = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { got ->
        if (got.values.all { it }) model.startBluetooth()
    }
    val allowBluetooth = {
        if (BlePermissions.granted(ctx)) model.startBluetooth() else askBle.launch(BlePermissions.needed)
    }
    LaunchedEffect(Unit) {
        if (BlePermissions.granted(ctx)) model.startBluetooth()
        model.refreshAll()
    }
    // The watch has its own screen, opened from Home.
    var watch by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(Unit) { WatchLink.start(ctx) }
    BackHandler(enabled = watch || tab != Tab.HOME) { if (watch) watch = false else tab = Tab.HOME }

    Scaffold(
        bottomBar = {
            NavigationBar {
                Tab.entries.forEach { t ->
                    NavigationBarItem(
                        selected = tab == t,
                        onClick = { tab = t; watch = false },
                        icon = { Icon(painterResource(t.icon), contentDescription = null, modifier = Modifier.size(24.dp)) },
                        label = { Text(t.label) },
                    )
                }
            }
        },
    ) { padding ->
        if (watch) WatchScreen(padding, back = { watch = false }) else when (tab) {
            Tab.HOME -> HomeScreen(model, padding, open = { tab = it }, openWatch = { watch = true }, allowBluetooth = allowBluetooth)
            Tab.ATLAS -> AtlasScreen(model, padding)
            Tab.TITAN -> TitanScreen(model, padding)
            Tab.FAITH -> FaithScreen(model, padding)
            Tab.SETTINGS -> SettingsScreen(model, padding, allowBluetooth = allowBluetooth)
        }
    }
}
