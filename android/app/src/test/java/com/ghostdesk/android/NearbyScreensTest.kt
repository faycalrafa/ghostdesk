package com.ghostdesk.android

import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.ui.hub.shownTransfers
import com.ghostdesk.android.ui.hub.unsavedDevices
import com.ghostdesk.android.ui.nearby.transferTitle
import java.net.InetAddress
import org.junit.Assert.assertEquals
import org.junit.Test

class NearbyScreensTest {
    private fun device(address: String) = NearbyDevice("0123456789abcdef".repeat(2), "PC", "desktop", InetAddress.getByName(address), 7445)
    private fun saved(url: String) = SavedMachine("m", "PC", url)

    @Test
    fun aSavedComputerIsListedOnce() {
        val devices = listOf(device("192.168.1.20"), device("fd00::20"), device("192.168.1.21"))
        assertEquals(devices, unsavedDevices(devices, emptyList()))
        assertEquals(devices.drop(1), unsavedDevices(devices, listOf(saved("http://192.168.1.20:7442"))))
        assertEquals(
            devices.drop(2), unsavedDevices(devices, listOf(saved("https://192.168.1.20"), saved("http://[fd00:0::20]:7442")))
        )
        assertEquals(devices, unsavedDevices(devices, listOf(saved("https://pc.example.ts.net"), saved("not a url"), saved("http://192.168.1.2"))))
    }

    @Test
    fun whichTransfersAreShown() {
        fun transfer(id: String, incoming: Boolean, state: NearbyState?, reason: String = "") =
            NearbyTransfer(id, incoming, "0123456789abcdef".repeat(2), "PC", state = state, reason = reason)
        val all = listOf(
            transfer("request", true, null), transfer("sending", false, null), transfer("a", false, NearbyState.DONE),
            transfer("own refusal", true, NearbyState.REFUSED, "declined"), transfer("b", false, NearbyState.REFUSED, "declined"),
            transfer("c", true, NearbyState.FAILED, "connection"), transfer("d", true, NearbyState.DONE),
            transfer("active", true, NearbyState.ACTIVE)
        )
        assertEquals(listOf("sending", "a", "b", "c", "active"), shownTransfers(all).map { it.id })
    }

    @Test
    fun titles() {
        val sending = NearbyTransfer("1", false, "", "Li\u202Ena")
        assertEquals("Sending files to Lina", transferTitle(sending))
        val one = sending.copy(files = listOf(NearbyFile("a", 1)), state = NearbyState.DONE)
        assertEquals("Sent 1 file to Lina", transferTitle(one))
        assertEquals("Received 1 file from Lina", transferTitle(one.copy(incoming = true)))
        assertEquals("Files were not sent to Lina", transferTitle(one.copy(state = NearbyState.REFUSED)))
    }
}
