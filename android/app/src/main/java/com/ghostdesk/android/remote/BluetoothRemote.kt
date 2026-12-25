package com.ghostdesk.android.remote

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothHidDevice
import android.bluetooth.BluetoothHidDeviceAppSdpSettings
import android.bluetooth.BluetoothProfile
import android.content.Context
import android.os.Handler
import android.os.Looper
import androidx.annotation.RequiresApi
import com.ghostdesk.android.data.AppLog
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

private const val PROXY_WAIT_MS = 5000L
private const val TYPE_PAUSE_MS = 4L
private const val NOTCH = 120

data class BluetoothLink(
    /** Registered: other devices can be connected. */
    val ready: Boolean = false,
    /** This phone cannot be a Bluetooth keyboard or controller. */
    val unsupported: Boolean = false,
    /** The connected device's name, empty for none. */
    val host: String = "",
    val connecting: String = ""
)

/**
 * This phone as a Bluetooth keyboard, mouse, media remote and controller, from its creation until [close].
 * The caller holds the Bluetooth permissions. All work runs on one thread of its own.
 */
@RequiresApi(28)
@SuppressLint("MissingPermission")
class BluetoothRemote(context: Context, private val adapter: BluetoothAdapter) : RemoteOutput {
    private val now = MutableStateFlow(RemoteState())
    override val state: StateFlow<RemoteState> = now.asStateFlow()
    private val linked = MutableStateFlow(BluetoothLink())
    val link: StateFlow<BluetoothLink> = linked.asStateFlow()

    private val work = Executors.newSingleThreadExecutor { Thread(it, "bluetooth-remote").apply { isDaemon = true } }
    private val main = Handler(Looper.getMainLooper())
    private var proxy: BluetoothHidDevice? = null
    private var host: BluetoothDevice? = null
    private var closed = false

    private val keys = LinkedHashMap<String, HidKey>()
    private val media = LinkedHashMap<String, Int>()
    private var buttons = 0
    private var wheel = 0
    private var pan = 0

    private val noProxy = Runnable { run { if (proxy == null) unsupported() } }

    private val callback = object : BluetoothHidDevice.Callback() {
        override fun onAppStatusChanged(pluggedDevice: BluetoothDevice?, registered: Boolean) {
            linked.update { it.copy(ready = registered) }
            if (!registered) connected(null)
        }

        override fun onConnectionStateChanged(device: BluetoothDevice, state: Int) {
            when (state) {
                BluetoothProfile.STATE_CONNECTED -> connected(device)
                BluetoothProfile.STATE_CONNECTING -> linked.update { it.copy(connecting = nameOf(device)) }
                BluetoothProfile.STATE_DISCONNECTED -> {
                    if (host == null || host == device) connected(null)
                }
            }
        }

        override fun onGetReport(device: BluetoothDevice, type: Byte, id: Byte, bufferSize: Int) {
            val empty = HidReports.empty().firstOrNull { it.first == id.toInt() }?.second
            if (empty != null) proxy?.replyReport(device, type, id, empty)
            else proxy?.reportError(device, BluetoothHidDevice.ERROR_RSP_INVALID_RPT_ID)
        }

        override fun onSetReport(device: BluetoothDevice, type: Byte, id: Byte, data: ByteArray?) {
            proxy?.reportError(device, BluetoothHidDevice.ERROR_RSP_SUCCESS)
        }
    }

    private val service = object : BluetoothProfile.ServiceListener {
        override fun onServiceConnected(profile: Int, found: BluetoothProfile) {
            try {
                work.execute { register(found) }
            } catch (_: RejectedExecutionException) {
                adapter.closeProfileProxy(BluetoothProfile.HID_DEVICE, found)
            }
        }

        private fun register(found: BluetoothProfile) {
            if (closed) return adapter.closeProfileProxy(BluetoothProfile.HID_DEVICE, found)
            main.removeCallbacks(noProxy)
            try {
                val hid = found as BluetoothHidDevice
                proxy = hid
                val sdp = BluetoothHidDeviceAppSdpSettings(
                    "GhostDesk Remote", "Keyboard, mouse and controller", "GhostDesk",
                    BluetoothHidDevice.SUBCLASS1_COMBO, HidReports.descriptor
                )
                if (!hid.registerApp(sdp, null, null, { task -> run(task::run) }, callback)) unsupported()
                else linked.update { it.copy(unsupported = false) }
            } catch (e: SecurityException) {
                AppLog.w("Remote", "Bluetooth: $e")
            }
        }

        override fun onServiceDisconnected(profile: Int) {
            run {
                proxy = null
                linked.update { it.copy(ready = false) }
                connected(null)
            }
        }
    }

