package com.ghostdesk.android

import android.accessibilityservice.AccessibilityService
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.call.CallMedia
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.call.CallState
import com.ghostdesk.android.cast.CastPhase
import com.ghostdesk.android.cast.CastReceiver
import com.ghostdesk.android.cast.CastState
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.data.TransferUiState
import com.ghostdesk.android.folders.FolderShare
import com.ghostdesk.android.folders.Share
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyFriendAsk
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.ui.av.AvScreen
import com.ghostdesk.android.ui.av.Speaker
import com.ghostdesk.android.ui.call.CallBar
import com.ghostdesk.android.ui.cast.CastChoice
import com.ghostdesk.android.ui.cast.Casting
import com.ghostdesk.android.folders.LocalEntry
import com.ghostdesk.android.folders.SharedBy
import com.ghostdesk.android.transfers.TransferEntry
import com.ghostdesk.android.ui.folders.MyFilesActions
import com.ghostdesk.android.ui.folders.MyFilesState
import com.ghostdesk.android.ui.folders.MyFilesView
import com.ghostdesk.android.ui.folders.SharedWithMe
import com.ghostdesk.android.ui.hub.ConnectionView
import com.ghostdesk.android.ui.hub.ConnectionFacts
import com.ghostdesk.android.ui.hub.ConnectionLine
import com.ghostdesk.android.ui.transfers.TransfersView
import com.ghostdesk.android.ui.transfers.transferActs
import com.ghostdesk.android.ui.folders.FoldersFrame
import com.ghostdesk.android.ui.folders.ShareSheet
import com.ghostdesk.android.ui.folders.SharesView
import com.ghostdesk.android.ui.hub.DeviceSheet
import com.ghostdesk.android.ui.hub.HubActions
import com.ghostdesk.android.ui.hub.HubGroup
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.HubPerson
import com.ghostdesk.android.ui.hub.PersonActions
import com.ghostdesk.android.ui.hub.HubScreen
import com.ghostdesk.android.ui.hub.hubGroups
import com.ghostdesk.android.ui.live.LiveAskDialog
import com.ghostdesk.android.ui.live.LiveBar
import com.ghostdesk.android.ui.live.LiveScreenView
import com.ghostdesk.android.ui.settings.AboutPage
import com.ghostdesk.android.ui.settings.AccountPage
import com.ghostdesk.android.ui.settings.AppearancePage
import com.ghostdesk.android.ui.settings.ConnectionPage
import com.ghostdesk.android.ui.settings.PrivacyPage
import com.ghostdesk.android.ui.settings.RemotePage
import com.ghostdesk.android.ui.settings.SettingsCard
import com.ghostdesk.android.ui.settings.SettingsFrame
import com.ghostdesk.android.ui.settings.SettingsPage
import com.ghostdesk.android.ui.settings.SettingsTab
import com.ghostdesk.android.ui.settings.UpdatePage
import com.ghostdesk.android.ui.shell.MainShell
import com.ghostdesk.android.ui.shell.PageBar
import java.net.InetAddress
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TestWatcher
import org.junit.runner.Description
import org.junit.runner.RunWith

/** The parts of the app with made-up devices. Needs a device or an emulator. */
@RunWith(AndroidJUnit4::class)
class MainScreensTest {
    private val screens = Screens(InstrumentationRegistry.getInstrumentation())

    @get:Rule
    val onFailure = object : TestWatcher() {
        override fun failed(e: Throwable, description: Description) = screens.picture("failed-${description.methodName}")
        override fun finished(description: Description) = screens.close()
    }

    private val log = CopyOnWriteArrayList<String>()

    private fun device(n: Int, name: String, type: String, user: String = "faycal") =
        NearbyDevice("$n".repeat(32), name, type, InetAddress.getByName("192.168.1.$n"), 7445).copy(user = user, paired = user == "faycal")

