package io.github.kosava.lanwave.net

import org.json.JSONArray
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

const val PORT = 53001
private const val DISCOVERY_PORT = 53000
private const val MAX_LINKS = 128
private const val MAX_ADDRESSES = 1024

fun localAddresses(): List<Pair<Inet4Address, InetAddress?>> = runCatching {
    NetworkInterface.getNetworkInterfaces().toList()
        .filter { it.isUp && !it.isLoopback && !it.isPointToPoint }
        .flatMap { it.interfaceAddresses }
        .mapNotNull { a -> (a.address as? Inet4Address)?.let { it to a.broadcast } }
}.getOrDefault(emptyList())

/** Pronalaženje uređaja i veze sa njima, bez servera. Sve osim ulaza/izlaza radi u niti [loop]. */
class LanNetwork(private val me: Identity, private val loop: ScheduledExecutorService, private val events: Events) : Link.Events {
    interface Events {
        fun hello(): JSONObject
        fun manualAddresses(): List<Pair<String, Int>>
        fun peerUp(id: String, hello: JSONObject)
        fun peerDown(id: String)
        fun peerMessage(id: String, message: JSONObject)
        fun fileStream(secure: Secure)
    }

    private class Address(var ip: String, var port: Int, var unanswered: Int = 0)

    private val links = mutableListOf<Link>()
    private val introduced = mutableSetOf<String>()
    private val ports = mutableMapOf<String, Int>()
    private val addresses = LinkedHashMap<String, Address>()
    private val manual = mutableMapOf<Pair<String, Int>, Link>()
    @Volatile private var running = false
    @Volatile private var udp: DatagramSocket? = null
    @Volatile private var server: ServerSocket? = null

    fun start() {
        if (running) return
        running = true
        server = runCatching { ServerSocket(PORT) }.getOrElse { ServerSocket(0) }.also { s ->
            thread(name = "accept", isDaemon = true) {
                while (running) {
                    val socket = runCatching { s.accept() }.getOrNull() ?: break
                    loop.execute {
                        if (links.size >= MAX_LINKS) socket.close()
                        else Link(me, null, this).also { links += it; it.accept(socket) }
                    }
                }
            }
        }
        thread(name = "udp", isDaemon = true) { listen() }
        loop.scheduleWithFixedDelay({ guarded { dropStale(); beacon(); connectManual() } }, 0, 5, TimeUnit.SECONDS)
        loop.scheduleWithFixedDelay({ guarded { links.forEach { it.send(JSONObject().put("type", "heartbeat")) } } }, 10, 10, TimeUnit.SECONDS)
    }

    private fun guarded(block: () -> Unit) { if (running) runCatching(block) }   // izuzetak bi ugasio tajmer

    private fun listen() {
        while (running) {
            try {
                DatagramSocket(null).use { s ->
                    s.reuseAddress = true
                    s.broadcast = true
                    s.bind(InetSocketAddress(DISCOVERY_PORT))
                    udp = s
                    loop.execute { guarded(::beacon) }
                    val packet = DatagramPacket(ByteArray(1024), 1024)
                    while (running) {
                        packet.length = 1024
                        s.receive(packet)
                        val text = String(packet.data, 0, packet.length, Charsets.UTF_8)
                        val ip = packet.address.hostAddress ?: continue
                        val message = runCatching { JSONObject(text) }.getOrNull() ?: continue
                        loop.execute { guarded { heard(message, ip) } }
                    }
                }
            } catch (_: Exception) {
                Thread.sleep(2000)   // npr. promena mreže
            }
        }
    }

    private fun beacon() {
        val socket = udp?.takeIf { !it.isClosed } ?: return
        val data = JSONObject().put("lanwave", 2).put("id", me.id).put("port", server?.localPort ?: return).toString().toByteArray()
        val targets = localAddresses().mapNotNull { it.second }.toSet().ifEmpty { setOf(InetAddress.getByName("255.255.255.255")) }
        for (t in targets) runCatching { socket.send(DatagramPacket(data, data.size, t, DISCOVERY_PORT)) }
    }

