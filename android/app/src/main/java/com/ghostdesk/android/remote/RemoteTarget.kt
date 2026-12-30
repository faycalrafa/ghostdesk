package com.ghostdesk.android.remote

import android.annotation.SuppressLint
import android.app.KeyguardManager
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.res.Configuration
import android.media.AudioManager
import android.net.Uri
import android.view.KeyEvent
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyPlain
import java.nio.ByteBuffer
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* This phone as the target of `remote` (C5): who may control it and what each packet does, as gd_remote.c. */

private const val HOLD_MS = 1000L
private const val SWEEP_MS = 250L
private const val CONTROLLERS_MAX = 4
private const val GUARD_EVERY_MS = 250L

private val watcher = ScheduledThreadPoolExecutor(1) { Thread(it, "remote-grant").apply { isDaemon = true } }.apply {
    removeOnCancelPolicy = true
    setKeepAliveTime(10, TimeUnit.SECONDS)
    allowCoreThreadTimeOut(true)
}

/** What needs the accessibility service. */
interface RemoteHands {
    /** Arrows, OK, back, home and recent apps. */
    fun action(a: RemoteAction)
    fun key(domCode: String, own: Boolean)

    /** Returns how many characters were not typed. A password field takes text only from an [own] device. */
    fun text(s: String, own: Boolean): Int
    fun move(dx: Int, dy: Int)
    fun button(i: Int, down: Boolean)
    fun scroll(dx: Int, dy: Int, own: Boolean)

    /** A finger on the screen at [x], [y], parts of 65 535 of it; [phase] 0 move, 1 down, 2 up. */
    fun point(phase: Int, x: Int, y: Int)

    /** True while a friend could reach GhostDesk itself, see [guardsGhostDesk]. */
    fun guarded(): Boolean = false

    /** True while this phone asks its owner about the microphone or camera, see [remoteMayDo]. */
    fun consenting(): Boolean = false

    /** Forgets a held button without a gesture, lifts the finger of [point], and takes the pointer away. */
    fun cancel()
}

/** Volume and media keys, which need no service. */
fun interface RemoteSound {
    fun press(a: RemoteAction)
}

/** One decoded packet. */
sealed interface RemoteEvent {
    data class Action(val code: Int, val down: Boolean) : RemoteEvent
    data class Move(val dx: Int, val dy: Int) : RemoteEvent
    data class Button(val i: Int, val down: Boolean) : RemoteEvent
    data class Scroll(val dx: Int, val dy: Int) : RemoteEvent
    data class Text(val text: String) : RemoteEvent
    data class Point(val phase: Int, val x: Int, val y: Int) : RemoteEvent
    data class Key(val domCode: String, val mods: Int, val down: Boolean) : RemoteEvent
    data object Pad : RemoteEvent
    data object Ignored : RemoteEvent
}

/** Null for a packet that ends the channel; the same rules as gd_remote_wire.c. */
fun remoteEvent(kind: Int, d: ByteArray): RemoteEvent? {
    fun flag(i: Int) = d[i].toInt() == 0 || d[i].toInt() == 1
    fun pair(): Pair<Int, Int> = ByteBuffer.wrap(d).let { it.short.toInt() to it.short.toInt() }
    return when (kind) {
        RemoteWire.ACTION -> if (d.size != 2 || !flag(1)) null else {
            if (d[0] in 1..19) RemoteEvent.Action(d[0].toInt(), d[1].toInt() == 1) else RemoteEvent.Ignored
        }
        RemoteWire.MOVE -> if (d.size != 4) null else pair().let { RemoteEvent.Move(it.first, it.second) }
        RemoteWire.SCROLL -> if (d.size != 4) null else pair().let { RemoteEvent.Scroll(it.first, it.second) }
        RemoteWire.BUTTON -> if (d.size != 2 || d[0] !in 0..2 || !flag(1)) null
        else RemoteEvent.Button(d[0].toInt(), d[1].toInt() == 1)
        RemoteWire.TEXT -> if (d.size !in 1..1024 || d.any { it.toInt() == 0 }) null else try {
            // A new decoder reports bad input instead of replacing it.
            RemoteEvent.Text(Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(d)).toString())
        } catch (_: CharacterCodingException) {
            null
        }
        RemoteWire.KEY -> if (d.size !in 3..26 || !flag(0) || d[1] !in 0..15 || d.drop(2).any { it !in 0x21..0x7e }) null
        else RemoteEvent.Key(String(d, 2, d.size - 2, Charsets.US_ASCII), d[1].toInt(), d[0].toInt() == 1)
        RemoteWire.POINT -> if (d.size != 5 || d[0] !in 0..2) null else ByteBuffer.wrap(d, 1, 4).let {
            RemoteEvent.Point(d[0].toInt(), it.short.toInt() and 0xFFFF, it.short.toInt() and 0xFFFF)
        }
        RemoteWire.PAD_CONNECT ->
            if (d.size == 2 && d[0].toInt() == kind && d[1] in 1..2) RemoteEvent.Pad else null
        RemoteWire.PAD_STATE -> if (d.size == 17 && d[0].toInt() == kind) RemoteEvent.Pad else null
        RemoteWire.PAD_DISCONNECT -> if (d.size == 1 && d[0].toInt() == kind) RemoteEvent.Pad else null
        else -> RemoteEvent.Ignored
    }
}

