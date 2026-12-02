package dash.core

import kotlinx.serialization.json.JsonPrimitive
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URI

/** An HTTP answer. `code` is -1 when nothing answered (no route, timeout). */
data class HttpReply(val code: Int, val body: String)

/** The one way the app does HTTP, so tests can use a fake. */
fun interface Http {
    fun send(method: String, url: String, bearer: String?, body: String?): HttpReply
}

/** Plain HttpURLConnection: works on Android and on the JVM, no extra library. */
class UrlConnectionHttp(private val connectMs: Int = 3000, private val readMs: Int = 8000) : Http {
    override fun send(method: String, url: String, bearer: String?, body: String?): HttpReply {
        val c = try {
            URI(url).toURL().openConnection() as HttpURLConnection
        } catch (e: Exception) {
            return HttpReply(-1, "")
        }
        return try {
            c.requestMethod = method
            c.connectTimeout = connectMs
            c.readTimeout = readMs
            c.instanceFollowRedirects = false // never send a token on to somewhere else
            c.setRequestProperty("Accept", "application/json")
            if (bearer != null) c.setRequestProperty("Authorization", "Bearer $bearer")
            if (body != null) {
                c.doOutput = true
                c.setRequestProperty("Content-Type", "application/json")
                c.outputStream.use { it.write(body.toByteArray(Charsets.UTF_8)) }
            }
            val code = c.responseCode
            val stream = if (code >= 400) c.errorStream else c.inputStream
            val text = stream?.use { s -> s.readBytes().take(256 * 1024).toByteArray().toString(Charsets.UTF_8) } ?: ""
            HttpReply(code, text)
        } catch (e: IOException) {
            HttpReply(-1, "")
        } finally {
            c.disconnect()
        }
    }
}

/** For pictures: GET with a bearer token, the body as bytes (at most `max`). */
fun interface BytesHttp {
    fun get(url: String, bearer: String?, max: Int): Pair<Int, ByteArray>
}

class UrlConnectionBytes(private val connectMs: Int = 3000, private val readMs: Int = 8000) : BytesHttp {
    override fun get(url: String, bearer: String?, max: Int): Pair<Int, ByteArray> {
        val c = try {
            URI(url).toURL().openConnection() as HttpURLConnection
        } catch (e: Exception) {
            return -1 to ByteArray(0)
        }
        return try {
            c.connectTimeout = connectMs
            c.readTimeout = readMs
            c.instanceFollowRedirects = false
            if (bearer != null) c.setRequestProperty("Authorization", "Bearer $bearer")
            val code = c.responseCode
            val stream = if (code >= 400) c.errorStream else c.inputStream
            code to (stream?.use { s -> readUpTo(s, max) } ?: ByteArray(0))
        } catch (e: IOException) {
            -1 to ByteArray(0)
        } finally {
            c.disconnect()
        }
    }
}

/** InputStream.readNBytes needs Android 13; this works everywhere. */
private fun readUpTo(s: java.io.InputStream, max: Int): ByteArray {
    val out = java.io.ByteArrayOutputStream()
    val buf = ByteArray(8192)
    while (out.size() < max) {
        val n = s.read(buf, 0, minOf(buf.size, max - out.size()))
        if (n < 0) break
        out.write(buf, 0, n)
    }
    return out.toByteArray()
}

/** Which way a request went. */
enum class Path(val words: String) {
    LOCAL("on the local network"),
    GATEWAY("through the gateway"),
}

sealed interface ApiResult<out T> {
    data class Ok<T>(val value: T, val path: Path) : ApiResult<T>

    /** `words` says what happened and what to do. `noReply`: nothing answered. */
    data class Err(val words: String, val code: Int, val noReply: Boolean = code < 0) : ApiResult<Nothing>
}

/** Atlas's owner tools: the fob module's status and commands. */
interface AtlasOwner {
    fun fobStatus(): ApiResult<FobStatus>

    /** Send one command. The same nonce is reused if it is retried another way. */
    fun fobCommand(cmd: FobCommand, nonce: String, exp: Long): ApiResult<String>

    /** Level here: truckd zeroes the tilt sensor's mount offset. Only when parked on flat ground. */
    fun levelTilt(): ApiResult<String>

