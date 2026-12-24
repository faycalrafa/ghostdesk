package com.ghostdesk.android.data

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.provider.Settings
import android.widget.Toast
import androidx.core.content.FileProvider
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull
import java.io.File
import java.io.FileOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.nio.charset.StandardCharsets

data class ApkReleaseInfo(
    val version: String,
    val releaseUrl: String,
    val notes: String,
    val assetName: String,
    val downloadUrl: String,
    val sizeBytes: Long
)

sealed interface ApkCheckResult {
    data class UpdateAvailable(val info: ApkReleaseInfo) : ApkCheckResult
    data class UpToDate(val latestVersion: String) : ApkCheckResult
    data class Error(val message: String) : ApkCheckResult
}

object ApkUpdater {
    const val RELEASES_API_URL = "https://api.github.com/repos/faycalrafa/ghostdesk/releases/latest"
    private val json = Json { ignoreUnknownKeys = true }

    fun isNewerVersion(latest: String, current: String): Boolean {
        val lParts = parseSemver(latest) ?: return false
        val cParts = parseSemver(current) ?: return false
        for (i in 0 until 3) {
            if (lParts[i] != cParts[i]) return lParts[i] > cParts[i]
        }
        return false
    }

    private fun parseSemver(raw: String): IntArray? {
        val clean = raw.trim().removePrefix("v").removePrefix("V").substringBefore('-').substringBefore('+')
        if (clean.isEmpty()) return null
        val split = clean.split('.')
        if (split.isEmpty()) return null
        val nums = IntArray(3)
        for (i in 0 until 3) {
            val part = split.getOrNull(i) ?: "0"
            val v = part.toIntOrNull() ?: return null
            if (v < 0) return null
            nums[i] = v
        }
        return nums
    }

    fun parseLatestReleaseJson(body: String, currentVersion: String): ApkReleaseInfo? {
        return try {
            val root = json.parseToJsonElement(body).jsonObject
            val tag = root["tag_name"]?.jsonPrimitive?.content.orEmpty()
            val version = tag.removePrefix("v").removePrefix("V").trim()
            if (version.isEmpty()) return null
            val releaseUrl = root["html_url"]?.jsonPrimitive?.content.orEmpty()
            val notes = root["body"]?.jsonPrimitive?.content.orEmpty()
            val assets = root["assets"]?.jsonArray ?: return null
            val apkAsset = assets.firstOrNull { el ->
                val obj = el.jsonObject
                val name = obj["name"]?.jsonPrimitive?.content.orEmpty()
                name.endsWith(".apk", ignoreCase = true)
            }?.jsonObject ?: return null

            val assetName = apkAsset["name"]?.jsonPrimitive?.content.orEmpty()
            val downloadUrl = apkAsset["browser_download_url"]?.jsonPrimitive?.content.orEmpty()
            val size = apkAsset["size"]?.jsonPrimitive?.longOrNull ?: -1L
            if (downloadUrl.isBlank() || !downloadUrl.startsWith("https://")) return null

            if (!isNewerVersion(version, currentVersion)) return null
            ApkReleaseInfo(
                version = version,
                releaseUrl = releaseUrl,
                notes = notes,
                assetName = assetName,
                downloadUrl = downloadUrl,
                sizeBytes = size
            )
        } catch (_: Exception) {
            null
        }
    }

    fun currentAppVersion(context: Context): String {
        return try {
            val pkg = context.packageManager.getPackageInfo(context.packageName, 0)
            pkg.versionName ?: "1.4.0"
        } catch (_: Exception) {
            "1.4.0"
        }
    }

