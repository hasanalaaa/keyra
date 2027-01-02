package app.keyra.android

import app.keyra.android.api.ConnectionOpener
import app.keyra.android.api.Entry
import app.keyra.android.api.KeyraApi
import app.keyra.android.api.What
import app.keyra.android.autofill.loginsWithin
import app.keyra.android.ui.armOrWithdraw
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.util.Collections
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

/** Answers that parse as JSON but miss a field must surface as IOException, never crash a caller. */
class KeyraApiOfflineTest {
    private class Canned(url: URL, private val body: String) : HttpURLConnection(url) {
        override fun connect() {}
        override fun disconnect() {}
        override fun usingProxy() = false
        override fun getResponseCode() = 200
        override fun getInputStream() = ByteArrayInputStream(body.toByteArray())
        override fun getOutputStream() = ByteArrayOutputStream()
    }

    private fun api(body: String) =
        KeyraApi("http://keyra.local", "keyra_abcdefghijklmnopqrstuvwxyz234567", ConnectionOpener { Canned(it, body) })

    @Test
    fun missingFieldsAreIoErrors() {
        assertThrows(IOException::class.java) { api("{}").entries() }
        assertThrows(IOException::class.java) { api("""{"entries":[{"title":"x"}]}""").entries() }
        assertThrows(IOException::class.java) { api("{}").status() }
        assertThrows(IOException::class.java) { api("{}").generate(app.keyra.android.api.GenerateOptions()) }
    }

    /** A Keyra that answers only once [answer] is open; what it was asked goes to [asked]. */
    private fun slow(answer: CountDownLatch, asked: MutableList<String>) =
        KeyraApi("http://keyra.local", "keyra_abcdefghijklmnopqrstuvwxyz234567", ConnectionOpener {
            asked += it.path.substringAfterLast('/')
            answer.await(10, TimeUnit.SECONDS)
            Canned(it, """{"entries":[],"expiresIn":60000}""")
        })

    // Android drops a fill request after 5 s, and with it the offer to save.
    @Test
    fun anAbsentKeyraDoesNotHoldUpAutofill() {
        val pool = Executors.newCachedThreadPool()
        val answer = CountDownLatch(1)
        try {
            val began = System.nanoTime()
            assertNull(loginsWithin(pool, 200, slow(answer, mutableListOf())::entries))
            assertTrue(TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - began) < 4000)
            assertNull(loginsWithin(pool, 2000) { throw IOException("unreachable") })
            assertEquals(emptyList<Entry>(), loginsWithin(pool, 2000, api("""{"entries":[]}""")::entries))
        } finally {
            answer.countDown()
            pool.shutdown()
        }
    }

    // The sheet is closed while the request is on its way: it must not stay armed unseen.
    @Test
    fun aRequestWhoseScreenClosedIsWithdrawn() = runBlocking {
        val answer = CountDownLatch(1)
        val asked = Collections.synchronizedList(mutableListOf<String>())
        val keyra = slow(answer, asked)
        val screen = launch(Dispatchers.Default) { armOrWithdraw(keyra) { keyra.type(1, What.PASSWORD) } }
        while ("type" !in asked) delay(10)
        screen.cancel()
        answer.countDown()
        screen.join()
        assertEquals(listOf("type", "cancel"), asked.toList())

        asked.clear()
        armOrWithdraw(keyra) { keyra.type(1, What.PASSWORD) }
        assertEquals("an open screen keeps its request", listOf("type"), asked.toList())
    }
}
