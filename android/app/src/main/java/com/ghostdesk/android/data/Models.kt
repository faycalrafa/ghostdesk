package com.ghostdesk.android.data

import kotlinx.serialization.Serializable

@Serializable
enum class ThemeMode {
    DARK,
    LIGHT
}

@Serializable
data class SavedMachine(
    val id: String,
    val name: String,
    val baseUrl: String,
    val token: String = "",
    val platform: String = "",
    val deviceType: String = "",
    val lastConnectedMs: Long = 0L,
    val addedAtMs: Long = System.currentTimeMillis()
) {
    val displayHost: String
        get() = baseUrl
            .removePrefix("https://")
            .removePrefix("http://")
            .trimEnd('/')
}

@Serializable
data class AppSettings(
    val themeMode: ThemeMode = ThemeMode.DARK,
    val autoReconnectLast: Boolean = false,
    val keepScreenAwake: Boolean = true,
    val autoSyncClipboard: Boolean = true,
    val receiveInBackground: Boolean = false,
    val nearbyVisible: Boolean = true
)

sealed interface MachineStatus {
    data object Unknown : MachineStatus
    data object Checking : MachineStatus
    data class Online(
        val name: String,
        val platform: String,
        val deviceType: String,
        val connections: Int,
        val rttMs: Long
    ) : MachineStatus
    data class AuthRequired(val rttMs: Long) : MachineStatus
    data class Offline(val reason: String) : MachineStatus
}
