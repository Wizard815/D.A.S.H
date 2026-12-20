package dash.app.ui

import android.Manifest
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dash.app.DashModel
import dash.app.brain.TermuxBrain
import dash.core.RemoteStart
import dash.core.Units

@Composable
fun SettingsScreen(model: DashModel, padding: PaddingValues, allowBluetooth: () -> Unit) {
    val saved by model.settings.collectAsStateWithLifecycle()
    // Typing edits local state at once (a text field fed from a flow drops letters), and every
    // change is copied to the model's draft, so it survives switching tabs until Save.
    var s by remember(saved) { mutableStateOf(model.draft.value) }
    val upd: (dash.app.Settings) -> Unit = { s = it; model.edit(it) }
    var note by remember { mutableStateOf("") }
    var brainNote by remember { mutableStateOf("") }
    val ctx = LocalContext.current
    val askBrain = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { got ->
        brainNote = if (got[TermuxBrain.PERMISSION] == true) "Allowed. Save to switch it on" else "DASH can't start the model without the Termux permission"
    }

    val save = {
        model.save(s)
        note = "Saved. Tokens and keys are encrypted on this phone"
    }
    Screen("Settings", padding) {
        // Save is at the bottom of a long page: say so at the top while something isn't saved.
        // Always one item, so the list below keeps its places (and the field being typed in keeps focus).
        item(key = "unsaved") {
            if (s != saved) InfoCard("Not saved yet") {
                Text("Your changes here aren't used until you save them.")
                Button(onClick = save, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) { Text("Save now") }
            }
        }
        item {
            InfoCard("Atlas (truckd)") {
                Field("truckd host", s.truckdHost, "atlas.local or 10.42.0.1:8080") { upd(s.copy(truckdHost = it)) }
                Secret("Owner token", s.ownerToken) { upd(s.copy(ownerToken = it)) }
                Secret("Start key (64 hex, from pairing)", s.startKey) { upd(s.copy(startKey = it)) }
                if (s.startKey.isNotBlank() && !RemoteStart.keyValid(s.startKey.trim())) {
                    StatusText("The start key must be 64 characters, 0-9 and a-f", error = true)
                }
                Text("Units", style = MaterialTheme.typography.labelLarge)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilterChip(selected = s.units == Units.US, onClick = { upd(s.copy(units = Units.US)) }, label = { Text("US") })
                    FilterChip(selected = s.units == Units.METRIC, onClick = { upd(s.copy(units = Units.METRIC)) }, label = { Text("Metric") })
                }
            }
        }
        item {
            InfoCard("T.I.T.A.N") {
                Field("Address", s.titanUrl, "http://titan.lan:8130") { upd(s.copy(titanUrl = it)) }
                Secret("Glance token", s.titanToken) { upd(s.copy(titanToken = it)) }
            }
        }
        item {
            InfoCard("FAITH") {
                Field("Address", s.faithUrl, "https://faith.lan") { upd(s.copy(faithUrl = it)) }
                Secret("Your FAITH token (fapp_...)", s.faithToken) { upd(s.copy(faithToken = it)) }
                if (s.faithToken.isNotBlank() && !s.faithToken.trim().startsWith("fapp_")) {
                    StatusText("Use your own FAITH client token: it starts with fapp_", error = true)
                }
                Text(
                    "Optional. Lets the truck brain ask FAITH as you. Changes still wait for your Yes in the FAITH app.",
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        }
        item {
            InfoCard("Omi") {
                Field("Omi API address", s.omiUrl, "https://omi.lan") { upd(s.copy(omiUrl = it)) }
                Secret("Developer key (omi_dev_...)", s.omiKey) { upd(s.copy(omiKey = it)) }
                if (s.omiKey.isNotBlank() && !s.omiKey.trim().startsWith("omi_dev_")) {
                    StatusText("Use a read-only Omi developer key: it starts with omi_dev_", error = true)
                }
                Text(
                    "Optional. Lets the truck brain search your own Omi conversations. Make the key with conversations:read only.",
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        }
        item {
            InfoCard("Gateway (away from home)") {
                Text("Optional. Used when truckd, T.I.T.A.N, FAITH or Omi don't answer on this network.", style = MaterialTheme.typography.bodySmall)
                Field("Gateway address", s.gatewayUrl, "https://dash.example.com") { upd(s.copy(gatewayUrl = it)) }
                if (s.gatewayUrl.isNotBlank() && !s.gatewayUrl.trim().startsWith("https://")) {
                    StatusText("The gateway address must start with https://", error = true)
                }
                Secret("Gateway token", s.gatewayToken) { upd(s.copy(gatewayToken = it)) }
            }
        }
        item {
            InfoCard("Offline truck brain") {
                Text(
                    "With no internet in the truck, this phone's own model (Gemma 4 in Termux) answers DASH, " +
                        "the dash screen and voice. It can only look at the truck; lock, unlock and start stay buttons.",
                    style = MaterialTheme.typography.bodySmall,
                )
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Answer the truck from this phone", modifier = Modifier.weight(1f))
                    Switch(
                        checked = s.brainOn,
                        onCheckedChange = { upd(s.copy(brainOn = it)) },
                        modifier = Modifier.semantics { contentDescription = "Offline truck brain" },
                    )
                }
                if (!TermuxBrain.installed(ctx)) StatusText("Termux isn't installed. Install it from F-Droid or its GitHub releases", error = true)
                else if (!TermuxBrain.allowed(ctx)) {
                    OutlinedButton(
                        onClick = {
                            val want = mutableListOf(TermuxBrain.PERMISSION)
                            if (Build.VERSION.SDK_INT >= 33) want += Manifest.permission.POST_NOTIFICATIONS
                            askBrain.launch(want.toTypedArray())
                        },
                        modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
                    ) { Text("Allow DASH to run commands in Termux") }
                }
                Field("Model address", s.brainUrl, "http://127.0.0.1:8081/v1") { upd(s.copy(brainUrl = it)) }
                Secret("Model key (~/.llama-key in Termux)", s.brainKey) { upd(s.copy(brainKey = it)) }
                Field("Model name (a label)", s.brainModel, "gemma-4-e4b") { upd(s.copy(brainModel = it)) }
                Field("Termux script", s.termuxScript, "/data/data/com.termux/files/home/bin/phone-ai.sh") { upd(s.copy(termuxScript = it)) }
                Field("Whisper address (speech to text)", s.whisperUrl, "http://127.0.0.1:8080") { upd(s.copy(whisperUrl = it)) }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = { brainNote = model.termux("start") ?: "Asked Termux to start the model" }, modifier = Modifier.heightIn(min = 48.dp)) { Text("Start model") }
                    OutlinedButton(onClick = { brainNote = model.termux("stop") ?: "Asked Termux to stop the model" }, modifier = Modifier.heightIn(min = 48.dp)) { Text("Stop model") }
                }
                StatusText(brainNote)
            }
        }
        item {
            InfoCard("Truck brain sources") {
                Text(
                    "Tried in order: home (Argos), this phone, then the cloud. Any OpenAI-style address works.",
                    style = MaterialTheme.typography.bodySmall,
                )
                Text("Home (Argos)", style = MaterialTheme.typography.labelLarge)
                Field("Address", s.homeBrainUrl, "http://argos.lan:8080/v1") { upd(s.copy(homeBrainUrl = it)) }
                Secret("API key", s.homeBrainKey) { upd(s.copy(homeBrainKey = it)) }
                Field("Model", s.homeBrainModel, "faith") { upd(s.copy(homeBrainModel = it)) }
                Text("Cloud, the emergency way out", style = MaterialTheme.typography.labelLarge)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Use the cloud when home and the phone don't answer (uses 4G data and costs money)", modifier = Modifier.weight(1f))
                    Switch(checked = s.cloudOn, onCheckedChange = { upd(s.copy(cloudOn = it)) },
                        modifier = Modifier.semantics { contentDescription = "Use the cloud" })
                }
                Field("Address (https)", s.cloudUrl, "https://openrouter.ai/api/v1") { upd(s.copy(cloudUrl = it)) }
                if (s.cloudUrl.isNotBlank() && !s.cloudUrl.trim().startsWith("https://")) StatusText("The cloud address must start with https://", error = true)
                Secret("API key", s.cloudKey) { upd(s.copy(cloudKey = it)) }
                Field("Model", s.cloudModel, "google/gemma-4-26b-a4b-it") { upd(s.copy(cloudModel = it)) }
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Let the cloud see where the truck is", modifier = Modifier.weight(1f))
                    Switch(checked = s.cloudSeesPosition, onCheckedChange = { upd(s.copy(cloudSeesPosition = it)) },
                        modifier = Modifier.semantics { contentDescription = "Let the cloud see the truck's position" })
                }
            }
        }
        item {
            Button(
                onClick = save,
                modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
            ) { Text("Save") }
            StatusText(note)
        }
        item {
            InfoCard("Bluetooth") {
                Text("DASH sends its reports over Bluetooth when it's close.")
                OutlinedButton(onClick = allowBluetooth, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
                    Text("Allow Bluetooth and find DASH")
                }
                OutlinedButton(onClick = { model.stopBluetooth() }, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
                    Text("Stop Bluetooth")
                }
            }
        }
    }
}

@Composable
private fun Field(label: String, value: String, hint: String, onChange: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        placeholder = { Text(hint) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun Secret(label: String, value: String, onChange: (String) -> Unit) {
    var show by remember { mutableStateOf(false) }
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        singleLine = true,
        visualTransformation = if (show) VisualTransformation.None else PasswordVisualTransformation(),
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false),
        trailingIcon = {
            TextButton(onClick = { show = !show }) { Text(if (show) "Hide" else "Show") }
        },
        modifier = Modifier.fillMaxWidth(),
    )
}
