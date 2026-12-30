package com.ghostdesk.android.ui.hub

import android.app.Application
import android.content.ClipData
import android.content.ClipDescription
import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.PersistableBundle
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
import com.ghostdesk.android.data.has
import com.ghostdesk.android.data.pickAddress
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
        combine(
            machines, NearbyHub.devices, NearbyHub.pairedDevices, NearbyHub.account,
            combine(NearbyHub.friends, NearbyHub.asked, NearbyHub.asks, ::Triple)
        ) { saved, near, paired, user, (friends, asked, asks) -> hubGroups(saved, near, paired, user, friends, asked, asks) }.stateIn(
            viewModelScope, SharingStarted.Eagerly,
            hubGroups(
                machines.value, NearbyHub.devices.value, NearbyHub.pairedDevices.value, NearbyHub.account.value,
                NearbyHub.friends.value, NearbyHub.asked.value, NearbyHub.asks.value
            )
        )
    val nearbyTransfers: StateFlow<List<NearbyTransfer>> = NearbyHub.transfers

    private val _ownCode = MutableStateFlow("")
    val ownCode: StateFlow<String> = _ownCode.asStateFlow()

    val connect = HubConnect(viewModelScope, NearbyHub.access, NearbyHub::connect, NearbyHub::cancelConnect, ::postMessage, ::open)

    /** "Add by username", kept here to go on behind a new screen. */
    internal val finder = FindPerson { user, code, done -> NearbyHub.net.find(user, code, done) }

    /** The screen to change the username and passkey is open. Kept here, to close also after a rotation. */
    val changingAccount = MutableStateFlow(false)

    private val _accountBusy = MutableStateFlow(false)
    val accountBusy: StateFlow<Boolean> = _accountBusy.asStateFlow()

    private val _accountError = MutableStateFlow<String?>(null)
    val accountError: StateFlow<String?> = _accountError.asStateFlow()

    private val _opening = MutableStateFlow<String?>(null)
    /** The id of the saved computer whose addresses are being asked. */
    val opening: StateFlow<String?> = _opening.asStateFlow()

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

    /** Gives [onReady] the computer at its fastest address. Nothing is saved; a second call meanwhile does nothing. */
    fun open(machine: SavedMachine, onReady: (SavedMachine) -> Unit) {
        if (_opening.value != null) return
        _opening.value = machine.id
        viewModelScope.launch {
            val best = pickAddress(machine, { apiClient.probeStatus(it.url, it.token) })
            _opening.value = null
            // Nobody answered: the viewer shows its own error.
            onReady(if (best == null) machine else machine.copy(baseUrl = best.url, token = best.token))
        }
    }

    fun sendFiles(target: ShareTarget, uris: List<Uri>, own: Boolean = false) {
        when (target) {
            is ShareTarget.Nearby -> NearbyHub.send(getApplication(), target.device, uris, own)?.let(::postMessage)
            is ShareTarget.Computer -> {
                val name = target.machine.name
                AppLog.i("Transfer", "Starting upload of ${uris.size} file(s) to $name")
                FileTransferService.startUpload(getApplication(), target.machine, uris, own)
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
            HubPurpose.CopyUrl -> copyRemoteUrl(grant.machine)
            is HubPurpose.Text -> sendText(grant.machine, purpose.text)
            HubPurpose.View -> Unit
        }
    }

    fun copyRemoteUrl(machine: SavedMachine) {
        val fullUrl = formatRemoteDesktopUrl(machine.baseUrl, machine.token)
        val clipboard = getApplication<Application>().getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
        val clip = ClipData.newPlainText("Lightsout URL", fullUrl)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            clip.description.extras = PersistableBundle().apply {
                putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true)
            }
        }
        clipboard.setPrimaryClip(clip)
        postMessage("Copied remote desktop URL for ${machine.name}")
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

            val checked = results.associate { (m, s) -> m.id to noteStatus(m.id, s) }
            _statuses.update { prev ->
                (prev + checked).filterKeys { machineRepo.getById(it) != null }
            }
            _isRefreshing.value = false
        }
    }

    /** An address that answers for another computer than the entry's does not count as that computer. */
    private fun otherComputer(machine: SavedMachine, status: MachineStatus.Online): Boolean =
        status.deviceId.isNotEmpty() && machine.deviceId.isNotEmpty() && machine.deviceId != status.deviceId

    /** Takes what the computer [id] told about itself, and returns the status to show for it. */
    private fun noteStatus(id: String, status: MachineStatus): MachineStatus {
        val m = machineRepo.getById(id)
        if (m == null || status !is MachineStatus.Online) return status
        if (otherComputer(m, status)) return MachineStatus.Offline("Another computer")
        val updatedName = if (m.name == m.displayHost && status.name.isNotBlank()) status.name else m.name
        if (updatedName != m.name || status.platform != m.platform || status.deviceType != m.deviceType) {
            machineRepo.upsert(
                name = updatedName,
                baseUrl = m.baseUrl,
                token = m.token,
                platform = status.platform,
                deviceType = status.deviceType,
                existingId = m.id
            )
        }
        if (status.deviceId.isNotEmpty()) machineRepo.link(m.id, status.deviceId)
        return status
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
            // The entry may have become one with another while the computer was asked.
            var card = machineRepo.getById(saved.id) ?: machines.value.firstOrNull { it.has(saved.baseUrl) } ?: saved
            var shown = status
            if (status is MachineStatus.Online && otherComputer(card, status)) {
                shown = MachineStatus.Offline("Another computer")
            } else if (status is MachineStatus.Online && card.id == saved.id) {
                card = machineRepo.upsert(
                    name = customName.trim().ifBlank { status.name.ifBlank { saved.name } },
                    baseUrl = saved.baseUrl,
                    token = saved.token,
                    platform = status.platform,
                    deviceType = status.deviceType,
                    existingId = saved.id
                )
                if (status.deviceId.isNotEmpty()) card = machineRepo.link(card.id, status.deviceId) ?: card
            }
            _statuses.update { it - saved.id + (card.id to shown) }
            onSaved(card)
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
