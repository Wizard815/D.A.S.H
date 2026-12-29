package dash.core

import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/*
 * The DASH watch link (WATCH/docs/link.md): this phone and the watch talk
 * directly over Bluetooth, one JSON frame of at most 240 bytes per write or
 * notification.
 */
object WatchMod {
    enum class CallState(val word: String) { RING("ring"), ACTIVE("active"), END("end") }

    /** What the person tapped on the watch. */
    enum class CallDo { ANSWER, LOUD, DECLINE, SPEAKER }

    enum class Style(val word: String) { DARK("dark"), WHITE("white"), DIAL("dial") }

    data class Face(val style: Style = Style.DARK, val seconds: Boolean = true, val art: Boolean = true)

    private fun frame(type: String, body: JsonObjectBuilder.() -> Unit) =
        buildJsonObject { put("m", "phone"); put("t", type); body() }.toString()

    /** [offsetMin] is minutes east of UTC, daylight saving included. */
    fun time(unixSeconds: Long, offsetMin: Int) = frame("time") { put("ts", unixSeconds); put("off", offsetMin) }

    fun face(f: Face) = frame("face") { put("style", f.style.word); put("seconds", f.seconds); put("art", f.art) }

    fun call(state: CallState, who: String) = fit(who.clean().take(60)) { w -> frame("call") { put("state", state.word); put("who", w) } }

    fun message(from: String, text: String): String {
        val name = from.clean().take(40).dropHalfPair()
        val body = text.clean()
        return fit(if (body.length > 190) body.take(189).dropHalfPair() + "…" else body) { x -> frame("msg") { put("from", name); put("text", x) } }
    }

    fun callDo(f: Frame): CallDo? {
        if (f.m != "watch" || f.t != "call") return null
        return CallDo.entries.firstOrNull { it.name.lowercase() == f.str("do") }
    }

    fun battery(f: Frame): Int? = if (f.m == "watch" && f.t == "bat") f.num("pct")?.toInt()?.takeIf { it in 0..100 } else null

    fun hello(f: Frame) = f.m == "watch" && f.t == "hello"

    private fun String.clean() = replace(Regex("[\\s\\p{Cc}]+"), " ").trim()

    private fun String.dropHalfPair() = if (isNotEmpty() && last().isHighSurrogate()) dropLast(1) else this

    /** Shortens [text] until the whole frame fits, ending it with "…" when cut. */
    private fun fit(text: String, build: (String) -> String): String {
        var x = text.dropHalfPair()
        var out = build(x)
        while (out.toByteArray(Charsets.UTF_8).size > Frame.MAX_BYTES && x.isNotEmpty()) {
            x = x.removeSuffix("…").dropLast(4).dropHalfPair().trimEnd()
            out = build("$x…")
        }
        return out
    }
}
