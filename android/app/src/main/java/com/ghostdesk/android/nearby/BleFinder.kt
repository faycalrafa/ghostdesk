package com.ghostdesk.android.nearby

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.le.AdvertiseCallback
import android.bluetooth.le.AdvertiseData
import android.bluetooth.le.AdvertiseSettings
import android.bluetooth.le.BluetoothLeAdvertiser
import android.bluetooth.le.BluetoothLeScanner
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.ParcelUuid
import androidx.core.content.ContextCompat
import com.ghostdesk.android.data.AppLog
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

private const val TAG = "NearbyBle"

enum class BleStatus { READY, OFF, NO_PERMISSION, UNSUPPORTED_API, NO_HARDWARE }

data class BlePeer(val address: String, val ad: BleAd, val device: BluetoothDevice? = null)

/**
 * Checks whether BLE discover/advertise/connect permissions are granted for the current API level.
 * Below API 29 L2CAP LE CoC is unavailable.
 */
fun bleHasPermissions(context: Context): Boolean = when {
    Build.VERSION.SDK_INT >= Build.VERSION_CODES.S -> {
        ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED &&
            ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED &&
            ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_ADVERTISE) == PackageManager.PERMISSION_GRANTED
    }
    Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q -> {
        // Android 10-11 require ACCESS_FINE_LOCATION to receive BLE scan results.
        ContextCompat.checkSelfPermission(context, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
    }
    else -> false
}

private fun hasAdvertisePermission(context: Context): Boolean =
    Build.VERSION.SDK_INT < Build.VERSION_CODES.S ||
        ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_ADVERTISE) == PackageManager.PERMISSION_GRANTED

