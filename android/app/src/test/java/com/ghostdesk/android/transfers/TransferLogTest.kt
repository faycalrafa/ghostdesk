package com.ghostdesk.android.transfers

import com.ghostdesk.android.folders.FolderMove
import com.ghostdesk.android.folders.FolderTransfer
import com.ghostdesk.android.folders.FolderView
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.ui.transfers.TransferAct
import com.ghostdesk.android.ui.transfers.timeLeft
import com.ghostdesk.android.ui.transfers.transferActs
import com.ghostdesk.android.ui.transfers.transferLine
import java.nio.file.Files
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class TransferLogTest {
    private val folder = Files.createTempDirectory("tlog").toFile()
    private var now = 1_000L
    private fun open() = TransferLog(folder.resolve("transfers.json")) { now }
    private fun entry(id: String, state: String, kind: String = "send", out: Boolean = true, at: Long = now) =
        TransferEntry(id, kind, out, "p1", "$id.bin", state = state, at = at, size = 100)

    @Test
    fun ordersActiveBeforeFinishedAndKeeps200() {
        val log = open()
        log.put(entry("done1", "done"))
        log.put(entry("run1", "running", "chat", at = 50))
        log.put(entry("pause1", "paused", at = 60))
        assertEquals(listOf("run1", "pause1", "done1"), log.entries.value.map { it.id })
        for (i in 1..220) log.put(entry("d$i", "done"))
        assertEquals(TRANSFER_LOG_MAX, log.entries.value.size)
        log.remove("run1") // it runs, so it stays
        log.clearFinished()
        assertEquals(listOf("run1", "pause1"), log.entries.value.map { it.id })
    }

    @Test
    fun anEntryKeepsItsBeginAndPlaceAndEndsOnce() {
        val log = open()
        log.put(entry("a", "running", at = 1_000).copy(ref = "r"))
        now = 5_000
        log.put(entry("a", "done", at = 5_000).copy(where = "content://x"))
        now = 9_000
        log.put(entry("a", "done", at = 9_000))
        val a = log.entries.value.single()
        assertEquals(listOf<Any>(1_000L, 5_000L, "content://x", "r"), listOf(a.at, a.end, a.where, a.ref))
    }

    @Test
    fun afterARestartNothingClaimsToRun() {
        open().apply {
            put(entry("send", "running"))
            put(entry("sent:1", "running", "chat"))
            put(entry("chat:1", "paused", "chat", out = false))
            put(entry("ok", "done"))
        }
        assertEquals(
            mapOf("send" to "failed", "sent:1" to "waiting", "chat:1" to "failed", "ok" to "done"),
            open().entries.value.associate { it.id to it.state }
        ) // what still goes on is put again right after this
    }

    @Test
    fun whatBecomesAnEntry() {
        val t = NearbyTransfer("1", true, "p", "Pixel", listOf(NearbyFile("a", 10)))
        assertNull(entryOf(t)) // a request that waits for its answer
        assertNull(entryOf(t.copy(state = NearbyState.REFUSED, reason = "declined")))
        assertNull(entryOf(t.copy(incoming = false, files = emptyList())))
        assertEquals("waiting" to "", entryOf(t.copy(state = NearbyState.PAUSED))!!.let { it.state to it.by })
        assertEquals("paused" to "them", entryOf(t.copy(state = NearbyState.PAUSED, reason = "them"))!!.let { it.state to it.by })
        assertEquals("failed" to "space", entryOf(t.copy(state = NearbyState.FAILED, reason = "space"))!!.let { it.state to it.why })
    }

    @Test
    fun aRunOfUploadsIsOneEntryAndATryAgainTakesItsPlace() {
        val log = open()
        val follow = FolderEntries(log) { now }
        fun see(t: FolderTransfer) = follow.follow(FolderView(device = "d", transfer = t))
        see(FolderTransfer(true, "one", 1, 10, left = 2))
        see(FolderTransfer(true, "two", 1, 10, left = 1))
        see(FolderTransfer(true, "three", 10, 10, state = FolderMove.DONE))
        see(FolderTransfer(true, "three", 10, 10, state = FolderMove.DONE))
        assertEquals(3 to "done", log.entries.value.single().let { it.count to it.state })
        now++
        see(FolderTransfer(false, "get", 1, 10, ref = "s\np"))
        see(FolderTransfer(false, "get", 1, 10, state = FolderMove.FAILED, ref = "s\np"))
        val failed = log.entries.value.first { it.name == "get" }
        assertTrue(TransferAct.AGAIN in transferActs(failed))
        follow.again = failed.id
        see(FolderTransfer(false, "get", 0, 10, ref = "s\np"))
        assertEquals(2, log.entries.value.size)
        assertEquals("running", log.entries.value.first { it.id == failed.id }.state)
    }

    @Test
    fun buttonsAndWords() {
        fun acts(e: TransferEntry) = transferActs(e).joinToString(" ")
        assertEquals("PAUSE CANCEL", acts(entry("a", "running")))
        assertEquals("RESUME CANCEL", acts(entry("a", "paused").copy(by = "me")))
        assertEquals("CANCEL", acts(entry("a", "paused").copy(by = "them")))
        assertEquals("CANCEL", acts(entry("a", "running", "folder")))
        assertEquals("PAUSE", acts(entry("a", "running", "chat"))) // the other device fetches it
        assertEquals("AGAIN REMOVE", acts(entry("a", "failed", "chat", out = false)))
        assertEquals("REMOVE", acts(entry("a", "failed", out = false)))
        assertEquals("REMOVE", acts(entry("a", "done")))
        val running = entry("a", "running", at = 0).copy(done = 10_000_000, size = 130_000_000, speed = 1_000_000)
        assertEquals("Sending to Pixel · 10 MB of 130 MB · 1 MB/s · 2 min left", transferLine(running, "Pixel", 5_000).replace(".0 MB", " MB"))
        assertFalse("left" in transferLine(running, "Pixel", 2_000))
        assertEquals("The file changed. Send it again.", transferLine(entry("a", "failed").copy(why = "changed"), "Pixel"))
        assertEquals(listOf("1 s", "59 s", "2 min", "2 h"), listOf(0L, 59L, 61L, 3601L).map(::timeLeft))
    }
}
