package com.ghostdesk.android

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.call.CallEngine
import com.ghostdesk.android.call.CallPeer
import com.ghostdesk.android.call.CallSignal
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** Two ends of a call, both this app's: phone to phone. */
@RunWith(AndroidJUnit4::class)
class CallPeerTest {
    @Test
    fun twoPhonesFindEachOther() {
        val engine = CallEngine(InstrumentationRegistry.getInstrumentation().targetContext)
        val connected = CountDownLatch(2)
        val seen = java.util.Collections.synchronizedList(mutableListOf<String>())
        lateinit var a: CallPeer
        lateinit var b: CallPeer
        fun note(from: String, signal: CallSignal) {
            seen += "$from " + if (signal is CallSignal.Ice) signal.c + " mid=" + signal.mid else (signal as CallSignal.Sdp).type
        }
        a = CallPeer(engine, { note("a", it); b.take(it) }, {}, { if (it) connected.countDown() else seen += "a failed" })
        b = CallPeer(engine, { note("b", it); a.take(it) }, {}, { if (it) connected.countDown() else seen += "b failed" })
        try {
            a.offer()
            assertTrue(seen.joinToString("\n"), connected.await(20, TimeUnit.SECONDS))
            assertEquals(2, seen.count { it.endsWith("offer") || it.endsWith("answer") })
        } finally {
            a.close()
            b.close()
        }
    }
}
