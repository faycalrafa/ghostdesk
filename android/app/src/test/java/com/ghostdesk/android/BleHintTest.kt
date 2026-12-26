package com.ghostdesk.android

import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.BLE_AD_LEN
import com.ghostdesk.android.nearby.BLE_AD_VERSION
import com.ghostdesk.android.nearby.BLE_FLAG_DESKTOP
import com.ghostdesk.android.nearby.BLE_FLAG_HOST
import com.ghostdesk.android.nearby.BLE_FLAG_STRANGERS
import com.ghostdesk.android.nearby.BLE_SERVICE_UUID_STRING
import com.ghostdesk.android.nearby.BleAd
import com.ghostdesk.android.nearby.BlePeer
import com.ghostdesk.android.nearby.NearbyNeeds
import com.ghostdesk.android.nearby.bleHintAt
import com.ghostdesk.android.nearby.bleHintKey
import com.ghostdesk.android.nearby.bleHintMatches
import com.ghostdesk.android.nearby.bleShouldConnect
import java.io.File
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.int
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.long
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class BleHintTest {
    private fun loadFixtureText(): String {
        val stream = javaClass.classLoader?.getResourceAsStream("ble-hints.json")
        if (stream != null) return stream.use { it.readBytes().toString(Charsets.UTF_8) }
        val candidates = listOf(
            File("tests/fixtures/ble-hints.json"),
            File("../tests/fixtures/ble-hints.json"),
            File("../../tests/fixtures/ble-hints.json")
        )
        val file = candidates.firstOrNull(File::isFile)
            ?: error("Missing shared fixture tests/fixtures/ble-hints.json (user.dir=${System.getProperty("user.dir")})")
        return file.readText(Charsets.UTF_8)
    }

    private fun hexToBytes(hex: String): ByteArray {
        require(hex.length % 2 == 0) { "Odd hex length: $hex" }
        return ByteArray(hex.length / 2) { i -> hex.substring(i * 2, i * 2 + 2).toInt(16).toByte() }
    }

    private fun bytesToHex(bytes: ByteArray): String = bytes.joinToString("") { "%02x".format(it) }

    @Test
    fun matchesSharedFixtureHintsAndAdsByteForByte() {
        val root = Json.parseToJsonElement(loadFixtureText()).jsonObject
        assertEquals(BLE_SERVICE_UUID_STRING, root.getValue("service_uuid").jsonPrimitive.content)
        assertEquals(BLE_AD_VERSION, root.getValue("version").jsonPrimitive.int)

        val hints = root.getValue("hints").jsonArray
        assertTrue(hints.isNotEmpty())
        for (item in hints) {
            val obj = item.jsonObject
            val name = obj.getValue("name").jsonPrimitive.content
            val secret = obj.getValue("secret").jsonPrimitive.content
            val unixSec = obj.getValue("unix_sec").jsonPrimitive.long
            val expectedKey = hexToBytes(obj.getValue("key").jsonPrimitive.content)
            val expectedHint = hexToBytes(obj.getValue("hint").jsonPrimitive.content)

            val actualKey = bleHintKey(secret)
            assertArrayEquals("key mismatch for $name", expectedKey, actualKey)
            val actualHint = bleHintAt(actualKey, unixSec)
            assertEquals("hint mismatch for $name", bytesToHex(expectedHint), bytesToHex(actualHint))
            assertTrue("hint should match own window for $name", bleHintMatches(actualKey, unixSec, expectedHint))
        }

        val ads = root.getValue("ads").jsonArray
        assertTrue(ads.isNotEmpty())
        for (item in ads) {
            val obj = item.jsonObject
            val name = obj.getValue("name").jsonPrimitive.content
            val valid = obj.getValue("valid").jsonPrimitive.boolean
            val raw = hexToBytes(obj.getValue("bytes").jsonPrimitive.content)
            val decoded = BleAd.decode(raw)
            if (!valid) {
                assertNull("expected invalid ad to fail decode: $name", decoded)
            } else {
                assertNotNull("expected valid ad to decode: $name", decoded)
                val ad = decoded!!
                assertEquals("version for $name", obj.getValue("version").jsonPrimitive.int, ad.version)
                assertEquals("psm for $name", obj.getValue("psm").jsonPrimitive.int, ad.psm)
                assertEquals("flags for $name", obj.getValue("flags").jsonPrimitive.int, ad.flags)
                assertEquals("hint for $name", obj.getValue("hint").jsonPrimitive.content, bytesToHex(ad.hint))
                val reencoded = ad.encode()
                assertEquals(BLE_AD_LEN, reencoded.size)
                assertArrayEquals("re-encode mismatch for $name", raw, reencoded)
            }
        }
    }

    @Test
    fun hourBoundaryMatchingAndUnderflowGuard() {
        val key = bleHintKey("correct-horse-battery-staple")
        val baseSec = 100L * 3600L + 123L
        val hPrev = bleHintAt(key, baseSec - 3600L)
        val hCurr = bleHintAt(key, baseSec)
        val hNext = bleHintAt(key, baseSec + 3600L)
        val hMinus2 = bleHintAt(key, baseSec - 2 * 3600L)
        val hPlus2 = bleHintAt(key, baseSec + 2 * 3600L)

        assertTrue(bleHintMatches(key, baseSec, hPrev))
        assertTrue(bleHintMatches(key, baseSec, hCurr))
        assertTrue(bleHintMatches(key, baseSec, hNext))
        assertFalse(bleHintMatches(key, baseSec, hMinus2))
        assertFalse(bleHintMatches(key, baseSec, hPlus2))
        assertFalse(bleHintMatches(key, baseSec, byteArrayOf(1, 2, 3)))

        // Guard h == 0 underflow.
        val epoch0 = bleHintAt(key, 0L)
        val epoch1 = bleHintAt(key, 3600L)
        val epoch2 = bleHintAt(key, 7200L)
        assertTrue(bleHintMatches(key, 0L, epoch0))
        assertTrue(bleHintMatches(key, 3599L, epoch1))
        assertFalse(bleHintMatches(key, 0L, epoch2))
    }

    @Test
    fun shouldConnectHonorsAccountHintAndStrangersFlag() {
        val key = bleHintKey("account-secret-value")
        val otherKey = bleHintKey("different-account-secret")
        val now = 1_798_243_200L

        val sameAccountAd = BleAd(BLE_AD_VERSION, 0x0081, BLE_FLAG_DESKTOP, bleHintAt(key, now))
        val strangerAd = BleAd(BLE_AD_VERSION, 0x0081, BLE_FLAG_DESKTOP or BLE_FLAG_STRANGERS or BLE_FLAG_HOST, bleHintAt(otherKey, now))
        val pairedOnlyOtherAd = BleAd(BLE_AD_VERSION, 0x0081, BLE_FLAG_DESKTOP, bleHintAt(otherKey, now))
        val zeroPsmAd = BleAd(BLE_AD_VERSION, 0, BLE_FLAG_STRANGERS, bleHintAt(key, now))

        // Account match connects even when not looking and stranger flag is off.
        assertTrue(bleShouldConnect(key, now, looking = false, sameAccountAd))
        // Stranger connects only while looking and 0x02 is set.
        assertTrue(bleShouldConnect(key, now, looking = true, strangerAd))
        assertFalse(bleShouldConnect(key, now, looking = false, strangerAd))
        assertTrue(bleShouldConnect(null, now, looking = true, strangerAd))
        assertFalse(bleShouldConnect(null, now, looking = false, strangerAd))
        // Unmatched paired-only peer never connects.
        assertFalse(bleShouldConnect(key, now, looking = true, pairedOnlyOtherAd))
        assertFalse(bleShouldConnect(null, now, looking = true, pairedOnlyOtherAd))
        // Invalid PSM never connects.
        assertFalse(bleShouldConnect(key, now, looking = true, zeroPsmAd))
    }

    @Test
    fun nearbyNeedsBleScanAndAdvertiseRules() {
        val on = AppSettings(bluetoothWithoutNetwork = true)
        val bg = on.copy(receiveInBackground = true)
        val hidden = bg.copy(who = NearbyWho.NOBODY)

        // Explicitly disabled: nothing is sent or searched.
        val off = NearbyNeeds(activities = 1, settings = AppSettings(bluetoothWithoutNetwork = false))
        assertFalse(off.bleAdvertise)
        assertFalse(off.bleScan)
        assertFalse(off.shouldBleScan(briefScan = true))

        val idle = NearbyNeeds(settings = on)
        assertFalse(idle.bleAdvertise)
        assertFalse(idle.bleScan)
        assertFalse(idle.shouldBleScan())
        assertTrue(idle.shouldBleScan(briefScan = true))
        assertFalse(idle.shouldBleScan(briefScan = true, hidConnected = true))

        val open = NearbyNeeds(activities = 1, settings = on)
        assertTrue(open.bleAdvertise)
        assertTrue(open.bleScan)
        assertTrue(open.shouldBleScan())
        assertFalse(open.shouldBleScan(hidConnected = true))

        val background = NearbyNeeds(service = true, settings = bg)
        assertTrue(background.bleAdvertise)
        assertFalse(background.bleScan)
        assertFalse(background.shouldBleScan())
        assertTrue(background.shouldBleScan(briefScan = true))

        val hiddenOpen = NearbyNeeds(activities = 1, settings = hidden)
        assertFalse(hiddenOpen.bleAdvertise)
        assertTrue(hiddenOpen.bleScan)
    }

    @Test
    fun blePeerDefaultsDeviceToNull() {
        val ad = BleAd(BLE_AD_VERSION, 0x0081, BLE_FLAG_STRANGERS, ByteArray(6))
        val peer = BlePeer("AA:BB:CC:DD:EE:FF", ad)
        assertEquals("AA:BB:CC:DD:EE:FF", peer.address)
        assertEquals(ad, peer.ad)
        assertNull(peer.device)
    }
}
