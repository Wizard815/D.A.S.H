package dash.core

import com.sun.net.httpserver.HttpServer
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.InetSocketAddress

/** Model servers by address: "down" ones don't answer at all. */
private class Brains(private val down: Set<String>, private val reply: (String, JsonObject) -> String) : Http {
    val asked = mutableListOf<String>()
    val toolNames = mutableMapOf<String, List<String>>()
    override fun send(method: String, url: String, bearer: String?, body: String?): HttpReply {
        val host = java.net.URI(url).host
        if (host in down) return HttpReply(-1, "")
        asked += host
        val req = parseObject(body ?: "{}")!!
        toolNames[host] = req["tools"]?.jsonArray?.map { it.jsonObject["function"]!!.jsonObject["name"]!!.jsonPrimitive.content } ?: emptyList()
        return HttpReply(200, """{"choices":[{"message":{"role":"assistant","content":"${reply(host, req)}"}}]}""")
    }
}

class BrainChainTest {
    private val store = ReportStore { 1_764_300_000_000L }.apply {
        accept("""{"m":"atlas","t":"gps","s":1,"lat":38.9,"lon":-106.9}""", Via.BLE)
        accept("""{"m":"atlas","t":"power","src":"house","tv":12.4,"hsoc":82,"hn":"Jackery","hin":45,"hout":18,"hh":31}""", Via.BLE)
        accept("""{"m":"atlas","t":"lights","n":["Bar","Rock"],"on":[1,0],"lock":"Bar off above 25 mph"}""", Via.BLE)
    }
    private val sources = listOf(
        BrainSource(BrainKind.HOME, "http://argos.home/v1", "a", "faith"),
        BrainSource(BrainKind.PHONE, "http://phone.local/v1", "p", ""),
        BrainSource(BrainKind.CLOUD, "https://cloud.example/api/v1", "c", "google/gemma-4-26b-a4b-it"),
    )
    private fun tools(rules: BrainRules) = { k: BrainKind ->
        BrainChain.toolsFor(k, TruckTools.all({ store.state.value }, Units.US, null) + ModTools.heard({ store.state.value }), rules)
    }

    @Test
    fun chain_homeFirst_thenPhone_thenCloudOnlyWhenAllowed() {
        val net = Brains(setOf("argos.home")) { host, _ -> "from $host" }
        val off = BrainRules(cloudOn = false)
        val a = BrainChain(sources, off, net, tools(off)).ask("battery?")
        assertEquals(BrainKind.PHONE, a.kind)
        assertEquals("from phone.local", a.answer.text)
        assertEquals(1, a.tried.size)

        val net2 = Brains(setOf("argos.home", "phone.local")) { host, _ -> "from $host" }
        val none = BrainChain(sources, off, net2, tools(off)).ask("battery?")
        assertNull("cloud is off: nobody answers", none.kind)
        assertFalse(none.answer.ok)
        assertTrue(none.answer.text.startsWith("No brain answered"))

        val on = BrainRules(cloudOn = true)
        val c = BrainChain(sources, on, net2, tools(on)).ask("battery?")
        assertEquals(BrainKind.CLOUD, c.kind)
        assertFalse("the cloud doesn't see the position by default", net2.toolNames["cloud.example"]!!.contains("truck_position"))
        assertTrue(net2.toolNames["cloud.example"]!!.contains("power_status"))
    }

    @Test
    fun chain_unsetSourcesAreSkipped() {
        val net = Brains(emptySet()) { _, _ -> "ok" }
        val a = BrainChain(listOf(BrainSource(BrainKind.HOME, "", "", "")), BrainRules(), net, tools(BrainRules())).ask("hi")
        assertEquals("No brain is set up. Add one in Settings, Truck brain.", a.answer.text)
    }

