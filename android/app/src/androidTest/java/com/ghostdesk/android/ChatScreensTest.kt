package com.ghostdesk.android

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.util.Base64
import androidx.compose.runtime.Composable
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.chat.ChatFile
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.chat.VoiceState
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.ui.chat.ChatEntry
import com.ghostdesk.android.ui.chat.ChatListState
import com.ghostdesk.android.ui.chat.ChatListView
import com.ghostdesk.android.ui.chat.ComposerActions
import com.ghostdesk.android.ui.chat.Conversation
import com.ghostdesk.android.ui.chat.ConversationActions
import com.ghostdesk.android.ui.chat.ConversationView
import com.ghostdesk.android.ui.chat.HoldButton
import com.ghostdesk.android.ui.chat.TalkStripView
import com.ghostdesk.android.ui.shell.MainShell
import java.io.ByteArrayOutputStream
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TestWatcher
import org.junit.runner.Description
import org.junit.runner.RunWith

/** The chats with made-up people. Needs a device or an emulator. */
@RunWith(AndroidJUnit4::class)
class ChatScreensTest {
    private val screens = Screens(InstrumentationRegistry.getInstrumentation())
    private val log = CopyOnWriteArrayList<String>()

    @get:Rule
    val onFailure = object : TestWatcher() {
        override fun failed(e: Throwable, description: Description) = screens.picture("failed-${description.methodName}")
        override fun finished(description: Description) = screens.close()
    }

    private fun show(mode: ThemeMode = ThemeMode.DARK, content: @Composable () -> Unit) {
        screens.close()
        screens.show(mode, content)
    }

    private val now = System.currentTimeMillis()
    private fun at(minutes: Int) = now - minutes * 60_000L
    private fun id(n: Int) = "%032x".format(n)

