package com.ghostdesk.android.data

import com.ghostdesk.android.nearby.DirectNetwork
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.json.JSONObject
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

sealed interface AuthResult {
    data object Success : AuthResult
    data class Failure(val message: String) : AuthResult
}

sealed interface UploadResult {
    data class Success(val filename: String, val bytes: Long) : UploadResult
    data class Failure(val message: String) : UploadResult
}

class HostApiClient {
    private val json = Json { ignoreUnknownKeys = true }

    suspend fun authenticate(baseUrl: String, token: String): AuthResult =
        withContext(Dispatchers.IO) {
            if (token.isBlank()) return@withContext AuthResult.Success
            var conn: HttpURLConnection? = null
            try {
                val url = URL("${baseUrl.trimEnd('/')}/api/auth")
                conn = (DirectNetwork.open(url) as HttpURLConnection).apply {
                    requestMethod = "POST"
                    connectTimeout = 5000
                    readTimeout = 5000
                    doOutput = true
                    setRequestProperty("Content-Type", "application/json")
                    setRequestProperty("Origin", baseUrl.trimEnd('/'))
                }
                val payload = JSONObject().put("token", token).toString()
                    .toByteArray(StandardCharsets.UTF_8)
                conn.outputStream.use { it.write(payload) }
                val code = conn.responseCode
                if (code in 200..299) {
                    AppLog.i("API", "Auth ok for $baseUrl")
                    AuthResult.Success
                } else {
                    val errText = readErrorBody(conn).ifBlank { "HTTP $code" }
                    AppLog.w("API", "Auth failed for $baseUrl: $errText")
                    AuthResult.Failure(errText)
                }
            } catch (e: Exception) {
                val msg = e.message ?: "Connection failed"
                AppLog.e("API", "Auth error for $baseUrl: $msg")
                AuthResult.Failure(msg)
            } finally {
                conn?.disconnect()
            }
        }

    suspend fun probeStatus(baseUrl: String, token: String): MachineStatus =
        withContext(Dispatchers.IO) {
            val start = System.currentTimeMillis()
            var conn: HttpURLConnection? = null
            try {
                val url = URL("${baseUrl.trimEnd('/')}/api/status")
                conn = (DirectNetwork.open(url) as HttpURLConnection).apply {
                    requestMethod = "GET"
                    connectTimeout = 3500
                    readTimeout = 3500
                    setRequestProperty("Cache-Control", "no-store")
                    if (token.isNotBlank()) {
                        setRequestProperty("Cookie", "tr_auth=$token")
                    }
                }
                val code = conn.responseCode
                val rtt = (System.currentTimeMillis() - start).coerceAtLeast(1L)
                when (code) {
                    in 200..299 -> {
                        val body = conn.inputStream.bufferedReader(StandardCharsets.UTF_8).use { it.readText() }
                        val obj = json.parseToJsonElement(body).jsonObject
                        val name = obj["name"]?.jsonPrimitive?.content.orEmpty()
                        val platform = obj["platform"]?.jsonPrimitive?.content.orEmpty()
                        val deviceType = obj["deviceType"]?.jsonPrimitive?.content.orEmpty()
                        val conns = obj["connections"]?.jsonPrimitive?.intOrNull
                            ?: obj["sessions"]?.jsonArray?.size
                            ?: 0
                        val nearbyId = obj["nearbyId"]?.jsonPrimitive?.content.orEmpty()
                        val deviceId = nearbyId.takeIf { it.length == 32 && it.all { c -> c in "0123456789abcdef" } }.orEmpty()
                        MachineStatus.Online(name, platform, deviceType, conns, rtt, deviceId)
                    }
                    401 -> {
                        AppLog.w("API", "Token required for $baseUrl")
                        MachineStatus.AuthRequired(rttMs = rtt)
                    }
                    else -> {
                        AppLog.w("API", "Probe $baseUrl returned HTTP $code")
                        MachineStatus.Offline("HTTP $code")
                    }
                }
            } catch (e: Exception) {
                MachineStatus.Offline(e.javaClass.simpleName)
            } finally {
                conn?.disconnect()
            }
        }