    private val pc = device(1, "Living room PC", "desktop")
    private val one = groups(listOf(pc), listOf(paired(pc)))
    private val five = groups(
        listOf(pc, device(2, "Pixel 8", "phone"), device(4, "Karim's laptop", "laptop", "Karim"), device(5, "Lina's phone", "phone", "")),
        listOf(paired(pc), NearbyPaired("2".repeat(32), "Pixel 8", "phone", 0, "faycal"), NearbyPaired("3".repeat(32), "Office workstation", "desktop", 0, "faycal")),
        listOf(NearbyFriend("4".repeat(32), "Karim's laptop", "Karim", "laptop", 0, remote = false))
    )

    private fun paired(device: NearbyDevice) = NearbyPaired(device.id, device.name, device.type, 0, "faycal")
    private fun groups(devices: List<NearbyDevice>, paired: List<NearbyPaired>, friends: List<NearbyFriend> = emptyList()) =
        hubGroups(emptyList(), devices, paired, "faycal", friends)

    private fun actions(item: HubItem): HubActions {
        fun say(what: String): () -> Unit = { log += "$what ${item.name}" }
        val known = (item.own || item.friend)
        return HubActions(
            onOpen = say("open"), onSendFiles = say("send").takeIf { item.device != null }, onRemote = say("remote").takeIf { known },
            onChat = say("chat").takeIf { !item.own }, onFolders = say("folders").takeIf { known }, onSound = say("sound").takeIf { known },
            onCast = say("cast").takeIf { known }, onScreen = say("screen").takeIf { known }, onPaste = say("paste").takeIf { item.computer && item.own },
            onAddFriend = say("friend").takeIf { !known }, onEndFriend = say("end").takeIf { item.friend }
        )
    }

    private fun personActions(person: HubPerson): PersonActions {
        fun say(what: String): () -> Unit = { log += "$what ${person.name}" }
        return PersonActions(
            onStranger = say("stranger"), onAdd = say("add").takeIf { person.online }, onAccept = say("accept"),
            onRefuse = say("refuse"), onTakeBack = say("take back"), onChat = say("chat"),
            onControl = { log += "control $it" }, onEnd = say("end")
        )
    }

    private fun hub(groups: List<HubGroup>, mode: ThemeMode = ThemeMode.DARK, onAir: Boolean = false) = screens.show(mode) {
        var tab by remember { mutableStateOf(MainTab.DEVICES) }
        MainShell(tab, unread = 3, onTab = { log += "tab $it"; tab = it }, onAir = onAir) {
            if (tab == MainTab.DEVICES) HubScreen(
                groups, emptyMap(), TransferUiState(), false, null, {}, emptySet(), ::actions, {}, { log += "add" }, {}, emptyList(),
                "5C08-E2F1-6B7A-90D4", {}, {}, {}, personActionsFor = ::personActions
            )
        }
    }

    @Test
    fun devices() {
        hub(one)
        screens.await("Living room PC")
        screens.picture("hub-1")
        screens.assertUsable("Devices", "Chats", "Folders", "Settings", "Transfers", "Add", "More", "Control, Living room PC", "Remote, Living room PC")
        assertNull("nobody writes to an own device", screens.find("Chat, Living room PC"))
        for (name in listOf("Control", "Remote")) screens.tap(screens.control("$name, Living room PC"))
        screens.tap(screens.control("Add"))
        screens.tap(screens.control("Add by link"))
        assertEquals(listOf("open Living room PC", "remote Living room PC", "add"), log.toList())
        log.clear()
        screens.tap(screens.control("Folders"))
        screens.tap(screens.control("Devices"))
        assertEquals(listOf("tab FOLDERS", "tab DEVICES"), log.toList())
        screens.close()
        hub(five)
        screens.await("Pixel 8")
        screens.picture("hub-5")
        screens.close()
        hub(five, ThemeMode.LIGHT)
        screens.await("Pixel 8")
        screens.picture("hub-5-light")
        screens.close()
        hub(emptyList())
        screens.await("Looking for devices")
        screens.picture("hub-0")
    }

