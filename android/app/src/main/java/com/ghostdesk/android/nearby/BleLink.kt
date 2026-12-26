package com.ghostdesk.android.nearby

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothServerSocket
import android.bluetooth.BluetoothSocket
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.annotation.RequiresApi
import androidx.core.content.ContextCompat
import com.ghostdesk.android.data.AppLog
import java.io.IOException
import java.net.Socket
import kotlin.concurrent.thread

private const val TAG = "NearbyBle"

internal fun hasBluetoothConnect(context: Context): Boolean =
    Build.VERSION.SDK_INT < Build.VERSION_CODES.S ||
        ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED

internal fun bluetoothAdapter(context: Context): BluetoothAdapter? =
    context.getSystemService(BluetoothManager::class.java)?.adapter

private fun BluetoothSocket.closeQuietly() {
    try {
        close()
    } catch (_: IOException) {
        // Already closed or disconnected.
    }
}

private fun BluetoothServerSocket.closeQuietly() {
    try {
        close()
    } catch (_: IOException) {
        // Already closed.
    }
}

/**
 * Insecure L2CAP LE CoC listener (Android 10+). Incoming sockets are wrapped in [StreamSocket]
 * and handed to [serve], which secures them with mutual TLS via `receiveFiles`.
 */
internal class BleLinkServer(
    private val context: Context,
    private val admit: (btAddress: String, drop: () -> Unit) -> NearbyGuard.Visit?,
    private val serve: (Socket, NearbyGuard.Visit, () -> Boolean) -> Unit
) {
    @Volatile
    private var server: BluetoothServerSocket? = null

    @Volatile
    var psm: Int? = null
        private set

    /** Opens the L2CAP server channel and returns its assigned PSM, or null if unavailable. */
    @Synchronized
    fun open(): Int? {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return null
        if (server != null) return psm
        if (!hasBluetoothConnect(context)) return null
        val adapter = bluetoothAdapter(context) ?: return null
        if (!adapter.isEnabled) return null
        val opened = openL2cap(adapter) ?: return null
        server = opened
        val assigned = readPsm(opened)
        if (assigned !in 1..0xFFFF) {
            opened.closeQuietly()
            server = null
            psm = null
            return null
        }
        psm = assigned
        thread(name = "nearby-ble-listen", isDaemon = true) { acceptLoop(opened) }
        return assigned
    }

    @Synchronized
    fun close() {
        val current = server
        server = null
        psm = null
        current?.closeQuietly()
    }

    @RequiresApi(Build.VERSION_CODES.Q)
    @SuppressLint("MissingPermission")
    private fun openL2cap(adapter: BluetoothAdapter): BluetoothServerSocket? = try {
        adapter.listenUsingInsecureL2capChannel()
    } catch (e: SecurityException) {
        AppLog.w(TAG, "Bluetooth L2CAP listen denied: $e")
        null
    } catch (e: IOException) {
        AppLog.w(TAG, "Bluetooth L2CAP listen failed: $e")
        null
    }

    @RequiresApi(Build.VERSION_CODES.Q)
    private fun readPsm(socket: BluetoothServerSocket): Int = socket.psm

    @RequiresApi(Build.VERSION_CODES.Q)
    @SuppressLint("MissingPermission")
    private fun acceptLoop(listener: BluetoothServerSocket) {
        while (server === listener) {
            val client = try {
                listener.accept()
            } catch (_: IOException) {
                if (server === listener) {
                    try {
                        Thread.sleep(200)
                    } catch (_: InterruptedException) {
                        return
                    }
                }
                continue
            } catch (_: SecurityException) {
                break
            }
            val address = try {
                client.remoteDevice?.address.orEmpty()
            } catch (_: SecurityException) {
                ""
            }
            val visit = admit(address) { client.closeQuietly() }
            if (visit == null) {
                client.closeQuietly()
                continue
            }
            val stream = try {
                StreamSocket(client.inputStream, client.outputStream) { client.closeQuietly() }
            } catch (e: IOException) {
                AppLog.w(TAG, "Bluetooth L2CAP streams failed: $e")
                visit.close()
                client.closeQuietly()
                continue
            }
            serve(stream, visit) { server !== listener }
        }
    }
}

/**
 * Dials a peer's L2CAP LE CoC channel and upgrades it to mutual TLS via [nearbySecureStream].
 * Pass a non-null [expectedId] to pin the peer identity, or null during discovery hello probes.
 */
internal fun dialBleLink(
    context: Context,
    route: NearbyRoute,
    expectedId: String?,
    identity: NearbyIdentity,
    ticket: NearbyTicket,
    clock: () -> Long = ::nearbyClock,
    waits: NearbyWaits = NearbyWaits(),
    resolveDevice: (String) -> BluetoothDevice? = { null }
): NearbyLink {
    if (!route.bluetooth || route.btAddress.isEmpty() || route.btPsm !in 1..0xFFFF) {
        throw NearbyException("unreachable")
    }
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) throw NearbyException("unreachable")
    if (!hasBluetoothConnect(context)) throw NearbyException("permission")
    val adapter = bluetoothAdapter(context) ?: throw NearbyException("unreachable")
    if (!adapter.isEnabled) throw NearbyException("unreachable")
    return connectL2cap(adapter, route, expectedId, identity, ticket, clock, waits, resolveDevice)
}

@RequiresApi(Build.VERSION_CODES.Q)
@SuppressLint("MissingPermission")
private fun connectL2cap(
    adapter: BluetoothAdapter,
    route: NearbyRoute,
    expectedId: String?,
    identity: NearbyIdentity,
    ticket: NearbyTicket,
    clock: () -> Long,
    waits: NearbyWaits,
    resolveDevice: (String) -> BluetoothDevice? = { null }
): NearbyLink {
    val device = resolveDevice(route.btAddress) ?: try {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                adapter.getRemoteLeDevice(route.btAddress, BluetoothDevice.ADDRESS_TYPE_RANDOM)
            } catch (_: IllegalArgumentException) {
                adapter.getRemoteDevice(route.btAddress)
            }
        } else {
            adapter.getRemoteDevice(route.btAddress)
        }
    } catch (e: IllegalArgumentException) {
        throw NearbyException("unreachable", e)
    }
    val btSocket = try {
        device.createInsecureL2capChannel(route.btPsm)
    } catch (e: SecurityException) {
        throw NearbyException("permission", e)
    } catch (e: IOException) {
        throw NearbyException("unreachable", e)
    }
    val stream = try {
        StreamSocket(btSocket.inputStream, btSocket.outputStream) { btSocket.closeQuietly() }
    } catch (e: IOException) {
        btSocket.closeQuietly()
        throw NearbyException("unreachable", e)
    }
    ticket.attach(stream, orderly = false)
    if (ticket.cancelled) {
        stream.closeQuietly()
        throw NearbyException("unreachable")
    }
    try {
        btSocket.connect()
    } catch (e: SecurityException) {
        stream.closeQuietly()
        throw NearbyException("permission", e)
    } catch (e: IOException) {
        stream.closeQuietly()
        throw NearbyException("unreachable", e)
    }
    if (ticket.cancelled) {
        stream.closeQuietly()
        throw NearbyException("unreachable")
    }
    return nearbySecureStream(stream, expectedId, identity, client = true, clock = clock, handshakeMs = waits.handshake)
}
