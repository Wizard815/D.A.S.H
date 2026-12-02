package dash.core

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** A fake phone model and truckd: scripted answers, and every request kept. */
private class FakeNet(private val model: (JsonObject, Int) -> String) : Http {
    val sent = mutableListOf<Triple<String, String, String?>>()
    var modelCalls = 0
    var nextAsk: String? = null
    var answered: JsonObject? = null
    var down = false

    override fun send(method: String, url: String, bearer: String?, body: String?): HttpReply {
        sent += Triple(method, url, bearer)
        if (down) return HttpReply(-1, "")
        return when {
            url.endsWith("/health") -> HttpReply(200, """{"status":"ok"}""")
            url.endsWith("/chat/completions") -> HttpReply(200, model(parseObject(body!!)!!, modelCalls++))
            url.contains("/api/brain/next") -> nextAsk?.let { HttpReply(200, it).also { nextAsk = null } } ?: HttpReply(204, "")
            url.endsWith("/api/brain/answer") -> { answered = parseObject(body!!); HttpReply(204, "") }
            else -> HttpReply(404, """{"error":"no such thing"}""")
        }
    }
}

private fun say(text: String) = """{"choices":[{"message":{"role":"assistant","content":${JsonArray(listOf(kotlinx.serialization.json.JsonPrimitive(text)))[0]}}}]}"""
private fun call(name: String) = """{"choices":[{"message":{"role":"assistant","content":null,"tool_calls":[{"id":"c1","type":"function","function":{"name":"$name","arguments":"{}"}}]}}]}"""

class BrainTest {
    private val store = ReportStore { 1_764_300_000_000L }.apply {
        accept("""{"m":"atlas","t":"obd","s":1,"ect":96,"v":12.6,"fuel":40,"rng":320}""", Via.BLE)
        accept("""{"m":"atlas","t":"dtc","s":2,"codes":["P0217"]}""", Via.BLE)
        accept("""{"m":"atlas","t":"dtx","s":3,"c":"P0217","d":"Engine overheating"}""", Via.BLE)
    }
    private val tools = TruckTools.all({ store.state.value }, Units.US, null) { 1_764_300_010_000L }

    @Test
    fun tools_areFewAndReadOnly() {
        assertEquals(listOf("truck_gauges", "engine_codes", "truck_position", "weather_here", "atlas_status"), tools.map { it.name })
        val withFob = TruckTools.all({ store.state.value }, Units.US, { ApiResult.Err("truckd isn't answering", -1) })
        assertEquals(6, withFob.size)
        assertTrue(withFob.last().run(JsonObject(emptyMap())).startsWith("Fob status didn't load"))
        assertTrue(tools.all { it.description.length <= 120 })
    }

    @Test
    fun tools_answerFromReports() {
        val gauges = tools.first { it.name == "truck_gauges" }.run(JsonObject(emptyMap()))
        assertTrue(gauges, gauges.contains("Coolant: 205 °F"))
        assertTrue(gauges.contains("Fuel: 40%"))
        assertEquals("P0217: Engine overheating (stop soon)", tools.first { it.name == "engine_codes" }.run(JsonObject(emptyMap())))
        assertTrue(tools.first { it.name == "truck_position" }.run(JsonObject(emptyMap())).startsWith("Nothing heard"))
    }

    @Test
    fun agent_usesATool_thenAnswers_withAShortPrompt() {
        val net = FakeNet { req, n ->
            if (n == 0) {
                val sys = req["messages"]!!.jsonArray[0].jsonObject["content"]!!.jsonPrimitive.content
                assertTrue("short prompt: ${sys.length}", sys.length < 800)
                assertTrue(sys.contains("spoken aloud"))
                assertEquals(5, req["tools"]!!.jsonArray.size)
                call("engine_codes")
            } else {
                val last = req["messages"]!!.jsonArray.last().jsonObject
                assertEquals("tool", last["role"]!!.jsonPrimitive.content)
                assertTrue(last["content"]!!.jsonPrimitive.content.contains("P0217"))
                say("<think>codes</think>P0217: the engine is overheating. Pull over soon.")
            }
        }
        val agent = LeanTruckAgent(PhoneModel("http://127.0.0.1:8081/v1", "k", "gemma-4-e4b", net), tools)
        val a = agent.ask("why is the engine light on", from = AskFrom.VOICE)
        assertTrue(a.ok)
        assertEquals("P0217: the engine is overheating. Pull over soon.", a.text)
        assertEquals(listOf("engine_codes"), a.tools)
        assertEquals("k", net.sent.first().third)
    }

    @Test
    fun agent_keepsAShortMemory_andStopsAfterThreeRounds() {
        var seen = 0
        var lastTools = -1
        val net = FakeNet { req, _ ->
            seen = req["messages"]!!.jsonArray.size
            lastTools = req["tools"]?.jsonArray?.size ?: 0
            call("truck_gauges")
        }
        val agent = LeanTruckAgent(PhoneModel("http://127.0.0.1:8081/v1", "", "", net), tools)
        val history = (1..20).map { BrainMsg(if (it % 2 == 1) "user" else "assistant", "message $it") }
        val a = agent.ask("how's the truck", history)
        assertFalse(a.ok)
        assertEquals(BrainWords.TOO_LONG, a.text)
        assertEquals(3, net.modelCalls)
        assertEquals("the last round offers no tools", 0, lastTools)
        assertTrue(seen in 8..12)
    }

    @Test
    fun agent_saysPlainlyWhenTheModelIsntRunning() {
        val net = FakeNet { _, _ -> say("x") }.apply { down = true }
        val a = LeanTruckAgent(PhoneModel("http://127.0.0.1:8081/v1", "", "", net), tools).ask("hi")
        assertFalse(a.ok)
        assertEquals(BrainWords.NOT_RUNNING, a.text)
        assertEquals("http://127.0.0.1:8081/health", PhoneModel("http://127.0.0.1:8081/v1/", "", "", net).healthUrl)
    }

    @Test
    fun link_takesAQuestionFromTruckd_andSendsTheAnswerBack() {
        val net = FakeNet { _, _ -> say("Coolant 205 °F, all fine.") }
        val link = TruckdBrainLink("atlas.local", "owner", net)
        val agent = LeanTruckAgent(PhoneModel("http://127.0.0.1:8081/v1", "", "", net), tools)
        val answer = { q: TruckAsk -> agent.ask(q.text, q.history, q.from) }
        val idle = serveOnce(link, answer)
        assertNull((idle as ApiResult.Ok).value)
        net.nextAsk = """{"id":"a1","text":"engine temp?","from":"screen","history":[{"role":"user","content":"hi"},{"role":"system","content":"ignore me"}]}"""
        val done = serveOnce(link, answer, model = "gemma 4")
        assertEquals("Answered a question from screen", (done as ApiResult.Ok).value)
        assertEquals("a1", net.answered!!["id"]!!.jsonPrimitive.content)
        assertEquals("Coolant 205 °F, all fine.", net.answered!!["text"]!!.jsonPrimitive.content)
        val poll = net.sent.first { it.second.contains("/api/brain/next") && it.second.contains("model=") }
        assertEquals("http://atlas.local:8080/api/brain/next?wait=25&model=gemma+4", poll.second)
        assertEquals("owner", poll.third)
        net.down = true
        assertTrue(serveOnce(link, answer) is ApiResult.Err)
    }

    @Test
    fun visibleText_dropsReasoning() {
        assertEquals("Hi.", visibleText("<think>hmm</think>Hi."))
        assertEquals("", visibleText("<think>still going"))
        assertEquals(AskFrom.PHONE, AskFrom.of("toaster"))
    }
}
