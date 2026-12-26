package com.ghostdesk.android.nearby

import android.content.Context
import android.os.Build
import android.provider.Settings
import com.ghostdesk.android.av.AV_SERVICE
import com.ghostdesk.android.cast.CAST_SERVICE
import com.ghostdesk.android.folders.FOLDER_SERVICE
import com.ghostdesk.android.screen.SCREEN_SERVICE
import java.net.Socket

/* What [NearbyHub] needs of the service `link`. */

internal fun createLinkService(
    context: Context, services: () -> NearbyServices, identity: () -> NearbyIdentity, port: () -> Int,
    find: (String) -> NearbyDevice?, transfers: () -> List<NearbyTransfer>, accesses: () -> List<NearbyAccess>,
    changed: () -> Unit
) = LinkService(
    AndroidLinkRadio(context),
    open = { id, args, ticket, failed ->
        val device = find(id)
        if (device == null) "That device is no longer nearby."
        else services().open(device, LINK_SERVICE, args, ticket = ticket) { channel, why -> if (channel == null) failed(why) }
    },
    port = port,
    reach = { address, theirs, id ->
        var socket: Socket? = null
        runCatching {
            val link = nearbyConnect(address, theirs, id, identity(), newSocket = DirectNetwork::socket) { socket = it }
            val own = socket?.localAddress
            link.abort()
            own
        }.getOrNull()
    },
    busy = { id ->
        DirectNetwork.holds.get() > 0 || transfers().any { it.running && it.peerId == id } ||
            accesses().any { !it.finished && it.device.id == id } ||
            services().usesFast(id, setOf(FOLDER_SERVICE, AV_SERVICE, CAST_SERVICE, SCREEN_SERVICE))
    },
    changed = changed
)

/** What the owner called this phone, or else its model. */
internal fun phoneName(context: Context): String =
    nearbyName(Settings.Global.getString(context.contentResolver, Settings.Global.DEVICE_NAME) ?: Build.MODEL.orEmpty())

/** [entry] with a direct route when its device is only there over Bluetooth and one can be made; blocks. */
internal fun LinkService.forScreen(entry: NearbyAccess, current: (String) -> NearbyDevice?): NearbyAccess =
    if (entry.device.bluetoothOnly && ensureFast(entry.device.id)) current(entry.device.id)?.let { entry.copy(device = it) } ?: entry
    else entry

/** [base] with the direct route of [direct], if that is the same device. */
internal fun withDirect(base: NearbyDevice?, direct: NearbyDevice?, id: String): NearbyDevice? {
    val extra = direct?.takeIf { it.id == id } ?: return base
    val routes = (extra.routes + base?.routes.orEmpty()).distinct().sortedBy { it.kind.ordinal }
    return (base ?: extra).copy(routes = routes)
}

/** Only reachable over Bluetooth. */
internal val NearbyDevice.bluetoothOnly: Boolean get() = routes.isNotEmpty() && routes.all { it.bluetooth }
