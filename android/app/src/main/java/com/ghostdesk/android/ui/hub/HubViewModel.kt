package com.ghostdesk.android.ui.hub

import android.app.Application
import android.net.Uri
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.AuthResult
import com.ghostdesk.android.data.FileTransferService
import com.ghostdesk.android.data.HostApiClient
import com.ghostdesk.android.data.MachineRepository
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.UrlParser
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.ui.share.PendingShare
import com.ghostdesk.android.ui.share.ShareTarget
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

private const val RESULTS_SHOWN = 3

/** What the Hub shows: everything running, and the newest results. The user just gave a refusal, so it is left out. */
internal fun shownTransfers(all: List<NearbyTransfer>): List<NearbyTransfer> {
    val cards = all.filterNot { it.incoming && (it.state == null || it.reason == "declined") }
    val results = cards.filter { it.finished }.take(RESULTS_SHOWN)
    return cards.filter { !it.finished || it in results }
}

class HubViewModel(app: Application) : AndroidViewModel(app) {
    val machineRepo = MachineRepository.shared(app)
    val settingsRepo = NearbyHub.settings(app)
    val apiClient = HostApiClient()

    val machines: StateFlow<List<SavedMachine>> = machineRepo.machines
    val settings: StateFlow<AppSettings> = settingsRepo.settings

    private val _statuses = MutableStateFlow<Map<String, MachineStatus>>(emptyMap())
    val statuses: StateFlow<Map<String, MachineStatus>> = _statuses.asStateFlow()

    private val _isRefreshing = MutableStateFlow(false)
    val isRefreshing: StateFlow<Boolean> = _isRefreshing.asStateFlow()

    private val _message = MutableStateFlow<String?>(null)
    val message: StateFlow<String?> = _message.asStateFlow()

    val groups: StateFlow<List<HubGroup>> =
        combine(machines, NearbyHub.devices, NearbyHub.pairedDevices, NearbyHub.account, ::hubGroups).stateIn(
            viewModelScope, SharingStarted.Eagerly,
            hubGroups(machines.value, NearbyHub.devices.value, NearbyHub.pairedDevices.value, NearbyHub.account.value)
        )
    val nearbyTransfers: StateFlow<List<NearbyTransfer>> = NearbyHub.transfers

    private val _ownCode = MutableStateFlow("")
    val ownCode: StateFlow<String> = _ownCode.asStateFlow()

    val connect = HubConnect(viewModelScope, NearbyHub.access, NearbyHub::connect, NearbyHub::cancelConnect, ::postMessage)

    /** The screen to change the username and passkey is open. Kept here, to close also after a rotation. */
    val changingAccount = MutableStateFlow(false)

    private val _accountBusy = MutableStateFlow(false)
    val accountBusy: StateFlow<Boolean> = _accountBusy.asStateFlow()

    private val _accountError = MutableStateFlow<String?>(null)
    val accountError: StateFlow<String?> = _accountError.asStateFlow()

    /** What another app shared, until it is sent or dismissed. */
    val share = MutableStateFlow<PendingShare?>(null)

    /** Who gets the files being picked. Kept here because the screen may be made anew behind the picker. */
    var pickTarget: ShareTarget? = null

    init {
        refreshAllStatuses()
        viewModelScope.launch {
            groups.collect { list ->
                for (item in list.flatMap { it.items }) {
                    val machine = item.machine ?: continue
                    val device = item.device ?: continue
                    machineRepo.link(machine.id, device.id, hubTailnetUrl(device))
                }
            }
        }
        viewModelScope.launch(Dispatchers.IO) {
            // The hub logs why it failed.
            _ownCode.value = runCatching { nearbyCode(NearbyIdentity.load().id) }.getOrNull().orEmpty()
        }
    }

    fun sendFiles(target: ShareTarget, uris: List<Uri>) {
        when (target) {
            is ShareTarget.Nearby -> NearbyHub.send(getApplication(), target.device, uris)?.let(::postMessage)
            is ShareTarget.Computer -> {
                val name = target.machine.name
                AppLog.i("Transfer", "Starting upload of ${uris.size} file(s) to $name")
                FileTransferService.startUpload(getApplication(), target.machine, uris)
                postMessage(if (uris.size == 1) "Uploading file to $name…" else "Uploading ${uris.size} files to $name…")
            }
        }
    }

    fun sendText(target: ShareTarget, text: String) {
        when (target) {
            is ShareTarget.Computer -> sendText(target.machine, text)
            // Only paired computers are offered without a saved address.
            is ShareTarget.Nearby -> itemOf(target.device.id)?.let { connect.start(it, HubPurpose.Text(text)) }
        }
    }

    private fun itemOf(deviceId: String): HubItem? =
        groups.value.flatMap { it.items }.find { it.device?.id == deviceId }

    /** What a grant is for, once the viewer is not it. */
    fun useGrant(grant: HubGrant) {
        when (val purpose = grant.purpose) {
            HubPurpose.Paste -> pasteLocalClipboardToMachine(grant.machine)
            is HubPurpose.Text -> sendText(grant.machine, purpose.text)
            HubPurpose.View -> Unit
        }
    }

    /** Takes a moment, and goes on behind a new screen. */
    fun saveAccount(user: String, passkey: String) {
        _accountBusy.value = true
        _accountError.value = null
        NearbyHub.setAccount(user, passkey) { problem -> accountDone(problem) { changingAccount.value = false } }
    }

    fun removeAccount() {
        _accountBusy.value = true
        NearbyHub.removeAccount { problem -> accountDone(problem) { problem?.let(::postMessage) } }
    }