    /** Paket samo kaže gde da pokušamo; identitet se proverava u TLS vezi. */
    private fun heard(message: JSONObject, ip: String) {
        val id = message.optString("id")
        val port = message.optInt("port")
        if (message.optInt("lanwave") != 2 || !isDeviceId(id) || id == me.id || port !in 1..65535) return
        val known = addresses[id]
        if (known == null) {
            if (addresses.size >= MAX_ADDRESSES) addresses.remove(addresses.keys.first())
            beacon()   // da i novi uređaj odmah sazna za nas
        }
        val a = known ?: Address(ip, port).also { addresses[id] = it }
        a.ip = ip
        a.port = port
        if (links.any { it.peerId == id }) { a.unanswered = 0; return }
        if (me.id < id || ++a.unanswered >= 3) open(ip, port, id)
    }

    private fun open(ip: String, port: Int, expected: String?): Link? {
        if (links.size >= MAX_LINKS) return null
        return Link(me, expected, this).also { links += it; it.connect(ip, port) }
    }

    private fun connectManual() {
        val wanted = events.manualAddresses()
        manual.keys.retainAll(wanted.toSet())
        for (a in wanted) {
            val link = manual[a]
            if (link != null && link in links) continue
            // Ista osoba može već da bude povezana preko pronalaženja.
            if (link != null && link.peerId.isNotEmpty() && links.any { it.peerId == link.peerId }) continue
            open(a.first, a.second, null)?.let { manual[a] = it }
        }
    }

    fun refresh() = loop.execute { guarded { dropStale(); beacon(); connectManual() } }

    /** Veza sa adrese koju telefon više nema (promena Wi-Fi mreže) nikad se neće oporaviti. */
    private fun dropStale() {
        val mine = NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp }.flatMap { it.inetAddresses.toList() }.map { it.address.toList() }.toSet()
        links.filter { it.ready && it.localAddress?.address?.toList() !in mine }.forEach { it.close() }
    }

    // --- slanje (samo iz niti loop) ---
    // Posle prekida mreže stara, mrtva veza može još da postoji uz novu: važi ona sa koje je poslednje nešto stiglo.
    private fun linkTo(id: String) = links.filter { it.peerId == id && it.ready }.maxByOrNull { it.lastHeard }
    fun isOnline(id: String) = id in introduced && linkTo(id) != null
    fun online(): List<String> = introduced.filter { linkTo(it) != null }
    fun send(id: String, message: JSONObject): Boolean = linkTo(id)?.send(message) ?: false
    fun sendAll(message: JSONObject) = links.filter { it.ready }.map { it.peerId }.distinct().forEach { send(it, message) }
    fun announce() = sendAll(helloWithPort())
    fun addressOf(id: String) = linkTo(id)?.address.orEmpty()
    /** Gde uređaj prima fajlove; null ako nije povezan. */
    fun endpoint(id: String): Pair<String, Int>? {
        val link = linkTo(id) ?: return null
        return ports[id]?.takeIf { it in 1..65535 }?.let { link.address to it }
    }

    private fun helloWithPort() = events.hello().put("type", "hello").put("port", server?.localPort ?: 0)

    // --- događaji veze, prebačeni u nit loop ---
    override fun onUp(link: Link) = loop.execute { if (link in links) link.send(helloWithPort()) }

    override fun onDown(link: Link) = loop.execute {
        if (!links.remove(link)) return@execute
        val id = link.peerId
        if (id.isNotEmpty() && linkTo(id) == null && introduced.remove(id)) events.peerDown(id)
    }

    override fun onFile(secure: Secure) = events.fileStream(secure)

    override fun onMessage(link: Link, message: JSONObject) = loop.execute {
        val id = link.peerId
        when (message.optString("type")) {
            "heartbeat" -> Unit
            "hello" -> { introduced += id; ports[id] = message.optInt("port"); events.peerUp(id, message) }
            "ping" -> link.send(JSONObject().put("type", "pong").put("t", message.opt("t")))
            else -> if (id in introduced) runCatching { events.peerMessage(id, message) }   // prvo predstavljanje
        }
    }
}

fun JSONObject.strings(name: String): List<String> =
    (optJSONArray(name) ?: JSONArray()).let { a -> (0 until minOf(a.length(), 16)).map { a.optString(it) } }
