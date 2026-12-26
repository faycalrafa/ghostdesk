package com.ghostdesk.android

import com.ghostdesk.android.folders.FOLDER_DATA
import com.ghostdesk.android.folders.FolderHost
import com.ghostdesk.android.folders.FolderMove
import com.ghostdesk.android.folders.FolderVisitState
import com.ghostdesk.android.folders.SHARE_DELETE_MAX
import com.ghostdesk.android.folders.ShareFiles
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.folders.ShareNo
import com.ghostdesk.android.folders.ShareNode
import com.ghostdesk.android.folders.ShareOut
import com.ghostdesk.android.folders.ShareStore
import com.ghostdesk.android.folders.ShareTree
import com.ghostdesk.android.folders.shareHidden
import com.ghostdesk.android.folders.sharePathOk
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbySource
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** As test_share_fs.c and test_share.c, with a plain folder in place of Android's. */
class FolderTest {
    @get:Rule
    val temp = TemporaryFolder()

    private val here = InetAddress.getByName("127.0.0.1")
    private val listeners = mutableListOf<ServerSocket>()
    private val all = mutableListOf<NearbyServices>()

    @After
    fun close() {
        all.forEach { it.closeAll() }
        listeners.forEach { it.close() }
    }

    private class FileTree(private val base: File) : ShareTree {
        var gone = false
        var free = 1L shl 40

        private fun node(f: File) = ShareNode(f.path, f.name, f.isDirectory, if (f.isDirectory) 0 else f.length(), f.lastModified() / 1000)
        private fun at(n: ShareNode) = File(n.ref)
        private fun check(ok: Boolean) {
            if (!ok) throw IOException("refused")
        }

        override fun root() = if (gone || !base.isDirectory) null else node(base)
        override fun list(dir: ShareNode) = at(dir).listFiles()!!.map(::node)
        override fun open(file: ShareNode) = at(file).inputStream()

        override fun create(dir: ShareNode, name: String): ShareOut {
            val f = File(at(dir), name)
            check(f.createNewFile())
            val stream = FileOutputStream(f)
            return object : ShareOut {
                override val node = node(f)
                override fun write(data: ByteArray, count: Int) = stream.write(data, 0, count)
                override fun freeBytes() = free
                override fun close() = stream.close()
            }
        }

        private fun to(from: File, target: File): ShareNode {
            check(!target.exists() && from.renameTo(target))
            return node(target)
        }

        override fun rename(node: ShareNode, name: String) = to(at(node), File(at(node).parentFile, name))
        override fun move(node: ShareNode, from: ShareNode, to: ShareNode) = to(at(node), File(at(to), node.name))
        override fun delete(node: ShareNode) = check(at(node).delete()) // only an empty folder goes
        override fun mkdir(dir: ShareNode, name: String): ShareNode {
            val f = File(at(dir), name)
            check(f.mkdir())
            return node(f)
        }
    }

    private fun why(block: () -> Unit): String? = try {
        block()
        null
    } catch (e: ShareNo) {
        e.why
    }

    private fun upload(files: ShareFiles, path: String, text: String, replace: Boolean = false): String {
        val data = text.toByteArray()
        val put = files.put(path, data.size.toLong(), replace)
        put.write(data)
        return put.finish()
    }

    private fun parts(dir: File) = dir.list()!!.filter(::shareHidden)

    @Test
    fun paths() {
        for (good in listOf("", "a", "a/b c/d.txt", "...", "a..b")) assertTrue(good, sharePathOk(good))
        val bad = listOf(
            "/", "/etc/passwd", "a/", "a//b", ".", "..", "a/../b", "a\nb", "a\u0000", "\ud800", "x".repeat(256),
            List(33) { "a" }.joinToString("/"), List(5) { "x".repeat(250) }.joinToString("/"),
            ".ghostdesk-0123456789abcdef.part", "a/.ghostdesk-0123456789abcdef.part"
        )
        for (path in bad) assertFalse(path, sharePathOk(path))

        val dir = temp.newFolder()
        File(temp.root, "secret").writeText("s")
        val files = ShareFiles(FileTree(dir))
        for (path in listOf("..", "../secret", "a/../../secret", "/etc/passwd")) {
            assertEquals("name", why { files.get(path) })
            assertEquals("name", why { files.put(path, 1, true) })
            assertEquals("name", why { files.delete(path, true) })
            assertEquals("name", why { files.mkdir(path) })
            assertEquals("name", why { files.list(path, "") })
        }
        // The shared folder itself stays.
        assertEquals("permission", why { files.delete("", true) })
        assertEquals("permission", why { files.rename("", "x") })
        assertEquals("missing", why { files.get("") })
        assertEquals("missing", why { files.get("nothing") })
    }

