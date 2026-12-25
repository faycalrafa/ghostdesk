package com.ghostdesk.android.ui.nearby

import android.view.inputmethod.EditorInfo
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.InterceptPlatformTextInput
import androidx.compose.ui.platform.PlatformTextInputMethodRequest
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.SecureFlagPolicy
import com.ghostdesk.android.nearby.nearbyNewPasskeyProblem
import com.ghostdesk.android.nearby.nearbyPasskeyProblem

/**
 * Asks for the passkey of another device, or twice for a new one of this phone, as only dots are shown. The passkey is
 * kept nowhere but here, and never in a screenshot.
 */
@Composable
fun PasskeyDialog(
    prompt: PasskeyPrompt, hasPasskey: Boolean, problem: PasskeyProblem?, saving: Boolean, onSubmit: (String) -> Unit, onCancel: () -> Unit
) {
    val own = prompt == PasskeyPrompt.Own
    val change = remember { hasPasskey } // saving the new one must not change the title
    var typed by remember { mutableStateOf("") }
    var first by remember { mutableStateOf<String?>(null) }
    var wrong by remember(problem) { mutableStateOf(problem?.text.orEmpty()) }
    val again = first != null
    val settled by rememberSettled(again, saving)
    val ready = settled && !saving
    val cover = remember { DialogCover() }

    fun submit() {
        if (!ready) return
        val passkey = typed
        val before = first
        wrong = (if (before != null) null else if (own) nearbyNewPasskeyProblem(passkey) else nearbyPasskeyProblem(passkey)).orEmpty()
        if (wrong.isNotEmpty()) return // may be corrected
        typed = ""
        first = if (own && before == null) passkey else null
        if (own && before == null) return
        if (own && before != passkey) wrong = "The two passkeys differ. Start again." else onSubmit(passkey)
    }

    PairingAlert(
        title = if (!own) "Use their passkey" else if (change) "Change the passkey" else "Set a passkey",
        properties = DialogProperties(dismissOnClickOutside = false, securePolicy = SecureFlagPolicy.SecureOn),
        ready = ready,
        cover = cover,
        leave = "Cancel",
        go = if (!own) "Pair" else if (again) "Set passkey" else "Next",
        onLeave = onCancel,
        onGo = ::submit
    ) {
        if (prompt is PasskeyPrompt.Theirs) {
            PairingPeer(prompt.device.code, prompt.device.name)
        } else {
            Text(
                text = "Whoever types it on their device is paired with this phone at once.",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        PasskeyField(
            value = typed,
            label = if (!own) "Their passkey" else if (again) "The same again" else "New passkey",
            hint = when {
                wrong.isNotEmpty() -> wrong
                saving -> "Saving the passkey…"
                !own -> "The one its owner has set on that device."
                again -> "Type the same passkey once more."
                else -> "6 to 64 characters"
            },
            wrong = wrong.isNotEmpty(),
            action = if (own && !again) ImeAction.Next else ImeAction.Done,
            onAction = ::submit
        ) {
            if (!saving) typed = it
            wrong = ""
        }
    }
}

/** Hidden, and not learned by the keyboard. */
@OptIn(ExperimentalComposeUiApi::class)
@Composable
private fun PasskeyField(
    value: String, label: String, hint: String, wrong: Boolean, action: ImeAction, onAction: () -> Unit, onChange: (String) -> Unit
) {
    val focus = remember { FocusRequester() }
    LaunchedEffect(focus) { focus.requestFocus() }
    InterceptPlatformTextInput(
        interceptor = { request, next ->
            next.startInputMethod(PlatformTextInputMethodRequest { info ->
                request.createInputConnection(info).also { info.imeOptions = info.imeOptions or EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING }
            })
        }
    ) {
        OutlinedTextField(
            value = value,
            onValueChange = onChange,
            modifier = Modifier.fillMaxWidth().focusRequester(focus),
            label = { Text(label) },
            supportingText = { Text(hint, modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite }) },
            isError = wrong,
            singleLine = true,
            shape = MaterialTheme.shapes.medium,
            visualTransformation = PasswordVisualTransformation(),
            keyboardOptions = KeyboardOptions(
                capitalization = KeyboardCapitalization.None,
                autoCorrectEnabled = false,
                keyboardType = KeyboardType.Password,
                imeAction = action
            ),
            keyboardActions = KeyboardActions { onAction() }
        )
    }
}
