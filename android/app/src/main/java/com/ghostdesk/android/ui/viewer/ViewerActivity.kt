package com.ghostdesk.android.ui.viewer

import android.annotation.SuppressLint
import android.app.Activity
import android.app.DownloadManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.ViewGroup
import android.view.WindowManager
import android.webkit.ConsoleMessage
import android.webkit.CookieManager
import android.webkit.PermissionRequest
import android.webkit.URLUtil
import android.webkit.ValueCallback
import android.webkit.WebChromeClient
import android.webkit.WebResourceError
import android.webkit.WebResourceRequest
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.applyThemedSystemBars
import com.ghostdesk.android.theme.hairlineBorder

class ViewerActivity : ComponentActivity() {
    companion object {
        private const val EXTRA_MACHINE_ID = "machine_id"
        private const val EXTRA_MACHINE_NAME = "machine_name"
        private const val EXTRA_BASE_URL = "base_url"
        private const val EXTRA_TOKEN = "token"
        private const val EXTRA_KEEP_AWAKE = "keep_awake"
        private const val EXTRA_AUTO_SYNC_CLIPBOARD = "auto_sync_clipboard"
        private const val EXTRA_THEME_MODE = "theme_mode"
        private const val EXTRA_TRUSTED = "trusted"

        fun createIntent(
            context: Context,
            machine: SavedMachine,
            keepAwake: Boolean,
            autoSyncClipboard: Boolean,
            themeMode: ThemeMode,
            /** False for another person's computer: then it gets nothing from the phone's clipboard. */
            trusted: Boolean
        ): Intent = Intent(context, ViewerActivity::class.java).apply {
            putExtra(EXTRA_MACHINE_ID, machine.id)
            putExtra(EXTRA_MACHINE_NAME, machine.name)
            putExtra(EXTRA_BASE_URL, machine.baseUrl)
            putExtra(EXTRA_TOKEN, machine.token)
            putExtra(EXTRA_KEEP_AWAKE, keepAwake)
            putExtra(EXTRA_AUTO_SYNC_CLIPBOARD, autoSyncClipboard)
            putExtra(EXTRA_THEME_MODE, themeMode.name)
            putExtra(EXTRA_TRUSTED, trusted)
        }
    }

    private var webView: WebView? = null
    private var filePathCallback: ValueCallback<Array<Uri>>? = null
    private var lastBackMs = 0L
    private var autoSyncClipboard = true
    private var trusted = false
    private var baseUrl = ""
    private var token = ""
    private var machineName = ""
    private val mainHandler = Handler(Looper.getMainLooper())
    private var loadError by mutableStateOf<String?>(null)
    private var controller: ViewerController? = null

