package com.ghostdesk.android.ui.account

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.ghost.GhostCanvas
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.nearby.SmallButton
import com.ghostdesk.android.ui.nearby.rememberSettled
import kotlinx.coroutines.delay

private const val MISMATCH = "The two passkeys differ. Type them again."

/** The first start, and changing the username and passkey. The passkey is never kept beyond this screen. */
@Composable
fun AccountScreen(
    current: String?,
    changing: Boolean,
    busy: Boolean,
    error: String?,
    onSave: (user: String, passkey: String) -> Unit,
    onLater: () -> Unit,
    /** Takes the account from a device that has it; null where that cannot be done. */
    onScan: (() -> Unit)? = null
) {
    var user by rememberSaveable { mutableStateOf(current.orEmpty()) }
    // Not saveable: Android would keep them outside the app.
    var passkey by remember { mutableStateOf("") }
    var repeated by remember { mutableStateOf("") }
    var mismatch by remember { mutableStateOf(false) }
    fun save() {
        mismatch = passkey != repeated
        if (mismatch) {
            passkey = ""
            repeated = ""
        } else {
            onSave(user, passkey)
        }
    }
    BackHandler(enabled = changing, onBack = onLater)
    // The first start says below that the switch is on, so the card above the chats need not.
    val context = LocalContext.current
    if (!changing) LaunchedEffect(Unit) { NearbyHub.settings(context).update { it.copy(internetTold = true) } }
    var arrived by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) {
        delay(500L)
        arrived = true
    }

    val tv = LocalTv.current
    val later = remember { FocusRequester() }
    val laterButton: @Composable (Modifier) -> Unit = { modifier ->
        OutlinedButton(
            onClick = onLater,
            enabled = !busy,
            modifier = modifier.heightIn(min = 48.dp),
            shape = MaterialTheme.shapes.small,
            border = hairlineBorder()
        ) { Text(if (changing) "Cancel" else "Later") }
    }
    if (tv) LaunchedEffect(Unit) { runCatching { later.requestFocus() } }

    Surface(modifier = Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        Column(
            modifier = Modifier
                .safeDrawingPadding()
                .imePadding()
                .verticalScroll(rememberScrollState())
                .padding(20.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            GhostCanvas(
                mood = when {
                    busy -> GhostMood.WORKING
                    arrived -> GhostMood.CALM
                    else -> GhostMood.POP
                },
                modifier = Modifier.align(Alignment.CenterHorizontally).padding(vertical = 8.dp).size(112.dp)
            )
            Text(
                text = if (changing) "Username and passkey" else "Set up your devices",
                style = MaterialTheme.typography.headlineSmall,
                color = MaterialTheme.colorScheme.onBackground
            )
            Text(
                text = if (changing) "This unpairs your devices until they have the new passkey too."
                else "Use the same username and passkey on each of your devices. They pair by themselves.",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            if (tv) {
                Text(
                    "Typing with a remote is slow. A phone with the Lightsout remote can type it.",
                    style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface
                )
                laterButton(Modifier.focusRequester(later))
            }
            if (onScan != null) {
                OutlinedButton(
                    onClick = onScan, enabled = !busy, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
                    shape = MaterialTheme.shapes.small, border = hairlineBorder()
                ) { Text("Scan from another device") }
            }
            Field("Username", user, { user = it }, secret = false, enabled = !busy)
            if (!changing) Text(
                "With a username, people who know it and your device code can reach you over the internet. " +
                    "You can turn this off in Settings.",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Field("Passkey", passkey, { passkey = it }, secret = true, enabled = !busy)
            Field("Repeat passkey", repeated, { repeated = it }, secret = true, enabled = !busy)
            Text(
                text = if (mismatch) MISMATCH else error ?: "A passkey needs 8 to 64 characters.",
                style = MaterialTheme.typography.bodySmall,
                color = if (mismatch || error != null) MaterialTheme.colorScheme.error
                else MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite }
            )
            if (busy) LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp, Alignment.End)
            ) {
                if (!tv) laterButton(Modifier)
                Button(
                    onClick = ::save,
                    enabled = !busy && user.isNotBlank() && passkey.isNotEmpty() && repeated.isNotEmpty(),
                    modifier = Modifier.heightIn(min = 48.dp),
                    shape = MaterialTheme.shapes.small
                ) { Text("Save") }
            }
        }
    }
}

@Composable
private fun Field(label: String, value: String, onChange: (String) -> Unit, secret: Boolean, enabled: Boolean) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        singleLine = true,
        enabled = enabled,
        visualTransformation = if (secret) PasswordVisualTransformation() else VisualTransformation.None,
        keyboardOptions = KeyboardOptions(
            autoCorrectEnabled = false,
            keyboardType = if (secret) KeyboardType.Password else KeyboardType.Text,
            imeAction = if (label == "Repeat passkey") ImeAction.Done else ImeAction.Next
        ),
        shape = MaterialTheme.shapes.small,
        modifier = Modifier.fillMaxWidth()
    )
}

/** `Username and passkey` in the settings. Removing asks first, and nothing goes by a double tap. */
@Composable
fun AccountSetting(account: String?, onChange: () -> Unit, onRemove: () -> Unit) {
    var removing by remember { mutableStateOf(false) }
    val ready by rememberSettled(removing, account)
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Column {
            Text(
                text = if (removing) "Remove them?" else "Username and passkey",
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface
            )
            Text(
                text = when {
                    removing -> "Unpairs your devices."
                    account != null -> nearbyPlain(account)
                    else -> "Not set"
                },
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            when {
                removing -> {
                    SmallButton("Remove", "Remove username and passkey") {
                        if (ready) {
                            removing = false
                            onRemove()
                        }
                    }
                    SmallButton("Keep", "Keep username and passkey") { if (ready) removing = false }
                }
                account == null -> TextButton(onClick = onChange) { Text("Set up") }
                else -> {
                    SmallButton("Change", "Change username and passkey") { if (ready) onChange() }
                    SmallButton("Remove", "Remove username and passkey") { if (ready) removing = true }
                }
            }
        }
    }
}
