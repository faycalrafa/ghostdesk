package com.ghostdesk.android.av

import android.Manifest
import android.app.NotificationManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.media.projection.MediaProjectionManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.ui.nearby.PromptDialog

private const val PROMPT = "prompt"
private const val SHARE = "share"
private const val ASKED = "asked"

/**
 * The questions only the screen can answer: whether a device may use this camera or microphone, and Android's own
 * question before this phone's sound goes to another one. Android starts camera and microphone only from here.
 */
class ConsentActivity : ComponentActivity() {
    /** Allowed in the dialog, now waiting for Android's permissions. */
    private var allowed: String? = null

    private val permissions = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        val share = intent.getStringExtra(SHARE)
        if (share != null) capture() else allowed?.let(::allow)
    }

    private val projection = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        val device = intent.getStringExtra(SHARE)
        val data = it.data
        if (it.resultCode == RESULT_OK && data != null && device != null) {
            try {
                AvForegroundService.share(this, device, it.resultCode, data)
            } catch (e: Exception) {
                say("The sound of this phone cannot be shared now.")
            }
        }
        finish()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        open++
        val settings = NearbyHub.settings(this)
        allowed = savedInstanceState?.getString(ASKED)
        if (intent.getStringExtra(SHARE) != null) {
            if (!avCanPlayThere(Build.VERSION.SDK_INT)) return finish()
            if (savedInstanceState == null) {
                val missing = missing(Manifest.permission.RECORD_AUDIO)
                if (missing.isEmpty()) capture() else permissions.launch(missing)
            }
            return
        }
        val id = intent.getStringExtra(PROMPT) ?: return finish()
        setContent {
            val current by settings.settings.collectAsState()
            val prompts by NearbyHub.services.prompts.collectAsState()
            val user by NearbyHub.account.collectAsState()
            val prompt = prompts.find { it.id == id && avNeedsConsent(it) }
            if (prompt == null) LaunchedEffect(Unit) { finish() }
            else GhostDeskTheme(themeMode = current.themeMode) {
                PromptDialog(prompt, user) { accept -> if (accept) wanted(prompt) else refuse(prompt.id) }
            }
        }
    }

    override fun onDestroy() {
        open--
        super.onDestroy()
    }

    override fun onStart() {
        super.onStart()
        NearbyHub.appStarted(this)
    }

    override fun onStop() {
        NearbyHub.appStopped()
        super.onStop()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putString(ASKED, allowed)
    }

    /** The permissions not yet given; also the one for the notice, which must be seen. */
    private fun missing(vararg needed: String): Array<String> {
        val all = if (Build.VERSION.SDK_INT >= 33) needed.toList() + Manifest.permission.POST_NOTIFICATIONS
        else needed.toList()
        return all.filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }.toTypedArray()
    }

    private fun permissionFor(mode: AvMode) =
        if (mode == AvMode.CAMERA) Manifest.permission.CAMERA else Manifest.permission.RECORD_AUDIO

    private fun wanted(prompt: NearbyPrompt) {
        val mode = avMode(prompt.peer.args) ?: return refuse(prompt.id)
        val missing = missing(permissionFor(mode))
        if (missing.isEmpty()) return allow(prompt.id)
        allowed = prompt.id
        permissions.launch(missing)
    }

    private fun allow(id: String) {
        allowed = null
        val prompt = NearbyHub.services.prompts.value.find { it.id == id } ?: return finish()
        val mode = avMode(prompt.peer.args) ?: return refuse(id)
        val noticed = getSystemService(NotificationManager::class.java)?.areNotificationsEnabled() == true
        if (checkSelfPermission(permissionFor(mode)) != PackageManager.PERMISSION_GRANTED || !noticed) {
            say("Allow notifications and the ${if (mode == AvMode.CAMERA) "camera" else "microphone"} in Settings first.")
            return refuse(id)
        }
        // The foreground service starts now, while this is on screen.
        NearbyHub.av.grant(prompt.peer.id, prompt.peer.name, mode)
        if (!NearbyHub.answer(id, true)) NearbyHub.av.revoke(prompt.peer.id, mode)
        finish()
    }

    private fun refuse(id: String) {
        NearbyHub.answer(id, false)
        finish()
    }

    /** Android asks by itself, each time. */
    private fun capture() {
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED ||
            getSystemService(NotificationManager::class.java)?.areNotificationsEnabled() != true
        ) {
            say("Allow notifications and the microphone in Settings first. The microphone itself is not used.")
            return finish()
        }
        projection.launch(getSystemService(MediaProjectionManager::class.java).createScreenCaptureIntent())
    }

    private fun say(text: String) = Toast.makeText(applicationContext, text, Toast.LENGTH_LONG).show()

    companion object {
        /** Written on the main thread only. */
        @Volatile
        private var open = 0

        /** While one of these questions, or Android's dialog above it, is there. */
        val isOpen: Boolean get() = open > 0

        private fun intent(context: Context, key: String, value: String) =
            Intent(context, ConsentActivity::class.java)
                .putExtra(key, value)
                .setData(Uri.fromParts(key, value, null)) // keeps the intents of two requests apart
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)

        /** For the request [prompt] of another device. */
        fun ask(context: Context, prompt: String): Intent = intent(context, PROMPT, prompt)

        /** To play this phone's sound on [device]; not offered before Android 10. */
        fun share(context: Context, device: String): Intent = intent(context, SHARE, device)
    }
}
