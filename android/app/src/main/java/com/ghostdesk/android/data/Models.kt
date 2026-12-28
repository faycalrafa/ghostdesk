package com.ghostdesk.android.data

import kotlinx.serialization.SerialName
import kotlinx.serialization.EncodeDefault
import kotlinx.serialization.ExperimentalSerializationApi
import kotlinx.serialization.Serializable

@Serializable
enum class ThemeMode {
    DARK,
    LIGHT
}

/** Which devices nearby may find this phone, send to it and pair with it. */
@Serializable
enum class NearbyWho {
    @SerialName("everyone") EVERYONE,
    @SerialName("paired") PAIRED,
    @SerialName("nobody") NOBODY
}

/** One more address of a saved computer, with the token that works there. */
@Serializable
data class MachineAddress(val url: String, val token: String = "")

@Serializable
data class SavedMachine(
    val id: String,
    val name: String,
    val baseUrl: String,
    val token: String = "",
    val platform: String = "",
    val deviceType: String = "",
    val lastConnectedMs: Long = 0L,
    val addedAtMs: Long = System.currentTimeMillis(),
    /** The nearby device that this computer is; empty when none is known. */
    val deviceId: String = "",
    /** Its address on Tailscale, when known. */
    val tailnetUrl: String = "",
    /** Every other known address than [baseUrl]. */
    val addresses: List<MachineAddress> = emptyList()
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
    val receiveInBackground: Boolean = true,
    val who: NearbyWho = NearbyWho.EVERYONE,
    /** Own devices control this phone without a question (R11). */
    val ownControl: Boolean = true,
    /** The owner was asked for a username and passkey, or has set them. */
    val setupDone: Boolean = false,
    /** The on-screen gamepad: 1 Xbox, 2 PlayStation, 3 Generic, which sends keys and makes no controller. */
    val gamepadType: Int = 1,
    /** Tell me about new channels nearby. */
    val walkieOn: Boolean = true,
    /** What the walkie-talkie calls this phone; empty: the device name. */
    val callsign: String = "",
    /** The volume-down key is the talk key while the walkie-talkie screen is open. */
    val walkieVolumeKey: Boolean = false,
    /** Find and be found over Bluetooth when there is no network. */
    val bluetoothWithoutNetwork: Boolean = true,
    /** Search the networks of the routers above ours. */
    val lookBehindRouter: Boolean = true,
    /** Reached over the Internet (R6); off sends nothing there. Always written: a file without it is from before 3.2. */
    @OptIn(ExperimentalSerializationApi::class) @EncodeDefault val internet: Boolean = true,
    /** The owner knows that the switch is on: said on the first start, or on the card above the chats. */
    val internetTold: Boolean = false,
    /** Android's question for notifications was answered once. */
    val notifyAsked: Boolean = false,
    /** The card about notifications above the chats was closed. */
    val notifyLater: Boolean = false,
    /** Empty: the usual relays. */
    val internetRelays: List<String> = emptyList()
)

sealed interface MachineStatus {
    data object Unknown : MachineStatus
    data object Checking : MachineStatus
    data class Online(
        val name: String,
        val platform: String,
        val deviceType: String,
        val connections: Int,
        val rttMs: Long,
        /** The computer's nearby id; empty when it tells none. */
        val deviceId: String = ""
    ) : MachineStatus
    data class AuthRequired(val rttMs: Long) : MachineStatus
    data class Offline(val reason: String) : MachineStatus
}
