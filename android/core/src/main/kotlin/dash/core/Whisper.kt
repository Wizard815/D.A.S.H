package dash.core

import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URI
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Speech to text on this phone: whisper.cpp's `whisper-server` in Termux
 * (http://127.0.0.1:8080/inference, the same one Omi's Local Whisper uses).
 * Audio never leaves the phone.
 */
class PhoneWhisper(base: String = "http://127.0.0.1:8080", private val readMs: Int = 60_000) {
    private val url = base.trim().trimEnd('/') + "/inference"

    /** The words in a 16 kHz mono 16-bit WAV, or Err in plain words. */
    fun transcribe(wav: ByteArray): ApiResult<String> {
        val boundary = "dash" + System.nanoTime()
        val body = ByteArrayOutputStream().apply {
            fun line(s: String) = write((s + "\r\n").toByteArray())
            line("--$boundary")
            line("Content-Disposition: form-data; name=\"response_format\"")
            line("")
            line("json")
            line("--$boundary")
            line("Content-Disposition: form-data; name=\"file\"; filename=\"ask.wav\"")
            line("Content-Type: audio/wav")
            line("")
            write(wav)
            line("")
            line("--$boundary--")
        }.toByteArray()
        val c = try { URI(url).toURL().openConnection() as HttpURLConnection } catch (e: Exception) { return ApiResult.Err(NOT_RUNNING, -1) }
        return try {
            c.requestMethod = "POST"
            c.connectTimeout = 2000
            c.readTimeout = readMs
            c.doOutput = true
            c.setRequestProperty("Content-Type", "multipart/form-data; boundary=$boundary")
            c.outputStream.use { it.write(body) }
            val code = c.responseCode
            val text = (if (code >= 400) c.errorStream else c.inputStream)?.use { it.readBytes().toString(Charsets.UTF_8) } ?: ""
            if (code != 200) return ApiResult.Err("Whisper on the phone answered $code", code)
            val words = parseObject(text)?.str("text")?.trim() ?: return ApiResult.Err("Whisper sent an odd answer", code)
            if (words.isEmpty() || words.matches(Regex("""^[\[(].*[\])]$"""))) ApiResult.Err("Didn't catch that. Try again, a bit closer", 200)
            else ApiResult.Ok(words, Path.LOCAL)
        } catch (e: java.io.IOException) {
            ApiResult.Err(NOT_RUNNING, -1)
        } finally {
            c.disconnect()
        }
    }

    companion object {
        const val NOT_RUNNING = "Whisper isn't running on the phone. Start the model from Settings (it starts Whisper too)."

        /** 16-bit mono PCM samples to a WAV file. */
        fun wav(pcm: ShortArray, rate: Int = 16_000): ByteArray {
            val data = pcm.size * 2
            val b = ByteBuffer.allocate(44 + data).order(ByteOrder.LITTLE_ENDIAN)
            b.put("RIFF".toByteArray()).putInt(36 + data).put("WAVE".toByteArray())
            b.put("fmt ".toByteArray()).putInt(16).putShort(1).putShort(1).putInt(rate).putInt(rate * 2).putShort(2).putShort(16)
            b.put("data".toByteArray()).putInt(data)
            pcm.forEach { b.putShort(it) }
            return b.array()
        }
    }
}
