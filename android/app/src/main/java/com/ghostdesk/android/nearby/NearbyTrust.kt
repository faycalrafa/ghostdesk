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

/** A paired device. Trust belongs to [id]; name, type and username are only what it called itself when it was paired. */
@Serializable
data class NearbyPaired(
    val id: String, val name: String, val type: String,
    /** Unix time in seconds. */
    val since: Long,
    /** Empty when it has none. */
    val user: String = ""
) {
    val code: String get() = nearbyCode(id).orEmpty()
}

/** What [NearbyTrust.admit] did. */
internal enum class NearbyAdmission { ADMITTED, NOT_WELCOME, OTHER_PASSKEY, NOT_STORED }

/**
 * The account, the paired devices and those that were removed. Kept in [folder], which must be left out of backups: on
 * another phone, with another key, none of it would be true. A damaged file is set aside and trusts nobody.
 * Changes are kept only once they are on disk. Safe from any thread, but it writes files.
 */
class NearbyTrust(private val folder: File) {
    @Serializable
    private class Devices(val paired: List<NearbyPaired>, val removed: List<String>)

    @Serializable
    private class Account(val user: String, val secret: String, val salt: String, val verifier: String)

    private val json = Json { ignoreUnknownKeys = true }
    private val devicesFile = File(folder, "devices.json")
    private val accountFile = File(folder, "account.json")

    private var account = read(accountFile, null, ::parseAccount)

    /** There is an account file that cannot be used: nothing that belonged to it holds any more. */
    internal val accountLost: Boolean = account == null && File(folder, "${accountFile.name}.damaged").exists()

    private val userNow = MutableStateFlow(account?.user)
    private val list: MutableStateFlow<List<NearbyPaired>>
    private val gone: MutableStateFlow<List<String>>

    init {
        val none = Devices(emptyList(), emptyList())
        val kept = if (accountLost) none else read(devicesFile, none, ::parseDevices)
        list = MutableStateFlow(kept.paired)
        gone = MutableStateFlow(kept.removed)
        // That must hold next time too.
        if (accountLost && devicesFile.exists()) write(devicesFile, json.encodeToString(Devices.serializer(), none))
    }

    /** Oldest pairing first. */
    val devices: StateFlow<List<NearbyPaired>> = list.asStateFlow()

    /** The devices that the owner removed, oldest first: they stay away until [allow]. */
    val removedDevices: StateFlow<List<String>> = gone.asStateFlow()

    /** The username of the account; null without one. */
    val user: StateFlow<String?> = userNow.asStateFlow()

    fun find(id: String): NearbyPaired? = list.value.find { it.id == id }

    fun removed(id: String): Boolean = id in gone.value

    /** Whether [id] could not be added. */
    internal fun full(id: String): Boolean = list.value.size >= NEARBY_PAIRED_MAX && find(id) == null

    @Synchronized
    internal fun account(): NearbyAccount? = account

    /** Pairs a device, or replaces what is known about it. False when the list is full or cannot be saved. */
    @Synchronized
    fun add(device: NearbyPaired): Boolean {
        if (full(device.id) || !valid(device)) return false
        val known = list.value.any { it.id == device.id }
        val paired = if (known) list.value.map { if (it.id == device.id) device else it } else list.value + device
        return save(paired, gone.value - device.id)
    }

    /**
     * The last step of a pairing, in one go with every check: not a removed device, [welcome] still agrees unless this
     * device asked for it itself, and the account is still the one behind [used].
     */
    @Synchronized
    internal fun admit(device: NearbyPaired, used: NearbyVerifier?, welcome: () -> Boolean): NearbyAdmission = when {
        removed(device.id) || !welcome() -> NearbyAdmission.NOT_WELCOME
        used != null && account?.verifier !== used -> NearbyAdmission.OTHER_PASSKEY
        add(device) -> NearbyAdmission.ADMITTED
        else -> NearbyAdmission.NOT_STORED
    }

    /** Takes a device off the list, as when it says so itself. False when it is not paired or that cannot be saved. */
    @Synchronized
    fun remove(id: String): Boolean = find(id) != null && save(list.value.filterNot { it.id == id }, gone.value)

    /** Takes a device off the list and keeps it away. */
    @Synchronized
    fun block(id: String): Boolean =
        nearbyCode(id) != null && save(list.value.filterNot { it.id == id }, (gone.value - id + id).takeLast(NEARBY_PAIRED_MAX))

    @Synchronized
    fun allow(id: String): Boolean = !removed(id) || save(list.value, gone.value - id)

    /**
     * Replaces the account, or removes it with null, and with it every pairing: the devices first, which are put back
     * when the account cannot be written.
     */
    @Synchronized
    internal fun setAccount(next: NearbyAccount?): Boolean {
        val paired = list.value
        val removed = gone.value
        if (!save(emptyList(), emptyList())) return false
        val saved = if (next == null) !accountFile.exists() || accountFile.delete() else write(
            accountFile, json.encodeToString(
                Account.serializer(), Account(next.user, next.secret, next.verifier.salt.toHex(), next.verifier.v.toHex())
            )
        )
        if (!saved) {
            save(paired, removed)
            return false
        }
        account = next
        userNow.value = next?.user
        // What 1.9 kept is never read.
        if (next != null) listOf("paired.json", "passkey.json").forEach { File(folder, it).delete() }
        return true
    }

    private fun save(paired: List<NearbyPaired>, removed: List<String>): Boolean =
        write(devicesFile, json.encodeToString(Devices.serializer(), Devices(paired, removed))).also {
            if (it) {
                list.value = paired
                gone.value = removed
            }
        }

    private fun valid(device: NearbyPaired) = nearbyCode(device.id) != null && device.name == nearbyName(device.name) &&
        device.type in setOf("desktop", "phone") && device.since >= 0 &&
        (device.user.isEmpty() || nearbyUser(device.user) == device.user)

    private fun parseDevices(text: String): Devices = json.decodeFromString(Devices.serializer(), text).also { kept ->
        require(kept.paired.size <= NEARBY_PAIRED_MAX && kept.paired.all(::valid))
        require(kept.paired.distinctBy(NearbyPaired::id).size == kept.paired.size)
        require(kept.removed.size <= NEARBY_PAIRED_MAX && kept.removed.all { nearbyCode(it) != null })
    }

    private fun parseAccount(text: String): NearbyAccount {
        val saved = json.decodeFromString(Account.serializer(), text)
        require(nearbyUser(saved.user) == saved.user && saved.secret.hexBytes(NEARBY_HASH_LEN) != null)
        val verifier = NearbyVerifier(
            requireNotNull(saved.salt.hexBytes(NEARBY_SALT_LEN)), requireNotNull(saved.verifier.hexBytes(NEARBY_SRP_LEN))
        )
        require(verifier.valid)
        return NearbyAccount(saved.user, saved.secret, verifier)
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
