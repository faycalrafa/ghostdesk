package com.ghostdesk.android

import com.ghostdesk.android.nearby.NEARBY_PAIRED_MAX
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyPairAsk
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyPause
import com.ghostdesk.android.nearby.NearbySrp
import com.ghostdesk.android.nearby.NearbyStep
import com.ghostdesk.android.nearby.NearbyTrust
import com.ghostdesk.android.nearby.NearbyVerifier
import com.ghostdesk.android.nearby.hexBytes
import com.ghostdesk.android.nearby.nearbyCommit
import com.ghostdesk.android.nearby.nearbyNumber
import com.ghostdesk.android.nearby.nearbyPasskeyHash
import com.ghostdesk.android.nearby.nearbyNewPasskeyProblem
import com.ghostdesk.android.nearby.nearbyPasskeyProblem
import com.ghostdesk.android.nearby.toHex
import java.io.File
import java.math.BigInteger
import java.nio.file.Files
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** The arithmetic, messages, storage and limits of pairing, against the vectors shared with Linux. */
class NearbyPairingRulesTest {
    private val shared = Json.parseToJsonElement(javaClass.getResource("/nearby-pairing.json")!!.readText()).jsonObject
    private val folder: File = Files.createTempDirectory("nearby-trust").toFile()

    @After
    fun clean() {
        folder.deleteRecursively()
    }

    private fun JsonObject.text(key: String) = getValue(key).jsonPrimitive.content
    private fun JsonObject.hex(key: String) = text(key).chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    private val idA = shared.text("idA")
    private val idB = shared.text("idB")

    @Test
    fun numbersAreTheSameAsOnLinux() {
        for (case in shared.getValue("compare").jsonArray.map { it.jsonObject }) {
            assertEquals(case.text("commit"), nearbyCommit(idA, idB, case.hex("nonceA")).toHex())
            assertEquals(case.text("number"), nearbyNumber(idA, idB, case.hex("nonceA"), case.hex("nonceB")))
        }
    }

    @Test
    fun passkeysAreTheSameAsOnLinux() {
        for (case in shared.getValue("passkeys").jsonArray.map { it.jsonObject }) {
            val salt = case.hex("salt")
            for (typed in listOf(case.text("typed"), case.text("passkey"))) assertEquals(case.text("x"), nearbyPasskeyHash(typed, salt).toHex())
            val verifier = NearbyVerifier.make(case.text("typed"), salt)
            assertTrue(verifier.valid)
            assertEquals(case.text("verifier"), verifier.v.toHex())
            val a = NearbySrp(secret = case.hex("secretA"))
            val b = NearbySrp(verifier, case.hex("secretB"))
            assertEquals(case.text("a") to case.text("b"), a.public.toHex() to b.public.toHex())
            val proofs = a.prove(idA, idB, case.text("typed"), salt, b.public)!!
            assertEquals(case.text("m1") to case.text("m2"), proofs.m1.toHex() to proofs.m2.toHex())
            assertEquals(case.text("m2"), b.check(idA, idB, a.public, proofs.m1)!!.toHex())
            assertNull("another device", b.check(idB, idB, a.public, proofs.m1))
            assertNull(b.check(idA, idB, a.public, proofs.m2))
        }
    }

    @Test
    fun numbersThatWouldRevealTheSecretAreRefused() {
        val n = shared.getValue("group").jsonObject.hex("n")
        val twice = BigInteger(1, n).shiftLeft(1)
        for (bad in listOf(ByteArray(384), n)) {
            assertFalse(NearbySrp.validPublic(bad))
            assertNull(NearbySrp().prove(idA, idB, "ghost1", ByteArray(16), bad))
            assertFalse(NearbyVerifier(ByteArray(16), bad).valid)
        }
        assertTrue("does not fit", twice.bitLength() > 3072)
        assertFalse(NearbyVerifier(ByteArray(16), ByteArray(383) + 1).valid)
        assertFalse("new secrets each time", NearbySrp().public.contentEquals(NearbySrp().public))
    }

