package com.ghostdesk.android

import android.net.Uri
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.Stable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.hub.AddEditMachineDialog
import com.ghostdesk.android.ui.hub.HubGroup
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.HubPurpose
import com.ghostdesk.android.ui.hub.HubViewModel
import com.ghostdesk.android.ui.hub.StrangerSheet
import com.ghostdesk.android.ui.nearby.LinkBanner
import com.ghostdesk.android.ui.nearby.NearbyRequestDialog
import com.ghostdesk.android.ui.nearby.PromptDialog
import com.ghostdesk.android.ui.settings.SettingsSheet
import com.ghostdesk.android.ui.share.ShareFlow
import com.ghostdesk.android.ui.share.ShareTarget

/** Which windows are open above the screens. The two that are handed in outlive a rebuilt screen. */
@Stable
internal class OpenDialogs(settingsState: MutableState<Boolean>, strangerState: MutableState<String?>) {
    /** "Add by link", or the change of [editing]. */
    var adding by mutableStateOf(false)
    var editing by mutableStateOf<SavedMachine?>(null)
    var settings by settingsState

    /** The key of the device whose sheet is open. */
    var stranger by strangerState
}

@Composable
internal fun rememberOpenDialogs(): OpenDialogs {
    val settings = rememberSaveable { mutableStateOf(false) }
    val stranger = rememberSaveable { mutableStateOf<String?>(null) }
    return remember { OpenDialogs(settings, stranger) }
}

/** Everything that can lie above any screen: windows the user opened, and what other devices and apps ask. */
@Composable
internal fun AppDialogs(
    viewModel: HubViewModel, open: OpenDialogs, groups: List<HubGroup>, stack: MutableList<AppRoute>,
    pickFilesFor: (ShareTarget) -> Unit, addFriendOf: (HubItem) -> (() -> Unit)?,
    onLaunchViewer: (SavedMachine) -> Unit, onSendFiles: (ShareTarget, List<Uri>) -> Unit
) {
    val tv = LocalTv.current
    val settings by viewModel.settings.collectAsState()
    val pending by viewModel.connect.pending.collectAsState()
    val account by NearbyHub.account.collectAsState()
    val nearbyTransfers by viewModel.nearbyTransfers.collectAsState()
    val share by viewModel.share.collectAsState()
    val pairedDevices by NearbyHub.pairedDevices.collectAsState()
    val prompts by NearbyHub.services.prompts.collectAsState()

    if (open.adding) {
        val currentEdit = open.editing
        AddEditMachineDialog(
            initial = currentEdit,
            onDismiss = {
                open.adding = false
                open.editing = null
            },
            onSave = { url, name, token ->
                open.adding = false
                open.editing = null
                viewModel.saveFromInput(
                    rawUrl = url,
                    customName = name,
                    token = token,
                    existingId = currentEdit?.id
                ) { saved ->
                    if (currentEdit == null) {
                        viewModel.open(saved, onLaunchViewer)
                    }
                }
            }
        )
    }

    if (open.settings) {
        SettingsSheet(
            settings = settings,
            onUpdate = viewModel::updateSettings,
            pairedDevices = pairedDevices,
            account = account,
            onChangeAccount = {
                open.settings = false
                viewModel.clearAccountError()
                viewModel.changingAccount.value = true
            },
            onRemoveAccount = viewModel::removeAccount,
            onUnpair = NearbyHub::unpair,
            onOpenLogs = {
                open.settings = false
                stack.add(AppRoute.Logs)
            },
            onDismiss = { open.settings = false },
            onOpenShares = {
                open.settings = false
                stack.add(AppRoute.Feature(FeatureRoutes.SHARES))
            }
        )
    }

    groups.flatMap { it.items }.find { it.key == open.stranger }?.let { item ->
        StrangerSheet(
            item = item,
            waiting = pending.any { it.key == item.key },
            onSendFiles = {
                open.stranger = null
                item.device?.let { pickFilesFor(ShareTarget.Nearby(it)) }
            },
            onAsk = { viewModel.connect.start(item, HubPurpose.View) },
            onCancel = { viewModel.connect.cancel(item.key) },
            onDismiss = {
                open.stranger = null
                viewModel.connect.cancel(item.key)
            },
            onAddFriend = addFriendOf(item)?.let { add -> { open.stranger = null; add() } }
        )
    }

    // Sharing from a TV is not offered.
    share?.takeUnless { tv }?.let { waiting ->
        ShareFlow(
            share = waiting,
            groups = groups,
            onSelect = { target ->
                viewModel.share.value = null
                if (waiting.uris.isNotEmpty()) onSendFiles(target, waiting.uris)
                else viewModel.sendText(target, waiting.text.orEmpty())
            },
            onDismiss = { viewModel.share.value = null },
            onMessage = viewModel::postMessage
        )
    }

    val devices by NearbyHub.devices.collectAsState()
    LinkBanner(devices)

    // Last, so these lie above everything else, but only one at a time: the others wait. The oldest request comes first.
    val request = nearbyTransfers.lastOrNull { it.incoming && it.state == null }
    if (request != null) {
        NearbyRequestDialog(request, onAnswer = { NearbyHub.answer(request.id, it) })
    } else {
        prompts.firstOrNull()?.let { prompt ->
            PromptDialog(prompt, account, onAnswer = { NearbyHub.answer(prompt.id, it) })
        }
    }
}
