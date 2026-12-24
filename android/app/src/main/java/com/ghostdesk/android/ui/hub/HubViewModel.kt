package com.ghostdesk.android.ui.hub

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.AuthResult
import com.ghostdesk.android.data.HostApiClient
import com.ghostdesk.android.data.MachineRepository
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.SettingsRepository
import com.ghostdesk.android.data.UrlParser
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

class HubViewModel(app: Application) : AndroidViewModel(app) {
    val machineRepo = MachineRepository(app)
    val settingsRepo = SettingsRepository(app)
    val apiClient = HostApiClient()

    val machines: StateFlow<List<SavedMachine>> = machineRepo.machines
    val settings: StateFlow<AppSettings> = settingsRepo.settings

    private val _statuses = MutableStateFlow<Map<String, MachineStatus>>(emptyMap())
    val statuses: StateFlow<Map<String, MachineStatus>> = _statuses.asStateFlow()

    private val _isRefreshing = MutableStateFlow(false)
    val isRefreshing: StateFlow<Boolean> = _isRefreshing.asStateFlow()

    private val _message = MutableStateFlow<String?>(null)
    val message: StateFlow<String?> = _message.asStateFlow()

    init {
        refreshAllStatuses()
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
}