    @Test
    fun whichPasskeysCanBeUsed() {
        for (good in listOf("ghost1", "👻".repeat(6), "x".repeat(64), "👻".repeat(64), "e\u0301".repeat(6), "  a b  ")) {
            assertNull(good, nearbyPasskeyProblem(good))
        }
        for (bad in listOf("", "short", "👻".repeat(5), "x".repeat(65), "e\u0301".repeat(5), "ghost\uD83D")) {
            assertEquals("A passkey needs 6 to 64 characters.", nearbyPasskeyProblem(bad))
        }
        for (bad in listOf("ghost\n1", "ghost\u00001", "ghost\u00851")) {
            assertEquals("A passkey cannot contain control characters.", nearbyPasskeyProblem(bad))
        }
        assertEquals(
            "This passkey contains an accent that not every device can type. Choose another character.", nearbyPasskeyProblem("ghostx\u0301")
        )
    }

    @Test
    fun whichPasskeysAreTooEasy() {
        for (easy in listOf(
            "aaaaaa", "      ", "ééééééé", "e\u0301".repeat(6), "123456", "1234567890", "654321", "0987654321", "567890123", "abcdef",
            "zyxwvu", "ABCDEFGH", "👻".repeat(6), "абвгде"
        )) {
            assertEquals(easy, "This passkey is too easy to guess.", nearbyNewPasskeyProblem(easy))
            assertNull("another device may have it from before", nearbyPasskeyProblem(easy))
        }
        for (good in listOf("aaaaab", "baaaaa", "123457", "112233", "abcabc", "121212", "135790", "ghost1", "909090", "correct horse")) {
            assertNull(good, nearbyNewPasskeyProblem(good))
        }
        assertEquals("A passkey needs 6 to 64 characters.", nearbyNewPasskeyProblem("aaaaa"))
        assertFalse(NearbyTrust(folder).setPasskey("123456"))
    }

    /* ---- messages ---- */

    @Test
    fun messages() {
        val hash = ByteArray(32) { it.toByte() }
        val number = ByteArray(384) { 7 }
        val compare = NearbyPairAsk("Zoé", "phone", commit = hash).encode()
        assertEquals("""{"v":1,"type":"pair","name":"Zoé","device":"phone","method":"compare","commit":"${hash.toHex()}"}""", compare)
        assertEquals(hash.toHex(), NearbyPairAsk.parse(compare).commit!!.toHex())
        val passkey = NearbyPairAsk("Zoé", "phone", a = number).encode()
        assertEquals(number.toHex() to null, NearbyPairAsk.parse(passkey).let { it.a!!.toHex() to it.commit })
        assertEquals("desktop", NearbyPairAsk.parse(compare.replace("\"phone\"", "\"tv\"")).device)
        assertEquals("a_b", NearbyPairAsk.parse(compare.replace("Zoé", "a\\nb")).name)
        for (bad in listOf(
            compare.replace("\"v\":1", "\"v\":2"), compare.replace("compare", "other"), compare.replace("commit", "a"), compare.replace("0a", "0A"),
            compare.replace("0a", ""), compare.replace("Zoé", ""), compare.replace("\"device\":\"phone\",", ""), passkey.replace("passkey", "compare"), "{}"
        )) assertThrows(bad, NearbyException::class.java) { NearbyPairAsk.parse(bad) }

        for (kind in NearbyStep.Kind.entries) {
            val step = NearbyStep.parse(NearbyStep(kind, hash, hash.copyOf(16), number).encode())
            assertEquals(kind, step.kind)
            assertEquals(if (kind.field != null) hash.toHex() else "", step.hash.toHex())
            if (kind == NearbyStep.Kind.CHALLENGE) assertEquals(hash.copyOf(16).toHex() to number.toHex(), step.salt.toHex() to step.b.toHex())
        }
        for (bad in listOf("""{"type":"nonce"}""", """{"type":"reveal","nonce":"00"}""", """{"type":"other"}""", """{"type":"challenge","salt":""}""", "[]")) {
            assertThrows(NearbyException::class.java) { NearbyStep.parse(bad) }
        }
        assertNull("0G".hexBytes(1))
    }

    /* ---- storage ---- */

    private fun device(number: Int, name: String = "PC") = NearbyPaired("%032x".format(number), name, "desktop", 1_700_000_000)

