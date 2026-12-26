package com.ghostdesk.android.data

/** Whether [url] is one of this computer's addresses. */
internal fun SavedMachine.has(url: String): Boolean =
    baseUrl.equals(url, ignoreCase = true) || addresses.any { it.url.equals(url, ignoreCase = true) }

/**
 * Entries of one computer, known by their [SavedMachine.deviceId], become one that keeps every address and token.
 * The one connected last gives the id, name, address and token. The newest comes first.
 */
internal fun mergeMachines(list: List<SavedMachine>): List<SavedMachine> {
    val order = compareByDescending<SavedMachine> { it.lastConnectedMs }.thenByDescending { it.addedAtMs }
    val (known, unknown) = list.sortedWith(order).partition { it.deviceId.isNotEmpty() }
    return (known.groupBy { it.deviceId }.values.map(::one) + unknown).sortedWith(order)
}

/** [same] is the entries of one computer, the one connected last first. */
private fun one(same: List<SavedMachine>): SavedMachine {
    val first = same.first()
    val all = same.flatMap { listOf(MachineAddress(it.baseUrl, it.token)) + it.addresses }
    // Of equal addresses the one with a token stays, and of two tokens the one that comes first.
    val urls = all.groupBy { it.url.lowercase() }.mapValues { (_, equal) -> equal.find { it.token.isNotBlank() } ?: equal.first() }
    val own = first.baseUrl.lowercase()
    return first.copy(
        token = urls.getValue(own).token,
        addresses = urls.filterKeys { it != own }.values.toList(),
        platform = same.firstOrNull { it.platform.isNotEmpty() }?.platform.orEmpty(),
        deviceType = same.firstOrNull { it.deviceType.isNotEmpty() }?.deviceType.orEmpty(),
        lastConnectedMs = same.maxOf { it.lastConnectedMs },
        addedAtMs = same.minOf { it.addedAtMs },
        tailnetUrl = same.firstOrNull { it.tailnetUrl.isNotEmpty() }?.tailnetUrl.orEmpty()
    )
}
