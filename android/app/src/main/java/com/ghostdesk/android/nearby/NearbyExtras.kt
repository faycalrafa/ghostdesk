package com.ghostdesk.android.nearby

import android.content.Context
import com.ghostdesk.android.chat.forCall
import com.ghostdesk.android.chat.forWalkie
import com.ghostdesk.android.clip.AndroidClipBoard
import com.ghostdesk.android.clip.ClipService
import com.ghostdesk.android.face.FacePeople
import com.ghostdesk.android.face.FaceService
import com.ghostdesk.android.face.faceShown
import com.ghostdesk.android.link.BrowserLinkHub
import java.io.File

/** The services that [NearbyHub] only has to hold: made and registered here. */
internal class NearbyExtras(
    context: Context, services: NearbyServices, paired: (String) -> Boolean, onScreen: () -> Boolean
) {
    val clip = ClipService(services, AndroidClipBoard(context, onScreen), paired).also { services.register(it) }

    val face = FaceService(
        File(context.noBackupFilesDir, "faces"), services, people(paired),
        // Nothing is looked for while nearby is off.
        { if (onScreen() || NearbyHub.visible.value) NearbyHub.devices.value else emptyList() }
    ).also {
        services.register(it)
        faceShown.value = it
    }

    /** The control link of a browser (R15); made when it is first looked at. */
    val link by lazy { BrowserLinkHub(context) }

    /** Asked later, when [NearbyHub] has everything. */
    private fun people(isPaired: (String) -> Boolean) = object : FacePeople {
        override fun card() = NearbyHub.person?.card?.value
        override fun sign(data: ByteArray) = NearbyHub.person?.sign(data)
        override fun paired(device: String) = isPaired(device)
        override fun friend(device: String) =
            NearbyHub.friends.value.find { it.id == device || it.card?.names(device) == true }?.person
        override fun friends() = NearbyHub.friends.value.mapNotNullTo(HashSet()) { it.person.ifEmpty { null } }
        override fun contact(device: String): Pair<String, Boolean>? {
            val id = NearbyHub.chat.forWalkie().talkOf(device)?.first ?: return null
            return id to (NearbyHub.chat.forCall().contact(id)?.blocked == true)
        }
        override fun knows(device: String) = NearbyHub.chat.forWalkie().knows(device)
    }
}
