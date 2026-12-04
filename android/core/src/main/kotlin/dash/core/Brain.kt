package dash.core

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.add
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import kotlinx.serialization.json.putJsonArray
import kotlinx.serialization.json.putJsonObject

/*
 * The offline truck brain (docs/app/offline-brain.md): a small model on this
 * phone (Gemma 4 E2B/E4B in Termux's llama-server) answers questions from
 * DASH, S.C.R.E.E.N and the app when home can't be reached.
 *
 * Built for a small model: a short prompt, six read-only truck tools, the last
 * few messages, three tool rounds. Nothing here can change anything on the
 * truck: lock, unlock and start stay buttons the owner presses.
 */

/** One chat message, as the OpenAI API takes it. */
data class BrainMsg(val role: String, val content: String)

/** A read-only tool the phone model may call. `run` gets the arguments and answers in words or JSON. */
class BrainTool(val name: String, val description: String, val params: JsonObject, val run: (JsonObject) -> String)

/** One reply from the model: text, or tool calls to run first. */
data class ModelTurn(val text: String, val calls: List<ToolCall>, val raw: JsonObject)

data class ToolCall(val id: String, val name: String, val args: JsonObject)

/** An answer for whoever asked, and the tools it used. */
data class BrainAnswer(val text: String, val tools: List<String>, val ok: Boolean = true)

/** Errors in words, with what to do. */
object BrainWords {
    const val NOT_RUNNING = "The phone's model isn't running. Start it from DASH's Settings (Offline truck brain)."
    const val KEY = "The phone's model refused the key. Check the key in Settings."
    const val TOO_LONG = "That took too many steps for the phone's model. Ask something smaller."
    const val EMPTY = "The phone's model gave no answer. Try asking again."
}

/** The model on this phone: llama.cpp's `llama-server` (OpenAI API), usually http://127.0.0.1:8081/v1. */
class PhoneModel(base: String, private val key: String, private val model: String, private val http: Http) {
    val base: String = base.trim().trimEnd('/')

    /** llama-server's GET /health (no key), next to /v1. */
    val healthUrl: String get() = base.removeSuffix("/v1") + "/health"

    fun healthy(): Boolean = http.send("GET", healthUrl, null, null).code == 200

    /** One non-streamed chat completion. Err in words when it fails. */
    fun chat(messages: List<JsonObject>, tools: List<BrainTool>, maxTokens: Int = 400): ApiResult<ModelTurn> {
        val body = buildJsonObject {
            if (model.isNotBlank()) put("model", model)
            put("messages", JsonArray(messages))
            if (tools.isNotEmpty()) put("tools", JsonArray(tools.map { schema(it) }))
            put("temperature", 0.3)
            put("max_tokens", maxTokens)
            put("stream", false)
        }
        val r = http.send("POST", "$base/chat/completions", key.ifBlank { null }, body.toString())
        if (r.code < 0) return ApiResult.Err(BrainWords.NOT_RUNNING, r.code)
        if (r.code == 401 || r.code == 403) return ApiResult.Err(BrainWords.KEY, r.code)
        if (r.code != 200) return ApiResult.Err(errorWords(r, "The phone's model"), r.code)
        val msg = (parseObject(r.body)?.arr("choices")?.firstOrNull() as? JsonObject)?.obj("message")
            ?: return ApiResult.Err("The phone's model sent an odd answer", r.code)
        val calls = msg.arr("tool_calls")?.mapIndexedNotNull { i, el ->
            val o = el as? JsonObject ?: return@mapIndexedNotNull null
            val fn = o.obj("function") ?: return@mapIndexedNotNull null
            val name = fn.str("name") ?: return@mapIndexedNotNull null
            val args = when (val a = fn["arguments"]) {
                is JsonObject -> a
                is JsonPrimitive -> parseObject(a.content) ?: JsonObject(emptyMap())
                else -> JsonObject(emptyMap())
            }
            ToolCall(o.str("id") ?: "call_$i", name, args)
        } ?: emptyList()
        return ApiResult.Ok(ModelTurn(visibleText(msg.str("content") ?: ""), calls, msg), Path.LOCAL)
    }

    private fun schema(t: BrainTool) = buildJsonObject {
        put("type", "function")
        putJsonObject("function") {
            put("name", t.name)
            put("description", t.description)
            put("parameters", t.params)
        }
    }
}

/** A model's reasoning (<think>…</think>) isn't part of the answer. */
fun visibleText(text: String): String {
    val end = Regex("</think(?::[\\w-]+)?>", RegexOption.IGNORE_CASE).findAll(text).lastOrNull()
    val after = if (end != null) text.substring(end.range.last + 1) else text
    return after.replace(Regex("<think(?::[\\w-]+)?>[\\s\\S]*$", RegexOption.IGNORE_CASE), "").trim()
}

