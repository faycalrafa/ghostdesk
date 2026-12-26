package com.ghostdesk.android.av

import android.content.Context
import android.graphics.ImageFormat
import android.graphics.Rect
import android.graphics.YuvImage
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.os.SystemClock
import android.util.Size
import android.view.OrientationEventListener
import android.view.Surface
import androidx.camera.core.Camera
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.ImageProxy
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import com.ghostdesk.android.data.AppLog
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.util.concurrent.Executors
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

private const val QUALITY = 80

data class AvSize(val width: Int, val height: Int, val fps: Int)

interface AvLens : AutoCloseable {
    fun look(front: Boolean, torch: Boolean)
    fun resize(size: AvSize)
}

/** 1280×720 unless the asker wants no more than 640×480; at most 30 frames. */
internal fun avSize(args: JsonObject): AvSize {
    val width = args.side("width") ?: 1280
    val height = args.side("height") ?: 720
    val fps = (args.side("fps") ?: 30).coerceIn(1, 30).toInt()
    return if (width in 1..640 && height in 1..480) AvSize(640, 480, fps) else AvSize(1280, 720, fps)
}

/** The smaller picture of a phone that is too warm. */
internal fun avCooler(size: AvSize) = AvSize(640, 480, minOf(size.fps, 15))

private fun JsonObject.side(key: String) = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull

/**
 * The camera as JPEG pictures, newest frame only. It is its own lifecycle, so it runs without a screen, and keeps the
 * phone awake while it does. [send] and [failed] come on other threads.
 */
internal class AvCamera(
    private val context: Context, private var size: AvSize, private var front: Boolean, private var torch: Boolean,
    private val send: (ByteArray, Int, Int) -> Unit, private val failed: () -> Unit
) : AvLens, LifecycleOwner {
    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadExecutor { Thread(it, "av-camera").apply { isDaemon = true } }
    private val registry = LifecycleRegistry(this)
    override val lifecycle: Lifecycle get() = registry

    private var provider: ProcessCameraProvider? = null
    private var use: ImageAnalysis? = null
    private var camera: Camera? = null

    @Volatile private var closed = false
    @Volatile private var interval = 1000L / size.fps
    private var due = 0L

    /** How the phone is held: the app has no screen to tell it. */
    private val held = object : OrientationEventListener(context) {
        override fun onOrientationChanged(orientation: Int) {
            if (orientation == ORIENTATION_UNKNOWN) return
            use?.targetRotation = when (orientation) {
                in 45 until 135 -> Surface.ROTATION_270
                in 135 until 225 -> Surface.ROTATION_180
                in 225 until 315 -> Surface.ROTATION_90
                else -> Surface.ROTATION_0
            }
        }
    }

    // Used again for every picture, on the worker thread only.
    private var nv21 = ByteArray(0)
    private var turned = ByteArray(0)
    private val jpeg = ByteArrayOutputStream()

    private val awake = context.getSystemService(PowerManager::class.java)
        .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "ghostdesk:camera")
        .apply { setReferenceCounted(false); acquire() }

    init {
        main.post {
            if (closed) return@post
            registry.currentState = Lifecycle.State.RESUMED
            val future = ProcessCameraProvider.getInstance(context)
            future.addListener({
                if (!closed) attempt {
                    provider = future.get()
                    bind()
                }
            }, ContextCompat.getMainExecutor(context))
        }
    }

    private fun attempt(block: () -> Unit) {
        try {
            block()
        } catch (e: Exception) {
            AppLog.w("Av", "The camera failed: ${e.javaClass.simpleName}")
            failed()
        }
    }

    /** On the main thread. */
    private fun bind() {
        val cameras = provider ?: return
        use?.let { cameras.unbind(it) }
        interval = 1000L / size.fps
        val resolution = ResolutionSelector.Builder().setResolutionStrategy(
            ResolutionStrategy(Size(size.width, size.height), ResolutionStrategy.FALLBACK_RULE_CLOSEST_LOWER_THEN_HIGHER)
        ).build()
        val next = ImageAnalysis.Builder().setResolutionSelector(resolution)
            .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
            .setOutputImageFormat(ImageAnalysis.OUTPUT_IMAGE_FORMAT_YUV_420_888)
            .build()
        next.setAnalyzer(worker, ::frame)
        use = next
        val selector = if (front) CameraSelector.DEFAULT_FRONT_CAMERA else CameraSelector.DEFAULT_BACK_CAMERA
        camera = cameras.bindToLifecycle(this, selector, next).also { light(it) }
        held.enable()
    }

    private fun light(of: Camera) {
        if (of.cameraInfo.hasFlashUnit()) of.cameraControl.enableTorch(torch)
    }

    private fun frame(image: ImageProxy) = image.use {
        val now = SystemClock.elapsedRealtime()
        // A quarter early still counts: frames do not arrive on the exact millisecond.
        if (closed || now < due - interval / 4) return@use
        due = maxOf(due + interval, now)
        try {
            val (y, u, v) = it.planes
            val bytes = it.width * it.height * 3 / 2
            if (nv21.size != bytes) {
                nv21 = ByteArray(bytes)
                turned = ByteArray(bytes)
            }
            avNv21(
                y.buffer, y.rowStride, u.buffer, v.buffer, u.rowStride, u.pixelStride, it.width, it.height, nv21
            )
            val upright = avUpright(nv21, it.width, it.height, it.imageInfo.rotationDegrees, turned)
            jpeg.reset()
            YuvImage(upright, ImageFormat.NV21, it.width, it.height, null)
                .compressToJpeg(Rect(0, 0, it.width, it.height), QUALITY, jpeg)
            send(jpeg.toByteArray(), it.width, it.height)
        } catch (e: Exception) {
            AppLog.w("Av", "A picture was dropped: ${e.javaClass.simpleName}")
        }
    }

    override fun look(front: Boolean, torch: Boolean) {
        main.post {
            if (closed) return@post
            val turned = front != this.front
            this.front = front
            this.torch = torch
            attempt { if (turned) bind() else camera?.let(::light) }
        }
    }

    override fun resize(size: AvSize) {
        main.post {
            if (closed) return@post
            this.size = size
            attempt(::bind)
        }
    }

    override fun close() {
        if (closed) return
        closed = true
        if (awake.isHeld) awake.release()
        main.post {
            held.disable()
            use?.let { provider?.unbind(it) }
            registry.currentState = Lifecycle.State.DESTROYED
            worker.shutdown()
        }
    }
}
