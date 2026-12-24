# Master plan — Bluetooth controller support

- Run slug: `bluetooth-controller`
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: auto-approved 2026-12-24 (auto-proceed: owner said "auto proceed till it's pushed to main and
  apk and binary is built and installed on my computer as well as my pixel 5")

## Goal

A controller paired with the phone drives the computer's virtual controller. The Android app reads
it natively and passes its state to the page, which feeds it into the existing `0x20`–`0x22`
messages. No host, Windows or protocol change.

## Inputs read

- `android/CONTEXT.md`, `web/CONTEXT.md`, `tests/CONTEXT.md`, `icm/_rules/02`, `03`, `07`, `08`, `11`
- `android/.../ui/viewer/ViewerActivity.kt`, `ViewerClipboardBridge.kt`, `ViewerHaptics.kt`
- `web/gamepad.js`, `gamepad-model.js`, `gamepad-view.js`, `gamepad-wire.js`, `gamepad.css`,
  `index.html`, `app.js`, `i18n.js`, `i18n/*.json`, `tests/gamepad*.test.mjs`, `.blocks/web-shots.py`
- `linux/src/input/tr_gamepad.h`, `linux/src/host/tr_host_media.c` (contract only)

## Design

- The app calls `window.__ghostdeskController(state)`:
  `{connected: true, buttons: int, lx, ly, rx, ry: -1..1, lt, rt: 0..1}` or `{connected: false}`.
  `buttons` uses the bit order of message `0x21`; positive y is down.
- An old page has no such function, so a new app does nothing there. An old app never calls it.
- One script runs at a time. Waiting stick movement is replaced by newer movement; every button
  change is kept, so a quick tap is not lost on a slow page.
- The page decides everything else: taking over, pausing, "Turn off", and what must be let go first.

## Planning check (2026-12-24, on a copy of the project)

- Android: 19 unit tests pass, 8 of them new. JavaScript: 94 pass, 0 fail. Web smoke passes.
- In headless Chrome with a simulated controller: takeover, disconnect, reconnect, turn off, choosing
  a type and the layout editor behave as specified; no overflow or small touch targets at 412x915
  and 844x390.
- Not checked: a real Bluetooth controller, and real delay. That is the last step below.

## Slice checklist

- [x] Slice 1 — read the controller on Android
- [x] Slice 2 — use it in the viewer
- [x] Slice 3 — docs, site and version

## Slice 1 — read the controller on Android

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ControllerState.kt` | create | `ControllerSnapshot`, `ControllerAxes`, `ControllerState`, `ControllerQueue` |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerController.kt` | create | `ViewerController` (`start`, `stop`, `onKey`, `onMotion`, `release`) |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt` | edit | field `controller`, `onCreate`, `dispatchKeyEvent`, `dispatchGenericMotionEvent`, `onPause`, `onDestroy` |
| `android/app/src/test/java/com/ghostdesk/android/ControllerStateTest.kt` | create | 8 tests |

**Edit instructions**

1. From the repository root, apply this slice's patch. It is the complete change; it was compiled and
   tested on a copy of the project while planning.

```bash
awk '/^```diff slice-1$/{f=1;next} /^```$/{f=0} f' icm/specs/02-plan/output/master-plan.md > /tmp/slice-1.patch
git apply --check /tmp/slice-1.patch && git apply /tmp/slice-1.patch
```

2. If `git apply --check` fails, stop with `fail: deviation — patch 1 does not apply`. Do not
   apply part of it or retype it.

What the patch does, for review:

- Keys count only when they come from a non-virtual gamepad or joystick device and are controller
  keys, so the phone's Back gesture, volume keys and keyboards are untouched.
- While the "Can't reach" screen is up, the controller moves the focus there as usual.
- The first controller used is active; events of a second one are swallowed.
- Going to the background clears the state and sends a neutral one.

```diff slice-1
diff --git a/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ControllerState.kt b/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ControllerState.kt
new file mode 100644
index 0000000..4716e60
--- /dev/null
+++ b/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ControllerState.kt
@@ -0,0 +1,146 @@
+package com.ghostdesk.android.ui.viewer
+
+import android.view.KeyEvent
+import android.view.MotionEvent
+import kotlin.math.hypot
+
+/** What the page receives. Sticks are -1..1 with positive y down, triggers 0..1. */
+data class ControllerSnapshot(
+    val buttons: Int = 0,
+    val lx: Float = 0f,
+    val ly: Float = 0f,
+    val rx: Float = 0f,
+    val ry: Float = 0f,
+    val lt: Float = 0f,
+    val rt: Float = 0f
+) {
+    fun toJson(): String =
+        """{"connected":true,"buttons":$buttons,"lx":$lx,"ly":$ly,"rx":$rx,"ry":$ry,"lt":$lt,"rt":$rt}"""
+}
+
+/** Which axes one controller has. Controllers disagree on where the right stick and triggers are. */
+class ControllerAxes(has: (Int) -> Boolean) {
+    val rightStick: Pair<Int, Int>? = when {
+        has(MotionEvent.AXIS_Z) && has(MotionEvent.AXIS_RZ) -> MotionEvent.AXIS_Z to MotionEvent.AXIS_RZ
+        has(MotionEvent.AXIS_RX) && has(MotionEvent.AXIS_RY) -> MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
+        else -> null
+    }
+    val leftTrigger: List<Int> = listOf(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE).filter(has)
+    val rightTrigger: List<Int> = listOf(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS).filter(has)
+}
+
+/** Turns Android key and motion events of one controller into snapshots. */
+class ControllerState(private val axes: ControllerAxes) {
+    private var keys = 0
+    private var hat = 0
+    private var leftTriggerKey = false
+    private var rightTriggerKey = false
+    private var left = 0f to 0f
+    private var right = 0f to 0f
+    private var leftTrigger = 0f
+    private var rightTrigger = 0f
+
+    fun key(keyCode: Int, down: Boolean) {
+        when (keyCode) {
+            KeyEvent.KEYCODE_BUTTON_L2 -> leftTriggerKey = down
+            KeyEvent.KEYCODE_BUTTON_R2 -> rightTriggerKey = down
+            else -> {
+                val bit = 1 shl (BUTTONS[keyCode] ?: return)
+                keys = if (down) keys or bit else keys and bit.inv()
+            }
+        }
+    }
+
+    fun motion(value: (Int) -> Float) {
+        left = stick(value(MotionEvent.AXIS_X), value(MotionEvent.AXIS_Y))
+        right = axes.rightStick?.let { (x, y) -> stick(value(x), value(y)) } ?: (0f to 0f)
+        leftTrigger = axes.leftTrigger.maxOfOrNull { trigger(value(it)) } ?: 0f
+        rightTrigger = axes.rightTrigger.maxOfOrNull { trigger(value(it)) } ?: 0f
+        val x = value(MotionEvent.AXIS_HAT_X)
+        val y = value(MotionEvent.AXIS_HAT_Y)
+        hat = (if (y <= -0.5f) 1 shl UP else 0) or (if (y >= 0.5f) 1 shl DOWN else 0) or
+            (if (x <= -0.5f) 1 shl LEFT else 0) or (if (x >= 0.5f) 1 shl RIGHT else 0)
+    }
+
+    /** The press of a trigger that also has an axis is ignored: the axis has the full range. */
+    fun snapshot() = ControllerSnapshot(
+        buttons = keys or hat,
+        lx = left.first,
+        ly = left.second,
+        rx = right.first,
+        ry = right.second,
+        lt = if (axes.leftTrigger.isEmpty() && leftTriggerKey) 1f else leftTrigger,
+        rt = if (axes.rightTrigger.isEmpty() && rightTriggerKey) 1f else rightTrigger
+    )
+
+    companion object {
+        const val STICK_REST = 0.12f
+        const val TRIGGER_REST = 0.04f
+        private const val UP = 11
+        private const val DOWN = 12
+        private const val LEFT = 13
+        private const val RIGHT = 14
+
+        /** Key codes to the bits of the 0x21 message. Some controllers send Back and Menu for Select and Start. */
+        private val BUTTONS = mapOf(
+            KeyEvent.KEYCODE_BUTTON_A to 0,
+            KeyEvent.KEYCODE_DPAD_CENTER to 0,
+            KeyEvent.KEYCODE_BUTTON_B to 1,
+            KeyEvent.KEYCODE_BUTTON_X to 2,
+            KeyEvent.KEYCODE_BUTTON_Y to 3,
+            KeyEvent.KEYCODE_BUTTON_L1 to 4,
+            KeyEvent.KEYCODE_BUTTON_R1 to 5,
+            KeyEvent.KEYCODE_BUTTON_SELECT to 6,
+            KeyEvent.KEYCODE_BACK to 6,
+            KeyEvent.KEYCODE_BUTTON_START to 7,
+            KeyEvent.KEYCODE_MENU to 7,
+            KeyEvent.KEYCODE_BUTTON_MODE to 8,
+            KeyEvent.KEYCODE_BUTTON_THUMBL to 9,
+            KeyEvent.KEYCODE_BUTTON_THUMBR to 10,
+            KeyEvent.KEYCODE_DPAD_UP to UP,
+            KeyEvent.KEYCODE_DPAD_DOWN to DOWN,
+            KeyEvent.KEYCODE_DPAD_LEFT to LEFT,
+            KeyEvent.KEYCODE_DPAD_RIGHT to RIGHT
+        )
+
+        /** Volume and media keys are not listed here or in [handles], so they keep working. */
+        fun handles(keyCode: Int): Boolean = keyCode in BUTTONS ||
+            keyCode in KeyEvent.KEYCODE_BUTTON_A..KeyEvent.KEYCODE_BUTTON_MODE ||
+            keyCode in KeyEvent.KEYCODE_BUTTON_1..KeyEvent.KEYCODE_BUTTON_16
+
+        /** Ignores drift around the centre, then grows from zero so there is no jump at its edge. */
+        fun stick(x: Float, y: Float): Pair<Float, Float> {
+            val length = hypot(x, y)
+            if (!length.isFinite() || length <= STICK_REST) return 0f to 0f
+            val scale = ((length - STICK_REST) / (1f - STICK_REST)).coerceAtMost(1f) / length
+            return x * scale to y * scale
+        }
+
+        fun trigger(value: Float): Float =
+            if (!value.isFinite() || value <= TRIGGER_REST) 0f
+            else ((value - TRIGGER_REST) / (1f - TRIGGER_REST)).coerceAtMost(1f)
+    }
+}
+
+/**
+ * Snapshots waiting for the page. Stick movement replaces the last waiting one, so a slow page
+ * never falls behind, but every button change is kept so a quick tap is not lost.
+ */
+class ControllerQueue {
+    private val waiting = ArrayDeque<ControllerSnapshot>()
+    private var last: ControllerSnapshot? = null
+
+    fun offer(next: ControllerSnapshot) {
+        if (next == last) return
+        if (waiting.isNotEmpty() && waiting.last().buttons == next.buttons) waiting.removeLast()
+        waiting.addLast(next)
+        last = next
+    }
+
+    fun poll(): ControllerSnapshot? = waiting.removeFirstOrNull()
+
+    fun reset() {
+        waiting.clear()
+        last = null
+    }
+}
diff --git a/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt b/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt
index 7b54193..86f2e36 100644
--- a/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt
+++ b/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt
@@ -11,6 +11,8 @@ import android.os.Environment
 import android.os.Handler
 import android.os.Looper
 import android.os.SystemClock
+import android.view.KeyEvent
+import android.view.MotionEvent
 import android.view.ViewGroup
 import android.view.WindowManager
 import android.webkit.ConsoleMessage
@@ -97,6 +99,7 @@ class ViewerActivity : ComponentActivity() {
     private var machineName = ""
     private val mainHandler = Handler(Looper.getMainLooper())
     private var loadError by mutableStateOf<String?>(null)
+    private var controller: ViewerController? = null
 
     private val fileChooserLauncher = registerForActivityResult(
         ActivityResultContracts.StartActivityForResult()
@@ -145,6 +148,10 @@ class ViewerActivity : ComponentActivity() {
         }
         AppLog.i("Viewer", "Opening $machineName ($baseUrl)")
 
+        controller = ViewerController(this) { script, done ->
+            webView?.evaluateJavascript(script) { done() } ?: done()
+        }.also { it.start() }
+
         onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
             override fun handleOnBackPressed() {
                 val view = webView
@@ -210,6 +217,13 @@ class ViewerActivity : ComponentActivity() {
         }
     }
 
+    // The error screen has native buttons, so there a controller moves the focus as usual.
+    override fun dispatchKeyEvent(event: KeyEvent): Boolean =
+        (loadError == null && controller?.onKey(event) == true) || super.dispatchKeyEvent(event)
+
+    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean =
+        (loadError == null && controller?.onMotion(event) == true) || super.dispatchGenericMotionEvent(event)
+
     private fun leaveOnSecondPress() {
         val now = SystemClock.elapsedRealtime()
         if (now - lastBackMs < 2000L) {
@@ -389,11 +403,14 @@ class ViewerActivity : ComponentActivity() {
     }
 
     override fun onPause() {
+        controller?.release()
         webView?.onPause()
         super.onPause()
     }
 
     override fun onDestroy() {
+        controller?.stop()
+        controller = null
         mainHandler.removeCallbacksAndMessages(null)
         filePathCallback?.onReceiveValue(null)
         filePathCallback = null
diff --git a/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerController.kt b/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerController.kt
new file mode 100644
index 0000000..6b791a7
--- /dev/null
+++ b/android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerController.kt
@@ -0,0 +1,115 @@
+package com.ghostdesk.android.ui.viewer
+
+import android.content.Context
+import android.hardware.input.InputManager
+import android.os.Handler
+import android.os.Looper
+import android.os.SystemClock
+import android.view.InputDevice
+import android.view.KeyEvent
+import android.view.MotionEvent
+import com.ghostdesk.android.data.AppLog
+
+/**
+ * Reads one physical controller and hands its state to the page. The first controller used is the
+ * active one until it disconnects. [evaluate] runs a script in the page and then calls back.
+ */
+class ViewerController(
+    context: Context,
+    private val evaluate: (script: String, done: () -> Unit) -> Unit
+) : InputManager.InputDeviceListener {
+    private val handler = Handler(Looper.getMainLooper())
+    private val inputManager = context.getSystemService(Context.INPUT_SERVICE) as InputManager
+    private val queue = ControllerQueue()
+    private var activeId: Int? = null
+    private var state: ControllerState? = null
+    private var sentAtMs = 0L
+    private var sending = false
+
+    fun start() = inputManager.registerInputDeviceListener(this, handler)
+
+    fun stop() = inputManager.unregisterInputDeviceListener(this)
+
+    /** True when the event came from a controller, so it must not reach the page or act as Back. */
+    fun onKey(event: KeyEvent): Boolean {
+        if (!ControllerState.handles(event.keyCode)) return false
+        val device = event.device?.takeIf(::isController) ?: return false
+        val current = claim(device) ?: return true
+        val down = event.action == KeyEvent.ACTION_DOWN
+        if (event.repeatCount == 0 && (down || event.action == KeyEvent.ACTION_UP)) {
+            current.key(event.keyCode, down)
+            push(current)
+        }
+        return true
+    }
+
+    fun onMotion(event: MotionEvent): Boolean {
+        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false
+        val device = event.device?.takeIf(::isController) ?: return false
+        val current = claim(device) ?: return true
+        if (event.actionMasked == MotionEvent.ACTION_MOVE) {
+            current.motion(event::getAxisValue)
+            push(current)
+        }
+        return true
+    }
+
+    /** Call when the app goes to the background: later releases would never be seen. */
+    fun release() {
+        val id = activeId ?: return
+        state = InputDevice.getDevice(id)?.let(::newState)
+        queue.offer(ControllerSnapshot())
+        flush()
+    }
+
+    override fun onInputDeviceAdded(deviceId: Int) = Unit
+
+    override fun onInputDeviceChanged(deviceId: Int) = Unit
+
+    override fun onInputDeviceRemoved(deviceId: Int) {
+        if (deviceId != activeId) return
+        activeId = null
+        state = null
+        queue.reset()
+        AppLog.i("Viewer", "Controller disconnected")
+        evaluate(script("""{"connected":false}""")) {}
+    }
+
+    private fun isController(device: InputDevice): Boolean = !device.isVirtual &&
+        (device.supportsSource(InputDevice.SOURCE_GAMEPAD) || device.supportsSource(InputDevice.SOURCE_JOYSTICK))
+
+    private fun newState(device: InputDevice) = ControllerState(
+        ControllerAxes { device.getMotionRange(it, InputDevice.SOURCE_JOYSTICK) != null }
+    )
+
+    /** The state of [device], or null when another controller is active. */
+    private fun claim(device: InputDevice): ControllerState? {
+        if (activeId == null) {
+            activeId = device.id
+            queue.reset()
+            AppLog.i("Viewer", "Controller in use")
+        }
+        if (activeId != device.id) return null
+        return state ?: newState(device).also { state = it }
+    }
+
+    private fun push(current: ControllerState) {
+        queue.offer(current.snapshot())
+        flush()
+    }
+
+    /** One script at a time. A page that reloads never calls back, hence the time limit. */
+    private fun flush() {
+        val now = SystemClock.uptimeMillis()
+        if (sending && now - sentAtMs < 100L) return
+        val next = queue.poll() ?: return
+        sending = true
+        sentAtMs = now
+        evaluate(script(next.toJson())) {
+            sending = false
+            flush()
+        }
+    }
+
+    private fun script(json: String) = "window.__ghostdeskController && window.__ghostdeskController($json);"
+}
diff --git a/android/app/src/test/java/com/ghostdesk/android/ControllerStateTest.kt b/android/app/src/test/java/com/ghostdesk/android/ControllerStateTest.kt
new file mode 100644
index 0000000..1c163c6
--- /dev/null
+++ b/android/app/src/test/java/com/ghostdesk/android/ControllerStateTest.kt
@@ -0,0 +1,125 @@
+package com.ghostdesk.android
+
+import android.view.KeyEvent
+import android.view.MotionEvent
+import com.ghostdesk.android.ui.viewer.ControllerAxes
+import com.ghostdesk.android.ui.viewer.ControllerQueue
+import com.ghostdesk.android.ui.viewer.ControllerSnapshot
+import com.ghostdesk.android.ui.viewer.ControllerState
+import kotlinx.serialization.json.Json
+import kotlinx.serialization.json.int
+import kotlinx.serialization.json.jsonObject
+import kotlinx.serialization.json.jsonPrimitive
+import org.junit.Assert.assertEquals
+import org.junit.Assert.assertFalse
+import org.junit.Assert.assertNull
+import org.junit.Assert.assertTrue
+import org.junit.Test
+
+class ControllerStateTest {
+    private val xbox = setOf(
+        MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_GAS
+    )
+
+    private fun state(axes: Set<Int> = xbox) = ControllerState(ControllerAxes(axes::contains))
+    private fun ControllerState.move(vararg values: Pair<Int, Float>) =
+        apply { motion { axis -> values.toMap()[axis] ?: 0f } }.snapshot()
+
+    @Test
+    fun everyButtonHasItsBit() {
+        val order = listOf(
+            KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X,
+            KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1,
+            KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_MODE,
+            KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_DPAD_UP,
+            KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT
+        )
+        order.forEachIndexed { bit, code ->
+            val state = state()
+            state.key(code, true)
+            assertEquals(1 shl bit, state.snapshot().buttons)
+            state.key(code, false)
+            assertEquals(0, state.snapshot().buttons)
+        }
+    }
+
+    @Test
+    fun onlyControllerKeysAreTaken() {
+        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BUTTON_B))
+        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BACK))
+        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BUTTON_L2))
+        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BUTTON_16))
+        assertFalse(ControllerState.handles(KeyEvent.KEYCODE_VOLUME_UP))
+        assertFalse(ControllerState.handles(KeyEvent.KEYCODE_ENTER))
+        val state = state()
+        state.key(KeyEvent.KEYCODE_BUTTON_16, true)
+        assertEquals(ControllerSnapshot(), state.snapshot())
+    }
+
+    @Test
+    fun dpadWorksAsAxesAndIsNotCountedTwice() {
+        val state = state()
+        val upLeft = state.move(MotionEvent.AXIS_HAT_X to -1f, MotionEvent.AXIS_HAT_Y to -1f)
+        assertEquals((1 shl 11) or (1 shl 13), upLeft.buttons)
+        state.key(KeyEvent.KEYCODE_DPAD_UP, true)
+        assertEquals(upLeft.buttons, state.snapshot().buttons)
+        state.key(KeyEvent.KEYCODE_DPAD_UP, false)
+        assertEquals(0, state.move().buttons)
+    }
+
+    @Test
+    fun triggersUseTheirAxisWhenThereIsOne() {
+        val analog = state()
+        analog.key(KeyEvent.KEYCODE_BUTTON_L2, true)
+        assertEquals(0f, analog.snapshot().lt, 0f)
+        assertEquals(1f, analog.move(MotionEvent.AXIS_BRAKE to 1f).lt, 1e-6f)
+        assertEquals(0.5f, analog.move(MotionEvent.AXIS_GAS to 0.52f).rt, 1e-6f)
+        val digital = state(emptySet())
+        digital.key(KeyEvent.KEYCODE_BUTTON_R2, true)
+        assertEquals(1f, digital.snapshot().rt, 0f)
+        digital.key(KeyEvent.KEYCODE_BUTTON_R2, false)
+        assertEquals(0f, digital.snapshot().rt, 0f)
+    }
+
+    @Test
+    fun rightStickFallsBackToRxRy() {
+        val moved = state(setOf(MotionEvent.AXIS_RX, MotionEvent.AXIS_RY)).move(MotionEvent.AXIS_RX to 1f)
+        assertEquals(1f, moved.rx, 1e-6f)
+        assertEquals(-1f, state().move(MotionEvent.AXIS_RZ to -1f).ry, 1e-6f)
+        assertEquals(0f, state(emptySet()).move(MotionEvent.AXIS_Z to 1f).rx, 0f)
+    }
+
+    @Test
+    fun driftIsIgnoredWithoutAJump() {
+        assertEquals(0f to 0f, ControllerState.stick(0.08f, -0.08f))
+        assertTrue(ControllerState.stick(0.13f, 0f).first in 0.001f..0.02f)
+        val (x, y) = ControllerState.stick(1f, 1f)
+        assertEquals(1f, x * x + y * y, 1e-5f)
+        assertEquals(0f to 0f, ControllerState.stick(Float.NaN, 0f))
+        assertEquals(0f, ControllerState.trigger(-1f), 0f)
+    }
+
+    @Test
+    fun waitingMovementIsReplacedButTapsAreKept() {
+        val queue = ControllerQueue()
+        queue.offer(ControllerSnapshot(lx = 0.1f))
+        queue.offer(ControllerSnapshot(lx = 0.2f))
+        queue.offer(ControllerSnapshot(buttons = 1, lx = 0.2f))
+        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
+        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
+        assertEquals(listOf(0, 1, 0), generateSequence(queue::poll).map { it.buttons }.toList())
+        assertNull(queue.poll())
+        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
+        assertNull(queue.poll())
+        queue.reset()
+        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
+        assertEquals(0.2f, queue.poll()!!.lx, 0f)
+    }
+
+    @Test
+    fun snapshotIsValidJson() {
+        val json = Json.parseToJsonElement(ControllerSnapshot(buttons = 5, lx = 1e-5f).toJson()).jsonObject
+        assertEquals(5, json.getValue("buttons").jsonPrimitive.int)
+        assertEquals("true", json.getValue("connected").jsonPrimitive.content)
+    }
+}
```

**Do not touch**

- `ViewerClipboardBridge.kt`, `ViewerHaptics.kt`, `build.gradle.kts` — not part of this slice.

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug)
```