    /** Lights: one channel on or off, with a level for dimmable ones. Answers with the new state. */
    fun setLight(ch: Int, on: Boolean, level: Int?): ApiResult<Lights> = ApiResult.Err("Lights aren't set up", 0, noReply = false)

    /** A trail cam snapshot (baseline JPEG). */
    fun camSnapshot(id: String, width: Int): ApiResult<ByteArray> = ApiResult.Err("Cams aren't set up", 0, noReply = false)
}

/** Cam ids go in a URL: only [a-z0-9_-]. */
internal fun camIdOk(id: String) = id.isNotEmpty() && id.length <= 16 && id.all { it in 'a'..'z' || it in '0'..'9' || it == '_' || it == '-' }

/** The answer to POST /api/lights: the new `lights` frame (with or without "m"). */
internal fun lightsReply(r: HttpReply, who: String, path: Path): ApiResult<Lights> {
    if (r.code != 200) return ApiResult.Err(errorWords(r, who), r.code)
    val o = parseObject(r.body) ?: return ApiResult.Err("$who sent an odd lights answer", r.code)
    val withM = if (o["m"] == null || o["t"] == null) {
        kotlinx.serialization.json.JsonObject(o + mapOf("m" to JsonPrimitive("atlas"), "t" to JsonPrimitive("lights")))
    } else o
    val l = Frame.fromJson(withM)?.let { Lights.from(it) } ?: return ApiResult.Err("$who sent an odd lights answer", r.code)
    return ApiResult.Ok(l, path)
}

internal fun snapshotReply(code: Int, body: ByteArray, who: String, path: Path): ApiResult<ByteArray> = when {
    code == 200 && body.size >= 3 && body[0] == 0xFF.toByte() && body[1] == 0xD8.toByte() -> ApiResult.Ok(body, path)
    code == 200 -> ApiResult.Err("$who sent something that isn't a picture", code)
    code == 503 -> ApiResult.Err("The camera hub is starting. Try again in a few seconds", code)
    else -> ApiResult.Err(errorWords(HttpReply(code, body.take(512).toByteArray().toString(Charsets.UTF_8)), who), code)
}

const val SNAPSHOT_MAX = 512 * 1024

/** T.I.T.A.N's read-only board. */
interface TitanBoard {
    fun glance(): ApiResult<Glance>
}

/** Recent dash-mod frames, for when DASH isn't in Bluetooth range. */
interface ReportFeed {
    fun recent(sinceS: Long?): ApiResult<List<Frame>>
}

/** truckd's {"error":"..."} in words, or a fallback by status code. */
internal fun errorWords(r: HttpReply, who: String): String {
    parseObject(r.body)?.str("error")?.takeIf { it.isNotBlank() }?.let { return it.take(120) }
    return when {
        r.code < 0 -> "$who isn't answering"
        r.code == 401 || r.code == 403 -> "$who refused the token"
        else -> "$who answered ${r.code}"
    }
}

/** "atlas.local" → "http://atlas.local:8080"; keeps a scheme or port given. */
fun truckdBase(host: String, defaultPort: Int = 8080): String {
    val h = host.trim().trimEnd('/')
    if (h.startsWith("http://") || h.startsWith("https://")) return h
    val hasPort = h.substringAfterLast(']').contains(':')
    return if (hasPort) "http://$h" else "http://$h:$defaultPort"
}