    suspend fun uploadFile(
        baseUrl: String,
        token: String,
        filename: String,
        contentLength: Long,
        openStream: () -> InputStream?,
        isCancelled: () -> Boolean = { false },
        onProgress: (Long, Long) -> Unit = { _, _ -> }
    ): UploadResult = withContext(Dispatchers.IO) {
        var conn: HttpURLConnection? = null
        try {
            val url = URL("${baseUrl.trimEnd('/')}/api/files/upload")
            val encodedName = URLEncoder.encode(filename, StandardCharsets.UTF_8.name())
                .replace("+", "%20")
            conn = (DirectNetwork.open(url) as HttpURLConnection).apply {
                requestMethod = "POST"
                connectTimeout = 8000
                readTimeout = 30000
                doOutput = true
                if (contentLength >= 0L) {
                    setFixedLengthStreamingMode(contentLength)
                } else {
                    setChunkedStreamingMode(64 * 1024)
                }
                setRequestProperty("Origin", baseUrl.trimEnd('/'))
                setRequestProperty("Content-Type", "application/octet-stream")
                setRequestProperty("X-Filename", encodedName)
                setRequestProperty("X-Destination", "downloads")
                if (token.isNotBlank()) {
                    setRequestProperty("Cookie", "tr_auth=$token")
                }
            }
            var total = 0L
            val input = openStream() ?: return@withContext UploadResult.Failure("Could not open file")
            input.use { src ->
                conn.outputStream.use { dst ->
                    val buf = ByteArray(64 * 1024)
                    while (true) {
                        if (isCancelled()) return@withContext UploadResult.Failure("Cancelled")
                        val n = src.read(buf)
                        if (n <= 0) break
                        dst.write(buf, 0, n)
                        total += n
                        onProgress(total, contentLength)
                    }
                }
            }
            onProgress(total, if (contentLength > 0L) contentLength else total)
            val code = conn.responseCode
            if (code in 200..299) {
                UploadResult.Success(filename, total)
            } else {
                UploadResult.Failure(readErrorBody(conn).ifBlank { "HTTP $code" })
            }
        } catch (e: Exception) {
            if (isCancelled()) UploadResult.Failure("Cancelled")
            else UploadResult.Failure(e.message ?: "Upload failed")
        } finally {
            conn?.disconnect()
        }
    }

    suspend fun postClipboardText(
        baseUrl: String,
        token: String,
        text: String
    ): AuthResult = withContext(Dispatchers.IO) {
        var conn: HttpURLConnection? = null
        try {
            val url = URL("${baseUrl.trimEnd('/')}/api/clipboard")
            conn = (DirectNetwork.open(url) as HttpURLConnection).apply {
                requestMethod = "POST"
                connectTimeout = 5000
                readTimeout = 5000
                doOutput = true
                setRequestProperty("Origin", baseUrl.trimEnd('/'))
                setRequestProperty("Content-Type", "application/json")
                if (token.isNotBlank()) {
                    setRequestProperty("Cookie", "tr_auth=$token")
                }
            }
            val payload = JSONObject().put("text", text).toString()
                .toByteArray(StandardCharsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            val code = conn.responseCode
            if (code in 200..299) {
                AppLog.i("Clipboard", "Pushed text (${text.length} chars) to $baseUrl")
                AuthResult.Success
            } else {
                val err = readErrorBody(conn).ifBlank { "HTTP $code" }
                AppLog.w("Clipboard", "Text push failed to $baseUrl: $err")
                AuthResult.Failure(err)
            }
        } catch (e: Exception) {
            val msg = e.message ?: "Clipboard sync failed"
            AppLog.e("Clipboard", "Text push error to $baseUrl: $msg")
            AuthResult.Failure(msg)
        } finally {
            conn?.disconnect()
        }
    }

    suspend fun postClipboardImage(
        baseUrl: String,
        token: String,
        mime: String,
        bytes: ByteArray
    ): AuthResult = withContext(Dispatchers.IO) {
        var conn: HttpURLConnection? = null
        try {
            val url = URL("${baseUrl.trimEnd('/')}/api/clipboard/image")
            conn = (DirectNetwork.open(url) as HttpURLConnection).apply {
                requestMethod = "POST"
                connectTimeout = 8000
                readTimeout = 15000
                doOutput = true
                setFixedLengthStreamingMode(bytes.size)
                setRequestProperty("Origin", baseUrl.trimEnd('/'))
                setRequestProperty("Content-Type", mime)
                if (token.isNotBlank()) {
                    setRequestProperty("Cookie", "tr_auth=$token")
                }
            }
            conn.outputStream.use { it.write(bytes) }
            val code = conn.responseCode
            if (code in 200..299) {
                AppLog.i("Clipboard", "Pushed image ($mime, ${bytes.size} bytes) to $baseUrl")
                AuthResult.Success
            } else {
                val err = readErrorBody(conn).ifBlank { "HTTP $code" }
                AppLog.w("Clipboard", "Image push failed to $baseUrl: $err")
                AuthResult.Failure(err)
            }
        } catch (e: Exception) {
            val msg = e.message ?: "Image paste failed"
            AppLog.e("Clipboard", "Image push error to $baseUrl: $msg")
            AuthResult.Failure(msg)
        } finally {
            conn?.disconnect()
        }
    }

    private fun readErrorBody(conn: HttpURLConnection): String {
        val stream = conn.errorStream ?: return ""
        return try {
            val text = stream.bufferedReader(StandardCharsets.UTF_8).use { it.readText() }
            try {
                json.parseToJsonElement(text).jsonObject["error"]?.jsonPrimitive?.content ?: text
            } catch (_: Exception) {
                text
            }
        } catch (_: Exception) {
            ""
        }
    }
}
