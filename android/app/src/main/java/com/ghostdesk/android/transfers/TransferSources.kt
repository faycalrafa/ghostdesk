package com.ghostdesk.android.transfers

import com.ghostdesk.android.chat.ChatFetchState
import com.ghostdesk.android.chat.ChatSendState
import com.ghostdesk.android.folders.FolderMove
import com.ghostdesk.android.folders.FolderView
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTransfer

/* The three kinds of transfers as entries of the one list (R27). */

/** `Send files`, in either direction. A request that waits for its answer here is no transfer yet: null. */
internal fun entryOf(t: NearbyTransfer): TransferEntry? {
    if (t.incoming && t.state == null || t.files.isEmpty() || t.incoming && t.reason == "declined") return null
    val state = when (t.state) {
        null -> "waiting"
        NearbyState.ACTIVE -> "running"
        NearbyState.PAUSED -> if (t.reason.isEmpty()) "waiting" else "paused"
        NearbyState.DONE -> "done"
        NearbyState.CANCELLED -> "cancelled"
        else -> "failed"
    }
    val paused = t.state == NearbyState.PAUSED
    return TransferEntry(
        t.id, "send", !t.incoming, t.peerId, t.files.first().name, t.files.size, t.total, t.done, t.speed, state,
        by = if (paused) t.reason else "", why = if (paused) "" else t.reason, where = t.where
    )
}

internal fun entryOf(f: ChatFetchState) = TransferEntry(
    "chat:${f.message}", "chat", false, f.holder, f.name, 1, f.total, f.done, f.speed, f.state, f.by, f.why, where = f.where, ref = f.contact
)

internal fun entryOf(s: ChatSendState) =
    TransferEntry("sent:${s.message}", "chat", true, s.device, s.name, 1, s.total, s.done, s.speed, s.state, s.by, ref = s.contact)

/** Follows the one transfer of the shared folders: a run of files that are sent is one entry. */
internal class FolderEntries(private val log: TransferLog, private val clock: () -> Long = System::currentTimeMillis) {
    private var id = ""
    private var count = 0

    /** The next transfer takes the place of this entry. */
    var again = ""

    fun follow(view: FolderView) {
        val t = view.transfer ?: return
        if (id.isEmpty()) {
            if (t.state != FolderMove.RUNNING) return
            id = again.ifEmpty { "dir:${clock()}" }
            again = ""
            count = t.left + 1
        }
        val state = when (t.state) {
            FolderMove.RUNNING -> "running"
            FolderMove.DONE -> "done"
            FolderMove.CANCELLED -> "cancelled"
            else -> "failed"
        }
        log.put(TransferEntry(id, "folder", t.put, view.device, t.name, count, t.size, t.done, t.speed, state, why = t.why, where = t.where, ref = t.ref))
        if (t.state != FolderMove.RUNNING) id = ""
    }
}
