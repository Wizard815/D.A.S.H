package dash.core

import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/**
 * The truck brain's home tools through the app's own mods (FAITH, T.I.T.A.N,
 * Omi), with the gateway only as a fallback when the phone can't reach home
 * directly. Same rules as the gateway (docs/app/gateway-api.md):
 * read only, your own tokens, FAITH changes wait for your Yes in the FAITH app.
 */

/** Omi mod: Omi's `POST /v1/dev/user/ask` with your read-only `omi_dev_` key. */
class OmiHttp(url: String, private val key: String, private val http: Http, private val tz: String = java.util.TimeZone.getDefault().id) {
    val base: String = url.trim().trimEnd('/')

    fun ask(question: String): ApiResult<String> {
        val body = buildJsonObject {
            put("question", question.take(400))
            put("timezone", tz)
        }.toString()
        val r = http.send("POST", "$base/v1/dev/user/ask", key, body)
        return when {
            r.code == 200 -> parseObject(r.body)?.str("answer")?.let { ApiResult.Ok(it, Path.LOCAL) }
                ?: ApiResult.Err("Omi sent an odd answer", r.code)
            r.code == 401 || r.code == 403 -> ApiResult.Err("Omi refused the key: make a read-only omi_dev_ key with conversations:read", r.code)
            r.code == 429 -> ApiResult.Err("Omi says too many questions; try again in a minute", r.code)
            else -> ApiResult.Err(errorWords(r, "Omi"), r.code)
        }
    }
}

/**
 * FAITH mod: `POST /api/chat` with this phone's own FAITH token, read to the
 * `done` text. `confirm` and `approval` summaries are passed on as "waiting
 * for your yes"; this never calls `/api/chat/confirm` or `/api/approvals`.
 */
class FaithHttp(url: String, private val token: String, private val http: Http) {
    val base: String = url.trim().trimEnd('/')

    fun ask(question: String): ApiResult<String> {
        val body = buildJsonObject {
            put("text", question.take(400))
            put("spoken", true)
        }.toString()
        val r = http.send("POST", "$base/api/chat", token, body)
        if (r.code == 401 || r.code == 403) return ApiResult.Err(REFUSED, r.code)
        if (r.code != 200) return ApiResult.Err(errorWords(r, "FAITH"), r.code)
        return readStream(r.body)
    }

    companion object {
        const val REFUSED = "FAITH refused the token: paste a new fapp_ token under FAITH in Settings"

        /** The FAITH card: is FAITH up, and (when a token is set) does it still know this phone's token?
         *  true = all good, false = needs a look, with words for the card. */
        fun status(url: String, token: String, http: Http): Pair<Boolean, String> {
            val base = url.trim().trimEnd('/')
            val h = http.send("GET", "$base/api/health", null, null)
            if (h.code < 0) return false to "FAITH isn't answering. Check that its container is running"
            if (h.code != 200) return false to "FAITH answered ${h.code}"
            if (token.isBlank()) return true to "Answering"
            val me = http.send("GET", "$base/api/me", token.trim(), null)
            return when {
                me.code == 200 -> true to "Answering"
                me.code == 401 || me.code == 403 -> false to REFUSED
                me.code < 0 -> false to "FAITH isn't answering. Check that its container is running"
                else -> false to "FAITH answered ${me.code} to the token"
            }
        }

        /** FAITH's `data: {json}` lines → the answer, with any Yes it waits for. */
        fun readStream(text: String): ApiResult<String> {
            val sb = StringBuilder()
            var done: String? = null
            val yes = mutableListOf<String>()
            for (line in text.lineSequence()) {
                if (!line.startsWith("data:")) continue
                val o = parseObject(line.removePrefix("data:").trim()) ?: continue
                when (o.str("type")) {
                    "text" -> if (sb.length < 8192) sb.append(o.str("delta") ?: "")
                    "done" -> done = o.str("text")
                    "confirm", "approval" -> yes += (o.str("summary")?.trim()?.ifEmpty { null } ?: "a change")
                    "error" -> return ApiResult.Err(o.str("message") ?: "FAITH had a problem", 502, noReply = false)
                }
                if (done != null) break
            }
            val answer = (done ?: sb.toString()).trim()
            if (answer.isEmpty() && yes.isEmpty()) return ApiResult.Err("FAITH sent no answer", 502, noReply = false)
            return ApiResult.Ok(answer + waitingForYes(yes.joinToString("; ")), Path.LOCAL)
        }
    }
}

/** " (Waiting for your yes in the FAITH app: ...)" or "" when nothing waits. */
internal fun waitingForYes(summary: String?): String =
    summary?.takeIf { it.isNotBlank() }?.let { " (Waiting for your yes in the FAITH app: $it.)" } ?: ""

/**
 * Mods first, the gateway when a mod isn't set up or nothing answers it (the
 * phone is away from home). Offers only the tools that have a way home.
 */
class ModHomeLink(
    private val omi: OmiHttp?,
    private val titan: TitanBoard?,
    private val faith: FaithHttp?,
    private val gateway: HomeLink?,
) : HomeLink {
    override val offers: Set<String> = buildSet {
        if (omi != null || gateway != null) add("omi_search")
        if (titan != null || gateway != null) add("homelab_status")
        if (faith != null || gateway != null) add("ask_faith")
    }

    override fun omiAsk(question: String) = first(omi?.let { { it.ask(question) } }, gateway?.let { { it.omiAsk(question) } }, "Omi")

    override fun glance() = first(titan?.let { { it.glance() } }, gateway?.let { { it.glance() } }, "T.I.T.A.N")

    override fun faithAsk(question: String) = first(faith?.let { { it.ask(question) } }, gateway?.let { { it.faithAsk(question) } }, "FAITH")

    private fun <T> first(mod: (() -> ApiResult<T>)?, gw: (() -> ApiResult<T>)?, who: String): ApiResult<T> {
        val a = mod?.invoke()
        if (a == null || (a is ApiResult.Err && a.noReply && gw != null)) {
            return gw?.invoke() ?: a ?: ApiResult.Err("$who isn't set up", 0, noReply = false)
        }
        return a
    }

    companion object {
        /** Null when no mod and no gateway can reach home. */
        fun of(omi: OmiHttp?, titan: TitanBoard?, faith: FaithHttp?, gateway: HomeLink?): ModHomeLink? =
            if (omi == null && titan == null && faith == null && gateway == null) null else ModHomeLink(omi, titan, faith, gateway)
    }
}
