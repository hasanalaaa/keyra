package app.keyra.android.api

import java.security.GeneralSecurityException
import java.security.MessageDigest
import java.security.cert.CertificateException
import java.security.cert.X509Certificate
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLSocketFactory
import javax.net.ssl.X509TrustManager

// Only the device leaf obtained out-of-band can serve this connection. Do not
// change the global TLS defaults or HttpsURLConnection's hostname verifier.
internal fun pinnedFactory(hex: String): SSLSocketFactory {
    val expected = hex.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    val manager = object : X509TrustManager {
        override fun checkClientTrusted(chain: Array<X509Certificate>, authType: String) {
            throw CertificateException("Client authentication is unsupported")
        }

        override fun checkServerTrusted(chain: Array<X509Certificate>, authType: String) {
            val leaf = chain.singleOrNull() ?: throw CertificateException("Expected a single device certificate")
            val actual = MessageDigest.getInstance("SHA-256").digest(leaf.encoded)
            if (!MessageDigest.isEqual(expected, actual)) throw CertificateException("Device identity does not match")
            leaf.checkValidity()
            if (leaf.basicConstraints >= 0 || leaf.extendedKeyUsage?.contains("1.3.6.1.5.5.7.3.1") != true) {
                throw CertificateException("Expected a server leaf")
            }
            try {
                leaf.verify(leaf.publicKey)
            } catch (e: GeneralSecurityException) {
                throw CertificateException("Invalid device certificate", e)
            }
        }

        override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
    }
    return SSLContext.getInstance("TLS").apply { init(null, arrayOf(manager), null) }.socketFactory
}
