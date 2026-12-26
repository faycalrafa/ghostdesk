package com.ghostdesk.android.ui.remote

import android.hardware.input.InputManager
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.ui.viewer.ControllerAxes
import com.ghostdesk.android.ui.viewer.ControllerState

/** A controller paired with this phone. The first one pressed is used until it goes away. Main thread. */
internal class PhysicalPad(private val changed: (ControllerSnapshot) -> Unit, private val active: (Boolean) -> Unit) :
    InputManager.InputDeviceListener {
    private var id: Int? = null
    private var state: ControllerState? = null

    private fun isController(device: InputDevice) = !device.isVirtual &&
        (device.supportsSource(InputDevice.SOURCE_GAMEPAD) || device.supportsSource(InputDevice.SOURCE_JOYSTICK))

    private fun stateOf(device: InputDevice) = ControllerState(
        ControllerAxes { device.getMotionRange(it, InputDevice.SOURCE_JOYSTICK) != null }
    )

    private fun take(device: InputDevice, next: ControllerState) {
        if (id == null) {
            id = device.id
            state = next
            active(true)
        }
        if (id == device.id) changed(next.snapshot())
    }

    /** True when the key is a controller's, so it must not act on this phone. */
    fun key(event: KeyEvent): Boolean {
        if (!ControllerState.handles(event.keyCode)) return false
        val device = event.device?.takeIf(::isController) ?: return false
        val down = event.action == KeyEvent.ACTION_DOWN
        if (event.repeatCount > 0 || id == null && !down || id != null && id != device.id) return true
        val current = state ?: stateOf(device)
        current.key(event.keyCode, down)
        take(device, current)
        return true
    }

    fun motion(event: MotionEvent): Boolean {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false
        val device = event.device?.takeIf(::isController) ?: return false
        if (id != null && id != device.id) return true
        val current = state ?: stateOf(device)
        when (event.actionMasked) {
            MotionEvent.ACTION_MOVE -> current.motion(event::getAxisValue)
            MotionEvent.ACTION_CANCEL -> current.motion { 0f }
            else -> return true
        }
        // A stick that drifts does not take over.
        if (id != null || current.snapshot() != ControllerSnapshot()) take(device, current)
        return true
    }

    override fun onInputDeviceAdded(deviceId: Int) = Unit
    override fun onInputDeviceChanged(deviceId: Int) = Unit
    override fun onInputDeviceRemoved(deviceId: Int) {
        if (deviceId != id) return
        id = null
        state = null
        changed(ControllerSnapshot())
        active(false)
    }
}
