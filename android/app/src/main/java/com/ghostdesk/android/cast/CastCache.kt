package com.ghostdesk.android.cast

import java.io.Closeable
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import java.util.concurrent.TimeUnit
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/*
 * What is cast, read once: 1 MiB blocks of remote sources in one temporary file, the least recently
 * used out first. Safe from any thread.
 */

const val CAST_BLOCK = 1 shl 20
private const val BLOCKS_MAX = 512

/** A temporary file under [dir] that is gone from the disk as soon as it is closed, or the app dies. */
internal fun castTempFile(dir: File): FileChannel {
    if (!dir.isDirectory && !dir.mkdirs()) throw IOException("no cache folder")
    val file = File.createTempFile("cast", null, dir)
    return try {
        RandomAccessFile(file, "rw").channel
    } finally {
        file.delete()
    }
}

internal fun FileChannel.writeAll(data: ByteArray, off: Int, len: Int, at: Long) {
    val buffer = ByteBuffer.wrap(data, off, len)
    var position = at
    while (buffer.hasRemaining()) position += write(buffer, position)
}

class CastCache(internal val folder: File, private val blocks: Int) : Closeable {
    private class Slot(val index: Int) {
        var source = 0L
        var block = 0L
        var used = 0L
        var length = 0
        var loading = false
        var pins = 0
    }

    private val file = castTempFile(folder)
    private val lock = ReentrantLock()
    private val changed = lock.newCondition()
    private val slots = ArrayList<Slot>()
    private var clock = 0L
    private var spooled = 0L
    @Volatile private var closed = false

    private fun find(source: Long, block: Long) =
        slots.firstOrNull { it.source == source && it.block == block && (it.loading || it.length > 0) }

    /** An empty block, else the least recently used one nobody holds. */
    private fun victim(): Slot? {
        val free = slots.filter { !it.loading && it.pins == 0 }
        free.firstOrNull { it.length == 0 }?.let { return it }
        if (slots.size < blocks) return Slot(slots.size).also { slots.add(it) }
        return free.minByOrNull { it.used }
    }

    private fun at(slot: Slot) = slot.index.toLong() * CAST_BLOCK

    private fun claim(slot: Slot, source: Long, block: Long) {
        slot.source = source
        slot.block = block
        slot.length = 0
        slot.loading = true
    }

    private fun filled(slot: Slot, source: Long, length: Int) {
        slot.loading = false
        slot.length = if (slot.source == source) length else 0
        slot.used = ++clock
        changed.signalAll()
    }

    /** Keeps a block the source has read already. */
    internal fun put(source: Long, block: Long, data: ByteArray, length: Int) {
        if (length <= 0 || length > CAST_BLOCK) return
        val slot = lock.withLock {
            if (closed || find(source, block) != null) return
            victim()?.also { claim(it, source, block) } ?: return
        }
        val ok = runCatching { file.writeAll(data, 0, length, at(slot)) }.isSuccess
        lock.withLock { filled(slot, source, if (ok) length else 0) }
    }

    internal fun drop(source: Long) = lock.withLock {
        for (slot in slots) {
            if (slot.source != source) continue
            slot.source = 0
            if (!slot.loading) slot.length = 0
        }
    }

    /** Downloads of servers without ranges share one budget of as many bytes as the blocks. */
    internal fun reserve(bytes: Long): Boolean = lock.withLock {
        (spooled + bytes <= blocks.toLong() * CAST_BLOCK).also { if (it) spooled += bytes }
    }

    internal fun release(bytes: Long) = lock.withLock { spooled = (spooled - bytes).coerceAtLeast(0) }

    private fun copyOut(from: Long, into: ByteArray, off: Int, len: Int): Int =
        runCatching { file.read(ByteBuffer.wrap(into, off, len), from) }.getOrDefault(-1).let { if (it > 0) it else -1 }

    /** At most [len] bytes at [offset]: the count, which stops at a block's end, 0 past the end, -1 on failure. */
    fun read(source: CastSource, offset: Long, into: ByteArray, off: Int, len: Int): Int {
        if (len <= 0) return 0
        if (closed || offset < 0) return -1
        if (source.direct) return source.read(offset, into, off, len)
        val size = source.size
        if (size < 0) return -1
        if (offset >= size) return 0
        val number = offset / CAST_BLOCK
        val start = number * CAST_BLOCK
        val within = (offset - start).toInt()
        val whole = minOf(CAST_BLOCK.toLong(), size - start).toInt()
        val count = minOf(len, whole - within)
        lock.lock()
        try {
            while (!closed && source.reason == null) {
                var slot = find(source.id, number)
                if (slot != null && !slot.loading) {
                    if (slot.length != whole) return -1
                    slot.pins++
                    slot.used = ++clock
                    lock.unlock()
                    try {
                        return copyOut(at(slot) + within, into, off, count)
                    } finally {
                        lock.lock()
                        slot.pins--
                        changed.signalAll()
                    }
                }
                // Another reader downloads it, or every block is busy.
                slot = if (slot == null) victim() else null
                if (slot == null) {
                    changed.await(100, TimeUnit.MILLISECONDS)
                    continue
                }
                claim(slot, source.id, number)
                lock.unlock()
                var ok = false
                try {
                    val data = ByteArray(whole)
                    ok = source.read(start, data, 0, whole) == whole &&
                        runCatching { file.writeAll(data, 0, whole, at(slot)) }.isSuccess
                } finally {
                    lock.lock()
                    filled(slot, source.id, if (ok) whole else 0)
                }
                if (!ok) return -1
            }
            return -1
        } finally {
            lock.unlock()
        }
    }

    override fun close() {
        lock.withLock {
            closed = true
            changed.signalAll()
        }
        runCatching { file.close() }
    }

    companion object {
        /** At most half of the free space of [dir], and at most 512 blocks. */
        fun blocksFor(dir: File): Int {
            dir.mkdirs()
            return (dir.usableSpace / 2 / CAST_BLOCK).coerceIn(1L, BLOCKS_MAX.toLong()).toInt()
        }
    }
}
