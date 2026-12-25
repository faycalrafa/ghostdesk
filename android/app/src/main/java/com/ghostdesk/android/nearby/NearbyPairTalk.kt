package com.ghostdesk.android.nearby

import java.io.InputStream

/** How a pairing ended without success. With [tell] the other device does not know yet. */
internal class Ended(val reason: String, val tell: Boolean) : Exception(reason)

/** The messages of a pairing, one at a time. Everything that goes wrong is thrown as [Ended]. */
internal class NearbyPairTalk(private val waits: NearbyWaits) {
    /** Why a read or write on [link] ended. */
    fun brokenOff(link: NearbyLink, ticket: NearbyTicket) = when {
        ticket.cancelled -> Ended("cancelled", true)
        link.late -> Ended("timeout", true)
        else -> Ended("connection", false)
    }

    fun say(link: NearbyLink, ticket: NearbyTicket, message: String) {
        link.allow(waits.step)
        try {
            writeFrame(link.output, message)
        } catch (_: Exception) {
            throw brokenOff(link, ticket)
        }
    }

    /** Reads one message, which must be of this [kind]. */
    fun hear(link: NearbyLink, ticket: NearbyTicket, kind: NearbyStep.Kind, input: InputStream = link.input): NearbyStep {
        link.allow(waits.step)
        link.onTick = { if (ticket.cancelled || link.late) throw brokenOff(link, ticket) }
        val text = try {
            readFrame(input)
        } catch (_: NearbyException) {
            throw Ended("invalid", true)
        } catch (e: Ended) {
            throw e
        } catch (_: Exception) {
            throw brokenOff(link, ticket)
        }
        if (messageType(text) == "refuse") {
            val refusal = runCatching { NearbyReply.parse(text) }.getOrNull() ?: throw Ended("invalid", true)
            throw Ended(refusal.reason.orEmpty().ifEmpty { "invalid" }, false)
        }
        return runCatching { NearbyStep.parse(text) }.getOrNull()?.takeIf { it.kind == kind } ?: throw Ended("invalid", true)
    }
}
