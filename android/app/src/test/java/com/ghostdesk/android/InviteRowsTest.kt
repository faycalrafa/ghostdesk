package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.ui.walkie.InviteState
import com.ghostdesk.android.ui.walkie.initials
import com.ghostdesk.android.ui.walkie.inviteRows
import com.ghostdesk.android.walkie.WalkieMember
import java.net.InetAddress
import org.junit.Assert.assertEquals
import org.junit.Test

/** Who can be invited to the walkie-talkie channel, in which order. */
class InviteRowsTest {
    private fun device(id: String, name: String) = NearbyDevice(id, name, "phone", InetAddress.getLoopbackAddress(), 7445)
    private fun paired(id: String, name: String) = NearbyPaired(id, name, "phone", 0, "faycal")
    private fun friend(id: String, name: String) = NearbyFriend(id, name, "Karim", "laptop", 0, false)
    private val me = WalkieMember(1, "Pixel 5", true)

    private fun rows(members: List<WalkieMember> = listOf(me), asked: Set<String> = emptySet()) = inviteRows(
        listOf(device("self", "Pixel 5"), device("a", "zebra"), device("b", "Alpha"), device("c", "A tablet with a long name"), device("s", "Stranger")),
        listOf(paired("a", "zebra"), paired("b", "Alpha"), paired("c", "A tablet with a long name"), paired("d", "Old phone")),
        listOf(friend("f", "Karim's laptop"), friend("a", "zebra")), members, asked
    )

    @Test
    fun thoseThatCanComeStandFirstAndThenByName() = assertEquals(
        listOf("A tablet with a long name", "Alpha", "zebra", "Karim's laptop", "Old phone"), rows().map { it.name }
    )

    @Test
    fun aFriendAndADeviceThatAreAwayAreListed() =
        assertEquals(listOf("f", "d"), rows().filter { it.state == InviteState.OFFLINE }.map { it.id })

    @Test
    fun neitherThisPhoneNorAStrangerIsListed() =
        assertEquals(setOf("a", "b", "c", "d", "f"), rows().map { it.id }.toSet())

    @Test
    fun theInvitedAndTheMembersComeAfterThoseThatCan() {
        // A callsign has at most 16 characters.
        val found = rows(listOf(me, WalkieMember(2, "A tablet with a ", false)), setOf("b"))
        assertEquals(
            listOf("a" to InviteState.CAN, "b" to InviteState.ASKED, "c" to InviteState.INSIDE, "f" to InviteState.OFFLINE, "d" to InviteState.OFFLINE),
            found.map { it.id to it.state }
        )
    }

    @Test
    fun aMemberWithAnotherCallsignCanStillBeInvited() =
        assertEquals(InviteState.CAN, rows(listOf(me, WalkieMember(2, "Eagle", false))).first { it.id == "b" }.state)

    @Test
    fun initialsAreAtMostTwoLetters() {
        assertEquals(listOf("P5", "KL", "A", "?", "?"), listOf("pixel 5", "Karim's laptop old", "a", "", "-").map(::initials))
    }
}
