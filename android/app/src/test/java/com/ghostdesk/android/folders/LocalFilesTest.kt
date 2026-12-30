package com.ghostdesk.android.folders

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyRoute
import java.io.File
import java.net.InetAddress
import java.nio.file.Files
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LocalFilesTest {
    private val root = Files.createTempDirectory("storage").toFile()
    private val outside = Files.createTempDirectory("outside").toFile().apply { resolve("secret").writeText("s") }
    private val good = root.resolve("Downloads").apply { mkdirs() }

    init { Files.createSymbolicLink(good.resolve("escape").toPath(), outside.toPath()) }

    @After
    fun close() { root.deleteRecursively(); outside.deleteRecursively() }

    private fun ok(path: String) = localPathOk(path, listOf(root))

    @Test
    fun nothingOutsideAndNothingPrivate() {
        assertTrue(ok(good.path))
        for (bad in listOf(outside.path, "${good.path}/escape", "${good.path}/escape/secret", "${good.path}/../../etc", "", "a\u0000")) assertFalse(bad, ok(bad))
        for (private in listOf("data", "obb")) assertFalse(ok(root.resolve("Android/$private/other").apply { mkdirs() }.path))
        // Shared storage does not tell upper from lower case
        assertFalse(ok(root.resolve("android/DATA/other").apply { mkdirs() }.path))
        assertTrue(ok(root.resolve("Android/media").path))
        assertFalse(localPathOk(good.path, listOf(root), listOf(good)))
        assertFalse(localPathOk("${root.path}x", listOf(root))) // a name that only begins the same
    }

    @Test
    fun listsFoldersFirstAndHidesWhatIsHidden() {
        for (name in listOf("b.txt", "A.txt", ".dot", ".ghostdesk-0123456789abcdef.part")) good.resolve(name).writeText("x")
        good.resolve("zeta").mkdir()
        assertEquals(listOf("zeta", "A.txt", "b.txt"), LocalFiles.list(good.path, roots = listOf(root))!!.map { it.name })
        assertTrue(LocalFiles.list(good.path, true, listOf(root))!!.any { it.name == ".dot" })
        assertNull(LocalFiles.list(outside.path, roots = listOf(root)))
    }

    private fun why(block: () -> Unit) = (runCatching(block).exceptionOrNull() as? ShareNo)?.why

    @Test
    fun aFolderSharedByItsPathFollowsTheRules() {
        val files = ShareFiles(FileTree(good.path, ::ok))
        fun upload(path: String, text: String, replace: Boolean = false) =
            files.put(path, text.length.toLong(), replace).run { write(text.toByteArray()); finish() }
        assertEquals("a.txt", upload("a.txt", "one"))
        assertEquals("a (2).txt", upload("a.txt", "two"))
        assertEquals("a.txt", upload("a.txt", "three", replace = true))
        assertEquals("three", files.get("a.txt").first.use { String(it.readBytes()) })
        files.mkdir("sub")
        files.rename("a.txt", "sub/b.txt")
        assertEquals("three", good.resolve("sub/b.txt").readText())
        assertEquals(listOf("a (2).txt", "sub"), files.list("", "").first.map { it.name }) // and no link
        assertEquals("missing", why { files.get("escape/secret") })
        assertEquals("exists", why { files.delete("sub", false) })
        files.delete("sub", true)
        assertFalse(good.resolve("sub").exists())
        files.put("half", 10, false).apply { write("1".toByteArray()); abort() }
        assertEquals(setOf("a (2).txt", "escape"), good.list()!!.toSet())
        assertTrue(outside.resolve("secret").exists())
    }

    @Test
    fun withoutThePermissionAShareIsNotAvailable() {
        var allowed = true
        val tree = FileTree(good.path) { allowed && ok(it) }
        assertEquals(good.path, tree.root()!!.ref)
        allowed = false
        assertNull(tree.root())
        assertNull(FileTree("${good.path}/escape", ::ok).root())
        allowed = true
        assertEquals("permission", why { tree.open(ShareNode(File(outside, "secret").path, "secret", false)) })
        assertEquals("permission", why { tree.delete(ShareNode(root.path, "root", true)) })
    }

    /* ---- who shares with me ---- */

    private fun device(id: Char, vararg routes: NearbyRoute) = NearbyDevice(id.toString().repeat(32), "Device $id", "desktop", routes.toList())
    private val lan = NearbyRoute(InetAddress.getByName("192.168.1.2"), 7445)

    @Test
    fun onlyWhoSharesIsListedAndOneThatIsAwayStays() {
        var now = 0L
        val asked = mutableListOf<FolderLook.Ask>()
        val ends = mutableMapOf<String, (String) -> Unit>()
        fun open() = FolderLook(root.resolve("seen.json"), { now }) { d, tag, failed -> asked += tag as FolderLook.Ask; ends[d.id] = failed; null }
        val a = device('a', lan)
        val b = device('b', lan)
        val far = device('c', NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 128))
        val known = setOf(a.id, b.id, far.id)
        var look = open()
        look.look(listOf(a, b, far, device('d', lan)), known)
        assertEquals(listOf(a.id, b.id), asked.map { it.id }) // not over Bluetooth alone, and no stranger
        look.answered(asked[0], listOf("Pictures", "Music"))
        look.answered(asked[1], emptyList())
        assertEquals(listOf(listOf("Pictures", "Music")), look.shared.value.map { it.folders })
        look.look(listOf(a, b), known)
        assertEquals(2, asked.size) // once a minute
        look = open()
        look.look(emptyList(), known)
        assertEquals(listOf(false), look.shared.value.map { it.online }) // away, and known from the last time
        now += 60_000
        look.look(listOf(a), known)
        ends[a.id]!!("connection")
        assertEquals(1, look.shared.value.size) // a lost connection says nothing about the folders
        now += 60_000
        look.look(listOf(a), known)
        ends[a.id]!!("unpaired")
        assertTrue(look.shared.value.isEmpty())
        look.answered(FolderLook.Ask(a.id, "A", "desktop"), listOf("Music"))
        look.look(listOf(a), known - a.id) // no friend any more
        assertTrue(look.shared.value.isEmpty())
    }
}
