package com.ghostdesk.android.data

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.concurrent.atomic.AtomicBoolean

data class TransferUiState(
    val active: Boolean = false,
    val machineName: String = "",
    val currentFile: String = "",
    val fileIndex: Int = 0,
    val totalFiles: Int = 0,
    val bytesSent: Long = 0L,
    val totalBytes: Long = 0L,
    val statusText: String = "",
    val error: String? = null
) {
    val progressFraction: Float?
        get() = if (totalBytes > 0L) (bytesSent.toFloat() / totalBytes.toFloat()).coerceIn(0f, 1f) else null
}

object TransferStateStore {
    private val _state = MutableStateFlow(TransferUiState())
    val state: StateFlow<TransferUiState> = _state.asStateFlow()

    val cancelRequested = AtomicBoolean(false)

    fun update(next: TransferUiState) {
        _state.value = next
    }

    fun reset() {
        cancelRequested.set(false)
        _state.value = TransferUiState()
    }

    fun formatBytes(bytes: Long): String {
        if (bytes < 1024L) return "$bytes B"
        val kb = bytes / 1024.0
        if (kb < 1024.0) return String.format(java.util.Locale.US, "%.1f KB", kb)
        val mb = kb / 1024.0
        if (mb < 1024.0) return String.format(java.util.Locale.US, "%.1f MB", mb)
        return String.format(java.util.Locale.US, "%.2f GB", mb / 1024.0)
    }
}
