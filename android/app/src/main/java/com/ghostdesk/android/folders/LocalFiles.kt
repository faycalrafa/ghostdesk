package com.ghostdesk.android.folders

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.Environment
import android.os.storage.StorageManager
import java.io.File
import java.text.Collator

data class LocalEntry(
    val path: String,
    val name: String,
    val isDir: Boolean,
    val size: Long,
    val mtime: Long
)

/**
 * Ensures [path] resolves canonically inside one of [roots] and never inside `Android/data`,
 * `Android/obb`, or [appDirs]. Prevents symlink escapes.
 */
fun localPathOk(path: String, roots: List<File>, appDirs: List<File> = emptyList()): Boolean {
    if (path.isEmpty() || '\u0000' in path) return false
    val raw = File(path)
    val canon = runCatching { raw.canonicalFile }.getOrNull() ?: return false
    val canonPath = canon.path
    val insideRoot = roots.any { root ->
        val rc = runCatching { root.canonicalFile }.getOrNull()?.path ?: return@any false
        canonPath == rc || canonPath.startsWith("$rc/")
    }
    if (!insideRoot) return false
    for (appDir in appDirs) {
        val ac = runCatching { appDir.canonicalFile }.getOrNull()?.path ?: continue
        if (canonPath == ac || canonPath.startsWith("$ac/")) return false
    }
    val forbidden = roots.flatMap { r ->
        val rc = runCatching { r.canonicalFile }.getOrNull()?.path ?: return@flatMap emptyList()
        listOf("$rc/Android/data", "$rc/Android/obb")
    }
    // Shared storage does not tell `Android/data` from `android/DATA`.
    if (forbidden.any { canonPath.equals(it, ignoreCase = true) || canonPath.startsWith("$it/", ignoreCase = true) }) return false
    return true
}

/** The owner's own files, as `My files` shows them. Every path goes through [checked] at each use. */
internal object LocalFiles {
    const val PAGE = 500

    @Volatile
    private var cards: List<Pair<String, File>> = emptyList()

    fun hasPermission(context: Context): Boolean =
        if (Build.VERSION.SDK_INT >= 30) Environment.isExternalStorageManager()
        else context.checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    /** This phone and the cards in it. Asks Android. */
    fun volumes(context: Context): List<Pair<String, File>> {
        val main = Environment.getExternalStorageDirectory()
        val storage = context.getSystemService(StorageManager::class.java)
        cards = if (Build.VERSION.SDK_INT < 30) emptyList() else storage?.storageVolumes.orEmpty()
            .filter { !it.isPrimary && it.state == Environment.MEDIA_MOUNTED }
            .mapNotNull { volume -> volume.directory?.let { (volume.getDescription(context) ?: "SD card") to it } }
        return listOf("This phone" to main) + cards
    }

    fun roots(): List<File> = listOf(Environment.getExternalStorageDirectory()) + cards.map { it.second }

    /** The file at [path] when it may be shown, opened, shared or sent now; no private folder and nothing a link leads to. */
    fun checked(path: String): File? = File(path).takeIf { localPathOk(path, roots()) && it.exists() }

    fun shortcuts(): List<Pair<String, File>> {
        val root = Environment.getExternalStorageDirectory()
        return listOf(
            "Downloads" to Environment.DIRECTORY_DOWNLOADS, "Pictures" to Environment.DIRECTORY_PICTURES,
            "Documents" to Environment.DIRECTORY_DOCUMENTS, "Videos" to Environment.DIRECTORY_MOVIES, "Music" to Environment.DIRECTORY_MUSIC
        ).map { (label, name) -> label to File(root, name) }.filter { it.second.isDirectory }
    }

    /** Folders first, then by name; null when the folder cannot be read. */
    fun list(path: String, showHidden: Boolean = false, roots: List<File> = roots()): List<LocalEntry>? {
        if (!localPathOk(path, roots)) return null
        val collator = Collator.getInstance()
        return File(path).listFiles()
            ?.filter { (showHidden || !it.name.startsWith(".")) && !shareHidden(it.name) && localPathOk(it.path, roots) }
            ?.map { LocalEntry(it.path, it.name, it.isDirectory, if (it.isDirectory) 0L else it.length(), it.lastModified()) }
            ?.sortedWith(compareBy<LocalEntry> { !it.isDir }.thenBy(collator) { it.name })
    }
}
