package com.ghostdesk.android.data

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.atomic.AtomicLong

enum class LogLevel {
    INFO,
    WARN,
    ERROR
}

data class AppLogEntry(
    val id: Long,
    val timestampMs: Long,
    val level: LogLevel,
    val tag: String,
    val message: String
) {
    fun formatLine(): String {
        val ts = SimpleDateFormat("HH:mm:ss.SSS", Locale.US).format(Date(timestampMs))
        val lvl = when (level) {
            LogLevel.INFO -> "I"
            LogLevel.WARN -> "W"
            LogLevel.ERROR -> "E"
        }
        return "$ts $lvl/$tag: $message"
    }
}

object AppLog {
    private const val MAX_ENTRIES = 500
    private val nextId = AtomicLong(1L)
    private val lock = Any()
    private val _entries = MutableStateFlow<List<AppLogEntry>>(emptyList())
    val entries: StateFlow<List<AppLogEntry>> = _entries.asStateFlow()

    fun i(tag: String, message: String) = add(LogLevel.INFO, tag, message)
    fun w(tag: String, message: String) = add(LogLevel.WARN, tag, message)
    fun e(tag: String, message: String) = add(LogLevel.ERROR, tag, message)

    private fun add(level: LogLevel, tag: String, message: String) {
        val entry = AppLogEntry(
            id = nextId.getAndIncrement(),
            timestampMs = System.currentTimeMillis(),
            level = level,
            tag = tag,
            message = message
        )
        synchronized(lock) {
            val next = ArrayList<AppLogEntry>(_entries.value.size + 1)
            next.add(entry)
            val prev = _entries.value
            val keep = (MAX_ENTRIES - 1).coerceAtMost(prev.size)
            for (i in 0 until keep) next.add(prev[i])
            _entries.value = next
        }
    }

    fun clear() {
        synchronized(lock) {
            _entries.value = emptyList()
        }
    }

    fun exportText(): String =
        _entries.value.asReversed().joinToString("\n") { it.formatLine() }
}