    init {
        main.postDelayed(noProxy, PROXY_WAIT_MS)
        if (!adapter.getProfileProxy(context, service, BluetoothProfile.HID_DEVICE)) run { unsupported() }
    }

    /** On the work thread, unless closed. */
    private fun run(block: () -> Unit) {
        try {
            work.execute {
                try {
                    if (!closed) block()
                } catch (e: SecurityException) { // the permission was taken back
                    AppLog.w("Remote", "Bluetooth: $e")
                }
            }
        } catch (_: RejectedExecutionException) {
            // Closed already: everything was released.
        }
    }

    private fun unsupported() {
        linked.update { it.copy(unsupported = true) }
    }

    private fun nameOf(device: BluetoothDevice) = device.name ?: device.address

    private fun connected(device: BluetoothDevice?) {
        host = device
        keys.clear()
        media.clear()
        buttons = 0
        linked.update { it.copy(host = device?.let(::nameOf).orEmpty(), connecting = "") }
        now.value = if (device == null) RemoteState()
        else RemoteState(RemotePhase.OPEN, text = true, pointer = true, nav = true, gamepad = true)
    }

    fun connect(device: BluetoothDevice) = run {
        linked.update { it.copy(connecting = nameOf(device)) }
        if (proxy?.connect(device) != true) linked.update { it.copy(connecting = "") }
    }

    private fun send(id: Int, data: ByteArray) {
        val to = host ?: return
        proxy?.sendReport(to, id, data)
    }

    private fun sendKeys() = send(
        HidReports.KEYBOARD,
        HidReports.keyboard(keys.values.fold(0) { all, k -> all or k.modifiers }, keys.values.map { it.usage })
    )

    private fun hold(name: String, key: HidKey?, down: Boolean) {
        if (!down) keys.remove(name) else keys[name] = key ?: return
        sendKeys()
    }

    override fun action(a: RemoteAction, down: Boolean) = run {
        val name = "a${a.code}"
        val usage = HidKeymap.consumer(a)
        if (usage == null) return@run hold(name, HidKeymap.actionKey(a), down)
        if (down) media[name] = usage else media.remove(name)
        send(HidReports.CONSUMER, HidReports.consumer(media.values.lastOrNull() ?: 0))
    }

    override fun move(dx: Int, dy: Int) = run { send(HidReports.MOUSE, HidReports.mouse(buttons, dx, dy)) }

    override fun button(i: Int, down: Boolean) = run {
        // 0 left, 1 middle, 2 right; a mouse has left, right, middle.
        val bit = when (i) { 0 -> 1; 1 -> 4; else -> 2 }
        buttons = if (down) buttons or bit else buttons and bit.inv()
        send(HidReports.MOUSE, HidReports.mouse(buttons))
    }

    /** A mouse wheel counts whole notches, up and to the right. */
    override fun scroll(dx: Int, dy: Int) = run {
        pan += dx
        wheel -= dy
        val notches = wheel / NOTCH
        val across = pan / NOTCH
        wheel %= NOTCH
        pan %= NOTCH
        if (notches != 0 || across != 0) {
            send(HidReports.MOUSE, HidReports.mouse(buttons, wheel = notches, pan = across))
        }
    }

    override fun text(s: String) = run {
        var at = 0
        var missed = 0
        while (at < s.length) {
            val point = s.codePointAt(at)
            at += Character.charCount(point)
            val key = if (point <= 0x7f) HidKeymap.char(point.toChar()) else null
            if (key == null) {
                missed++
                continue
            }
            send(HidReports.KEYBOARD, HidReports.keyboard(key.modifiers, listOf(key.usage)))
            Thread.sleep(TYPE_PAUSE_MS) // the other device drops keys that come all at once
            sendKeys()
            Thread.sleep(TYPE_PAUSE_MS)
        }
        if (missed > 0) now.update { it.copy(untyped = it.untyped + missed) }
    }

    override fun key(domCode: String, mods: Int, down: Boolean) =
        run { hold("k$domCode", HidKeymap.code(domCode, mods), down) }

    /** Null and an empty state are the same to a Bluetooth controller. */
    override fun gamepad(s: ControllerSnapshot?, type: Int) =
        run { send(HidReports.GAMEPAD, HidReports.gamepad(s ?: ControllerSnapshot())) }

    /** Releases everything, then stops being a controller. */
    override fun close() {
        main.removeCallbacks(noProxy)
        run {
            closed = true
            HidReports.empty().forEach { send(it.first, it.second) }
            val hid = proxy
            if (hid != null) {
                host?.let(hid::disconnect)
                hid.unregisterApp()
                adapter.closeProfileProxy(BluetoothProfile.HID_DEVICE, hid)
            }
            proxy = null
            host = null
        }
        work.shutdown()
    }
}
