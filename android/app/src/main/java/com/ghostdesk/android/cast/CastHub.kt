package com.ghostdesk.android.cast

import android.content.Context
import com.ghostdesk.android.folders.DocumentsTree
import com.ghostdesk.android.folders.FileTree
import com.ghostdesk.android.folders.FolderHost
import com.ghostdesk.android.folders.ShareStore
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyStorage
import java.io.File
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch

/* What [com.ghostdesk.android.nearby.NearbyHub] needs of the service `cast`, and of `folder`, which casts too. */

/** [cast] is asked for when used: it is made after this. */
internal fun createFolderHost(
    context: Context, services: NearbyServices, known: (String) -> Boolean, upgrade: (String) -> NearbyDevice?,
    cast: () -> CastService
): FolderHost = FolderHost(
    services, ShareStore(File(context.noBackupFilesDir, "folders")), { if (it.startsWith("/")) FileTree(it) else DocumentsTree(context, it) }, known,
    NearbyStorage(context), release = { if (!it.startsWith("/")) DocumentsTree.release(context, it) }, upgrade = upgrade,
    play = { peer, stream, size, name -> cast().playShared(peer, stream, size, name) },
    endShared = { cast().endShared() }, expect = { cast().expect(it) }
)

internal fun createCastService(
    context: Context, services: NearbyServices, paired: (String) -> NearbyPaired?, friend: (String) -> NearbyFriend?,
    /** Whether the app is in front. */
    onScreen: () -> Boolean, device: (String) -> NearbyDevice?, changed: () -> Unit
): CastService {
    lateinit var cast: CastService
    cast = CastService(
        context,
        { device, args, tag, failed -> services.open(device, CAST_SERVICE, args, tag, onResult = failed) },
        { paired(it) != null }, { friend(it) != null },
        changed = {
            if (cast.state.value.active) CastForegroundService.start(context)
            changed()
        },
        device = device
    )
    services.register(cast)
    val arrival = CastArrival(context, onScreen)
    CoroutineScope(SupervisorJob() + Dispatchers.Default).launch { cast.shown.collect(arrival::update) }
    return cast
}
