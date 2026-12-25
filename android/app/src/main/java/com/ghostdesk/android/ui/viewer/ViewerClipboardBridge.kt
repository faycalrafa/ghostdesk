package com.ghostdesk.android.ui.viewer

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.util.Base64
import android.webkit.JavascriptInterface
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

class ViewerClipboardBridge(
    private val context: Context,
    /** False for another person's computer, which may not read the phone's clipboard. */
    private val readable: Boolean,
    private val onOpenHosts: () -> Unit
) {
    private val mainHandler = Handler(Looper.getMainLooper())
    private val maxImageBytes = 12 * 1024 * 1024
    private val haptics = ViewerHaptics(context)

    @JavascriptInterface
    fun readClipboard(): String {
        if (!readable) return emptyJson()
        return try {
            val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                ?: return emptyJson()
            val clip = readPrimaryClip(cm) ?: return emptyJson()
            if (clip.itemCount <= 0) return emptyJson()
            val item = clip.getItemAt(0)

            val uri = item.uri
            if (uri != null) {
                val mime = context.contentResolver.getType(uri)
                if (mime != null && mime.startsWith("image/")) {
                    val bytes = readBytesLimited(uri, maxImageBytes)
                    if (bytes != null && bytes.isNotEmpty()) {
                        return JSONObject()
                            .put("kind", "image")
                            .put("mime", mime)
                            .put("base64", Base64.encodeToString(bytes, Base64.NO_WRAP))
                            .toString()
                    }
                }
            }

            val text = item.coerceToText(context)?.toString().orEmpty()
            if (text.isNotEmpty()) {
                JSONObject()
                    .put("kind", "text")
                    .put("text", text)
                    .toString()
            } else {
                emptyJson()
            }
        } catch (_: Exception) {
            emptyJson()
        }
    }

    @JavascriptInterface
    fun writeClipboardText(text: String): Boolean {
        return try {
            val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                ?: return false
            val clip = ClipData.newPlainText("GhostDesk", text)
            if (Looper.myLooper() == Looper.getMainLooper()) {
                cm.setPrimaryClip(clip)
            } else {
                val latch = CountDownLatch(1)
                var ok = false
                mainHandler.post {
                    try {
                        cm.setPrimaryClip(clip)
                        ok = true
                    } catch (_: Exception) {
                    } finally {
                        latch.countDown()
                    }
                }
                latch.await(1500, TimeUnit.MILLISECONDS)
                return ok
            }
            true
        } catch (_: Exception) {
            false
        }
    }

    @JavascriptInterface
    fun openHosts() {
        mainHandler.post { onOpenHosts() }
    }

    @JavascriptInterface
    fun gamepadSupported(): Boolean = true

    @JavascriptInterface
    fun vibrate(ms: Int) {
        haptics.vibrate(ms)
    }

    private fun readPrimaryClip(cm: ClipboardManager): ClipData? {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            return if (cm.hasPrimaryClip()) cm.primaryClip else null
        }
        var result: ClipData? = null
        val latch = CountDownLatch(1)
        mainHandler.post {
            try {
                result = if (cm.hasPrimaryClip()) cm.primaryClip else null
            } catch (_: Exception) {
            } finally {
                latch.countDown()
            }
        }
        latch.await(1000, TimeUnit.MILLISECONDS)
        return result
    }

    private fun readBytesLimited(uri: Uri, limit: Int): ByteArray? {
        val stream = context.contentResolver.openInputStream(uri) ?: return null
        return stream.use { input ->
            val out = ByteArrayOutputStream()
            val buf = ByteArray(16 * 1024)
            var total = 0
            while (true) {
                val n = input.read(buf)
                if (n <= 0) break
                total += n
                if (total > limit) return null
                out.write(buf, 0, n)
            }
            out.toByteArray()
        }
    }

    private fun emptyJson(): String = """{"kind":"empty"}"""
}
