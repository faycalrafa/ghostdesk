package com.ghostdesk.android.call

import android.content.Context
import android.os.SystemClock
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.master.TurnCred
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import org.webrtc.DefaultVideoDecoderFactory
import org.webrtc.DefaultVideoEncoderFactory
import org.webrtc.EglBase
import org.webrtc.IceCandidate
import org.webrtc.MediaConstraints
import org.webrtc.MediaStreamTrack
import org.webrtc.PeerConnection
import org.webrtc.PeerConnectionFactory
import org.webrtc.RtpCapabilities
import org.webrtc.RtpParameters
import org.webrtc.RtpTransceiver
import org.webrtc.SdpObserver
import org.webrtc.SessionDescription
import org.webrtc.audio.JavaAudioDeviceModule

/* The WebRTC side of one call (contract R9): three media lines, always in the order sound, camera, screen, so that
 * nothing is negotiated again when one of them starts or stops. As desktop/src/ui/call/peer.ts. */

internal const val MIC_LINE = 0
internal const val CAM_LINE = 1
internal const val SCREEN_LINE = 2
private const val STEP_S = 10L
private const val LOOPBACK = 1 shl 4 // rtc::ADAPTER_TYPE_LOOPBACK
internal const val TURN_WAIT_MS = 1_000L
internal val ICE_STUN = listOf("stun:stun.cloudflare.com:3478", "stun:stun.l.google.com:19302")

/** True when [url] is a plain UDP TURN URI (never turns: or transport=tcp/tls). */
internal fun isUdpTurnUrl(url: String): Boolean {
    val lower = url.lowercase()
    return lower.startsWith("turn:") && !lower.contains("transport=tcp") && !lower.contains("transport=tls")
}

/** Two STUN servers and, when not in a WSS tunnel, up to two UDP TURN servers. */
internal fun iceServers(creds: List<TurnCred> = emptyList(), tunnel: Boolean = false): List<PeerConnection.IceServer> {
    val out = ICE_STUN.map { PeerConnection.IceServer.builder(it).createIceServer() }.toMutableList()
    if (!tunnel) {
        creds.asSequence().filter { isUdpTurnUrl(it.urls) && it.username.isNotEmpty() && it.credential.isNotEmpty() }
            .take(2)
            .forEach {
                out.add(
                    PeerConnection.IceServer.builder(it.urls)
                        .setUsername(it.username)
                        .setPassword(it.credential)
                        .createIceServer()
                )
            }
    }
    return out
}

/** Waits up to [timeoutMs] (capped at 1 s) for TURN credentials to appear, unless [skip] is true. */
internal fun awaitTurn(
    creds: () -> List<TurnCred>,
    skip: () -> Boolean,
    timeoutMs: Long = TURN_WAIT_MS,
    clockMs: () -> Long = SystemClock::elapsedRealtime,
    sleepMs: (Long) -> Unit = Thread::sleep
): List<TurnCred> {
    val wait = timeoutMs.coerceIn(0L, TURN_WAIT_MS)
    val deadline = clockMs() + wait
    while (!skip()) {
        val current = creds()
        if (current.isNotEmpty()) return current
        val left = deadline - clockMs()
        if (left <= 0L) break
        sleepMs(minOf(25L, left))
    }
    return creds()
}

/** H.264 (High 640c before Constrained Baseline 42e0 on screen line), then VP8, then repair codecs. */
internal fun <T> preferredCodecs(codecs: List<T>, mime: (T) -> String, profile: (T) -> String, screen: Boolean = false): List<T> {
    fun rank(codec: T): Int {
        val type = mime(codec).lowercase()
        val p = profile(codec)
        return when {
            type == "video/h264" -> when {
                screen && p.startsWith("640c", ignoreCase = true) -> 0
                p.startsWith("42e0", ignoreCase = true) -> 1
                else -> -1
            }
            type == "video/vp8" -> 2
            type.substringAfter('/') in setOf("rtx", "red", "ulpfec", "flexfec-03") -> 3
            else -> -1
        }
    }
    return codecs.filter { rank(it) >= 0 }.sortedBy(::rank)
}

