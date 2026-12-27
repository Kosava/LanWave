package io.github.kosava.lanwave.net

import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import java.math.BigInteger
import java.net.Socket
import java.security.KeyPairGenerator
import java.security.KeyStore
import java.security.MessageDigest
import java.security.Principal
import java.security.PrivateKey
import java.security.cert.X509Certificate
import java.security.spec.ECGenParameterSpec
import java.util.Date
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLEngine
import javax.net.ssl.X509ExtendedKeyManager
import javax.net.ssl.X509ExtendedTrustManager

private fun sha256(b: ByteArray): ByteArray = MessageDigest.getInstance("SHA-256").digest(b)

/** ID uređaja je otisak javnog ključa, isto kao na računaru (docs/PROTOCOL.md). */
fun deviceId(cert: X509Certificate): String = sha256(cert.publicKey.encoded).joinToString("") { "%02x".format(it) }

private val idPattern = Regex("[0-9a-f]{64}")
fun isDeviceId(id: String) = idPattern.matches(id)

/** Kod od 60 cifara koji dve osobe porede; isti je na oba uređaja. */
fun verificationCode(a: String, b: String): String {
    val hash = sha256(("lanwave-verify-2" + minOf(a, b) + maxOf(a, b)).toByteArray(Charsets.US_ASCII))
    return BigInteger(1, hash).mod(BigInteger.TEN.pow(60)).toString().padStart(60, '0').chunked(5).joinToString(" ")
}

/** Privatni ključ se pravi u Android Keystore-u i nikad ne izlazi iz njega. */
class Identity private constructor(private val key: PrivateKey, private val cert: X509Certificate) {
    val id: String = deviceId(cert)

    private val keys = object : X509ExtendedKeyManager() {
        override fun getClientAliases(type: String?, issuers: Array<out Principal>?) = arrayOf(ALIAS)
        override fun getServerAliases(type: String?, issuers: Array<out Principal>?) = arrayOf(ALIAS)
        override fun chooseClientAlias(types: Array<out String>?, issuers: Array<out Principal>?, s: Socket?) = ALIAS
        override fun chooseServerAlias(type: String?, issuers: Array<out Principal>?, s: Socket?) = ALIAS.takeIf { type == "EC" }
        override fun chooseEngineClientAlias(types: Array<out String>?, issuers: Array<out Principal>?, e: SSLEngine?) = ALIAS
        override fun chooseEngineServerAlias(type: String?, issuers: Array<out Principal>?, e: SSLEngine?) = ALIAS.takeIf { type == "EC" }
        override fun getCertificateChain(alias: String?) = arrayOf(cert)
        override fun getPrivateKey(alias: String?) = key
    }

    val ssl: SSLContext = SSLContext.getInstance("TLS").apply { init(arrayOf(keys), arrayOf(AnyCertificate), null) }

    /** Sertifikati su samopotpisani; važi samo ID iz ključa, koji [Link] proverava pre prve poruke. */
    @Suppress("CustomX509TrustManager", "TrustAllX509TrustManager")
    private object AnyCertificate : X509ExtendedTrustManager() {
        override fun checkClientTrusted(c: Array<out X509Certificate>?, t: String?) = Unit
        override fun checkServerTrusted(c: Array<out X509Certificate>?, t: String?) = Unit
        override fun checkClientTrusted(c: Array<out X509Certificate>?, t: String?, s: Socket?) = Unit
        override fun checkServerTrusted(c: Array<out X509Certificate>?, t: String?, s: Socket?) = Unit
        override fun checkClientTrusted(c: Array<out X509Certificate>?, t: String?, e: SSLEngine?) = Unit
        override fun checkServerTrusted(c: Array<out X509Certificate>?, t: String?, e: SSLEngine?) = Unit
        override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
    }

    companion object {
        private const val ALIAS = "lanwave"

        fun load(): Identity {
            val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
            if (!store.containsAlias(ALIAS)) {
                val spec = KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_SIGN)
                    .setAlgorithmParameterSpec(ECGenParameterSpec("secp256r1"))
                    .setDigests(KeyProperties.DIGEST_NONE, KeyProperties.DIGEST_SHA256)
                    .setCertificateSubject(javax.security.auth.x500.X500Principal("CN=LanWave"))
                    .setCertificateNotBefore(Date(1577836800000L))   // 2020: satovi na lokalnoj mreži nisu pouzdani
                    .setCertificateNotAfter(Date(4102444799000L))    // 2099
                    .build()
                KeyPairGenerator.getInstance("EC", "AndroidKeyStore").apply { initialize(spec) }.generateKeyPair()
            }
            return Identity(store.getKey(ALIAS, null) as PrivateKey, store.getCertificate(ALIAS) as X509Certificate)
        }
    }
}
