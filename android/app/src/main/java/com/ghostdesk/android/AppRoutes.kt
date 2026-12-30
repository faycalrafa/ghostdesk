package com.ghostdesk.android

import android.content.Intent
import androidx.activity.ComponentActivity
import androidx.activity.compose.LocalActivity
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.snapshots.SnapshotStateList
import androidx.compose.runtime.toMutableStateList
import androidx.core.util.Consumer
import com.ghostdesk.android.chat.chatIdOk
import com.ghostdesk.android.nearby.NEARBY_CHAT_ACTION
import com.ghostdesk.android.nearby.NEARBY_TRANSFERS_ACTION
import com.ghostdesk.android.ui.av.AvScreen
import com.ghostdesk.android.ui.call.CallScreen
import com.ghostdesk.android.ui.cast.CastScreen
import com.ghostdesk.android.ui.chat.ChatListScreen
import com.ghostdesk.android.ui.chat.ChatScreen
import com.ghostdesk.android.ui.chat.PhotoScreen
import com.ghostdesk.android.ui.folders.FolderScreen
import com.ghostdesk.android.ui.folders.SharesScreen
import com.ghostdesk.android.ui.hub.ConnectionPage
import com.ghostdesk.android.ui.link.LinkPage
import com.ghostdesk.android.ui.live.LiveScreen
import com.ghostdesk.android.ui.qr.QrScanScreen
import com.ghostdesk.android.ui.qr.QrShowScreen
import com.ghostdesk.android.ui.remote.RemoteScreen
import com.ghostdesk.android.ui.screen.PictureScreen
import com.ghostdesk.android.ui.settings.SettingsPage
import com.ghostdesk.android.ui.transfers.TransfersPage
import com.ghostdesk.android.ui.walkie.WalkieScreen

/** The screens of the features. */
internal enum class FeatureRoutes { CHATS, CHAT, REMOTE, WALKIE, FOLDERS, SHARES, AV, CAST, SCREEN, PHOTO, QR_SCAN, QR_SHOW, CALL, LIVE, LINK, CONNECTION, TRANSFERS }

/** The parts of the app in its bar, in their order. */
enum class MainTab(val title: String) { CHATS("Chats"), DEVICES("Devices"), FOLDERS("Folders"), SETTINGS("Settings") }

internal sealed interface AppRoute {
    /** Always the lowest of the stack, and only there. A TV shows its start screen for it. */
    data class Main(val tab: MainTab) : AppRoute
    data object Logs : AppRoute
    data class Settings(val page: SettingsPage) : AppRoute

    /** [id] is the device the screen is about, when it is about one. */
    data class Feature(val route: FeatureRoutes, val id: String = "") : AppRoute
}

internal fun AppRoute.word() = when (this) {
    is AppRoute.Main -> "main:${tab.name}"
    AppRoute.Logs -> "logs"
    is AppRoute.Settings -> "settings:${page.name}"
    is AppRoute.Feature -> "${route.name}:$id"
}

/** Anything unknown is the devices: `hub`, the word of older versions, among it. */
internal fun routeOf(word: String): AppRoute {
    val kind = word.substringBefore(':')
    val rest = word.substringAfter(':', "")
    return when (kind) {
        "main" -> MainTab.entries.find { it.name == rest }?.let(AppRoute::Main)
        "logs" -> AppRoute.Logs
        "settings" -> SettingsPage.entries.find { it.name == rest }?.let(AppRoute::Settings)
        else -> FeatureRoutes.entries.find { it.name == kind }?.let { AppRoute.Feature(it, rest) }
    } ?: AppRoute.Main(MainTab.DEVICES)
}

/** Another part of the app takes the place of the present one. */
internal fun MutableList<AppRoute>.show(tab: MainTab) {
    this[0] = AppRoute.Main(tab)
}

internal fun MutableList<AppRoute>.showChat(id: String) {
    val route = AppRoute.Feature(FeatureRoutes.CHAT, id)
    if (lastOrNull() != route) add(route)
}

/** The back stack, a part of the app at its bottom. A tapped chat notification puts its thread on top. */
@Composable
internal fun rememberRouteStack(): SnapshotStateList<AppRoute> {
    val stack = rememberSaveable(
        saver = listSaver<SnapshotStateList<AppRoute>, String>(
            save = { list -> list.map { it.word() } }, restore = { words -> words.map(::routeOf).toMutableStateList() }
        )
    ) { listOf<AppRoute>(AppRoute.Main(MainTab.CHATS)).toMutableStateList() }
    val activity = LocalActivity.current as? ComponentActivity
    DisposableEffect(activity) {
        fun follow(intent: Intent) {
            if (intent.action == NEARBY_TRANSFERS_ACTION) {
                intent.action = Intent.ACTION_MAIN
                val route = AppRoute.Feature(FeatureRoutes.TRANSFERS)
                if (stack.lastOrNull() != route) stack.add(route)
                return
            }
            val id = intent.data?.schemeSpecificPart.orEmpty()
            if (intent.action != NEARBY_CHAT_ACTION || !chatIdOk(id)) return
            intent.action = Intent.ACTION_MAIN // once, also when the screen is built again
            stack.showChat(id)
        }
        val listener = Consumer<Intent> { follow(it) }
        activity?.intent?.let(::follow)
        activity?.addOnNewIntentListener(listener)
        onDispose { activity?.removeOnNewIntentListener(listener) }
    }
    return stack
}

@Composable
internal fun FeatureRoute(
    route: AppRoute.Feature, stack: SnapshotStateList<AppRoute>, onBack: () -> Unit,
    /** Shows a sentence, from any thread. */
    say: (String) -> Unit, onSetUp: () -> Unit
) {
    when (route.route) {
        FeatureRoutes.CHATS -> ChatListScreen(
            onBack, onOpen = { stack.showChat(it) }, onChannels = { stack.add(AppRoute.Feature(FeatureRoutes.WALKIE)) },
            onPhoto = { stack.add(AppRoute.Feature(FeatureRoutes.PHOTO, it)) }
        )
        FeatureRoutes.CHAT -> ChatScreen(route.id, onBack, onPhoto = { stack.add(AppRoute.Feature(FeatureRoutes.PHOTO, it)) }, onInfo = { stack.add(AppRoute.Feature(FeatureRoutes.CONNECTION, "c:$it")) })
        FeatureRoutes.PHOTO -> PhotoScreen(route.id, onBack)
        FeatureRoutes.REMOTE -> RemoteScreen(route.id.ifEmpty { null }, onBack)
        FeatureRoutes.WALKIE -> WalkieScreen(onBack)
        FeatureRoutes.FOLDERS -> FolderScreen(route.id, onBack)
        FeatureRoutes.SHARES -> SharesScreen(onBack)
        FeatureRoutes.AV -> AvScreen(route.id, onBack)
        FeatureRoutes.CAST -> CastScreen(route.id, onBack)
        FeatureRoutes.SCREEN -> PictureScreen(route.id, onBack)
        FeatureRoutes.QR_SCAN -> QrScanScreen(onBack) { said ->
            say(said)
            stack.removeAll { it == route }
            stack.show(MainTab.DEVICES)
        }
        FeatureRoutes.QR_SHOW -> QrShowScreen(onBack, onSetUp)
        FeatureRoutes.CALL -> CallScreen(onBack)
        FeatureRoutes.LIVE -> LiveScreen(onBack)
        FeatureRoutes.LINK -> LinkPage(onBack)
        FeatureRoutes.CONNECTION -> ConnectionPage(route.id, onBack, say)
        FeatureRoutes.TRANSFERS -> TransfersPage(onBack, say)
    }
}
