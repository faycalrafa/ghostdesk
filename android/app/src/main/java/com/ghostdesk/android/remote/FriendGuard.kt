package com.ghostdesk.android.remote

/* A friend must not work GhostDesk's own screens: it could answer the owner's prompts and give itself rights.
 * No controller, the owner's own devices included, may answer for the microphone or camera. */

/** One window on the screen. [tall] and [namesUs] matter only for Android's own surfaces. */
data class SeenWindow(
    val pkg: String?, val active: Boolean = false, val overlay: Boolean = false, val tall: Boolean = true,
    val namesUs: Boolean = false
)

/** Android's own places that can change what this app may do, or answer its notifications. */
fun isSystemSurface(pkg: String): Boolean = pkg == "com.android.systemui" || pkg.endsWith(".settings") ||
    listOf("permissioncontroller", "packageinstaller", "accessibility").any { it in pkg }

/**
 * True while a friend's taps and typing could reach [own]: one of its windows or dialogs is there, or a system
 * window that names it (settings for it, its notifications). Nothing to see counts as true.
 */
fun guardsGhostDesk(windows: List<SeenWindow>, own: String): Boolean = windows.isEmpty() || windows.any {
    when {
        it.overlay -> false // the pointer
        it.pkg == null -> it.active
        else -> it.pkg == own || it.tall && it.namesUs && isSystemSurface(it.pkg)
    }
}

/** What a friend may still do while [guardsGhostDesk]: move the pointer, leave, and the sound and media keys. */
fun friendMayAlways(event: RemoteEvent): Boolean = when (event) {
    is RemoteEvent.Action -> event.code == RemoteAction.BACK.code || event.code == RemoteAction.HOME.code ||
        event.code in RemoteAction.VOLUME_UP.code..RemoteAction.REWIND.code
    is RemoteEvent.Key -> event.domCode == "Escape"
    is RemoteEvent.Move, RemoteEvent.Pad, RemoteEvent.Ignored -> true
    is RemoteEvent.Button, is RemoteEvent.Scroll, is RemoteEvent.Text, is RemoteEvent.Point -> false
}

/**
 * Whether a controller may do [event]. While this phone asks about its microphone or camera ([consent]), only a touch
 * on the phone answers: the question, its notification and Android's own dialog. [guarded] is asked about friends only.
 */
fun remoteMayDo(event: RemoteEvent, own: Boolean, consent: Boolean, guarded: () -> Boolean): Boolean =
    friendMayAlways(event) || !consent && (own || !guarded())
