package com.ghostdesk.android.folders

import android.content.Context
import android.content.Intent
import android.database.Cursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import android.webkit.MimeTypeMap
import com.ghostdesk.android.nearby.NEARBY_SIZE_MAX
import java.io.Closeable
import java.io.FileNotFoundException
import java.io.IOException
import java.io.InputStream

/* The same rules as gd_share_fs.c. No id of the provider leaves this file: every part of a path is looked up by name. */

private const val PATH_BYTES = 1024
private const val PARTS_MAX = 32
private const val NAME_BYTES = 256 // of one name, with its end
internal const val SHARE_PAGE = 500
internal const val SHARE_DELETE_MAX = 10_000
internal const val SHARE_SPARE = 64L shl 20
private const val NAMES_MAX = 200_000
private const val DEPTH_MAX = 64
private const val TRIES_MAX = 99
private const val CHECK_EVERY = 8L shl 20
private const val LEFT_SECONDS = 86_400L

/** One file or folder. [ref] is known to the tree only; [mtime] is in seconds. */
class ShareNode(val ref: String, val name: String, val dir: Boolean, val size: Long = 0, val mtime: Long = 0)

/** A new file that is being written. */
interface ShareOut : Closeable {
    val node: ShareNode
    fun write(data: ByteArray, count: Int)

    /** Where this file is kept; 0 when nobody can tell. */
    fun freeBytes(): Long
}

/** One shared folder. Everything may throw. */
interface ShareTree {
    /** Null when the folder is not available any more. */
    fun root(): ShareNode?
    fun list(dir: ShareNode): List<ShareNode>
    fun open(file: ShareNode): InputStream
    fun create(dir: ShareNode, name: String): ShareOut
    fun rename(node: ShareNode, name: String): ShareNode
    fun move(node: ShareNode, from: ShareNode, to: ShareNode): ShareNode

    /** A file, or a folder that the caller found or made empty. */
    fun delete(node: ShareNode)
    fun mkdir(dir: ShareNode, name: String): ShareNode
}

/** [why] is a word of the protocol. */
class ShareNo(val why: String) : Exception(why)

internal fun shareWhy(e: Throwable): String = when {
    e is ShareNo -> e.why
    e is SecurityException || e is UnsupportedOperationException -> "permission"
    e is FileNotFoundException -> "missing"
    (e.cause as? ErrnoException)?.errno == OsConstants.ENOSPC -> "space"
    else -> "storage"
}

/** The name of an upload under way: refused in every request and left out of lists. */
internal fun shareHidden(name: String): Boolean =
    name.length == 32 && name.startsWith(".ghostdesk-") && name.endsWith(".part") && shareHex(name.substring(11, 27), 16)

private fun nameOk(name: String) = name.isNotEmpty() && name != "." && name != ".." && '/' !in name &&
    shareText(name) >= 0 && name.toByteArray().size < NAME_BYTES

/** Relative, with `/`; empty is the shared folder itself. */
internal fun sharePathOk(path: String): Boolean {
    if (path.isEmpty()) return true
    if (shareText(path) < 0 || path.toByteArray().size > PATH_BYTES) return false
    val parts = path.split('/')
    return parts.size <= PARTS_MAX && parts.all { nameOk(it) && !shareHidden(it) }
}

/** "name (i).ext"; [i] 1 is the name itself. Null when it gets too long. */
private fun numbered(name: String, i: Int): String? {
    val dot = name.lastIndexOf('.').takeIf { it > 0 } ?: name.length
    val out = if (i == 1) name else "${name.substring(0, dot)} ($i)${name.substring(dot)}"
    return out.takeIf { it.toByteArray().size < NAME_BYTES }
}

/** What may be done in [tree]. Refusals are [ShareNo]; levels are the caller's. */
class ShareFiles(private val tree: ShareTree) {
    private fun root() = tree.root() ?: throw ShareNo("missing")

    /** What lists and paths see: of two entries of one name the first counts. */
    private fun children(dir: ShareNode) = tree.list(dir).filter { nameOk(it.name) }.distinctBy { it.name }

