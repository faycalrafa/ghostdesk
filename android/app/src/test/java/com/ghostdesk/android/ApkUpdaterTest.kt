package com.ghostdesk.android

import com.ghostdesk.android.data.ApkUpdater
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ApkUpdaterTest {
    @Test
    fun comparesSemverCorrectly() {
        assertTrue(ApkUpdater.isNewerVersion("1.4.0", "1.3.1"))
        assertTrue(ApkUpdater.isNewerVersion("v2.0.0", "1.9.9"))
        assertTrue(ApkUpdater.isNewerVersion("1.4.1", "1.4.0"))
        assertFalse(ApkUpdater.isNewerVersion("1.4.0", "1.4.0"))
        assertFalse(ApkUpdater.isNewerVersion("1.3.0", "1.4.0"))
        assertFalse(ApkUpdater.isNewerVersion("invalid", "1.4.0"))
    }

    @Test
    fun parsesReleaseWithApkAsset() {
        val sample = """
            {
              "tag_name": "v1.5.0",
              "html_url": "https://github.com/faycalrafa/ghostdesk/releases/tag/v1.5.0",
              "body": "Performance & Android OTA",
              "assets": [
                {
                  "name": "ghostdesk_1.5.0_amd64.deb",
                  "browser_download_url": "https://github.com/faycalrafa/ghostdesk/releases/download/v1.5.0/ghostdesk_1.5.0_amd64.deb",
                  "size": 390000
                },
                {
                  "name": "GhostDesk-1.5.0-android.apk",
                  "browser_download_url": "https://github.com/faycalrafa/ghostdesk/releases/download/v1.5.0/GhostDesk-1.5.0-android.apk",
                  "size": 21000000
                }
              ]
            }
        """.trimIndent()
        val info = ApkUpdater.parseLatestReleaseJson(sample, "1.4.0")
        assertNotNull(info)
        assertEquals("1.5.0", info!!.version)
        assertEquals("GhostDesk-1.5.0-android.apk", info.assetName)
        assertEquals(21000000L, info.sizeBytes)

        assertNull(ApkUpdater.parseLatestReleaseJson(sample, "1.5.0"))
        assertNull(ApkUpdater.parseLatestReleaseJson(sample, "2.0.0"))
    }
}
