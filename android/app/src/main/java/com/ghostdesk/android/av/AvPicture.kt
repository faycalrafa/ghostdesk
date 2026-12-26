package com.ghostdesk.android.av

import java.nio.ByteBuffer

private const val BLACK_Y: Byte = 16
private const val BLACK_UV: Byte = -128 // 128 as an unsigned byte

/** `YUV_420_888` planes to NV21: all of Y, then V and U in turn for every second pixel of every second line. */
internal fun avNv21(
    y: ByteBuffer, yRow: Int, u: ByteBuffer, v: ByteBuffer, uvRow: Int, uvPixel: Int, width: Int, height: Int,
    out: ByteArray = ByteArray(width * height * 3 / 2)
): ByteArray {
    var at = 0
    for (line in 0 until height) {
        y.position(line * yRow)
        y.get(out, at, width)
        at += width
    }
    for (line in 0 until height / 2) for (column in 0 until width / 2) {
        val from = line * uvRow + column * uvPixel
        out[at++] = v.get(from)
        out[at++] = u.get(from)
    }
    return out
}

/**
 * The NV21 picture turned clockwise by [degrees], always in the same width and height, since the Linux webcam takes no
 * other. At 90 and 270 the upright picture takes the full height, between black bars. Returns [nv21] itself when there
 * is nothing to turn, else [out].
 */
internal fun avUpright(nv21: ByteArray, width: Int, height: Int, degrees: Int, out: ByteArray): ByteArray {
    val luma = width * height
    when (degrees) {
        180 -> {
            for (i in 0 until luma) out[i] = nv21[luma - 1 - i]
            // The pairs change places; V stays before U.
            val end = luma + luma / 2
            for (i in 0 until luma / 2 step 2) {
                out[luma + i] = nv21[end - 2 - i]
                out[luma + i + 1] = nv21[end - 1 - i]
            }
        }
        90, 270 -> {
            out.fill(BLACK_Y, 0, luma)
            out.fill(BLACK_UV, luma, luma + luma / 2)
            val content = (height * height / width + 1) and 1.inv()
            val left = ((width - content) / 2) and 1.inv() // even, so colour stays on its pixels
            val clockwise = degrees == 90
            for (y in 0 until height) for (x in 0 until content) {
                val ux = x * height / content
                val uy = y * width / height
                val from = if (clockwise) (height - 1 - ux) * width + uy else ux * width + width - 1 - uy
                out[y * width + left + x] = nv21[from]
            }
            val rows = height / 2
            val columns = width / 2
            for (y in 0 until rows) for (x in 0 until content / 2) {
                val ux = x * rows / (content / 2)
                val uy = y * columns / rows
                val from = luma + if (clockwise) (rows - 1 - ux) * width + uy * 2 else ux * width + (columns - 1 - uy) * 2
                val to = luma + y * width + left + x * 2
                out[to] = nv21[from]
                out[to + 1] = nv21[from + 1]
            }
        }
        else -> return nv21
    }
    return out
}