    @Test
    fun modTools_onlyForModsHeard() {
        val names = ModTools.heard({ store.state.value }).map { it.name }
        assertEquals(listOf("power_status", "lights_status"), names)
        val power = ModTools.heard({ store.state.value }).first().run(JsonObject(emptyMap()))
        assertTrue(power, power.contains("house battery 82% (Jackery)"))
        assertEquals("Bar on, Rock off. Lock: Bar off above 25 mph", ModTools.heard({ store.state.value })[1].run(JsonObject(emptyMap())))
        assertTrue(ModTools.heard({ Reports() }).isEmpty())
    }

    @Test
    fun brainMod_readsAsks_andSplitsAnswersInto240ByteFrames() {
        val ask = BrainMod.ask(Frame.parse("""{"m":"brain","t":"ask","id":"k7","from":"dash","q":"engine temp?"}""")!!)!!
        assertEquals("engine temp?", ask.q)
        assertEquals(AskFrom.DASH, ask.from)
        assertNull(BrainMod.ask(Frame.parse("""{"m":"brain","t":"ask","id":"k7","q":"  "}""")!!))

        val long = (1..120).joinToString(" ") { "word$it °F" }
        val frames = BrainMod.answerFrames("k7", BrainAnswer(long, emptyList()))
        assertTrue(frames.size in 2..6)
        frames.forEach { f -> assertTrue("${f.toByteArray().size} bytes", f.toByteArray().size <= 240); assertTrue(Frame.parse(f) != null) }
        assertEquals("""{"m":"brain","t":"ans","id":"k7","p":1,"n":1,"ok":1,"x":"Fine."}""", BrainMod.answerFrames("k7", BrainAnswer("Fine.", emptyList())).single())
        val cut = BrainMod.answerFrames("k7", BrainAnswer("x ".repeat(2000), emptyList()), maxParts = 2)
        assertEquals(2, cut.size)
        assertTrue(Frame.parse(cut.last())!!.str("x")!!.endsWith("…"))
    }

    @Test
    fun whisper_sendsTheWav_andReadsTheWords() {
        var got = 0
        val s = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        s.createContext("/inference") { ex ->
            got = ex.requestBody.readAllBytes().size
            val out = """{"text":" How hot is the engine? "}""".toByteArray()
            ex.sendResponseHeaders(200, out.size.toLong()); ex.responseBody.use { it.write(out) }
        }
        s.start()
        try {
            val wav = PhoneWhisper.wav(ShortArray(16_000))
            assertEquals(44 + 32_000, wav.size)
            val r = PhoneWhisper("http://127.0.0.1:${s.address.port}").transcribe(wav)
            assertEquals("How hot is the engine?", (r as ApiResult.Ok).value)
            assertTrue(got > wav.size)
        } finally { s.stop(0) }
        val down = PhoneWhisper("http://127.0.0.1:9").transcribe(ByteArray(10))
        assertEquals(PhoneWhisper.NOT_RUNNING, (down as ApiResult.Err).words)
    }

    @Test
    fun spokenQuestionFromTruckd_isTranscribedOnThePhone() {
        var answered: JsonObject? = null
        val net = object : Http {
            override fun send(method: String, url: String, bearer: String?, body: String?): HttpReply = when {
                url.contains("/api/brain/next") -> HttpReply(200, """{"id":"v1","text":"","from":"voice","audio":true}""")
                url.endsWith("/api/brain/answer") -> { answered = parseObject(body!!); HttpReply(204, "") }
                else -> HttpReply(404, "")
            }
        }
        val link = TruckdBrainLink("atlas.local", "owner", net) { url, _ -> if (url.endsWith("/api/brain/audio/v1")) ByteArray(100) else null }
        val r = serveOnce(link, { q -> BrainAnswer("You asked: ${q.text}", emptyList()) }, hear = { ApiResult.Ok("lights on?", Path.LOCAL) })
        assertEquals("Answered a question from voice", (r as ApiResult.Ok).value)
        assertEquals("You asked: lights on?", answered!!["text"]!!.jsonPrimitive.content)
        assertEquals("lights on?", answered!!["heard"]!!.jsonPrimitive.content)
    }
}
