package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.ui.hub.HubActions
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.SheetAction
import com.ghostdesk.android.ui.hub.deviceRows
import com.ghostdesk.android.ui.hub.deviceTiles
import com.ghostdesk.android.ui.hub.showsPaste
import java.net.InetAddress
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** What the sheet of a device offers, and in which order. */
class DeviceSheetTest {
    private val act = {}
    private val known = HubActions(act, onSendFiles = act, onChat = act, onRemote = act, onFolders = act, onSound = act, onCast = act, onScreen = act)
    private fun List<SheetAction>.titles() = map { it.title }

    @Test
    fun anOwnComputer() {
        // One's own devices are nobody to write to.
        val actions = known.copy(onChat = null, onPaste = act, onEdit = act, onRemove = act)
        assertEquals(
            listOf("View screen", "Control", "Remote", "Send files", "Folders", "Sound & camera", "Cast"), deviceTiles(actions, true).titles()
        )
        assertEquals(listOf("Paste to clipboard", "Edit", "Remove"), deviceRows(actions).titles())
        assertEquals(listOf("Remove"), deviceRows(actions).filter { it.danger }.titles())
    }

    @Test
    fun anOwnPhoneCannotBeControlledInTheViewer() {
        assertEquals(
            listOf("Remote", "Send files", "Folders", "Sound & camera", "Cast"), deviceTiles(known.copy(onChat = null, onScreen = null), false).titles()
        )
        assertEquals(emptyList<String>(), deviceRows(known).titles())
    }

    @Test
    fun aFriendCanBeLetGo() {
        val rows = deviceRows(known.copy(onEndFriend = act))
        assertEquals(listOf("End friendship"), rows.titles())
        assertEquals(true, rows.single().danger)
    }

    @Test
    fun aStranger() {
        val actions = HubActions(act, onSendFiles = act, onChat = act, onAddFriend = act)
        assertEquals(listOf("Chat", "Send files"), deviceTiles(actions, false).titles())
        assertEquals(listOf("Add friend"), deviceRows(actions).titles())
    }

    @Test
    fun whatTakesAwayComesLast() = assertEquals(
        listOf("Copy remote desktop URL", "Paste to clipboard", "Pair again", "Add friend", "Edit", "End friendship", "Remove"),
        deviceRows(
            HubActions(
                act, onPaste = act, onPairAgain = act, onEdit = act, onRemove = act,
                onAddFriend = act, onEndFriend = act, onCopyUrl = act
            )
        ).titles()
    )

    @Test
    fun copyRemoteDesktopUrlComesFirst() {
        val rows = deviceRows(known.copy(onCopyUrl = act, onPaste = act))
        assertEquals(listOf("Copy remote desktop URL", "Paste to clipboard"), rows.titles())
    }

    @Test
    fun thePasteIconIsForOwnDevicesInReachAndNotOnATv() {
        val phone = NearbyDevice("a", "Pixel", "phone", InetAddress.getByName("127.0.0.1"), 1)
        val own = HubItem("d:a", "Pixel", device = phone, own = true)
        assertTrue(showsPaste(own, tv = false))
        assertFalse(showsPaste(own, tv = true))
        assertFalse(showsPaste(own.copy(device = null), tv = false))
        assertFalse(showsPaste(own.copy(own = false), tv = false))
    }
}
