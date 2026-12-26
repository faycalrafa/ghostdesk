package com.ghostdesk.android

import com.ghostdesk.android.data.MachineAddress
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.mergeMachines
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import org.junit.Assert.assertEquals
import org.junit.Test

class MachineMergeTest {
    private val one = "1".repeat(32)
    private val lan = "http://192.168.1.2:7442"
    private val far = "http://100.64.0.2:7442"

    private fun machine(id: String, url: String, token: String = "", deviceId: String = one, last: Long = 0, added: Long = 0) =
        SavedMachine(id, "N$id", url, token, lastConnectedMs = last, addedAtMs = added, deviceId = deviceId)

    @Test
    fun lanAndTailscaleBecomeOne() {
        val merged = mergeMachines(listOf(
            machine("a", lan, "ta", last = 1, added = 5),
            machine("b", far, "tb", last = 2, added = 9).copy(tailnetUrl = "http://100.64.0.2")
        )).single()
        assertEquals(listOf("b", "Nb", far, "tb"), listOf(merged.id, merged.name, merged.baseUrl, merged.token))
        assertEquals(listOf(MachineAddress(lan, "ta")), merged.addresses)
        assertEquals(2L, merged.lastConnectedMs)
        assertEquals(5L, merged.addedAtMs)
        assertEquals("http://100.64.0.2", merged.tailnetUrl)
    }

    @Test
    fun threeEntries() {
        val name = "http://pc.tail1.ts.net:7442"
        val merged = mergeMachines(listOf(machine("a", lan, "ta", last = 3), machine("b", far, "tb"), machine("c", name, "tc", last = 1)))
        assertEquals("a", merged.single().id)
        assertEquals(listOf(MachineAddress(name, "tc"), MachineAddress(far, "tb")), merged.single().addresses)
    }

    @Test
    fun equalAddresses() {
        val name = "http://PC.local:7442"
        val merged = mergeMachines(listOf(
            machine("a", name, last = 3),
            machine("b", name.lowercase(), "old", last = 1),
            machine("c", name.lowercase(), "new", last = 2),
            machine("d", far),
            machine("e", far, "td")
        )).single()
        assertEquals(name, merged.baseUrl)
        assertEquals("new", merged.token)
        assertEquals(listOf(MachineAddress(far, "td")), merged.addresses)
    }

    @Test
    fun computersWithoutIdStayApart() {
        val list = listOf(machine("a", lan, deviceId = "", last = 2), machine("b", lan, deviceId = "", last = 1))
        assertEquals(list, mergeMachines(list))
    }

    @Test
    fun aFileOfAnOlderVersionLoadsAndSavingTwiceChangesNothing() {
        val json = Json { ignoreUnknownKeys = true }
        val old = """[{"id":"a","name":"PC","baseUrl":"$lan","token":"ta","lastConnectedMs":2,"addedAtMs":1,"deviceId":"$one"},
            {"id":"b","name":"PC","baseUrl":"$far","addedAtMs":3,"deviceId":"$one"}]"""
        val stored = json.decodeFromString<List<SavedMachine>>(old)
        assertEquals(listOf(emptyList<MachineAddress>(), emptyList()), stored.map { it.addresses })
        val merged = mergeMachines(stored)
        assertEquals(listOf(MachineAddress(far)), merged.single().addresses)
        val again = mergeMachines(json.decodeFromString<List<SavedMachine>>(json.encodeToString(merged)))
        assertEquals(merged, again)
    }
}