    @Test
    fun filesAndNames() {
        val dir = temp.newFolder()
        val tree = FileTree(dir)
        val files = ShareFiles(tree)
        assertEquals("a.txt", upload(files, "a.txt", "one"))
        assertEquals("a (2).txt", upload(files, "a.txt", "two"))
        assertEquals("A (3).txt", upload(files, "A.txt", "case")) // shared storage does not tell them apart
        assertEquals("a.txt", upload(files, "a.txt", "new", replace = true))
        assertEquals("new", File(dir, "a.txt").readText())
        assertEquals(listOf("A (3).txt", "a (2).txt", "a.txt"), files.list("", "").first.map { it.name })

        assertEquals("sub", files.mkdir("sub"))
        assertEquals("sub (2)", files.mkdir("sub"))
        assertEquals("exists", why { files.put("sub", 1, true) })
        assertEquals("exists", why { files.rename("a.txt", "a (2).txt") })
        assertEquals("exists", why { files.rename("a.txt", "a.txt") })
        assertEquals("name", why { files.rename("sub", "sub/in") })
        assertEquals("name", why { files.rename("a.txt", "") })
        assertEquals("missing", why { files.rename("a.txt", "no/b") })
        files.rename("a.txt", "sub/b.txt")
        assertEquals("new", File(dir, "sub/b.txt").readText())

        // Broken off: nothing stays, and the old file is whole.
        val put = files.put("sub/b.txt", 10, true)
        put.write("12345".toByteArray())
        assertEquals("storage", why { put.finish() })
        assertEquals("storage", why { put.write(ByteArray(6)) })
        assertEquals(1, parts(File(dir, "sub")).size)
        assertEquals(listOf("b.txt"), files.list("sub", "").first.map { it.name })
        put.abort()
        assertTrue(parts(File(dir, "sub")).isEmpty())
        assertEquals("new", File(dir, "sub/b.txt").readText())

        tree.free = (64L shl 20) + 3
        assertEquals("space", why { files.put("big", 3, false) })
        assertTrue(parts(dir).isEmpty())
        tree.free = 1L shl 40

        assertEquals("exists", why { files.delete("sub", false) })
        files.delete("sub (2)", false)
        files.delete("sub", true)
        assertFalse(File(dir, "sub").exists())

        val left = File(dir, ".ghostdesk-0123456789abcdef.part").apply { writeText("x") }
        files.clean()
        assertTrue(left.exists())
        left.setLastModified(System.currentTimeMillis() - 90_000_000)
        files.clean()
        assertFalse(left.exists())

        tree.gone = true
        assertEquals("missing", why { files.list("", "") })
    }

    @Test
    fun pagesAndTheDeleteLimit() {
        val dir = temp.newFolder()
        val big = File(dir, "big").apply { mkdir() }
        repeat(SHARE_DELETE_MAX + 1) { File(big, "%05d".format(it)).createNewFile() }
        val files = ShareFiles(FileTree(dir))
        val (first, more) = files.list("big", "")
        assertEquals(500, first.size)
        assertTrue(more)
        assertEquals("00500", files.list("big", first.last().name).first.first().name)
        assertEquals("many", why { files.delete("big", true) })
        assertEquals(SHARE_DELETE_MAX + 1, big.list()!!.size) // counted first: nothing went
        File(big, "00000").delete()
        files.delete("big", true)
        assertFalse(big.exists())
    }

