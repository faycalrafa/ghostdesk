package com.ghostdesk.android.data

import android.content.Context
import android.util.AtomicFile
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import java.io.File

class SettingsRepository(context: Context) {
    private val file = AtomicFile(File(context.filesDir, "settings.json"))
    private val json = Json {
        ignoreUnknownKeys = true
        prettyPrint = true
    }

    private val _settings = MutableStateFlow(load())
    val settings: StateFlow<AppSettings> = _settings.asStateFlow()

    @Synchronized
    fun update(transform: (AppSettings) -> AppSettings) {
        val next = transform(_settings.value)
        persist(next)
        _settings.value = next
    }

    private fun load(): AppSettings {
        return try {
            if (!file.baseFile.exists()) return AppSettings()
            val text = file.readFully().toString(Charsets.UTF_8)
            json.decodeFromString<AppSettings>(text)
        } catch (_: Exception) {
            AppSettings()
        }
    }

    private fun persist(value: AppSettings) {
        val stream = try {
            file.startWrite()
        } catch (_: Exception) {
            return
        }
        try {
            stream.write(json.encodeToString(value).toByteArray(Charsets.UTF_8))
            file.finishWrite(stream)
        } catch (_: Exception) {
            file.failWrite(stream)
        }
    }
}
