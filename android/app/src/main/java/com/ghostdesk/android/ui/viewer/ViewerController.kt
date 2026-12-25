package com.ghostdesk.android.ui.viewer

import android.content.Context
import android.hardware.input.InputManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.remote.ControllerSnapshot

/**
 * Reads one physical controller and hands its state to the page. The first controller used is the
 * active one until it disconnects. [evaluate] runs a script in the page and then calls back.
 */
class ViewerController(
    context: Context,
    private val evaluate: (script: String, done: () -> Unit) -> Unit
) : InputManager.InputDeviceListener {
    private val handler = Handler(Looper.getMainLooper())
    private val inputManager = context.getSystemService(Context.INPUT_SERVICE) as InputManager
    private val queue = ControllerQueue()
    private var activeId: Int? = null
    private var state: ControllerState? = null
    private var sentAtMs = 0L
    private var sending = false

    fun start() = inputManager.registerInputDeviceListener(this, handler)

    fun stop() = inputManager.unregisterInputDeviceListener(this)

    /** True when the event came from a controller, so it must not reach the page or act as Back. */
    fun onKey(event: KeyEvent): Boolean {
        if (!ControllerState.handles(event.keyCode)) return false
        val device = event.device?.takeIf(::isController) ?: return false
        val current = claim(device) ?: return true
        val down = event.action == KeyEvent.ACTION_DOWN
        if (event.repeatCount == 0 && (down || event.action == KeyEvent.ACTION_UP)) {
            current.key(event.keyCode, down)
            push(current)
        }
        return true
    }

    fun onMotion(event: MotionEvent): Boolean {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false
        val device = event.device?.takeIf(::isController) ?: return false
        val current = claim(device) ?: return true
        when (event.actionMasked) {
            MotionEvent.ACTION_MOVE -> current.motion(event::getAxisValue)
            MotionEvent.ACTION_CANCEL -> current.motion { 0f }
            else -> return true
        }
        push(current)
        return true
    }

    /** Call when the app goes to the background or the page fails to load: later releases would never be seen. */
    fun release() {
        val id = activeId ?: return
        state = InputDevice.getDevice(id)?.let(::newState)
        queue.offer(ControllerSnapshot())
        flush()
    }

    override fun onInputDeviceAdded(deviceId: Int) = Unit

    override fun onInputDeviceChanged(deviceId: Int) = Unit

    override fun onInputDeviceRemoved(deviceId: Int) {
        if (deviceId != activeId) return
        activeId = null
        state = null
        queue.reset()
        AppLog.i("Viewer", "Controller disconnected")
        evaluate(script("""{"connected":false}""")) {}
    }

    private fun isController(device: InputDevice): Boolean = !device.isVirtual &&
        (device.supportsSource(InputDevice.SOURCE_GAMEPAD) || device.supportsSource(InputDevice.SOURCE_JOYSTICK))

    private fun newState(device: InputDevice) = ControllerState(
        ControllerAxes { device.getMotionRange(it, InputDevice.SOURCE_JOYSTICK) != null }
    )

    /** The state of [device], or null when another controller is active. */
    private fun claim(device: InputDevice): ControllerState? {
        if (activeId == null) {
            activeId = device.id
            queue.reset()
            AppLog.i("Viewer", "Controller in use")
        }
        if (activeId != device.id) return null
        return state ?: newState(device).also { state = it }
    }

    private fun push(current: ControllerState) {
        queue.offer(current.snapshot())
        flush()
    }

    /** One script at a time. A page that reloads never calls back, hence the time limit. */
    private fun flush() {
        val now = SystemClock.uptimeMillis()
        if (sending && now - sentAtMs < 100L) return
        val next = queue.poll() ?: return
        sending = true
        sentAtMs = now
        evaluate(script(next.toJson())) {
            sending = false
            flush()
        }
    }

    private fun script(json: String) = "window.__ghostdeskController && window.__ghostdeskController($json);"
}
