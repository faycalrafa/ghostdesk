package com.ghostdesk.android.data

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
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
                conn = (url.openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    connectTimeout = 5000
                    readTimeout = 5000
                    doOutput = true
                    setRequestProperty("Content-Type", "application/json")
                    setRequestProperty("Origin", baseUrl.trimEnd('/'))
                }
                val escaped = token.replace("\\", "\\\\").replace("\"", "\\\"")
                val payload = """{"token":"$escaped"}""".toByteArray(StandardCharsets.UTF_8)
                conn.outputStream.use { it.write(payload) }
                val code = conn.responseCode
                if (code in 200..299) {
                    AuthResult.Success
                } else {
                    val errText = readErrorBody(conn)
                    AuthResult.Failure(errText.ifBlank { "HTTP $code" })
                }
            } catch (e: Exception) {
                AuthResult.Failure(e.message ?: "Connection failed")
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
                conn = (url.openConnection() as HttpURLConnection).apply {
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
                        MachineStatus.Online(
                            name = name,
                            platform = platform,
                            deviceType = deviceType,
                            connections = conns,
                            rttMs = rtt
                        )
                    }
                    401 -> MachineStatus.AuthRequired(rttMs = rtt)
                    else -> MachineStatus.Offline("HTTP $code")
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
        openStream: () -> InputStream?
    ): UploadResult = withContext(Dispatchers.IO) {
        var conn: HttpURLConnection? = null
        try {
            val url = URL("${baseUrl.trimEnd('/')}/api/files/upload")
            val encodedName = URLEncoder.encode(filename, StandardCharsets.UTF_8.name())
                .replace("+", "%20")
            conn = (url.openConnection() as HttpURLConnection).apply {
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
                        val n = src.read(buf)
                        if (n <= 0) break
                        dst.write(buf, 0, n)
                        total += n
                    }
                }
            }
            val code = conn.responseCode
            if (code in 200..299) {
                UploadResult.Success(filename, total)
            } else {
                UploadResult.Failure(readErrorBody(conn).ifBlank { "HTTP $code" })
            }
        } catch (e: Exception) {
            UploadResult.Failure(e.message ?: "Upload failed")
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
            conn = (url.openConnection() as HttpURLConnection).apply {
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
            val payload = org.json.JSONObject().put("text", text).toString()
                .toByteArray(StandardCharsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            val code = conn.responseCode
            if (code in 200..299) {
                AuthResult.Success
            } else {
                AuthResult.Failure(readErrorBody(conn).ifBlank { "HTTP $code" })
            }
        } catch (e: Exception) {
            AuthResult.Failure(e.message ?: "Clipboard sync failed")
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
