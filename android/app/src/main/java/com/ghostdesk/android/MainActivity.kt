package com.ghostdesk.android

import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.OpenableColumns
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.viewModels
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Computer
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.unit.dp
import androidx.lifecycle.lifecycleScope
import com.ghostdesk.android.data.AuthResult
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.UploadResult
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.applyThemedSystemBars
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.ui.hub.HubViewModel
import kotlinx.coroutines.launch

private data class PendingShare(
    val uris: List<Uri> = emptyList(),
    val text: String? = null
)

class MainActivity : ComponentActivity() {
    private val viewModel: HubViewModel by viewModels()
    private var pendingShare by mutableStateOf<PendingShare?>(null)
    private var autoConnectDone = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        handleIncomingIntent(intent)

        setContent {
            val settings by viewModel.settings.collectAsState()
            val machines by viewModel.machines.collectAsState()

            LaunchedEffect(settings.themeMode) {
                applyThemedSystemBars(settings.themeMode)
            }

            LaunchedEffect(Unit) {
                if (!autoConnectDone && pendingShare == null && settings.autoReconnectLast) {
                    val last = machines.firstOrNull { it.lastConnectedMs > 0L }
                    if (last != null) {
                        autoConnectDone = true
                        launchViewerActivity(this@MainActivity, viewModel, last)
                    }
                }
                autoConnectDone = true
            }

            GhostDeskTheme(themeMode = settings.themeMode) {
                AppNav(
                    viewModel = viewModel,
                    onLaunchViewer = { machine ->
                        launchViewerActivity(this@MainActivity, viewModel, machine)
                    }
                )

                val share = pendingShare
                if (share != null) {
                    LaunchedEffect(share, machines.size) {
                        if (machines.isEmpty()) {
                            pendingShare = null
                            viewModel.postMessage("Add a computer first to send shared items")
                        } else if (machines.size == 1) {
                            val target = machines.first()
                            pendingShare = null
                            sendShareToMachine(share, target)
                        }
                    }

                    if (machines.size > 1) {
                        ShareTargetDialog(
                            share = share,
                            machines = machines,
                            onSelect = { target ->
                                pendingShare = null
                                sendShareToMachine(share, target)
                            },
                            onDismiss = { pendingShare = null }
                        )
                    }
                }
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleIncomingIntent(intent)
    }

    private fun handleIncomingIntent(intent: Intent?) {
        if (intent == null) return
        when (intent.action) {
            Intent.ACTION_SEND -> {
                val uri = getParcelableStream(intent)
                val text = intent.getStringExtra(Intent.EXTRA_TEXT)
                if (uri != null) {
                    pendingShare = PendingShare(uris = listOf(uri))
                } else if (!text.isNullOrBlank()) {
                    pendingShare = PendingShare(text = text)
                }
            }
            Intent.ACTION_SEND_MULTIPLE -> {
                val uris = getParcelableStreamList(intent)
                if (uris.isNotEmpty()) {
                    pendingShare = PendingShare(uris = uris)
                }
            }
        }
    }

    @Suppress("DEPRECATION")
    private fun getParcelableStream(intent: Intent): Uri? =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getParcelableExtra(Intent.EXTRA_STREAM, Uri::class.java)
        } else {
            intent.getParcelableExtra(Intent.EXTRA_STREAM)
        }

    @Suppress("DEPRECATION")
    private fun getParcelableStreamList(intent: Intent): List<Uri> =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM, Uri::class.java).orEmpty()
        } else {
            intent.getParcelableArrayListExtra<Uri>(Intent.EXTRA_STREAM).orEmpty()
        }

    private fun sendShareToMachine(share: PendingShare, machine: SavedMachine) {
        lifecycleScope.launch {
            if (share.uris.isNotEmpty()) {
                var okCount = 0
                var lastErr = ""
                for (uri in share.uris) {
                    val (name, size) = queryFileMeta(uri)
                    val result = viewModel.apiClient.uploadFile(
                        baseUrl = machine.baseUrl,
                        token = machine.token,
                        filename = name,
                        contentLength = size,
                        openStream = { contentResolver.openInputStream(uri) }
                    )
                    when (result) {
                        is UploadResult.Success -> okCount++
                        is UploadResult.Failure -> lastErr = result.message
                    }
                }
                if (okCount == share.uris.size) {
                    viewModel.postMessage(
                        if (okCount == 1) "Sent file to ${machine.name}"
                        else "Sent $okCount files to ${machine.name}"
                    )
                } else {
                    viewModel.postMessage("Sent $okCount/${share.uris.size} files: $lastErr")
                }
            } else if (!share.text.isNullOrBlank()) {
                when (val res = viewModel.apiClient.postClipboardText(
                    baseUrl = machine.baseUrl,
                    token = machine.token,
                    text = share.text
                )) {
                    AuthResult.Success -> viewModel.postMessage("Sent text to ${machine.name} clipboard")
                    is AuthResult.Failure -> viewModel.postMessage("Clipboard send failed: ${res.message}")
                }
            }
        }
    }

    private fun queryFileMeta(uri: Uri): Pair<String, Long> {
        var name = uri.lastPathSegment?.substringAfterLast('/').orEmpty().ifBlank { "shared-file" }
        var size = -1L
        try {
            contentResolver.query(
                uri,
                arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE),
                null,
                null,
                null
            )?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val nameIdx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    val sizeIdx = cursor.getColumnIndex(OpenableColumns.SIZE)
                    if (nameIdx >= 0) {
                        cursor.getString(nameIdx)?.takeIf { it.isNotBlank() }?.let { name = it }
                    }
                    if (sizeIdx >= 0 && !cursor.isNull(sizeIdx)) {
                        size = cursor.getLong(sizeIdx)
                    }
                }
            }
        } catch (_: Exception) {
        }
        return name to size
    }
}

@Composable
private fun ShareTargetDialog(
    share: PendingShare,
    machines: List<SavedMachine>,
    onSelect: (SavedMachine) -> Unit,
    onDismiss: () -> Unit
) {
    val subtitle = when {
        share.uris.size > 1 -> "Choose a computer to receive ${share.uris.size} files."
        share.uris.size == 1 -> "Choose a computer to receive this file."
        else -> "Choose a computer to receive this text in its clipboard."
    }
    AlertDialog(
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        onDismissRequest = onDismiss,
        title = { Text("Send to computer", style = MaterialTheme.typography.titleLarge) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Spacer(Modifier.height(4.dp))
                for (machine in machines) {
                    Surface(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(MaterialTheme.shapes.medium)
                            .clickable { onSelect(machine) },
                        shape = MaterialTheme.shapes.medium,
                        color = MaterialTheme.colorScheme.surfaceContainerHigh,
                        border = hairlineBorder()
                    ) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 14.dp, vertical = 12.dp),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Icon(
                                imageVector = Icons.Outlined.Computer,
                                contentDescription = null,
                                tint = MaterialTheme.colorScheme.onSurface,
                                modifier = Modifier.size(18.dp)
                            )
                            Spacer(Modifier.width(12.dp))
                            Column {
                                Text(
                                    text = machine.name,
                                    style = MaterialTheme.typography.titleSmall,
                                    color = MaterialTheme.colorScheme.onSurface
                                )
                                Text(
                                    text = machine.displayHost,
                                    style = CodeTextStyle.ltr(),
                                    color = MaterialTheme.colorScheme.onSurfaceVariant
                                )
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {},
        dismissButton = {
            TextButton(onClick = onDismiss, shape = MaterialTheme.shapes.small) {
                Text("Cancel")
            }
        }
    )
}