Pass when: `BUILD SUCCESSFUL`.

**Line cap and boundaries**

- `ViewerActivity.kt` about 480 lines, `ControllerState.kt` 146, `ViewerController.kt` 115 (cap 500).
- `ControllerState.kt` uses only key and axis constants, so it is testable without a device.

**Context Sync and rollback**

- Sync: in slice 3. Rollback: `git apply -R /tmp/slice-1.patch`.

## Slice 2 — use it in the viewer

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `web/gamepad-physical.js` | create | `createPhysicalPad`, `showGamepadNotice` |
| `web/gamepad-model.js` | edit | `BUTTON_BITS` (moved from `gamepad.js`) |
| `web/gamepad.js` | edit | `padState`, `installGamepad`, `startPhysical`, `setActive`, `choose`, `renderMenu`, `stopEditing` |
| `web/index.html` | edit | `modulepreload` link, `#gamepadNotice` |
| `web/gamepad.css` | edit | `#gamepadNotice` |
| `web/i18n.js`, `web/i18n/*.json` | edit | `gp.physicalInUse`, `gp.physicalLost`, `gp.physicalChoose` |
| `tests/gamepad-physical.test.mjs` | create | 5 tests |
| `.blocks/web-shots.py` | edit | states `gamepad-physical`, `-menu`, `-lost` |