    private fun child(dir: ShareNode, name: String) = children(dir).find { it.name == name }

    /** Shared storage does not tell cases apart, so neither does this. */
    private fun taken(dir: ShareNode, name: String, but: String? = null) =
        tree.list(dir).any { it.ref != but && it.name.equals(name, ignoreCase = true) }

    private fun find(path: String): ShareNode {
        if (!sharePathOk(path)) throw ShareNo("name")
        var at = root()
        if (path.isEmpty()) return at
        for (part in path.split('/')) {
            if (!at.dir) throw ShareNo("missing")
            at = child(at, part) ?: throw ShareNo("missing")
        }
        return at
    }

    /** The folder that holds [path], and its name there. */
    private fun parent(path: String): Pair<ShareNode, String> {
        if (path.isEmpty()) throw ShareNo("permission") // the shared folder itself
        if (!sharePathOk(path)) throw ShareNo("name")
        val dir = find(path.substringBeforeLast('/', ""))
        if (!dir.dir) throw ShareNo("missing")
        return dir to path.substringAfterLast('/')
    }

    /** The first [SHARE_PAGE] names after [after], and whether there are more. */
    fun list(path: String, after: String): Pair<List<ShareNode>, Boolean> {
        val dir = find(path)
        if (!dir.dir) throw ShareNo("missing")
        val all = children(dir)
        if (all.size > NAMES_MAX) throw ShareNo("many")
        val rest = all.filter { !shareHidden(it.name) && (it.dir || it.size >= 0) && it.name > after }.sortedBy { it.name }
        return rest.take(SHARE_PAGE) to (rest.size > SHARE_PAGE)
    }

    fun get(path: String): Pair<InputStream, Long> {
        val node = find(path)
        if (path.isEmpty() || node.dir || node.size !in 0..NEARBY_SIZE_MAX) throw ShareNo("missing")
        return tree.open(node) to node.size
    }

    /** An upload into a part file, which gets its name only when complete. */
    inner class Put internal constructor(
        private val dir: ShareNode, private val wanted: String, private val size: Long, private val replace: Boolean,
        private val out: ShareOut
    ) {
        private var done = 0L
        private var checked = 0L
        private var over = false

        fun write(data: ByteArray) {
            if (data.size > size - done) throw ShareNo("storage") // more than was said
            out.write(data, data.size)
            done += data.size
            if (done - checked >= CHECK_EVERY) {
                checked = done
                if (out.freeBytes() <= SHARE_SPARE) throw ShareNo("space")
            }
        }

        /** The name the file got. */
        fun finish(): String {
            if (done != size) throw ShareNo("storage")
            out.close()
            return (if (replace) over() else beside()).also { over = true }
        }

        /** Takes the old file's place; that one is moved aside first and goes only when the new one stands. */
        private fun over(): String {
            val old = child(dir, wanted) ?: return beside()
            if (old.dir) throw ShareNo("exists")
            val spare = free(dir, wanted, 2)
            val aside = tree.rename(old, spare)
            val name = try {
                tree.rename(out.node, wanted).name
            } catch (e: Exception) {
                runCatching { tree.rename(aside, wanted) }
                throw e
            }
            runCatching { tree.delete(aside) }
            return name
        }

        private fun beside(): String = numbering(dir, wanted) { tree.rename(out.node, it).name }

        /** Removes what was half written. Does nothing after [finish]. */
        fun abort() {
            if (over) return
            over = true
            runCatching { out.close() }
            runCatching { tree.delete(out.node) }
        }
    }

    private fun free(dir: ShareNode, name: String, from: Int): String {
        for (i in from..TRIES_MAX) {
            val next = numbered(name, i) ?: throw ShareNo("name")
            if (!taken(dir, next)) return next
        }
        throw ShareNo("exists")
    }

    /** Makes something under [name], or "name (2)" and so on. */
    private fun numbering(dir: ShareNode, name: String, make: (String) -> String): String {
        var from = 1
        while (true) {
            val next = free(dir, name, from)
            try {
                return make(next)
            } catch (e: Exception) {
                if (!taken(dir, next)) throw e // otherwise somebody else was quicker
                from++
            }
        }
    }

