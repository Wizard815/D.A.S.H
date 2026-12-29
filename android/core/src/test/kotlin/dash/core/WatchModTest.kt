package dash.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class WatchModTest {
    private fun parsed(text: String) = Frame.parse(text)!!

    @Test fun framesTheWatchReads() {
        assertEquals("""{"m":"phone","t":"time","ts":1798500000,"off":-300}""", WatchMod.time(1798500000, -300))
        assertEquals("""{"m":"phone","t":"face","style":"dial","seconds":false,"art":true}""",
            WatchMod.face(WatchMod.Face(WatchMod.Style.DIAL, seconds = false)))
        assertEquals("""{"m":"phone","t":"call","state":"ring","who":"Mom"}""", WatchMod.call(WatchMod.CallState.RING, "Mom"))
    }

    @Test fun longTextFitsOneFrame() {
        for (text in listOf("a".repeat(999), "é".repeat(999), "😀".repeat(999), "\"\\".repeat(999))) {
            val msg = WatchMod.message(text, text)
            assertTrue(msg.toByteArray().size <= Frame.MAX_BYTES)
            assertTrue(parsed(msg).str("text")!!.endsWith("…"))
            assertTrue(WatchMod.call(WatchMod.CallState.ACTIVE, text).toByteArray().size <= Frame.MAX_BYTES)
        }
        assertEquals("a b", parsed(WatchMod.message("x", "  a\n\tb ")).str("text"))
    }

    @Test fun whatTheWatchSends() {
        assertEquals(WatchMod.CallDo.LOUD, WatchMod.callDo(parsed("""{"m":"watch","t":"call","do":"loud"}""")))
        assertNull(WatchMod.callDo(parsed("""{"m":"watch","t":"call","do":"format"}""")))
        assertNull(WatchMod.callDo(parsed("""{"m":"atlas","t":"call","do":"answer"}""")))
        assertEquals(64, WatchMod.battery(parsed("""{"m":"watch","t":"bat","pct":64}""")))
        assertNull(WatchMod.battery(parsed("""{"m":"watch","t":"bat","pct":640}""")))
        assertTrue(WatchMod.hello(parsed("""{"m":"watch","t":"hello"}""")))
    }
}