**Edit instructions**

1. From the repository root, apply this slice's patch. It is the complete change; it was compiled and
   tested on a copy of the project while planning.

```bash
awk '/^```diff slice-2$/{f=1;next} /^```$/{f=0} f' icm/specs/02-plan/output/master-plan.md > /tmp/slice-2.patch
git apply --check /tmp/slice-2.patch && git apply /tmp/slice-2.patch
```

2. If `git apply --check` fails, stop with `fail: deviation — patch 2 does not apply`. Do not
   apply part of it or retype it.

What the patch does, for review:

- `body.gamepad-on` now means "on-screen controller visible", so with a physical one the mouse
  controls and keyboard button come back and touch is the normal pointer.
- `releaseEverything` also marks what is held on the physical controller; it counts again only
  after being let go.

```diff slice-2
diff --git a/.blocks/web-shots.py b/.blocks/web-shots.py
index 686925b..0479e45 100644
--- a/.blocks/web-shots.py
+++ b/.blocks/web-shots.py
@@ -28,6 +28,7 @@ document.getElementById('gamepadMenu').hidden = true; document.getElementById('c
 document.getElementById('viewer').classList.remove('hud-on'); document.getElementById('statsHud').hidden = true;
 document.getElementById('toolbar').classList.remove('collapsed');"""
 CLICK = "document.getElementById('%s')?.click();"
+PAD = "window.__ghostdeskController({connected:%s});"
 STATES = {
     "connection": (True, ""), "dock": (False, ""), "menu": (False, CLICK % "dockMoreButton"),
     "display": (False, CLICK % "displayButton"),
@@ -39,6 +40,9 @@ STATES = {
     "gamepad": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-preset=xbox]')?.click();"),
     "gamepad-playstation": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-preset=playstation]')?.click();"),
     "gamepad-generic": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-preset=generic]')?.click();"),
+    "gamepad-physical": (False, PAD % "false" + PAD % "true,buttons:1"),
+    "gamepad-physical-menu": (False, PAD % "false" + PAD % "true,buttons:1" + CLICK % "gamepadButton"),
+    "gamepad-physical-lost": (False, PAD % "false" + PAD % "true,buttons:1" + PAD % "false"),
     "gamepad-edit": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-action=edit]')?.click();"),
 }
 AUDIT = """(() => { const small=[], over=[]; const vis=e=>e.checkVisibility?.({opacityProperty:true,visibilityProperty:true});
diff --git a/tests/gamepad-physical.test.mjs b/tests/gamepad-physical.test.mjs
new file mode 100644
index 0000000..f1ee70b
--- /dev/null
+++ b/tests/gamepad-physical.test.mjs
@@ -0,0 +1,72 @@
+import test from 'node:test';
+import assert from 'node:assert/strict';
+import { createPhysicalPad } from '../web/gamepad-physical.js';
+import { padState } from '../web/gamepad.js';
+
+function setup() {
+  const log = [];
+  const at = { active: true, paused: false };
+  const pad = createPhysicalPad({
+    isActive: () => at.active,
+    isPaused: () => at.paused,
+    onFirstPress: () => log.push('first'),
+    onInput: (snapshot) => log.push(padState(snapshot)),
+    onLost: () => log.push('lost'),
+  });
+  const send = (state = {}) => pad.receive({ connected: true, ...state });
+  return { pad, at, send, take: () => log.splice(0) };
+}
+
+test('controller state reaches the wire in full range', () => {
+  const { send, take } = setup();
+  send({ buttons: 0x7fff, lx: -1, ly: 1, rx: 0.5, ry: 0, lt: 0.25, rt: 1 });
+  assert.deepEqual(take(), [{ buttons: 0x7fff, lx: -32767, ly: 32767, rx: 16384, ry: 0, lt: 64, rt: 255 }]);
+  send({ buttons: 0x8000, lx: 7, ly: NaN, lt: -3 });
+  assert.deepEqual(take(), [{ buttons: 0, lx: 32767, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 }]);
+});
+
+test('only a new button press takes over', () => {
+  const { at, send, take } = setup();
+  at.active = false;
+  send({ lx: 1, lt: 1 });
+  assert.deepEqual(take(), []);
+  send({ buttons: 1 });
+  send({ buttons: 1, lx: 0.5 });
+  assert.deepEqual(take(), ['first']);
+});
+
+test('a control held through an interruption counts again only after it is let go', () => {
+  const { pad, send, take } = setup();
+  send({ buttons: 1, lx: 1, rt: 1 });
+  take();
+  pad.interrupt();
+  send({ buttons: 3, lx: 0.9, rt: 1 });
+  assert.deepEqual(take(), [{ buttons: 2, lx: 0, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 }]);
+  send();
+  send({ buttons: 1, lx: 1, rt: 1 });
+  assert.deepEqual(take().at(-1), { buttons: 1, lx: 32767, ly: 0, rx: 0, ry: 0, lt: 0, rt: 255 });
+});
+
+test('nothing is sent while paused, and a press made then stays ignored', () => {
+  const { at, send, take } = setup();
+  at.paused = true;
+  send({ buttons: 1 });
+  assert.deepEqual(take(), []);
+  at.paused = false;
+  send({ buttons: 1, lx: 1 });
+  assert.equal(take()[0].buttons, 0);
+});
+
+test('a disconnect is reported once and forgets what was held', () => {
+  const { pad, send, take } = setup();
+  pad.receive({ connected: false });
+  assert.deepEqual(take(), []);
+  send({ buttons: 1 });
+  pad.interrupt();
+  pad.receive({ connected: false });
+  pad.receive({ connected: false });
+  assert.deepEqual(take().slice(1), ['lost']);
+  assert.equal(pad.isConnected(), false);
+  send({ buttons: 1 });
+  assert.equal(take()[0].buttons, 1);
+});
diff --git a/web/gamepad-model.js b/web/gamepad-model.js
index 5ecdbf1..ce8b166 100644
--- a/web/gamepad-model.js
+++ b/web/gamepad-model.js
@@ -1,5 +1,11 @@
 export const PRESETS = ['xbox', 'playstation', 'generic'];
 
+/* Bit order of the buttons in a 0x21 message. */
+export const BUTTON_BITS = [
+  'south', 'east', 'west', 'north', 'l1', 'r1', 'select', 'start', 'guide', 'l3', 'r3',
+  'dpadUp', 'dpadDown', 'dpadLeft', 'dpadRight',
+];
+
 export const COMPONENTS = [
   { id: 'leftStick', width: 132, height: 132 },
   { id: 'rightStick', width: 132, height: 132 },
diff --git a/web/gamepad-physical.js b/web/gamepad-physical.js
new file mode 100644
index 0000000..66bb9b6
--- /dev/null
+++ b/web/gamepad-physical.js
@@ -0,0 +1,98 @@
+/* A physical controller paired with the phone. The Android app reports its state through
+ * window.__ghostdeskController; this decides when it takes over and what counts as pressed. */
+import { BUTTON_BITS } from './gamepad-model.js';
+
+const TRIGGER_HELD = 0.5;
+const NOTICE_MS = 5000;
+
+const number = (value, min, max) => (Number.isFinite(value) ? Math.max(min, Math.min(max, value)) : 0);
+const moved = ({ x, y }) => x !== 0 || y !== 0;
+
+function parse(message) {
+  return {
+    buttons: (message.buttons || 0) & 0x7fff,
+    left: { x: number(message.lx, -1, 1), y: number(message.ly, -1, 1) },
+    right: { x: number(message.rx, -1, 1), y: number(message.ry, -1, 1) },
+    lt: number(message.lt, 0, 1),
+    rt: number(message.rt, 0, 1),
+  };
+}
+
+/* The same shape as an on-screen snapshot, plus how far each trigger is pulled. */
+function toSnapshot({ buttons, left, right, lt, rt }) {
+  const held = new Set(BUTTON_BITS.filter((_, bit) => buttons & (1 << bit)));
+  if (lt >= TRIGGER_HELD) held.add('l2');
+  if (rt >= TRIGGER_HELD) held.add('r2');
+  return { held, left, right, lt, rt };
+}
+
+export function createPhysicalPad({ isActive, isPaused, onFirstPress, onInput, onLost }) {
+  const rest = parse({});
+  let raw = rest;
+  let connected = false;
+  let blocked = { buttons: 0 };
+
+  /* Whatever is held now stays ignored until it has been let go. */
+  function interrupt() {
+    blocked = {
+      buttons: blocked.buttons | raw.buttons,
+      left: blocked.left || moved(raw.left),
+      right: blocked.right || moved(raw.right),
+      lt: blocked.lt || raw.lt > 0,
+      rt: blocked.rt || raw.rt > 0,
+    };
+  }
+
+  function settle() {
+    blocked = {
+      buttons: blocked.buttons & raw.buttons,
+      left: blocked.left && moved(raw.left),
+      right: blocked.right && moved(raw.right),
+      lt: blocked.lt && raw.lt > 0,
+      rt: blocked.rt && raw.rt > 0,
+    };
+  }
+
+  return {
+    isConnected: () => connected,
+    interrupt,
+    receive(message) {
+      if (message?.connected !== true) {
+        if (!connected) return;
+        connected = false;
+        raw = rest;
+        blocked = { buttons: 0 };
+        onLost();
+        return;
+      }
+      const before = raw.buttons;
+      connected = true;
+      raw = parse(message);
+      settle();
+      if (isPaused()) {
+        interrupt();
+      } else if (isActive()) {
+        onInput(toSnapshot({
+          buttons: raw.buttons & ~blocked.buttons,
+          left: blocked.left ? rest.left : raw.left,
+          right: blocked.right ? rest.right : raw.right,
+          lt: blocked.lt ? 0 : raw.lt,
+          rt: blocked.rt ? 0 : raw.rt,
+        }));
+      } else if (raw.buttons & ~before) {
+        onFirstPress();
+      }
+    },
+  };
+}
+
+let noticeTimer = null;
+
+/* The live region is always in the page, so a screen reader announces the change. */
+export function showGamepadNotice(text) {
+  const notice = document.getElementById('gamepadNotice');
+  if (!notice) return;
+  clearTimeout(noticeTimer);
+  notice.textContent = text;
+  noticeTimer = setTimeout(() => { notice.textContent = ''; }, NOTICE_MS);
+}
diff --git a/web/gamepad.css b/web/gamepad.css
index 97d9279..cc6dec0 100644
--- a/web/gamepad.css
+++ b/web/gamepad.css
@@ -154,6 +154,28 @@ body.touch-mode.gamepad-on #viewer #transferStack#transferStack {
   align-items: center;
 }
 
+/* Messages about a physical controller; empty most of the time */
+#gamepadNotice {
+  position: absolute;
+  z-index: 5;
+  top: calc(var(--dock-top) + var(--control-h) + var(--space-6));
+  left: 50%;
+  width: max-content;
+  max-width: min(440px, calc(100% - 24px));
+  box-sizing: border-box;
+  transform: translateX(-50%);
+  pointer-events: none;
+  color: var(--text-primary);
+  font-size: var(--text-md);
+  text-align: center;
+}
+#gamepadNotice:not(:empty) {
+  padding: var(--space-2) var(--space-3);
+  border: 1px solid var(--border-hairline);
+  border-radius: var(--radius-btn);
+  background: var(--bg-surface);
+}
+
 /* Controller menu */
 #gamepadMenu .dockMoreItem:disabled {
   opacity: 0.45;
diff --git a/web/gamepad.js b/web/gamepad.js
index 5ab3ba8..eeb4e9f 100644
--- a/web/gamepad.js
+++ b/web/gamepad.js
@@ -1,6 +1,7 @@
 /* On-screen controller: availability, the dock menu, play mode and what each touch sends. */
-import { PRESETS, loadLayout, loadMapping, stickDirections } from './gamepad-model.js';
+import { BUTTON_BITS, PRESETS, loadLayout, loadMapping, stickDirections } from './gamepad-model.js';
 import { openGamepadEditor } from './gamepad-edit.js';
+import { createPhysicalPad, showGamepadNotice } from './gamepad-physical.js';
 import { createGamepadSender } from './gamepad-wire.js';
 import { createGamepadView } from './gamepad-view.js';
 import { t } from './i18n.js';
@@ -8,10 +9,6 @@ import { t } from './i18n.js';
 const PRESET_KEY = 'ghostdesk.gamepad.preset';
 const PAD_TYPES = { xbox: 1, playstation: 2 };
 const UDEV_COMMAND = 'echo \'KERNEL=="uinput", SUBSYSTEM=="misc", TAG+="uaccess", OPTIONS+="static_node=uinput"\' | sudo tee /etc/udev/rules.d/60-ghostdesk-uinput.rules && sudo modprobe uinput && sudo udevadm control --reload && sudo udevadm trigger --sysname-match=uinput';
-const BUTTON_BITS = [
-  'south', 'east', 'west', 'north', 'l1', 'r1', 'select', 'start', 'guide', 'l3', 'r3',
-  'dpadUp', 'dpadDown', 'dpadLeft', 'dpadRight',
-];
 const RIGHT_IDS = { up: 'rightUp', down: 'rightDown', left: 'rightLeft', right: 'rightRight' };
 
 export function gamepadAvailability({ bridge, host }) {
@@ -21,12 +18,12 @@ export function gamepadAvailability({ bridge, host }) {
 }
 
 /* A view snapshot as a controller state in wire units. */
-export function padState({ held, left, right }) {
+export function padState({ held, left, right, lt = held.has('l2') ? 1 : 0, rt = held.has('r2') ? 1 : 0 }) {
   const axis = (value) => Math.round(value * 32767);
   return {
     buttons: BUTTON_BITS.reduce((mask, id, bit) => (held.has(id) ? mask | (1 << bit) : mask), 0),
     lx: axis(left.x), ly: axis(left.y), rx: axis(right.x), ry: axis(right.y),
-    lt: held.has('l2') ? 255 : 0, rt: held.has('r2') ? 255 : 0,
+    lt: Math.round(lt * 255), rt: Math.round(rt * 255),
   };
 }
 
@@ -78,18 +75,50 @@ export function installGamepad({
   let sender = null;
   let editor = null;
   let editing = null; // the preset being edited
+  let usingPhysical = false; // a physical controller replaces the on-screen one
+  let turnedOff = false; // the user chose "Turn off" while a physical controller was in use
+  let toldUnavailable = false;
   const keys = createKeyHolder(input);
+  const sendSnapshot = (snapshot) => {
+    if (preset === 'generic') keys.set(genericCodes(snapshot, mapping));
+    else sender?.update(padState(snapshot));
+  };
   const view = createGamepadView({
     layer,
     onPress: () => bridge?.vibrate?.(8),
-    onInput(snapshot) {
-      if (preset === 'generic') keys.set(genericCodes(snapshot, mapping));
-      else sender?.update(padState(snapshot));
+    onInput: sendSnapshot,
+  });
+  const physical = createPhysicalPad({
+    isActive: () => usingPhysical,
+    isPaused: () => Boolean(editing) || !menu.hidden || covers.some(isOpen),
+    onFirstPress: startPhysical,
+    onInput: sendSnapshot,
+    onLost() {
+      turnedOff = false;
+      toldUnavailable = false;
+      if (!usingPhysical) return;
+      usingPhysical = false;
+      setActive(preset);
+      showGamepadNotice(t('gp.physicalLost'));
     },
   });
+  window.__ghostdeskController = (message) => physical.receive(message);
+
+  function startPhysical() {
+    if (turnedOff || !availability.button) return;
+    if (!preset && (!availability.controllers || getHost()?.platform === 'windows')) {
+      if (!toldUnavailable) showGamepadNotice(t('gp.physicalChoose'));
+      toldUnavailable = true;
+      return;
+    }
+    showGamepadNotice('');
+    usingPhysical = true;
+    setActive(preset || lastPreset());
+  }
 
   function releaseEverything() {
     view.releaseAll();
+    physical.interrupt();
     keys.release();
     sender?.neutral();
   }
@@ -141,14 +170,15 @@ export function installGamepad({
     if (next !== preset) dropPad();
     const changed = next !== preset;
     preset = next;
-    document.body.classList.toggle('gamepad-on', Boolean(preset));
+    if (!preset) usingPhysical = false;
+    const onScreen = Boolean(preset) && !usingPhysical;
+    document.body.classList.toggle('gamepad-on', onScreen);
     button.setAttribute('aria-pressed', String(Boolean(preset)));
-    layer.hidden = !preset;
-    if (!preset) {
-      view.clear();
-    } else {
+    layer.hidden = !onScreen;
+    if (!onScreen) view.clear();
+    if (preset) {
       mapping = loadMapping();
-      draw();
+      if (onScreen) draw();
       if (changed) connectPad();
       try { localStorage.setItem(PRESET_KEY, preset); } catch {}
     }
@@ -159,13 +189,10 @@ export function installGamepad({
     editing = null;
     editor = null;
     document.body.classList.remove('gp-editing');
-    layer.hidden = !preset;
-    if (preset) {
-      draw();
-      connectPad();
-    } else {
-      view.clear();
-    }
+    layer.hidden = !preset || usingPhysical;
+    if (layer.hidden) view.clear();
+    else draw();
+    connectPad();
     button.focus({ preventScroll: true });
   }
 
@@ -218,6 +245,8 @@ export function installGamepad({
   function choose(next) {
     closeMenu();
     button.focus({ preventScroll: true });
+    turnedOff = !next && physical.isConnected();
+    if (next && physical.isConnected()) usingPhysical = true;
     setActive(next);
   }
 
@@ -296,6 +325,12 @@ export function installGamepad({
     if (preset) {
       actions.push(item(t('gp.off'), { attrs: { 'data-action': 'off' }, onSelect: () => choose(null) }));
     }
+    if (usingPhysical) {
+      const note = document.createElement('p');
+      note.className = 'gpNotice gpPhysicalNote';
+      note.textContent = t('gp.physicalInUse');
+      items.unshift(note);
+    }
     items.push(divider());
     menu.replaceChildren(...items, ...actions);
     syncEdit();
@@ -359,7 +394,7 @@ export function installGamepad({
       editor.resize();
       return;
     }
-    if (!preset) return;
+    if (!preset || usingPhysical) return;
     if (currentOrientation() !== orientation) {
       releaseEverything();
       draw();
@@ -370,8 +405,9 @@ export function installGamepad({
   // Panels, menus, the soft keyboard and the connection screen all cover the pad.
   const covers = ['panel', 'dockMoreMenu', 'keyBar', 'connection']
     .map((id) => document.getElementById(id)).filter(Boolean);
+  const isOpen = (element) => (element.id === 'panel' ? element.open : !element.hidden);
   const observer = new MutationObserver((records) => {
-    const opened = records.some(({ target }) => (target.id === 'panel' ? target.open : !target.hidden));
+    const opened = records.some(({ target }) => isOpen(target));
     if (opened && preset) releaseEverything();
     if (isMenuOpen()) syncEdit();
     // A panel or the connection screen takes over; checked late so a flicker is ignored.
@@ -390,7 +426,7 @@ export function installGamepad({
   window.addEventListener('ghostdesk:gamepad-mapping', (event) => {
     releaseEverything();
     mapping = event.detail || loadMapping();
-    if (preset === 'generic' && !editing) view.render(preset, layout, mapping);
+    if (preset === 'generic' && !editing && !usingPhysical) view.render(preset, layout, mapping);
   });
 
   // Android's Back button asks this first; false lets the app handle it.
@@ -425,7 +461,7 @@ export function installGamepad({
     relocalize() {
       closeMenu();
       editor?.cancel();
-      if (preset) draw();
+      if (preset && !usingPhysical) draw();
     },
   };
 }
diff --git a/web/i18n.js b/web/i18n.js
index 5f01a09..1db3416 100644
--- a/web/i18n.js
+++ b/web/i18n.js
@@ -286,6 +286,9 @@ const EN_DICT = {
   'gp.press': 'Press',
   'gp.connectFirst': 'Connect to a desktop to edit the layout.',
   'gp.copyFailed': 'Could not copy. Select the command above.',
+  'gp.physicalInUse': 'Using your connected controller',
+  'gp.physicalLost': 'Controller disconnected. The on-screen one is back.',
+  'gp.physicalChoose': 'Controller found. Open the controller menu to choose how it works.',
 };
 
 const packs = Object.create(null);
diff --git a/web/i18n/de.json b/web/i18n/de.json
index 30ac12c..6caf771 100644
--- a/web/i18n/de.json
+++ b/web/i18n/de.json
@@ -265,5 +265,8 @@
   "gp.trigger": "Trigger",
   "gp.press": "Drücken",
   "gp.connectFirst": "Verbinde dich mit einem Desktop, um das Layout zu bearbeiten.",
-  "gp.copyFailed": "Kopieren fehlgeschlagen. Markiere den Befehl oben."
+  "gp.copyFailed": "Kopieren fehlgeschlagen. Markiere den Befehl oben.",
+  "gp.physicalInUse": "Dein verbundener Controller wird verwendet",
+  "gp.physicalLost": "Controller getrennt. Der Bildschirm-Controller ist wieder da.",
+  "gp.physicalChoose": "Controller gefunden. Öffne das Controller-Menü, um seine Funktion zu wählen."
 }
diff --git a/web/i18n/es.json b/web/i18n/es.json
index 5a4433d..ebc7d3e 100644
--- a/web/i18n/es.json
+++ b/web/i18n/es.json
@@ -265,5 +265,8 @@
   "gp.trigger": "Gatillo",
   "gp.press": "Pulsar",
   "gp.connectFirst": "Conéctate a un escritorio para editar la disposición.",
-  "gp.copyFailed": "No se pudo copiar. Selecciona el comando de arriba."
+  "gp.copyFailed": "No se pudo copiar. Selecciona el comando de arriba.",
+  "gp.physicalInUse": "Se está usando tu mando conectado",
+  "gp.physicalLost": "Mando desconectado. Vuelve el mando en pantalla.",
+  "gp.physicalChoose": "Mando detectado. Abre el menú del mando para elegir cómo funciona."
 }
diff --git a/web/i18n/fr.json b/web/i18n/fr.json
index cdd7a59..afb5a16 100644
--- a/web/i18n/fr.json
+++ b/web/i18n/fr.json
@@ -265,5 +265,8 @@
   "gp.trigger": "Gâchette",
   "gp.press": "Appui",
   "gp.connectFirst": "Connectez-vous à un ordinateur pour modifier la disposition.",
-  "gp.copyFailed": "Copie impossible. Sélectionnez la commande ci-dessus."
+  "gp.copyFailed": "Copie impossible. Sélectionnez la commande ci-dessus.",
+  "gp.physicalInUse": "Votre manette connectée est utilisée",
+  "gp.physicalLost": "Manette déconnectée. La manette à l’écran est de retour.",
+  "gp.physicalChoose": "Manette détectée. Ouvrez le menu de la manette pour choisir son fonctionnement."
 }
diff --git a/web/i18n/ja.json b/web/i18n/ja.json
index ba933a6..c1c6b89 100644
--- a/web/i18n/ja.json
+++ b/web/i18n/ja.json
@@ -265,5 +265,8 @@
   "gp.trigger": "トリガー",
   "gp.press": "押し込み",
   "gp.connectFirst": "レイアウトを編集するにはデスクトップに接続してください。",
-  "gp.copyFailed": "コピーできませんでした。上のコマンドを選択してください。"
+  "gp.copyFailed": "コピーできませんでした。上のコマンドを選択してください。",
+  "gp.physicalInUse": "接続中のコントローラーを使用しています",
+  "gp.physicalLost": "コントローラーが切断されました。画面上のコントローラーに戻りました。",
+  "gp.physicalChoose": "コントローラーが見つかりました。コントローラーメニューで動作を選択してください。"
 }
diff --git a/web/i18n/ko.json b/web/i18n/ko.json
index 8a901a0..89b3593 100644
--- a/web/i18n/ko.json
+++ b/web/i18n/ko.json
@@ -265,5 +265,8 @@
   "gp.trigger": "트리거",
   "gp.press": "누르기",
   "gp.connectFirst": "레이아웃을 편집하려면 데스크톱에 연결하세요.",
-  "gp.copyFailed": "복사할 수 없습니다. 위의 명령을 선택하세요."
+  "gp.copyFailed": "복사할 수 없습니다. 위의 명령을 선택하세요.",
+  "gp.physicalInUse": "연결된 컨트롤러를 사용 중입니다",
+  "gp.physicalLost": "컨트롤러 연결이 끊어졌습니다. 화면 컨트롤러로 돌아왔습니다.",
+  "gp.physicalChoose": "컨트롤러를 찾았습니다. 컨트롤러 메뉴에서 작동 방식을 선택하세요."
 }
diff --git a/web/i18n/pt.json b/web/i18n/pt.json
index 960bcc0..8bba68f 100644
--- a/web/i18n/pt.json
+++ b/web/i18n/pt.json
@@ -265,5 +265,8 @@
   "gp.trigger": "Gatilho",
   "gp.press": "Pressionar",
   "gp.connectFirst": "Conecte-se a um computador para editar o layout.",
-  "gp.copyFailed": "Não foi possível copiar. Selecione o comando acima."
+  "gp.copyFailed": "Não foi possível copiar. Selecione o comando acima.",
+  "gp.physicalInUse": "A usar o seu comando ligado",
+  "gp.physicalLost": "Comando desligado. O comando no ecrã está de volta.",
+  "gp.physicalChoose": "Comando encontrado. Abra o menu do comando para escolher como funciona."
 }
diff --git a/web/i18n/zh-Hans.json b/web/i18n/zh-Hans.json
index 170e07d..5194c50 100644
--- a/web/i18n/zh-Hans.json
+++ b/web/i18n/zh-Hans.json
@@ -265,5 +265,8 @@
   "gp.trigger": "扳机",
   "gp.press": "按下",
   "gp.connectFirst": "连接到桌面后才能编辑布局。",
-  "gp.copyFailed": "无法复制。请选中上方的命令。"
+  "gp.copyFailed": "无法复制。请选中上方的命令。",
+  "gp.physicalInUse": "正在使用已连接的手柄",
+  "gp.physicalLost": "手柄已断开，已恢复屏幕手柄。",
+  "gp.physicalChoose": "已发现手柄。打开手柄菜单选择使用方式。"
 }
diff --git a/web/i18n/zh-Hant.json b/web/i18n/zh-Hant.json
index 3b9e1c8..38df8b6 100644
--- a/web/i18n/zh-Hant.json
+++ b/web/i18n/zh-Hant.json
@@ -265,5 +265,8 @@
   "gp.trigger": "扳機",
   "gp.press": "按下",
   "gp.connectFirst": "連線到桌面後才能編輯版面配置。",
-  "gp.copyFailed": "無法複製。請選取上方的指令。"
+  "gp.copyFailed": "無法複製。請選取上方的指令。",
+  "gp.physicalInUse": "正在使用已連線的控制器",
+  "gp.physicalLost": "控制器已中斷連線，已恢復螢幕控制器。",
+  "gp.physicalChoose": "已找到控制器。開啟控制器選單以選擇使用方式。"
 }
diff --git a/web/index.html b/web/index.html
index a465c34..8bdd067 100644
--- a/web/index.html
+++ b/web/index.html
@@ -28,6 +28,7 @@
     <link rel="modulepreload" href="/gamepad-edit.js" />
     <link rel="modulepreload" href="/gamepad-mapping.js" />
     <link rel="modulepreload" href="/gamepad-model.js" />
+    <link rel="modulepreload" href="/gamepad-physical.js" />
     <link rel="modulepreload" href="/gamepad-view.js" />
     <link rel="modulepreload" href="/gamepad-wire.js" />
     <link rel="modulepreload" href="/ghostdesk-ui.js" />
@@ -300,6 +301,7 @@
       <div id="dockMoreMenu" class="dockMoreMenu" role="menu" aria-label="More controls" data-i18n-aria="dock.more" hidden></div>
       <div id="gamepadMenu" class="dockMoreMenu" role="menu" aria-label="Controller" data-i18n-aria="gp.button" hidden></div>
       <div id="gamepadLayer" hidden></div>
+      <div id="gamepadNotice" role="status" aria-live="polite"></div>
       <button id="revealBar" aria-label="Show controls" title="Show controls" data-i18n-aria="toolbar.showControls" data-i18n-title="toolbar.showControls">
         <span class="revealStats" aria-hidden="true">
           <span class="hudDot" id="revealStatsDot"></span>
```

