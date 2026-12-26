package com.ghostdesk.android.ui.remote

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.RequiresApi
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LifecycleStartEffect
import com.ghostdesk.android.remote.BluetoothLink
import com.ghostdesk.android.remote.BluetoothRemote
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import kotlinx.coroutines.delay

private const val UNSUPPORTED = "This phone cannot act as a Bluetooth controller. Its maker switched that off."
private const val VISIBLE_SECONDS = 120

private val PERMISSIONS =
    if (Build.VERSION.SDK_INT >= 31) arrayOf(Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_ADVERTISE)
    else emptyArray()

private fun permitted(context: Context) = PERMISSIONS.all {
    ContextCompat.checkSelfPermission(context, it) == PackageManager.PERMISSION_GRANTED
}

/** What the screen knows about Bluetooth while it is chosen. */
class BluetoothSetup(
    /** Null until this phone may be a controller, and before Android 9 or without Bluetooth. */
    val remote: BluetoothRemote?,
    val possible: Boolean,
    val permitted: Boolean,
    val enabled: Boolean,
    val bonded: List<BluetoothDevice>,
    val askPermission: () -> Unit
)

/** Registers this phone as a controller only while [on] and on view. */
@SuppressLint("MissingPermission")
@Composable
fun rememberBluetooth(on: Boolean): BluetoothSetup {
    val context = LocalContext.current
    val adapter: BluetoothAdapter? = remember { context.getSystemService(BluetoothManager::class.java)?.adapter }
    val possible = Build.VERSION.SDK_INT >= 28 && adapter != null
    var granted by remember { mutableStateOf(permitted(context)) }
    var enabled by remember { mutableStateOf(false) }
    var bonded by remember { mutableStateOf(emptyList<BluetoothDevice>()) }
    var remote by remember { mutableStateOf<BluetoothRemote?>(null) }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        granted = permitted(context)
    }
    val askPermission = { ask.launch(PERMISSIONS) }

    LaunchedEffect(on) {
        if (on && possible && !granted) askPermission()
        while (on && possible) {
            granted = permitted(context)
            enabled = granted && adapter?.isEnabled == true
            bonded = if (enabled) adapter?.bondedDevices.orEmpty().toList() else emptyList()
            delay(1000) // a device paired just now shows up
        }
    }
    LifecycleStartEffect(on, enabled) {
        val made = if (on && enabled && adapter != null && Build.VERSION.SDK_INT >= 28) {
            BluetoothRemote(context.applicationContext, adapter)
        } else {
            null
        }
        remote = made
        onStopOrDispose {
            if (Build.VERSION.SDK_INT >= 28) made?.close()
            remote = null
        }
    }
    return BluetoothSetup(remote, possible, granted, enabled, bonded, askPermission)
}

/** Choose, pair, connect: shown until a device is connected. */
@Composable
fun BluetoothPane(setup: BluetoothSetup) {
    if (Build.VERSION.SDK_INT >= 28) {
        BluetoothSteps(setup)
    } else {
        GhostState(GhostMood.CALM, "Not available", "This needs Android 9 or newer.", Modifier.padding(24.dp))
    }
}

@RequiresApi(28)
@SuppressLint("MissingPermission")
@Composable
private fun BluetoothSteps(setup: BluetoothSetup) {
    val link = setup.remote?.link?.collectAsState()?.value ?: BluetoothLink()
    val start = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {}
    fun open(intent: Intent) {
        runCatching { start.launch(intent) }
    }
    when {
        !setup.possible || link.unsupported ->
            GhostState(GhostMood.CALM, "Not available", UNSUPPORTED, Modifier.padding(24.dp))
        !setup.permitted -> GhostState(
            GhostMood.READ, "Permission needed", "Allow GhostDesk to use devices nearby over Bluetooth.",
            Modifier.padding(24.dp)
        ) { Button(onClick = setup.askPermission) { Text("Allow") } }
        !setup.enabled -> GhostState(
            GhostMood.SLEEP, "Bluetooth is off", "Turn it on to use this phone as a controller.", Modifier.padding(24.dp)
        ) { Button(onClick = { open(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE)) }) { Text("Turn on") } }
        else -> Column(
            Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp), horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Text(
                when {
                    link.connecting.isNotEmpty() -> "Connecting to ${link.connecting}…"
                    link.ready -> "Choose a paired device. A new one: make this phone visible, then pair from there."
                    else -> "Getting ready…"
                },
                style = MaterialTheme.typography.bodyMedium, textAlign = TextAlign.Center,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            for (device in setup.bonded) {
                OutlinedButton(
                    onClick = { setup.remote?.connect(device) }, enabled = link.ready,
                    shape = MaterialTheme.shapes.small, modifier = Modifier.fillMaxWidth()
                ) { Text(device.name ?: device.address) }
            }
            Button(
                onClick = {
                    open(
                        Intent(BluetoothAdapter.ACTION_REQUEST_DISCOVERABLE)
                            .putExtra(BluetoothAdapter.EXTRA_DISCOVERABLE_DURATION, VISIBLE_SECONDS)
                    )
                },
                enabled = link.ready, shape = MaterialTheme.shapes.small
            ) { Text("Make visible") }
        }
    }
}
