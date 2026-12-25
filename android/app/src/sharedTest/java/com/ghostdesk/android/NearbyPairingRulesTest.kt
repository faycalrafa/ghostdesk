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
import com.ghostdesk.android.nearby.NearbyAccount
import com.ghostdesk.android.nearby.NearbyOffer
import com.ghostdesk.android.nearby.nearbyAccountProblem
import com.ghostdesk.android.nearby.nearbySameUser
import com.ghostdesk.android.nearby.nearbyUser
import com.ghostdesk.android.nearby.parseNearbyGrant
import com.ghostdesk.android.nearby.hexBytes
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
    fun accountsAreTheSameAsOnLinux() {
        for (case in shared.getValue("accounts").jsonArray.map { it.jsonObject }) {
            assertEquals(case.text("secret"), NearbyAccount.secret(case.text("user"), case.text("passkey")))
        }
        val account = NearbyAccount.make("  Karim ", "correct horse")!!
        assertEquals("Karim", account.user)
        assertEquals(NearbyAccount.secret("karim", "correct horse"), account.secret)
        assertNull(NearbyAccount.make("K", "correct horse"))
    }

    @Test
    fun whichUsernamesAndPasskeysMakeAnAccount() {
        for (good in listOf("ab", " ab ", "x".repeat(32), "é".repeat(31), "👻👻", "e\u0301lodie")) assertTrue(good, nearbyUser(good) != null)
        for (bad in listOf("", "a", " a ", "x".repeat(33), "é".repeat(32), "a\nb", "a\u0000b", "x\u0301b", "ab\uD83D")) {
            assertNull(bad, nearbyUser(bad))
        }
        assertEquals("élodie", nearbyUser("  e\u0301lodie "))
        assertTrue(nearbySameUser("Karim", "kARIM"))
        assertFalse("only ASCII is folded", nearbySameUser("Élodie", "élodie"))
        assertFalse(nearbySameUser("", "") || nearbySameUser(null, null))
        val username = "A username needs 2 to 32 characters."
        val length = "A passkey needs 8 to 64 characters."
        assertEquals(username, nearbyAccountProblem("a", "correct horse"))
        for (bad in listOf("", "1234567", "abc", "x".repeat(65))) assertEquals(bad, length, nearbyAccountProblem("ab", bad))
        for (good in listOf("ghost123", "x".repeat(63) + "y", "👻👻👻👻ghos")) assertNull(good, nearbyAccountProblem("ab", good))
        assertEquals("This passkey is too easy to guess.", nearbyAccountProblem("ab", "12345678"))
        assertEquals("A passkey cannot contain control characters.", nearbyAccountProblem("ab", "ghost\n123"))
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
            }

    /* ---- messages ---- */

    @Test
    fun messages() {
        val hash = ByteArray(32) { it.toByte() }
        val number = ByteArray(384) { 7 }
        val ask = NearbyPairAsk("Zoé", "phone", number, "karim").encode()
        assertEquals(
            """{"v":1,"type":"pair","name":"Zoé","device":"phone","user":"karim","method":"account","a":"${number.toHex()}"}""", ask
        )
        assertEquals(number.toHex() to "karim", NearbyPairAsk.parse(ask).let { it.a!!.toHex() to it.user })
        assertFalse("user" in NearbyPairAsk("Zoé", "phone", number).encode())
        assertEquals("desktop", NearbyPairAsk.parse(ask.replace("\"phone\"", "\"tv\"")).device)
        assertEquals("a_b", NearbyPairAsk.parse(ask.replace("Zoé", "a\\nb")).name)
        for (old in listOf("compare", "passkey")) assertNull(NearbyPairAsk.parse(ask.replace("account", old)).a)
        for (bad in listOf(
            ask.replace("\"v\":1", "\"v\":2"), ask.replace("account", "other"), ask.replace("\"a\":", "\"b\":"),
            ask.replace("Zoé", ""), ask.replace("\"device\":\"phone\",", ""), "{}"
        )) assertThrows(bad, NearbyException::class.java) { NearbyPairAsk.parse(bad) }

        for (kind in NearbyStep.Kind.entries) {
            val step = NearbyStep.parse(NearbyStep(kind, hash, hash.copyOf(16), number).encode())
            assertEquals(kind, step.kind)
            assertEquals(if (kind.field != null) hash.toHex() else "", step.hash.toHex())
            if (kind == NearbyStep.Kind.CHALLENGE) assertEquals(hash.copyOf(16).toHex() to number.toHex(), step.salt.toHex() to step.b.toHex())
        }
        for (bad in listOf("""{"type":"nonce"}""", """{"type":"proof","proof":"00"}""", """{"type":"other"}""", """{"type":"challenge","salt":""}""", "[]")) {
            assertThrows(NearbyException::class.java) { NearbyStep.parse(bad) }
        }
        assertNull("0G".hexBytes(1))
    }

    @Test
    fun randomFramesAreOnlyRefused() {
        val random = java.util.Random(1)
        val parts = listOf("{", "}", "[", "]", ":", ",", "\"type\"", "\"connect\"", "\"access\"", "\"user\"", "\"port\"", "1", "\"a\"", "null")
        repeat(10_000) {
            val text = buildString { repeat(random.nextInt(12)) { append(parts[random.nextInt(parts.size)]) } }
            for (parse in listOf<(String) -> Any>(NearbyPairAsk::parse, NearbyStep::parse, ::parseNearbyGrant, NearbyOffer::parse)) {
                try {
                    parse(text)
                } catch (_: NearbyException) {
                }
            }
        }
    }

    /* ---- storage ---- */

    private fun device(number: Int, name: String = "PC") = NearbyPaired("%032x".format(number), name, "desktop", 1_700_000_000, "karim")

    @Test
    fun pairedDevicesAreKept() {
        val trust = NearbyTrust(File(folder, "new"))
        assertTrue(trust.add(device(1)) && trust.add(device(2)) && trust.add(device(1, "Renamed")))
        assertFalse("not an id", trust.add(device(3).copy(id = "x")))
        assertEquals(listOf(device(1, "Renamed"), device(2)), NearbyTrust(File(folder, "new")).devices.value)
        assertTrue(trust.remove(device(1).id))
        assertFalse(trust.remove(device(1).id))
        assertNull(trust.find(device(1).id))
        assertTrue(trust.block(device(2).id))
        assertEquals(listOf(device(2).id), NearbyTrust(File(folder, "new")).removedDevices.value)
        assertTrue(trust.allow(device(2).id) && trust.removedDevices.value.isEmpty())
        for (i in 1..NEARBY_PAIRED_MAX) assertTrue(trust.add(device(i)))
        assertFalse("the list is full", trust.add(device(1000)))
        assertTrue("one of them again", trust.add(device(5, "Again")))
        for (i in 1..NEARBY_PAIRED_MAX + 1) assertTrue(trust.block(device(i).id))
        assertEquals("the oldest falls out", NEARBY_PAIRED_MAX, trust.removedDevices.value.size)
        assertFalse(trust.removed(device(1).id))
    }

    @Test
    fun thePasskeyItselfIsNotKept() {
        val trust = NearbyTrust(folder)
        File(folder.apply { mkdirs() }, "paired.json").writeText("old")
        File(folder, "passkey.json").writeText("old")
        assertTrue(trust.add(device(1)))
        assertNull("the files of 1.9 are not read", trust.account())
        assertTrue(trust.setAccount(testAccount("Karim", "correct horse")))
        assertEquals("Karim", trust.user.value)
        assertTrue("every pairing ends", trust.devices.value.isEmpty())
        assertFalse(File(folder, "paired.json").exists() || File(folder, "passkey.json").exists())
        assertFalse(folder.listFiles()!!.any { "horse" in it.readText() })
        assertEquals(trust.account()!!.secret, NearbyTrust(folder).account()!!.secret)
        assertTrue(trust.setAccount(null))
        assertNull(NearbyTrust(folder).account())
        assertNull(trust.user.value)
    }

    @Test
    fun damagedFilesTrustNobodyAndAreSetAside() {
        NearbyTrust(folder).run { setAccount(testAccount("Karim", "correct horse")); add(device(1)) }
        val good = File(folder, "devices.json").readText()
        for (bad in listOf("damaged", "", good.replace("\"PC\"", "\"\""), good.replace("desktop", "tv"), """{"paired":[]}""")) {
            File(folder, "devices.json").writeText(bad)
            val trust = NearbyTrust(folder)
            assertTrue(trust.devices.value.isEmpty() && !trust.accountLost)
            assertEquals(bad, File(folder, "devices.json.damaged").readText())
            assertTrue("pairing works again", trust.add(device(2)))
        }
        File(folder, "account.json").writeText("""{"user":"Karim","secret":"00","salt":"00","verifier":"00"}""")
        val lost = NearbyTrust(folder)
        assertTrue(lost.accountLost && lost.account() == null && lost.devices.value.isEmpty())
        assertTrue("that holds next time", NearbyTrust(folder).devices.value.isEmpty())
        val blocked = NearbyTrust(File(folder, "devices.json/no-folder"))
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
        fun lasts(now: Long, minutes: Long, by: NearbyPause = pause): Long {
            repeat(5) {
                assertTrue(by.begin(now))
                assertEquals("told once, when it starts", it == 4, by.end(true, now))
            }
            val end = now + minutes * minute
            assertFalse("$minutes minutes", by.begin(end - 1))
            assertTrue("$minutes minutes", by.begin(end))
            by.end(false, end)
            return end
        }
        var now = 5L
        for ((i, minutes) in listOf<Long>(10, 20, 40, 80, 160, 320, 640, 1280, 1440, 1440).withIndex()) {
            now = lasts(now, minutes) + if (i % 2 == 0) day - 1 else 0
        }
        now = lasts(now + day, 10)
        now = lasts(now, 20)
        pause.forget() // a new passkey
        now = lasts(now, 10)
        val short = NearbyPause()
        lasts(lasts(0, 10, short), 10, short)
    }
}
