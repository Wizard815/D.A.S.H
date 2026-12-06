package dash.core

import kotlinx.serialization.json.JsonObject

/*
 * Where the truck brain's answers come from (docs/app/offline-brain.md, "Brain sources").
 * Any OpenAI-compatible endpoint works: Argos at home, this phone's llama-server,
 * OpenRouter or another cloud API.
 */

enum class BrainKind(val words: String) {
    /** Argos at home: the big models. Reached on home Wi-Fi, or over the internet if you expose it. */
    HOME("home (Argos)"),

    /** llama-server in Termux on this phone. No data used. */
    PHONE("this phone"),

    /** OpenRouter or another cloud API, over the phone's 4G. Only when the others fail. */
    CLOUD("the cloud"),
}

/** One brain source. Blank url: not set up. */
data class BrainSource(val kind: BrainKind, val url: String, val key: String, val model: String) {
    val configured: Boolean get() = url.isNotBlank() && (kind == BrainKind.PHONE || model.isNotBlank())
}

/** What the owner allows. */
data class BrainRules(
    /** Use the cloud at all (it costs money and sends the question out). */
    val cloudOn: Boolean = false,
    /** Let a cloud model see where the truck is. Off: the position tool isn't offered to the cloud. */
    val cloudSeesPosition: Boolean = false,
)

/** Which source answered, and the answer. */
data class ChainAnswer(val answer: BrainAnswer, val kind: BrainKind?, val tried: List<String>)

/**
 * Tries the sources in order: home, then this phone, then (only when allowed)
 * the cloud as the emergency way out. A source is skipped when it isn't set up
 * or doesn't answer at all; an answer with `ok: false` from a working model
 * (too many steps, say) is returned as it is, not retried elsewhere.
 *
 * Small models (this phone) get the lean loop. Bigger ones (home, cloud) get a
 * few more rounds; the tools are the same read-only truck tools either way.
 */
class BrainChain(
    private val sources: List<BrainSource>,
    private val rules: BrainRules,
    private val http: Http,
    private val tools: (BrainKind) -> List<BrainTool>,
    private val clock: () -> Long = System::currentTimeMillis,
) {
    fun ask(question: String, history: List<BrainMsg> = emptyList(), from: AskFrom = AskFrom.PHONE): ChainAnswer {
        val tried = mutableListOf<String>()
        val order = listOf(BrainKind.HOME, BrainKind.PHONE, BrainKind.CLOUD)
        for (kind in order) {
            if (kind == BrainKind.CLOUD && !rules.cloudOn) continue
            val s = sources.firstOrNull { it.kind == kind && it.configured } ?: continue
            val model = PhoneModel(s.url, s.key, s.model, http)
            val small = kind == BrainKind.PHONE
            val agent = LeanTruckAgent(model, tools(kind), clock, maxRounds = if (small) 3 else 5, keepHistory = if (small) 6 else 12)
            val a = agent.ask(question, history, from)
            // Nothing answered there (not running, no network, refused key): try the next one.
            if (!a.ok && a.text in setOf(BrainWords.NOT_RUNNING, BrainWords.KEY)) {
                tried += "${kind.words}: ${a.text}"
                continue
            }
            return ChainAnswer(a, kind, tried)
        }
        val why = if (tried.isEmpty()) "No brain is set up. Add one in Settings, Truck brain." else "No brain answered. " + tried.joinToString(" ")
        return ChainAnswer(BrainAnswer(why, emptyList(), ok = false), null, tried)
    }

    companion object {
        /**
         * The cloud never gets the home tools (Omi, T.I.T.A.N, FAITH), and
         * doesn't get the position unless the owner allowed it.
         */
        fun toolsFor(kind: BrainKind, all: List<BrainTool>, rules: BrainRules): List<BrainTool> {
            if (kind != BrainKind.CLOUD) return all
            val noHome = all.filter { it.name !in HomeTools.NAMES }
            return if (rules.cloudSeesPosition) noHome else noHome.filter { it.name != "truck_position" && it.name != "mesh_friends" }
        }
    }
}

/** Read tools a mod brings when it has been heard (docs/mods/atlas-more.md). Only heard mods add tools, so a small model sees few. */
object ModTools {
    private val none = JsonObject(mapOf("type" to kotlinx.serialization.json.JsonPrimitive("object"), "properties" to JsonObject(emptyMap())))

    fun heard(reports: () -> Reports, clock: () -> Long = System::currentTimeMillis): List<BrainTool> {
        val r = reports()
        val out = mutableListOf<BrainTool>()
        if (r.frame("atlas", "power") != null) out += BrainTool("power_status", "Power mod: which supply runs Atlas, the house battery's charge, solar in and power out.", none) {
            val p = reports().frame("atlas", "power") ?: return@BrainTool "No power report yet."
            listOfNotNull(
                p.str("src")?.let { "Running on ${Atlas.powerSource(it)}" },
                p.num("tv")?.let { "truck battery ${Atlas.volts(it)}" },
                p.num("hsoc")?.let { "house battery ${it.toInt()}%${p.str("hn")?.let { n -> " ($n)" } ?: ""}" },
                p.num("hin")?.let { "${it.toInt()} W in" },
                p.num("hout")?.let { "${it.toInt()} W out" },
                p.num("hh")?.let { "about ${it.toInt()} h left" },
            ).joinToString(", ")
        }
        if (r.frame("atlas", "lights") != null) out += BrainTool("lights_status", "Lights mod: which lights are on and how bright. Look only; switch them on the Atlas page.", none) {
            val l = reports().frame("atlas", "lights") ?: return@BrainTool "No lights report yet."
            val names = l.fields.arr("n")?.map { (it as? kotlinx.serialization.json.JsonPrimitive)?.content ?: "?" } ?: emptyList()
            val on = l.fields.arr("on")?.map { (it as? kotlinx.serialization.json.JsonPrimitive)?.content == "1" } ?: emptyList()
            val list = names.mapIndexed { i, n -> "$n ${if (on.getOrNull(i) == true) "on" else "off"}" }.joinToString(", ")
            list + (l.str("lock")?.let { ". Lock: $it" } ?: "")
        }
        if (r.frame("atlas", "node") != null) out += BrainTool("mesh_friends", "Mesh mod: the last friend heard on Meshtastic, where they were and when.", none) {
            val n = reports().frame("atlas", "node") ?: return@BrainTool "No mesh friends heard yet."
            val who = n.str("n") ?: n.str("id") ?: "someone"
            val at = n.long("at")?.let { ", ${ageWords(clock() / 1000 - it)}" } ?: ""
            val pos = if (n.num("lat") != null && n.num("lon") != null) " at %.4f, %.4f".format(n.num("lat"), n.num("lon")) else ""
            "$who$pos$at" + (n.num("bat")?.let { ", their battery ${it.toInt()}%" } ?: "")
        }
        return out
    }
}
