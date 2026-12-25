package com.ghostdesk.android.ui.viewer

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import kotlinx.coroutines.delay

/** Lies over the page while it loads, and when it could not be reached. It takes the touches, so the page gets none. */
@Composable
internal fun ViewerCover(
    machineName: String,
    error: String?,
    onRetry: () -> Unit,
    onBackToHosts: () -> Unit
) {
    // A page that loads at once shows no ghost.
    val slow by produceState(false) {
        delay(300L)
        value = true
    }
    Surface(modifier = Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        Box(
            modifier = Modifier.verticalScroll(rememberScrollState()).padding(24.dp),
            contentAlignment = Alignment.Center
        ) {
            if (error != null) {
                GhostState(GhostMood.OFFLINE, "Can't reach $machineName", error) {
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        OutlinedButton(onClick = onBackToHosts, shape = MaterialTheme.shapes.small, border = hairlineBorder()) {
                            Text("Computers")
                        }
                        Button(onClick = onRetry, shape = MaterialTheme.shapes.small) {
                            Text("Try again")
                        }
                    }
                }
            } else if (slow) {
                GhostState(GhostMood.WORKING, "Connecting to $machineName", "Loading the screen…")
            }
        }
    }
}
