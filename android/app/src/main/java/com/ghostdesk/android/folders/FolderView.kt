package com.ghostdesk.android.folders

/* What the screens see of the folders of another device; [FolderVisit] makes it. */

data class FolderOffer(val id: String, val name: String, val level: ShareLevel)

/** [name] is from the other device: show as plain text. */
data class FolderEntry(val name: String, val dir: Boolean, val size: Long, val mtime: Long)

enum class FolderMove { RUNNING, DONE, FAILED, CANCELLED }

/** [left] files of an upload wait after this one; [why] is a word of the protocol. */
data class FolderTransfer(
    val put: Boolean, val name: String, val done: Long = 0, val size: Long = 0, val left: Int = 0,
    val state: FolderMove = FolderMove.RUNNING, val why: String = "",
    /** Bytes a second. */
    val speed: Long = 0,
    /** Where a download was saved. */
    val where: String = "",
    /** What [FolderVisit.again] needs. */
    val ref: String = ""
)

enum class FolderVisitState { NONE, OPENING, OPEN, CLOSED }

data class FolderView(
    val state: FolderVisitState = FolderVisitState.NONE, val device: String = "",
    /** Why it closed. */
    val why: String = "",
    val shares: List<FolderOffer> = emptyList(),
    /** The folder shown. */
    val share: String = "", val path: String = "", val entries: List<FolderEntry> = emptyList(), val more: Boolean = false,
    val transfer: FolderTransfer? = null,
    /** Why the last request did not work. */
    val note: String = "",
    /** A list was asked for and has not come: an empty folder looks the same otherwise. */
    val loading: Boolean = false,
    /** A new folder, rename or delete waits for its answer. */
    val busy: Boolean = false
)
