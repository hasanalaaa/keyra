package app.keyra.android.autofill

import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.os.SystemClock
import android.widget.Toast
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.unit.dp
import app.keyra.android.Keyra
import app.keyra.android.R
import app.keyra.android.api.KeyraApi
import app.keyra.android.match.HostMatcher
import app.keyra.android.match.Target
import app.keyra.android.ui.Contour
import app.keyra.android.ui.Group
import app.keyra.android.ui.KeyraTheme
import app.keyra.android.ui.Press
import app.keyra.android.ui.PressPanel
import app.keyra.android.ui.RowDivider
import app.keyra.android.ui.cancelPress
import app.keyra.android.ui.runPress
import kotlinx.coroutines.launch
import java.security.GeneralSecurityException

/**
 * "Save to Keyra?" after a sign-in or sign-up. The values live only in this screen's memory
 * and the short-lived in-process handoff. Keyra stores them only
 * after its button is pressed. Nothing is written on the phone.
 */
class SaveActivity : ComponentActivity() {
    private var username = ""
    private var password = ""

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        // Rebuilt after the process died: the values are gone on purpose.
        if (savedInstanceState != null) return finish()
        val request = intent.getStringExtra(EXTRA_REQUEST) ?: return finish()
        val draft = slot.take(request) ?: return finish()
        username = draft.username
        password = draft.password
        val web = draft.target.webDomain?.let(HostMatcher::normalize)
        val url = if (web != null) "https://$web" else "androidapp://${draft.target.packageName}"
        val initialTitle = AutofillAuthActivity.label(this, draft.target).removePrefix("www.")
        val length = password.length
        val apiResult: Result<KeyraApi?> = runCatching { Keyra.api(this) }
        val setupError = when {
            apiResult.exceptionOrNull() is GeneralSecurityException -> getString(R.string.err_token_unreadable)
            apiResult.getOrNull() == null -> getString(R.string.not_set_up)
            else -> null
        }
        val api = apiResult.getOrNull()

        setContent {
            KeyraTheme {
                val scope = rememberCoroutineScope()
                var title by remember { mutableStateOf(initialTitle) }
                var error by remember { mutableStateOf(setupError) }
                var press by remember { mutableStateOf<Press?>(null) }

                Surface(shape = MaterialTheme.shapes.extraLarge, color = MaterialTheme.colorScheme.background) {
                    Column(Modifier.verticalScroll(rememberScrollState()).padding(24.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Contour(Modifier.size(24.dp), bold = true)
                            Text(stringResource(R.string.save_title), style = MaterialTheme.typography.headlineSmall, modifier = Modifier.padding(start = 12.dp))
                        }
                        val p = press
                        if (p != null) {
                            PressPanel(
                                state = p,
                                hint = stringResource(R.string.press_body_save),
                                onCancel = {
                                    val w = p as? Press.Waiting
                                    if (w != null && api != null) scope.launch { cancelPress(api, w.requestId) }
                                },
                                onClose = { finish() },
                            )
                        } else {
                            Text(stringResource(R.string.save_body), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            OutlinedTextField(
                                value = title,
                                onValueChange = { title = it },
                                label = { Text(stringResource(R.string.field_title)) },
                                singleLine = true,
                                shape = MaterialTheme.shapes.medium,
                                modifier = Modifier.fillMaxWidth(),
                            )
                            Group {
                                Labeled(stringResource(R.string.field_url), url)
                                if (username.isNotEmpty()) {
                                    RowDivider()
                                    Labeled(stringResource(R.string.field_username), username)
                                }
                                RowDivider()
                                Text(
                                    pluralStringResource(R.plurals.field_password, length, length),
                                    style = MaterialTheme.typography.bodyMedium,
                                    modifier = Modifier.padding(16.dp),
                                )
                            }
                            error?.let { Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodyMedium) }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                                TextButton(onClick = { finish() }, modifier = Modifier.weight(1f).height(52.dp)) { Text(stringResource(R.string.cancel)) }
                                Button(
                                    enabled = api != null,
                                    modifier = Modifier.weight(1f).height(52.dp),
                                    onClick = {
                                        val t = title.trim()
                                        val a = api
                                        if (t.isEmpty()) {
                                            error = getString(R.string.err_title_required)
                                        } else if (a != null) {
                                            val u = username
                                            val pw = password
                                            error = null
                                            scope.launch {
                                                // Once Keyra has it, it holds it until the press or the timeout. Until then
                                                // (locked, busy, out of reach) this is the only copy: back to the form.
                                                runPress(this@SaveActivity, a, { a.save(t, url, u, pw).also { password = "" } }) {
                                                    val refused = it is Press.Done && password.isNotEmpty()
                                                    if (refused) error = (it as Press.Done).text
                                                    press = if (refused) null else it
                                                }
                                            }
                                        }
                                    },
                                ) { Text(stringResource(R.string.save_button)) }
                            }
                        }
                    }
                }
            }
        }
    }

    override fun onDestroy() {
        password = ""
        username = ""
        super.onDestroy()
    }

    companion object {
        private const val EXTRA_REQUEST = "request"
        private val slot = SaveSlot(SystemClock::elapsedRealtime)

        private fun launch(context: Context, request: String) =
            Intent(context, SaveActivity::class.java).putExtra(EXTRA_REQUEST, request)

        fun discardPending() = slot.clear()

        fun pendingIntent(context: Context): Intent? = slot.pending()?.let { launch(context, it) }

        fun intent(context: Context, target: Target, username: String, password: String): Intent {
            val request = slot.offer(SaveDraft(target, username, password))
            val app = context.applicationContext
            Keyra.main.postDelayed({
                if (slot.pending() == request) Toast.makeText(app, R.string.save_resume, Toast.LENGTH_LONG).show()
            }, 2000L)
            // Capture neither the user input nor the activity in the timer.
            Keyra.main.postDelayed({ slot.pending() }, SaveSlot.LIFETIME_MS)
            return launch(context, request)
        }
    }
}

@Composable
private fun Labeled(label: String, value: String) {
    Column(Modifier.padding(16.dp)) {
        Text(label, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(value, style = MaterialTheme.typography.bodyLarge.copy(fontFamily = FontFamily.Monospace, textDirection = TextDirection.Ltr))
    }
}
