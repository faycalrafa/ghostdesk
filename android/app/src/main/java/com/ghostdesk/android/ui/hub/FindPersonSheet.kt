package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.OffsetMapping
import androidx.compose.ui.text.input.TransformedText
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.reach.NetFound
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.ui.settings.SettingsUpdate
import com.ghostdesk.android.ui.shell.AppSheet
import kotlinx.coroutines.delay

/** The 16 hex digits of a typed device code, with or without dashes. */
internal fun findCodeDigits(text: String): String = text.filter { it.isDigit() || it.lowercaseChar() in 'a'..'f' }.take(16).uppercase()

/** Digits in groups of four, as a device code is shown. */
internal fun findCodeGroups(digits: String): String = digits.chunked(4).joinToString("-")

private val grouped = VisualTransformation { text ->
    val digits = text.text
    TransformedText(AnnotatedString(findCodeGroups(digits)), object : OffsetMapping {
        override fun originalToTransformed(offset: Int) = offset + maxOf(0, offset - 1) / 4
        override fun transformedToOriginal(offset: Int) = minOf(offset - offset / 5, digits.length)
    })
}

/** Somebody looked for by username and device code; [find] answers on another thread. */
internal class FindPerson(private val find: (String, String, (NetFound?, String) -> Unit) -> Unit) {
    var open by mutableStateOf(false)
        private set
    var user by mutableStateOf("")
        private set
    var code by mutableStateOf("")
        private set
    var searching by mutableStateOf(false)
        private set
    var found by mutableStateOf<NetFound?>(null)
        private set
    var problem by mutableStateOf("")
        private set
    private var asked = 0

    fun show() {
        hide()
        user = ""
        code = ""
        open = true
    }

    fun hide() {
        open = false
        forget()
    }

    private fun forget() {
        asked++
        searching = false
        found = null
        problem = ""
    }

    fun type(user: String = this.user, code: String = this.code) {
        this.user = user.take(32)
        this.code = findCodeDigits(code)
        forget()
    }

    fun search() {
        forget()
        searching = true
        val of = asked
        find(user.trim(), code) { who, why ->
            if (of != asked) return@find
            searching = false
            found = who
            problem = why
        }
    }
}

@Composable
internal fun FindPersonSheet(finder: FindPerson, on: Boolean, account: Boolean, onUpdate: SettingsUpdate, say: (String) -> Unit) {
    if (!finder.open) return
    AppSheet(finder::hide) {
        Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text("Add by username", style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.onSurface)
            val button = Modifier.fillMaxWidth().heightIn(min = 48.dp)
            when {
                !on -> {
                    Text("Turn on \"Reach me over the internet\" first.", style = MaterialTheme.typography.bodyMedium)
                    Button(onClick = { onUpdate { it.copy(internet = true) } }, modifier = button, shape = MaterialTheme.shapes.small) {
                        Text("Turn on")
                    }
                }
                !account -> Text("Set a username and passkey first.", style = MaterialTheme.typography.bodyMedium)
                else -> Search(finder, button, say)
            }
        }
    }
}

@Composable
private fun Search(finder: FindPerson, button: Modifier, say: (String) -> Unit) {
    OutlinedTextField(
        value = finder.user, onValueChange = { finder.type(user = it) }, modifier = Modifier.fillMaxWidth(),
        label = { Text("Username") }, singleLine = true, shape = MaterialTheme.shapes.medium,
        keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.None, autoCorrectEnabled = false)
    )
    OutlinedTextField(
        value = finder.code, onValueChange = { finder.type(code = it) }, modifier = Modifier.fillMaxWidth(),
        label = { Text("Device code") }, singleLine = true, shape = MaterialTheme.shapes.medium,
        textStyle = CodeTextStyle.copy(color = MaterialTheme.colorScheme.onSurface), visualTransformation = grouped,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii, autoCorrectEnabled = false)
    )
    val polite = Modifier.semantics { liveRegion = LiveRegionMode.Polite }
    if (finder.searching) {
        var slow by remember { mutableStateOf(false) }
        LaunchedEffect(Unit) {
            delay(300)
            slow = true
        }
        Text("Looking for ${nearbyPlain(finder.user.trim())}…", polite, style = MaterialTheme.typography.bodyMedium)
        if (slow) LinearProgressIndicator(Modifier.fillMaxWidth())
    }
    if (finder.problem.isNotEmpty()) Text(finder.problem, polite, MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodyMedium)
    val found = finder.found
    if (found == null) {
        Button(
            onClick = finder::search, modifier = button, shape = MaterialTheme.shapes.small,
            enabled = !finder.searching && finder.user.isNotBlank() && finder.code.length == 16
        ) { Text("Find") }
    } else {
        val name = nearbyPlain(found.name)
        Text(name, polite, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface)
        Text(nearbyCode(found.id).orEmpty(), style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Button(
            onClick = {
                val device = NearbyHub.devices.value.find { it.id == found.id }
                if (device == null) say("That device cannot be reached now.")
                else say(NearbyHub.addFriend(device, say) ?: "Asked $name to be friends")
                finder.hide()
            },
            modifier = button, shape = MaterialTheme.shapes.small
        ) { Text("Add as a friend") }
    }
}
