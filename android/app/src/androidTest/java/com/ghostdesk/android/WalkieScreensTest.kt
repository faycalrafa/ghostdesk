package com.ghostdesk.android

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.material3.LocalContentColor
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.theme.radioTokens
import com.ghostdesk.android.ui.walkie.ChannelView
import com.ghostdesk.android.ui.walkie.InviteRow
import com.ghostdesk.android.ui.walkie.InviteSheet
import com.ghostdesk.android.ui.walkie.InviteState
import com.ghostdesk.android.ui.walkie.LobbyView
import com.ghostdesk.android.ui.walkie.RadioBar
import com.ghostdesk.android.ui.walkie.TalkControls
import com.ghostdesk.android.ui.walkie.WalkieOptions
import com.ghostdesk.android.walkie.WalkieChannel
import com.ghostdesk.android.walkie.WalkieFound
import com.ghostdesk.android.walkie.WalkieMember
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkieState
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TestWatcher
import org.junit.runner.Description
import org.junit.runner.RunWith

/** The walkie-talkie without a radio behind it. Needs a device or an emulator. */
@RunWith(AndroidJUnit4::class)
class WalkieScreensTest {
    private val screens = Screens(InstrumentationRegistry.getInstrumentation())
    private val log = CopyOnWriteArrayList<String>()

    @get:Rule
    val onFailure = object : TestWatcher() {
        override fun failed(e: Throwable, description: Description) = screens.picture("failed-${description.methodName}")
        override fun finished(description: Description) = screens.close()
    }

    private fun show(state: WalkieState, mode: ThemeMode = ThemeMode.DARK, content: @Composable () -> Unit) {
        screens.close()
        screens.show(mode) {
            Column(Modifier.fillMaxSize().background(radioTokens.panel).safeDrawingPadding()) {
                RadioBar(state, {}, { log += "options" }, { log += "on $it" })
                CompositionLocalProvider(LocalContentColor provides radioTokens.ink, content = content)
            }
        }
    }

    @Composable
    private fun Lobby(state: WalkieState, note: String = "") =
        LobbyView(state, note, { log += "join ${it.name}" }, { log += "open $it" }, { log += "turn on" })

    @Test
    fun lobby() {
        val off = WalkieState()
        show(off) { Lobby(off) }
        screens.assertUsable("Turn it on", "Back", "Walkie-talkie options")
        screens.picture("walkie-off")
        val empty = WalkieState(on = true)
        show(empty) { Lobby(empty) }
        screens.assertUsable("Open a channel")
        screens.picture("walkie-empty")
        screens.tap(screens.control("Open a channel"))
        screens.await("Channel name")
        Thread.sleep(1_000)
        screens.picture("walkie-new")
        InstrumentationRegistry.getInstrumentation().sendStringSync("Garden")
        screens.assertUsable("Open", "Cancel")
        screens.tap(screens.control("Open"))
        assertEquals(listOf("open Garden"), log.toList())
        val found = empty.copy(
            found = listOf(WalkieFound("a", "1", "Holiday house", "Karim", 3), WalkieFound("b", "2", "Workshop", "Living room PC", 1))
        )
        for (mode in listOf(ThemeMode.LIGHT, ThemeMode.DARK)) {
            show(found, mode) { Lobby(found, if (mode == ThemeMode.DARK) "The channel is full." else "") }
            screens.assertUsable("Join Holiday house", "Join Workshop", "Open a channel")
            screens.picture("walkie-lobby-${mode.name.lowercase()}")
        }
        screens.tap(screens.control("Join Workshop"))
        assertEquals("join Workshop", log.last())
    }

    private val members = listOf("Pixel 5", "Karim", "Living room PC", "Lina", "Old phone", "Tablet").mapIndexed { i, name -> WalkieMember(i + 1, name, i == 0) }

    private fun channel(floor: Int = 0, talking: Boolean = false, level: Int = 0, count: Int = 3) =
        WalkieState(true, "Pixel 5", WalkieChannel("1", "Holiday house", true, false, members.take(count), floor, talking, level))

    private fun inside(state: WalkieState, held: Boolean = false, mode: ThemeMode = ThemeMode.DARK, mic: WalkieMic = WalkieMic.READY) = show(state, mode) {
        ChannelView(
            state, state.channel!!, "", TalkControls(held, mic, true, "", { log += "down" }, { log += "up" }, {}), { log += "invite" }, { log += "leave" }
        )
    }

    /** At 360 x 640 dp nothing has to be scrolled to, also in large type. */
    @Test
    fun insideAChannel() {
        inside(channel())
        screens.assertUsable("Invite", "Leave", "Talk key")
        val key = screens.control("Talk key")
        assertTrue("the talk key is ${screens.dp(key.height())} dp", screens.dp(key.height()) >= 130f)
        assertTrue("above the buttons", key.bottom <= screens.control("Invite").top)
        screens.picture("walkie-channel")
        for (name in listOf("Talk key", "Invite", "Leave")) screens.tap(screens.control(name))
        assertEquals(listOf("down", "up", "invite", "leave"), log.toList())
        inside(channel(floor = 2, level = 60, count = 6))
        screens.await("Karim, speaking")
        screens.picture("walkie-receiving")
        inside(channel(floor = 1, talking = true, level = 80), held = true)
        screens.picture("walkie-air")
        inside(channel(count = 1), mode = ThemeMode.LIGHT, mic = WalkieMic.ASK)
        screens.assertUsable("Invite", "Leave", "Talk key")
        screens.picture("walkie-listens-light")
        screens.sideways {
            screens.assertUsable("Invite", "Leave", "Talk key")
            screens.picture("walkie-sideways")
        }
    }

    @Test
    fun sheets() {
        val state = channel()
        val rows = listOf(
            InviteRow("a", "Living room PC", "desktop", InviteState.CAN), InviteRow("b", "Lina's phone", "phone", InviteState.CAN),
            InviteRow("c", "Karim's laptop", "laptop", InviteState.ASKED), InviteRow("d", "Pixel 8", "phone", InviteState.INSIDE),
            InviteRow("e", "Office workstation", "desktop", InviteState.OFFLINE)
        )
        show(state) {
            InviteSheet("Holiday house", rows, { id -> log += "invite $id"; if (id == "b") "Already invited four devices." else null }, {})
        }
        screens.await("Invite to Holiday house")
        screens.assertUsable("Invite Living room PC")
        screens.tap(screens.control("Invite Lina's phone"))
        screens.await("Already invited four devices.")
        assertEquals(listOf("invite b"), log.toList())
        screens.picture("walkie-invite")
        show(state) { InviteSheet("Holiday house", emptyList(), { null }, {}) }
        screens.await("Nobody to invite yet")
        screens.picture("walkie-invite-empty")
        show(state) { WalkieOptions("Pixel 5", true, { log += "volume $it" }) {} }
        screens.tap(screens.await("Volume key talks"))
        assertEquals("volume false", log.last())
        screens.picture("walkie-options")
    }
}
