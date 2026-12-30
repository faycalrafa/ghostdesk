package com.ghostdesk.android.call

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.widget.Toast
import androidx.core.content.ContextCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.master.TurnCred
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.nearbyPlain
import java.util.concurrent.Executors
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import org.webrtc.AudioSource
import org.webrtc.AudioTrack
import org.webrtc.Camera2Enumerator
import org.webrtc.CameraVideoCapturer
import org.webrtc.MediaConstraints
import org.webrtc.MediaStreamTrack
import org.webrtc.PeerConnection
import org.webrtc.SurfaceTextureHelper
import org.webrtc.VideoSource
import org.webrtc.VideoTrack

private const val TICK_MS = 200L

/** What the screens show of the call beside its [CallState]. */
data class CallView(
    val mic: Boolean = false, val cam: Boolean = false, val own: VideoTrack? = null,
    val theirCam: VideoTrack? = null, val theirScreen: VideoTrack? = null,
    /** This phone's screen is shared. */
    val screen: Boolean = false
)

/**
 * The call of this phone, once per process: [CallService] with the microphone, camera, connection, ringing and sound
 * that belong to it. Its own parts run on the main thread.
 */
class CallHub internal constructor(
    private val context: Context, services: NearbyServices, people: CallPeople, private val devices: () -> List<NearbyDevice>,
    card: () -> PersonCard?, reach: CallDatagrams, private val screenBusy: () -> Boolean = { false }
) : NearbyServiceHandler {
    private val main = Handler(Looper.getMainLooper())
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    /** The chat reads and writes files: not on the screen's thread. */
    private val files = Executors.newSingleThreadExecutor { Thread(it, "nearby-call").apply { isDaemon = true } }
    private val kept = object : CallPeople by people {
        override fun line(contact: String, call: String, out: Boolean, ms: Long, why: String) =
            files.execute { people.line(contact, call, out, ms, why) }
    }
    /** Set while there is a way over the Internet: whether it is on, and a knock for a contact. */
    internal var internet: () -> Boolean = { false }
    internal var knock: (String) -> Boolean = { false }

    private val service: CallService = CallService(kept, object : CallLines {
        override fun devices(): List<NearbyDevice> = this@CallHub.devices()
        override fun card() = card()

        override fun want(contact: String) = knock(contact)

        override fun open(device: NearbyDevice, args: JsonObject, tag: Long, failed: (String) -> Unit): String? =
            services.open(device, CALL_SERVICE, args, tag) { channel, why -> if (channel == null) failed(why) }

        override fun bridge(device: String): CallDatagramBridge? = runCatching { CallBridge(reach, device) }
            .onFailure { AppLog.w("Call", "No way through another device: ${it.javaClass.simpleName}") }.getOrNull()
    }, android.os.SystemClock::elapsedRealtime)

    val state: StateFlow<CallState> get() = service.state
    private val shown = MutableStateFlow(CallView())
    val view: StateFlow<CallView> = shown.asStateFlow()

    internal val engine by lazy { CallEngine(context) }
    private var peer: CallPeer? = null
    private var peerCall = ""
    private var seen = 0L
    private var turnAskedMs = 0L
    private var micSource: AudioSource? = null
    private var mic: AudioTrack? = null
    private var camSource: VideoSource? = null
    private var cam: VideoTrack? = null
    private var capturer: CameraVideoCapturer? = null
    private var helper: SurfaceTextureHelper? = null
    private val sound = CallSound(context)
    private val ringer = CallRinger(context)
    private var last = CallState()
    private val notices = CallNotices(context)
    private val screenShare: ScreenShare = ScreenShare(
        context, { engine },
        { track ->
            peer?.set(SCREEN_LINE, track?.track)
            val relay = relayOf(state.value.device)
            if (track != null && relay.isNotEmpty()) peer?.tune(SCREEN_LINE, live = true, relay = relay, width = track.width)
        },
        { close -> if (peer == null) close() else main.postDelayed(close, 500) }, ::tell, ::say, {}
    )

    /** The foreground service must have the projection type now. */
    internal val projecting: Boolean get() = screenShare.projecting

    /* ---- the service ---- */

    override val name = CALL_SERVICE
    override val requiresFast = true
    override fun judge(ask: NearbyServiceAsk) = service.judge(ask)
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) = service.opened(ChannelCallWire(channel), ask)

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON) return
        val message = runCatching { Json.parseToJsonElement(String(data)) as? JsonObject }.getOrNull() ?: return
        service.packet(ChannelCallWire(channel), message)
    }

    override fun onClose(channel: NearbyChannel, reason: String) = service.closed(ChannelCallWire(channel), reason)

    internal fun datagram(from: String, data: ByteArray) = service.datagram(from, data)

    init {
        scope.launch { service.state.collect(::follow) }
        scope.launch {
            while (true) {
                delay(TICK_MS)
                if (service.state.value.phase != CallPhase.IDLE) service.tick()
            }
        }
    }

    /* ---- the owner; main thread ---- */

    /** Calls [contact]; [wrong] gets why nothing rings. */
    fun call(contact: String, wrong: (String) -> Unit) {
        files.execute {
            askTurn()
            val problem = service.start(contact)
            main.post { if (problem != null) wrong(problem) else CallForegroundService.start(context) }
        }
    }

    fun answer() {
        if (service.take()) CallForegroundService.start(context)
    }

    fun ask(what: String): Boolean = service.ask(what)
    fun say(what: String, yes: Boolean): Boolean = service.say(what, yes)
    fun agreeing(what: String) = service.agreeing(what)
    fun stopControl(): Boolean = service.stopWhat("control")

    /** Any thread: see [CallService.controls]. */
    fun controls(device: String): Boolean = service.controls(device)

    /** Android's consent came: [then] runs once the screen is shared. */
    fun share(data: Intent, then: () -> Unit = {}) {
        if (screenBusy()) {
            say("This screen is shared already.")
            return
        }
        if (!state.value.live || !screenShare.prepare(data, "screen", then)) return
        CallForegroundService.start(context)
    }

    /** From the foreground service, which now has the type that Android wants. */
    internal fun projectionReady() {
        screenShare.projectionReady(
            onStop = { stopShare(); say("Sharing ended.") },
            onStarted = { notices.controlled(null); shown.value = shown.value.copy(screen = true) }
        )
    }

    internal fun projectionFailed() = screenShare.projectionFailed()

    fun stopShare() {
        if (!screenShare.stop()) return
        notices.controlled(null)
        shown.value = shown.value.copy(screen = false)
        CallForegroundService.start(context)
    }

    internal fun isPhone(device: String) = devices().find { it.id == device }?.type == "phone"


    fun hangUp() = service.hangUp()

    fun toggleMic() {
        val track = mic
        if (track == null) takeMic() else {
            track.setEnabled(!shown.value.mic) // sends silence; the microphone stays open
            shown.value = shown.value.copy(mic = !shown.value.mic)
        }
        tell()
        CallForegroundService.start(context)
    }

    fun toggleCam() {
        if (cam != null) stopCam() else takeCam()
        tell()
        sound.route(shown.value.cam, state.value.theirs)
        CallForegroundService.start(context)
    }

    fun switchCamera() {
        capturer?.switchCamera(null)
    }

    /** For the pictures. */
    internal val eglContext get() = engine.egl.eglBaseContext

    /* ---- following the state ---- */

    private fun say(words: String) = main.post { Toast.makeText(context, words, Toast.LENGTH_LONG).show() }

    private fun allowed(permission: String) =
        ContextCompat.checkSelfPermission(context, permission) == PackageManager.PERMISSION_GRANTED

    private fun relayOf(device: String) = devices().find { it.id == device }?.routes?.firstOrNull()?.relay.orEmpty()
    private fun turnCreds(): List<TurnCred> = runCatching { NearbyHub.net.masters.turnCredentials() }.getOrDefault(emptyList())
    private fun inTunnel(): Boolean = runCatching { NearbyHub.net.relay.snapshot().tunnel }.getOrDefault(false)
    private fun hasTurn(): Boolean = runCatching { NearbyHub.net.masters.hasTurnRelay() }.getOrDefault(false)
    private fun askTurn() {
        if (!internet()) return
        turnAskedMs = SystemClock.elapsedRealtime()
        runCatching { NearbyHub.net.masters.wantTurn() }
    }

    internal fun iceServers(): List<PeerConnection.IceServer> =
        if (internet()) com.ghostdesk.android.call.iceServers(turnCreds(), inTunnel()) else emptyList()

    private fun follow(state: CallState) {
        val before = last
        last = state
        ringer.show(state)
        notices.show(state, NearbyHub.onScreen, isPhone(state.device))
        if (state.phase == CallPhase.RINGING_IN && before.phase == CallPhase.IDLE) askTurn()
        if (state.phase != CallPhase.IDLE && before.phase == CallPhase.IDLE && !state.incoming) quiet()
        if (state.phase == CallPhase.OPEN && before.phase == CallPhase.RINGING_IN) quiet()
        if (state.live && !before.live) {
            sound.start(shown.value.cam, state.theirs)
            if (allowed(Manifest.permission.RECORD_AUDIO)) takeMic() else say("The microphone is not allowed.")
            tell()
        }
        if (state.phase == CallPhase.OPEN && peerCall != state.id) connect(state)
        if (state.phase == CallPhase.OPEN && peer != null) flushSignals(state)
        if (state.live && (state.theirs != before.theirs || state.phase != before.phase)) {
            sound.route(shown.value.cam, state.theirs)
        }
        if (state.refused > before.refused) say("${nearbyPlain(state.name)} did not allow it.")
        if (state.stops > before.stops) stopShare()
        if (state.phase == CallPhase.IDLE && before.phase != CallPhase.IDLE) {
            val words = callEndWords(state.why, nearbyPlain(state.name), before.incoming, false)
            if (words.isNotEmpty()) say(words)
            finish()
        }
    }

    private fun flushSignals(state: CallState) {
        for ((n, signal) in state.signals) if (n > seen) {
            seen = n
            peer?.take(signal)
        }
    }

    /** The walkie-talkie and a voice message give up the microphone. */
    private fun quiet() {
        NearbyHub.walkie.leave()
        NearbyHub.inChat {
            NearbyHub.voice.finish(false)
            NearbyHub.voice.stop()
        }
    }

    private fun connect(state: CallState) {
        peerCall = state.id
        if (internet() && !inTunnel() && hasTurn() && turnCreds().isEmpty()) {
            val askedAt = if (turnAskedMs > 0L) turnAskedMs else { askTurn(); turnAskedMs }
            val waitMs = (TURN_WAIT_MS - (SystemClock.elapsedRealtime() - askedAt)).coerceIn(0L, TURN_WAIT_MS)
            if (waitMs > 0L) {
                files.execute {
                    awaitTurn(::turnCreds, { !internet() || inTunnel() || !hasTurn() }, waitMs)
                    main.post { if (peerCall == state.id && last.phase == CallPhase.OPEN) openPeer(last, iceServers()) }
                }
                return
            }
        }
        openPeer(state, iceServers())
    }

    private fun openPeer(state: CallState, ice: List<PeerConnection.IceServer>) {
        var connected = false
        try {
            val made = CallPeer(
                engine, send = { service.signal(it) }, iceServers = ice,
                tracks = { next -> main.post { theirs(next) } },
                connection = { ok ->
                    main.post {
                        if (ok) connected = true else {
                            say(callEndWords(if (connected) "connection" else "unreachable", nearbyPlain(state.name), false))
                            hangUp()
                        }
                    }
                }
            )
            peer = made
            mic?.let { made.set(MIC_LINE, it) }
            cam?.let { made.set(CAM_LINE, it) }
            screenShare.current?.let {
                made.set(SCREEN_LINE, it.track)
                val relay = relayOf(state.device)
                if (relay.isNotEmpty()) made.tune(SCREEN_LINE, live = true, relay = relay, width = it.width)
            }
            // In a call the caller offers.
            if (!state.incoming) made.offer()
            flushSignals(state)
        } catch (e: Exception) {
            AppLog.e("Call", "The connection cannot be made: $e")
            hangUp()
        }
    }

    private fun theirs(tracks: List<MediaStreamTrack?>) {
        if (peer == null) return
        shown.value = shown.value.copy(
            theirCam = tracks.getOrNull(CAM_LINE) as? VideoTrack, theirScreen = tracks.getOrNull(SCREEN_LINE) as? VideoTrack
        )
    }

    private fun tell(): Unit = service.media(
        CallMedia(shown.value.mic, shown.value.cam, screenShare.active, screenShare.width, screenShare.height,
            if (screenShare.active) screenShare.what.ifEmpty { "screen" } else "")
    )

    private fun takeMic() {
        if (mic != null || !allowed(Manifest.permission.RECORD_AUDIO)) return say("The microphone is not allowed.").let {}
        try {
            val source = engine.factory.createAudioSource(MediaConstraints())
            val track = engine.factory.createAudioTrack("mic", source)
            micSource = source
            mic = track
            peer?.set(MIC_LINE, track)
            shown.value = shown.value.copy(mic = true)
        } catch (e: Exception) {
            AppLog.w("Call", "The microphone cannot be used: ${e.javaClass.simpleName}")
            say("The microphone cannot be used.")
        }
    }

    private fun takeCam() {
        if (!state.value.live || !allowed(Manifest.permission.CAMERA)) return
        try {
            val cameras = Camera2Enumerator(context)
            val first = cameras.deviceNames.sortedByDescending(cameras::isFrontFacing).firstOrNull()
                ?: return say("The camera cannot be used.").let {}
            val next = cameras.createCapturer(first, null)
            val texture = SurfaceTextureHelper.create("call-camera", engine.egl.eglBaseContext)
            val source = engine.factory.createVideoSource(false)
            next.initialize(texture, context, source.capturerObserver)
            next.startCapture(1280, 720, 30)
            val track = engine.factory.createVideoTrack("cam", source)
            capturer = next
            helper = texture
            camSource = source
            cam = track
            peer?.set(CAM_LINE, track)
            shown.value = shown.value.copy(cam = true, own = track)
        } catch (e: Exception) {
            AppLog.w("Call", "The camera cannot be used: ${e.javaClass.simpleName}")
            say("The camera cannot be used.")
        }
    }

    private fun stopCam() {
        peer?.set(CAM_LINE, null)
        shown.value = shown.value.copy(cam = false, own = null)
        val capture = capturer
        val track = cam
        val source = camSource
        val texture = helper
        capturer = null
        cam = null
        camSource = null
        helper = null
        val free = {
            runCatching {
                capture?.stopCapture()
                capture?.dispose()
                track?.dispose()
                source?.dispose()
                texture?.dispose()
            }.onFailure { AppLog.w("Call", "The camera did not close: ${it.javaClass.simpleName}") }
        }
        // After the sender let go of the track.
        peer?.let { p -> main.postDelayed({ free() }, 500) } ?: free()
    }

    private fun finish() {
        val shared = screenShare.release()
        notices.controlled(null)
        CallForegroundService.stop()
        val connection = peer
        peer = null
        peerCall = ""
        turnAskedMs = 0L
        seen = last.seq
        val track = mic
        val source = micSource
        mic = null
        micSource = null
        if (cam != null) stopCam()
        shown.value = CallView()
        val free = {
            runCatching {
                track?.dispose()
                source?.dispose()
                shared?.close()
            }
            Unit
        }
        connection?.close { main.post(free) } ?: free()
        sound.end()
    }
}
