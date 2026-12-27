package io.github.kosava.lanwave.net

import org.json.JSONException
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

const val MAX_LINE = 8 * 1024 * 1024

/** Čita redove ograničene dužine; null na kraju toka. */
class LineReader(private val input: InputStream, private val limit: Int = MAX_LINE) {
    private val chunk = ByteArray(16 * 1024)
    private var pos = 0
    private var end = 0

    fun next(): String? {
        val line = ByteArrayOutputStream(256)
        while (true) {
            if (pos == end) {
                end = input.read(chunk)
                pos = 0
                if (end < 0) { end = 0; return null }
            }
            var i = pos
            while (i < end && chunk[i] != '\n'.code.toByte()) i++
            line.write(chunk, pos, i - pos)
            if (line.size() > limit) throw IOException("Preduga poruka")
            if (i < end) { pos = i + 1; return line.toString("UTF-8") }
            pos = end
        }
    }
}

/** Jedna šifrovana veza sa drugim uređajem. Događaji stižu iz niti veze. */
class Link(private val me: Identity, private val expectedId: String?, private val events: Events) {
    interface Events {
        fun onUp(link: Link)
        fun onMessage(link: Link, message: JSONObject)
        fun onDown(link: Link)
        fun onFile(secure: Secure)
    }

    @Volatile var peerId: String = expectedId.orEmpty(); private set
    @Volatile var ready = false; private set
    val address: String get() = socket?.inetAddress?.hostAddress.orEmpty()

    /** Kad je poslednje nešto stiglo (System.nanoTime). */
    @Volatile var lastHeard = 0L; private set
    val localAddress: InetAddress? get() = socket?.localAddress

    @Volatile private var socket: Socket? = null
    @Volatile private var closed = false
    private val outgoing = LinkedBlockingQueue<ByteArray>(2048)

    fun connect(host: String, port: Int) = run(client = true) {
        Socket().apply { connect(InetSocketAddress(host, port), HANDSHAKE_MS) }
    }
    fun accept(raw: Socket) = run(client = false) { raw }

    fun send(message: JSONObject): Boolean = ready && !closed && outgoing.offer((message.toString() + "\n").toByteArray())

    fun close() {
        closed = true
        runCatching { socket?.close() }
    }

    private fun run(client: Boolean, open: () -> Socket) = thread(name = "link", isDaemon = true) {
        try {
            val raw = open()
            socket = raw
            if (closed) return@thread
            val secure = if (client) me.secure(raw, true, expectedId, PROTO_CHAT) else me.secure(raw, false, null, PROTO_CHAT, PROTO_FILE)
            val tls = secure.socket
            socket = tls
            if (secure.protocol == PROTO_FILE) {   // preuzima je prenos fajlova, u ovoj niti
                events.onFile(secure)
                return@thread
            }
            peerId = secure.peerId
            tls.soTimeout = SILENCE_MS
            lastHeard = System.nanoTime()
            ready = true
            events.onUp(this)
            thread(name = "link-out", isDaemon = true) { writeLoop(tls) }
            val reader = LineReader(tls.inputStream)
            while (!closed) {
                val line = reader.next() ?: break
                lastHeard = System.nanoTime()
                val message = try { JSONObject(line) } catch (_: JSONException) { continue }
                if (message.optString("type") == "bye") break
                events.onMessage(this, message)
            }
        } catch (_: Exception) {   // prekid mreže, tajmaut ili neispravan ključ: veza se samo zatvara
        } finally {
            close()
            events.onDown(this)
        }
    }

    private fun writeLoop(tls: Socket) {
        try {
            val out = tls.outputStream
            while (!closed) out.write(outgoing.poll(1, TimeUnit.SECONDS) ?: continue)
        } catch (_: Exception) {
            close()
        }
    }

    private companion object {
        const val SILENCE_MS = 30_000
    }
}
