package com.ghostdesk.android.ui.cast

import android.annotation.SuppressLint
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.os.Bundle
import android.view.KeyEvent
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.addCallback
import androidx.activity.compose.setContent
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.lifecycleScope
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.MimeTypes
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.ui.PlayerView
import com.ghostdesk.android.cast.CastShown
import com.ghostdesk.android.cast.castNow
import com.ghostdesk.android.nearby.DirectNetwork
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.tv.isTv
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import java.io.ByteArrayOutputStream
import java.net.URL
import kotlin.math.abs
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private const val STEP_MS = 250L
private const val JUMP_MS = 10_000L
private const val CONTROLS_MS = 4_000L
private const val TV_CONTROLS_MS = 3_000L
private const val RETRY_MS = 2_000L
private const val PICTURE_BYTES = 64 shl 20
private const val PICTURE_PIXELS = 40_000_000L
private const val PICTURE_SIDE = 4096

/** The picture behind [url], at most 40 megapixels; null when it cannot be shown. */
private fun fetchPicture(url: String): Bitmap? = runCatching {
    val connection = DirectNetwork.open(URL(url))
    connection.connectTimeout = 10_000
    connection.readTimeout = 10_000
    val bytes = connection.getInputStream().use { input ->
        val out = ByteArrayOutputStream()
        val buffer = ByteArray(64 * 1024)
        while (out.size() <= PICTURE_BYTES) {
            val n = input.read(buffer)
            if (n < 0) break
            out.write(buffer, 0, n)
        }
        out.toByteArray()
    }
    if (bytes.size > PICTURE_BYTES) return null
    val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)
    if (options.outWidth <= 0 || options.outWidth.toLong() * options.outHeight > PICTURE_PIXELS) return null
    options.inJustDecodeBounds = false
    while (maxOf(options.outWidth, options.outHeight) / options.inSampleSize.coerceAtLeast(1) > PICTURE_SIDE) {
        options.inSampleSize = options.inSampleSize.coerceAtLeast(1) * 2
    }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)
}.getOrNull()

/** Plays what another device casts here, following its clock as the web player does. */
class PlayerActivity : ComponentActivity() {
    private var channel by mutableStateOf("")
    private var picture by mutableStateOf<Bitmap?>(null)
    private var pos by mutableLongStateOf(0L)
    private var controlsUntil by mutableLongStateOf(0L)
    private var controls by mutableIntStateOf(1)

    private var player: ExoPlayer? = null
    private var tv = false
    private var controlFocused = false // the remote is on one of the controls
    private var playing = "" // the channel the player is set up for
    private var broken = ""
    private var direct = false
    private var said = ""
    private var saidAt = 0L
    private var failedAt = 0L

    private val cast get() = NearbyHub.cast

