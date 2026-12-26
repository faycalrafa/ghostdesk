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
import com.ghostdesk.android.ui.av.AvScreen
import com.ghostdesk.android.ui.cast.CastScreen
import com.ghostdesk.android.ui.chat.ChatListScreen
import com.ghostdesk.android.ui.chat.ChatScreen
import com.ghostdesk.android.ui.folders.FolderScreen
import com.ghostdesk.android.ui.folders.SharesScreen
import com.ghostdesk.android.ui.remote.RemoteScreen
import com.ghostdesk.android.ui.walkie.WalkieScreen

/** The screens of the features. */
internal enum class FeatureRoutes { CHATS, CHAT, REMOTE, WALKIE, FOLDERS, SHARES, AV, CAST }

internal sealed interface AppRoute {
    data object Hub : AppRoute
    data object Logs : AppRoute

    /** [id] is the device the screen is about, when it is about one. */
    data class Feature(val route: FeatureRoutes, val id: String = "") : AppRoute
}

private fun AppRoute.word() = when (this) {
    AppRoute.Hub -> "hub"
    AppRoute.Logs -> "logs"
    is AppRoute.Feature -> "${route.name}:$id"
}

private fun routeOf(word: String): AppRoute = when (word) {
    "hub" -> AppRoute.Hub
    "logs" -> AppRoute.Logs
    else -> AppRoute.Feature(FeatureRoutes.valueOf(word.substringBefore(':')), word.substringAfter(':'))
}

/** The back stack, the hub at its bottom. A tapped chat notification puts its thread on top. */
@Composable
internal fun rememberRouteStack(): SnapshotStateList<AppRoute> {
    val stack = rememberSaveable(
        saver = listSaver<SnapshotStateList<AppRoute>, String>(
            save = { list -> list.map { it.word() } }, restore = { words -> words.map(::routeOf).toMutableStateList() }
        )
    ) { listOf<AppRoute>(AppRoute.Hub).toMutableStateList() }
    val activity = LocalActivity.current as? ComponentActivity
    DisposableEffect(activity) {
        fun follow(intent: Intent) {
            val id = intent.data?.schemeSpecificPart.orEmpty()
            if (intent.action != NEARBY_CHAT_ACTION || !chatIdOk(id)) return
            intent.action = Intent.ACTION_MAIN // once, also when the screen is built again
            val route = AppRoute.Feature(FeatureRoutes.CHAT, id)
            if (stack.lastOrNull() != route) stack.add(route)
        }
        val listener = Consumer<Intent> { follow(it) }
        activity?.intent?.let(::follow)
        activity?.addOnNewIntentListener(listener)
        onDispose { activity?.removeOnNewIntentListener(listener) }
    }
    return stack
}

@Composable
internal fun FeatureRoute(route: AppRoute.Feature, stack: SnapshotStateList<AppRoute>, onBack: () -> Unit) {
    when (route.route) {
        FeatureRoutes.CHATS -> ChatListScreen(onBack, onOpen = { stack.add(AppRoute.Feature(FeatureRoutes.CHAT, it)) })
        FeatureRoutes.CHAT -> ChatScreen(route.id, onBack)
        FeatureRoutes.REMOTE -> RemoteScreen(route.id.ifEmpty { null }, onBack)
        FeatureRoutes.WALKIE -> WalkieScreen(onBack)
        FeatureRoutes.FOLDERS -> FolderScreen(route.id, onBack)
        FeatureRoutes.SHARES -> SharesScreen(onBack)
        FeatureRoutes.AV -> AvScreen(route.id, onBack)
        FeatureRoutes.CAST -> CastScreen(route.id, onBack)
    }
}
