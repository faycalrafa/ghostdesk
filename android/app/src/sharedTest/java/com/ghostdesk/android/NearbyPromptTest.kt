package com.ghostdesk.android

import com.ghostdesk.android.data.isOthersContent
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbySource
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.nearbyNameLines
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbyQuoted
import com.ghostdesk.android.nearby.nearbyRequestTitle
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendFiles
import java.io.InputStream
import java.net.InetAddress
import java.net.ServerSocket
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** What people see before they accept or send. Runs on this computer and on a phone. */
class NearbyPromptTest {
    /** The same cases as in test_nearby_notify.c. */
    @Test
    fun codesInNamesAreHidden() {
        for ((name, shown) in mapOf(
            "Code 3F2A-91BC-44D0-E857 · Mum" to "Code … · Mum", "code3f2a-91bc-44d0-e857b" to "co…", "3F2A 91BC" to "…",
            "a 3F2A – 91BC—44D0\u22123F2A.txt" to "a ….txt", "3F2A\u200B-\u20609\u200D1BC" to "…", "３Ｆ２Ａ－９１ＢＣ x" to "… x",
            "\uD835\uDFF9\uD835\uDE71\uD835\uDFF8\uD835\uDE70-91ВС" to "…", "3\u0301F2A\u0301-91BC" to "…",
            "3F2A91BC44D0 x" to "… x", "3F2A91BC 44D0E857" to "…", "Code AB CD 12 34 56 78 9A BC" to "Code …",
            "3F-2A-91-BC-44-D0-E8-57" to "…", "x 3F2A-91BC y 44D0-E857 z" to "x … y … z",
            "Code 3F2A.91BC.44D0.E857 · Mum" to "Code … · Mum", "3F2A_91BC_44D0_E857" to "…", "3F2A · 91BC · 44D0 · E857" to "…",
            "3F2A:91BC/44D0|E857 x" to "… x", "1234-5678-9012-3456" to "…"
        )) assertEquals(name, shown, nearbyPlain(name))
        for (kept in listOf(
            "Mum's PC 2024", "3F2A-91B", "3F2A91BC44D", "2024-12-31", "Screenshot_20241231-235959.png", "3F2A-", "PC 2024 - Mum",
            "Ｍum２０２４", "Living room 1080 TV", "DSC_1234.jpg", "Face Cafe", "PXL_20241231_235959123.jpg", "20241231-235959123.jpg",
            "123456789012345.jpg", "2024-1231", "v3F2A.91BC"
        )) assertEquals(kept, nearbyPlain(kept))
    }

    @Test
    fun moreHiddenCharacters() {
        assertEquals(
            "abcdefg",
            nearbyPlain("a\uFE0Fb\uFE00c\u17B4\u17B5d\uFFF0\uFFF8e\uD82F\uDCA0\uD82F\uDCA3f\uDB40\uDD00\uDB43\uDFFFg")
        )
        assertEquals("a\u0301\u0302b\u0301c", nearbyPlain("a\u0301\u0302\u0303\u0304b\u0301c"))
        assertEquals("a\u0301\u0302", nearbyPlain("a\u0301\u200B\u0302\u200B\u0303\u20DD\u0489"))
        assertEquals("สวัสดี กิ่ง", nearbyPlain("สวัสดี กิ่ง"))
    }

    @Test
    fun aRequestStartsWithWhatNobodyChose() {
        assertEquals("A nearby device wants to send 1 file", nearbyRequestTitle(1))
        assertEquals("A nearby device wants to send 3 files", nearbyRequestTitle(3))
        assertEquals("\"Bob\"", nearbyQuoted("B\u202Eob"))
        assertEquals("a name cannot end its quotes", "\"Mum' · trusted '\"", nearbyQuoted("Mum\" · trusted \u201D"))
    }

    @Test
    fun sharedFileNames() {
        assertEquals(listOf("a", "b", "c"), nearbyNameLines(listOf("a", "b", "c"), 3))
        assertEquals(listOf("a", "b", "c", "and 2 more"), nearbyNameLines(listOf("a", "b", "c"), 5))
        assertEquals(listOf("invoice ….pdf"), nearbyNameLines(listOf("in\u202Evoice 3F2A-91BC.pdf"), 1))
    }

    @Test
    fun onlyOtherAppsContentIsShared() {
        val own = "com.ghostdesk.android"
        for (good in listOf("com.android.providers.media.documents", "media", "0@media", "10@com.example.files")) {
            assertTrue(good, isOthersContent("content", good, own))
        }
        for (bad in listOf("$own.fileprovider", "0@$own.fileprovider", "x@y@$own.fileprovider", own, "", null)) {
            assertFalse("$bad", isOthersContent("content", bad, own))
        }
        for (scheme in listOf("file", "Content", "android.resource", "http", "", null)) assertFalse("$scheme", isOthersContent(scheme, "media", own))
    }

    /** 64 KiB at once would take longer than the idle limit on a link that is slow but alive. */
    @Test
    fun filesAreSentInSmallPieces() {
        val here = InetAddress.getByName("127.0.0.1")
        val (phone, desktop) = testIdentity() to testIdentity()
        var largest = 0
        ServerSocket(0, 5, here).use { listener ->
            background {
                val socket = listener.accept()
                receiveFiles(socket, NearbyGuard().enter(socket.inetAddress)!!, desktop, { true }, MemoryStore(), Recorder { it.answer(true) })
            }
            val source = NearbySource("a", 200_000) {
                object : InputStream() {
                    override fun read() = 0
                    override fun read(b: ByteArray, off: Int, len: Int) = len.also { largest = maxOf(largest, it) }
                }
            }
            val sent = sendFiles(here, listener.localPort, desktop.id, phone, "a", listOf(source), NearbyTicket(), Recorder())
            assertEquals(NearbyResult(NearbyState.DONE), sent)
        }
        assertEquals(16 * 1024, largest)
    }
}
