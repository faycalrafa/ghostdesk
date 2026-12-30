package com.ghostdesk.android.folders

import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.nio.file.Files
import java.nio.file.LinkOption
import java.nio.file.StandardCopyOption

/**
 * A shared folder that the owner chose in `My files`, by its path. As [DocumentsTree] for the rest: [ShareFiles] has the rules.
 * No symbolic link is ever listed, opened or followed, and [ok] says at every use whether a path may be touched.
 */
internal class FileTree(private val path: String, private val ok: (String) -> Boolean = { LocalFiles.checked(it) != null }) : ShareTree {
    private fun plain(file: File) = !Files.isSymbolicLink(file.toPath())

    private fun node(file: File) = ShareNode(
        file.path, file.name, file.isDirectory,
        // What is neither a file nor a folder cannot be read: its size says so.
        if (file.isDirectory) 0 else if (Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS)) file.length() else -1,
        file.lastModified() / 1000
    )

    private fun checked(node: ShareNode): File {
        val file = File(node.ref)
        if (!ok(node.ref) || !plain(file) || node.ref != path && !node.ref.startsWith("$path/")) throw ShareNo("permission")
        return file
    }

    private fun inside(dir: ShareNode, name: String) = File(checked(dir), name).also { if (!ok(it.path)) throw ShareNo("permission") }

    override fun root(): ShareNode? = File(path).takeIf { ok(path) && it.isDirectory && plain(it) && it.canRead() }?.let(::node)

    override fun list(dir: ShareNode): List<ShareNode> =
        (checked(dir).listFiles() ?: throw IOException("refused")).filter { plain(it) && ok(it.path) }.map(::node)

    override fun open(file: ShareNode): InputStream = FileInputStream(checked(file))

    override fun create(dir: ShareNode, name: String): ShareOut {
        val file = inside(dir, name)
        if (!file.createNewFile()) throw IOException("exists")
        val stream = FileOutputStream(file)
        return object : ShareOut {
            override val node = node(file)
            override fun write(data: ByteArray, count: Int) = stream.write(data, 0, count)
            override fun freeBytes() = file.usableSpace
            override fun close() = stream.close()
        }
    }

    private fun moved(from: File, to: File): ShareNode {
        Files.move(from.toPath(), to.toPath(), StandardCopyOption.ATOMIC_MOVE)
        return node(to)
    }

    override fun rename(node: ShareNode, name: String): ShareNode {
        val from = checked(node)
        val to = File(from.parentFile, name)
        if (!ok(to.path)) throw ShareNo("permission")
        // An atomic move would take the place of a file that is there.
        if (to.exists() && !(from.name != name && from.name.equals(name, ignoreCase = true))) throw IOException("exists")
        return moved(from, to)
    }

    override fun move(node: ShareNode, from: ShareNode, to: ShareNode): ShareNode {
        val target = inside(to, node.name)
        if (target.exists()) throw IOException("exists")
        return moved(checked(node), target)
    }

    override fun delete(node: ShareNode) {
        if (node.ref == path || !checked(node).delete()) throw IOException("refused")
    }

    override fun mkdir(dir: ShareNode, name: String): ShareNode {
        val made = inside(dir, name)
        if (!made.mkdir()) throw IOException("refused")
        return node(made)
    }
}
