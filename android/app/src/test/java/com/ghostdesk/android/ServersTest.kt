package com.ghostdesk.android

import com.ghostdesk.android.master.MasterTurn
import com.ghostdesk.android.master.RelayLimit
import com.ghostdesk.android.master.ServerState
import com.ghostdesk.android.master.buildInviteCmd
import com.ghostdesk.android.master.buildServerInviteLink
import com.ghostdesk.android.master.formatServerBytes
import com.ghostdesk.android.master.isOwnedServer
import com.ghostdesk.android.master.isServerLink
import com.ghostdesk.android.master.parseServerInvite
import com.ghostdesk.android.master.parseServerLink
import com.ghostdesk.android.master.parseServerPeople
import com.ghostdesk.android.master.serverHostOf
import com.ghostdesk.android.master.serverLimitDate
import com.ghostdesk.android.master.serverRowTitle
import com.ghostdesk.android.master.serverStateLabel
import com.ghostdesk.android.master.serverStateOf
import com.ghostdesk.android.reach.relayLimitNotice
import com.ghostdesk.android.ui.settings.SERVER_ADD_BODY
import com.ghostdesk.android.ui.settings.SERVER_SEES_PARAGRAPHS
import com.ghostdesk.android.ui.settings.SettingsPage
import com.ghostdesk.android.ui.settings.serversSummary
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ServersTest {
    @Test
    fun statesAndLabelsMatchContract() {
        val up = ServerState("home-1", "wss://relay.example.com/ws", "https://relay.example.com", "eu", state = "up")
        val priv = up.copy(state = "private")
        val off = up.copy(state = "off")
        val till = 1798761600L // 2027-01-01T00:00:00Z
        val month = up.copy(state = "month", limitTill = till)
        val friend = up.copy(by = "a".repeat(32))

        assertEquals("home-1 · eu", serverRowTitle(up))
        assertEquals("Connected", serverStateLabel(up))
        assertEquals("Private", serverStateLabel(priv))
        assertEquals("Not reachable", serverStateLabel(off))
        assertEquals("Month used up until 1 Jan 2027", serverStateLabel(month))
        assertEquals("Month used up", serverStateLabel(month.copy(limitTill = 0L)))
        assertEquals("1 Jan 2027", serverLimitDate(till))
        assertTrue(isOwnedServer(up))
        assertFalse(isOwnedServer(friend))
        assertEquals("No server yet", serversSummary(emptyList()))
        assertEquals("1 server · Connected", serversSummary(listOf(up)))
        assertEquals("1 of 2 connected", serversSummary(listOf(up, priv)))
        assertEquals("Servers", SettingsPage.SERVERS.title)
    }

    @Test
    fun serverStateOfAndReactiveLimit() {
        val turn = MasterTurn()
        val msg = Json.parseToJsonElement("""{"type":"limit","what":"month","till":2000000000}""").jsonObject
        assertTrue(turn.handleMessage("limit", msg, 1000L))
        assertEquals(RelayLimit("month", 2000000000L), turn.limitState.value)

        assertEquals("private", serverStateOf(priv = true, limitTill = 2000000000L, up = true, nowS = 1000L))
        assertEquals("month", serverStateOf(priv = false, limitTill = 2000000000L, up = true, nowS = 1000L))
        assertEquals("month", serverStateOf(priv = false, limitTill = 0L, up = true, nowS = 1000L))
        assertEquals("up", serverStateOf(priv = false, limitTill = 500L, up = true, nowS = 1000L))
        assertEquals("off", serverStateOf(priv = false, limitTill = -1L, up = false, nowS = 1000L))

        turn.clear()
        assertEquals(RelayLimit(), turn.limitState.value)
    }

    @Test
    fun linksHostFormattingAndInviteParsing() {
        val link = buildServerInviteLink("wss://relay.example.com/ws", "ABCDEF234567")
        assertTrue(isServerLink(link))
        assertFalse(isServerLink("lightsout://add?v=1"))
        val parsed = parseServerLink(link, allowPrivate = false)
        assertNotNull(parsed)
        assertEquals("relay.example.com", serverHostOf(parsed!!.signalUrl))
        assertEquals("relay.example.com:8443", serverHostOf("wss://relay.example.com:8443/ws"))
        assertEquals("ABCDEF234567", parsed.code)

        assertEquals("0 B", formatServerBytes(0))
        assertEquals("1.5 KB", formatServerBytes(1536))
        assertEquals("2.0 MB", formatServerBytes(2L * 1024 * 1024))
        assertEquals("3.5 GB", formatServerBytes((3.5 * 1024 * 1024 * 1024).toLong()))

        assertEquals("""{"type":"invite","uses":3,"days":14}""", buildInviteCmd(3, 14))
        assertEquals("ABCD1234" to 1800000000L, parseServerInvite("""{"type":"invite","code":"ABCD1234","till":1800000000}"""))
        assertNull(parseServerInvite("""{"type":"invite"}"""))
    }

    @Test
    fun parsePeopleAndCopyRequirements() {
        val raw = """{
            "type":"people",
            "own":[{"device":"1111222233334444","bytes":1024,"seen":"2026-12-29"}],
            "friends":[{"device":"aaaabbbbccccdddd","bytes":2048,"seen":"2026-12-28"}],
            "guests":[],
            "invites":[{"code":"deadbeef","left":2,"till":1800000000}],
            "month":"2026-12",
            "bytes":3072,
            "limit":53687091200
        }"""
        val people = parseServerPeople(raw)
        assertNotNull(people)
        assertEquals(1, people!!.own.size)
        assertEquals("Friend", people.friends.first().group)
        assertEquals(1, people.invites.size)
        assertEquals("deadbeef", people.invites.first().code)
        assertEquals(3072L, people.bytes)
        assertEquals(53687091200L, people.limit)

        assertEquals(
            "This server will see your internet address and which of your devices and friends you connect to. It cannot read anything.",
            SERVER_ADD_BODY
        )
        assertEquals(4, SERVER_SEES_PARAGRAPHS.size)
        assertTrue(SERVER_SEES_PARAGRAPHS[0].startsWith("Your server can see"))
        assertTrue(SERVER_SEES_PARAGRAPHS[1].startsWith("It cannot see"))
        assertTrue(SERVER_SEES_PARAGRAPHS[2].startsWith("It keeps"))
        assertTrue(SERVER_SEES_PARAGRAPHS[3].startsWith("Its log has"))

        assertEquals(
            "Your server's traffic for this month is used up. Direct connections still work.",
            relayLimitNotice("month")
        )
        assertEquals(
            "Your server's traffic for this month is used up. Direct connections still work.",
            relayLimitNotice("server")
        )
        assertNull(relayLimitNotice("allocations"))
        assertNull(relayLimitNotice(""))
    }
}