    @Test
    fun people() {
        val long = "A person with a rather long name that does not fit in a row"
        val asking = hubGroups(
            emptyList(), listOf(device(5, "Lina's phone", "phone", "")), emptyList(), "faycal",
            asked = listOf(NearbyFriendAsk("7".repeat(32), "PC", long, "desktop", System.currentTimeMillis() / 1000))
        )
        hub(asking)
        screens.await("Wants to be friends")
        screens.assertUsable("Accept $long", "Refuse $long", "Add Lina's phone as a friend")
        screens.picture("hub-requests")
        for (name in listOf("Accept $long", "Refuse $long", "Add Lina's phone as a friend")) screens.tap(screens.control(name))
        assertEquals(listOf("accept $long", "refuse $long", "add Lina's phone"), log.toList())
        screens.close()
        log.clear()
        val sent = hubGroups(
            emptyList(), listOf(device(5, "Lina's phone", "phone", "")), emptyList(), "faycal",
            asks = listOf(NearbyFriendAsk("5".repeat(32), "Lina's phone", "", "phone", System.currentTimeMillis() / 1000))
        )
        hub(sent)
        screens.await("Asked · waits for an answer")
        screens.tap(screens.control("Take the request back"))
        assertEquals(listOf("take back Lina's phone"), log.toList())
    }

    private fun parts(tab: MainTab, content: @Composable () -> Unit) {
        screens.close()
        screens.show { MainShell(tab, unread = 0, onTab = {}, content = content) }
    }

    @Test
    fun folders() {
        val names = listOf("1" to "Living room PC", "2" to "Pixel 8", "4" to "Karim's laptop")
        val storage = "content://com.android.externalstorage.documents/tree/"
        val shares = listOf(
            FolderShare(Share("a", "Quick Share", storage + "primary%3ADownload%2FQuick%20Share", ShareLevel.READ, listOf("1", "2")), true),
            FolderShare(Share("b", "Holiday pictures", storage + "primary%3ADCIM%2FHoliday%20pictures", ShareLevel.FULL, emptyList()), true),
            FolderShare(Share("c", "Music", storage + "1A2B-3C4D%3AMusic", ShareLevel.ADD, listOf("4")), false)
        )
        val shared = listOf(
            SharedBy("1", "Living room PC", "desktop", listOf("Films", "Holiday pictures"), true), SharedBy("4", "Laptop", "desktop", listOf("Music"), false)
        )
        val none = MyFilesState(allowed = false)
        parts(MainTab.FOLDERS) {
            FoldersFrame(false, {}, {
                MyFilesView(none, MyFilesActions(allow = { log += "allow" })) { SharesView(shares, names, null, { log += "share" }, { log += "open $it" }, head = it) }
            }) { SharedWithMe(shared, mapOf("4" to "Karim"), false) { log += "visit $it" } }
        }
        screens.assertUsable("My files", "Shared with me", "Show my files")
        screens.picture("my-files-no-permission")
        screens.tap(screens.control("Show my files"))
        screens.tap(screens.control("Shared with me"))
        screens.await("Offline")
        screens.picture("folders-theirs")
        for (name in listOf("Laptop · Karim", "Living room PC")) screens.tap(screens.control(name))
        assertEquals(listOf("allow", "visit 1"), log.toList()) // one that is away cannot be opened
        log.clear()
        val phone = "This phone" to "/storage/emulated/0"
        val entries = listOf(
            LocalEntry("${phone.second}/DCIM/Holiday", "Holiday", true, 0, 1_790_000_000_000), LocalEntry("${phone.second}/DCIM/beach.jpg", "beach.jpg", false, 3_400_000, 1_790_000_000_000)
        )
        val start = MyFilesState(volumes = listOf(phone), shortcuts = listOf("Downloads" to "${phone.second}/Download", "Pictures" to "${phone.second}/Pictures"), shared = mapOf("${phone.second}/Pictures" to 2))
        val inside = start.copy(path = "${phone.second}/DCIM", root = phone, entries = entries, shared = mapOf(entries[0].path to 1))
        val actions = MyFilesActions(open = { log += "open ${it.substringAfterLast('/')}" }, send = { log += "send" }, share = { log += "share" })
        fun mine(state: MyFilesState) = parts(MainTab.FOLDERS) { FoldersFrame(false, {}, { MyFilesView(state, actions) { SharesView(emptyList(), names, null, {}, {}, head = it) } }) {} }
        mine(start)
        screens.await("Shared with 2 devices")
        screens.picture("my-files-start")
        screens.tap(screens.control("Pictures"))
        mine(inside)
        screens.await("beach.jpg")
        screens.picture("my-files-folder")
        screens.tap(screens.control("Holiday"))
        mine(inside.copy(selected = setOf(entries[1].path)))
        screens.picture("my-files-selected")
        screens.tap(screens.control("Send"))
        mine(inside.copy(selected = setOf(entries[0].path)))
        screens.tap(screens.control("Share folder"))
        assertEquals(listOf("open Pictures", "open Holiday", "send", "share"), log.toList())
        parts(MainTab.FOLDERS) { FoldersFrame(false, {}, { SharesView(shares, names, null, { log += "share" }, { log += "open $it" }) }) {} }
        screens.await("Phone storage › Download › Quick Share")
        screens.picture("folders-mine")
        log.clear()
        parts(MainTab.FOLDERS) { ShareSheet(shares[1], names, null, { log += "$it" }, { log += "$it" }, { log += "stop" }) {} }
        screens.await("Nobody can see this yet")
        screens.picture("folders-sheet")
        screens.tap(screens.control("Pixel 8"))
        assertEquals("[2]", log.last())
    }

