package com.ghostdesk.android.data

import android.content.Context
import android.util.AtomicFile
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import java.io.File
import java.util.UUID

/** The saved computers. There is one per process, given out by [shared]: another one could discard a save in progress. */
class MachineRepository private constructor(private val store: Store) {
    /** Where the list is kept. Only tests use another one than the app's own file. */
    internal interface Store {
        /** Null when nothing has been saved yet. */
        fun read(): ByteArray?
        fun write(bytes: ByteArray)
    }

    private class FileStore(context: Context) : Store {
        private val file = AtomicFile(File(context.filesDir, "machines.json"))

        override fun read(): ByteArray? = if (file.baseFile.exists()) file.readFully() else null

        override fun write(bytes: ByteArray) {
            val stream = file.startWrite()
            try {
                stream.write(bytes)
                file.finishWrite(stream)
            } catch (e: Exception) {
                file.failWrite(stream)
                throw e
            }
        }
    }

    companion object {
        private var only: MachineRepository? = null

        fun shared(context: Context): MachineRepository = shared { FileStore(context.applicationContext) }

        @Synchronized
        internal fun shared(open: () -> Store): MachineRepository = only ?: MachineRepository(open()).also { only = it }
    }

    private val json = Json {
        ignoreUnknownKeys = true
        prettyPrint = true
    }

    private val _machines = MutableStateFlow(load())
    val machines: StateFlow<List<SavedMachine>> = _machines.asStateFlow()

    @Synchronized
    fun upsert(
        name: String,
        baseUrl: String,
        token: String,
        platform: String = "",
        deviceType: String = "",
        existingId: String? = null
    ): SavedMachine {
        val normalizedUrl = baseUrl.trimEnd('/')
        val current = _machines.value.toMutableList()
        val matchIndex = if (existingId != null) {
            current.indexOfFirst { it.id == existingId }
        } else {
            current.indexOfFirst { it.baseUrl.equals(normalizedUrl, ignoreCase = true) }
        }

        val saved = if (matchIndex >= 0) {
            val prev = current[matchIndex]
            prev.copy(
                name = name.ifBlank { prev.name },
                baseUrl = normalizedUrl,
                token = if (token.isNotBlank()) token else prev.token,
                platform = platform.ifBlank { prev.platform },
                deviceType = deviceType.ifBlank { prev.deviceType }
            ).also { current[matchIndex] = it }
        } else {
            SavedMachine(
                id = UUID.randomUUID().toString(),
                name = name.ifBlank { normalizedUrl },
                baseUrl = normalizedUrl,
                token = token,
                platform = platform,
                deviceType = deviceType
            ).also { current.add(0, it) }
        }

        persist(current)
        _machines.value = current
        return saved
    }

    @Synchronized
    fun markConnected(id: String, name: String? = null, platform: String? = null, deviceType: String? = null) {
        val now = System.currentTimeMillis()
        val updated = _machines.value.map { m ->
            if (m.id == id) {
                m.copy(
                    lastConnectedMs = now,
                    name = name?.takeIf { it.isNotBlank() } ?: m.name,
                    platform = platform?.takeIf { it.isNotBlank() } ?: m.platform,
                    deviceType = deviceType?.takeIf { it.isNotBlank() } ?: m.deviceType
                )
            } else m
        }.sortedWith(compareByDescending<SavedMachine> { it.lastConnectedMs }.thenByDescending { it.addedAtMs })
        persist(updated)
        _machines.value = updated
    }

    /** Notes which nearby device the computer [id] is. An empty [tailnetUrl] keeps the known one. */
    @Synchronized
    fun link(id: String, deviceId: String, tailnetUrl: String = "") {
        val updated = _machines.value.map {
            if (it.id == id) it.copy(deviceId = deviceId, tailnetUrl = tailnetUrl.trimEnd('/').ifEmpty { it.tailnetUrl }) else it
        }
        if (updated == _machines.value) return
        persist(updated)
        _machines.value = updated
    }

    @Synchronized
    fun delete(id: String) {
        val updated = _machines.value.filterNot { it.id == id }
        persist(updated)
        _machines.value = updated
    }

    fun getById(id: String): SavedMachine? = _machines.value.firstOrNull { it.id == id }

    private fun load(): List<SavedMachine> {
        return try {
            val text = store.read()?.toString(Charsets.UTF_8) ?: return emptyList()
            json.decodeFromString<List<SavedMachine>>(text)
                .sortedWith(compareByDescending<SavedMachine> { it.lastConnectedMs }.thenByDescending { it.addedAtMs })
        } catch (_: Exception) {
            emptyList()
        }
    }

    private fun persist(list: List<SavedMachine>) {
        try {
            store.write(json.encodeToString(list).toByteArray(Charsets.UTF_8))
        } catch (_: Exception) {
            // The list in memory stays right, and the next change tries again.
        }
    }
}