/** truckd on the truck network: GET /api/fob and POST /api/cmd/fob. */
class Truckd(
    host: String,
    private val ownerToken: String,
    private val http: Http,
    private val bytes: BytesHttp = UrlConnectionBytes(),
) : AtlasOwner {
    private val base = truckdBase(host)

    override fun fobStatus(): ApiResult<FobStatus> {
        val r = http.send("GET", "$base/api/fob", ownerToken, null)
        if (r.code != 200) return ApiResult.Err(errorWords(r, "truckd"), r.code)
        val f = FobStatus.parse(r.body) ?: return ApiResult.Err("truckd sent an odd fob status", r.code)
        return ApiResult.Ok(f, Path.LOCAL)
    }

    override fun fobCommand(cmd: FobCommand, nonce: String, exp: Long): ApiResult<String> {
        val r = http.send("POST", "$base/api/cmd/fob", ownerToken, fobCommandBody(cmd, nonce, exp))
        if (r.code != 200 && r.code != 202) return ApiResult.Err(errorWords(r, "truckd"), r.code)
        return ApiResult.Ok("${cmd.words} sent. Waiting for the fob module...", Path.LOCAL)
    }

    override fun levelTilt(): ApiResult<String> {
        val r = http.send("POST", "$base/api/tilt/level", ownerToken, "{}")
        if (r.code != 200 && r.code != 204) return ApiResult.Err(errorWords(r, "truckd"), r.code)
        return ApiResult.Ok(LEVEL_DONE, Path.LOCAL)
    }

    override fun setLight(ch: Int, on: Boolean, level: Int?): ApiResult<Lights> =
        lightsReply(http.send("POST", "$base/api/lights", ownerToken, lightBody(ch, on, level)), "truckd", Path.LOCAL)

    override fun camSnapshot(id: String, width: Int): ApiResult<ByteArray> {
        if (!camIdOk(id)) return ApiResult.Err("Odd camera name", 0, noReply = false)
        val (code, body) = bytes.get("$base/api/cam/$id.jpg?w=$width", ownerToken, SNAPSHOT_MAX)
        return snapshotReply(code, body, "truckd", Path.LOCAL)
    }
}

const val LEVEL_DONE = "Levelled: the truck's position now reads as flat"

/** T.I.T.A.N's GET <url>/api/glance with the glance token. */
class TitanHttp(url: String, private val token: String, private val http: Http) : TitanBoard {
    private val base = url.trim().trimEnd('/')

    override fun glance(): ApiResult<Glance> = glanceFrom(http.send("GET", "$base/api/glance", token, null), Path.LOCAL)
}

internal fun glanceFrom(r: HttpReply, path: Path): ApiResult<Glance> = when {
    r.code == 200 -> Glance.parse(r.body)?.let { ApiResult.Ok(it, path) }
        ?: ApiResult.Err("Odd reply: is this T.I.T.A.N?", r.code)
    r.code == 401 -> ApiResult.Err("Token refused: check TITAN_GLANCE_TOKEN", r.code)
    r.code == 503 -> ApiResult.Err("Off: set TITAN_GLANCE_TOKEN on T.I.T.A.N", r.code)
    r.code == 404 -> ApiResult.Err("T.I.T.A.N has no /api/glance: update it", r.code)
    r.code < 0 -> ApiResult.Err("No reply: is T.I.T.A.N running, and is the phone on the home network?", r.code)
    else -> ApiResult.Err("T.I.T.A.N answered ${r.code}", r.code)
}

/**
 * Tries the local service first. When nothing answers there (the phone is
 * away from the truck or home network) and a gateway is set, asks the gateway.
 */
class FallbackAtlas(private val local: AtlasOwner?, private val gateway: AtlasOwner?) : AtlasOwner {
    override fun fobStatus() = first({ it.fobStatus() })

    override fun fobCommand(cmd: FobCommand, nonce: String, exp: Long) = first({ it.fobCommand(cmd, nonce, exp) })

    override fun levelTilt() = first({ it.levelTilt() })

    override fun setLight(ch: Int, on: Boolean, level: Int?) = first({ it.setLight(ch, on, level) })

    override fun camSnapshot(id: String, width: Int) = first({ it.camSnapshot(id, width) })

    private fun <T> first(call: (AtlasOwner) -> ApiResult<T>): ApiResult<T> = fallback(local, gateway, call, "Set the truckd host and owner token, or a gateway, in Settings")
}

class FallbackTitan(private val local: TitanBoard?, private val gateway: TitanBoard?) : TitanBoard {
    override fun glance() = fallback(local, gateway, { it.glance() }, "Set the T.I.T.A.N address and token, or a gateway, in Settings")
}

private fun <S, T> fallback(local: S?, gateway: S?, call: (S) -> ApiResult<T>, unset: String): ApiResult<T> {
    if (local == null && gateway == null) return ApiResult.Err(unset, 0, noReply = false)
    val a = local?.let(call)
    if (a == null || (a is ApiResult.Err && a.noReply && gateway != null)) {
        return gateway?.let(call) ?: a!!
    }
    return a
}
