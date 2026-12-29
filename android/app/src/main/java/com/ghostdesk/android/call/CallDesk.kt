package com.ghostdesk.android.call

import com.ghostdesk.android.live.LiveHub
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyVerdict
import java.util.concurrent.ConcurrentHashMap
import kotlinx.serialization.json.JsonObject

internal data class ChannelCallWire(val channel: NearbyChannel) : CallWire {
    override val device: String get() = channel.peer
    override val incoming: Boolean get() = channel.incoming
    override val tag: Any? get() = channel.tag
    override fun send(message: JsonObject) = channel.send(message)
    override fun close(why: String) = channel.close(why)
}

/**
 * The single `NearbyServiceHandler` registered under service name `call` (contract R21):
 * routes mode `call` to [calls] and mode `screen` to [live].
 */
internal class CallDesk(private val calls: CallHub, private val live: LiveHub) : NearbyServiceHandler {
    override val name = CALL_SERVICE
    override val requiresFast = true

    private val wires = ConcurrentHashMap<String, NearbyServiceHandler>()

    private fun isLiveTag(tag: Any?): Boolean = (tag as? Long)?.let { it >= LIVE_TAG_BASE } == true

    private fun handlerOf(channel: NearbyChannel): NearbyServiceHandler =
        wires[channel.id] ?: if (isLiveTag(channel.tag)) live else calls

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        if (ask.args.str("mode") == "screen") {
            if (calls.view.value.screen) return NearbyVerdict.TurnAway("busy")
            return live.judge(ask)
        }
        return calls.judge(ask)
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        val target = if (channel.incoming) {
            if (ask.args.str("mode") == "screen") live else calls
        } else {
            if (isLiveTag(channel.tag)) live else calls
        }
        wires[channel.id] = target
        target.onOpen(channel, ask)
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        handlerOf(channel).onPacket(channel, kind, data)
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        val target = wires.remove(channel.id) ?: if (isLiveTag(channel.tag)) live else calls
        target.onClose(channel, reason)
    }

    fun datagram(from: String, data: ByteArray) {
        calls.datagram(from, data)
        live.datagram(from, data)
    }
}