**Do not touch**

- `web/gamepad-wire.js`, `web/gamepad-view.js`, `web/gamepad-edit.js`, `web/app.js`, `linux/`,
  `windows/` — their behaviour stays as it is.

**Verification** (three independent commands; run them at the same time)

```bash
node --experimental-default-type=module --test $(ls tests/*.test.mjs | grep -v version.test)
```

```bash
python3 tests/web_smoke.py
```

```bash
python3 .blocks/web-shots.py --out /tmp/gp-shots --sizes 412x915,844x390 --states gamepad,gamepad-physical,gamepad-physical-menu,gamepad-physical-lost
```

Pass when: `fail 0`; the last line starts `web_smoke.py: PASS`; every shot reports `"overflow": 0`
and `"small": 0`. `version.test.mjs` is left to slice 3, which raises the version.

**Line cap and boundaries**

- `web/gamepad.js` 467 lines, `web/gamepad-physical.js` 98, `web/gamepad.css` 402 (cap 500).
- `gamepad-physical.js` may import only `gamepad-model.js`; it gets everything else as callbacks.

**Context Sync and rollback**

- Sync: in slice 3. Rollback: `git apply -R /tmp/slice-2.patch`.

## Slice 3 — docs, site and version

**Files and symbols**

| Path | Action | Sections |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts` | edit | 1.6.0, `versionCode` 8 |
| `web/CONTEXT.md`, `android/CONTEXT.md`, `tests/CONTEXT.md` | edit | interfaces and tests |
| `icm/docs/features.md`, `icm/docs/history.md` | edit | Virtual Gamepad, newest entry |
| `site/index.html` | edit | new section `#next` |

