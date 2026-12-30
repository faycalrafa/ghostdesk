package com.ghostdesk.android

import com.ghostdesk.android.master.MasterEntry
import com.ghostdesk.android.master.ServerEntry
import com.ghostdesk.android.master.keepMasters
import com.ghostdesk.android.master.loadServers
import com.ghostdesk.android.master.lookupZonePlace
import com.ghostdesk.android.master.orderMasters
import com.ghostdesk.android.master.parseMasters
import com.ghostdesk.android.master.parseServerLink
import com.ghostdesk.android.master.readMastersCache
import com.ghostdesk.android.master.saveServers
import com.ghostdesk.android.master.serverId
import java.io.File
import java.nio.file.Files
import java.nio.file.attribute.PosixFilePermissions
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.int
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class MastersTest {
    private fun loadFixture(): String {
        val candidates = listOf(
            File("../../linux/tests/fixtures/masters-cases.json"),
            File("../linux/tests/fixtures/masters-cases.json"),
            File("linux/tests/fixtures/masters-cases.json")
        )
        return candidates.first { it.isFile }.readText()
    }

    @Test
    fun matchesAllLinuxMastersCases() {
        val root = Json.parseToJsonElement(loadFixture()).jsonObject

        // valid
        val validCase = root["valid"]!!.jsonObject
        val validOut = mutableListOf<MasterEntry>()
        assertEquals(validCase["expect_count"]!!.jsonPrimitive.int, parseMasters(validCase["input"]!!.jsonPrimitive.content, 1, validOut))
        assertEquals(validCase["expect_ids"]!!.jsonArray.map { it.jsonPrimitive.content }, validOut.map { it.id })
        assertEquals(validCase["expect_placed"]!!.jsonArray.map { it.jsonPrimitive.boolean }, validOut.map { it.placed })
        assertEquals(1, validOut[0].tier)

        // bad_entries
        val badCase = root["bad_entries"]!!.jsonObject
        val badOut = mutableListOf<MasterEntry>()
        assertEquals(badCase["expect_count"]!!.jsonPrimitive.int, parseMasters(badCase["input"]!!.jsonPrimitive.content, 1, badOut))
        assertTrue(badOut.isEmpty())

        // wrong_version & broken_json
        for (key in listOf("wrong_version", "broken_json")) {
            val c = root[key]!!.jsonObject
            assertEquals(0, parseMasters(c["input"]!!.jsonPrimitive.content, 1, mutableListOf()))
        }

        // cap_32
        val capCase = root["cap_32"]!!.jsonObject
        val capOut = mutableListOf<MasterEntry>()
        assertEquals(capCase["expect_count"]!!.jsonPrimitive.int, parseMasters(capCase["input"]!!.jsonPrimitive.content, 1, capOut))
        assertEquals(32, capOut.size)

        // too_big
        val tooBigLen = root["too_big_bytes"]!!.jsonPrimitive.int
        val tooBig = "{\"version\":1,\"masters\":[]}".padEnd(tooBigLen, ' ')
        assertEquals(0, parseMasters(tooBig, 1, mutableListOf()))

        // dedup_tiers
        val dedup = root["dedup_tiers"]!!.jsonObject
        val dedupOut = mutableListOf<MasterEntry>()
        assertEquals(1, parseMasters(dedup["tier1"]!!.jsonPrimitive.content, 1, dedupOut))
        assertEquals(1, parseMasters(dedup["tier2"]!!.jsonPrimitive.content, 2, dedupOut))
        assertEquals(dedup["expect_ids"]!!.jsonArray.map { it.jsonPrimitive.content }, dedupOut.map { it.id })
        assertEquals(dedup["expect_tiers"]!!.jsonArray.map { it.jsonPrimitive.int }, dedupOut.map { it.tier })

        // server_order
        val ord = root["server_order"]!!.jsonObject
        val servers = ord["servers"]!!.jsonArray.map { el ->
            val o = el.jsonObject
            ServerEntry(
                o["id"]!!.jsonPrimitive.content,
                o["signal_url"]!!.jsonPrimitive.content,
                o["api_url"]!!.jsonPrimitive.content,
                o["region"]!!.jsonPrimitive.content,
                o["by"]!!.jsonPrimitive.content,
                friends = o["friends"]!!.jsonPrimitive.boolean
            )
        }
        val ordered = orderMasters(servers, ord["tier1"]!!.jsonPrimitive.content, null)
        assertEquals(ord["expect_ids"]!!.jsonArray.map { it.jsonPrimitive.content }, ordered.map { it.id })
        assertEquals(ord["expect_tiers"]!!.jsonArray.map { it.jsonPrimitive.int }, ordered.map { it.tier })
    }

    @Test
    fun serverLinkParsingAndPrivateHostRefusal() {
        val good = parseServerLink("lightsout://server?v=1&u=wss%3A%2F%2Frelay.example.com%2Fws&c=SECRET123456")
        assertNotNull(good)
        assertEquals("relay-example-c-c5294ed03a553459", good!!.id) // as config.rs and gd_login.c make it
        assertEquals("wss://relay.example.com/ws", good.signalUrl)
        assertEquals("https://relay.example.com", good.apiUrl)
        assertEquals("SECRET123456", good.code)

        assertNull(parseServerLink("lightsout://server?v=2&u=wss%3A%2F%2Frelay.example.com"))
        assertNull(parseServerLink("lightsout://server?v=1&u=ws%3A%2F%2Frelay.example.com"))
        assertNull(parseServerLink("lightsout://server?v=1&u=wss%3A%2F%2F127.0.0.1%3A8443"))
        assertNull(parseServerLink("lightsout://server?v=1&u=wss%3A%2F%2F192.168.1.5"))
        assertNull(parseServerLink("lightsout://server?v=1&u=wss%3A%2F%2F10.0.0.2"))
        assertNull(parseServerLink("lightsout://server?v=1&u=wss%3A%2F%2Flocalhost"))
        assertNotNull(parseServerLink("lightsout://server?v=1&u=wss%3A%2F%2F127.0.0.1%3A8443", allowPrivate = true))
    }

    @Test
    fun keepAndServersPersistWith0600() {
        val dir = Files.createTempDirectory("lo-masters-test").toFile()
        try {
            val doc = """{"version":1,"masters":[{"id":"m1","signal_url":"wss://m1.example","api_url":"https://m1.example","region":"eu"}]}"""
            assertTrue(keepMasters(dir, doc))
            assertFalse(keepMasters(dir, "{bad"))
            assertFalse(keepMasters(dir, """{"version":2,"masters":[]}"""))
            assertEquals(doc, readMastersCache(dir))
            val perms = Files.getPosixFilePermissions(File(dir, "relay-masters.json").toPath())
            assertEquals("rw-------", PosixFilePermissions.toString(perms))

            val srv = listOf(ServerEntry(serverId("wss://own.example"), "wss://own.example", "https://own.example", "own", "", "code1", true))
            assertTrue(saveServers(dir, srv))
            val loaded = loadServers(dir)
            assertEquals(srv, loaded)
            val sPerms = Files.getPosixFilePermissions(File(dir, "servers.json").toPath())
            assertEquals("rw-------", PosixFilePermissions.toString(sPerms))
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun zoneTableAssetMatchesCoordinates() {
        val table = listOf(File("src/main/assets/zones.txt"), File("android/app/src/main/assets/zones.txt"))
            .first { it.isFile }.readText()
        assertTrue(table.toByteArray().size in 4000..10000)
        assertEquals(49 to 2, lookupZonePlace(table, "Europe/Paris"))
        assertEquals(41 to -74, lookupZonePlace(table, "America/New_York"))
        assertNull(lookupZonePlace(table, "No/SuchZone"))
    }
}
