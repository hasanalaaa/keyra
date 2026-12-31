package app.keyra.android

import app.keyra.android.api.KeyraAddress
import app.keyra.android.api.KeyraApi
import kotlin.concurrent.thread
import javax.net.ssl.SSLServerSocket
import java.io.IOException
import java.net.InetSocketAddress
import java.nio.file.Files
import java.security.KeyStore
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicInteger
import javax.net.ssl.KeyManagerFactory
import javax.net.ssl.SSLContext
import org.junit.Assert.*
import org.junit.Test

class PinnedTlsTest {
    @Test fun pinNeedsLocalHttpsAndAnExactDigest() {
        val suffix = "#sha256=" + "a".repeat(64)
        assertEquals("https://keyra.local$suffix", KeyraAddress.normalize("https://KEYRA.local/$suffix"))
        assertNull(KeyraAddress.normalize("http://keyra.local$suffix"))
        assertNull(KeyraAddress.normalize("https://keyra.local${suffix}a"))
        assertNull(KeyraAddress.normalize("https://keyra.local#"))
        assertNull(KeyraAddress.normalize("https://example.com$suffix"))
        assertNull(KeyraAddress.normalize("https://keyra.local:65536$suffix"))
    }

    @Test fun onlyMatchingDeviceReceivesARequest() {
        val dir = Files.createTempDirectory("keyra-jvm-test").toFile()
        var listener: SSLServerSocket? = null
        try {
            val file = dir.resolve("lab.p12")
            val pass = "test-only"
            val keytool = ProcessBuilder(requireNotNull(System.getProperty("java.home")) + "/bin/keytool",
                "-genkeypair", "-alias", "lab", "-storetype", "PKCS12", "-keystore", file.absolutePath,
                "-storepass", pass, "-keyalg", "EC", "-dname", "CN=lab",
                "-ext", "san=ip:127.0.0.1", "-ext", "eku=serverAuth", "-validity", "1").start()
            assertEquals(0, keytool.waitFor())
            val ks = KeyStore.getInstance("PKCS12")
            file.inputStream().use { ks.load(it, pass.toCharArray()) }
            val km = KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm())
            km.init(ks, pass.toCharArray())
            val digest = MessageDigest.getInstance("SHA-256").digest(ks.getCertificate("lab").encoded)
            val pin = digest.joinToString("") { "%02x".format(it) }
            val calls = AtomicInteger()
            val tls = SSLContext.getInstance("TLS").apply { init(km.keyManagers, null, null) }
            val server = tls.serverSocketFactory.createServerSocket() as SSLServerSocket
            listener = server
            server.bind(InetSocketAddress("127.0.0.1", 0))
            thread(isDaemon = true) {
                while (!server.isClosed) {
                    try {
                        server.accept().use { peer ->
                            peer.soTimeout = 3000
                            val input = peer.getInputStream().bufferedReader()
                            if (input.readLine() == null) return@use
                            calls.incrementAndGet()
                            while (!input.readLine().isNullOrEmpty()) { /* consume headers */ }
                            val body = "{\"entries\":[]}"
                            val head = "HTTP/1.1 200 OK\r\nContent-Length: ${body.length}\r\nConnection: close\r\n\r\n"
                            peer.getOutputStream().write((head + body).toByteArray())
                        }
                    } catch (_: IOException) {
                        // Mismatched pins and untrusted certificates stop before HTTP.
                    }
                }
            }
            val url = "https://127.0.0.1:${server.localPort}"
            val token = "keyra_" + "a".repeat(32)
            assertThrows(IOException::class.java) { KeyraApi("$url#sha256=" + "0".repeat(64), token).entries() }
            assertThrows(IOException::class.java) { KeyraApi(url, token).entries() }
            assertEquals(0, calls.get())
            assertTrue(KeyraApi("$url#sha256=$pin", token).entries().isEmpty())
            assertEquals(1, calls.get())
        } finally {
            listener?.close()
            dir.deleteRecursively()
        }
    }
}