/** Where a question came from, for the prompt's one line on how to answer. */
enum class AskFrom(val wire: String, val how: String) {
    PHONE("phone", "on the owner's phone: short, plain text"),
    DASH("dash", "on DASH's small screen: two short sentences at most"),
    SCREEN("screen", "on the truck's dash screen: two short sentences at most"),
    VOICE("voice", "spoken aloud: one or two plain sentences, no lists");

    companion object {
        fun of(wire: String?): AskFrom = entries.firstOrNull { it.wire == wire } ?: PHONE
    }
}

/**
 * The lean agent loop for a small model. A short prompt, [tools] (six at most),
 * the last [keepHistory] messages and [maxRounds] tool rounds.
 */
class LeanTruckAgent(
    private val model: PhoneModel,
    private val tools: List<BrainTool>,
    private val clock: () -> Long = System::currentTimeMillis,
    private val maxRounds: Int = 3,
    private val keepHistory: Int = 6,
    private val toolChars: Int = 600,
) {
    fun prompt(from: AskFrom): String {
        val now = java.time.Instant.ofEpochMilli(clock()).atZone(java.time.ZoneId.systemDefault())
        val at = "%s %04d-%02d-%02d %02d:%02d".format(now.dayOfWeek.name.lowercase().replaceFirstChar(Char::uppercase),
            now.year, now.monthValue, now.dayOfMonth, now.hour, now.minute)
        return listOf(
            "You are Atlas, the truck's assistant, running on the owner's phone with no internet.",
            "Now: $at. Answer ${from.how}.",
            "Rules:",
            "- Use a tool for anything about the truck. Never make up readings. If a tool has nothing, say so.",
            "- You can only look. To lock, unlock or start the truck, tell them to use the Fob page in the DASH app.",
            "- You can't reach home, the internet, maps or the family's things. Say so if asked.",
            "- Short, plain answers.",
        ).joinToString("\n")
    }

    fun ask(question: String, history: List<BrainMsg> = emptyList(), from: AskFrom = AskFrom.PHONE): BrainAnswer {
        val q = question.trim().take(500)
        if (q.isEmpty()) return BrainAnswer("Ask something first.", emptyList(), ok = false)
        val msgs = mutableListOf(msg("system", prompt(from)))
        history.takeLast(keepHistory).forEach { msgs += msg(it.role, it.content.take(1000)) }
        msgs += msg("user", q)
        val used = mutableListOf<String>()
        repeat(maxRounds) { round ->
            // The last round gets no tools: the model has to answer with what it has.
            val offer = if (round == maxRounds - 1) emptyList() else tools
            val turn = when (val r = model.chat(msgs, offer)) {
                is ApiResult.Ok -> r.value
                is ApiResult.Err -> return BrainAnswer(r.words, used, ok = false)
            }
            if (turn.calls.isEmpty()) {
                return if (turn.text.isNotBlank()) BrainAnswer(turn.text, used) else BrainAnswer(BrainWords.EMPTY, used, ok = false)
            }
            msgs += turn.raw
            for (c in turn.calls) {
                val t = tools.firstOrNull { it.name == c.name }
                val out = if (t == null) """{"error":"There's no tool called ${c.name}."}"""
                else runCatching { t.run(c.args) }.getOrElse { """{"error":"${(it.message ?: "it failed").replace("\"", "'")}"}""" }
                if (t != null) used += t.name
                msgs += buildJsonObject {
                    put("role", "tool")
                    put("tool_call_id", c.id)
                    put("content", out.take(toolChars))
                }
            }
        }
        return BrainAnswer(BrainWords.TOO_LONG, used, ok = false)
    }

    private fun msg(role: String, content: String) = buildJsonObject {
        put("role", role)
        put("content", content)
    }
}

/** The six read-only truck tools, from what the app has heard (DASH over Bluetooth, the gateway) and truckd's fob status. */
object TruckTools {
    private val none = buildJsonObject {
        put("type", "object")
        putJsonObject("properties") {}
    }

