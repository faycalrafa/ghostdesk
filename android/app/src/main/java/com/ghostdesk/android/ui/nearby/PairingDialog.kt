package com.ghostdesk.android.ui.nearby

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.ghostdesk.android.nearby.NEARBY_PAIR_TITLE
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPairing
import com.ghostdesk.android.nearby.nearbyPairingFailure
import com.ghostdesk.android.nearby.nearbyQuoted
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** Whose passkey is being typed. */
sealed interface PasskeyPrompt {
    data object Own : PasskeyPrompt
    data class Theirs(val device: NearbyDevice) : PasskeyPrompt
}

/** Why a passkey was not taken. Each one is new, so that the same [text] is shown again. */
class PasskeyProblem(val text: String)

/**
 * What the pairing dialog shows after the hub reported [now]. Nothing ever takes the place of what is [shown], not even
 * of a failed pairing: whoever has just compared its number would confirm the next device with the same tap.
 * [left] is the pairing that the owner gave up last, [free] whether no other dialog is open, [closed] the last pairing whose
 * end was seen.
 */
internal fun nextPairing(
    shown: NearbyPairing?, now: NearbyPairing?, left: String?, free: Boolean, closed: String? = null
): NearbyPairing? = when {
    shown != null && shown.finished -> shown
    shown != null -> if (now?.id == shown.id) now else shown.copy(state = NearbyPairState.FAILED, reason = "")
    now == null || !free || now.id == closed -> null
    now.id == left -> now.takeIf { it.state == NearbyPairState.PAIRED } // too late to give up, so say it
    else -> now.takeIf { it.incoming && it.state == NearbyPairState.COMPARE || it.unasked }
}

/** Not where the other device has no passkey or cannot pair at all. */
internal fun offersPasskey(pairing: NearbyPairing, byPasskey: Boolean): Boolean =
    !pairing.incoming && pairing.state != NearbyPairState.PAIRED && pairing.state != NearbyPairState.CONFIRMED &&
        !(byPasskey && pairing.state == NearbyPairState.CONNECTING) && pairing.reason != "nopasskey" && pairing.reason != "version"

/** What the pairing dialogs show. It outlasts the screen, which may be made anew at any time. Holds no passkey. */
class PairingFlow(private val onMessage: (String) -> Unit) {
    private val shownNow = MutableStateFlow<NearbyPairing?>(null)
    private val promptNow = MutableStateFlow<PasskeyPrompt?>(null)
    private val problemNow = MutableStateFlow<PasskeyProblem?>(null)
    private val savingNow = MutableStateFlow(false)
    private var device: NearbyDevice? = null
    private var left: String? = null

    /** At first the one that ended before this screen was there: that is no news. */
    private var closed: String? = NearbyHub.pairing.value?.takeIf { it.finished }?.id

    val shown: StateFlow<NearbyPairing?> = shownNow.asStateFlow()
    val prompt: StateFlow<PasskeyPrompt?> = promptNow.asStateFlow()

    /** Why the passkey last typed was not taken. */
    val problem: StateFlow<PasskeyProblem?> = problemNow.asStateFlow()
    val saving: StateFlow<Boolean> = savingNow.asStateFlow()
    var byPasskey = false
        private set

    /** Returns what is wrong when pairing cannot start. */
    fun start(device: NearbyDevice, passkey: String? = null): String? {
        NearbyHub.pair(device, passkey)?.let { return it }
        this.device = device
        byPasskey = passkey != null
        left = null
        promptNow.value = null
        shownNow.value = NearbyHub.pairing.value?.takeIf { it.peerId == device.id }
        return null
    }

    fun follow(now: NearbyPairing?, free: Boolean) {
        // Removed again, perhaps with the button of its notification: there is nothing left to tell.
        val gone = now?.unasked == true && NearbyHub.pairedDevices.value.none { it.id == now.peerId }
        shownNow.value = nextPairing(shownNow.value, now, left, free, if (gone) now.id else closed)
    }

    fun match() {
        shownNow.value?.let { NearbyHub.answerPairing(it.id, true) }
    }

    /** Closes the dialog; a pairing that is not over is given up. */
    fun leave() {
        val pairing = shownNow.value ?: return
        if (pairing.finished) closed = pairing.id else left = pairing.id
        shownNow.value = null
        if (!pairing.finished && !NearbyHub.answerPairing(pairing.id, false)) NearbyHub.cancelPairing(pairing.id)
    }

    /** Removes the device that has just been paired without asking. */
    fun remove() {
        shownNow.value?.let { NearbyHub.unpair(it.peerId) }
        leave()
    }

    private fun ask(prompt: PasskeyPrompt) {
        problemNow.value = null
        promptNow.value = prompt
    }

    fun askOwnPasskey() = ask(PasskeyPrompt.Own)

    fun useTheirPasskey() {
        device?.let { ask(PasskeyPrompt.Theirs(it)) }
        leave()
    }

    fun closePrompt() {
        if (!savingNow.value) promptNow.value = null
    }

    fun submit(passkey: String) {
        when (val prompt = promptNow.value) {
            null -> return
            is PasskeyPrompt.Theirs -> {
                // Its address may have changed while the passkey was typed.
                val device = NearbyHub.devices.value.find { it.id == prompt.device.id } ?: prompt.device
                problemNow.value = start(device, passkey)?.let(::PasskeyProblem)
            }
            PasskeyPrompt.Own -> {
                problemNow.value = null
                savingNow.value = true
                NearbyHub.setPasskey(passkey) { wrong ->
                    problemNow.value = wrong?.let(::PasskeyProblem)
                    if (wrong == null) promptNow.value = null
                    savingNow.value = false
                }
            }
        }
    }

    fun removePasskey() = NearbyHub.setPasskey(null) { wrong -> wrong?.let(onMessage) }
}

