package dash.app.ui

import android.content.ActivityNotFoundException
import android.content.Intent
import android.graphics.BitmapFactory
import android.net.Uri
import androidx.compose.foundation.Image
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dash.app.DashModel
import dash.core.AtlasPower
import dash.core.Lights
import dash.core.Mesh
import dash.core.Reports
import dash.core.Units
import dash.core.ageWords
import dash.core.cams
import kotlin.math.roundToInt

/**
 * The Atlas add-on mods on the phone: Power, Lights, Cams and Mesh
 * (docs/mods/atlas-more.md). Each card shows only once Atlas has sent its frame.
 */
fun LazyListScope.atlasMoreItems(model: DashModel, reports: Reports, units: Units, now: Long) {
    AtlasPower.summary(reports)?.let { (line, look) ->
        item { PowerCard(model, reports, line, look) }
    }
    dash.core.Water.summary(reports, units)?.let { (line, look) ->
        item {
            InfoCard("Water", flag = if (look) "Needs a look" else "") {
                Text(line)
                dash.core.Water.tanks(reports.frame("atlas", "water")).forEach { t ->
                    val extra = listOfNotNull(t.temp(units), t.daysLeft?.takeIf { it > 0 }?.let { "about ${it.roundToInt()} days" })
                    Fact(t.name + if (extra.isNotEmpty()) " (${extra.joinToString(", ")})" else "", t.amount(units), if (t.freezing) "May freeze" else if (t.low) "Low" else "")
                }
            }
        }
    }
    if (reports.frame("atlas", "lights") != null) item { LightsCard(model, reports) }
    val camList = cams(reports.frame("atlas", "cams"))
    if (camList.isNotEmpty()) item { CamsCard(model, camList) }
    if (reports.nodes.isNotEmpty()) item { MeshCard(reports, units, now) }
}

@Composable
private fun PowerCard(model: DashModel, reports: Reports, line: String, look: Boolean) {
    val msg by model.emergMsg.collectAsStateWithLifecycle()
    var sure by remember { mutableStateOf(false) }
    val em = reports.frame("atlas", "power")?.long("em") == 1L
    InfoCard("Power", flag = if (em) "Emergency" else if (look) "Needs a look" else "") {
        Text(line)
        AtlasPower.lines(reports).forEach { l ->
            Fact(if (l.warn.isNotEmpty()) "${l.label} (in use)" else l.label, l.value)
        }
        if (!em) {
            OutlinedButton(
                onClick = {
                    if (sure) {
                        sure = false
                        model.bluetoothEmergency()
                    } else sure = true
                },
                modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
            ) { Text(if (sure) "Tap again: emergency mode on" else "Emergency mode over Bluetooth...") }
            Text(
                "Keeps Atlas reachable below the 15% shutdown: a short check-in every 30 min down to 3%. Ends when the truck charges it.",
                style = MaterialTheme.typography.bodySmall,
            )
        }
        StatusText(msg)
    }
}

@Composable
private fun LightsCard(model: DashModel, reports: Reports) {
    val reply by model.lightsReply.collectAsStateWithLifecycle()
    val msg by model.lightsMsg.collectAsStateWithLifecycle()
    // The newer of Atlas's frame and truckd's last answer.
    val fromFrame = Lights.from(reports.frame("atlas", "lights"))
    val frameAt = reports.frameAtMs["atlas/lights"] ?: 0L
    val l = reply?.takeIf { it.first > frameAt }?.second ?: fromFrame ?: return
    var picked by rememberSaveable { mutableStateOf(-1) }
    InfoCard("Lights") {
        l.names.indices.chunked(2).forEach { pair ->
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                pair.forEach { ch ->
                    val words = if (l.on[ch]) "On" else "Off"
                    val lvl = l.level[ch]?.takeIf { l.on[ch] }?.let { " $it%" } ?: ""
                    FilterChip(
                        selected = l.on[ch],
                        onClick = {
                            picked = ch
                            model.setLight(ch, !l.on[ch], l.level[ch]?.let { if (it == 0) 100 else it })
                        },
                        label = { Text("${l.names[ch]}: $words$lvl") },
                        modifier = Modifier.weight(1f).heightIn(min = 48.dp),
                    )
                }
                if (pair.size == 1) Text("", Modifier.weight(1f))
            }
        }
        if (picked in l.names.indices && l.dimmable(picked)) {
            Text("Dim ${l.names[picked]}", style = MaterialTheme.typography.bodySmall)
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                listOf(25, 50, 75, 100).forEach { v ->
                    OutlinedButton(onClick = { model.setLight(picked, true, v) }, modifier = Modifier.weight(1f).heightIn(min = 48.dp)) {
                        Text("$v%")
                    }
                }
            }
        }
        if (l.lock.isNotEmpty()) Text(l.lock, style = MaterialTheme.typography.bodySmall)
        StatusText(msg, error = msg.isNotEmpty() && msg != "Sending...")
    }
}

