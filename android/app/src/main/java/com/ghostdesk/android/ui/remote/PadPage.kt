package com.ghostdesk.android.ui.remote

import android.annotation.SuppressLint
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.view.View
import android.view.ViewGroup
import android.webkit.JavascriptInterface
import android.webkit.RenderProcessGoneDetail
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebView
import android.webkit.WebViewClient
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.viewinterop.AndroidView
import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.theme.DarkCanvas
import java.io.ByteArrayInputStream
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap
import kotlinx.coroutines.delay
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.floatOrNull
import kotlinx.serialization.json.intOrNull

/* The gamepad is the viewer's own, drawn by web/pad/ and web/gamepad*.js. The page comes from the app and asks
 * nothing of the network: every request is answered here, and its name can exist nowhere. */

private const val HOST = "pad.ghostdesk.invalid"
private const val LOAD_MS = 5_000L

/** The page runs only what the app itself carries. */
private const val POLICY =
    "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; img-src 'self' data:; base-uri 'none'; form-action 'none'"

private val ASSET = Regex("/(?:[A-Za-z0-9-]+/)*[A-Za-z0-9-]+\\.(html|js|css|json)")
private val TYPES = mapOf("html" to "text/html", "js" to "text/javascript", "css" to "text/css", "json" to "application/json")
private val KEY_CODE = Regex("[A-Za-z0-9]{1,24}")

/** The kinds of gamepad, as [com.ghostdesk.android.data.AppSettings.gamepadType] stores them. */
internal val PAD_PRESETS = mapOf("xbox" to 1, "playstation" to 2, "generic" to PAD_GENERIC)
internal const val PAD_GENERIC = 3

/** Where the app keeps what the page asks for as [path], still encoded, and its type; null for anything else. */
internal fun padAsset(path: String): Pair<String, String>? {
    val match = ASSET.matchEntire(path) ?: return null
    return "padroot$path" to TYPES.getValue(match.groupValues[1])
}

/** A state from the page with every value inside its range; null when it is none. */
internal fun padSnapshot(json: String): ControllerSnapshot? {
    val root = try {
        Json.parseToJsonElement(json) as? JsonObject
    } catch (_: IllegalArgumentException) {
        null
    } ?: return null
    fun value(name: String, min: Float): Float? =
        (root[name] as? JsonPrimitive)?.floatOrNull?.takeIf(Float::isFinite)?.coerceIn(min, 1f)
    return ControllerSnapshot(
        ((root["buttons"] as? JsonPrimitive)?.intOrNull ?: return null) and 0x7FFF,
        value("lx", -1f) ?: return null, value("ly", -1f) ?: return null,
        value("rx", -1f) ?: return null, value("ry", -1f) ?: return null,
        value("lt", 0f) ?: return null, value("rt", 0f) ?: return null
    )
}

/** What the gamepad of the page does. Called on the main thread. */
internal interface PadEvents {
    fun pad(state: ControllerSnapshot)
    fun key(code: String, down: Boolean)

    /** 0 left, 1 middle, 2 right. */
    fun mouse(button: Int, down: Boolean)
    fun vibrate(ms: Int)

    /** One of [PAD_PRESETS]; also said once when the page is ready. */
    fun preset(type: Int)
    fun close()
}

/** `window.GhostDeskPad` of the page. Its calls come on a thread of the WebView; [post] brings them to the main one. */
internal class PadBridge(private val events: PadEvents, private val post: (() -> Unit) -> Unit) {
    @JavascriptInterface
    fun pad(json: String?, @Suppress("UNUSED_PARAMETER") type: Int) {
        val state = padSnapshot(json ?: return) ?: return
        post { events.pad(state) }
    }

    @JavascriptInterface
    fun key(code: String?, down: Boolean) {
        if (code != null && KEY_CODE.matches(code)) post { events.key(code, down) }
    }

    @JavascriptInterface
    fun mouse(button: Int, down: Boolean) {
        if (button in 0..2) post { events.mouse(button, down) }
    }