    suspend fun checkLatestRelease(currentVersion: String): ApkCheckResult = withContext(Dispatchers.IO) {
        var conn: HttpURLConnection? = null
        try {
            conn = (URL(RELEASES_API_URL).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 8000
                readTimeout = 8000
                setRequestProperty("Accept", "application/vnd.github+json")
                setRequestProperty("User-Agent", "GhostDesk-Android/$currentVersion")
            }
            val code = conn.responseCode
            if (code !in 200..299) {
                val msg = "GitHub returned HTTP $code"
                AppLog.w("ApkUpdater", msg)
                return@withContext ApkCheckResult.Error(msg)
            }
            val body = conn.inputStream.bufferedReader(StandardCharsets.UTF_8).use { it.readText() }
            val info = parseLatestReleaseJson(body, currentVersion)
            if (info != null) {
                AppLog.i("ApkUpdater", "Update available: v${info.version} (${info.assetName})")
                ApkCheckResult.UpdateAvailable(info)
            } else {
                val latestTag = runCatching {
                    json.parseToJsonElement(body).jsonObject["tag_name"]?.jsonPrimitive?.content
                        ?.removePrefix("v")?.removePrefix("V")
                }.getOrNull().orEmpty().ifBlank { currentVersion }
                AppLog.i("ApkUpdater", "Up to date (current v$currentVersion, latest v$latestTag)")
                ApkCheckResult.UpToDate(latestTag)
            }
        } catch (e: Exception) {
            val msg = e.message ?: "Update check failed"
            AppLog.e("ApkUpdater", msg)
            ApkCheckResult.Error(msg)
        } finally {
            conn?.disconnect()
        }
    }

    suspend fun downloadApk(
        context: Context,
        info: ApkReleaseInfo,
        onProgress: (Long, Long) -> Unit
    ): Result<File> = withContext(Dispatchers.IO) {
        var conn: HttpURLConnection? = null
        try {
            val dir = File(context.cacheDir, "updates").apply { mkdirs() }
            val safeName = info.assetName.replace(Regex("[^A-Za-z0-9._-]"), "_")
            val target = File(dir, safeName)
            val tmp = File(dir, "$safeName.part")
            if (tmp.exists()) tmp.delete()

            conn = (URL(info.downloadUrl).openConnection() as HttpURLConnection).apply {
                instanceFollowRedirects = true
                connectTimeout = 10000
                readTimeout = 30000
                setRequestProperty("User-Agent", "GhostDesk-Android/${currentAppVersion(context)}")
            }
            val code = conn.responseCode
            if (code !in 200..299) {
                return@withContext Result.failure(IllegalStateException("Download HTTP $code"))
            }
            val total = conn.contentLengthLong.takeIf { it > 0L } ?: info.sizeBytes
            var downloaded = 0L
            var lastReport = 0L
            conn.inputStream.use { input ->
                FileOutputStream(tmp).use { output ->
                    val buf = ByteArray(32 * 1024)
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        output.write(buf, 0, n)
                        downloaded += n
                        val now = System.currentTimeMillis()
                        if (now - lastReport >= 120L || downloaded == total) {
                            lastReport = now
                            onProgress(downloaded, total)
                        }
                    }
                }
            }
            if (target.exists()) target.delete()
            if (!tmp.renameTo(target)) {
                return@withContext Result.failure(IllegalStateException("Failed to finalize APK"))
            }
            AppLog.i("ApkUpdater", "Downloaded ${target.name} ($downloaded bytes)")
            Result.success(target)
        } catch (e: Exception) {
            AppLog.e("ApkUpdater", "Download failed: ${e.message}")
            Result.failure(e)
        } finally {
            conn?.disconnect()
        }
    }

    fun launchApkInstaller(context: Context, apkFile: File) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O &&
            !context.packageManager.canRequestPackageInstalls()
        ) {
            Toast.makeText(
                context,
                "Allow GhostDesk to install unknown apps, then tap Install again.",
                Toast.LENGTH_LONG
            ).show()
            val permIntent = Intent(
                Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                Uri.parse("package:${context.packageName}")
            ).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            context.startActivity(permIntent)
            return
        }
        val uri = FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", apkFile)
        val intent = Intent(Intent.ACTION_VIEW).apply {
            setDataAndType(uri, "application/vnd.android.package-archive")
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        context.startActivity(intent)
        AppLog.i("ApkUpdater", "Launched installer for ${apkFile.name}")
    }
}