/** What one controlling device holds and was told. It acts only until [end]. */
class RemoteSession(
    private val own: Boolean, private val hands: () -> RemoteHands?, private val sound: RemoteSound,
    private val locked: () -> Boolean, private val clock: () -> Long, private val tell: (JsonObject) -> Unit
) {
    /** When each held key or button was last repeated: silent for 1 s, it counts as released. */
    private val held = HashMap<String, Long>()
    private val told = HashSet<String>()
    private var ended = false

    @Volatile
    private var stopped = false

    /** Nothing more is done. Takes no lock: the main thread calls it, which a packet may be waiting for. */
    fun stop() {
        stopped = true
    }

    /** False for a packet that ends the channel. */
    @Synchronized
    fun packet(kind: Int, data: ByteArray): Boolean {
        if (ended || stopped) return true
        val event = remoteEvent(kind, data) ?: return false
        expire()
        when (event) {
            is RemoteEvent.Action -> action(event)
            is RemoteEvent.Move -> withHands(event) { it.move(event.dx, event.dy) }
            is RemoteEvent.Scroll -> withHands(event) { it.scroll(event.dx, event.dy, own) }
            is RemoteEvent.Button -> {
                val name = "b${event.i}"
                val changed = if (event.down) held.put(name, clock()) == null else held.remove(name) != null
                if (changed) withHands(event) { it.button(event.i, event.down) }
            }
            is RemoteEvent.Text -> withHands(event) { untyped(it.text(event.text, own)) }
            is RemoteEvent.Key -> {
                val name = "k${event.domCode}"
                val pressed = if (event.down) held.put(name, clock()) == null else false.also { held.remove(name) }
                // Shortcuts have no meaning here.
                if (pressed && event.mods and RemoteWire.SHIFT.inv() == 0) withHands(event) { it.key(event.domCode, own) }
            }
            is RemoteEvent.Point -> point(event)
            RemoteEvent.Pad -> need("bluetooth")
            RemoteEvent.Ignored -> Unit
        }
        return true
    }

    @Synchronized
    fun end() {
        if (ended) return
        ended = true
        held.clear()
        hands()?.cancel()
    }

    private fun expire() {
        val late = held.filterValues { clock() - it >= HOLD_MS }.keys.toList()
        late.forEach { held.remove(it) }
        // A button that was not repeated must not end in a gesture.
        if (late.any { it.startsWith("b") || it == "p" }) hands()?.cancel()
    }

    /** The finger is held as a button is; a repeated press or a move keeps it down. */
    private fun point(event: RemoteEvent.Point) {
        when (event.phase) {
            1 -> held["p"] = clock()
            2 -> if (held.remove("p") == null) return
            else -> if ("p" in held) held["p"] = clock()
        }
        withHands(event) { it.point(event.phase, event.x, event.y) }
    }

    private fun action(event: RemoteEvent.Action) {
        val a = RemoteAction.entries.first { it.code == event.code }
        val name = "a${a.code}"
        if (!event.down) return held.remove(name).let { }
        // Home is sent once; every other key acts when it goes down, not on each repeat.
        if (a != RemoteAction.HOME && held.put(name, clock()) != null) return
        when (a) {
            RemoteAction.VOLUME_UP, RemoteAction.VOLUME_DOWN, RemoteAction.MUTE, RemoteAction.PLAY_PAUSE,
            RemoteAction.NEXT, RemoteAction.PREVIOUS, RemoteAction.STOP, RemoteAction.FORWARD,
            RemoteAction.REWIND -> sound.press(a)
            RemoteAction.MENU, RemoteAction.POWER -> Unit
            else -> withHands(event) { it.action(a) }
        }
    }

    private var guardedAtMs: Long? = null
    private var guardedThen = false

    /**
     * Reading every window of the phone takes long, so within one movement of the finger it is done once in 250 ms.
     * Each press is looked at anew: a press that slides onto something guarded is lifted by then.
     */
    private fun guardedNow(event: RemoteEvent, hands: RemoteHands): Boolean {
        val now = clock()
        val moving = event is RemoteEvent.Point && event.phase == 0
        if (moving && guardedAtMs?.let { now - it < GUARD_EVERY_MS } == true) return guardedThen
        guardedThen = hands.guarded()
        guardedAtMs = now
        return guardedThen
    }

    /**
     * Only the owner's own devices may touch a locked phone, or a friend could try its code, and only they may work
     * GhostDesk itself, or a friend could answer its prompts. Consent for the microphone or camera takes a touch here.
     */
    private fun withHands(event: RemoteEvent, use: (RemoteHands) -> Unit) {
        val now = hands() ?: return need("accessibility")
        if (!own && locked()) return
        if (!remoteMayDo(event, own, now.consenting()) { guardedNow(event, now) }) {
            if (event is RemoteEvent.Text) untyped(event.text.codePointCount(0, event.text.length))
            // A button pressed outside must not end in a gesture here.
            if (event is RemoteEvent.Button && !event.down || event is RemoteEvent.Point) now.cancel()
            return
        }
        use(now)
    }

    private fun untyped(count: Int) {
        if (count > 0) tell(buildJsonObject { put("t", "untyped"); put("count", count) })
    }

    private fun need(what: String) {
        if (told.add(what)) tell(buildJsonObject { put("t", "need"); put("what", what) })
    }
}

