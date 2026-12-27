package io.github.kosava.lanwave.net

import org.json.JSONException
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.security.cert.X509Certificate
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

const val PROTO_CHAT = "lanwave/2"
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
    }

    @Volatile var peerId: String = expectedId.orEmpty(); private set
    @Volatile var ready = false; private set
    val address: String get() = socket?.inetAddress?.hostAddress.orEmpty()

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
            raw.tcpNoDelay = true
            raw.soTimeout = HANDSHAKE_MS
            val tls = me.ssl.socketFactory.createSocket(raw, raw.inetAddress.hostAddress, raw.port, true) as javax.net.ssl.SSLSocket
            socket = tls
            tls.useClientMode = client
            if (!client) tls.needClientAuth = true
            tls.sslParameters = tls.sslParameters.apply {
                protocols = arrayOf("TLSv1.3")
                applicationProtocols = arrayOf(PROTO_CHAT)
                if (!client) needClientAuth = true
            }
            tls.startHandshake()
            val id = deviceId(tls.session.peerCertificates[0] as X509Certificate)
            if (id == me.id || (expectedId != null && id != expectedId)) throw IOException("Neočekivan uređaj")
            if (tls.applicationProtocol != PROTO_CHAT) throw IOException("Nepoznat protokol")
            peerId = id
            tls.soTimeout = SILENCE_MS
            ready = true
            events.onUp(this)
            thread(name = "link-out", isDaemon = true) { writeLoop(tls) }
            val reader = LineReader(tls.inputStream)
            while (!closed) {
                val line = reader.next() ?: break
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
        const val HANDSHAKE_MS = 10_000
        const val SILENCE_MS = 30_000
    }
}
