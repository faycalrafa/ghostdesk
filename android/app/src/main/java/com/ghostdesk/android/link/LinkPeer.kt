package com.ghostdesk.android.link

import com.ghostdesk.android.call.CallEngine
import com.ghostdesk.android.call.CallSignal
import com.ghostdesk.android.call.preferredCodecs
import com.ghostdesk.android.data.AppLog
import java.nio.ByteBuffer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import org.webrtc.DataChannel
import org.webrtc.IceCandidate
import org.webrtc.MediaConstraints
import org.webrtc.MediaStreamTrack
import org.webrtc.PeerConnection
import org.webrtc.RtpCapabilities
import org.webrtc.RtpTransceiver
import org.webrtc.SdpObserver
import org.webrtc.SessionDescription
import org.webrtc.VideoTrack

/* The WebRTC side of a control link (contract R15): this phone offers one video line that it only sends, and the data
 * channel `control`. No sound. */

private val STUN = listOf("stun:stun.cloudflare.com:3478", "stun:stun.l.google.com:19302")
private const val STEP_S = 10L

/** Every step runs on this link's own thread; the calls back come on WebRTC's threads. */
internal class LinkPeer(
    private val engine: CallEngine,
    private val send: (CallSignal) -> Unit,
    /** True: connected; false: failed. */
    private val connection: (Boolean) -> Unit,
    /** The data channel is open. */
    private val opened: () -> Unit,
    /** A binary message of the data channel; anything else comes as an empty one. */
    private val message: (ByteArray) -> Unit
) {
    private val steps = Executors.newSingleThreadExecutor { Thread(it, "link-peer").apply { isDaemon = true } }
    private val early = mutableListOf<IceCandidate>()
    private var described = false
    private var channel: DataChannel? = null

    @Volatile
    private var closed = false

    private val pc: PeerConnection = engine.factory.createPeerConnection(
        PeerConnection.RTCConfiguration(STUN.map { PeerConnection.IceServer.builder(it).createIceServer() }).apply {
            bundlePolicy = PeerConnection.BundlePolicy.MAXBUNDLE
            sdpSemantics = PeerConnection.SdpSemantics.UNIFIED_PLAN
        },
        object : PeerConnection.Observer {
            override fun onIceCandidate(candidate: IceCandidate) {
                if (!closed) send(CallSignal.Ice(candidate.sdp, candidate.sdpMid.orEmpty(), candidate.sdpMLineIndex))
            }

            override fun onConnectionChange(state: PeerConnection.PeerConnectionState) {
                if (closed) return
                if (state == PeerConnection.PeerConnectionState.CONNECTED) connection(true)
                if (state == PeerConnection.PeerConnectionState.FAILED) connection(false)
            }

            override fun onSignalingChange(state: PeerConnection.SignalingState) = Unit
            override fun onIceConnectionChange(state: PeerConnection.IceConnectionState) = Unit
            override fun onIceConnectionReceivingChange(receiving: Boolean) = Unit
            override fun onIceGatheringChange(state: PeerConnection.IceGatheringState) = Unit
            override fun onIceCandidatesRemoved(candidates: Array<out IceCandidate>) = Unit
            override fun onAddStream(stream: org.webrtc.MediaStream) = Unit
            override fun onRemoveStream(stream: org.webrtc.MediaStream) = Unit
            override fun onDataChannel(channel: DataChannel) = Unit
            override fun onRenegotiationNeeded() = Unit
        }
    ) ?: throw IllegalStateException("No connection")

    /** [track] stays the caller's, to be closed after [close]. */
    fun offer(track: VideoTrack) = next {
        val made = pc.createDataChannel("control", DataChannel.Init().apply { ordered = true })
        channel = made
        made.registerObserver(object : DataChannel.Observer {
            override fun onBufferedAmountChange(previous: Long) = Unit
            override fun onStateChange() {
                if (!closed && made.state() == DataChannel.State.OPEN) opened()
            }

            override fun onMessage(buffer: DataChannel.Buffer) {
                if (closed) return
                val data = buffer.data
                message(if (buffer.binary) ByteArray(data.remaining()).also { data.get(it) } else ByteArray(0))
            }
        })
        val line = pc.addTransceiver(
            MediaStreamTrack.MediaType.MEDIA_TYPE_VIDEO,
            RtpTransceiver.RtpTransceiverInit(RtpTransceiver.RtpTransceiverDirection.SEND_ONLY)
        )
        val codecs = preferredCodecs(
            engine.factory.getRtpReceiverCapabilities(MediaStreamTrack.MediaType.MEDIA_TYPE_VIDEO).codecs,
            { it.mimeType }, { c: RtpCapabilities.CodecCapability -> c.parameters["profile-level-id"].orEmpty() }
        )
        if (codecs.isNotEmpty()) line.setCodecPreferences(codecs)
        line.sender.setTrack(track, false)
        val offer = await { pc.createOffer(it, MediaConstraints()) } ?: throw IllegalStateException("No description")
        await { pc.setLocalDescription(it, offer) }
        if (!closed) send(CallSignal.Sdp(offer.type.canonicalForm(), offer.description))
    }

    fun take(signal: CallSignal) = next {
        when (signal) {
            is CallSignal.Ice -> {
                val candidate = IceCandidate(signal.mid, signal.line, signal.c)
                if (described) pc.addIceCandidate(candidate) else early.add(candidate)
            }
            is CallSignal.Sdp -> if (signal.type == "answer" && !described) {
                await { pc.setRemoteDescription(it, SessionDescription(SessionDescription.Type.ANSWER, signal.sdp)) }
                described = true
                early.forEach { pc.addIceCandidate(it) }
                early.clear()
            }
        }
    }

    /** JSON to the page. */
    fun tell(text: String) = next {
        channel?.takeIf { it.state() == DataChannel.State.OPEN }
            ?.send(DataChannel.Buffer(ByteBuffer.wrap(text.toByteArray()), false))
    }

    /** [done] runs after the connection is gone, so that what it held may be freed. */
    fun close(done: () -> Unit) {
        closed = true
        steps.execute {
            runCatching {
                channel?.unregisterObserver()
                channel?.dispose()
                pc.dispose()
            }.onFailure { AppLog.w("Link", "Closing failed: ${it.javaClass.simpleName}") }
            done()
        }
        steps.shutdown()
    }

    private fun next(work: () -> Unit) {
        if (closed) return
        steps.execute {
            if (closed) return@execute
            try {
                work()
            } catch (e: Exception) {
                AppLog.w("Link", "The connection failed: ${e.javaClass.simpleName}")
                if (!closed) connection(false)
            }
        }
    }

    private fun await(start: (SdpObserver) -> Unit): SessionDescription? {
        val done = CountDownLatch(1)
        var made: SessionDescription? = null
        var wrong = false
        start(object : SdpObserver {
            override fun onCreateSuccess(description: SessionDescription) { made = description; done.countDown() }
            override fun onSetSuccess() = done.countDown()
            override fun onCreateFailure(error: String) { wrong = true; done.countDown() }
            override fun onSetFailure(error: String) { wrong = true; done.countDown() }
        })
        if (!done.await(STEP_S, TimeUnit.SECONDS) || wrong) throw IllegalStateException("No answer from WebRTC")
        return made
    }
}