/** The incoming side of the service `remote`; [RemoteLinks] passes it what others ask. */
class RemoteTarget(
    private val paired: (String) -> Boolean, private val friend: (String) -> NearbyFriend?,
    private val hands: () -> RemoteHands?, private val sound: RemoteSound, private val locked: () -> Boolean,
    private val form: () -> String, private val notice: RemoteNotice,
    private val clock: () -> Long = { System.nanoTime() / 1_000_000 },
    /** Allowed in a call now (R9): asked before the own rule, and again while such a channel is open. */
    private val granted: (String) -> Boolean = { false }
) : NearbyServiceHandler {
    override val name = REMOTE_SERVICE

    private class Controller(val channel: NearbyChannel, val session: RemoteSession, val byCall: Boolean)

    private val controllers = ConcurrentHashMap<String, Controller>()
    private var watching: ScheduledFuture<*>? = null

    /** Ends what a call let in and no longer does. */
    fun sweep() {
        controllers.values.filter { it.byCall && !granted(it.channel.peer) }.forEach {
            it.session.stop()
            it.channel.close("permission")
        }
    }

    @Synchronized
    private fun watch() {
        val needed = controllers.values.any { it.byCall }
        if (needed && watching == null) {
            watching = watcher.scheduleWithFixedDelay(::sweep, SWEEP_MS, SWEEP_MS, TimeUnit.MILLISECONDS)
        } else if (!needed) {
            watching?.cancel(false)
            watching = null
        }
    }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        val use = (ask.args["use"] as? JsonPrimitive)?.content
        val called = granted(ask.id)
        return when {
            ask.relation == NearbyRelation.STRANGER && !called -> NearbyVerdict.TurnAway("unpaired")
            use != "remote" && use != "gamepad" -> NearbyVerdict.TurnAway("invalid")
            called -> NearbyVerdict.LetIn(answerArgs(ask))
            ask.relation == NearbyRelation.OWN || friend(ask.id)?.remote == true -> NearbyVerdict.LetIn(answerArgs(ask))
            else -> NearbyVerdict.AskOwner
        }
    }

    override fun answerArgs(ask: NearbyServiceAsk): JsonObject = buildJsonObject {
        put("form", form())
        put("text", true)
        put("pointer", true)
        put("nav", true)
        put("gamepad", false)
        put("point", hands() != null)
    }

    /** Checked again: the pairing or the friendship may be gone since [judge]. */
    fun admits(ask: NearbyServiceAsk): Boolean = granted(ask.id) || when (ask.relation) {
        NearbyRelation.OWN -> paired(ask.id)
        NearbyRelation.FRIEND -> friend(ask.id) != null
        NearbyRelation.STRANGER -> false
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (!admits(ask)) return channel.close("permission")
        if (controllers.size >= CONTROLLERS_MAX) return channel.close("full")
        val session = RemoteSession(ask.relation == NearbyRelation.OWN, hands, sound, locked, clock) { channel.send(it) }
        controllers[channel.id] = Controller(channel, session, granted(ask.id))
        watch()
        notice.show(channel.id, nearbyPlain(ask.name))
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        val controller = controllers[channel.id] ?: return
        if (!channel.open.value) return
        if (!controller.session.packet(kind, data)) {
            controller.session.end()
            channel.close("invalid")
        }
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        controllers.remove(channel.id)?.session?.end()
        watch()
        notice.hide(channel.id)
    }

    /** The owner's "Stop". */
    fun stop(id: String) {
        val controller = controllers[id] ?: return notice.hide(id)
        controller.session.stop()
        controller.channel.close("ended")
    }
}