    private fun thumb(): String {
        val picture = Bitmap.createBitmap(160, 120, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(picture)
        canvas.drawColor(Color.rgb(40, 60, 90))
        canvas.drawCircle(80f, 60f, 36f, Paint().apply { color = Color.rgb(220, 190, 120) })
        val out = ByteArrayOutputStream()
        picture.compress(Bitmap.CompressFormat.JPEG, 80, out)
        return Base64.encodeToString(out.toByteArray(), Base64.NO_WRAP)
    }

    private fun message(
        n: Int, text: String, out: Boolean, minutes: Int, state: ChatState = if (out) ChatState.SEEN else ChatState.READ,
        kind: ChatKind = ChatKind.TEXT, reply: String = "", file: ChatFile? = null, held: Boolean = false
    ) = ChatMessage(id(n), out, text, at(minutes), state, kind, reply, file, held = held)

    private val messages get() = listOf(
        message(1, "Are you bringing the long cable as well?", false, 2000),
        message(2, "Yes. https://example.org/list", true, 1990),
        message(3, "The hall, from the door.", false, 90, kind = ChatKind.FILE, file = ChatFile(
            "hall.jpg", "image/jpeg", 40_000, "a".repeat(64), 1200, 900, thumb = thumb()
        )),
        message(4, "", false, 80, kind = ChatKind.VOICE, file = ChatFile("Voice message", "audio/x-lightsout-voice", 9000, "b".repeat(64), ms = 12_000)),
        message(5, "", true, 70, kind = ChatKind.FILE, file = ChatFile("Cable plan for the hall, second version.pdf", "application/pdf", 3_400_000, holder = id(9))),
        message(6, "🎉🙌", false, 60),
        message(7, "I will bring both.", true, 30, ChatState.DELIVERED, reply = id(3)),
        message(8, "Leaving now.", true, 20, ChatState.WAITING, held = true),
        message(9, "See you soon.", true, 10, ChatState.WAITING)
    )

    private fun conversation() = Conversation(
        "Karim", true, talk = ChatTalk.ASK, messages = messages, reactions = mapOf(id(7) to ("" to "👍"), id(1) to ("❤️" to "😂"))
    )

    @Test
    fun list() {
        val open = listOf(
            ChatEntry("a", "Karim", true, unread = 1, last = message(9, "See you soon.", true, 10)),
            ChatEntry("b", "Samira", false, last = message(2, "The invoice is in your folder.", false, 3000)),
            ChatEntry("c", "Somebody with a very long name that does not fit into one line at all", true, blocked = true, last = message(3, "no", false, 9000))
        )
        val state = ChatListState(open, listOf(ChatEntry("d", "Lina's phone", false)))
        for (mode in listOf(ThemeMode.DARK, ThemeMode.LIGHT)) {
            show(mode) {
                MainShell(MainTab.CHATS, unread = 1, onTab = {}) {
                    ChatListView(state, null, { log += "open $it" }, { log += "channels" })
                }
            }
            screens.assertUsable("Channels", "Devices")
            screens.await("New chat")
            screens.picture("chats-${mode.name.lowercase()}")
        }
        screens.tap(screens.await("Samira"))
        screens.tap(screens.control("Channels"))
        assertEquals(listOf("open b", "channels"), log.toList())
        show { ChatListView(ChatListState(), null, {}, {}) }
        screens.await("No chats yet")
        screens.picture("chats-none")
        show { ChatListView(ChatListState(open, talking = open[0]), null, {}, {}) }
        screens.await("Talk live")
    }

    @Test
    fun aConversation() {
        for (mode in listOf(ThemeMode.DARK, ThemeMode.LIGHT)) {
            show(mode) { ConversationView(conversation(), ConversationActions()) }
            screens.await("See you soon.")
            screens.assertUsable("Back", "Talk live", "Options for this chat", "Attach", "Record a voice message")
            screens.picture("conversation-${mode.name.lowercase()}")
        }
        screens.await("Waiting")
        screens.await("On your computer")
        screens.await("Delivered")
    }

    @Test
    fun composing() {
        val actions = ConversationActions(composer = ComposerActions(send = { log += "send" }, record = { log += "record" }, finish = { log += "finish $it" }))
        show { ConversationView(conversation().copy(draft = "On my way", quote = messages[0]), actions) }
        screens.tap(screens.control("Send"))
        assertEquals(listOf("send"), log.toList())
        screens.picture("composer-quote")
        log.clear()
        show { ConversationView(conversation().copy(messages = emptyList(), online = false), actions) }
        screens.await("Say hello to Karim.")
        screens.await("Sent when Karim is back.")
        screens.tap(screens.control("Record a voice message"))
        assertEquals("a tap records on", listOf("record"), log.toList())
        screens.picture("conversation-empty")
        log.clear()
        show { ConversationView(conversation().copy(recording = VoiceState("a", recording = true, ms = 7000)), actions) }
        screens.await("Slide to cancel")
        screens.picture("composer-recording")
        screens.tap(screens.control("Send"))
        screens.tap(screens.await("Slide to cancel"))
        assertEquals(listOf("finish true", "finish false"), log.toList())
        show { ConversationView(conversation().copy(blocked = true), actions) }
        screens.await("You blocked this device.")
        show { ConversationView(conversation().copy(full = false, talk = null), actions) }
        screens.await("Update the app on Karim's device.")
        assertNull(screens.find("Attach"))
    }

    @Test
    fun sheets() {
        show { ConversationView(conversation(), ConversationActions()) }
        screens.tap(screens.control("Attach"))
        screens.await("Camera")
        screens.assertUsable("Photos", "Camera", "File")
        screens.picture("sheet-attach")
        show { ConversationView(conversation(), ConversationActions()) }
        screens.hold(screens.await("See you soon."))
        screens.await("Reply")
        screens.assertUsable("👍", "🙏", "Reply", "Copy", "Delete")
        screens.picture("sheet-message")
        screens.tap(screens.control("Delete"))
        screens.await("Delete this message?")
        screens.picture("dialog-delete")
        show { ConversationView(conversation(), ConversationActions()) }
        screens.tap(screens.control("Options for this chat"))
        screens.tap(screens.await("Talk live", exact = true))
    }

    @Test
    fun talkStrip() {
        val hold = HoldButton(true, false, {}, {}, {})
        for (mode in listOf(ThemeMode.DARK, ThemeMode.LIGHT)) {
            show(mode) { ConversationView(conversation(), ConversationActions()) { TalkStripView("Karim is talking", level = 55, hold = hold) {} } }
            screens.assertUsable("Hold to talk", "End")
            screens.picture("talk-${mode.name.lowercase()}")
        }
        show { ConversationView(conversation(), ConversationActions()) { TalkStripView("Karim can hear you", onAir = true, level = 80, hold = hold) {} } }
        screens.picture("talk-air")
    }
}
