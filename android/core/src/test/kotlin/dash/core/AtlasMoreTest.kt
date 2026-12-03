package dash.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AtlasMoreTest {
    @Test
    fun power_summaryMatchesTheDevice() {
        val store = ReportStore { 1_000L }
        assertNull(AtlasPower.summary(store.state.value))
        store.accept(
            """{"m":"atlas","t":"power","src":"house","run":0,"tv":12.4,"hv":12.9,"hsoc":82,"hin":45,"hout":18,"hh":31,"hn":"Jackery","rv":13.2,"rsoc":96,"w":0}""",
            Via.BLE,
        )
        assertEquals("Jackery 82%, solar 45 W, 31 h left" to false, AtlasPower.summary(store.state.value))
        val lines = AtlasPower.lines(store.state.value)
        assertEquals("Jackery", lines[1].label)
        assertEquals("In use", lines[1].warn)
        // As truckd sends it unplugged: no hv, name from its config.
        store.accept("""{"m":"atlas","t":"power","src":"reserve","tv":12.1,"hin":0,"hout":0,"hn":"Jackery","rv":13,"rsoc":40,"w":0}""", Via.BLE)
        assertEquals("Reserve pack 40%: shutting down soon" to true, AtlasPower.summary(store.state.value))
        assertEquals("Not connected", AtlasPower.lines(store.state.value)[1].value)
        store.accept("""{"m":"atlas","t":"power","src":"reserve","rsoc":9,"em":1,"eh":14,"w":3}""", Via.BLE)
        assertEquals("EMERGENCY: reserve 9%, about 14 h left" to true, AtlasPower.summary(store.state.value))
        val req = RemoteStart.request("ab".repeat(32), 1_000, nonce = "abcdefghijklmnop", what = RemoteStart.EMERGENCY)
        assertTrue(req.contains("\"c\":\"emergency\""))
        assertEquals(RemoteStart.sign("ab".repeat(32), "abcdefghijklmnop", 1_090, RemoteStart.EMERGENCY), req.substringAfter("\"sig\":\"").substringBefore("\""))
    }

    @Test
    fun lights_nullLevelIsOnOffOnly() {
        val f = Frame.parse("""{"m":"atlas","t":"lights","n":["Bar","Rock"],"on":[1,0],"lvl":[null,60],"lock":"Bar off above 25 mph"}""")
        val l = Lights.from(f)!!
        assertEquals(listOf("Bar", "Rock"), l.names)
        assertEquals(listOf(true, false), l.on)
        assertFalse(l.dimmable(0))
        assertTrue(l.dimmable(1))
        assertEquals("Bar off above 25 mph", l.lock)
        assertEquals("""{"ch":1,"on":1,"lvl":75}""", lightBody(1, true, 75))
        assertEquals("""{"ch":0,"on":0}""", lightBody(0, false, null))
    }

    @Test
    fun setLight_postsToTruckdOrGateway() {
        var seen = ""
        val http = Http { m, url, bearer, body ->
            seen = "$m $url $bearer $body"
            if (url.contains("gateway")) HttpReply(409, """{"error":"Bar stays off above 25 mph"}""")
            else HttpReply(200, """{"m":"atlas","t":"lights","n":["Bar"],"on":[1],"lvl":[null]}""")
        }
        val r = Truckd("atlas.local", "own", http).setLight(0, true, null)
        assertEquals("""POST http://atlas.local:8080/api/lights own {"ch":0,"on":1}""", seen)
        assertEquals(listOf(true), (r as ApiResult.Ok).value.on)
        val g = Gateway("https://gateway.example", "gw", http).setLight(0, true, null)
        assertEquals("Bar stays off above 25 mph", (g as ApiResult.Err).words)
    }

    @Test
    fun cams_skipOddIdsAndCheckTheJpeg() {
        val f = Frame.parse("""{"m":"atlas","t":"cams","c":[["front","Front"],["../x","Bad"],["under","Under"]]}""")
        assertEquals(listOf("front" to "Front", "under" to "Under"), cams(f))
        var url = ""
        val jpeg = byteArrayOf(0xFF.toByte(), 0xD8.toByte(), 0xFF.toByte(), 0)
        val t = Truckd("atlas.local", "own", { _, _, _, _ -> HttpReply(200, "") }, { u, _, _ -> url = u; 200 to jpeg })
        assertTrue(t.camSnapshot("front", 640) is ApiResult.Ok)
        assertEquals("http://atlas.local:8080/api/cam/front.jpg?w=640", url)
        assertTrue(t.camSnapshot("../etc", 640) is ApiResult.Err)
        val html = Truckd("atlas.local", "own", { _, _, _, _ -> HttpReply(200, "") }, { _, _, _ -> 200 to "<html>".toByteArray() })
        assertTrue(html.camSnapshot("front", 640) is ApiResult.Err)
    }

    @Test
    fun mesh_keepsNewestPositionAndSaysWhere() {
        val store = ReportStore { 1_000L }
        store.accept("""{"m":"atlas","t":"gps","lat":38.9,"lon":-106.95,"kph":0,"hdg":0}""", Via.BLE)
        store.accept("""{"m":"atlas","t":"node","id":"!a1","n":"Jess","lat":38.918,"lon":-106.975,"at":200,"snr":6.5,"bat":71,"hops":1}""", Via.BLE)
        store.accept("""{"m":"atlas","t":"node","id":"!a1","n":"Jess","lat":10.0,"lon":10.0,"at":100,"snr":1}""", Via.BLE)
        store.accept("""{"m":"atlas","t":"node","id":"!b2","n":"No fix","lat":0,"lon":0,"at":300}""", Via.BLE)
        val r = store.state.value
        assertEquals(1, r.nodes.size)
        val n = Mesh.sorted(r)[0]
        assertEquals(200L, n.at)
        val (lat, lon) = Mesh.truck(r)!!
        assertEquals("2.9 km NW", Mesh.where(lat, lon, n, Units.METRIC))
        assertEquals("1.8 mi NW", Mesh.where(lat, lon, n, Units.US))
        assertEquals("geo:38.918,-106.975?q=38.918,-106.975(Jess)", Mesh.geoUri(n))
        var nodes = emptyMap<String, MeshNode>()
        for (i in 0 until 20) nodes = MeshNode.put(nodes, MeshNode("n$i", "N$i", 1.0, 1.0, i.toLong(), null, null, null))
        assertEquals(MeshNode.KEEP, nodes.size)
        assertFalse("n0" in nodes)
    }

    @Test
    fun water_matchesTheDevice() {
        val store = ReportStore { 1_000L }
        assertNull(Water.summary(store.state.value, Units.US))
        store.accept("""{"m":"atlas","t":"water","n":["Camp"],"l":[13.6],"cap":[18.9],"c":[3.1],"dl":[2.4]}""", Via.BLE)
        assertEquals("Camp 3.6 gal (72%), about 2 days" to false, Water.summary(store.state.value, Units.US))
        assertEquals("13.6 L (72%)", Water.tanks(store.state.value.frame("atlas", "water"))[0].amount(Units.METRIC))
        store.accept("""{"m":"atlas","t":"water","n":["Camp","Grey"],"l":[8,4],"cap":[18.9,20],"c":[-0.6,null]}""", Via.BLE)
        assertEquals("Camp may freeze: 31°F" to true, Water.summary(store.state.value, Units.US))
    }
}