    fun put(path: String, size: Long, replace: Boolean): Put {
        if (size !in 0..NEARBY_SIZE_MAX) throw ShareNo("space")
        val (dir, name) = parent(path)
        if (replace && child(dir, name)?.dir == true) throw ShareNo("exists")
        val part = ".ghostdesk-${shareRandomHex(8)}.part"
        val out = tree.create(dir, part)
        val put = Put(dir, name, size, replace, out)
        val room = runCatching { out.freeBytes() }.getOrDefault(0L)
        val why = when {
            out.node.name != part -> "storage"
            room <= SHARE_SPARE || room - SHARE_SPARE <= size -> "space"
            else -> return put
        }
        put.abort()
        throw ShareNo(why)
    }

    fun mkdir(path: String): String {
        val (dir, name) = parent(path)
        return numbering(dir, name) { tree.mkdir(dir, it).name }
    }

    fun rename(path: String, to: String) {
        val (from, name) = parent(path)
        if (to.isEmpty()) throw ShareNo("name")
        val (into, next) = parent(to)
        val node = child(from, name) ?: throw ShareNo("missing")
        if (to.startsWith("$path/")) throw ShareNo("name") // into itself
        if (to == path || taken(into, next, but = node.ref)) throw ShareNo("exists")
        if (path.substringBeforeLast('/', "") == to.substringBeforeLast('/', "")) {
            named(node, next, name)
            return
        }
        if (next != name && taken(into, name)) throw ShareNo("exists")
        val moved = tree.move(node, from, into)
        try {
            if (next != name) named(moved, next, name)
        } catch (e: Exception) {
            runCatching { tree.move(moved, into, from) }
            throw e
        }
    }

    /** A provider may change a name it cannot keep: then it is put back. */
    private fun named(node: ShareNode, next: String, before: String) {
        val done = tree.rename(node, next)
        if (done.name != next) {
            runCatching { tree.rename(done, before) }
            throw ShareNo("name")
        }
    }

    fun delete(path: String, recursive: Boolean) {
        val (dir, name) = parent(path)
        val node = child(dir, name) ?: throw ShareNo("missing")
        if (node.dir && tree.list(node).isNotEmpty()) {
            if (!recursive) throw ShareNo("exists")
            walk(node, 0, intArrayOf(0), false) // all counted before one goes
            walk(node, 0, intArrayOf(0), true)
        }
        tree.delete(node)
    }

    private fun walk(dir: ShareNode, depth: Int, count: IntArray, wipe: Boolean) {
        for (entry in tree.list(dir)) {
            if (++count[0] > SHARE_DELETE_MAX) throw ShareNo("many")
            if (entry.dir) {
                if (depth >= DEPTH_MAX) throw ShareNo("many")
                walk(entry, depth + 1, count, wipe)
            }
            if (wipe) tree.delete(entry)
        }
    }

    /** Removes uploads that a stop or a crash left behind more than a day ago. */
    fun clean(now: Long = System.currentTimeMillis() / 1000) {
        var seen = 0
        fun look(dir: ShareNode, depth: Int) {
            for (entry in tree.list(dir)) {
                if (++seen > NAMES_MAX) return
                if (entry.dir) {
                    if (depth < PARTS_MAX) runCatching { look(entry, depth + 1) }
                } else if (shareHidden(entry.name) && entry.mtime > 0 && now - entry.mtime > LEFT_SECONDS) {
                    runCatching { tree.delete(entry) }
                }
            }
        }
        tree.root()?.let { look(it, 0) }
    }
}

/** A folder that the owner chose with `ACTION_OPEN_DOCUMENT_TREE`. Android forbids anything outside it. */
class DocumentsTree(context: Context, path: String) : ShareTree {
    private val resolver = context.contentResolver
    private val tree = Uri.parse(path)

