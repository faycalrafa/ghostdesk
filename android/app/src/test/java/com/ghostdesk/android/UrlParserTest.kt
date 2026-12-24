package com.ghostdesk.android

import com.ghostdesk.android.data.UrlParser
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class UrlParserTest {
    @Test
    fun parsesTailscaleHttpsUrl() {
        val parsed = UrlParser.parse("https://box.tail123.ts.net:7443")
        assertNotNull(parsed)
        assertEquals("https://box.tail123.ts.net:7443", parsed!!.baseUrl)
        assertEquals("", parsed.token)
        assertEquals("box", parsed.suggestedName)
    }

    @Test
    fun parsesDirectUpperTPathToken() {
        val parsed = UrlParser.parse("http://192.168.1.50:7444/T/ABC123")
        assertNotNull(parsed)
        assertEquals("http://192.168.1.50:7444", parsed!!.baseUrl)
        assertEquals("ABC123", parsed.token)
        assertEquals("192.168.1.50", parsed.suggestedName)
    }

    @Test
    fun parsesDirectLowerTPathToken() {
        val parsed = UrlParser.parse("http://192.168.1.50:7444/t/xyz")
        assertNotNull(parsed)
        assertEquals("http://192.168.1.50:7444", parsed!!.baseUrl)
        assertEquals("xyz", parsed.token)
    }

    @Test
    fun parsesQueryToken() {
        val parsed = UrlParser.parse("http://192.168.1.50:7444/?token=K9M2")
        assertNotNull(parsed)
        assertEquals("http://192.168.1.50:7444", parsed!!.baseUrl)
        assertEquals("K9M2", parsed.token)
    }

    @Test
    fun parsesBareIpAndPort() {
        val parsed = UrlParser.parse("192.168.1.50:7444")
        assertNotNull(parsed)
        assertEquals("http://192.168.1.50:7444", parsed!!.baseUrl)
        assertEquals("", parsed.token)
    }

    @Test
    fun parsesBareTsNetHostnameAsHttps() {
        val parsed = UrlParser.parse("myhost.tail123.ts.net")
        assertNotNull(parsed)
        assertEquals("https://myhost.tail123.ts.net", parsed!!.baseUrl)
        assertEquals("myhost", parsed.suggestedName)
    }

    @Test
    fun appliesFallbackTokenWhenUrlHasNone() {
        val parsed = UrlParser.parse("http://192.168.1.50:7444", fallbackToken = "FALLBACK")
        assertNotNull(parsed)
        assertEquals("FALLBACK", parsed!!.token)
    }

    @Test
    fun rejectsInvalidInputs() {
        assertNull(UrlParser.parse(""))
        assertNull(UrlParser.parse("   "))
        assertNull(UrlParser.parse("ftp://192.168.1.50:21"))
        assertNull(UrlParser.parse("http://"))
    }
}
