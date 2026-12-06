package dash.app

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import dash.core.Units
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/** Everything the app is set up with. Tokens and keys are secrets. */
data class Settings(
    /** truckd on the truck network, e.g. "atlas.local" or "10.42.0.1:8080". */
    val truckdHost: String = "",
    val ownerToken: String = "",
    /** The 64-hex start key from truckd's POST /api/pair (start_key). */
    val startKey: String = "",
    val titanUrl: String = "",
    val titanToken: String = "",
    /** https only, e.g. https://dash.thefellashub.com. Empty: no remote mode. */
    val gatewayUrl: String = "",
    val gatewayToken: String = "",
    /** FAITH's address, for its status card and the FAITH mod. */
    val faithUrl: String = "",
    /** This phone's own FAITH client token (fapp_...): the truck brain asks FAITH as you. Never confirms. */
    val faithToken: String = "",
    /** Omi mod: Omi's API address and a read-only developer key (omi_dev_..., conversations:read). */
    val omiUrl: String = "",
    val omiKey: String = "",
    val units: Units = Units.US,
    /** The offline truck brain (docs/app/offline-brain.md): answer DASH, S.C.R.E.E.N and voice with this phone's model. */
    val brainOn: Boolean = false,
    /** llama-server in Termux (OpenAI API). */
    val brainUrl: String = DEFAULT_BRAIN_URL,
    val brainKey: String = "",
    /** Only a label for truckd; llama-server answers with whatever it loaded. */
    val brainModel: String = "",
    /** The Termux script that starts (arg "start") and stops (arg "stop") the model. */
    val termuxScript: String = DEFAULT_TERMUX_SCRIPT,
    /** whisper-server in Termux, for spoken questions. */
    val whisperUrl: String = DEFAULT_WHISPER_URL,
    /** Argos at home (OpenAI API), tried first. Empty: skipped. */
    val homeBrainUrl: String = "",
    val homeBrainKey: String = "",
    val homeBrainModel: String = "",
    /** A cloud API over the phone's 4G, the emergency way out. Off by default. */
    val cloudOn: Boolean = false,
    val cloudUrl: String = DEFAULT_CLOUD_URL,
    val cloudKey: String = "",
    val cloudModel: String = "",
    val cloudSeesPosition: Boolean = false,
)

const val DEFAULT_WHISPER_URL = "http://127.0.0.1:8080"
const val DEFAULT_CLOUD_URL = "https://openrouter.ai/api/v1"

const val DEFAULT_BRAIN_URL = "http://127.0.0.1:8081/v1"
const val DEFAULT_TERMUX_SCRIPT = "/data/data/com.termux/files/home/bin/phone-ai.sh"

/**
 * Keeps settings in SharedPreferences, every value encrypted with AES-GCM
 * under a key that lives in the Android Keystore and never leaves it.
 * (androidx.security's EncryptedSharedPreferences is deprecated, so this does
 * the same small job directly.)
 */
class SettingsStore(context: Context) {
    private val prefs = context.getSharedPreferences("dash_settings", Context.MODE_PRIVATE)

    fun load(): Settings {
        fun g(k: String) = get(k) ?: ""
        return Settings(
            truckdHost = g("truckd_host"),
            ownerToken = g("owner_token"),
            startKey = g("start_key"),
            titanUrl = g("titan_url"),
            titanToken = g("titan_token"),
            gatewayUrl = g("gateway_url"),
            gatewayToken = g("gateway_token"),
            faithUrl = g("faith_url"),
            faithToken = g("faith_token"),
            omiUrl = g("omi_url"),
            omiKey = g("omi_key"),
            units = if (g("units") == "metric") Units.METRIC else Units.US,
            brainOn = g("brain_on") == "1",
            brainUrl = g("brain_url").ifEmpty { DEFAULT_BRAIN_URL },
            brainKey = g("brain_key"),
            brainModel = g("brain_model"),
            termuxScript = g("termux_script").ifEmpty { DEFAULT_TERMUX_SCRIPT },
            whisperUrl = g("whisper_url").ifEmpty { DEFAULT_WHISPER_URL },
            homeBrainUrl = g("home_brain_url"),
            homeBrainKey = g("home_brain_key"),
            homeBrainModel = g("home_brain_model"),
            cloudOn = g("cloud_on") == "1",
            cloudUrl = g("cloud_url").ifEmpty { DEFAULT_CLOUD_URL },
            cloudKey = g("cloud_key"),
            cloudModel = g("cloud_model"),
            cloudSeesPosition = g("cloud_position") == "1",
        )
    }

    fun save(s: Settings) {
        val e = prefs.edit()
        fun p(k: String, v: String) {
            if (v.isEmpty()) e.remove(k) else e.putString(k, encrypt(v))
        }
        p("truckd_host", s.truckdHost.trim())
        p("owner_token", s.ownerToken.trim())
        p("start_key", s.startKey.trim().lowercase())
        p("titan_url", s.titanUrl.trim())
        p("titan_token", s.titanToken.trim())
        p("gateway_url", s.gatewayUrl.trim())
        p("gateway_token", s.gatewayToken.trim())
        p("faith_url", s.faithUrl.trim())
        p("faith_token", s.faithToken.trim())
        p("omi_url", s.omiUrl.trim())
        p("omi_key", s.omiKey.trim())
        p("units", if (s.units == Units.METRIC) "metric" else "us")
        p("brain_on", if (s.brainOn) "1" else "")
        p("brain_url", s.brainUrl.trim())
        p("brain_key", s.brainKey.trim())
        p("brain_model", s.brainModel.trim())
        p("termux_script", s.termuxScript.trim())
        p("whisper_url", s.whisperUrl.trim())
        p("home_brain_url", s.homeBrainUrl.trim())
        p("home_brain_key", s.homeBrainKey.trim())
        p("home_brain_model", s.homeBrainModel.trim())
        p("cloud_on", if (s.cloudOn) "1" else "")
        p("cloud_url", s.cloudUrl.trim())
        p("cloud_key", s.cloudKey.trim())
        p("cloud_model", s.cloudModel.trim())
        p("cloud_position", if (s.cloudSeesPosition) "1" else "")
        e.apply()
    }

    private fun get(k: String): String? {
        val v = prefs.getString(k, null) ?: return null
        // A value that won't decrypt (the key was wiped, e.g. after a
        // restore to a new phone) reads as unset; Settings asks again.
        return runCatching { decrypt(v) }.getOrNull()
    }

    private fun key(): SecretKey {
        val ks = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        (ks.getKey(ALIAS, null) as? SecretKey)?.let { return it }
        val gen = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore")
        gen.init(
            KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build(),
        )
        return gen.generateKey()
    }

    private fun encrypt(plain: String): String {
        val c = Cipher.getInstance(TRANSFORM)
        c.init(Cipher.ENCRYPT_MODE, key())
        val out = c.doFinal(plain.toByteArray(Charsets.UTF_8))
        return Base64.encodeToString(c.iv, Base64.NO_WRAP) + ":" + Base64.encodeToString(out, Base64.NO_WRAP)
    }

    private fun decrypt(stored: String): String {
        val (iv, body) = stored.split(":", limit = 2)
        val c = Cipher.getInstance(TRANSFORM)
        c.init(Cipher.DECRYPT_MODE, key(), GCMParameterSpec(128, Base64.decode(iv, Base64.NO_WRAP)))
        return c.doFinal(Base64.decode(body, Base64.NO_WRAP)).toString(Charsets.UTF_8)
    }

    private companion object {
        const val ALIAS = "dash-settings"
        const val TRANSFORM = "AES/GCM/NoPadding"
    }
}