    private fun uri(node: ShareNode) = DocumentsContract.buildDocumentUriUsingTree(tree, node.ref)

    private fun rows(uri: Uri): List<ShareNode> {
        val columns = arrayOf(
            Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE,
            Document.COLUMN_LAST_MODIFIED, Document.COLUMN_FLAGS
        )
        val cursor = resolver.query(uri, columns, null, null, null) ?: throw IOException("no answer")
        return cursor.use {
            // Half a list would look like an empty folder, which may be deleted.
            if (it.extras.getBoolean(DocumentsContract.EXTRA_LOADING) || it.extras.containsKey(DocumentsContract.EXTRA_ERROR)) {
                throw IOException("incomplete")
            }
            buildList { while (it.moveToNext()) add(node(it)) }
        }
    }

    private fun node(row: Cursor): ShareNode {
        val dir = row.getString(2) == Document.MIME_TYPE_DIR
        // A virtual document or one without a size is no ordinary file: its size -1 keeps it from being read.
        val virtual = row.getInt(5) and Document.FLAG_VIRTUAL_DOCUMENT != 0
        val size = if (dir) 0 else if (virtual || row.isNull(3)) -1 else row.getLong(3)
        return ShareNode(row.getString(0), row.getString(1).orEmpty(), dir, size, row.getLong(4) / 1000)
    }

    private fun at(uri: Uri?): ShareNode = rows(uri ?: throw IOException("refused")).single()

    override fun root(): ShareNode? = runCatching {
        if (tree.scheme != "content" || !DocumentsContract.isTreeUri(tree)) return null
        if (resolver.persistedUriPermissions.none { it.uri == tree && it.isReadPermission }) return null
        at(DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree))).takeIf { it.dir }
    }.getOrNull()

    override fun list(dir: ShareNode) = rows(DocumentsContract.buildChildDocumentsUriUsingTree(tree, dir.ref))

    override fun open(file: ShareNode): InputStream = resolver.openInputStream(uri(file)) ?: throw IOException("refused")

    private fun make(dir: ShareNode, type: String, name: String) =
        at(DocumentsContract.createDocument(resolver, uri(dir), type, name))

    override fun create(dir: ShareNode, name: String): ShareOut {
        // The type that goes with the ending, or Android would add another ending.
        val type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase())
        val made = make(dir, type ?: "application/octet-stream", name)
        val file: ParcelFileDescriptor = try {
            resolver.openFileDescriptor(uri(made), "w") ?: throw IOException("refused")
        } catch (e: Exception) {
            runCatching { delete(made) }
            throw e
        }
        val stream = ParcelFileDescriptor.AutoCloseOutputStream(file)
        return object : ShareOut {
            override val node = made
            override fun write(data: ByteArray, count: Int) = stream.write(data, 0, count)
            override fun freeBytes() = Os.fstatvfs(file.fileDescriptor).let { it.f_bavail * it.f_frsize }
            override fun close() = stream.close()
        }
    }

    override fun rename(node: ShareNode, name: String) = at(DocumentsContract.renameDocument(resolver, uri(node), name))

    override fun move(node: ShareNode, from: ShareNode, to: ShareNode) =
        at(DocumentsContract.moveDocument(resolver, uri(node), uri(from), uri(to)))

    override fun delete(node: ShareNode) {
        if (!DocumentsContract.deleteDocument(resolver, uri(node))) throw IOException("refused")
    }

    override fun mkdir(dir: ShareNode, name: String) = make(dir, Document.MIME_TYPE_DIR, name)

    companion object {
        private const val READ = Intent.FLAG_GRANT_READ_URI_PERMISSION
        private const val WRITE = Intent.FLAG_GRANT_WRITE_URI_PERMISSION

        /** Keeps the permission for a folder just chosen. */
        fun keep(context: Context, folder: Uri) = context.contentResolver.takePersistableUriPermission(folder, READ or WRITE)

        fun release(context: Context, path: String) {
            runCatching { context.contentResolver.releasePersistableUriPermission(Uri.parse(path), READ or WRITE) }
        }
    }
}
