package com.ghostdesk.android.cast

import android.content.Context
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServices
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch

/* What [com.ghostdesk.android.nearby.NearbyHub] needs of the service `cast`. */

internal fun createCastService(
    context: Context, services: NearbyServices, paired: (String) -> NearbyPaired?, friend: (String) -> NearbyFriend?,
    /** Whether the app is in front. */
    onScreen: () -> Boolean, changed: () -> Unit
): CastService {
    lateinit var cast: CastService
    cast = CastService(
        context,
        { device, args, tag, failed -> services.open(device, CAST_SERVICE, args, tag, onResult = failed) },
        { paired(it) != null }, { friend(it) != null }
    ) {
        if (cast.state.value.active) CastForegroundService.start(context)
        changed()
    }
    services.register(cast)
    val arrival = CastArrival(context, onScreen)
    CoroutineScope(SupervisorJob() + Dispatchers.Default).launch { cast.shown.collect(arrival::update) }
    return cast
}
