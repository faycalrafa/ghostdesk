package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NEARBY_FRIENDS_MAX
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyFriendService
import com.ghostdesk.android.nearby.NearbyFriends
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyPairAsk
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyPairer
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyTrust
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.askHello
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.nearbyFriendArgs
import com.ghostdesk.android.nearby.reach
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.writeFrame
import com.ghostdesk.android.ui.hub.HUB_FRIENDS
import com.ghostdesk.android.ui.hub.hubGroups
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.file.Files
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_nearby_friends.c. */
class NearbyFriendsTest {
    private val here = InetAddress.getByName("127.0.0.1")

    private fun now() = System.nanoTime() / 1_000_000
    private val folder = Files.createTempDirectory("nearby-friends").toFile()

    /** A service that lets everybody in, to see what a friendship takes back. */
    private class Open : NearbyServiceHandler {
        override val name = "test"
        val opened = LinkedBlockingQueue<NearbyServiceAsk>()
        val closed = LinkedBlockingQueue<String>()
        override fun judge(ask: NearbyServiceAsk): NearbyVerdict = NearbyVerdict.LetIn()
        override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) { opened.add(ask) }
        override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = Unit
        override fun onClose(channel: NearbyChannel, reason: String) { closed.add(reason) }
    }

    private inner class Peer(val name: String) {
        val identity = testIdentity()
        val listener = ServerSocket(0, 50, here)
        val trust = NearbyTrust(File(folder, name))
        val friends = NearbyFriends(File(folder, name))
        val test = Open()

        @Volatile
        var who = NearbyWho.EVERYONE

        private val pairer = NearbyPairer(
            { identity }, trust, { who }, { name }, { device, ticket -> reach(device, { null }, identity, ticket, ::now, NearbyWaits()) }, ::now
        ) {}
        val services: NearbyServices = NearbyServices(
            { name }, { "" }, { device, _, _ -> nearbyConnect(here, device.port, device.id, identity) }, trust::find,
            trust::removed, { pairer.admits(it) || who == NearbyWho.PAIRED && friends.find(it) != null }, { true },
            friend = { friends.find(it) != null }
        )
        val device = NearbyDevice(identity.id, name, "phone", here, listener.localPort)

        init {
            services.register(NearbyFriendService(friends, { trust.find(it) != null }, trust::removed, services::dropDevice))
            services.register(test)
            background {
                while (true) {
                    val socket = listener.accept()
                    background {
                        val visit = NearbyGuard().enter(socket.inetAddress)!!
                        receiveFiles(
                            socket, visit, identity, { true }, MemoryStore(), Recorder(), name = { name }, pairing = pairer,
                            services = services
                        )
                    }
                }
            }
        }

        fun close() {
            services.closeAll()
            listener.close()
        }
    }

    private val a = Peer("a")
    private val b = Peer("b")

    @After
    fun close() {
        a.close()
        b.close()
        folder.deleteRecursively()
    }

    private fun soon(what: () -> Boolean) {
        val end = System.nanoTime() + 20_000_000_000
        while (!what() && System.nanoTime() < end) Thread.sleep(10)
        assertTrue(what())
    }

    private fun <T> LinkedBlockingQueue<T>.next(): T = checkNotNull(poll(20, TimeUnit.SECONDS)) { "nothing came" }

    private fun prompt(): NearbyPrompt {
        soon { b.services.prompts.value.isNotEmpty() }
        return b.services.prompts.value.single()
    }

    private fun ask(op: String = "ask", service: String = "friend"): LinkedBlockingQueue<String> {
        val results = LinkedBlockingQueue<String>()
        assertNull(a.services.open(b.device, service, nearbyFriendArgs(op)) { channel, why -> results.add(if (channel == null) why else "") })
        return results
    }

    private fun friend(id: String, name: String = "Friend") = NearbyFriend(id, name, "", "phone", 7, false)

    private fun befriend() {
        val result = ask()
        assertTrue(b.services.answer(prompt().id, true))
        assertEquals("", result.next())
        soon { a.friends.find(b.identity.id) != null && b.friends.find(a.identity.id) != null }
    }

    @Test
    fun asksOnceAndEndsOnBothSides() {
        val refused = ask()
        val first = prompt()
        assertEquals(NearbyRelation.STRANGER, first.peer.relation)
        assertTrue(b.services.answer(first.id, false))
        assertEquals("declined", refused.next())
        assertNull(b.friends.find(a.identity.id))

        befriend()
        assertEquals("", ask().next()) // known: no second question
        assertTrue(b.services.prompts.value.isEmpty())
        assertEquals("a", NearbyFriends(File(folder, "b")).find(a.identity.id)?.name)

        assertEquals("", ask(service = "test").next())
        assertEquals(NearbyRelation.FRIEND, b.test.opened.next().relation)
        assertEquals("", ask("end").next())
        soon { b.friends.find(a.identity.id) == null }
        assertEquals("unpaired", b.test.closed.next())
    }

    @Test
    fun aRemovedFriendshipEndsItsChannels() {
        befriend()
        assertEquals("", ask(service = "test").next())
        b.test.opened.next()
        assertTrue(b.friends.remove(a.identity.id))
        assertEquals("unpaired", b.test.closed.next())
    }

    @Test
    fun aStrangerHasOneQuestionWaiting() {
        ask()
        val first = prompt()
        assertEquals("busy", ask().next())
        assertTrue(b.services.answer(first.id, false))
    }

    @Test
    fun removedDevicesAndAFullListAreTurnedAway() {
        assertTrue(b.trust.block(a.identity.id))
        assertEquals("unpaired", ask().next())
        assertTrue(b.trust.allow(a.identity.id))
        for (i in 0 until NEARBY_FRIENDS_MAX) assertTrue(b.friends.add(friend(i.toString(16).padStart(32, '0'))))
        assertEquals("full", ask().next())
        assertTrue(b.services.prompts.value.isEmpty())
    }

    @Test
    fun aFriendMayAskButNotTryPasskeys() {
        befriend()
        b.who = NearbyWho.PAIRED
        assertEquals("b", askHello("127.0.0.1", b.listener.localPort, a.identity, NearbyHello("a", "phone", 1)) { _, _ -> true }.name)
        val link = nearbyConnect(here, b.listener.localPort, b.identity.id, a.identity)
        try {
            writeFrame(link.output, NearbyPairAsk("a", "phone", ByteArray(384) { 1 }, "karim").encode())
            assertEquals("hidden", NearbyReply.parse(readFrame(link.input)).reason)
        } finally {
            link.abort()
        }
        assertEquals("", ask(service = "test").next())
        b.who = NearbyWho.NOBODY
        assertEquals("hidden", ask(service = "test").next())
    }

    @Test
    fun theStoreKeepsWhatItShould() {
        val dir = File(folder, "store")
        val store = NearbyFriends(dir)
        val id = "1".repeat(32)
        assertTrue(store.add(friend(id)))
        assertTrue(store.setRemote(id, true))
        for (i in 1 until NEARBY_FRIENDS_MAX) assertTrue(store.add(friend(i.toString(16).padStart(32, '0'))))
        assertFalse("the 65th", store.add(friend("f".repeat(32))))
        assertTrue("known, even when full", store.add(friend(id, "Renamed").copy(since = 9)))
        assertEquals(friend(id, "Renamed").copy(remote = true), NearbyFriends(dir).find(id))
        store.prune { it == id }
        assertNull(NearbyFriends(dir).find(id))
        File(dir, "friends.json").writeText("""{"v":1,"friends":[{"id":"no"}]}""")
        assertTrue(NearbyFriends(dir).list.value.isEmpty())
        assertTrue(File(dir, "friends.json.damaged").exists())
    }

    @Test
    fun friendsHaveTheirOwnGroupAndNeverPassAsOwn() {
        val id = "1".repeat(32)
        val away = hubGroups(emptyList(), emptyList(), emptyList(), "karim", listOf(friend(id).copy(user = "karim"))).single()
        assertEquals(HUB_FRIENDS, away.title)
        val item = away.items.single()
        assertTrue(item.friend && !item.own && item.device == null)
        val paired = hubGroups(emptyList(), emptyList(), listOf(NearbyPaired(id, "Mine", "phone", 0)), null, listOf(friend(id)))
        assertTrue(paired.single().items.single().run { own && !friend })
    }
}
