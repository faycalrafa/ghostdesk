package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyServiceOpen
import com.ghostdesk.android.nearby.readFrame
import java.io.ByteArrayInputStream
import java.nio.ByteBuffer
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.int
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Test

class NearbyServiceWireTest {
    @Test
    fun opensSharedWithLinux() {
        val text = javaClass.getResource("/nearby-services.json")!!.readText()
        val opens = Json.parseToJsonElement(text).jsonObject.getValue("opens").jsonArray.map { it.jsonObject }
        for (entry in opens) {
            fun string(key: String) = entry.getValue(key).jsonPrimitive.content
            val what = string("what")
            var body = entry["hex"]?.let { string("hex").chunked(2).map { it.toInt(16).toByte() }.toByteArray() }
                ?: string("message").toByteArray()
            entry["length"]?.let { body += ByteArray(it.jsonPrimitive.int - body.size) { ' '.code.toByte() } }
            val frame = ByteBuffer.allocate(4 + body.size).putInt(body.size).put(body).array()
            val open = try {
                NearbyServiceOpen.parse(readFrame(ByteArrayInputStream(frame)))
            } catch (_: NearbyException) {
                null
            }
            assertEquals(what, entry.getValue("ok").jsonPrimitive.boolean, open != null)
            if (open == null) continue
            val expected = NearbyServiceOpen(
                string("service"), string("name"), string("device"), string("form"), string("user"),
                entry.getValue("args").jsonObject
            )
            assertEquals(what, expected, open)
            assertEquals(what, open, NearbyServiceOpen.parse(open.encode()))
        }
    }
}