    private fun accountDone(problem: String?, done: () -> Unit) {
        viewModelScope.launch {
            _accountBusy.value = false
            _accountError.value = problem
            if (problem == null) done()
        }
    }

    fun clearAccountError() {
        _accountError.value = null
    }

    private fun sendText(machine: SavedMachine, text: String) {
        viewModelScope.launch {
            when (val res = apiClient.postClipboardText(machine.baseUrl, machine.token, text)) {
                AuthResult.Success -> {
                    AppLog.i("Share", "Sent shared text (${text.length} chars) to ${machine.name}")
                    postMessage("Sent text to ${machine.name} clipboard")
                }
                is AuthResult.Failure -> {
                    AppLog.w("Share", "Clipboard send failed to ${machine.name}: ${res.message}")
                    postMessage("Clipboard send failed: ${res.message}")
                }
            }
        }
    }

    /** Also takes away older results, which would otherwise come up in its place. */
    fun dismissTransfer(id: String) {
        val all = NearbyHub.transfers.value
        val shown = shownTransfers(all).toSet()
        all.filter { it.id == id || it.finished && it !in shown }.forEach { NearbyHub.dismiss(it.id) }
    }

    fun clearMessage() {
        _message.value = null
    }

    fun refreshAllStatuses() {
        val list = machines.value
        if (list.isEmpty()) {
            _statuses.value = emptyMap()
            return
        }
        viewModelScope.launch {
            _isRefreshing.value = true
            _statuses.update { prev ->
                prev + list.associate { it.id to MachineStatus.Checking }
            }
            val results = list.map { machine ->
                async {
                    val status = apiClient.probeStatus(machine.baseUrl, machine.token)
                    machine to status
                }
            }.awaitAll()

            _statuses.update { prev ->
                val next = prev.toMutableMap()
                for ((m, s) in results) {
                    next[m.id] = s
                    if (s is MachineStatus.Online) {
                        val updatedName = if (m.name == m.displayHost && s.name.isNotBlank()) s.name else m.name
                        if (updatedName != m.name || s.platform != m.platform || s.deviceType != m.deviceType) {
                            machineRepo.upsert(
                                name = updatedName,
                                baseUrl = m.baseUrl,
                                token = m.token,
                                platform = s.platform,
                                deviceType = s.deviceType,
                                existingId = m.id
                            )
                        }
                    }
                }
                next
            }
            _isRefreshing.value = false
        }
    }

    fun saveFromInput(
        rawUrl: String,
        customName: String,
        token: String,
        existingId: String? = null,
        onSaved: (SavedMachine) -> Unit
    ) {
        val parsed = UrlParser.parse(rawUrl, fallbackToken = token)
        if (parsed == null) {
            _message.value = "Enter a valid host URL or IP address"
            return
        }
        val finalName = customName.trim().ifBlank { parsed.suggestedName }
        val finalToken = token.trim().ifBlank { parsed.token }

        val saved = machineRepo.upsert(
            name = finalName,
            baseUrl = parsed.baseUrl,
            token = finalToken,
            existingId = existingId
        )

        viewModelScope.launch {
            _statuses.update { it + (saved.id to MachineStatus.Checking) }
            if (saved.token.isNotBlank()) {
                when (val auth = apiClient.authenticate(saved.baseUrl, saved.token)) {
                    is AuthResult.Success -> Unit
                    is AuthResult.Failure -> _message.value = "Saved, auth warning: ${auth.message}"
                }
            }
            val status = apiClient.probeStatus(saved.baseUrl, saved.token)
            _statuses.update { it + (saved.id to status) }
            if (status is MachineStatus.Online) {
                val resolvedName = customName.trim().ifBlank { status.name.ifBlank { saved.name } }
                val updated = machineRepo.upsert(
                    name = resolvedName,
                    baseUrl = saved.baseUrl,
                    token = saved.token,
                    platform = status.platform,
                    deviceType = status.deviceType,
                    existingId = saved.id
                )
                onSaved(updated)
            } else {
                onSaved(saved)
            }
        }
    }

    fun handleQrPayload(raw: String, onPaired: (SavedMachine) -> Unit) {
        val parsed = UrlParser.parse(raw)
        if (parsed == null) {
            _message.value = "QR code is not a valid GhostDesk URL"
            return
        }
        val saved = machineRepo.upsert(
            name = parsed.suggestedName,
            baseUrl = parsed.baseUrl,
            token = parsed.token
        )
        viewModelScope.launch {
            _statuses.update { it + (saved.id to MachineStatus.Checking) }
            if (saved.token.isNotBlank()) {
                val auth = apiClient.authenticate(saved.baseUrl, saved.token)
                if (auth is AuthResult.Failure) {
                    _message.value = "Auth failed: ${auth.message}"
                }
            }
            val status = apiClient.probeStatus(saved.baseUrl, saved.token)
            _statuses.update { it + (saved.id to status) }
            val finalMachine = if (status is MachineStatus.Online) {
                machineRepo.upsert(
                    name = status.name.ifBlank { saved.name },
                    baseUrl = saved.baseUrl,
                    token = saved.token,
                    platform = status.platform,
                    deviceType = status.deviceType,
                    existingId = saved.id
                )
            } else {
                saved
            }
            onPaired(finalMachine)
        }
    }

    fun deleteMachine(id: String) {
        machineRepo.delete(id)
        _statuses.update { it - id }
    }

    fun updateSettings(transform: (AppSettings) -> AppSettings) {
        settingsRepo.update(transform)
    }

    fun postMessage(text: String) {
        _message.value = text
    }

    fun pasteLocalClipboardToMachine(machine: SavedMachine) {
        viewModelScope.launch { _message.value = pastePhoneClipboard(getApplication(), apiClient, machine) }
    }
}
