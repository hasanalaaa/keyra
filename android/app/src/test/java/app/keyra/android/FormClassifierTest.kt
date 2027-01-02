package app.keyra.android

import android.text.InputType
import app.keyra.android.api.What
import app.keyra.android.autofill.FieldInfo
import app.keyra.android.autofill.FormClassifier
import app.keyra.android.autofill.passwordToSave
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class FormClassifierTest {
    private val text = InputType.TYPE_CLASS_TEXT
    private val password = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
    private val email = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_EMAIL_ADDRESS

    @Test
    fun nativeLoginWithHints() {
        val form = FormClassifier.classify(
            listOf(
                FieldInfo(0, hints = listOf("username"), inputType = text),
                FieldInfo(1, hints = listOf("password"), inputType = password),
            ),
        )
        assertEquals(listOf(0), form.usernames)
        assertEquals(listOf(1), form.passwords)
        assertEquals(listOf(What.BOTH to listOf(0), What.PASSWORD to listOf(1)), form.offers())
    }

    @Test
    fun passwordFieldArmsPasswordOnly() {
        val form = FormClassifier.classify(
            listOf(
                FieldInfo(0, inputType = email),
                FieldInfo(1, inputType = password),
            ),
        )
        assertEquals(listOf(0), form.usernames)
        assertEquals(What.PASSWORD, form.offers().single { 1 in it.second }.first)
    }

    @Test
    fun webFormByHtmlAttributes() {
        val form = FormClassifier.classify(
            listOf(
                FieldInfo(0, htmlType = "search", idEntry = "q"),
                FieldInfo(1, htmlType = "text", htmlAutocomplete = "username"),
                FieldInfo(2, htmlType = "password", htmlAutocomplete = "current-password"),
            ),
        )
        assertEquals(listOf(1), form.usernames)
        assertEquals(listOf(2), form.passwords)
    }

    @Test
    fun usernameIsTheTextFieldBeforeThePassword() {
        val form = FormClassifier.classify(
            listOf(
                FieldInfo(0, inputType = text, idEntry = "search_box"),
                FieldInfo(1, inputType = text, idEntry = "field1"),
                FieldInfo(2, inputType = password, idEntry = "field2"),
            ),
        )
        assertEquals(listOf(1), form.usernames)
        assertEquals(listOf(2), form.passwords)
    }

    @Test
    fun usernameStepOfATwoStepLogin() {
        val form = FormClassifier.classify(listOf(FieldInfo(0, inputType = text, idEntry = "login_email")))
        assertEquals(listOf(0), form.usernames)
        assertEquals(listOf(What.USERNAME to listOf(0)), form.offers())
    }

    @Test
    fun ignoresSearchAndCodeFields() {
        val form = FormClassifier.classify(
            listOf(
                FieldInfo(0, inputType = text, hint = "Search"),
                FieldInfo(1, htmlType = "text", htmlAutocomplete = "one-time-code"),
            ),
        )
        assertTrue(form.empty)
    }

    @Test
    fun arabicFieldNames() {
        val form = FormClassifier.classify(
            listOf(
                FieldInfo(0, inputType = text, hint = "اسم المستخدم"),
                FieldInfo(1, inputType = text, hint = "كلمة المرور"),
            ),
        )
        assertEquals(listOf(0), form.usernames)
        assertEquals(listOf(1), form.passwords)
    }

    // Android asks once per screen and shows the same suggestions when the user moves from the
    // username to the password field, so each field needs its own.
    @Test
    fun everyFieldOffersWhatBelongsInIt() {
        val form = FormClassifier.classify(listOf(FieldInfo(0, inputType = email), FieldInfo(1, inputType = password)))
        assertEquals(What.BOTH, form.offers().single { 0 in it.second }.first)
        assertEquals(What.PASSWORD, form.offers().single { 1 in it.second }.first)
        val lone = FormClassifier.classify(listOf(FieldInfo(0, inputType = password)))
        assertEquals(listOf(What.PASSWORD to listOf(0)), lone.offers())
    }

    @Test
    fun maskedCardAndOneTimeCodesAreNotPasswords() {
        for (field in listOf(
            FieldInfo(1, htmlType = "password", htmlAutocomplete = "cc-csc"),
            FieldInfo(1, htmlType = "password", htmlAutocomplete = "one-time-code"),
            FieldInfo(1, hints = listOf("creditCardSecurityCode"), inputType = password),
            FieldInfo(1, hints = listOf("smsOTPCode"), inputType = password),
        )) {
            assertTrue("$field", FormClassifier.classify(listOf(FieldInfo(0, htmlType = "text", idEntry = "cardnumber"), field)).empty)
        }
    }

    @Test
    fun aChangedPasswordIsSavedNotTheOldOne() {
        assertEquals("new", passwordToSave(listOf("old", "new", "new")))
        assertEquals("new", passwordToSave(listOf("new", "new", "old")))
        assertEquals("new", passwordToSave(listOf("old", "new")))
        assertEquals("pw", passwordToSave(listOf("", "pw", "")))
        assertEquals("", passwordToSave(listOf("", "")))
        assertEquals("", passwordToSave(emptyList()))
    }
}
