package app.keyra.android

import android.os.SystemClock
import androidx.test.runner.lifecycle.ActivityLifecycleCallback
import androidx.test.runner.lifecycle.ActivityLifecycleMonitorRegistry
import androidx.test.runner.lifecycle.Stage
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import android.view.accessibility.AccessibilityNodeInfo
import app.keyra.android.autofill.SaveActivity
import app.keyra.android.match.Target
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import app.keyra.android.api.GenerateOptions
import app.keyra.android.store.appStore
import app.keyra.android.ui.MainActivity
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

/**
 * On a device or emulator, against a running mock (android/README.md):
 *   -e keyraUrl http://10.0.2.2:8787 -e keyraToken keyra_…
 */
@RunWith(AndroidJUnit4::class)
class SmokeTest {
    // Use the same tree accessibility services see. Avoid Espresso's reflective
    // InputManager.getInstance call which is unavailable on API 36.1.
    private fun awaitText(text: String) {
        val automation = InstrumentationRegistry.getInstrumentation().uiAutomation
        fun contains(node: AccessibilityNodeInfo?): Boolean {
            if (node == null) return false
            if (node.text?.toString() == text || node.contentDescription?.toString() == text) return true
            return (0 until node.childCount).any { contains(node.getChild(it)) }
        }
        val end = SystemClock.elapsedRealtime() + 15_000
        while (SystemClock.elapsedRealtime() < end) {
            if (contains(automation.rootInActiveWindow)) return
            SystemClock.sleep(100)
        }
        throw AssertionError("Expected accessible text did not appear")
    }

    private val context = InstrumentationRegistry.getInstrumentation().targetContext
    private val args = InstrumentationRegistry.getArguments()
    private val url: String? = args.getString("keyraUrl")
    private val token: String? = args.getString("keyraToken")

    private var usingFixture = false

    @Before
    fun setUp() {
        assumeTrue("pass -e keyraUrl and -e keyraToken", url != null && token != null)
        assumeTrue("Use an empty test profile", appStore(context).address == null && !appStore(context).configured)
        usingFixture = true
    }

    @After
    fun tearDown() {
        if (usingFixture) appStore(context).clear()
    }

    @Test
    fun tokenRoundTripsThroughTheKeystore() {
        val store = appStore(context)
        store.address = url
        store.token = token
        assertEquals(token, appStore(context).token)
        val raw = context.getSharedPreferences("keyra", 0).all.values.joinToString()
        assertTrue("token stored in clear", !raw.contains(token!!))
    }

    @Test
    fun apiWorksOverTheDeviceNetwork() {
        val api = Keyra.api(context, url!!, token!!)
        assertTrue(api.entries().isNotEmpty())
        assertEquals(16, api.generate(GenerateOptions(length = 16)).length)
    }

    @Test
    fun saveConfirmationShowsTargetAndDiscardsSecretOnRecreation() {
        val store = appStore(context)
        store.address = url
        store.token = token
        val intent = SaveActivity.intent(context, Target("example.org", "com.android.chrome"), "test-user", "test-value")
        assertEquals(setOf("request"), intent.extras?.keySet())
        ActivityScenario.launch<SaveActivity>(intent).use { activity ->
            awaitText(context.getString(R.string.save_title))
            awaitText("https://example.org")
            activity.onActivity {
                assertTrue(it.intent.extras?.keySet()?.none { key -> it.intent.getStringExtra(key) == "test-value" } == true)
            }
            // ActivityScenario.recreate waits for RESUMED. Save intentionally finishes
            // when recreated, so trigger recreation directly and observe destruction.
            val closed = CountDownLatch(1)
            val monitor = ActivityLifecycleMonitorRegistry.getInstance()
            val listener = ActivityLifecycleCallback { screen, stage ->
                if (screen is SaveActivity && stage == Stage.DESTROYED && screen.isFinishing) closed.countDown()
            }
            monitor.addLifecycleCallback(listener)
            try {
                activity.onActivity { it.recreate() }
                assertTrue(closed.await(10, TimeUnit.SECONDS))
                InstrumentationRegistry.getInstrumentation().waitForIdleSync()
                assertEquals(androidx.lifecycle.Lifecycle.State.DESTROYED, activity.state)
            } finally {
                monitor.removeLifecycleCallback(listener)
            }
        }
    }

    @Test
    fun foregroundResumesAnUndeliveredSaveOnlyOnce() {
        appStore(context).apply {
            address = url
            token = this@SmokeTest.token
        }
        SaveActivity.intent(context, Target("example.org", "com.android.chrome"), "test-user", "test-value")
        ActivityScenario.launch(MainActivity::class.java).use {
            awaitText("https://example.org")
            assertTrue(SaveActivity.pendingIntent(context) == null)
            InstrumentationRegistry.getInstrumentation().uiAutomation.performGlobalAction(
                android.accessibilityservice.AccessibilityService.GLOBAL_ACTION_BACK
            )
            awaitText("GitHub")
        }
    }

    @Test
    fun mainScreenListsLogins() {
        val store = appStore(context)
        store.address = url
        store.token = token
        ActivityScenario.launch(MainActivity::class.java).use {
            awaitText("GitHub")
        }
    }
}
