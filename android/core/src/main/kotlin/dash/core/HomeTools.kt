package dash.core

import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import kotlinx.serialization.json.putJsonArray
import kotlinx.serialization.json.putJsonObject

/**
 * "Call back home": tools the truck brain can use to ask your own servers.
 * They go through the app's mods first (Omi, T.I.T.A.N, FAITH: ModHomeLink)
 * and through your gateway (docs/app/gateway-api.md, "Home tools") when the
 * phone can't reach home or a mod isn't set up.
 *
 * - Read-only. FAITH may want to change something; the gateway never says yes
 *   for you, so the answer only tells you to confirm it in the FAITH app.
 * - Only your own view: FAITH and Omi are asked as you, never as the
 *   household, and nothing here reaches the family.
 * - Never offered to the cloud model (BrainChain.toolsFor), and a tool is
 *   offered only when a mod or the gateway can reach its service.
 */
interface HomeLink {
    /** The tools this link can serve. */
    val offers: Set<String> get() = HomeTools.NAMES

    /** Omi: a question about your own conversations and memories. */
    fun omiAsk(question: String): ApiResult<String>

    /** T.I.T.A.N: the homelab board. */
    fun glance(): ApiResult<Glance>

    /** FAITH: a question answered as you. */
    fun faithAsk(question: String): ApiResult<String>
}

object HomeTools {
    /** Names of the tools that call home; the cloud never gets them. */
    val NAMES = setOf("omi_search", "homelab_status", "ask_faith")

    /** A small model's context is small: keep each answer short. */
    const val MAX_ANSWER = 700

    const val AWAY = "Home isn't reachable right now (no internet, or home and the gateway don't answer). Answer from the truck tools, or say you can't check home."

    private fun question(what: String): JsonObject = buildJsonObject {
        put("type", "object")
        putJsonObject("properties") {
            putJsonObject("question") {
                put("type", "string")
                put("description", what)
            }
        }
        putJsonArray("required") { add(kotlinx.serialization.json.JsonPrimitive("question")) }
    }

    private val none = buildJsonObject {
        put("type", "object")
        putJsonObject("properties") {}
    }

    private fun q(args: JsonObject): String = args.str("question")?.trim()?.take(400).orEmpty()

    private fun words(r: ApiResult<String>, who: String): String = when (r) {
        is ApiResult.Ok -> r.value.trim().ifEmpty { "$who had nothing to say." }.let { if (it.length > MAX_ANSWER) it.take(MAX_ANSWER - 1) + "…" else it }
        is ApiResult.Err -> if (r.code < 0 || r.code == 502 || r.code == 503 || r.code == 504) AWAY else "$who: ${r.words}"
    }

    fun all(home: HomeLink): List<BrainTool> = listOf(
        BrainTool("omi_search", "Search the owner's own Omi conversations and memories (what they said, heard or planned). Ask a full question.", question("The question, e.g. what did I say about the cooler?")) { a ->
            val qq = q(a)
            if (qq.isEmpty()) "Ask a question." else words(home.omiAsk(qq), "Omi")
        },
        BrainTool("homelab_status", "The home lab from T.I.T.A.N: which services are up or down at home.", none) {
            when (val g = home.glance()) {
                is ApiResult.Ok -> g.value.summary + g.value.downList.take(5).joinToString("") { "; ${it.name}: ${it.words}" }
                is ApiResult.Err -> words(ApiResult.Err(g.words, g.code), "T.I.T.A.N")
            }
        },
        BrainTool("ask_faith", "Ask FAITH, the owner's home assistant: their calendar, tasks, notes and the house. Read only; changes must be confirmed in the FAITH app.", question("The question for FAITH")) { a ->
            val qq = q(a)
            if (qq.isEmpty()) "Ask a question." else words(home.faithAsk(qq), "FAITH")
        },
    ).filter { it.name in home.offers }
}
