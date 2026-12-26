package com.ghostdesk.android.ui.walkie

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.ghostdesk.android.walkie.SCAN_MS
import com.ghostdesk.android.walkie.WalkieState
import kotlinx.coroutines.delay

/** While the walkie-talkie is on and [state] is on view, channels are looked for, so that the radio marks on the device cards are true. */
@Composable
fun WalkieScan(state: WalkieState, onScan: () -> Unit) {
    val owner = LocalLifecycleOwner.current
    val scan by rememberUpdatedState(onScan)
    LaunchedEffect(owner, state.on) {
        if (state.on) owner.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                scan()
                delay(SCAN_MS)
            }
        }
    }
}
