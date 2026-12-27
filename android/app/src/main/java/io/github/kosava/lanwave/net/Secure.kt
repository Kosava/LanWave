package io.github.kosava.lanwave.net

import java.io.IOException
import java.net.Socket
import java.security.cert.X509Certificate
import javax.net.ssl.SSLSocket

const val PROTO_CHAT = "lanwave/2"
const val PROTO_FILE = "lanwave-file/2"
const val HANDSHAKE_MS = 10_000

/** Uspostavljena veza čiji je drugi kraj dokazao da drži ključ za [peerId]. */
class Secure(val socket: SSLSocket, val peerId: String, val protocol: String)

/** TLS 1.3 sa obostranim ključevima; baca izuzetak ako ID ili protokol ne odgovaraju. */
fun Identity.secure(raw: Socket, client: Boolean, expectedId: String?, vararg protocols: String): Secure {
    raw.tcpNoDelay = true
    raw.soTimeout = HANDSHAKE_MS
    val tls = ssl.socketFactory.createSocket(raw, raw.inetAddress.hostAddress, raw.port, true) as SSLSocket
    tls.useClientMode = client
    tls.sslParameters = tls.sslParameters.apply {
        this.protocols = arrayOf("TLSv1.3")
        applicationProtocols = arrayOf(*protocols)
        if (!client) needClientAuth = true
    }
    tls.startHandshake()
    val peer = deviceId(tls.session.peerCertificates[0] as X509Certificate)
    if (peer == id || (expectedId != null && peer != expectedId)) throw IOException("Neočekivan uređaj")
    val protocol = tls.applicationProtocol.orEmpty()
    if (protocol !in protocols) throw IOException("Nepoznat protokol")
    return Secure(tls, peer, protocol)
}
