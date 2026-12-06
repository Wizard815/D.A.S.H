package dash.core

import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** A fake gateway: records what was asked, answers per path. */
private class FakeGateway(private val answer: (String, String?) -> HttpReply) : Http {
    val calls = mutableListOf<Triple<String, String?, String?>>()
    override fun send(method: String, url: String, bearer: String?, body: String?): HttpReply {
        calls += Triple(url, bearer, body)
        return answer(java.net.URI(url).path, body)
    }
}

class HomeToolsTest {
    private fun run(tools: List<BrainTool>, name: String, question: String? = null): String =
        tools.first { it.name == name }.run(buildJsonObject { if (question != null) put("question", question) })

    @Test
    fun homeTools_goThroughTheGatewayWithItsToken() {
        val net = FakeGateway { path, _ ->
            when (path) {
                "/api/v1/omi/ask" -> HttpReply(200, """{"answer":"You said to buy ice for the cooler on Friday."}""")
                "/api/v1/faith/ask" -> HttpReply(200, """{"text":"Dentist at 3 PM tomorrow."}""")
                "/api/v1/titan/glance" -> HttpReply(200, """{"up":11,"down":1,"pending":0,"notes":0,"down_list":[{"name":"Plex","detail":"","cause":""}],"services":[]}""")
                else -> HttpReply(404, "")
            }
        }
        val tools = HomeTools.all(Gateway("https://gw.example", "gw-token", net))
        assertEquals(HomeTools.NAMES, tools.map { it.name }.toSet())
        assertEquals("You said to buy ice for the cooler on Friday.", run(tools, "omi_search", "what about the cooler?"))
        assertEquals("Dentist at 3 PM tomorrow.", run(tools, "ask_faith", "what's tomorrow?"))
        assertTrue(run(tools, "homelab_status"), run(tools, "homelab_status").startsWith("Plex is down"))
        assertTrue("only the gateway token leaves the phone", net.calls.all { it.second == "gw-token" && it.first.startsWith("https://gw.example/") })
        assertTrue(net.calls.first().third!!.contains("\"question\":\"what about the cooler?\""))
    }

    @Test
    fun homeTools_awayFromInternet_sayHomeIsUnreachable() {
        val tools = HomeTools.all(Gateway("https://gw.example", "t", FakeGateway { _, _ -> HttpReply(-1, "") }))
        assertEquals(HomeTools.AWAY, run(tools, "omi_search", "anything"))
        assertEquals(HomeTools.AWAY, run(tools, "homelab_status"))
        assertEquals(HomeTools.AWAY, run(tools, "ask_faith", "anything"))
    }

    @Test
    fun faith_changeWaitsForYesInTheApp_andLongAnswersAreCut() {
        val long = "x".repeat(5000)
        val tools = HomeTools.all(Gateway("https://gw.example", "t", FakeGateway { path, _ ->
            if (path.endsWith("faith/ask")) HttpReply(200, """{"text":"I can turn on the porch light.","needs_yes":"porch light on"}""")
            else HttpReply(200, """{"answer":"$long"}""")
        }))
        val f = run(tools, "ask_faith", "porch light on")
        assertTrue(f, f.contains("Waiting for your yes in the FAITH app"))
        assertEquals(HomeTools.MAX_ANSWER, run(tools, "omi_search", "q").length)
        assertEquals("Ask a question.", run(tools, "omi_search", " "))
    }

    @Test
    fun cloud_neverGetsHomeTools() {
        val home = HomeTools.all(Gateway("https://gw.example", "t", FakeGateway { _, _ -> HttpReply(200, "{}") }))
        val store = ReportStore { 1_764_300_000_000L }
        val all = TruckTools.all({ store.state.value }, Units.US, null) + home
        for (rules in listOf(BrainRules(cloudOn = true), BrainRules(cloudOn = true, cloudSeesPosition = true))) {
            val cloud = BrainChain.toolsFor(BrainKind.CLOUD, all, rules).map { it.name }
            assertFalse(cloud.any { it in HomeTools.NAMES })
        }
        for (k in listOf(BrainKind.HOME, BrainKind.PHONE)) {
            assertTrue(BrainChain.toolsFor(k, all, BrainRules()).map { it.name }.containsAll(HomeTools.NAMES))
        }
    }
}