internal data class LiveNumbers(
    val fps: Int = 0,
    val ms: Int = 0,
    val dropped: Long = 0L,
    val width: Int = 0,
    val height: Int = 0,
    val rttMs: Int = 0,
    /** `ip:port` of the relay that carries it, "" when it goes straight, null when that is not known. */
    val relay: String? = null
)

/** The relay of the way that is used, from the entries of a report by their id, as (type, members). */
internal fun relayOf(stats: Map<String, Pair<String, Map<String, Any?>>>): String? {
    val chosen = stats.values.firstOrNull { it.first == "transport" }?.second?.get("selectedCandidatePairId") as? String
    val pair = (stats[chosen] ?: stats.values.firstOrNull { it.first == "candidate-pair" && it.second["state"] == "succeeded" && it.second["nominated"] == true })?.second ?: return null
    for (side in listOf("localCandidateId", "remoteCandidateId")) {
        val at = stats[pair[side] as? String]?.second ?: continue
        if (at["candidateType"] == "relay") return "${at["address"] ?: at["ip"] ?: ""}:${at["port"] ?: ""}"
    }
    return ""
}

/** Bitrate, framerate, width and longest-side caps for the live screen sender. */
internal data class VideoTune(
    val maxBitrateBps: Int,
    val maxFramerate: Int,
    val minBitrateBps: Int? = null,
    val startBitrateBps: Int? = null,
    val maxPcBitrateBps: Int? = null,
    val maxWidth: Int? = null,
    val longest: Int = 1280
)

internal fun liveVideoTune(lan: Boolean, relay: String = ""): VideoTune = when {
    relay == "relay443" -> VideoTune(1_500_000, 15, maxWidth = 854, longest = 1280)
    relay == "relay" -> VideoTune(3_000_000, 30, longest = 1280)
    lan -> VideoTune(12_000_000, 60, 300_000, 5_000_000, 14_000_000, longest = 1920)
    else -> VideoTune(3_000_000, 30, longest = 1280)
}

/** One per process: the native library loads once. */
internal class CallEngine(context: Context) {
    val egl: EglBase = EglBase.create()
    val factory: PeerConnectionFactory

    init {
        PeerConnectionFactory.initialize(
            PeerConnectionFactory.InitializationOptions.builder(context)
                .setFieldTrials("WebRTC-ForcePlayoutDelay/min_ms:0,max_ms:60/")
                .createInitializationOptions()
        )
        val audio = JavaAudioDeviceModule.builder(context)
            .setUseHardwareAcousticEchoCanceler(JavaAudioDeviceModule.isBuiltInAcousticEchoCancelerSupported())
            .setUseHardwareNoiseSuppressor(JavaAudioDeviceModule.isBuiltInNoiseSuppressorSupported())
            .createAudioDeviceModule()
        factory = PeerConnectionFactory.builder()
            // Its monitor ties every socket to one network, which Android refuses beside a VPN such as Tailscale: then no
            // address is left to call. Untied sockets take the same ways as every other connection of the app.
            .setOptions(PeerConnectionFactory.Options().apply {
                disableNetworkMonitor = true
                networkIgnoreMask = LOOPBACK // what no options would mean
            })
            .setAudioDeviceModule(audio)
            .setVideoEncoderFactory(DefaultVideoEncoderFactory(egl.eglBaseContext, true, true))
            .setVideoDecoderFactory(DefaultVideoDecoderFactory(egl.eglBaseContext))
            .createPeerConnectionFactory()
        audio.release() // the factory holds it
    }
}