/** The dialog that pairing needs right now, if any. [free] is whether no other dialog is open. */
@Composable
fun PairingDialogs(flow: PairingFlow, hasPasskey: Boolean, free: Boolean) {
    val shown by flow.shown.collectAsState()
    val prompt by flow.prompt.collectAsState()
    val problem by flow.problem.collectAsState()
    val saving by flow.saving.collectAsState()
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val open = free && prompt == null
    // Only on screen: a request that came and ended unseen has its notification. Again once the last one is closed.
    LaunchedEffect(lifecycle, open, shown == null) {
        lifecycle.repeatOnLifecycle(Lifecycle.State.STARTED) { NearbyHub.pairing.collect { flow.follow(it, open) } }
    }
    shown?.let { PairingDialog(it, flow.byPasskey, flow::match, flow::useTheirPasskey, flow::leave, hasPasskey, flow::remove) }
    prompt?.let { PasskeyDialog(it, hasPasskey, problem, saving, flow::submit, flow::closePrompt) }
}

/** In the look of the request dialog. Without [go] there is only the button that leaves. */
@Composable
internal fun PairingAlert(
    title: String, properties: DialogProperties, ready: Boolean, cover: DialogCover, leave: String, go: String?,
    onLeave: () -> Unit, onGo: () -> Unit, content: @Composable () -> Unit
) {
    AlertDialog(
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        properties = properties,
        onDismissRequest = onLeave,
        title = { Text(title, style = MaterialTheme.typography.titleLarge) },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                cover.Notice()
                content()
            }
        },
        dismissButton = {
            OutlinedButton(
                onClick = onLeave,
                enabled = ready,
                modifier = Modifier.heightIn(min = 48.dp),
                shape = MaterialTheme.shapes.small,
                border = hairlineBorder()
            ) { Text(leave) }
        },
        confirmButton = {
            if (go != null) {
                Button(
                    onClick = onGo,
                    enabled = ready,
                    modifier = cover.uncovered().heightIn(min = 48.dp),
                    shape = MaterialTheme.shapes.small
                ) { Text(go) }
            }
        }
    )
}

/** What the other device cannot choose comes first. */
@Composable
internal fun PairingPeer(code: String, name: String) = Column {
    Text("Code $code", style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurface)
    Text(nearbyQuoted(name), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

/** One pairing, from connecting to its end. Until then it leaves only through its buttons. */
@Composable
fun PairingDialog(
    pairing: NearbyPairing, byPasskey: Boolean, onMatch: () -> Unit, onUsePasskey: () -> Unit, onLeave: () -> Unit,
    hasPasskey: Boolean = false, onRemove: () -> Unit = {}
) {
    var removing by remember(pairing.id) { mutableStateOf(false) }
    // Also after a tap, so that the second of two never reaches what comes next.
    var ready by rememberSettled(pairing.id, pairing.state, removing)
    val cover = remember { DialogCover() }
    fun once(action: () -> Unit) {
        ready = false
        action()
    }
    val state = pairing.state
    PairingAlert(
        title = when (state) {
            NearbyPairState.PAIRED -> "Paired"
            NearbyPairState.FAILED -> "Not paired"
            else -> NEARBY_PAIR_TITLE
        },
        properties = DialogProperties(dismissOnBackPress = pairing.finished, dismissOnClickOutside = false),
        ready = ready,
        cover = cover,
        leave = when (state) {
            NearbyPairState.PAIRED -> "Done"
            NearbyPairState.FAILED -> "Close"
            else -> "Cancel"
        },
        go = "They match".takeIf { state == NearbyPairState.COMPARE },
        onLeave = { if (ready) once(onLeave) },
        onGo = { once(onMatch) }
    ) {
        PairingPeer(pairing.code, pairing.name)
        val comparing = state == NearbyPairState.COMPARE || state == NearbyPairState.CONFIRMED
        if (comparing) {
            Text(
                text = pairing.number,
                style = MaterialTheme.typography.displaySmall,
                color = MaterialTheme.colorScheme.onSurface,
                textAlign = TextAlign.Center,
                // Digit by digit, as the other owner reads it.
                modifier = Modifier.fillMaxWidth().semantics { contentDescription = pairing.number.toList().joinToString(" ") }
            )
        }
        Text(
            text = when (state) {
                NearbyPairState.CONNECTING -> if (byPasskey) "Checking the passkey…" else "Connecting to the other device…"
                NearbyPairState.COMPARE -> "Does the other device show this number?"
                NearbyPairState.CONFIRMED -> "Waiting for the other device to confirm…"
                NearbyPairState.PAIRED ->
                    if (removing) removalQuestion(hasPasskey) else "Files between the two devices now start without asking."
                NearbyPairState.FAILED -> nearbyPairingFailure(pairing.reason)
            },
            style = MaterialTheme.typography.bodyMedium,
            color = if (comparing) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.onSurface,
            textAlign = if (comparing) TextAlign.Center else TextAlign.Start,
            modifier = Modifier.fillMaxWidth().semantics { liveRegion = LiveRegionMode.Polite }
        )
        if (offersPasskey(pairing, byPasskey)) WideButton("Use their passkey", ready) { once(onUsePasskey) }
        if (pairing.unasked) {
            // Keep is where Remove was, so that tapping twice removes nothing.
            WideButton(if (removing) "Keep" else "Remove", ready) { once { removing = !removing } }
            if (removing) WideButton("Remove", ready) { once(onRemove) }
        }
    }
}

@Composable
private fun WideButton(text: String, ready: Boolean, onClick: () -> Unit) = OutlinedButton(
    onClick = onClick,
    enabled = ready,
    modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
    shape = MaterialTheme.shapes.small,
    border = hairlineBorder()
) { Text(text) }