    @JavascriptInterface
    fun vibrate(ms: Int) = post { events.vibrate(ms) }

    @JavascriptInterface
    fun preset(name: String?) {
        val type = PAD_PRESETS[name] ?: return
        post { events.preset(type) }
    }

    @JavascriptInterface
    fun close() = post(events::close)
}

/** Asks things of the page while it is shown. Main thread. */
internal class PadPageLink {
    internal var view: WebView? = null

    /** Lets the page close its menu or editor; [otherwise] runs when it had nothing open. */
    fun back(otherwise: () -> Unit) {
        val page = view ?: return otherwise()
        page.evaluateJavascript("window.padBack ? window.padBack() : false") { if (it != "true") otherwise() }
    }

    fun physical(on: Boolean) {
        view?.evaluateJavascript("window.padPhysical && window.padPhysical($on)", null)
    }
}

private class PadClient(private val context: Context, private val gone: () -> Unit) : WebViewClient() {
    private val found = ConcurrentHashMap<String, ByteArray>()

    override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse {
        val url = request.url
        val asset = if (url.scheme == "https" && url.host == HOST) padAsset(url.encodedPath.orEmpty()) else null
        val bytes = asset?.let {
            try {
                found.getOrPut(it.first) { context.assets.open(it.first).use { file -> file.readBytes() } }
            } catch (_: IOException) {
                null
            }
        } ?: return WebResourceResponse("text/plain", "utf-8", 404, "Not Found", emptyMap(), ByteArrayInputStream(ByteArray(0)))
        return WebResourceResponse(
            asset.second, "utf-8", 200, "OK",
            mapOf("Content-Security-Policy" to POLICY, "Cache-Control" to "no-store"), ByteArrayInputStream(bytes)
        )
    }

    override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest) = true

    override fun onRenderProcessGone(view: WebView, detail: RenderProcessGoneDetail): Boolean {
        gone()
        return true
    }
}

/**
 * The page. [first] is the preset for a page that remembers none. [onFailed] is called when it did not get ready in
 * time or died; the caller then takes it off the screen.
 */
@SuppressLint("SetJavaScriptEnabled", "JavascriptInterface") // [PadBridge] has them; lint sees only the type parameter of remember
@Composable
internal fun PadPage(
    first: Int, physical: Boolean, link: PadPageLink, events: PadEvents, onFailed: () -> Unit, modifier: Modifier = Modifier
) {
    var ready by remember { mutableStateOf(false) }
    val bridge = remember(events) {
        val main = Handler(Looper.getMainLooper())
        PadBridge(object : PadEvents by events {
            override fun preset(type: Int) {
                ready = true
                events.preset(type)
            }
        }) { call -> main.post { if (link.view != null) call() } }
    }
    LaunchedEffect(Unit) {
        delay(LOAD_MS)
        if (!ready) onFailed()
    }
    LaunchedEffect(ready, physical) { if (ready) link.physical(physical) }
    AndroidView(
        modifier = modifier,
        factory = { context ->
            WebView(context).apply {
                // Without this the page is as high as its content, which is nothing.
                layoutParams = ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
                setBackgroundColor(DarkCanvas.toArgb())
                overScrollMode = View.OVER_SCROLL_NEVER
                isVerticalScrollBarEnabled = false
                isHorizontalScrollBarEnabled = false
                isHapticFeedbackEnabled = false
                settings.apply {
                    javaScriptEnabled = true
                    domStorageEnabled = true // the layouts
                    allowFileAccess = false
                    allowContentAccess = false
                    setGeolocationEnabled(false)
                    setSupportZoom(false)
                    textZoom = 100 // the labels stand inside buttons of a fixed size
                }
                webViewClient = PadClient(context.applicationContext, onFailed)
                addJavascriptInterface(bridge, "GhostDeskPad")
                link.view = this
                val preset = PAD_PRESETS.entries.first { it.value == first }.key
                loadUrl("https://$HOST/pad/index.html?preset=$preset")
            }
        },
        onRelease = {
            link.view = null
            it.destroy()
        }
    )
}