**Edit instructions**

1. From the repository root, apply this slice's patch. It is the complete change; it was compiled and
   tested on a copy of the project while planning.

```bash
awk '/^```diff slice-3$/{f=1;next} /^```$/{f=0} f' icm/specs/02-plan/output/master-plan.md > /tmp/slice-3.patch
git apply --check /tmp/slice-3.patch && git apply /tmp/slice-3.patch
```

2. If `git apply --check` fails, stop with `fail: deviation — patch 3 does not apply`. Do not
   apply part of it or retype it.

```diff slice-3
diff --git a/VERSION b/VERSION
index 4cda8f1..dc1e644 100644
--- a/VERSION
+++ b/VERSION
@@ -1 +1 @@
-1.5.2
+1.6.0
diff --git a/android/CONTEXT.md b/android/CONTEXT.md
index 7dbe4be..3dbf199 100644
--- a/android/CONTEXT.md
+++ b/android/CONTEXT.md
@@ -9,13 +9,14 @@ native clipboard bridging.
 - `MainActivity` — host Hub, settings sheet, QR navigation, and `ACTION_SEND`/`ACTION_SEND_MULTIPLE` share receiver.
 - `QrScannerScreen` — CameraX + offline ZXing QR scanner parsing `/T/<code>`, `/t/<code>`, `?token=`, and bare host URLs.
 - `ViewerActivity` + `ViewerClipboardBridge` — fullscreen WebView with `tr_auth` cookie pre-seeding, `onShowFileChooser`, `DownloadManager`, and `window.GhostDeskAndroid` (`readClipboard`, `writeClipboardText`, `openHosts`, `gamepadSupported`, `vibrate`).
+- `ViewerController` + `ControllerState` — read one physical controller and pass its state to `window.__ghostdeskController`; its keys never act as Back.
 - `ViewerHaptics` — one-shot vibration clamped to 1-50 ms; needs the `VIBRATE` permission.
 - `HostApiClient` — `POST /api/auth`, `GET /api/status`, `POST /api/files/upload`, `POST /api/clipboard` (sends matching `Origin` header).
 
 ## Invariants and gotchas
 
 - Signing: one permanent key; `verifySigningKey` in `app/build.gradle.kts` checks it against `signing-cert.sha256` (`icm/_rules/05-security-and-secrets.md` §6).
-- Unit tests: `ApkUpdaterTest`, `UrlParserTest`, `ViewerHapticsTest`.
+- Unit tests: `ApkUpdaterTest`, `ControllerStateTest`, `UrlParserTest`, `ViewerHapticsTest`.
 - `Context.VIBRATOR_SERVICE` is deprecated but kept because minSdk is 26.
 - The gamepad bridge has not been run on a real device.
 - Matte monochrome Material 3 theme (`#111113`/`#171719`/`#1B1B1E`/`#F4F4F5` dark default + light mode) matching the desktop UI.
