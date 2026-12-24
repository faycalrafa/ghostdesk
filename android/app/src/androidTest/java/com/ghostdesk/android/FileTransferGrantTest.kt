package com.ghostdesk.android

import android.content.Intent
import android.net.Uri
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.data.FileTransferService
import com.ghostdesk.android.data.SavedMachine
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith

/** Shared files can be read only by whoever holds the grant: the screen that received them, or this service. */
@RunWith(AndroidJUnit4::class)
class FileTransferGrantTest {
    @Test
    fun theUploadServiceMayReadTheFiles() {
        val uris = List(3) { Uri.parse("content://com.example.files/$it") }
        val intent = FileTransferService.uploadIntent(
            InstrumentationRegistry.getInstrumentation().targetContext, SavedMachine("m", "PC", "http://192.168.1.9:7442"), uris
        )
        assertEquals(Intent.FLAG_GRANT_READ_URI_PERMISSION, intent.flags and Intent.FLAG_GRANT_READ_URI_PERMISSION)
        assertEquals(uris, intent.clipData?.let { clip -> List(clip.itemCount) { clip.getItemAt(it).uri } })
    }
}