    @Test
    fun settings() {
        val present = AppSettings()
        val paired = listOf(paired(pc), NearbyPaired("2".repeat(32), "Pixel 8", "phone", 0, "faycal"))
        parts(MainTab.SETTINGS) { SettingsTab(present, "faycal", 2) { log += it.name } }
        screens.await("faycal · 2 devices")
        screens.assertUsable("Account and devices", "Privacy", "Remote control", "Connection")
        screens.picture("settings")
        screens.tap(screens.control("Privacy"))
        assertEquals(listOf("PRIVACY"), log.toList())
        fun page(page: SettingsPage, mode: ThemeMode = ThemeMode.DARK, content: @Composable ColumnScope.() -> Unit) {
            screens.close()
            screens.show(mode) { SettingsFrame(page.title, {}, content = content) }
            screens.await(page.title)
            screens.picture("settings-${page.name.lowercase()}")
        }
        page(SettingsPage.ACCOUNT) { AccountPage("faycal", paired, "5C08-E2F1-6B7A-90D4", {}, {}, {}) }
        page(SettingsPage.PRIVACY) { PrivacyPage(present) {} }
        page(SettingsPage.REMOTE) { RemotePage(false) }
        page(SettingsPage.CONNECTION) { ConnectionPage(present) {} }
        var changed = present.copy(themeMode = ThemeMode.LIGHT)
        page(SettingsPage.APPEARANCE, ThemeMode.LIGHT) { AppearancePage(changed) { changed = it(changed) } }
        screens.tap(screens.control("Dark"))
        assertEquals(ThemeMode.DARK, changed.themeMode)
        page(SettingsPage.UPDATES) { UpdatePage() }
        page(SettingsPage.ABOUT) { AboutPage { log += "logs" } }
        screens.tap(screens.control("App logs & monitoring"))
        assertEquals("logs", log.last())
    }

