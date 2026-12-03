package dash.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class TiltTest {
    @Test
    fun tilt_readsAttFrame() {
        var now = 1_000L
        val store = ReportStore { now }
        assertNull(Atlas.tilt(store.state.value, now))
        assertTrue(store.accept("""{"m":"atlas","t":"att","s":1,"p":-3.2,"r":12.5,"g":0.12,"w":2}""", Via.BLE))
        val t = Atlas.tilt(store.state.value, now)!!
        assertEquals("Nose down 3°", t.pitchWords)
        assertEquals("Leaning right 13°", t.rollWords)
        assertEquals(2, t.warn)
        assertEquals("Near the limit", t.warnWords)
        assertTrue(t.live)
        // Other Atlas frames keep coming, but tilt goes stale on its own.
        now = 7_000L
        store.accept("""{"m":"atlas","t":"sum","s":"Live"}""", Via.BLE)
        assertFalse(Atlas.tilt(store.state.value, now)!!.live)
        assertEquals("Tilt", Atlas.alertKindWords("tilt"))
    }

    @Test
    fun levelTilt_postsWithOwnerTokenOrGateway() {
        val calls = mutableListOf<String>()
        val t = Truckd("atlas.local", "owner", Http { m, u, b, body -> calls += "$m $u $b $body"; HttpReply(200, "{}") })
        assertTrue(t.levelTilt() is ApiResult.Ok)
        assertEquals("POST http://atlas.local:8080/api/tilt/level owner {}", calls.single())

        val local = Truckd("atlas.local", "o", Http { _, _, _, _ -> HttpReply(-1, "") })
        val gw = Gateway("https://dash.example", "g", Http { m, u, b, _ -> calls += "$m $u $b"; HttpReply(204, "") })
        val r = FallbackAtlas(local, gw).levelTilt() as ApiResult.Ok
        assertEquals(Path.GATEWAY, r.path)
        assertEquals("POST https://dash.example/api/v1/atlas/tilt/level g", calls.last())

        val refused = Truckd("atlas.local", "o", Http { _, _, _, _ -> HttpReply(403, """{"error":"owner token needed"}""") })
        assertEquals("owner token needed", (refused.levelTilt() as ApiResult.Err).words)
    }
}