    @Test
    fun theStore() {
        val folder = temp.newFolder()
        val host = host(ShareStore(folder), temp.newFolder()) { it == KNOWN }
        assertEquals("Only your devices and friends can be ticked.", host.add("Docs", "p", ShareLevel.READ, listOf(OTHER)))
        assertNotNull(host.add("", "p", ShareLevel.READ, emptyList()))
        assertNull(host.add("Docs", "p", ShareLevel.READ, listOf(KNOWN)))
        val id = ShareStore(folder).shares.single().id
        assertEquals("Only your devices and friends can be ticked.", host.edit(id, devices = listOf(KNOWN, OTHER)))
        assertNull(host.edit(id, level = ShareLevel.FULL))
        assertEquals(ShareLevel.FULL, ShareStore(folder).shares.single().level)

        File(folder, "shares.json").writeText("""{"v":1,"shares":[{"id":"x"}]}""")
        assertTrue(ShareStore(folder).shares.isEmpty())
        assertTrue(File(folder, "shares.json.damaged").exists())
    }

    private fun host(store: ShareStore, dir: File, known: (String) -> Boolean): FolderHost {
        val services = NearbyServices({ "h" }, { "" }, { _, _, _ -> error("no") }, { null }, { false }, { true }, { true })
        return FolderHost(services, store, { FileTree(dir) }, known, Saves(temp.newFolder()))
    }

    /* ---- two peers ---- */

    private class Saves(private val dir: File) : NearbyStore {
        override fun freeBytes() = 1L shl 40
        override fun create(name: String): NearbyStore.Saver {
            val out = ByteArrayOutputStream()
            return object : NearbyStore.Saver {
                override fun write(buffer: ByteArray, count: Int) = out.write(buffer, 0, count)
                override fun commit() = File(dir, name).writeBytes(out.toByteArray())
                override fun discard() = Unit
            }
        }
    }

    private inner class Peer(val relation: String = "own", idleMs: Long = 60_000) {
        val identity = testIdentity()
        val listener = ServerSocket(0, 50, here).also(listeners::add)
        val device = NearbyDevice(identity.id, "Peer", "phone", here, listener.localPort)
        val shared = temp.newFolder()
        val downloads = temp.newFolder()
        val trees = HashMap<String, FileTree>()
        val store = ShareStore(temp.newFolder())
        var friend = relation == "friend"
        val services = NearbyServices(
            { "Peer" }, { "" }, { to, _, _ -> nearbyConnect(here, to.port, to.id, identity) },
            { id -> if (relation == "own") NearbyPaired(id, "Own", "phone", 0) else null }, { false }, { true }, { true },
            friend = { friend }
        ).also(all::add)
        val host = FolderHost(
            services, store, { path -> synchronized(trees) { trees.getOrPut(path) { FileTree(File(path)) } } }, { true },
            Saves(downloads), idleMs = idleMs
        ).also { services.register(it) }

        init {
            background {
                while (true) {
                    val socket = listener.accept()
                    background {
                        val visit = NearbyGuard().enter(socket.inetAddress, socket.localAddress)!!
                        receiveFiles(socket, visit, identity, { true }, MemoryStore(), Recorder(), services = services)
                    }
                }
            }
        }

        val view get() = host.visit.state.value
    }

    private fun until(what: String, check: () -> Boolean) {
        val end = System.nanoTime() + 20_000_000_000
        while (!check()) {
            check(System.nanoTime() < end) { what }
            Thread.sleep(10)
        }
    }

    private fun source(name: String, data: ByteArray) = NearbySource(name, data.size.toLong()) { data.inputStream() }

