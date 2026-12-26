package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.NearbyWho

/** What decides which parts of [NearbyHub] run. */
internal data class NearbyNeeds(
    /** Started activities. Two overlap while the screen turns. */
    val activities: Int = 0,
    val service: Boolean = false,
    /** A transfer is [NearbyTransfer.running]. */
    val busy: Boolean = false,
    val settings: AppSettings = AppSettings(),
    /** There is a username and passkey. */
    val account: Boolean = false,
    /** In a walkie-talkie channel, whose voice still plays without the app. */
    val walkie: Boolean = false
) {
    val app: Boolean get() = activities > 0
    val run: Boolean get() = app || service

    /** Found by others, and open to requests. The service may also run only to finish a transfer. */
    val visible: Boolean get() = settings.who != NearbyWho.NOBODY && (app || service && settings.receiveInBackground)
    /** Keep discovering peers while "Ready to receive" keeps the service running in the background. */
    val browse: Boolean get() = app || service && settings.receiveInBackground

    /** Advertise over BLE only while visible and not hidden from everyone. */
    val bleAdvertise: Boolean get() = settings.bluetoothWithoutNetwork && visible

    /** Scan over BLE while the app is open; brief 20 s scans are added via [shouldBleScan]. */
    val bleScan: Boolean get() = settings.bluetoothWithoutNetwork && app

    /** Whether BLE scanning should run right now (always paused while a Bluetooth HID controller is connected). */
    fun shouldBleScan(briefScan: Boolean = false, hidConnected: Boolean = false): Boolean =
        settings.bluetoothWithoutNetwork && !hidConnected && (bleScan || briefScan)

    /** Android lets only an app on screen start the service, so this waits for that. */
    val startService: Boolean get() = app && !service && (settings.receiveInBackground || busy || walkie)

    /** Whether a pairing may go on. One that the other device started also waits in a notification. */
    fun allows(pairing: NearbyPairing): Boolean = if (pairing.incoming) visible else run
}
