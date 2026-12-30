package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.sendFiles
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue

/** R27 against the C code: cut in the middle, and then from where the host stands. */
internal fun goesOn(host: NearbyDevice, phone: NearbyIdentity, big: ByteArray) {
    fun attempt(from: MutableList<Long>, stopAt: Long): NearbyResult {
        val ticket = NearbyTicket()
        val events = object : NearbyEvents {
            override fun onProgress(bytes: Long) {
                from += bytes
                if (bytes >= stopAt) ticket.cancel()
            }
        }
        return sendFiles(
            host, { null }, phone, "Zoé's phone", listOf(source("go on.bin", big)), ticket, events,
            tid = "00112233445566aa"
        )
    }
    assertEquals(NearbyState.CANCELLED, attempt(mutableListOf(), big.size / 2L).state)
    val steps = mutableListOf<Long>()
    var last = NearbyResult(NearbyState.CANCELLED)
    for (i in 0 until 50) { // the host may still be busy with the old connection
        last = attempt(steps.apply { clear() }, Long.MAX_VALUE)
        if (last.state != NearbyState.REFUSED) break
        assertEquals("busy", last.reason)
        Thread.sleep(200)
    }
    assertEquals(NearbyResult(NearbyState.DONE), last)
    assertTrue("began at ${steps.first()}", steps.first() > 1 shl 20)
}
