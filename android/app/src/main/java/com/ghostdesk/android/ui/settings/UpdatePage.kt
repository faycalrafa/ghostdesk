package com.ghostdesk.android.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.ApkCheckResult
import com.ghostdesk.android.data.ApkReleaseInfo
import com.ghostdesk.android.data.ApkUpdater
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import kotlinx.coroutines.launch

/** The version of this app, and a newer one from GitHub. */
@Composable
internal fun UpdatePage() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val currentVer = remember { ApkUpdater.currentAppVersion(context) }

    var checking by remember { mutableStateOf(false) }
    var updateInfo by remember { mutableStateOf<ApkReleaseInfo?>(null) }
    var updateStatus by remember { mutableStateOf<String?>(null) }
    var downloading by remember { mutableStateOf(false) }
    var dlProgress by remember { mutableStateOf<Float?>(null) }

    SettingsCard {
        Column(Modifier.padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Column {
                Text("GhostDesk", style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface)
                Text("v$currentVer", style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            val info = updateInfo
            if (updateStatus != null) {
                Text(updateStatus!!, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (downloading) {
                val p = dlProgress
                if (p != null) LinearProgressIndicator(progress = { p }, modifier = Modifier.fillMaxWidth())
                else LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
            }
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(
                    enabled = !checking && !downloading,
                    modifier = Modifier.tvFocus().heightIn(min = 48.dp),
                    shape = MaterialTheme.shapes.small,
                    border = hairlineBorder(),
                    colors = ButtonDefaults.outlinedButtonColors(contentColor = MaterialTheme.colorScheme.onSurface),
                    onClick = {
                        checking = true
                        updateStatus = "Checking GitHub Releases…"
                        scope.launch {
                            when (val res = ApkUpdater.checkLatestRelease(currentVer)) {
                                is ApkCheckResult.UpdateAvailable -> {
                                    updateInfo = res.info
                                    updateStatus = "Update v${res.info.version} available (${TransferStateStore.formatBytes(res.info.sizeBytes)})"
                                }
                                is ApkCheckResult.UpToDate -> {
                                    updateInfo = null
                                    updateStatus = "Up to date (latest: v${res.latestVersion})"
                                }
                                is ApkCheckResult.Error -> {
                                    updateStatus = res.message
                                }
                            }
                            checking = false
                        }
                    }
                ) {
                    Text(if (checking) "Checking…" else "Check for update")
                }
                if (info != null) {
                    Button(
                        enabled = !downloading,
                        modifier = Modifier.tvFocus().heightIn(min = 48.dp),
                        shape = MaterialTheme.shapes.small,
                        onClick = {
                            downloading = true
                            dlProgress = 0f
                            updateStatus = "Downloading ${info.assetName}…"
                            scope.launch {
                                val result = ApkUpdater.downloadApk(context, info) { got, total ->
                                    dlProgress = if (total > 0L) (got.toFloat() / total.toFloat()).coerceIn(0f, 1f) else null
                                    updateStatus = "Downloading ${TransferStateStore.formatBytes(got)} / ${TransferStateStore.formatBytes(total)}"
                                }
                                downloading = false
                                dlProgress = null
                                result.onSuccess { file ->
                                    updateStatus = "Opening installer…"
                                    ApkUpdater.launchApkInstaller(context, file)
                                }.onFailure { err ->
                                    updateStatus = "Download failed: ${err.message}"
                                }
                            }
                        }
                    ) {
                        Text("Download & install")
                    }
                }
            }
        }
    }
}
