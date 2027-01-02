package app.keyra.android

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.w3c.dom.Element
import java.io.File
import javax.xml.parsers.DocumentBuilderFactory

class ManifestTest {
    // Keyra connecting to this phone is a keyboard appearing: an activity that does not take that
    // change is restarted, and the press it waits for, or the login it is about to save, is gone.
    @Test
    fun aKeyboardAppearingRestartsNoScreen() {
        val doc = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(File("src/main/AndroidManifest.xml"))
        val activities = doc.getElementsByTagName("activity")
        assertEquals(3, activities.length)
        for (i in 0 until activities.length) {
            val activity = activities.item(i) as Element
            val handled = activity.getAttribute("android:configChanges").split('|')
            assertTrue(activity.getAttribute("android:name"), handled.containsAll(listOf("keyboard", "keyboardHidden", "navigation", "orientation", "screenSize")))
        }
    }
}
