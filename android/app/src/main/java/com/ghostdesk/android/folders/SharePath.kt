package com.ghostdesk.android.folders

private const val STORAGE = "com.android.externalstorage.documents"

/**
 * Where a chosen folder is, in words: `primary:Download/Quick Share` becomes "Phone storage › Download › Quick Share". Only
 * Android's own storage names its folders by their path; for the folders of another app ([authority]) there is only [name].
 */
internal fun readablePath(authority: String?, treeId: String, name: String): String {
    if (authority != STORAGE || ':' !in treeId) return name
    val start = when (treeId.substringBefore(':')) {
        "primary" -> listOf("Phone storage")
        "home" -> listOf("Phone storage", "Documents")
        else -> listOf("SD card")
    }
    return (start + treeId.substringAfter(':').split('/').filter { it.isNotEmpty() }).joinToString(" › ")
}