    private val fileChooserLauncher = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) { result ->
        val cb = filePathCallback ?: return@registerForActivityResult
        filePathCallback = null
        if (result.resultCode != Activity.RESULT_OK || result.data == null) {
            cb.onReceiveValue(null)
            return@registerForActivityResult
        }
        val data = result.data!!
        val uris = mutableListOf<Uri>()
        val clip = data.clipData
        if (clip != null) {
            for (i in 0 until clip.itemCount) {
                clip.getItemAt(i).uri?.let { uris.add(it) }
            }
        } else {
            data.data?.let { uris.add(it) }
        }
        cb.onReceiveValue(if (uris.isNotEmpty()) uris.toTypedArray() else null)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        baseUrl = intent.getStringExtra(EXTRA_BASE_URL).orEmpty().trimEnd('/')
        token = intent.getStringExtra(EXTRA_TOKEN).orEmpty()
        machineName = intent.getStringExtra(EXTRA_MACHINE_NAME).orEmpty().ifBlank { baseUrl }
        val keepAwake = intent.getBooleanExtra(EXTRA_KEEP_AWAKE, true)
        trusted = intent.getBooleanExtra(EXTRA_TRUSTED, false)
        autoSyncClipboard = trusted && intent.getBooleanExtra(EXTRA_AUTO_SYNC_CLIPBOARD, true)
        val themeMode = runCatching {
            ThemeMode.valueOf(intent.getStringExtra(EXTRA_THEME_MODE) ?: ThemeMode.DARK.name)
        }.getOrDefault(ThemeMode.DARK)

        applyThemedSystemBars(themeMode)
        hideSystemBars()
        if (keepAwake) {
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        }

        if (baseUrl.isEmpty()) {
            AppLog.w("Viewer", "Missing baseUrl, closing viewer")
            finish()
            return
        }
        AppLog.i("Viewer", "Opening $machineName ($baseUrl)")

        controller = ViewerController(this) { script, done ->
            webView?.evaluateJavascript(script) { done() } ?: done()
        }.also { it.start() }

        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                val view = webView
                if (view == null || loadError != null) {
                    leaveOnSecondPress()
                    return
                }
                // The page takes Back first, to close the controller editor or menu.
                // A frozen page never answers, so Back must still work without it.
                var answered = false
                val noAnswer = Runnable {
                    answered = true
                    leaveOnSecondPress()
                }
                mainHandler.postDelayed(noAnswer, 500L)
                view.evaluateJavascript("!!(window.__ghostdeskBack && window.__ghostdeskBack())") { handled ->
                    if (!answered) {
                        mainHandler.removeCallbacks(noAnswer)
                        if (handled != "true") leaveOnSecondPress()
                    } else if (handled == "true") {
                        // A late answer: the page used this press, so it does not count.
                        lastBackMs = 0L
                    }
                }
            }
        })

        setContent {
            GhostDeskTheme(themeMode = themeMode) {
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .background(Color.Black)
                ) {
                    AndroidView(
                        modifier = Modifier.fillMaxSize(),
                        factory = { ctx ->
                            buildWebView(ctx).also {
                                webView = it
                                seedAuthCookie(it)
                                it.loadUrl(baseUrl)
                            }
                        }
                    )

                    val err = loadError
                    if (err != null) {
                        ErrorOverlay(
                            machineName = machineName,
                            detail = err,
                            onRetry = {
                                loadError = null
                                webView?.let {
                                    seedAuthCookie(it)
                                    it.loadUrl(baseUrl)
                                }
                            },
                            onBackToHosts = { finish() }
                        )
                    }
                }
            }
        }
    }

    // The error screen has native buttons, so there a controller moves the focus as usual.
    override fun dispatchKeyEvent(event: KeyEvent): Boolean =
        (loadError == null && controller?.onKey(event) == true) || super.dispatchKeyEvent(event)

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean =
        (loadError == null && controller?.onMotion(event) == true) || super.dispatchGenericMotionEvent(event)

    private fun leaveOnSecondPress() {
        val now = SystemClock.elapsedRealtime()
        if (now - lastBackMs < 2000L) {
            finish()
        } else {
            lastBackMs = now
            Toast.makeText(this, "Press back again to return to computers", Toast.LENGTH_SHORT).show()
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun buildWebView(context: Context): WebView {
        val bridge = ViewerClipboardBridge(context = this, readable = trusted) { finish() }
        return WebView(context).apply {
            // Without this Compose uses WRAP_CONTENT, and the page then sees a viewport 0 px high.
            layoutParams = ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            setBackgroundColor(android.graphics.Color.BLACK)
            settings.apply {
                javaScriptEnabled = true
                domStorageEnabled = true
                mediaPlaybackRequiresUserGesture = false
                mixedContentMode = WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE
                useWideViewPort = true
                loadWithOverviewMode = true
                setSupportZoom(false)
                builtInZoomControls = false
                displayZoomControls = false
                allowFileAccess = false
                allowContentAccess = true
                cacheMode = WebSettings.LOAD_NO_CACHE
            }
            addJavascriptInterface(bridge, "GhostDeskAndroid")

            webViewClient = object : WebViewClient() {
                override fun onPageStarted(view: WebView?, url: String?, favicon: android.graphics.Bitmap?) {
                    super.onPageStarted(view, url, favicon)
                    loadError = null
                }

                override fun onReceivedError(
                    view: WebView?,
                    request: WebResourceRequest?,
                    error: WebResourceError?
                ) {
                    if (request?.isForMainFrame == true) {
                        val desc = error?.description?.toString() ?: "Could not reach $baseUrl"
                        AppLog.e("Viewer", "Main frame error on $machineName: $desc")
                        loadError = desc
                        controller?.release()
                    }
                }
            }

            webChromeClient = object : WebChromeClient() {
                override fun onConsoleMessage(consoleMessage: ConsoleMessage?): Boolean {
                    val cm = consoleMessage ?: return false
                    val msg = "${cm.message()} (${cm.sourceId().substringAfterLast('/')}:${cm.lineNumber()})"
                    when (cm.messageLevel()) {
                        ConsoleMessage.MessageLevel.ERROR -> AppLog.e("WebView", msg)
                        ConsoleMessage.MessageLevel.WARNING -> AppLog.w("WebView", msg)
                        else -> Unit
                    }
                    return false
                }

                override fun onPermissionRequest(request: PermissionRequest?) {
                    request ?: return
                    val allowed = request.resources.filter {
                        it == PermissionRequest.RESOURCE_AUDIO_CAPTURE ||
                            it == PermissionRequest.RESOURCE_PROTECTED_MEDIA_ID
                    }.toTypedArray()
                    if (allowed.isNotEmpty()) {
                        request.grant(allowed)
                    } else {
                        request.deny()
                    }
                }

                override fun onShowFileChooser(
                    webView: WebView?,
                    callback: ValueCallback<Array<Uri>>?,
                    params: FileChooserParams?
                ): Boolean {
                    filePathCallback?.onReceiveValue(null)
                    filePathCallback = callback
                    val intent = params?.createIntent() ?: Intent(Intent.ACTION_GET_CONTENT).apply {
                        type = "*/*"
                        addCategory(Intent.CATEGORY_OPENABLE)
                    }
                    if (params?.mode == FileChooserParams.MODE_OPEN_MULTIPLE) {
                        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
                    }
                    return try {
                        fileChooserLauncher.launch(intent)
                        true
                    } catch (_: Exception) {
                        filePathCallback = null
                        false
                    }
                }
            }

            setDownloadListener { url, userAgent, contentDisposition, mimetype, _ ->
                enqueueDownload(url, userAgent, contentDisposition, mimetype)
            }
        }
    }

    private fun seedAuthCookie(view: WebView) {
        val cm = CookieManager.getInstance()
        cm.setAcceptCookie(true)
        cm.setAcceptThirdPartyCookies(view, true)
        if (token.isNotBlank()) {
            cm.setCookie(baseUrl, "tr_auth=$token; Path=/")
            cm.flush()
        }
    }

    private fun enqueueDownload(
        url: String,
        userAgent: String?,
        contentDisposition: String?,
        mimetype: String?
    ) {
        try {
            val fileName = URLUtil.guessFileName(url, contentDisposition, mimetype)
            val req = DownloadManager.Request(Uri.parse(url)).apply {
                setTitle(fileName)
                setDescription("GhostDesk download")
                setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED)
                setDestinationInExternalPublicDir(Environment.DIRECTORY_DOWNLOADS, fileName)
                if (!userAgent.isNullOrBlank()) {
                    addRequestHeader("User-Agent", userAgent)
                }
                val cookies = CookieManager.getInstance().getCookie(url)
                    ?: if (token.isNotBlank()) "tr_auth=$token" else null
                if (!cookies.isNullOrBlank()) {
                    addRequestHeader("Cookie", cookies)
                }
            }
            val dm = getSystemService(Context.DOWNLOAD_SERVICE) as? DownloadManager ?: return
            dm.enqueue(req)
            AppLog.i("Download", "Queued $fileName from $machineName")
            Toast.makeText(this, "Downloading $fileName", Toast.LENGTH_SHORT).show()
        } catch (e: Exception) {
            AppLog.e("Download", "Failed on $machineName: ${e.message}")
            Toast.makeText(this, "Download failed: ${e.message}", Toast.LENGTH_SHORT).show()
        }
    }

    private fun hideSystemBars() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        val controller = WindowInsetsControllerCompat(window, window.decorView)
        controller.systemBarsBehavior =
            WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        controller.hide(WindowInsetsCompat.Type.systemBars())
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemBars()
    }

    override fun onResume() {
        super.onResume()
        webView?.onResume()
        if (autoSyncClipboard) {
            mainHandler.postDelayed({
                webView?.evaluateJavascript(
                    "window.__ghostdeskSyncClipboard && window.__ghostdeskSyncClipboard();",
                    null
                )
            }, 300L)
        }
    }

    override fun onPause() {
        controller?.release()
        webView?.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        controller?.stop()
        controller = null
        mainHandler.removeCallbacksAndMessages(null)
        filePathCallback?.onReceiveValue(null)
        filePathCallback = null
        webView?.apply {
            stopLoading()
            removeJavascriptInterface("GhostDeskAndroid")
            destroy()
        }
        webView = null
        super.onDestroy()
    }
}

@androidx.compose.runtime.Composable
private fun ErrorOverlay(
    machineName: String,
    detail: String,
    onRetry: () -> Unit,
    onBackToHosts: () -> Unit
) {
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background.copy(alpha = 0.96f))
            .padding(24.dp),
        contentAlignment = Alignment.Center
    ) {
        Surface(
            shape = MaterialTheme.shapes.extraLarge,
            color = MaterialTheme.colorScheme.surfaceContainer,
            border = hairlineBorder()
        ) {
            Column(
                modifier = Modifier.padding(24.dp),
                horizontalAlignment = Alignment.CenterHorizontally
            ) {
                Text(
                    text = "Can't reach $machineName",
                    style = MaterialTheme.typography.titleLarge,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Spacer(Modifier.height(8.dp))
                Text(
                    text = detail,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Spacer(Modifier.height(20.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    OutlinedButton(
                        onClick = onBackToHosts,
                        shape = MaterialTheme.shapes.small,
                        border = hairlineBorder()
                    ) {
                        Text("Computers")
                    }
                    Button(
                        onClick = onRetry,
                        shape = MaterialTheme.shapes.small
                    ) {
                        Text("Retry")
                    }
                }
            }
        }
    }
}