/** "<name> controls this device", while it does. */
interface RemoteNotice {
    fun show(id: String, name: String)
    fun hide(id: String)
}

private const val NOTICE_CHANNEL = "ghostdesk_remote"
private const val NOTICE_ID = 4208
private const val STOP = "com.ghostdesk.android.remote.STOP"

private class RemoteNotification(private val context: Context) : RemoteNotice {
    private val manager = context.getSystemService(NotificationManager::class.java)

    override fun show(id: String, name: String) = attempt {
        manager.createNotificationChannel(
            NotificationChannel(NOTICE_CHANNEL, "Remote control", NotificationManager.IMPORTANCE_HIGH)
        )
        val stop = PendingIntent.getBroadcast(
            context, 0, Intent(STOP, Uri.fromParts("remote", id, null)).setPackage(context.packageName),
            PendingIntent.FLAG_IMMUTABLE
        )
        val notification = NotificationCompat.Builder(context, NOTICE_CHANNEL)
            .setSmallIcon(android.R.drawable.stat_sys_warning)
            .setContentTitle("$name controls this device")
            .setOngoing(true)
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .addAction(0, "Stop", stop)
            .build()
        manager.notify(id, NOTICE_ID, notification)
    }

    override fun hide(id: String) = attempt { manager.cancel(id, NOTICE_ID) }

    private fun attempt(block: () -> Unit) {
        try {
            block()
        } catch (e: Exception) {
            AppLog.w("Remote", "A notification could not be shown: $e")
        }
    }
}

/** The target of this phone. [context] is the application's. */
@SuppressLint("UnspecifiedRegisterReceiverFlag") // ContextCompat keeps it unexported on every version
fun remoteTarget(
    context: Context, paired: (String) -> Boolean, friend: (String) -> NearbyFriend?, granted: (String) -> Boolean
): RemoteTarget {
    val audio = context.getSystemService(AudioManager::class.java)
    val keyguard = context.getSystemService(KeyguardManager::class.java)
    val target = RemoteTarget(
        paired, friend, { RemoteAccessibilityService.hands() }, { a -> phoneSound(audio, a) },
        { keyguard.isKeyguardLocked },
        {
            val mode = context.resources.configuration.uiMode and Configuration.UI_MODE_TYPE_MASK
            if (mode == Configuration.UI_MODE_TYPE_TELEVISION) "tv" else ""
        },
        RemoteNotification(context), granted = granted
    )
    val stop = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            target.stop(intent.data?.schemeSpecificPart.orEmpty())
        }
    }
    val filter = IntentFilter(STOP).apply { addDataScheme("remote") }
    ContextCompat.registerReceiver(context, stop, filter, ContextCompat.RECEIVER_NOT_EXPORTED)
    return target
}

internal fun phoneSound(audio: AudioManager, a: RemoteAction) {
    fun volume(direction: Int) =
        audio.adjustStreamVolume(AudioManager.STREAM_MUSIC, direction, AudioManager.FLAG_SHOW_UI)
    fun media(code: Int) {
        audio.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_DOWN, code))
        audio.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_UP, code))
    }
    try {
        when (a) {
            RemoteAction.VOLUME_UP -> volume(AudioManager.ADJUST_RAISE)
            RemoteAction.VOLUME_DOWN -> volume(AudioManager.ADJUST_LOWER)
            RemoteAction.MUTE -> volume(AudioManager.ADJUST_TOGGLE_MUTE)
            RemoteAction.PLAY_PAUSE -> media(KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE)
            RemoteAction.NEXT -> media(KeyEvent.KEYCODE_MEDIA_NEXT)
            RemoteAction.PREVIOUS -> media(KeyEvent.KEYCODE_MEDIA_PREVIOUS)
            RemoteAction.STOP -> media(KeyEvent.KEYCODE_MEDIA_STOP)
            RemoteAction.FORWARD -> media(KeyEvent.KEYCODE_MEDIA_FAST_FORWARD)
            RemoteAction.REWIND -> media(KeyEvent.KEYCODE_MEDIA_REWIND)
            else -> Unit
        }
    } catch (e: SecurityException) { // do not disturb
        AppLog.w("Remote", "The volume cannot be changed: $e")
    }
}
