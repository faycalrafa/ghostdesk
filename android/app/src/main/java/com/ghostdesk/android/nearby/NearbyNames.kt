package com.ghostdesk.android.nearby

import java.lang.Character.ENCLOSING_MARK
import java.lang.Character.NON_SPACING_MARK

private const val SHOWN_MAX = 60
private const val SHOWN_TAIL = 29 // with "…" and the start: 60
private const val MARKS_MAX = 2 // in a row: more could cover the lines around them
private const val HIDDEN = 0x2026 // "…"

/** Control characters, line separators, marks that reorder text, and characters nobody can see; as on Linux. */
private val dropped = listOf(
    0x00..0x1F, 0x7F..0x9F, 0xAD..0xAD, 0x34F..0x34F, 0x61C..0x61C, 0x17B4..0x17B5, 0x180B..0x180F, 0x200B..0x200F,
    0x2028..0x202E, 0x2060..0x206F, 0xFE00..0xFE0F, 0xFEFF..0xFEFF, 0xFFF0..0xFFFB, 0x1BCA0..0x1BCA3, 0x1D173..0x1D17A,
    0xE0000..0xE0FFF
)

/** Everything that looks like empty space. */
private val blank = listOf(
    0x20..0x20, 0xA0..0xA0, 0x115F..0x1160, 0x1680..0x1680, 0x2000..0x200A, 0x202F..0x202F, 0x205F..0x205F, 0x2800..0x2800,
    0x3000..0x3000, 0x3164..0x3164, 0xFFA0..0xFFA0
)

/** Everything that looks like a dash; as on Linux. */
private val dashes = listOf(
    0x2D..0x2D, 0xAF..0xAF, 0x2C9..0x2C9, 0x2CD..0x2CD, 0x2D7..0x2D7, 0x58A..0x58A, 0x5BE..0x5BE, 0x1173..0x1173,
    0x1400..0x1400, 0x1806..0x1806, 0x2010..0x2015, 0x203E..0x203E, 0x2043..0x2043, 0x207B..0x207B, 0x208B..0x208B,
    0x2212..0x2212, 0x23AF..0x23AF, 0x23E4..0x23E4, 0x2500..0x2501, 0x2796..0x2796, 0x2E17..0x2E17, 0x2E1A..0x2E1A,
    0x2E3A..0x2E3B, 0x2E40..0x2E40, 0x2F00..0x2F00, 0x301C..0x301C, 0x3030..0x3030, 0x30A0..0x30A0, 0x30FC..0x30FC,
    0x3161..0x3161, 0x4E00..0x4E00, 0xFE31..0xFE32, 0xFE58..0xFE58, 0xFE63..0xFE63, 0xFF0D..0xFF0D, 0xFF70..0xFF70,
    0xFFDA..0xFFDA, 0x10110..0x10110, 0x10EAD..0x10EAD
)

private operator fun List<IntRange>.contains(c: Int) = any { c in it }
private fun isMark(c: Int) = Character.getType(c).let { it == NON_SPACING_MARK.toInt() || it == ENCLOSING_MARK.toInt() }

/** Greek and Cyrillic letters that look like A to F. */
private const val ALIKE = "ΑΒΕϹАВЕСаесϲ"

/** Also written full-width or in a mathematical alphabet. */
private fun isHex(c: Int): Boolean = when (c) {
    in 0xFF01..0xFF5E -> isHex(c - 0xFEE0)
    in 0x1D7CE..0x1D7FF -> true
    in 0x1D400..0x1D6A3 -> (c - 0x1D400) % 26 < 6
    else -> c < 0x10000 && (c.toChar() in '0'..'9' || c.toChar() in 'a'..'f' || c.toChar() in 'A'..'F' || c.toChar() in ALIKE)
}

private fun isDecimal(c: Int) = c in 0x30..0x39 || c in 0xFF10..0xFF19 || c in 0x1D7CE..0x1D7FF

/** Codes mix both. Dates, photo names and words such as "Face Cafe" do not. */
private fun hasDigitAndLetter(part: List<Int>) = part.filter(::isHex).let { hex -> hex.any(::isDecimal) && !hex.all(::isDecimal) }

/** Joins groups of digits, besides spaces and dashes. */
private const val SIGNS = ".,:;_/\\|+~*\u00B7\u2022\u2219\u22C5\u30FB"

/** The end of four groups of four digits, whatever single sign or space joins them; [start] if there are none. */
private fun fourGroupsEnd(text: List<Int>, start: Int): Int {
    fun joinersEnd(from: Int): Int {
        var at = from
        while (at < text.size && (text[at] == 0x20 || text[at] in dashes || isMark(text[at]))) at++
        return at
    }
    var at = start
    repeat(4) { group ->
        var digits = 0
        var end = at
        while (end < text.size && (isHex(text[end]) || digits > 0 && isMark(text[end]))) if (isHex(text[end++])) digits++
        if (digits != 4) return start
        if (group == 3) return end
        at = joinersEnd(end)
        if (at < text.size && text[at] < 0x10000 && text[at].toChar() in SIGNS) at = joinersEnd(at + 1)
        if (at == end) return start
    }
    return start
}

/** The end of what looks like a device code at [start]; [start] if nothing does. The same rules as in tr_nearby_text.c. */
private fun codeEnd(text: List<Int>, start: Int): Int {
    val groups = fourGroupsEnd(text, start)
    if (groups > start) return groups
    val end = longRunEnd(text, start)
    return if (hasDigitAndLetter(text.subList(start, end))) end else start
}

