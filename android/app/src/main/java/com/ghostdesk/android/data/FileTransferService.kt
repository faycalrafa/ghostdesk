package com.ghostdesk.android.data

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.ClipData
import android.content.ContentResolver
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.Build
import android.os.IBinder
import android.provider.OpenableColumns
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.MainActivity
import com.ghostdesk.android.folders.LocalFiles
import com.ghostdesk.android.nearby.DirectNetwork
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch

/** Lets the service this starts read [uris], even after the screen that received them closes. */
internal fun Intent.lendFiles(uris: List<Uri>) {
    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
    clipData = ClipData.newRawUri(null, uris.first()).apply { uris.drop(1).forEach { addItem(ClipData.Item(it)) } }
}

/**
 * Whether a shared link leads to another app's content. This app would read a `file:` link, or one of its own
 * provider, with its own rights, and so send its private files.
 */
internal fun isOthersContent(scheme: String?, authority: String?, ownPackage: String): Boolean {
    // Android ignores what stands before the last "@".
    val provider = authority.orEmpty().substringAfterLast('@')
    return scheme == ContentResolver.SCHEME_CONTENT && provider.isNotEmpty() && !provider.startsWith(ownPackage)
}

class FileTransferService : Service() {
    companion object {
        const val ACTION_UPLOAD = "com.ghostdesk.android.action.UPLOAD"
        const val ACTION_CANCEL = "com.ghostdesk.android.action.CANCEL_UPLOAD"

        private const val EXTRA_BASE_URL = "base_url"
        private const val EXTRA_TOKEN = "token"
        private const val EXTRA_MACHINE_NAME = "machine_name"
        private const val EXTRA_URIS = "uris"

        private const val CHANNEL_ID = "ghostdesk_transfers"
        private const val NOTIF_PROGRESS_ID = 4101
        private const val NOTIF_DONE_ID = 4102

        fun startUpload(context: Context, machine: SavedMachine, uris: List<Uri>, own: Boolean = false) {
            if (uris.isEmpty() || !uris.all { isOthersContent(it.scheme, it.authority, context.packageName) || own && it.scheme == "file" && LocalFiles.checked(it.path.orEmpty()) != null }) return
            try {
                ContextCompat.startForegroundService(context, uploadIntent(context, machine, uris))
            } catch (e: SecurityException) {
                // This app may read them, but not pass that on.
                AppLog.w("Transfer", "The files can be read only while the app is open: $e")
                ContextCompat.startForegroundService(context, uploadIntent(context, machine, uris, lend = false))
            }
        }

        internal fun uploadIntent(context: Context, machine: SavedMachine, uris: List<Uri>, lend: Boolean = true) =
            Intent(context, FileTransferService::class.java).apply {
                action = ACTION_UPLOAD
                putExtra(EXTRA_BASE_URL, machine.baseUrl)
                putExtra(EXTRA_TOKEN, machine.token)
                putExtra(EXTRA_MACHINE_NAME, machine.name)
                putStringArrayListExtra(EXTRA_URIS, ArrayList(uris.map { it.toString() }))
                if (lend) lendFiles(uris)
            }
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val apiClient = HostApiClient()
    private var notifMgr: NotificationManager? = null

    override fun onCreate() {
        super.onCreate()
        notifMgr = getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
        ensureChannel()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_CANCEL -> {
                TransferStateStore.cancelRequested.set(true)
                AppLog.i("Transfer", "Cancel requested by user")
                return START_NOT_STICKY
            }
            ACTION_UPLOAD -> {
                val baseUrl = intent.getStringExtra(EXTRA_BASE_URL).orEmpty()
                val token = intent.getStringExtra(EXTRA_TOKEN).orEmpty()
                val machineName = intent.getStringExtra(EXTRA_MACHINE_NAME).orEmpty().ifBlank { baseUrl }
                val uriStrings = intent.getStringArrayListExtra(EXTRA_URIS).orEmpty()
                val uris = uriStrings.mapNotNull { runCatching { Uri.parse(it) }.getOrNull() }
                if (baseUrl.isBlank() || uris.isEmpty()) {
                    stopSelf(startId)
                    return START_NOT_STICKY
                }
                val initialNotif = buildProgressNotification(
                    title = "Sending to $machineName",
                    text = "Preparing ${uris.size} file(s)…",
                    percent = 0,
                    indeterminate = true
                )
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    startForeground(
                        NOTIF_PROGRESS_ID,
                        initialNotif,
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC
                    )
                } else {
                    startForeground(NOTIF_PROGRESS_ID, initialNotif)
                }
                scope.launch {
                    DirectNetwork.holds.incrementAndGet() // a direct network stays while files go over it
                    try {
                        runBatch(baseUrl, token, machineName, uris)
                    } finally {
                        DirectNetwork.holds.decrementAndGet()
                    }
                    stopForeground(STOP_FOREGROUND_REMOVE)
                    stopSelf(startId)
                }
            }
            else -> stopSelf(startId)
        }
        return START_NOT_STICKY
    }

    private suspend fun runBatch(
        baseUrl: String,
        token: String,
        machineName: String,
        uris: List<Uri>
    ) {
        TransferStateStore.cancelRequested.set(false)
        var okCount = 0
        var lastError: String? = null
        val totalFiles = uris.size

        AppLog.i("Transfer", "Starting upload of $totalFiles file(s) to $machineName")

        for ((index, uri) in uris.withIndex()) {
            if (TransferStateStore.cancelRequested.get()) {
                lastError = "Cancelled"
                break
            }
            val (name, size) = queryFileMeta(uri)
            val fileLabel = if (totalFiles > 1) "${index + 1}/$totalFiles · $name" else name
            var lastUpdateMs = 0L

            TransferStateStore.update(
                TransferUiState(
                    active = true,
                    machineName = machineName,
                    currentFile = name,
                    fileIndex = index + 1,
                    totalFiles = totalFiles,
                    bytesSent = 0L,
                    totalBytes = size.coerceAtLeast(0L),
                    statusText = "Uploading $fileLabel"
                )
            )
            notifMgr?.notify(
                NOTIF_PROGRESS_ID,
                buildProgressNotification(
                    title = "Sending to $machineName",
                    text = fileLabel,
                    percent = 0,
                    indeterminate = size <= 0L
                )
            )

            val result = apiClient.uploadFile(
                baseUrl = baseUrl,
                token = token,
                filename = name,
                contentLength = size,
                openStream = { contentResolver.openInputStream(uri) },
                isCancelled = { TransferStateStore.cancelRequested.get() },
                onProgress = { sent, total ->
                    val now = System.currentTimeMillis()
                    if (now - lastUpdateMs >= 150L || (total > 0L && sent >= total)) {
                        lastUpdateMs = now
                        val pct = if (total > 0L) ((sent * 100L) / total).toInt().coerceIn(0, 100) else 0
                        val detail = if (total > 0L) {
                            "$fileLabel · ${TransferStateStore.formatBytes(sent)} / ${TransferStateStore.formatBytes(total)} ($pct%)"
                        } else {
                            "$fileLabel · ${TransferStateStore.formatBytes(sent)}"
                        }
                        TransferStateStore.update(
                            TransferUiState(
                                active = true,
                                machineName = machineName,
                                currentFile = name,
                                fileIndex = index + 1,
                                totalFiles = totalFiles,
                                bytesSent = sent,
                                totalBytes = total.coerceAtLeast(0L),
                                statusText = detail
                            )
                        )
                        notifMgr?.notify(
                            NOTIF_PROGRESS_ID,
                            buildProgressNotification(
                                title = "Sending to $machineName",
                                text = detail,
                                percent = pct,
                                indeterminate = total <= 0L
                            )
                        )
                    }
                }
            )
            when (result) {
                is UploadResult.Success -> {
                    okCount++
                    AppLog.i("Transfer", "Uploaded $name (${TransferStateStore.formatBytes(result.bytes)}) to $machineName")
                }
                is UploadResult.Failure -> {
                    lastError = result.message
                    AppLog.w("Transfer", "Failed $name to $machineName: ${result.message}")
                    if (TransferStateStore.cancelRequested.get()) break
                }
            }
        }

        val summary = when {
            TransferStateStore.cancelRequested.get() -> "Upload cancelled ($okCount/$totalFiles sent)"
            okCount == totalFiles && totalFiles == 1 -> "Sent file to $machineName"
            okCount == totalFiles -> "Sent $okCount files to $machineName"
            else -> "Sent $okCount/$totalFiles files to $machineName: ${lastError ?: "Error"}"
        }
        TransferStateStore.reset()
        postCompletionNotification(
            title = if (okCount == totalFiles) "Transfer complete" else "Transfer finished",
            text = summary
        )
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

    private fun ensureChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val ch = NotificationChannel(
                CHANNEL_ID,
                "File transfers",
                NotificationManager.IMPORTANCE_LOW
            ).apply {
                description = "Shows progress for background file uploads to Lightsout hosts"
            }
            notifMgr?.createNotificationChannel(ch)
        }
    }

    private fun buildProgressNotification(
        title: String,
        text: String,
        percent: Int,
        indeterminate: Boolean
    ): Notification {
        val openIntent = PendingIntent.getActivity(
            this, 0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val cancelIntent = PendingIntent.getService(
            this, 1,
            Intent(this, FileTransferService::class.java).apply { action = ACTION_CANCEL },
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(android.R.drawable.stat_sys_upload)
            .setContentTitle(title)
            .setContentText(text)
            .setStyle(NotificationCompat.BigTextStyle().bigText(text))
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setProgress(100, percent, indeterminate)
            .setContentIntent(openIntent)
            .addAction(0, "Cancel", cancelIntent)
            .build()
    }

    private fun postCompletionNotification(title: String, text: String) {
        val openIntent = PendingIntent.getActivity(
            this, 0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val notif = NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(android.R.drawable.stat_sys_upload_done)
            .setContentTitle(title)
            .setContentText(text)
            .setAutoCancel(true)
            .setContentIntent(openIntent)
            .build()
        notifMgr?.notify(NOTIF_DONE_ID, notif)
    }

    override fun onDestroy() {
        scope.cancel()
        super.onDestroy()
    }
}
