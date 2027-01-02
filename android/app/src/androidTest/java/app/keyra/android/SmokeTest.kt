package app.keyra.android

import android.content.Intent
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
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import java.net.HttpURLConnection
import java.net.URL

/**
 * On a device or emulator, against a running mock (android/README.md):
 *   -e keyraUrl http://10.0.2.2:8787 -e keyraToken keyra_…
 */
@RunWith(AndroidJUnit4::class)
class SmokeTest {
    // Use the same tree accessibility services see. Avoid Espresso's reflective
    // InputManager.getInstance call which is unavailable on API 36.1.
    private fun node(root: AccessibilityNodeInfo?, match: (AccessibilityNodeInfo) -> Boolean): AccessibilityNodeInfo? {
        if (root == null || match(root)) return root
        return (0 until root.childCount).firstNotNullOfOrNull { node(root.getChild(it), match) }
    }

    private fun shown(match: (AccessibilityNodeInfo) -> Boolean) =
        node(InstrumentationRegistry.getInstrumentation().uiAutomation.rootInActiveWindow, match)

    private fun shown(text: String) = shown { it.text?.toString() == text || it.contentDescription?.toString() == text }

    private fun awaitText(text: String): AccessibilityNodeInfo {
        val end = SystemClock.elapsedRealtime() + 15_000
        while (SystemClock.elapsedRealtime() < end) {
            shown(text)?.let { return it }
            SystemClock.sleep(100)
        }
        throw AssertionError("Expected accessible text did not appear")
    }

    private fun click(id: Int) {
        var target: AccessibilityNodeInfo? = awaitText(context.getString(id))
        while (target != null && !target.isClickable) target = target.parent
        assertTrue(target!!.performAction(AccessibilityNodeInfo.ACTION_CLICK))
    }

    /** What the mock calls simulated hardware: the button, a device that pairs. */
    private fun mock(path: String, body: JSONObject): Int {
        val conn = URL("$url/__mock/$path").openConnection() as HttpURLConnection
        conn.requestMethod = "POST"
        conn.doOutput = true
        conn.setRequestProperty("Content-Type", "application/json")
        conn.outputStream.use { it.write(body.toString().toByteArray()) }
        return conn.responseCode
    }

    /** A token has 10 requests in any 10 s (SPEC §17), shared by every test and the app under test. */
    private fun quiet() = SystemClock.sleep(10_000)

    private fun press() = mock("button", JSONObject().put("press", "short"))

    private fun pairDevice(name: String) {
        val end = SystemClock.elapsedRealtime() + 5_000
        while (mock("ble", JSONObject().put("pair", name)) != 200) { // the press is still being handled
            assertTrue("pairing did not open", SystemClock.elapsedRealtime() < end)
            SystemClock.sleep(100)
        }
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
        quiet()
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

    // Needs a mock that was just started: it pairs two devices, and Keyra keeps at most four.
    @Test
    fun pairingMarksOnlyTheDeviceThatPairsNow() {
        appStore(context).connect(url!!, token!!)
        ActivityScenario.launch(MainActivity::class.java).use {
            awaitText("GitHub")
            // Meanwhile another device pairs, asked for somewhere else.
            Keyra.api(context)!!.pairBle()
            press()
            pairDevice("Sara's tablet")

            click(R.string.target_auto)
            click(R.string.pair_phone)
            click(R.string.pair_start)
            awaitText(context.getString(R.string.press_title))
            SystemClock.sleep(5_000) // two looks at Keyra's list
            assertEquals(null, appStore(context).phone)

            press()
            pairDevice("This Pixel")
            awaitText(context.getString(R.string.pair_done))
            quiet()
            val phone = Keyra.api(context)!!.targets().bonds.single { b -> b.name == "This Pixel" }
            assertEquals(phone.addr, appStore(context).phone)
        }
    }

    @Test
    @Suppress("DEPRECATION") // isChecked: its replacement needs API 36.
    fun talkBackIsToldWhichTargetIsChosen() {
        appStore(context).connect(url!!, token!!)
        ActivityScenario.launch(MainActivity::class.java).use {
            awaitText("GitHub")
            click(R.string.target_auto)
            awaitText(context.getString(R.string.targets_title))
            assertTrue(shown { n -> n.isCheckable && n.isChecked } != null)
        }
    }

    // Keyra forgot the phone: falling back to its own choice would type on the computer instead, unasked.
    @Test
    fun aForgottenTargetIsAskedAboutNotReplaced() {
        appStore(context).connect(url!!, token!!)
        appStore(context).target = "00:11:22:33:44:55"
        ActivityScenario.launch(MainActivity::class.java).use {
            awaitText(context.getString(R.string.targets_title))
            assertEquals("00:11:22:33:44:55", appStore(context).target)
        }
    }

    @Test
    fun aRefusedSaveKeepsThePasswordForAnotherTry() {
        appStore(context).connect("http://10.0.2.2:9", token!!) // nothing answers there
        val intent = SaveActivity.intent(context, Target("example.org", "com.android.chrome"), "test-user", "test-value")
        ActivityScenario.launch<SaveActivity>(intent).use {
            click(R.string.save_button)
            awaitText(context.getString(R.string.err_unreachable))
            awaitText(context.getString(R.string.save_button))
        }
    }

    @Test
    fun aSharedTokenIsUsedOnce() {
        val share = Intent(Intent.ACTION_SEND).setClass(context, MainActivity::class.java)
            .setType("text/plain").putExtra(Intent.EXTRA_TEXT, token)
        appStore(context).address = url
        ActivityScenario.launch<MainActivity>(share).use {
            it.recreate() // before saving: still there
            click(R.string.save)
            awaitText("GitHub")
            it.recreate() // after saving: done with
            awaitText("GitHub")
        }
    }
}
