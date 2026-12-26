package com.ghostdesk.android.data

import android.content.Context
import android.util.AtomicFile
import com.ghostdesk.android.tv.isTv
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.decodeFromJsonElement
import kotlinx.serialization.json.jsonObject
import java.io.File

private val json = Json {
    ignoreUnknownKeys = true
    prettyPrint = true
}

/** Up to 1.8 the file had `nearbyVisible` in place of `who`. A damaged file must not open this phone to everyone. */
internal fun parseSettings(text: String): AppSettings = try {
    val fields = json.parseToJsonElement(text).jsonObject
    val settings = json.decodeFromJsonElement<AppSettings>(fields)
    val hidden = (fields["nearbyVisible"] as? JsonPrimitive)?.booleanOrNull == false
    if ("who" !in fields && hidden) settings.copy(who = NearbyWho.NOBODY) else settings
} catch (_: Exception) {
    AppSettings(who = NearbyWho.NOBODY)
}

class SettingsRepository(context: Context) {
    private val file = AtomicFile(File(context.filesDir, "settings.json"))
    private val television = isTv(context)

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
            if (!file.baseFile.exists()) return AppSettings(receiveInBackground = television) // a TV waits for a cast
            parseSettings(file.readFully().toString(Charsets.UTF_8))
        } catch (_: Exception) {
            AppSettings(who = NearbyWho.NOBODY)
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