    fun all(reports: () -> Reports, units: Units, fob: (() -> ApiResult<FobStatus>)?, clock: () -> Long = System::currentTimeMillis): List<BrainTool> {
        fun nothing(what: String) = "Nothing heard about $what yet. DASH or truckd hasn't sent it."
        fun lines(ls: List<Line>) = ls.joinToString("; ") { l -> "${l.label}: ${l.value}${if (l.warn.isNotEmpty()) " (${l.warn})" else ""}" }
        val out = mutableListOf(
            BrainTool("truck_gauges", "Engine and driving readings: coolant, oil, battery volts, fuel, range, speed, economy, tilt.", none) {
                val r = reports()
                val g = Atlas.gauges(r, units)
                val tilt = Atlas.tilt(r, clock())?.let { t -> "Tilt: ${t.pitchWords}, ${t.rollWords}${if (t.warnWords.isNotEmpty()) " (${t.warnWords})" else ""}" }
                if (g.isEmpty() && tilt == null) nothing("the engine") else listOfNotNull(lines(g).ifEmpty { null }, tilt).joinToString("; ") +
                    "; heard ${Atlas.linkWords(r, clock()).lowercase()}"
            },
            BrainTool("engine_codes", "Check-engine codes, what they mean, and whether to stop soon.", none) {
                val r = reports()
                val codes = Atlas.codes(r)
                if (codes.isEmpty()) {
                    if (r.frame("atlas", "dtc") != null) "No check-engine codes." else nothing("engine codes")
                } else codes.joinToString("; ") { c ->
                    "$c${r.codeWords[c]?.let { ": $it" } ?: ""}${if (Atlas.dtcUrgent(c)) " (stop soon)" else ""}"
                }
            },
            BrainTool("truck_position", "Where the truck is: latitude and longitude, and when that was heard.", none) {
                val r = reports()
                val g = r.frame("atlas", "gps") ?: return@BrainTool nothing("the position")
                val lat = g.num("lat")
                val lon = g.num("lon")
                if (lat == null || lon == null) nothing("the position")
                else "%.5f, %.5f".format(lat, lon) + (r.frameAtMs["atlas/gps"]?.let { ", heard ${ageWords((clock() - it) / 1000)}" } ?: "")
            },
            BrainTool("weather_here", "The weather at the truck from its own sensor: temperature, humidity, sky.", none) {
                val w = Atlas.trip(reports(), clock() / 1000, units).firstOrNull { it.label == "Weather" }
                w?.value?.ifEmpty { null } ?: nothing("the weather")
            },
            BrainTool("atlas_status", "Atlas itself: alerts (cooler, camera, theft, low battery), its battery, sync with home, mode.", none) {
                val r = reports()
                val alerts = r.sortedAlerts.take(5).joinToString("; ") { a -> "${Atlas.alertLevelWords(a.lvl)} ${Atlas.alertKindWords(a.kind)}: ${a.msg}" }
                val trip = lines(Atlas.trip(r, clock() / 1000, units).filter { it.label != "Weather" && it.label != "Position" })
                listOf(if (alerts.isEmpty()) "No alerts." else "Alerts: $alerts", trip).filter { it.isNotEmpty() }.joinToString(" ")
                    .ifEmpty { nothing("Atlas") }
            },
        )
        if (fob != null) {
            out += BrainTool("fob_status", "The remote-start fob module: its battery, last command, start schedule and pauses.", none) {
                when (val f = fob()) {
                    is ApiResult.Err -> "Fob status didn't load: ${f.words}"
                    is ApiResult.Ok -> listOfNotNull(
                        f.value.battery?.let { "Fob battery $it%" },
                        f.value.lastWords(clock() / 1000).ifEmpty { null },
                        if (f.value.schedule.isEmpty()) "No start schedule" else "Schedule: ${f.value.schedule.joinToString(", ") { it.words }}",
                        f.value.pauseWords.ifEmpty { null },
                    ).joinToString(". ")
                }
            }
        }
        return out
    }
}

/** A question truckd hands to this phone: from DASH, S.C.R.E.E.N or voice. */
data class TruckAsk(val id: String, val text: String, val from: AskFrom, val history: List<BrainMsg>, val hasAudio: Boolean = false)

/**
 * The phone's link to truckd's brain queue (A.T.L.A.S docs/api.md, "Offline brain").
 * The phone dials out: it long-polls GET /api/brain/next and posts each answer
 * back, so nothing on the phone listens on the truck network.
 */
