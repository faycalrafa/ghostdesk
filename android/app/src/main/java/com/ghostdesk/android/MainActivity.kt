package com.ghostdesk.android

import android.Manifest
import android.annotation.SuppressLint
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.core.content.ContextCompat
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.isOthersContent
import com.ghostdesk.android.master.isServerLink
import com.ghostdesk.android.nearby.Invite
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyQr
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteKeys
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.applyThemedSystemBars
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.tv.isTv
import com.ghostdesk.android.ui.hub.HubViewModel
import com.ghostdesk.android.ui.settings.pendingServerLink
import com.ghostdesk.android.ui.share.PendingShare
import com.ghostdesk.android.ui.share.ShareTarget
import com.ghostdesk.android.ui.walkie.WalkieKeys

class MainActivity : ComponentActivity() {
    private val viewModel: HubViewModel by viewModels()
    private var autoConnectDone = false
    private val notifPermLauncher = registerForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) { granted ->
        AppLog.i("Perms", "POST_NOTIFICATIONS granted=$granted")
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // A new screen starts with the old intent again, whose share may have been sent long ago. Only one that
        // still waited when Android ended the app is read again. Recents repeats the intent as well.
        val waits = savedInstanceState?.getBoolean(SHARE_WAITS)
            ?: (intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY == 0)
        if (waits && viewModel.share.value == null) handleIncomingIntent(intent)
        // Once: not again for a screen that is built anew.
        if (savedInstanceState == null && intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY == 0) handleLink(intent)
        autoConnectDone = savedInstanceState != null

        val tv = isTv(this)
        setContent {
            val settings by viewModel.settings.collectAsState()
            val machines by viewModel.machines.collectAsState()

            LaunchedEffect(settings.themeMode) {
                applyThemedSystemBars(settings.themeMode)
            }

            LaunchedEffect(Unit) {
                // The viewer would cover a share or a request that needs an answer.
                val asked = viewModel.share.value != null || NearbyHub.transfers.value.any { it.incoming && it.state == null } ||
                    NearbyHub.pairing.value?.finished == false || NearbyHub.qr.linked.value != null
                if (!autoConnectDone && !asked && settings.autoReconnectLast) {
                    val last = machines.firstOrNull { it.lastConnectedMs > 0L }
                    if (last != null) {
                        autoConnectDone = true
                        viewModel.open(last) { launchViewerActivity(this@MainActivity, viewModel, it) }
                    }
                }
                autoConnectDone = true
            }

            GhostDeskTheme(themeMode = settings.themeMode) {
                CompositionLocalProvider(LocalTv provides tv) {
                    AppNav(
                        viewModel = viewModel,
                        onLaunchViewer = { machine ->
                            launchViewerActivity(this@MainActivity, viewModel, machine)
                        },
                        onSendFiles = ::sendFiles
                    )
                }
            }
        }
    }

    override fun onStart() {
        super.onStart()
        NearbyHub.appStarted(this)
    }

    override fun onStop() {
        NearbyHub.appStopped()
        super.onStop()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putBoolean(SHARE_WAITS, viewModel.share.value != null)
    }

    /**
     * A paired controller and the volume keys belong to the other device while its remote is on the screen; the
     * volume-down key is the talk key while the walkie-talkie asks for it.
     */
    // dispatchKeyEvent is Android's own public function; only the library class marks it as restricted.
    @SuppressLint("RestrictedApi")
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (RemoteKeys.padKey?.invoke(event) == true) return true
        val talk = WalkieKeys.talk
        if (talk != null && event.keyCode == KeyEvent.KEYCODE_VOLUME_DOWN) {
            if (event.repeatCount == 0) talk(event.action == KeyEvent.ACTION_DOWN)
            return true
        }
        val send = RemoteKeys.volume ?: return super.dispatchKeyEvent(event)
        val action = when (event.keyCode) {
            KeyEvent.KEYCODE_VOLUME_UP -> RemoteAction.VOLUME_UP
            KeyEvent.KEYCODE_VOLUME_DOWN -> RemoteAction.VOLUME_DOWN
            else -> return super.dispatchKeyEvent(event)
        }
        if (event.repeatCount == 0) send(action, event.action == KeyEvent.ACTION_DOWN)
        return true
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean =
        RemoteKeys.padMotion?.invoke(event) == true || super.dispatchGenericMotionEvent(event)

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleIncomingIntent(intent)
        handleLink(intent)
    }

    /** A `lightsout://` link: the owner is asked first, and only the own scanner may join an account. */
    private fun handleLink(intent: Intent) {
        if (intent.action != Intent.ACTION_VIEW || intent.data?.scheme != "lightsout") return
        offerCode(intent.dataString.orEmpty())
    }

    private fun offerCode(text: String) {
        NearbyHub.settings(this)
        if (isServerLink(text)) {
            pendingServerLink.value = text.trim()
            return
        }
        NearbyHub.qr.offer(text)?.let(viewModel::postMessage)
    }

    private fun handleIncomingIntent(intent: Intent?) {
        val share = when (intent?.action) {
            Intent.ACTION_SEND -> PendingShare(listOfNotNull(getParcelableStream(intent)), intent.getStringExtra(Intent.EXTRA_TEXT))
            Intent.ACTION_SEND_MULTIPLE -> PendingShare(getParcelableStreamList(intent).filterNotNull())
            Intent.ACTION_VIEW -> {
                val url = intent.data?.takeIf { it.scheme == "http" || it.scheme == "https" } ?: return
                PendingShare(text = url.toString(), castOnly = true)
            }
            else -> return
        }
        // A shared text that is a code or server link leads to the question, not to sharing it on.
        val rawText = share.text.orEmpty().trim()
        if (share.uris.isEmpty() && !share.castOnly && isServerLink(rawText)) return offerCode(rawText)
        val code = Invite.compact(rawText)
        if (share.uris.isEmpty() && !share.castOnly && (Invite.claims(code) || NearbyQr.claims(code))) return offerCode(code)
        when {
            // One check for all, before anything is asked or sent.
            !share.uris.all { isOthersContent(it.scheme, it.authority, packageName) } -> {
                AppLog.w("Share", "Refused a share that does not come from another app's files")
                viewModel.postMessage("These files cannot be shared with Lightsout")
            }
            share.uris.isNotEmpty() -> viewModel.share.value = share.copy(text = null)
            !share.text.isNullOrBlank() -> viewModel.share.value = share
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
    private fun getParcelableStreamList(intent: Intent): List<Uri?> =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM, Uri::class.java).orEmpty()
        } else {
            intent.getParcelableArrayListExtra<Uri>(Intent.EXTRA_STREAM).orEmpty()
        }

    private fun sendFiles(target: ShareTarget, uris: List<Uri>) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) !=
            PackageManager.PERMISSION_GRANTED
        ) {
            notifPermLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
        viewModel.sendFiles(target, uris)
    }

    private companion object {
        const val SHARE_WAITS = "share_waits"
    }
}