/** The end of a run of digits, spaces and dashes that is as long as a code or a good part of one; [start] if it is not. */
private fun longRunEnd(text: List<Int>, start: Int): Int {
    var digits = 0
    fun digitsFrom(from: Int): Int {
        var at = from
        digits = 0
        while (at < text.size && (isHex(text[at]) || digits > 0 && isMark(text[at]))) if (isHex(text[at++])) digits++
        return at
    }
    var end = digitsFrom(start)
    if (digits >= 12) return end
    // Such as the end of "Code".
    val word = if (end - start <= 3 && text.subList(start, end).all { it or 0x20 in 0x61..0x66 }) digits else 0
    var all = digits
    var fours = if (digits == 4) 1 else 0
    var foursEnd = end
    while (true) {
        var from = end
        while (from < text.size && (text[from] == 0x20 || text[from] in dashes || isMark(text[from]))) from++
        val next = if (from > end) digitsFrom(from) else from
        if (next == from) break
        all += digits
        if (digits == 4 && fours > 0 && foursEnd == end) {
            fours++
            foursEnd = next
        }
        end = next
    }
    return when {
        fours >= 4 -> foursEnd
        all >= 16 -> if (word > 0 && all - word >= 16) start else end
        fours >= 2 -> foursEnd
        else -> start
    }
}

/** Puts `…` in place of groups of four hexadecimal digits, of 12 in a row, and of as many as a code has in other groups. */
private fun hideCodes(text: List<Int>): List<Int> {
    val out = mutableListOf<Int>()
    var at = 0
    while (at < text.size) {
        val end = if (isHex(text[at])) codeEnd(text, at) else at
        if (end > at) {
            out += HIDDEN
            at = end
            continue
        }
        val hex = isHex(text[at])
        do out += text[at++] while (hex && at < text.size && (isHex(text[at]) || isMark(text[at])))
    }
    return out
}

/**
 * A name of a device or file as people may see it: on one line, with nothing that hides or reorders text, and at
 * most 60 characters. A long one loses its middle, so a file keeps its extension. Anything that looks like a device
 * code becomes `…`, since the code is what proves who is asking. Every name from another device goes through here
 * before it is shown.
 */
fun nearbyPlain(name: String): String {
    val clean = mutableListOf<Int>()
    var space = false
    var marks = 0
    for (c in name.codePoints().toArray()) {
        if (c in blank) {
            space = clean.isNotEmpty()
            marks = 0
        } else if (c !in dropped) {
            marks = if (isMark(c)) marks + 1 else 0
            if (marks > MARKS_MAX) continue
            if (space) clean += 0x20
            space = false
            clean += c
        }
    }
    val shown = hideCodes(clean)
    fun text(part: List<Int>) = buildString { part.forEach(::appendCodePoint) }
    return when {
        shown.isEmpty() -> "?"
        shown.size <= SHOWN_MAX -> text(shown)
        else -> text(shown.take(SHOWN_MAX - SHOWN_TAIL - 1)) + "…" + text(shown.takeLast(SHOWN_TAIL))
    }
}

/** The same in quotes, for a request. The name cannot end the quotes itself. */
internal fun nearbyQuoted(name: String): String =
    "\"" + nearbyPlain(name).map { if (it in "\"\u201C\u201D") '\'' else it }.joinToString("") + "\""

/** `Karim · Pixel 8`, or only the device name. Neither part can bring a `·` of its own. */
internal fun nearbyPerson(user: String, name: String): String {
    fun part(text: String) = nearbyPlain(text).replace('·', ' ')
    return if (user.isEmpty()) part(name) else "${part(user)} · ${part(name)}"
}

internal const val NEARBY_OWN_USER_WARNING = "Uses your username, but is not one of your devices."

/** `Karim · Pixel 8 wants to send 3 files` */
internal fun nearbyRequestSummary(request: NearbyTransfer): String {
    val count = request.files.size
    return "${nearbyPerson(request.peerUser, request.peerName)} wants to send ${if (count == 1) "1 file" else "$count files"}"
}

/** `holiday.zip and 2 more · 24.1 MB`, then the code, and the warning about a borrowed username. */
internal fun nearbyRequestBody(request: NearbyTransfer): List<String> {
    val first = nearbyPlain(request.files.first().name)
    val more = if (request.files.size > 1) " and ${request.files.size - 1} more" else ""
    return listOfNotNull(
        "$first$more · ${nearbySize(request.total)}",
        "Device code ${nearbyCode(request.peerId).orEmpty()}${nearbyVia(request.overTailnet)}",
        NEARBY_OWN_USER_WARNING.takeIf { request.claimsOwnUser }
    )
}

/** What the sender of a request cannot choose. Shown before every name, which may look like it. */
internal fun nearbyRequestFacts(request: NearbyTransfer): String =
    "Code ${nearbyCode(request.peerId).orEmpty()} · ${nearbySize(request.total)}"

/** The first [names] of [total] files, then how many more. */
internal fun nearbyNameLines(names: List<String>, total: Int): List<String> =
    names.map(::nearbyPlain) + listOfNotNull((total - names.size).takeIf { it > 0 }?.let { "and $it more" })

private const val FILES_SHOWN = 5

/** Up to five names, then how many more. */
fun nearbyFileLines(files: List<NearbyFile>): List<String> = nearbyNameLines(files.take(FILES_SHOWN).map { it.name }, files.size)