    @Test
    fun aDeviceLooksIn() {
        val a = Peer() // shares
        val b = Peer() // looks
        val big = ByteArray(3 shl 20) { (it * 7).toByte() }
        File(a.shared, "big.bin").writeBytes(big)
        assertNull(a.host.add("Docs", a.shared.path, ShareLevel.FULL, listOf(b.identity.id)))
        assertNull(a.host.add("Hidden", a.shared.path, ShareLevel.FULL, listOf(OTHER)))
        assertNull(b.host.visit.browse(a.device))
        until("open") { b.view.state == FolderVisitState.OPEN }
        val share = b.view.shares.single()
        assertEquals("Docs", share.name)

        b.host.visit.list(share.id, "")
        until("listed") { b.view.entries.map { it.name } == listOf("big.bin") }
        assertTrue(b.host.visit.get(share.id, "big.bin"))
        until("down") { b.view.transfer?.state == FolderMove.DONE }
        assertArrayEquals(big, File(b.downloads, "big.bin").readBytes())

        assertTrue(b.host.visit.put(share.id, "", listOf(source("up.bin", big), source("two", "2".toByteArray()))))
        until("up") { b.view.transfer?.let { it.name == "two" && it.state == FolderMove.DONE } == true }
        assertArrayEquals(big, File(a.shared, "up.bin").readBytes())
        until("listed again") { b.view.entries.size == 3 }

        assertTrue(b.host.visit.mkdir(share.id, "new"))
        until("made") { File(a.shared, "new").isDirectory && b.view.entries.size == 4 }
        assertTrue(b.host.visit.rename(share.id, "two", "new/two"))
        until("moved") { File(a.shared, "new/two").exists() && b.view.entries.size == 3 }
        assertTrue(b.host.visit.delete(share.id, "new"))
        until("refused") { b.view.note == "exists" }
        assertTrue(b.host.visit.delete(share.id, "new", recursive = true))
        until("gone") { !File(a.shared, "new").exists() }

        // A lower level applies to the next request, and unticking takes the share away.
        assertNull(a.host.edit(share.id, level = ShareLevel.READ))
        until("told") { b.view.shares.singleOrNull()?.level == ShareLevel.READ }
        assertTrue(b.host.visit.delete(share.id, "up.bin"))
        until("not allowed") { b.view.note == "permission" }
        assertTrue(File(a.shared, "up.bin").exists())
        assertNull(a.host.edit(share.id, devices = emptyList()))
        until("unticked") { b.view.shares.isEmpty() && b.view.share.isEmpty() }
    }