class TruckdBrainLink(
    host: String,
    private val ownerToken: String,
    private val http: Http,
    /** GET a binary body (a question's audio). The default uses HttpURLConnection. */
    private val fetchBytes: (url: String, bearer: String) -> ByteArray? = ::getBytes,
) {
    private val base = truckdBase(host)

    /** A spoken question's audio (a 16 kHz WAV DASH or S.C.R.E.E.N recorded), for Whisper on this phone. */
    fun audio(id: String): ByteArray? = fetchBytes("$base/api/brain/audio/${java.net.URLEncoder.encode(id, "UTF-8")}", ownerToken)

    /** The next question, null when none came within [waitS], or Err when truckd isn't there. */
    fun next(waitS: Int = 25, model: String = ""): ApiResult<TruckAsk?> {
        val q = "wait=$waitS" + if (model.isNotBlank()) "&model=" + java.net.URLEncoder.encode(model, "UTF-8") else ""
        val r = http.send("GET", "$base/api/brain/next?$q", ownerToken, null)
        if (r.code == 204) return ApiResult.Ok(null, Path.LOCAL)
        if (r.code != 200) return ApiResult.Err(errorWords(r, "truckd"), r.code)
        val o = parseObject(r.body) ?: return ApiResult.Err("truckd sent an odd question", r.code)
        val id = o.str("id")?.takeIf { it.isNotBlank() } ?: return ApiResult.Err("truckd sent a question without an id", r.code)
        val history = o.arr("history")?.mapNotNull { el ->
            val m = el as? JsonObject ?: return@mapNotNull null
            val role = m.str("role")?.takeIf { it == "user" || it == "assistant" } ?: return@mapNotNull null
            BrainMsg(role, m.str("content") ?: return@mapNotNull null)
        } ?: emptyList()
        return ApiResult.Ok(TruckAsk(id, o.str("text") ?: "", AskFrom.of(o.str("from")), history, o.bool("audio") == true), Path.LOCAL)
    }

    /** `heard`: what Whisper made of a spoken question, so the screen can show it. */
    fun answer(id: String, a: BrainAnswer, heard: String? = null): ApiResult<Unit> {
        val body = buildJsonObject {
            put("id", id)
            put("text", a.text)
            if (heard != null) put("heard", heard)
            put("ok", a.ok)
            putJsonArray("tools") { a.tools.distinct().forEach { add(it) } }
        }
        val r = http.send("POST", "$base/api/brain/answer", ownerToken, body.toString())
        return if (r.code == 200 || r.code == 204) ApiResult.Ok(Unit, Path.LOCAL) else ApiResult.Err(errorWords(r, "truckd"), r.code)
    }
}

/**
 * One pass of the phone's brain loop: wait for a question from truckd, turn a
 * spoken one into words with [hear] (Whisper on this phone), answer it with
 * [answer], send the answer back. Ok(null): nothing came. Ok(words): what was
 * answered, for the notification. Err: truckd isn't there.
 */
fun serveOnce(
    link: TruckdBrainLink,
    answer: (TruckAsk) -> BrainAnswer,
    waitS: Int = 25,
    model: String = "",
    hear: ((ByteArray) -> ApiResult<String>)? = null,
): ApiResult<String?> {
    var ask = when (val n = link.next(waitS, model)) {
        is ApiResult.Err -> return n
        is ApiResult.Ok -> n.value ?: return ApiResult.Ok(null, Path.LOCAL)
    }
    if (ask.text.isBlank() && ask.hasAudio) {
        val heard = link.audio(ask.id)?.let { bytes -> hear?.invoke(bytes) }
        ask = when (heard) {
            is ApiResult.Ok -> ask.copy(text = heard.value)
            is ApiResult.Err -> { link.answer(ask.id, BrainAnswer(heard.words, emptyList(), ok = false)); return ApiResult.Ok("Couldn't hear a question from ${ask.from.wire}", Path.LOCAL) }
            null -> { link.answer(ask.id, BrainAnswer("The phone couldn't get the recording.", emptyList(), ok = false)); return ApiResult.Ok("Couldn't get a recording from truckd", Path.LOCAL) }
        }
    }
    val a = answer(ask)
    return when (val r = link.answer(ask.id, a, heard = if (ask.hasAudio) ask.text else null)) {
        is ApiResult.Err -> r
        is ApiResult.Ok -> ApiResult.Ok("Answered a question from ${ask.from.wire}", Path.LOCAL)
    }
}

/** GET a binary body with a bearer token; null when it fails. At most 4 MB. */
internal fun getBytes(url: String, bearer: String): ByteArray? {
    val c = runCatching { java.net.URI(url).toURL().openConnection() as java.net.HttpURLConnection }.getOrNull() ?: return null
    return try {
        c.connectTimeout = 3000
        c.readTimeout = 15_000
        c.instanceFollowRedirects = false
        c.setRequestProperty("Authorization", "Bearer $bearer")
        if (c.responseCode != 200) return null
        c.inputStream.use { input ->
            val out = java.io.ByteArrayOutputStream()
            val buf = ByteArray(16 * 1024)
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                out.write(buf, 0, n)
                if (out.size() > 4 * 1024 * 1024) return null
            }
            out.toByteArray()
        }
    } catch (e: java.io.IOException) {
        null
    } finally {
        c.disconnect()
    }
}
