package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

internal const val NEARBY_PAIRED_MAX = 64

/** A paired device. Trust belongs to [id]; name and type are only what it called itself when it was paired. */
@Serializable
data class NearbyPaired(
    val id: String, val name: String, val type: String,
    /** Unix time in seconds. */
    val since: Long
) {
    val code: String get() = nearbyCode(id).orEmpty()
}

/**
 * Which devices are paired, and the verifier of the passkey. Kept in [folder], which must be left out of backups: on
 * another phone, with another key, none of it would be true. A damaged file is set aside and trusts nobody.
 * Changes are kept only once they are on disk. Safe from any thread, but it writes files.
 */
class NearbyTrust(private val folder: File) {
    @Serializable
    private class Devices(val devices: List<NearbyPaired>)

    @Serializable
    private class Passkey(val salt: String, val verifier: String)

    private val json = Json { ignoreUnknownKeys = true }
    private val devicesFile = File(folder, "paired.json")
    private val passkeyFile = File(folder, "passkey.json")

    private val list = MutableStateFlow(read(devicesFile, emptyList(), ::parseDevices))
    private var verifier = read(passkeyFile, null, ::parsePasskey)
    private val passkeySet = MutableStateFlow(verifier != null)
    private val passkeyLock = Any()

    /** Oldest pairing first. */
    val devices: StateFlow<List<NearbyPaired>> = list.asStateFlow()

    /** Whether others can pair by passkey. */
    val hasPasskey: StateFlow<Boolean> = passkeySet.asStateFlow()

    fun find(id: String): NearbyPaired? = list.value.find { it.id == id }

    /** Whether [id] could not be added. */
    internal fun full(id: String): Boolean = list.value.size >= NEARBY_PAIRED_MAX && find(id) == null

    /** Pairs a device, or replaces what is known about it. False when the list is full or cannot be saved. */
    @Synchronized
    fun add(device: NearbyPaired): Boolean {
        if (full(device.id) || !valid(device)) return false
        val known = list.value.any { it.id == device.id }
        return saveDevices(if (known) list.value.map { if (it.id == device.id) device else it } else list.value + device)
    }

    /**
     * Pairs a device that knows the passkey behind [used], in one step with checking that this is still the passkey. False
     * when it was changed or removed meanwhile, or as in [add].
     */
    @Synchronized
    internal fun addByPasskey(device: NearbyPaired, used: NearbyVerifier): Boolean = verifier === used && add(device)

    /** False when the device is not paired, or the change cannot be saved. */
    @Synchronized
    fun remove(id: String): Boolean = find(id) != null && saveDevices(list.value.filterNot { it.id == id })

    /** Null removes the passkey. Takes a moment, never on the main thread. Calls take effect in their order. */
    fun setPasskey(passkey: String?): Boolean = synchronized(passkeyLock) {
        if (passkey != null && nearbyNewPasskeyProblem(passkey) != null) return false
        val next = passkey?.let { NearbyVerifier.make(it) }
        synchronized(this) {
            val saved = if (next == null) !passkeyFile.exists() || passkeyFile.delete()
            else write(passkeyFile, json.encodeToString(Passkey.serializer(), Passkey(next.salt.toHex(), next.v.toHex())))
            if (saved) {
                verifier = next
                passkeySet.value = next != null
            }
            saved
        }
    }

    @Synchronized
    internal fun verifier(): NearbyVerifier? = verifier

    private fun saveDevices(next: List<NearbyPaired>): Boolean =
        write(devicesFile, json.encodeToString(Devices.serializer(), Devices(next))).also { if (it) list.value = next }

    private fun valid(device: NearbyPaired) =
        nearbyCode(device.id) != null && device.name == nearbyName(device.name) && device.type in setOf("desktop", "phone")

    private fun parseDevices(text: String): List<NearbyPaired> = json.decodeFromString(Devices.serializer(), text).devices.also {
        require(it.size <= NEARBY_PAIRED_MAX && it.all(::valid) && it.distinctBy(NearbyPaired::id).size == it.size)
    }

    private fun parsePasskey(text: String): NearbyVerifier {
        val saved = json.decodeFromString(Passkey.serializer(), text)
        return NearbyVerifier(
            requireNotNull(saved.salt.hexBytes(NEARBY_SALT_LEN)), requireNotNull(saved.verifier.hexBytes(NEARBY_SRP_LEN))
        ).also { require(it.valid) }
    }

    /** [none] when there is no file, or a damaged one, which is moved away so that nothing overwrites it. */
    private fun <T> read(file: File, none: T, parse: (String) -> T): T = try {
        if (file.exists()) parse(file.readText()) else none
    } catch (e: Exception) {
        // Without the text of the error, which may quote the file.
        AppLog.e("Nearby", "${file.name} is damaged and was set aside (${e.javaClass.simpleName})")
        file.renameTo(File(folder, "${file.name}.damaged"))
        none
    }

    private fun write(file: File, text: String): Boolean = try {
        folder.mkdirs()
        val next = File(folder, "${file.name}.new")
        FileOutputStream(next).use {
            it.write(text.toByteArray())
            it.fd.sync()
        }
        Files.move(next.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
        true
    } catch (e: IOException) {
        AppLog.e("Nearby", "${file.name} cannot be saved: $e")
        false
    }
}