/** Every step runs after the one before, on this call's own thread. */
internal class CallPeer(
    private val engine: CallEngine,
    /** To be handed to the other side, in this order. */
    private val send: (CallSignal) -> Unit,
    /** The tracks of the other side, by line. */
    private val tracks: (List<MediaStreamTrack?>) -> Unit,
    /** True: connected; false: failed. */
    private val connection: (Boolean) -> Unit,
    /** With `internet` on: the STUN/TURN servers of R6/R24. */
    iceServers: List<PeerConnection.IceServer> = emptyList()
) {
    private val steps = Executors.newSingleThreadExecutor { Thread(it, "nearby-call-peer").apply { isDaemon = true } }
    private val local = arrayOfNulls<MediaStreamTrack>(3)
    private val early = mutableListOf<IceCandidate>()

    /** Asked for once: asking again would end the tracks that are shown. */
    private var lines: List<RtpTransceiver> = emptyList()
    private var described = false

    @Volatile
    private var closed = false

    private val pc: PeerConnection = engine.factory.createPeerConnection(
        PeerConnection.RTCConfiguration(iceServers).apply {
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
            override fun onDataChannel(channel: org.webrtc.DataChannel) = Unit
            override fun onRenegotiationNeeded() = Unit
        }
    ) ?: throw IllegalStateException("No connection")

    /** The caller, once the call is taken. */
    fun offer() = next {
        val init = RtpTransceiver.RtpTransceiverInit(RtpTransceiver.RtpTransceiverDirection.SEND_RECV)
        for (type in listOf(MediaStreamTrack.MediaType.MEDIA_TYPE_AUDIO, MediaStreamTrack.MediaType.MEDIA_TYPE_VIDEO, MediaStreamTrack.MediaType.MEDIA_TYPE_VIDEO)) {
            pc.addTransceiver(type, init)
        }
        lines = pc.transceivers
        prepare()
        describe(create { pc.createOffer(it, MediaConstraints()) })
    }

    fun take(signal: CallSignal) = next {
        when (signal) {
            is CallSignal.Ice -> {
                val candidate = IceCandidate(signal.mid, signal.line, signal.c)
                if (described) pc.addIceCandidate(candidate) else early.add(candidate)
            }
            is CallSignal.Sdp -> {
                val type = if (signal.type == "offer") SessionDescription.Type.OFFER else SessionDescription.Type.ANSWER
                set { pc.setRemoteDescription(it, SessionDescription(type, signal.sdp)) }
                described = true
                if (type == SessionDescription.Type.OFFER) {
                    lines = pc.transceivers
                    lines.forEach { it.direction = RtpTransceiver.RtpTransceiverDirection.SEND_RECV }
                    prepare()
                    describe(create { pc.createAnswer(it, MediaConstraints()) })
                }
                early.forEach { pc.addIceCandidate(it) }
                early.clear()
                tracks(lines.map { it.receiver.track() })
            }
        }
    }

    /** What is sent on a line from now on; null sends nothing. */
    fun set(line: Int, track: MediaStreamTrack?) = next {
        local[line] = track
        lines.getOrNull(line)?.sender?.setTrack(track, false)
    }

    /** Applies low-latency live screen sender tuning for [lan] or [relay] routes. */
    fun tune(line: Int, live: Boolean, lan: Boolean = false, relay: String = "", width: Int = 0) = next {
        if (!live) return@next
        val sender = lines.getOrNull(line)?.sender ?: return@next
        val target = liveVideoTune(lan, relay)
        val params = sender.parameters
        params.degradationPreference = RtpParameters.DegradationPreference.MAINTAIN_FRAMERATE
        params.encodings.firstOrNull()?.let {
            it.maxBitrateBps = target.maxBitrateBps
            it.maxFramerate = target.maxFramerate
            it.scaleResolutionDownBy = if (target.maxWidth != null && width > target.maxWidth) {
                width.toDouble() / target.maxWidth
            } else {
                1.0
            }
        }
        sender.parameters = params
        if (target.minBitrateBps != null && target.startBitrateBps != null && target.maxPcBitrateBps != null) {
            pc.setBitrate(target.minBitrateBps, target.startBitrateBps, target.maxPcBitrateBps)
        }
    }

    private var delayBefore = 0.0
    private var emittedBefore = 0.0

    /** What the sender did with the pictures, without names or addresses, for the app's log. */
    fun sent(done: (String) -> Unit) {
        if (closed) return
        pc.getStats { report ->
            val m = report.statsMap.values.firstOrNull { it.type == "outbound-rtp" && it.members["kind"] == "video" && it.members["framesPerSecond"] != null }?.members
            if (m != null) done(
                "${m["encoderImplementation"]}, ${m["frameWidth"]}x${m["frameHeight"]}, ${m["framesPerSecond"]} pictures/s, " +
                    "target ${m["targetBitrate"]}, limited by ${m["qualityLimitationReason"]} ${m["qualityLimitationDurations"]}"
            )
        }
    }

    /** Collects current inbound video statistics once without blocking. */
    fun stats(done: (LiveNumbers?) -> Unit) {
        if (closed) { done(null); return }
        pc.getStats { report ->
            var fps = 0
            var dropped = 0L
            var width = 0
            var height = 0
            var delay = 0.0
            var emitted = 0.0
            var rtt = 0.0
            for (stat in report.statsMap.values) {
                val m = stat.members
                when (stat.type) {
                    "inbound-rtp" -> if (m["kind"] == "video") {
                        fps = (m["framesPerSecond"] as? Number)?.toInt() ?: fps
                        dropped = (m["framesDropped"] as? Number)?.toLong() ?: dropped
                        width = (m["frameWidth"] as? Number)?.toInt() ?: width
                        height = (m["frameHeight"] as? Number)?.toInt() ?: height
                        delay = (m["jitterBufferDelay"] as? Number)?.toDouble() ?: delay
                        emitted = (m["jitterBufferEmittedCount"] as? Number)?.toDouble() ?: emitted
                    }
                    "candidate-pair" -> if (m["state"] == "succeeded") {
                        rtt = (m["currentRoundTripTime"] as? Number)?.toDouble() ?: rtt
                    }
                }
            }
            // Since the last look: an average over the whole session would hide what happens now.
            val shown = emitted - emittedBefore
            val ms = if (shown > 0.0) ((delay - delayBefore) / shown * 1000.0).toInt() else (rtt * 1000.0).toInt()
            delayBefore = delay
            emittedBefore = emitted
            done(LiveNumbers(fps, ms, dropped, width, height, (rtt * 1000.0).toInt(), relayOf(report.statsMap.mapValues { it.value.type to it.value.members })))
        }
    }

    /** [done] runs after the connection is gone, so that what it held may be freed. */
    fun close(done: () -> Unit = {}) {
        closed = true
        steps.execute {
            runCatching { pc.dispose() }.onFailure { AppLog.w("Call", "Closing failed: ${it.javaClass.simpleName}") }
            done()
        }
        steps.shutdown()
    }

    private fun prepare() {
        fun profile(codec: RtpCapabilities.CodecCapability) = codec.parameters["profile-level-id"].orEmpty()
        val codecs = preferredCodecs(
            engine.factory.getRtpReceiverCapabilities(MediaStreamTrack.MediaType.MEDIA_TYPE_VIDEO).codecs,
            { it.mimeType }, ::profile
        )
        for (line in listOf(CAM_LINE, SCREEN_LINE)) if (codecs.isNotEmpty()) lines.getOrNull(line)?.setCodecPreferences(codecs)
        lines.forEachIndexed { line, it -> it.sender.setTrack(local.getOrNull(line), false) }
    }

    private fun describe(description: SessionDescription) {
        set { pc.setLocalDescription(it, description) }
        if (!closed) send(CallSignal.Sdp(description.type.canonicalForm(), description.description))
    }

    private fun next(work: () -> Unit) {
        if (closed) return
        steps.execute {
            if (closed) return@execute
            try {
                work()
            } catch (e: Exception) {
                AppLog.w("Call", "The connection failed: $e")
                if (!closed) connection(false)
            }
        }
    }

    private fun create(start: (SdpObserver) -> Unit): SessionDescription = await(start) ?: throw IllegalStateException("No description")

    private fun set(start: (SdpObserver) -> Unit) {
        await(start)
    }

    private fun await(start: (SdpObserver) -> Unit): SessionDescription? {
        val done = CountDownLatch(1)
        var made: SessionDescription? = null
        var wrong: String? = null
        start(object : SdpObserver {
            override fun onCreateSuccess(description: SessionDescription) { made = description; done.countDown() }
            override fun onSetSuccess() = done.countDown()
            override fun onCreateFailure(error: String) { wrong = error; done.countDown() }
            override fun onSetFailure(error: String) { wrong = error; done.countDown() }
        })
        if (!done.await(STEP_S, TimeUnit.SECONDS)) throw IllegalStateException("No answer from WebRTC")
        wrong?.let { throw IllegalStateException(it) }
        return made
    }
}
