package com.ghostdesk.android.screen

import android.content.Context
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyServices

/* What [com.ghostdesk.android.nearby.NearbyHub] needs of the service `screen`. */

internal fun createScreenService(
    context: Context, services: NearbyServices, paired: (String) -> Boolean, friend: (String) -> NearbyFriend?,
    find: (String) -> NearbyDevice?, looked: (String, String) -> Unit
): ScreenService = ScreenService(
    AccessibilityScreen(context), paired, friend, find,
    { device, tag, ticket, result -> services.open(device, SCREEN_SERVICE, tag = tag, ticket = ticket, onResult = result) }, looked
).also { services.register(it) }