@Composable
private fun CamsCard(model: DashModel, list: List<Pair<String, String>>) {
    val cam by model.cam.collectAsStateWithLifecycle()
    var watching by remember { mutableStateOf<String?>(null) }
    DisposableEffect(Unit) { onDispose { model.stopCam() } }
    InfoCard("Cams") {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            list.take(4).forEach { (id, name) ->
                FilterChip(
                    selected = watching == id,
                    onClick = {
                        if (watching == id) {
                            watching = null
                            model.stopCam()
                        } else {
                            watching = id
                            model.watchCam(id)
                        }
                    },
                    label = { Text(name) },
                    modifier = Modifier.heightIn(min = 48.dp),
                )
            }
        }
        val name = list.firstOrNull { it.first == watching }?.second
        if (watching == null) {
            Text("Tap a camera to watch it. The camera hub turns on when you do.", style = MaterialTheme.typography.bodySmall)
        } else {
            val bytes = cam.value
            val bmp = remember(bytes) { bytes?.let { BitmapFactory.decodeByteArray(it, 0, it.size) } }
            if (bmp != null) {
                Image(
                    bmp.asImageBitmap(),
                    contentDescription = "$name camera",
                    modifier = Modifier.fillMaxWidth().aspectRatio(bmp.width.toFloat() / bmp.height.coerceAtLeast(1)),
                )
            }
            when {
                cam.error.isNotEmpty() -> StatusText(cam.error, error = true)
                bmp == null -> StatusText("Asking $name...")
                cam.via.isNotEmpty() -> Text("Live ${cam.via}. Tap the camera again to stop.", style = MaterialTheme.typography.bodySmall)
            }
        }
    }
}

@Composable
private fun MeshCard(reports: Reports, units: Units, now: Long) {
    val context = LocalContext.current
    val truck = Mesh.truck(reports)
    var noMapApp by remember { mutableStateOf(false) }
    InfoCard("Mesh") {
        Mesh.sorted(reports).forEach { n ->
            val ago = if (n.at > 0) ageWords(now / 1000 - n.at) else "time not known"
            val where = truck?.let { (lat, lon) -> Mesh.where(lat, lon, n, units) } ?: "%.4f, %.4f".format(n.lat, n.lon)
            val extra = listOfNotNull(n.battery?.let { "battery $it%" }, n.hops?.let { if (it == 0) "direct" else "$it hops" })
            Row(
                Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable {
                    try {
                        context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(Mesh.geoUri(n))))
                    } catch (e: ActivityNotFoundException) {
                        noMapApp = true
                    }
                }.semantics { contentDescription = "${n.name}, $where, last heard $ago. Opens in your map app." },
            ) {
                androidx.compose.foundation.layout.Column(Modifier.weight(1f)) {
                    Text(n.name, style = MaterialTheme.typography.bodyLarge)
                    Text("Last pinged $ago" + if (extra.isNotEmpty()) ", ${extra.joinToString(", ")}" else "", style = MaterialTheme.typography.bodySmall)
                }
                Text(where, style = MaterialTheme.typography.bodyLarge)
            }
        }
        if (truck == null) Text("Distances need Atlas's GPS.", style = MaterialTheme.typography.bodySmall)
        Text("Tap a friend to open their last spot in your map app (works offline with OsmAnd or Organic Maps).", style = MaterialTheme.typography.bodySmall)
        if (noMapApp) StatusText("No map app on this phone. Install OsmAnd or Organic Maps.", error = true)
    }
}