    private fun entry(): CastShown? = cast.shown.value.find { it.channel == channel }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val settings = NearbyHub.settings(this)
        channel = intent.getStringExtra(CHANNEL).orEmpty()
        tv = isTv(this)
        if (entry() == null) return finish()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowCompat.getInsetsController(window, window.decorView).apply {
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            hide(WindowInsetsCompat.Type.systemBars())
        }
        onBackPressedDispatcher.addCallback(this) {
            cast.stopShown(channel)
            finish()
        }
        player = ExoPlayer.Builder(this).build().also { it.addListener(errors) }
        show()
        setContent {
            val prefs by settings.settings.collectAsState()
            GhostDeskTheme(themeMode = prefs.themeMode) {
                CompositionLocalProvider(LocalTv provides tv) { Screen() }
            }
        }
        lifecycleScope.launch {
            while (true) {
                step()
                delay(STEP_MS)
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        val next = intent.getStringExtra(CHANNEL) ?: return
        if (next == channel) return
        cast.stopShown(channel) // one at a time on this screen
        channel = next
        show()
    }

    override fun onDestroy() {
        // Closing the screen ends the cast; a recreation does not.
        if (isFinishing && playing.isNotEmpty()) cast.stopShown(playing)
        player?.release()
        player = null
        route(null)
        super.onDestroy()
    }

    /** A direct network has to be chosen by hand, as for the viewer. */
    private fun route(url: String?) {
        val wanted = url != null && DirectNetwork.reaches(Uri.parse(url).host.orEmpty())
        if (wanted == direct) return
        direct = wanted
        DirectNetwork.bind(this, wanted)
        if (wanted) DirectNetwork.holds.incrementAndGet() else DirectNetwork.holds.decrementAndGet()
    }

    private fun show() {
        val now = entry() ?: return finish()
        playing = now.channel
        broken = ""
        said = ""
        picture = null
        controlsUntil = castNow() + CONTROLS_MS
        route(now.url)
        val p = player ?: return
        p.stop()
        p.clearMediaItems()
        if (now.kind == "image") {
            lifecycleScope.launch {
                val got = withContext(Dispatchers.IO) { fetchPicture(now.url) }
                if (playing != now.channel) return@launch
                picture = got
                if (got == null) broken = "format"
            }
            return
        }
        val item = MediaItem.Builder().setUri(now.url)
        if (now.mime == "application/vnd.apple.mpegurl") item.setMimeType(MimeTypes.APPLICATION_M3U8)
        p.setMediaItem(item.build())
        p.prepare()
    }

    private val errors = object : Player.Listener {
        override fun onPlayerError(error: PlaybackException) {
            val network = error.errorCode in PlaybackException.ERROR_CODE_IO_UNSPECIFIED..
                PlaybackException.ERROR_CODE_IO_BAD_HTTP_STATUS
            broken = if (network) "lost" else "format"
            failedAt = castNow()
        }
    }

    /** One look at the clock: follow it, and say how that goes. */
    private fun step() {
        val now = entry() ?: return finish()
        val p = player ?: return
        val wanted = now.wanted()
        pos = if (now.dur > 0) wanted.coerceIn(0, now.dur) else maxOf(0, wanted)
        controls = if (castNow() < controlsUntil || !now.playing) 1 else 0
        if (broken == "lost" && castNow() - failedAt >= RETRY_MS) {
            broken = ""
            p.prepare()
        }
        if (now.kind != "image" && broken.isEmpty()) follow(p, now, wanted)
        val at = when {
            broken.isNotEmpty() -> broken
            now.kind == "image" -> if (picture != null) "playing" else "loading"
            p.playbackState == Player.STATE_ENDED -> "ended"
            !now.playing -> "paused"
            p.playbackState != Player.STATE_READY -> "loading"
            else -> "playing"
        }
        if (at != said || castNow() - saidAt >= 1_000) {
            said = at
            saidAt = castNow()
            val dur = p.duration.takeIf { it != C.TIME_UNSET && now.kind != "image" } ?: 0
            cast.report(now.channel, at, if (now.kind == "image") 0 else p.currentPosition, dur)
        }
    }

    /** The corrections of `web/cast/cast.js`. */
    private fun follow(p: ExoPlayer, now: CastShown, wanted: Long) {
        val state = p.playbackState
        val diff = wanted - p.currentPosition
        p.playWhenReady = now.playing
        if (!now.playing) {
            if (!now.live && abs(diff) > 300 && (state == Player.STATE_READY || state == Player.STATE_ENDED)) p.seekTo(wanted)
            return
        }
        val over = state == Player.STATE_ENDED && (now.dur <= 0 || wanted >= now.dur - 1_500)
        if (now.live || over || state != Player.STATE_READY && state != Player.STATE_ENDED) return
        val rate = p.playbackParameters.speed
        val next = when {
            abs(diff) > 1_500 -> {
                p.seekTo(wanted)
                1f
            }
            abs(diff) > 300 -> if (diff > 0) 1.05f else 0.95f
            rate > 1f && diff > 50 || rate < 1f && diff < -50 -> rate
            else -> 1f
        }
        if (next != rate) p.setPlaybackSpeed(next)
    }

    private fun toggle() {
        val now = entry() ?: return
        cast.ask(now.channel, if (now.playing) "pause" else "play")
        controlsUntil = castNow() + CONTROLS_MS
    }

    private fun seek(to: Long) {
        val now = entry()?.takeIf { !it.live } ?: return
        cast.ask(now.channel, "seek", maxOf(0, to))
        controlsUntil = castNow() + CONTROLS_MS
    }

    private fun jump(by: Long) = seek((entry()?.wanted() ?: 0) + by)

    // dispatchKeyEvent is Android's own public function; only the library class marks it as restricted.
    @SuppressLint("RestrictedApi")
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (tv && event.keyCode != KeyEvent.KEYCODE_BACK && event.action == KeyEvent.ACTION_DOWN) {
            controlsUntil = castNow() + TV_CONTROLS_MS
            controls = 1
        }
        // On a control, OK and the arrows are its own.
        val own = controlFocused && when (event.keyCode) {
            KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT -> true
            else -> false
        }
        if (own) return super.dispatchKeyEvent(event)
        val action: (() -> Unit) = when (event.keyCode) {
            KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> ::toggle
            KeyEvent.KEYCODE_MEDIA_PLAY -> ({ entry()?.let { cast.ask(it.channel, "play") } })
            KeyEvent.KEYCODE_MEDIA_PAUSE -> ({ entry()?.let { cast.ask(it.channel, "pause") } })
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_MEDIA_REWIND -> ({ jump(-JUMP_MS) })
            KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> ({ jump(JUMP_MS) })
            else -> return super.dispatchKeyEvent(event)
        }
        if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
            action()
            if (tv) controlsUntil = castNow() + TV_CONTROLS_MS
        }
        return true
    }

    @androidx.compose.runtime.Composable
    private fun Screen() {
        val now = cast.shown.value.find { it.channel == channel } ?: return
        var tick by remember { mutableLongStateOf(0L) }
        LaunchedEffect(channel) {
            while (true) {
                delay(500)
                tick++
            }
        }
        val title = "${nearbyPlain(now.title)} · ${nearbyPlain(now.name)}"
        @Suppress("UNUSED_EXPRESSION") tick // redraws when the clock of the source changes
        Box(
            Modifier.fillMaxSize().background(Color.Black).then(
                // A TV has no touch, and the whole picture must not take the remote.
                if (tv) Modifier else Modifier.clickable(remember { MutableInteractionSource() }, null) {
                    controlsUntil = if (controls == 1) 0 else castNow() + CONTROLS_MS
                }
            ),
            Alignment.Center
        ) {
            val shown = picture
            when {
                broken == "format" -> GhostState(GhostMood.OFFLINE, "Cannot play this", "This device cannot play this kind of file.")
                broken == "lost" -> GhostState(GhostMood.OFFLINE, "Connection lost", nearbyPlain(now.title))
                now.kind == "audio" -> GhostState(GhostMood.CASTING, nearbyPlain(now.title), "Cast by ${nearbyPlain(now.name)}")
                shown != null -> Image(shown.asImageBitmap(), nearbyPlain(now.title), Modifier.fillMaxSize(), contentScale = ContentScale.Fit)
                now.kind == "image" -> GhostState(GhostMood.CASTING, nearbyPlain(now.title), "Loading")
                else -> AndroidView(
                    factory = { PlayerView(it).apply { useController = false; isFocusable = false } },
                    modifier = Modifier.fillMaxSize(),
                    update = { it.player = player }
                )
            }
            if (controls == 1) {
                DisposableEffect(Unit) { onDispose { controlFocused = false } }
                PlayerControls(
                    now, pos, title, ::toggle, ::seek, ::jump,
                    Modifier.align(Alignment.BottomCenter).onFocusChanged { controlFocused = it.hasFocus }
                )
            }
        }
    }

    companion object {
        const val CHANNEL = "channel"
    }
}
