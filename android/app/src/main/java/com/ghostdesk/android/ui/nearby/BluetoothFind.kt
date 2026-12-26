package com.ghostdesk.android.ui.nearby

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.content.Intent
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.nearby.BleStatus
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.hairlineBorder

/**
 * Everything the radios need, asked together: Bluetooth to find devices, and what Android wants before this phone
 * may open a direct Wi-Fi network (nearby Wi-Fi devices, before Android 13 the location).
 */
internal fun nearbyRadioPermissions(sdk: Int): List<String> = buildList {
    if (sdk >= 31) {
        add(Manifest.permission.BLUETOOTH_SCAN)
        add(Manifest.permission.BLUETOOTH_CONNECT)
        add(Manifest.permission.BLUETOOTH_ADVERTISE)
    }
    if (sdk >= 33) add(Manifest.permission.NEARBY_WIFI_DEVICES)
    else {
        add(Manifest.permission.ACCESS_COARSE_LOCATION)
        add(Manifest.permission.ACCESS_FINE_LOCATION)
    }
}

/** What is missing, as a sentence. */
internal fun bluetoothSentence(status: BleStatus, on: Boolean): String = when {
    status == BleStatus.UNSUPPORTED_API -> "This needs Android 10 or newer."
    status == BleStatus.NO_HARDWARE -> "This phone has no Bluetooth that can do this."
    !on && Build.VERSION.SDK_INT < 31 -> "Android asks for the location before it lets an app search with Bluetooth."
    !on -> "Finds GhostDesk devices that share no Wi-Fi with this phone."
    status == BleStatus.NO_PERMISSION -> "Allow GhostDesk to use nearby devices in Android's settings."
    status == BleStatus.OFF -> "Bluetooth is off."
    else -> "Searching with Bluetooth too."
}

@Composable
internal fun bluetoothLine(on: Boolean): String {
    val status by NearbyHub.bleStatus.collectAsState()
    return bluetoothSentence(status, on)
}

/** Asks for the permissions, switches Bluetooth search on and, when the adapter is off, asks to turn it on. */
@Composable
fun rememberBluetoothSetup(onUpdate: ((AppSettings) -> AppSettings) -> Unit): () -> Unit {
    val turnOn = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        NearbyHub.refreshBluetooth()
    }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { granted ->
        onUpdate { it.copy(bluetoothWithoutNetwork = true) }
        NearbyHub.refreshBluetooth()
        // Without the permission the request would fail; the screen then says what is missing.
        val mayAsk = Build.VERSION.SDK_INT < 31 || granted[Manifest.permission.BLUETOOTH_CONNECT] == true
        if (mayAsk && NearbyHub.bleStatus.value == BleStatus.OFF) {
            runCatching { turnOn.launch(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE)) }
                .onFailure { AppLog.w("Nearby", "Bluetooth cannot be turned on from here") }
        }
    }
    return { ask.launch(nearbyRadioPermissions(Build.VERSION.SDK_INT).toTypedArray()) }
}

/** Under an empty list: the way to devices without a network, and what is missing for it. */
@Composable
fun FindWithoutNetwork(
    on: Boolean,
    onUpdate: ((AppSettings) -> AppSettings) -> Unit,
    hasDevices: Boolean = false
) {
    val status by NearbyHub.bleStatus.collectAsState()
    val setup = rememberBluetoothSetup(onUpdate)
    if (on && status == BleStatus.READY && hasDevices) return
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(
            bluetoothSentence(status, on), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        val label = when {
            status == BleStatus.UNSUPPORTED_API || status == BleStatus.NO_HARDWARE -> null
            !on -> "Find devices without Wi-Fi"
            status == BleStatus.OFF -> "Turn on Bluetooth"
            status == BleStatus.NO_PERMISSION -> "Allow"
            else -> null
        }
        if (label != null) {
            OutlinedButton(
                onClick = setup, modifier = Modifier, shape = MaterialTheme.shapes.small, border = hairlineBorder()
            ) { Text(label) }
        }
    }
}