    /** The app itself, without made-up parts: it starts with the chats, every tab opens, and Back leads to them. */
    @Test
    fun theApp() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        NearbyHub.settings(context).update { it.copy(setupDone = true) }
        fun back() = InstrumentationRegistry.getInstrumentation().uiAutomation.performGlobalAction(AccessibilityService.GLOBAL_ACTION_BACK)
        // Real people on the same network are offered for a new chat.
        fun chats() {
            val end = System.currentTimeMillis() + 15_000
            while (screens.find("No chats yet") == null && screens.find("New chat") == null) {
                assertTrue("the chats are not shown", System.currentTimeMillis() < end)
                Thread.sleep(100)
            }
        }
        screens.open()
        chats()
        screens.picture("app-chats")
        screens.tap(screens.control("Channels"))
        screens.await("Walkie-talkie options")
        screens.picture("app-channels")
        back()
        chats()
        screens.tap(screens.control("Folders"))
        screens.await("You share no folder yet")
        screens.tap(screens.control("Settings"))
        screens.tap(screens.control("Appearance"))
        screens.await("Keep screen awake")
        back()
        screens.await("Account and devices")
        back()
        chats()
        screens.tap(screens.control("Devices"))
        screens.await("Lightsout")
        back()
        chats()
    }

    @Test
    fun deviceSheet() {
        hub(five)
        screens.tap(screens.control("Options for Living room PC"))
        val tiles = listOf("View screen", "Control", "Remote", "Send files", "Folders", "Sound & camera", "Cast")
        screens.assertUsable(*tiles.toTypedArray())
        screens.picture("sheet-own")
        screens.tap(screens.control("Cast"))
        assertEquals(listOf("cast Living room PC"), log.toList())
        screens.tap(screens.await("Karim", exact = true))
        screens.await("Remove friend")
        screens.picture("sheet-friend")
        log.clear()
        // Below the edge in large type.
        if (screens.control("Remove friend").height() < 40) return
        screens.tap(screens.control("Remove friend"))
        screens.await("End friendship with Karim?")
        assertEquals("asked first", emptyList<String>(), log.toList())
        screens.tap(screens.control("End friendship"))
        assertEquals(listOf("end Karim"), log.toList())
    }

    @Test
    fun soundAndCast() {
        fun page(title: String, name: String, content: @Composable () -> Unit) {
            screens.close()
            screens.show {
                Scaffold(topBar = { PageBar(title, {}) }) { padding -> Box(Modifier.padding(padding).consumeWindowInsets(padding).imePadding()) { content() } }
            }
            screens.await(title)
            screens.picture(name)
        }
        val sound = "Play this phone's sound on Living room PC"
        page("Sound & camera", "sound") { SettingsCard(Modifier.padding(16.dp)) { Speaker("Living room PC", false, false, false) { log += "$it" } } }
        screens.assertUsable(sound)
        screens.tap(screens.control(sound))
        assertEquals(listOf("true"), log.toList())
        page("Sound & camera", "sound-on") { SettingsCard(Modifier.padding(16.dp)) { Speaker("Living room PC", true, false, false) {} } }
        val targets = listOf(Triple("1", "Living room PC", "desktop"), Triple("2", "Pixel 8", "phone"), Triple("3", "Karim's laptop", "laptop"))
        page("Cast", "cast") {
            CastChoice("holiday.mp4", "", targets, listOf("1"), emptyList(), {}, {}, { log += it }, { log += "cast" }, Modifier.fillMaxSize())
        }
        screens.assertUsable("Choose a file", "Paste a link", "Living room PC", "Pixel 8")
        page("Cast", "cast-link") {
            var link by remember { mutableStateOf("") }
            CastChoice("", link, targets, listOf("1"), listOf("Five devices at most."), {}, { link = it }, { log += it }, { log += "cast" }, Modifier.fillMaxSize())
        }
        screens.tap(screens.control("Paste a link"))
        Thread.sleep(1_000)
        InstrumentationRegistry.getInstrumentation().sendStringSync("https")
        screens.await("https")
        screens.picture("cast-typing")
        screens.close()
        page("Cast", "casting") {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Casting(
                    CastState(
                        CastPhase.CASTING, "A long summer holiday by the sea, part 2.mp4", "video", playing = true, pos = 754_000, dur = 3_723_000,
                        receivers = listOf(CastReceiver("1", "Living room PC", "playing", "", ""), CastReceiver("2", "Pixel 8", "opening", "", ""))
                    )
                )
            }
        }
        screens.assertUsable("Back 10 seconds", "Pause", "Forward 10 seconds", "Stop")
        screens.close()
        screens.show { AvScreen("9".repeat(32)) {} }
        screens.await("This device is offline")
        screens.picture("sound-offline")
    }

    @Test
    fun live() {
        val longName = "Alexandria Bartholomew-Montgomery-Fitzwilliam-Richardson PC!"
        val openState = CallState(
            phase = CallPhase.OPEN, id = "live1", contact = "1".repeat(32), name = "Karim's laptop",
            device = "1".repeat(32), screenMode = true, theirs = CallMedia(screen = true, what = "screen")
        )
        fun showLive(
            name: String, state: CallState = openState, mode: ThemeMode = ThemeMode.DARK, fontScale: Float = 1f,
            fps: Int = 0, ms: Int = 0, slow: Boolean = false
        ) {
            screens.close()
            screens.show(mode, fontScale) {
                LiveScreenView(state, null, null, false, fps, ms, slow, {}, {}, {})
            }
            screens.await("${state.name}'s screen")
            screens.picture(name)
        }
        showLive("live-open", openState, fps = 30, ms = 24)
        screens.assertUsable("Back", "Stop")
        showLive("live-open-light", openState, ThemeMode.LIGHT, fps = 30, ms = 24)
        showLive("live-controlled", openState.copy(got = true), fps = 60, ms = 12)
        showLive("live-slow", openState, slow = true)
        showLive("live-window", openState.copy(theirs = CallMedia(screen = true, what = "window")), fps = 24, ms = 32)
        showLive("live-long-font200", openState.copy(name = longName, got = true), fontScale = 2f, fps = 30, ms = 24)
        screens.close()
        screens.show(ThemeMode.DARK) {
            Column(Modifier.fillMaxSize()) {
                CallBar("Karim", "01:12") {}
                LiveBar("Karim's laptop", shown = false, top = false, onBack = {}, onStop = {})
                Box(Modifier.weight(1f))
            }
        }
        screens.await("Karim's laptop's screen is open")
        screens.picture("live-both-bars")
        screens.close()
        screens.show(ThemeMode.DARK) { LiveAskDialog("Karim", control = false, "view", {}, {}) }
        screens.await("Karim wants to see this screen.")
        screens.picture("live-ask-view")
        screens.close()
        screens.show(ThemeMode.LIGHT) { LiveAskDialog("Karim", control = true, "ctrl", {}, {}) }
        screens.await("Karim wants to see and control this phone. Your whole screen is shown.")
        screens.picture("live-ask-control-light")
    }

    @Test
    fun transfersAndConnection() {
        val long = "A very long name of a film that nobody would type by hand, part 2.mkv"
        val list = listOf(
            TransferEntry("1", "send", true, "1", long, 3, 900_000_000, 300_000_000, 24_000_000, "running", at = 0),
            TransferEntry("chat:2", "chat", false, "1", "holiday.zip", 1, 400_000_000, 90_000_000, state = "paused", by = "me"),
            TransferEntry("3", "send", true, "1", "notes.pdf", 1, 80_000, 0, state = "failed", why = "changed", end = 1_790_000_000_000)
        )
        val nameOf = { _: String -> "Living room PC" }
        fun page(entries: List<TransferEntry>) = parts(MainTab.DEVICES) {
            TransfersView(entries, nameOf, {}, {}, { e, act -> log += "${e.id} $act" }, {})
        }
        page(list)
        screens.await("Paused at")
        screens.assertUsable("Pause", "Continue", "Try again")
        screens.picture("transfers")
        for (button in listOf("Pause", "Continue", "Try again")) screens.tap(screens.control(button))
        assertEquals(listOf("1 PAUSE", "chat:2 RESUME", "3 AGAIN"), log.toList())
        assertEquals(3, list.count { transferActs(it).isNotEmpty() })
        page(emptyList())
        screens.await("No transfers yet")
        screens.picture("transfers-empty")
        val facts = ConnectionFacts(
            "Pixel", now = listOf(ConnectionLine("Connected by", "Internet"), ConnectionLine("Their address", "203.0.113.24:51820", true), ConnectionLine("Answers in", "38 ms")),
            whenAway = listOf(ConnectionLine("Messages", "Straight to this device")), server = listOf(ConnectionLine("In use", "home-1 · eu"), ConnectionLine("Relay for this device", "home-1 over port 443"))
        )
        parts(MainTab.DEVICES) { ConnectionView("Connection", listOf(facts), {}) { log += "copy" } }
        screens.await("over port 443")
        screens.picture("connection-443")
        screens.tap(screens.control("Copy"))
        assertEquals("copy", log.last())
    }
}
