package io.github.kosava.lanwave

import android.annotation.SuppressLint
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaPlayer
import android.media.MediaRecorder
import java.io.File
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

private const val RATE = 16_000
const val MAX_VOICE_SECONDS = 120

/** Snima glasovnu poruku u WAV (16 kHz, mono), format koji program na računaru prihvata. */
class VoiceRecorder(private val file: File) {
    @Volatile private var running = false
    @Volatile private var bytes = 0L
    private var worker: Thread? = null
    val seconds get() = (bytes / (RATE * 2)).toInt()

    @SuppressLint("MissingPermission")   // ekran prvo traži dozvolu
    fun start(): Boolean {
        val size = maxOf(AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT), RATE / 2)
        val input = runCatching {
            AudioRecord(MediaRecorder.AudioSource.MIC, RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, size)
        }.getOrNull() ?: return false
        if (input.state != AudioRecord.STATE_INITIALIZED) { input.release(); return false }
        running = true
        worker = thread(name = "voice") {
            RandomAccessFile(file, "rw").use { out ->
                out.write(header(0))
                val buffer = ByteArray(RATE / 5)
                input.startRecording()
                while (running && seconds < MAX_VOICE_SECONDS) {
                    val n = input.read(buffer, 0, buffer.size)
                    if (n <= 0) break
                    out.write(buffer, 0, n)
                    bytes += n
                }
                out.seek(0)
                out.write(header(bytes.toInt()))
            }
            runCatching { input.stop() }
            input.release()
        }
        return true
    }

    /** Trajanje u milisekundama. */
    fun stop(): Int { running = false; worker?.join(1000); return (bytes * 1000 / (RATE * 2)).toInt() }
    fun cancel() { stop(); file.delete() }

    private fun header(data: Int): ByteArray = ByteBuffer.allocate(44).order(ByteOrder.LITTLE_ENDIAN).apply {
        put("RIFF".toByteArray()); putInt(36 + data); put("WAVEfmt ".toByteArray()); putInt(16)
        putShort(1); putShort(1); putInt(RATE); putInt(RATE * 2); putShort(2); putShort(16)
        put("data".toByteArray()); putInt(data)
    }.array()
}

/** Pušta jednu glasovnu poruku u isto vreme. Samo iz glavne niti. */
object VoicePlayer {
    private var player: MediaPlayer? = null
    private val _playing = MutableStateFlow<String?>(null)   // ID poruke
    val playing: StateFlow<String?> = _playing

    fun toggle(id: String, path: String) {
        val same = _playing.value == id
        stop()
        if (same) return
        runCatching {
            player = MediaPlayer().apply {
                setDataSource(path)
                setOnCompletionListener { stop() }
                setOnErrorListener { _, _, _ -> stop(); true }
                prepare()
                start()
            }
            _playing.value = id
        }.onFailure { stop() }
    }
    fun stop() { player?.release(); player = null; _playing.value = null }
}
