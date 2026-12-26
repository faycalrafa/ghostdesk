package com.ghostdesk.android.cast

import android.content.Context
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServices

/* What [com.ghostdesk.android.nearby.NearbyHub] needs of the service `cast`. */

internal fun createCastService(
    context: Context, services: NearbyServices, paired: (String) -> NearbyPaired?, friend: (String) -> NearbyFriend?,
    changed: () -> Unit
): CastService {
    val cast = CastService(
        context,
        { device, args, tag, failed -> services.open(device, CAST_SERVICE, args, tag, onResult = failed) },
        { paired(it) != null }, { friend(it) != null }, changed
    )
    services.register(cast)
    return cast
}