private fun hasScanPermission(context: Context): Boolean = when {
    Build.VERSION.SDK_INT >= Build.VERSION_CODES.S ->
        ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED
    Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q ->
        // Android 10-11 require ACCESS_FINE_LOCATION to receive BLE scan results.
        ContextCompat.checkSelfPermission(context, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
    else -> false
}

/**
 * Manages BLE advertising and scanning for GhostDesk's 10-byte service data advertisement.
 * Never auto-enables a turned-off Bluetooth adapter.
 */
internal class BleFinder(
    private val context: Context,
    private val onPeer: (BlePeer) -> Unit
) {
    private val serviceParcelUuid = ParcelUuid(BLE_SERVICE_UUID)
    private val statusNow = MutableStateFlow(computeStatus())

    /** Current BLE readiness without mutating adapter state. */
    val status: StateFlow<BleStatus> = statusNow.asStateFlow()

    private var advertiser: BluetoothLeAdvertiser? = null
    private var advertisingBytes: ByteArray? = null
    private var advertisingBalanced = false
    private var advertising = false

    private var scanner: BluetoothLeScanner? = null
    private var scanning = false
    private var scanOpen = false
    private var hidConnected = false

    private val advertiseCallback = object : AdvertiseCallback() {
        override fun onStartSuccess(settingsInEffect: AdvertiseSettings) {
            AppLog.i(TAG, "BLE advertising started")
        }

        override fun onStartFailure(errorCode: Int) {
            AppLog.w(TAG, "BLE advertising failed: $errorCode")
            advertising = false
            advertisingBytes = null
        }
    }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) = handleResult(result)

        override fun onBatchScanResults(results: MutableList<ScanResult>) {
            results.forEach(::handleResult)
        }

        override fun onScanFailed(errorCode: Int) {
            AppLog.w(TAG, "BLE scan failed: $errorCode")
            scanning = false
        }
    }

    private fun handleResult(result: ScanResult) {
        val raw = result.scanRecord?.getServiceData(serviceParcelUuid) ?: return
        val ad = BleAd.decode(raw) ?: return
        val address = result.device?.address?.uppercase() ?: return
        if (address.isEmpty()) return
        onPeer(BlePeer(address, ad, result.device))
    }

    fun computeStatus(): BleStatus {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return BleStatus.UNSUPPORTED_API
        val adapter = bluetoothAdapter(context) ?: return BleStatus.NO_HARDWARE
        if (!context.packageManager.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE)) return BleStatus.NO_HARDWARE
        if (!bleHasPermissions(context)) return BleStatus.NO_PERMISSION
        if (!adapter.isEnabled) return BleStatus.OFF
        return BleStatus.READY
    }

    fun refreshStatus(): BleStatus = computeStatus().also { statusNow.value = it }

    /** Pauses scanning (keeping advertising on) while the Bluetooth HID controller is connected. */
    @Synchronized
    fun setHidConnected(connected: Boolean) {
        hidConnected = connected
        if (connected) stopScanLocked()
    }

    @Synchronized
    fun advertise(on: Boolean, adBytes: ByteArray?, balanced: Boolean) {
        val state = refreshStatus()
        if (!on || adBytes == null || adBytes.size != BLE_AD_LEN || state != BleStatus.READY || !hasAdvertisePermission(context)) {
            stopAdvertiseLocked()
            return
        }
        if (advertising && advertisingBalanced == balanced && advertisingBytes?.contentEquals(adBytes) == true) return
        stopAdvertiseLocked()
        val adapter = bluetoothAdapter(context) ?: return
        val leAdvertiser = adapter.bluetoothLeAdvertiser ?: run {
            statusNow.value = BleStatus.NO_HARDWARE
            return
        }
        startAdvertiseLocked(leAdvertiser, adBytes, balanced)
    }

    @Synchronized
    fun scan(on: Boolean, open: Boolean) {
        val state = refreshStatus()
        if (!on || hidConnected || state != BleStatus.READY || !hasScanPermission(context)) {
            stopScanLocked()
            return
        }
        if (scanning && scanOpen == open) return
        stopScanLocked()
        val adapter = bluetoothAdapter(context) ?: return
        val leScanner = adapter.bluetoothLeScanner ?: run {
            statusNow.value = BleStatus.NO_HARDWARE
            return
        }
        startScanLocked(leScanner, open)
    }

    @Synchronized
    fun stopAll() {
        stopScanLocked()
        stopAdvertiseLocked()
    }

    @SuppressLint("MissingPermission")
    private fun startAdvertiseLocked(leAdvertiser: BluetoothLeAdvertiser, adBytes: ByteArray, balanced: Boolean) {
        val settings = AdvertiseSettings.Builder()
            .setAdvertiseMode(if (balanced) AdvertiseSettings.ADVERTISE_MODE_BALANCED else AdvertiseSettings.ADVERTISE_MODE_LOW_POWER)
            .setConnectable(true)
            .setTimeout(0)
            .setTxPowerLevel(AdvertiseSettings.ADVERTISE_TX_POWER_MEDIUM)
            .build()
        // Flags (3 B) + 128-bit service data with 10 B payload (28 B) = exact 31 B legacy ad packet.
        val data = AdvertiseData.Builder()
            .setIncludeDeviceName(false)
            .setIncludeTxPowerLevel(false)
            .addServiceData(serviceParcelUuid, adBytes)
            .build()
        val scanResponse = AdvertiseData.Builder()
            .setIncludeDeviceName(false)
            .setIncludeTxPowerLevel(false)
            .addServiceUuid(serviceParcelUuid)
            .build()
        try {
            leAdvertiser.startAdvertising(settings, data, scanResponse, advertiseCallback)
            advertiser = leAdvertiser
            advertisingBytes = adBytes.copyOf()
            advertisingBalanced = balanced
            advertising = true
        } catch (e: SecurityException) {
            AppLog.w(TAG, "BLE advertise denied: $e")
            statusNow.value = BleStatus.NO_PERMISSION
        } catch (e: IllegalStateException) {
            AppLog.w(TAG, "BLE advertise unavailable: $e")
            statusNow.value = BleStatus.OFF
        }
    }

    @SuppressLint("MissingPermission")
    private fun stopAdvertiseLocked() {
        val current = advertiser
        advertiser = null
        advertising = false
        advertisingBytes = null
        if (current != null && hasAdvertisePermission(context)) {
            runCatching { current.stopAdvertising(advertiseCallback) }
        }
    }

    @SuppressLint("MissingPermission")
    private fun startScanLocked(leScanner: BluetoothLeScanner, open: Boolean) {
        val filters = if (open) {
            null
        } else {
            listOf(
                ScanFilter.Builder().setServiceUuid(serviceParcelUuid).build(),
                ScanFilter.Builder().setServiceData(serviceParcelUuid, byteArrayOf(), byteArrayOf()).build()
            )
        }
        val settings = ScanSettings.Builder()
            .setScanMode(if (open) ScanSettings.SCAN_MODE_LOW_LATENCY else ScanSettings.SCAN_MODE_LOW_POWER)
            .apply {
                if (open) {
                    setCallbackType(ScanSettings.CALLBACK_TYPE_ALL_MATCHES)
                    setMatchMode(ScanSettings.MATCH_MODE_AGGRESSIVE)
                }
            }
            .build()
        try {
            leScanner.startScan(filters, settings, scanCallback)
            scanner = leScanner
            scanning = true
            scanOpen = open
        } catch (e: SecurityException) {
            AppLog.w(TAG, "BLE scan denied: $e")
            statusNow.value = BleStatus.NO_PERMISSION
        } catch (e: IllegalStateException) {
            AppLog.w(TAG, "BLE scan unavailable: $e")
            statusNow.value = BleStatus.OFF
        }
    }

    @SuppressLint("MissingPermission")
    private fun stopScanLocked() {
        val current = scanner
        scanner = null
        scanning = false
        if (current != null && hasScanPermission(context)) {
            runCatching { current.stopScan(scanCallback) }
        }
    }
}