    @Test
    fun pairedDevicesAreKept() {
        val trust = NearbyTrust(File(folder, "new"))
        assertTrue(trust.add(device(1)) && trust.add(device(2)) && trust.add(device(1, "Renamed")))
        assertFalse("not an id", trust.add(device(3).copy(id = "x")))
        assertEquals(listOf(device(1, "Renamed"), device(2)), NearbyTrust(File(folder, "new")).devices.value)
        assertTrue(trust.remove(device(1).id))
        assertFalse(trust.remove(device(1).id))
        assertNull(trust.find(device(1).id))
        assertEquals(listOf(device(2)), NearbyTrust(File(folder, "new")).devices.value)
        for (i in 3..NEARBY_PAIRED_MAX + 1) assertTrue(trust.add(device(i)))
        assertFalse("the list is full", trust.add(device(1000)))
        assertTrue("one of them again", trust.add(device(5, "Again")))
    }

    @Test
    fun thePasskeyItselfIsNotKept() {
        val trust = NearbyTrust(folder)
        assertFalse(trust.setPasskey("short"))
        assertTrue(trust.setPasskey("correct horse") && trust.hasPasskey.value)
        assertFalse(folder.listFiles()!!.any { "horse" in it.readText() })
        assertEquals(trust.verifier()!!.v.toHex(), NearbyTrust(folder).verifier()!!.v.toHex())
        assertTrue(trust.setPasskey(null))
        assertNull(NearbyTrust(folder).verifier())
        assertFalse(trust.hasPasskey.value)
    }

    @Test
    fun damagedFilesTrustNobodyAndAreSetAside() {
        NearbyTrust(folder).run { add(device(1)); setPasskey("correct horse") }
        val good = File(folder, "paired.json").readText()
        for (bad in listOf("damaged", "", good.replace("\"PC\"", "\"\""), good.replace("desktop", "tv"), """{"devices":[{"id":"1"}]}""")) {
            File(folder, "paired.json").writeText(bad)
            File(folder, "passkey.json").writeText("""{"salt":"00","verifier":"$bad"}""")
            val trust = NearbyTrust(folder)
            assertTrue(trust.devices.value.isEmpty() && trust.verifier() == null)
            assertEquals(bad, File(folder, "paired.json.damaged").readText())
            assertTrue(File(folder, "passkey.json.damaged").exists())
            assertTrue("pairing works again", trust.add(device(2)))
        }
        val blocked = NearbyTrust(File(folder, "paired.json/no-folder"))
        assertFalse("cannot be saved", blocked.add(device(1)))
        assertTrue(blocked.devices.value.isEmpty())
    }

    /* ---- limits ---- */

    @Test
    fun fiveFailuresPauseForTenMinutes() {
        val minute = 60_000L
        val pause = NearbyPause()
        fun attempt(now: Long, fails: Boolean = true) = pause.begin(now).also { if (it) pause.end(fails, now) }
        repeat(20) { assertTrue(attempt(0, fails = false)) }
        for (i in 0..3) assertTrue(attempt(i * minute))
        assertTrue("the first is too old", attempt(10 * minute))
        assertTrue(attempt(10 * minute))
        assertFalse(attempt(20 * minute - 1))
        assertTrue(attempt(20 * minute))
        val busy = NearbyPause()
        repeat(5) { assertTrue(busy.begin(0)) }
        assertFalse("those that run count too", busy.begin(0))
        busy.end(false, 0)
        assertTrue(busy.begin(0))
    }

    @Test
    fun eachPauseWithinADayIsTwiceAsLong() {
        val minute = 60_000L
        val day = 24 * 60 * minute
        val pause = NearbyPause(longest = day)
        val old = Any()
        fun lasts(now: Long, minutes: Long, by: NearbyPause = pause, about: Any = old): Long {
            repeat(5) {
                assertTrue(by.begin(now, about))
                assertEquals("told once, when it starts", it == 4, by.end(true, now))
            }
            val end = now + minutes * minute
            assertFalse("$minutes minutes", by.begin(end - 1, about))
            assertTrue("$minutes minutes", by.begin(end, about))
            by.end(false, end)
            return end
        }
        var now = 5L
        for ((i, minutes) in listOf<Long>(10, 20, 40, 80, 160, 320, 640, 1280, 1440, 1440).withIndex()) {
            now = lasts(now, minutes) + if (i % 2 == 0) day - 1 else 0
        }
        now = lasts(now + day, 10)
        now = lasts(now, 20)
        now = lasts(now, 10, about = Any()) // a new passkey
        val byNumber = NearbyPause()
        lasts(lasts(0, 10, byNumber), 10, byNumber)
    }
}
