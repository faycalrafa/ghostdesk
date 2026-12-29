package com.ghostdesk.android.ui.live

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import com.ghostdesk.android.call.CALL_RING_MS
import com.ghostdesk.android.call.CallState
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.ui.call.Explain
import com.ghostdesk.android.ui.call.Question
import com.ghostdesk.android.ui.call.rememberHands
import com.ghostdesk.android.ui.call.rememberProjection
import kotlinx.coroutines.delay

/** The question dialog for a friend's live screen request (R21). */
@Composable
internal fun LiveAskDialog(name: String, control: Boolean, key: String, refuse: () -> Unit, allow: () -> Unit) {
    Question(
        if (control) "$name wants to see and control this phone. Your whole screen is shown."
        else "$name wants to see this screen.",
        if (control) "Allow control" else "Share screen",
        key,
        refuse,
        allow
    )
}

/** Handles incoming live screen requests and mid-session control questions. */
@Composable
internal fun LiveAsk() {
    val live = NearbyHub.live
    val state by live.state.collectAsState()
    val view by live.view.collectAsState()
    if (state.friendLook) return FriendLiveAsk(state)
    val what = state.ask
    if (what.isEmpty()) return
    val name = nearbyPlain(state.name)
    val control = what == "control"
    var explain by rememberSaveable(state.id, what) { mutableStateOf(false) }
    val hands = rememberHands()
    val projection = rememberProjection(control = control) { data ->
        if (data == null) live.say(what, false) else live.share(data) { live.say(what, true) }
    }
    fun allow() {
        live.agreeing(what)
        if (control && !hands) explain = true
        else if (view.screen) live.say(what, true)
        else projection()
    }
    LaunchedEffect(explain, hands) {
        if (explain && hands) {
            explain = false
            allow()
        }
    }
    // Own devices and control-mode requests auto-answer when hands and screen are ready.
    val auto = state.incoming && (state.own || state.want == "control")
    LaunchedEffect(auto, hands) { if (auto && control && hands && view.screen) live.say(what, true) }
    if (auto && !explain && !(control && !hands)) return
    if (explain) Explain(name, { live.agreeing(what) }) { live.say(what, false) }
    else LiveAskDialog(name, control, state.id + what, { live.say(what, false) }, ::allow)
}

/** A friend's live screen request (R21): owner's yes, accessibility when controlling, then Android's question. */
@Composable
private fun FriendLiveAsk(state: CallState) {
    val live = NearbyHub.live
    val name = nearbyPlain(state.name)
    val control = state.want != "view"
    var agreed by rememberSaveable(state.id) { mutableStateOf(false) }
    var asked by rememberSaveable(state.id) { mutableStateOf(false) }
    val hands = rememberHands()
    val refuse = { if (live.state.value.friendLook) live.hangUp() }
    val projection = rememberProjection(control = control) { data ->
        if (data != null) live.share(data) else refuse()
    }
    LaunchedEffect(state.id) {
        delay((state.since + CALL_RING_MS - System.currentTimeMillis()).coerceAtLeast(0L))
        refuse()
    }
    LaunchedEffect(agreed, hands) {
        if (agreed && (!control || hands) && !asked) {
            asked = true
            projection()
        }
    }
    if (!agreed) LiveAskDialog(name, control, state.id, refuse) { agreed = true }
    else if (control && !hands) Explain(name, {}, refuse)
}