    /** A visitor that says what it likes. */
    private inner class Raw(val of: Peer) : NearbyServiceHandler {
        override val name = "folder"
        val heard = LinkedBlockingQueue<JsonObject>()
        var channel: NearbyChannel? = null
        var why = ""
        private var accepted: JsonObject? = null
        private val identity = testIdentity()
        val id = identity.id
        private val services = NearbyServices(
            { "Raw" }, { "" }, { to, _, _ -> nearbyConnect(here, to.port, to.id, identity) }, { null }, { false }, { true }, { true }
        ).also(all::add).also { it.register(this) }

        override fun judge(ask: NearbyServiceAsk) = NearbyVerdict.TurnAway("unavailable")
        override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
            accepted = ask.accepted
            this.channel = channel
        }
        override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
            if (kind == NearbyPacket.JSON) heard.add(Json.parseToJsonElement(String(data)) as JsonObject)
        }
        override fun onClose(channel: NearbyChannel, reason: String) = Unit

        fun open() {
            services.open(of.device, "folder") { c, w -> if (c == null) why = w }
            until("answered") { channel != null || why.isNotEmpty() }
        }

        /** The next answer that is not about the shares. */
        fun next(): String {
            while (true) {
                val m = heard.poll(20, TimeUnit.SECONDS) ?: error("no answer")
                val t = m["t"].toString().trim('"')
                if (t != "shares") return if (t == "no") "no " + m["why"].toString().trim('"') else t
            }
        }

        fun ask(text: String): String {
            channel!!.send(Json.parseToJsonElement(text) as JsonObject)
            return next()
        }
    }

    @Test
    fun everyRefusal() {
        val a = Peer("friend", idleMs = 700)
        val stranger = Peer("stranger")
        val turned = Raw(stranger).also { it.open() }
        assertEquals("unpaired", turned.why)

        val raw = Raw(a).also { it.open() }
        val levels = ShareLevel.entries.associateWith { level ->
            val dir = temp.newFolder()
            File(dir, "f").writeText("x")
            assertNull(a.host.add(level.word, dir.path, level, listOf(raw.id)))
            a.store.shares.last().id to dir
        }
        val unticked = temp.newFolder().also { File(it, "f").writeText("x") }
        assertNull(a.host.add("no", unticked.path, ShareLevel.FULL, listOf(OTHER)))
        var r = 0
        fun req(t: String, share: String, path: String, more: String = "") =
            raw.ask("""{"t":"$t","r":${++r},"share":"$share","path":"$path"$more}""")

        fun cancel() = raw.channel!!.send(Json.parseToJsonElement("""{"t":"cancel","r":$r}""") as JsonObject)

        for (t in listOf("list", "get", "put", "mkdir", "rename", "delete")) {
            assertEquals("no permission", req(t, a.store.shares.last().id, "f", ""","size":1,"to":"g""""))
            assertEquals("no permission", req(t, "0".repeat(16), "f"))
        }
        val (read, readDir) = levels.getValue(ShareLevel.READ)
        for (t in listOf("put", "mkdir", "rename", "delete")) {
            assertEquals("no permission", req(t, read, "f", ""","size":1,"to":"g""""))
        }
        val (add, addDir) = levels.getValue(ShareLevel.ADD)
        for (t in listOf("rename", "delete")) assertEquals("no permission", req(t, add, "f", ""","to":"g""""))
        assertEquals("no permission", req("put", add, "f", ""","size":1,"replace":true"""))
        assertEquals("ok", req("mkdir", add, "made"))
        assertEquals(listOf("f"), readDir.list()!!.toList())

        val (full, fullDir) = levels.getValue(ShareLevel.FULL)
        // This host has no cast: "play" finds nothing, and never leaves the share.
        assertEquals("no permission", req("play", "0".repeat(16), "f"))
        assertEquals("no name", req("play", full, "../f"))
        assertEquals("no missing", req("play", full, "f"))
        assertEquals("no name", req("get", full, "../f"))
        assertEquals("no name", req("get", full, ".ghostdesk-0123456789abcdef.part"))
        assertEquals("no name", req("rename", full, "f", ""","to":"../g""""))
        assertEquals("no name", req("rename", full, "f"))
        assertEquals("no storage", req("put", full, "n", ""","size":-1"""))
        assertEquals("no space", req("put", full, "n", ""","size":9007199254740992"""))
        assertEquals("file", req("get", full, "f"))
        assertEquals("end", raw.next())

        // One transfer at a time; more bytes than said end it; nothing half written stays.
        assertEquals("ready", req("put", full, "n", ""","size":2"""))
        val upload = r
        assertEquals("no busy", req("get", full, "f"))
        raw.channel!!.send(FOLDER_DATA, ByteArray(3))
        assertEquals("no storage", raw.next())
        assertTrue(parts(fullDir).isEmpty())
        assertTrue(upload > 0)

        // Too few bytes at "end".
        assertEquals("ready", req("put", full, "n", ""","size":2"""))
        assertEquals("no storage", raw.ask("""{"t":"end","r":$r}"""))

        assertEquals("ready", req("put", full, "n", ""","size":2"""))
        cancel()
        until("cancelled") { parts(fullDir).isEmpty() }

        // Idle.
        assertEquals("ready", req("put", full, "n", ""","size":2"""))
        assertEquals("no storage", raw.next())
        assertTrue(parts(fullDir).isEmpty())

        // Taken away while it runs.
        assertEquals("ready", req("put", full, "n", ""","size":2"""))
        assertNull(a.host.edit(full, level = ShareLevel.READ))
        assertEquals("no permission", raw.next())
        assertNull(a.host.edit(full, level = ShareLevel.FULL))

        // The channel goes: so does the part.
        assertEquals("ready", req("put", add, "n", ""","size":2"""))
        // Android withdraws the folder.
        synchronized(a.trees) { a.trees.getValue(fullDir.path).gone = true }
        assertEquals("no missing", req("list", full, ""))
        a.host.refresh()
        assertFalse(a.host.shares.value.single { it.share.id == full }.available)
        raw.channel!!.close()
        until("removed") { parts(addDir).isEmpty() }
        assertFalse(File(addDir, "n").exists())

        // A friendship that ended.
        val again = Raw(a).also { it.open() }
        a.friend = false
        until("closed") { again.channel?.open?.value == false }
    }

    private companion object {
        const val KNOWN = "11111111111111111111111111111111"
        const val OTHER = "22222222222222222222222222222222"
    }
}
