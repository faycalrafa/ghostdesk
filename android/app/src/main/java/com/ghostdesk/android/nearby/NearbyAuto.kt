package com.ghostdesk.android.nearby

/* The devices of one account pair by themselves. The same rules as in tr_nearby_auto.c. */

private const val ASK_AFTER_MS = 15_000L // before the device with the larger id asks
private const val BUSY_MS = 5_000L
private const val BACKOFF_MS = 60_000L
private const val BACKOFF_MAX_MS = 15 * 60_000L
private const val RECORDS_MAX = 64

/** How often the hub looks again while a candidate waits. */
internal const val NEARBY_AUTO_CHECK_MS = 5_000L

/** What is remembered about one device that has our username. */
internal class NearbyCandidate(val id: String) {
    /** Since when it is a candidate; null when it is none at present. */
    var seen: Long? = null
    var notBefore = Long.MIN_VALUE
        private set

    /** The last pause that was doubled. */
    private var wait = 0L

    /** Not again until the account changes. */
    var stopped = false
        private set

    /** Our username, but another passkey. */
    var mismatch = false
        private set

    /** Notes how an attempt of ours ended; [reason] is empty when it paired. */
    fun result(reason: String, proofSent: Boolean, now: Long) {
        when {
            reason.isEmpty() -> {
                stopped = false
                mismatch = false
                notBefore = Long.MIN_VALUE
                wait = 0
            }
            proofSent || reason in setOf("passkey", "nopasskey", "identity", "version") -> {
                stopped = true
                mismatch = mismatch || reason == "passkey"
            }
            reason == "busy" || reason == "cancelled" -> notBefore = now + BUSY_MS // cancelled: theirs went first
            else -> {
                wait = if (wait == 0L) BACKOFF_MS else minOf(wait * 2, BACKOFF_MAX_MS)
                notBefore = now + wait
            }
        }
    }
}

/** The records of the candidates. Safe from any thread. */
internal class NearbyAuto {
    private val records = LinkedHashMap<String, NearbyCandidate>()

    private fun record(id: String): NearbyCandidate = records.getOrPut(id) {
        if (records.size >= RECORDS_MAX) records.values.firstOrNull { it.seen == null }?.let { records.remove(it.id) }
        NearbyCandidate(id)
    }

    /**
     * The candidates are now [ids]. Returns the one to ask now, which is none unless [mayAsk], and whether any is left
     * to be asked later.
     */
    @Synchronized
    fun look(ids: List<String>, ownId: String, now: Long, mayAsk: Boolean): Pair<String?, Boolean> {
        records.values.filter { it.id !in ids }.forEach { it.seen = null }
        val candidates = ids.map { record(it) }.onEach { if (it.seen == null) it.seen = now }
        return (if (mayAsk) next(candidates, ownId, now) else null) to candidates.any { !it.stopped }
    }

    @Synchronized
    fun result(id: String, reason: String, proofSent: Boolean, now: Long) = record(id).result(reason, proofSent, now)

    @Synchronized
    fun mismatched(id: String): Boolean = records[id]?.mismatch == true

    /** What was tried before says nothing about another account. */
    @Synchronized
    fun forget() = records.clear()

    companion object {
        /** The device with the smaller id asks at once, the other once it has seen the candidate for 15 s. */
        fun next(candidates: Collection<NearbyCandidate>, ownId: String, now: Long): String? = candidates.firstOrNull {
            val seen = it.seen
            !it.stopped && seen != null && now >= it.notBefore && (ownId < it.id || now - seen >= ASK_AFTER_MS)
        }?.id
    }
}
