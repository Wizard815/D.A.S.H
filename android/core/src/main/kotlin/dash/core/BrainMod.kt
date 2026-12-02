package dash.core

import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/*
 * The Brain mod (docs/mods/brain.md): DASH asks this phone's truck brain
 * directly over Bluetooth, without Atlas. dash-mod v1 frames, 240 bytes at most.
 *
 *   DASH -> phone  {"m":"brain","t":"ask","id":"k7","from":"dash","q":"engine temp?"}
 *   phone -> DASH  {"m":"brain","t":"ans","id":"k7","p":1,"n":2,"ok":1,"x":"Coolant is 205 °F..."}
 *
 * A long answer goes in parts (`p` of `n`), each frame within 240 bytes.
 */
object BrainMod {
    data class Ask(val id: String, val q: String, val from: AskFrom)

    fun ask(f: Frame): Ask? {
        if (f.m != "brain" || f.t != "ask") return null
        val id = f.str("id")?.takeIf { it.isNotBlank() && it.length <= 16 } ?: return null
        val q = f.str("q")?.trim()?.takeIf { it.isNotEmpty() } ?: return null
        return Ask(id, q, AskFrom.of(f.str("from") ?: "dash"))
    }

    /** The answer as frames for DASH, each at most [max] bytes of UTF-8. At most [maxParts] parts; the rest is cut with "…". */
    fun answerFrames(id: String, a: BrainAnswer, max: Int = Frame.MAX_BYTES, maxParts: Int = 6): List<String> {
        fun frame(p: Int, n: Int, x: String) = buildJsonObject {
            put("m", "brain"); put("t", "ans"); put("id", id); put("p", p); put("n", n); put("ok", if (a.ok) 1 else 0); put("x", x)
        }.toString()
        val text = a.text.replace(Regex("\\s+"), " ").trim().ifEmpty { "No answer." }
        val parts = mutableListOf<String>()
        var rest = text
        while (rest.isNotEmpty() && parts.size < maxParts) {
            var cut = rest.length
            while (cut > 0 && frame(99, 99, rest.substring(0, cut)).toByteArray().size > max) cut = (cut * 9 / 10).coerceAtMost(cut - 1)
            if (cut < rest.length) rest.lastIndexOf(' ', cut).takeIf { it > cut / 2 }?.let { cut = it }
            parts += rest.substring(0, cut).trim()
            rest = rest.substring(cut).trim()
        }
        if (rest.isNotEmpty()) {
            var last = parts.removeAt(parts.size - 1).trimEnd() + "…"
            while (frame(99, 99, last).toByteArray().size > max) last = last.dropLast(2).trimEnd() + "…"
            parts += last
        }
        return parts.mapIndexed { i, x -> frame(i + 1, parts.size, x) }
    }
}
