package dash.core

import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Fake home: answers per host + path, records every call. */
private class FakeHome(private val answer: (String, String, String?) -> HttpReply) : Http {
    val calls = mutableListOf<Triple<String, String?, String?>>()
    override fun send(method: String, url: String, bearer: String?, body: String?): HttpReply {
        calls += Triple(url, bearer, body)
        val u = java.net.URI(url)
        return answer(u.host, u.path, body)
    }
}

class HomeModsTest {
    private fun run(tools: List<BrainTool>, name: String, question: String? = null): String =
        tools.first { it.name == name }.run(buildJsonObject { if (question != null) put("question", question) })

    private val glance = """{"up":12,"down":0,"pending":0,"notes":0,"services":[]}"""

    @Test
    fun mods_answerDirectly_withTheirOwnTokens() {
        val net = FakeHome { host, path, _ ->
            when ("$host$path") {
                "omi.lan/v1/dev/user/ask" -> HttpReply(200, """{"answer":"You said Friday.","sources":[]}""")
                "titan.lan/api/glance" -> HttpReply(200, glance)
                "faith.lan/api/chat" -> HttpReply(200, "data: {\"type\":\"conversation\",\"id\":\"c\"}\n\ndata: {\"type\":\"text\",\"delta\":\"Dentist \"}\n\ndata: {\"type\":\"done\",\"text\":\"Dentist at 3.\"}\n\n")
                else -> HttpReply(404, "")
            }
        }
        val gw = FakeHome { _, _, _ -> HttpReply(500, "") }
        val home = ModHomeLink(
            OmiHttp("http://omi.lan", "omi_dev_k", net, "America/Detroit"),
            TitanHttp("http://titan.lan", "glance", net),
            FaithHttp("http://faith.lan", "fapp_me", net),
            Gateway("https://gw.example", "gw", gw),
        )
        val tools = HomeTools.all(home)
        assertEquals("You said Friday.", run(tools, "omi_search", "when?"))
        assertEquals("All 12 up", run(tools, "homelab_status"))
        assertEquals("Dentist at 3.", run(tools, "ask_faith", "tomorrow?"))
        assertTrue("gateway not used while home answers", gw.calls.isEmpty())
        assertEquals(listOf("omi_dev_k", "glance", "fapp_me"), net.calls.map { it.second })
        assertTrue(net.calls[0].third!!.contains("\"timezone\":\"America/Detroit\""))
        assertTrue(net.calls[2].third!!.contains("\"spoken\":true"))
    }

    @Test
    fun awayFromHome_fallsBackToTheGateway() {
        val net = FakeHome { _, _, _ -> HttpReply(-1, "") }
        val gw = FakeHome { _, path, _ ->
            when (path) {
                "/api/v1/omi/ask" -> HttpReply(200, """{"answer":"From the gateway."}""")
                "/api/v1/faith/ask" -> HttpReply(200, """{"text":"Gateway FAITH."}""")
                "/api/v1/titan/glance" -> HttpReply(200, glance)
                else -> HttpReply(404, "")
            }
        }
        val tools = HomeTools.all(ModHomeLink(OmiHttp("http://omi.lan", "omi_dev_k", net), TitanHttp("http://titan.lan", "g", net), FaithHttp("http://faith.lan", "fapp_me", net), Gateway("https://gw.example", "gw", gw)))
        assertEquals("From the gateway.", run(tools, "omi_search", "q"))
        assertEquals("Gateway FAITH.", run(tools, "ask_faith", "q"))
        assertEquals("All 12 up", run(tools, "homelab_status"))
        assertTrue(gw.calls.all { it.second == "gw" })
    }

    @Test
    fun noGateway_andAway_saysHomeIsUnreachable() {
        val net = FakeHome { _, _, _ -> HttpReply(-1, "") }
        val tools = HomeTools.all(ModHomeLink(OmiHttp("http://omi.lan", "omi_dev_k", net), null, FaithHttp("http://faith.lan", "fapp_me", net), null))
        assertEquals(setOf("omi_search", "ask_faith"), tools.map { it.name }.toSet())
        assertEquals(HomeTools.AWAY, run(tools, "omi_search", "q"))
        assertEquals(HomeTools.AWAY, run(tools, "ask_faith", "q"))
    }

    @Test
    fun faith_neverConfirms_andSaysWhatWaits() {
        val net = FakeHome { _, path, _ ->
            assertFalse(path.contains("confirm") || path.contains("approvals"))
            HttpReply(200, "data: {\"type\":\"confirm\",\"id\":\"k\",\"summary\":\"turn on Porch light\"}\n\ndata: {\"type\":\"done\",\"text\":\"Tap Yes and I'll turn it on.\"}\n\n")
        }
        val tools = HomeTools.all(ModHomeLink(null, null, FaithHttp("http://faith.lan", "fapp_me", net), null))
        val a = run(tools, "ask_faith", "porch light on")
        assertEquals("Tap Yes and I'll turn it on. (Waiting for your yes in the FAITH app: turn on Porch light.)", a)
        assertEquals(1, net.calls.size)
    }

    @Test
    fun faithError_isShownAsIs() {
        val r = FaithHttp.readStream("data: {\"type\":\"error\",\"message\":\"FAITH can't reach Home Assistant.\"}\n\n")
        assertEquals("FAITH can't reach Home Assistant.", (r as ApiResult.Err).words)
    }

    @Test
    fun omiRefusedKey_isNotTheGatewaysJob() {
        val net = FakeHome { _, _, _ -> HttpReply(401, "") }
        val gw = FakeHome { _, _, _ -> HttpReply(200, """{"answer":"x"}""") }
        val tools = HomeTools.all(ModHomeLink(OmiHttp("http://omi.lan", "omi_dev_bad", net), null, null, Gateway("https://gw.example", "gw", gw)))
        assertTrue(run(tools, "omi_search", "q").contains("refused the key"))
        assertTrue(gw.calls.isEmpty())
    }

    @Test
    fun nothingSetUp_offersNoHomeTools() {
        assertEquals(null, ModHomeLink.of(null, null, null, null))
    }

    @Test
    fun faithCard_checksTheTokenToo() {
        var me = 200
        val net = FakeHome { _, path, _ -> if (path == "/api/health") HttpReply(200, "{}") else HttpReply(me, "{}") }
        assertEquals(true to "Answering", FaithHttp.status("http://faith.lan/", "", net))
        assertEquals(true to "Answering", FaithHttp.status("http://faith.lan", "fapp_me", net))
        assertEquals("http://faith.lan/api/me", net.calls.last().first)
        assertEquals("fapp_me", net.calls.last().second)
        me = 401
        assertEquals(false to FaithHttp.REFUSED, FaithHttp.status("http://faith.lan", "fapp_gone", net))
        val down = FakeHome { _, _, _ -> HttpReply(-1, "") }
        assertFalse(FaithHttp.status("http://faith.lan", "fapp_me", down).first)
    }
}
