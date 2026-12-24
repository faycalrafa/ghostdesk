package com.ghostdesk.android.data

import java.net.URI
import java.net.URLDecoder
import java.nio.charset.StandardCharsets

data class ParsedHostUrl(
    val baseUrl: String,
    val token: String,
    val suggestedName: String
)

object UrlParser {
    private val TOKEN_QUERY_KEYS = setOf("token", "code", "auth", "t")

    /**
     * Parses a QR code payload or manually entered host string into a normalized base URL
     * and optional direct-access token.
     *
     * Supports:
     * - https://host.ts.net:7443
     * - http://192.168.1.50:7444/T/ABC123
     * - http://192.168.1.50:7444/t/ABC123
     * - http://192.168.1.50:7444/?token=ABC123
     * - 192.168.1.50:7444 (defaults to http://; bare hostnames like box.ts.net default to https://)
     */
    fun parse(raw: String, fallbackToken: String = ""): ParsedHostUrl? {
        val trimmed = raw.trim()
        if (trimmed.isEmpty()) return null

        val hasScheme = Regex("^[a-zA-Z][a-zA-Z0-9+.-]*://").containsMatchIn(trimmed)
        val withScheme = if (hasScheme) {
            trimmed
        } else {
            val lower = trimmed.lowercase()
            val scheme = if (lower.contains(".ts.net")) "https://" else "http://"
            scheme + trimmed
        }

        val uri = try {
            URI(withScheme)
        } catch (_: Exception) {
            return null
        }

        val scheme = uri.scheme?.lowercase() ?: return null
        if (scheme != "http" && scheme != "https") return null
        val host = uri.host?.takeIf { it.isNotBlank() } ?: return null

        val port = uri.port
        val defaultPort = if (scheme == "https") 443 else 80
        val hostPart = if (host.contains(':') && !host.startsWith("[")) "[$host]" else host
        val baseUrl = if (port > 0 && port != defaultPort) {
            "$scheme://$hostPart:$port"
        } else {
            "$scheme://$hostPart"
        }

        var token = ""

        // Check /T/<token> or /t/<token> path format
        val path = uri.rawPath.orEmpty()
        val pathSegments = path.split('/').filter { it.isNotEmpty() }
        if (pathSegments.size == 2 && pathSegments[0].equals("t", ignoreCase = true)) {
            token = decode(pathSegments[1])
        }

        // Check query parameters (?token=..., ?t=..., ?code=...)
        if (token.isEmpty()) {
            val query = uri.rawQuery.orEmpty()
            for (pair in query.split('&')) {
                if (pair.isEmpty()) continue
                val eq = pair.indexOf('=')
                if (eq <= 0) continue
                val key = decode(pair.substring(0, eq)).lowercase()
                val value = decode(pair.substring(eq + 1))
                if (key in TOKEN_QUERY_KEYS && value.isNotEmpty()) {
                    token = value
                    break
                }
            }
        }

        if (token.isEmpty()) {
            token = fallbackToken.trim()
        }

        val suggestedName = host
            .substringBefore('.')
            .takeIf { it.isNotBlank() && !it.all { ch -> ch.isDigit() || ch == '.' } }
            ?: host

        return ParsedHostUrl(
            baseUrl = baseUrl,
            token = token,
            suggestedName = suggestedName
        )
    }

    private fun decode(s: String): String = try {
        URLDecoder.decode(s, StandardCharsets.UTF_8.name()).trim()
    } catch (_: Exception) {
        s.trim()
    }
}
