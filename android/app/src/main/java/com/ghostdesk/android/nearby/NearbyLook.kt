package com.ghostdesk.android.nearby

import android.content.Context
import com.ghostdesk.android.data.MachineRepository
import java.util.concurrent.ScheduledExecutorService

/* What [NearbyHub] needs to look for devices on Tailscale. */

internal fun createTailnet(
    context: Context, worker: ScheduledExecutorService, identity: () -> NearbyIdentity,
    /** The port others can ask this phone on; null while hidden. */
    open: () -> Int?, name: () -> String, user: () -> String, everyone: () -> Boolean, trusts: (String) -> Boolean,
    found: (List<NearbyDevice>) -> Unit
) = NearbyTailnet(
    worker, { ownTailnetAddress(context) }, { savedTailnetHosts(MachineRepository.shared(context)) },
    { host, port, own -> askWho(host, port, own, open(), name, user, identity(), everyone(), trusts) }, onDevices = found
)