diff --git a/android/app/build.gradle.kts b/android/app/build.gradle.kts
index 18c37f1..6ae40a5 100644
--- a/android/app/build.gradle.kts
+++ b/android/app/build.gradle.kts
@@ -15,8 +15,8 @@ android {
         applicationId = "com.ghostdesk.android"
         minSdk = 26
         targetSdk = 36
-        versionCode = 7
-        versionName = "1.5.2"
+        versionCode = 8
+        versionName = "1.6.0"
 
         ndk {
             abiFilters += listOf("arm64-v8a", "x86_64")
diff --git a/icm/docs/features.md b/icm/docs/features.md
index 8c62bb4..4290cc0 100644
--- a/icm/docs/features.md
+++ b/icm/docs/features.md
@@ -15,7 +15,7 @@ Update this file in the same change whenever a feature is added, changed, rename
 | Session Modes & Screen-Off Privacy | `linux/`, `web/` | Switch between active physical desktop, screen-off virtual display, or isolated headless Wayland session. | Web/Hub UI, `ghostdesk session`, `POST /api/session/mode` | `active` |
 | Quality Setting | `linux/`, `windows/`, `web/` | One saved choice of `Native`, `720p60`, `720p30` or `Data Saver`, shared by the connection card, Control Center and the offer, applied live where the host allows it. The 720p choices hold a steady 30 or 60 fps; the others vary up to their maximum. | Connection card, Control Center, `POST /api/sessions/<id>/stream` | `active` |
 | Control Center | `web/` | One page for session, stream, input and host controls. | `#controlCenterButton`, `⋯` menu | `active` |
-| Virtual Gamepad | `web/`, `android/`, `linux/` | On-screen Xbox, PlayStation and keyboard-mapped controllers in the Android app. | `#gamepadButton`, `#gamepadLayer` | `active` |
+| Virtual Gamepad | `web/`, `android/`, `linux/` | On-screen or Bluetooth controller in the Android app, seen by the host as Xbox, PlayStation or keyboard. | `#gamepadButton`, `#gamepadLayer` | `active` |
 | Remote Screen Lock & PAM Unlock | `linux/`, `web/` | Power down/wake the physical monitor and unlock a locked KDE/Linux session safely from the viewer. | `ghostdesk screen`, `POST /api/power/screen`, `POST /api/session/unlock` | `active` |
 | Native Hub UI & SNI System Tray | `linux/` | Provide a local Linear/Obsidian Dark control window (single-instance), IP selector, connected devices list, and tray menu. | `ghostdesk panel`, desktop launcher, SNI tray | `active` |
 | Headless CLI Daemon | `linux/` | Run GhostDesk on servers or over SSH with zero GUI toolkit dependencies. | `ghostdesk-cli up`, `stop`, `status`, `code`, `qr` | `active` |
@@ -89,12 +89,13 @@ Update this file in the same change whenever a feature is added, changed, rename
 
 - **Area / Module:** `web/`, `android/`, `linux/`
 - **Purpose:** Play games from a phone or tablet. Xbox and PlayStation presets appear to the host as real controllers (virtual `uinput` devices); the Generic preset sends keyboard keys and mouse buttons, remappable in Control Center. Components (sticks, D-pad, face, centre, shoulders) can be moved, resized or hidden per preset and orientation, saved on the device. A double tap on a stick presses it (L3/R3).
+- **Physical controller:** One paired with the phone takes over at its first button press, with the last chosen type, and hides the on-screen controls. Triggers keep their full range. Turning it off lasts until a type is chosen or the controller reconnects. If it disconnects, held controls are released and the on-screen ones return. Buttons map by position.
 - **Availability:** Android app only (the button needs the app bridge). Xbox and PlayStation presets need a Linux host with access to `/dev/uinput`; a Windows host offers Generic only. When access is missing, the controller menu offers a command to copy.
 - **Host access:** The `.deb` installs `60-ghostdesk-uinput.rules`, which grants the user of the active local session access to `/dev/uinput`. Any program that user runs can then create virtual input devices. An OTA update cannot install the rule.
 - **Limits:** No rumble (the phone only vibrates on presses), gyro or touchpad, and no relative mouse look. Games that read PlayStation pads through `hidraw` will not see it. The host allows four pads and releases held controls after 1 s without updates.
 - **Tested:** Linux lists both pad types as joysticks on KDE neon. Not tested with Steam or real games, on a real phone, or on any other Linux distribution.
 - **Entry points:** `#gamepadButton`, `#gamepadMenu`, `#gamepadLayer`; data channel messages `0x20` connect, `0x21` state, `0x22` disconnect; `gamepad` in `GET /api/status`.
-- **Owning files:** `web/gamepad*.js`, `web/gamepad.css`, `linux/src/input/tr_gamepad.c`, `linux/src/host/tr_host_media.c`, `linux/packaging/60-ghostdesk-uinput.rules`, `android/.../ui/viewer/ViewerClipboardBridge.kt`, `ViewerHaptics.kt`.
+- **Owning files:** `web/gamepad*.js`, `web/gamepad.css`, `linux/src/input/tr_gamepad.c`, `linux/src/host/tr_host_media.c`, `linux/packaging/60-ghostdesk-uinput.rules`, `android/.../ui/viewer/ViewerClipboardBridge.kt`, `ViewerController.kt`, `ControllerState.kt`, `ViewerHaptics.kt`.
 - **Status:** `active`
 
 ### Remote Screen Lock & PAM Unlock
diff --git a/icm/docs/history.md b/icm/docs/history.md
index afbc2f1..c234c88 100644
--- a/icm/docs/history.md
+++ b/icm/docs/history.md
@@ -2,6 +2,7 @@
 
 Newest first.
 
+- **2026-12-24 — Version 1.6.0 (not yet released), Bluetooth controllers:** A controller paired with the phone now drives the virtual Xbox, PlayStation or Generic controller (`ViewerController.kt`, `web/gamepad-physical.js`). No host or protocol change.
 - **2026-12-24 — GhostDesk v1.5.2:** One permanent Android signing key, kept locally and in the `ANDROID_KEYSTORE_B64` secret, pinned in `android/signing-cert.sha256` and enforced by Gradle and the release workflow. Releases up to v1.5.1 each used a random key.
 - **2026-12-24 — GhostDesk v1.5.1:** Steady 30/60 fps pacing for the 720p presets, measured video and sound delay instead of the ping, single-column connection card on phones, visible tab for the collapsed dock, and site screenshots.
 
diff --git a/linux/CMakeLists.txt b/linux/CMakeLists.txt
index 3d9a218..4ce5ce4 100644
--- a/linux/CMakeLists.txt
+++ b/linux/CMakeLists.txt
@@ -226,7 +226,7 @@ target_include_directories(${GD_TARGET_NAME} PRIVATE
   "${CMAKE_CURRENT_BINARY_DIR}"
 )
 if(NOT DEFINED GHOSTDESK_VERSION)
-  set(GHOSTDESK_VERSION "1.5.2")
+  set(GHOSTDESK_VERSION "1.6.0")
 endif()
 target_compile_definitions(${GD_TARGET_NAME} PRIVATE
   GHOSTDESK_VERSION="${GHOSTDESK_VERSION}"
diff --git a/site/index.html b/site/index.html
index 65d36dc..f068c11 100644
--- a/site/index.html
+++ b/site/index.html
@@ -191,6 +191,21 @@
       </div>
     </section>
 
+    <section id="next" data-after="1.5.2" class="py-6">
+      <div class="bg-surface rounded-2xl p-5 sm:p-6 hairline">
+        <div class="flex flex-wrap items-center justify-between gap-2 mb-4">
+          <h2 class="text-base sm:text-lg font-semibold tracking-tight text-ink">Coming in the next release</h2>
+          <span class="text-xs font-mono text-muted">Not in the downloads yet</span>
+        </div>
+        <ul class="grid grid-cols-1 gap-2.5 text-sm text-muted">
+          <li data-feature="gamepad" class="flex items-start gap-2.5">
+            <i class="fa-solid fa-hourglass-half text-accent text-xs mt-1 shrink-0"></i>
+            <span><span class="text-ink font-medium">Bluetooth controllers (Android app).</span> Pair a controller with your phone and play on the computer. The on-screen buttons step aside while it is connected.</span>
+          </li>
+        </ul>
+      </div>
+    </section>
+
     <section id="downloads" class="py-12 border-t border-white/[0.06] mt-6">
       <div class="flex flex-wrap items-end justify-between gap-4 mb-6">
         <div>
diff --git a/tests/CONTEXT.md b/tests/CONTEXT.md
index 0a505cd..d4a4965 100644
--- a/tests/CONTEXT.md
+++ b/tests/CONTEXT.md
@@ -4,7 +4,7 @@ One job: JavaScript unit tests, web smoke tests, and cross-platform contract tes
 
 ## Public interfaces
 
-- `*.test.mjs` — run via `node --experimental-default-type=module --test tests/*.test.mjs`. Includes `quality`, `control-center`, `hud`, `gamepad`, `gamepad-ui` and `gamepad-edit`.
+- `*.test.mjs` — run via `node --experimental-default-type=module --test tests/*.test.mjs`. Includes `quality`, `control-center`, `hud`, `gamepad`, `gamepad-ui`, `gamepad-edit` and `gamepad-physical`.
 - `web_smoke.py` — headless smoke check for static viewer assets; passes when the last line starts `web_smoke.py: PASS`.
 - `.blocks/web-shots.py` — screenshots with overflow and touch-target audit (mock host, not a real one).
 - `linux/`, `windows/`, `e2e/` — host HTTP contract and smoke suites.
diff --git a/web/CONTEXT.md b/web/CONTEXT.md
index 9e1f924..55515d0 100644
--- a/web/CONTEXT.md
+++ b/web/CONTEXT.md
@@ -9,10 +9,10 @@ One job: zero-framework ES module browser viewer styled strictly in GhostDesk's
 - Start-up and session: `app.js`, `session.js`, `api.js`, `codec.js`, `display-mode.js`, `presentation-watchdog.js`, `ghostdesk-ui.js` (status polling, connection card controls).
 - Panels and chrome: `panels.js`, `control-center.js`, `session-controls.js` (status, session and host controls), `panel-stream.js`, `dock-menu.js`, `display-switcher.js`, `overlay.js` (HUD, diagnostics), `mobile-ui.js`, `quality.js`.
 - Input: `input.js` (includes `keyHold`/`keyRelease`), `input-sender.js`, `input-touch.js`, `input-soft-keyboard.js`, `zoom.js`.
-- Gamepad: `gamepad.js` (menu, play mode), `gamepad-model.js` (presets, layout, mapping), `gamepad-view.js`, `gamepad-edit.js`, `gamepad-mapping.js`, `gamepad-wire.js` (`0x20`-`0x22` messages).
+- Gamepad: `gamepad.js` (menu, play mode), `gamepad-model.js` (presets, layout, mapping), `gamepad-physical.js` (controller paired with the phone), `gamepad-view.js`, `gamepad-edit.js`, `gamepad-mapping.js`, `gamepad-wire.js` (`0x20`-`0x22` messages).
 - Transfer: `transfer.js`, `transfer-clipboard.js`, `transfer-queue.js`, `clipboard-data.js`.
 - `i18n.js` (English dictionary) and `i18n/*.json` (8 locales, packaged with the viewer and loaded from `/i18n/` on the host).
-- App bridge `window.GhostDeskAndroid`: clipboard, `openHosts`, `gamepadSupported`, `vibrate`.
+- App bridge `window.GhostDeskAndroid`: clipboard, `openHosts`, `gamepadSupported`, `vibrate`. The app calls `window.__ghostdeskBack()` and `window.__ghostdeskController(state)`.
 
 ## Data and state
 
```

**Do not touch**

- The version and download links elsewhere in `site/index.html`: they stay on 1.5.2 until release.

**Verification** (independent; run them at the same time)

```bash
node --experimental-default-type=module --test tests/*.test.mjs
```

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleRelease)
```

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON -DGHOSTDESK_VERSION=1.6.0 && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
```

```bash
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

Pass when: `fail 0`; `BUILD SUCCESSFUL`; `100% tests passed`; the last command exits 0.

**Line cap and boundaries**

- Every `CONTEXT.md` stays under 80 lines.

**Context Sync and rollback**

- This slice is the Context Sync. Archive at `04-verify` to
  `icm/_archive/runs/YYYY-MM-DD-bluetooth-controller/`.
- Rollback: `git apply -R /tmp/slice-3.patch`.

## Final gated step (approved by the owner with the auto-proceed instruction)

- [ ] Move `#next` into "What's new", update the site to 1.6.0, commit, push, tag `v1.6.0`, watch the
      workflows, update the desktop and, if it is connected through adb, the Pixel 5.
- [ ] Report clearly that no real Bluetooth controller has been tried. The owner tests: every control on
      a gamepad test page, B never leaves the viewer, switching off mid-press leaves nothing stuck.

## Risks

- **Controllers differ.** Unusual ones may report the right stick or triggers on axes this plan does
  not map; the rest still works. The hand test covers one model.
- **Guide button.** Android may keep it for itself.
- **Added delay.** The page receives input through a script call. The spec sets no delay limit; judge
  it in the hand test.
- **Rollback.** Nothing is stored in a new format, so installing an older host is safe. Android will
  not install an older APK over a newer one.
