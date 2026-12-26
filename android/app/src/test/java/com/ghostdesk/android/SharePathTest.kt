package com.ghostdesk.android

import com.ghostdesk.android.folders.readablePath
import org.junit.Assert.assertEquals
import org.junit.Test

class SharePathTest {
    private val storage = "com.android.externalstorage.documents"

    @Test
    fun thePhonesOwnStorage() {
        assertEquals("Phone storage › Download › Quick Share", readablePath(storage, "primary:Download/Quick Share", "Quick Share"))
        assertEquals("Phone storage", readablePath(storage, "primary:", "Pixel 5"))
        assertEquals("Phone storage › Documents › Work", readablePath(storage, "home:Work", "Work"))
    }

    @Test
    fun aCard() = assertEquals("SD card › Music", readablePath(storage, "1A2B-3C4D:Music", "Music"))

    @Test
    fun anIdWithoutAVolume() = assertEquals("Music", readablePath(storage, "downloads", "Music"))

    @Test
    fun theFolderOfAnotherApp() = assertEquals("Trips", readablePath("com.example.cloud", "acc:1/xyz", "Trips"))
}
