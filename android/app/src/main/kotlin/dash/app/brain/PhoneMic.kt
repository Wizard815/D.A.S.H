package dash.app.brain

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import androidx.core.content.ContextCompat
import dash.core.PhoneWhisper
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.isActive
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import kotlin.coroutines.coroutineContext

/**
 * The phone's microphone for spoken questions: 16 kHz mono 16-bit, the format
 * Whisper wants, recorded while [listening] is true (hold to talk) and at most
 * [maxMs]. The audio stays on the phone: it goes to whisper-server in Termux.
 */
object PhoneMic {
    @Volatile
    var listening = false

    fun allowed(ctx: Context) =
        ContextCompat.checkSelfPermission(ctx, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED

    /** A WAV of what was said, or null when the mic couldn't open. */
    @SuppressLint("MissingPermission") // checked with allowed() by the caller
    suspend fun record(maxMs: Long = 15_000): ByteArray? = withContext(Dispatchers.IO) {
        val rate = 16_000
        val min = AudioRecord.getMinBufferSize(rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
        if (min <= 0) return@withContext null
        val rec = runCatching {
            AudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION, rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, min * 4)
        }.getOrNull() ?: return@withContext null
        if (rec.state != AudioRecord.STATE_INITIALIZED) { rec.release(); return@withContext null }
        val pcm = ByteArrayOutputStream()
        val buf = ShortArray(min)
        val until = System.currentTimeMillis() + maxMs
        try {
            rec.startRecording()
            while (listening && System.currentTimeMillis() < until && coroutineContext.isActive) {
                val n = rec.read(buf, 0, buf.size)
                if (n <= 0) break
                for (i in 0 until n) { pcm.write(buf[i].toInt() and 0xff); pcm.write(buf[i].toInt() shr 8 and 0xff) }
            }
        } finally {
            runCatching { rec.stop() }
            rec.release()
            listening = false
        }
        val bytes = pcm.toByteArray()
        if (bytes.size < rate / 2) return@withContext null // under a quarter second: nothing said
        val samples = ShortArray(bytes.size / 2) { i -> ((bytes[2 * i].toInt() and 0xff) or (bytes[2 * i + 1].toInt() shl 8)).toShort() }
        PhoneWhisper.wav(samples, rate)
    }
}
