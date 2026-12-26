package com.ghostdesk.android.nearby

import android.content.Context
import com.ghostdesk.android.data.MachineRepository
import java.net.InetAddress
import java.util.concurrent.ScheduledExecutorService

/* What [NearbyHub] needs to look for devices on Tailscale. */

internal fun createTailnet(
    context: Context, worker: ScheduledExecutorService, identity: () -> NearbyIdentity,
    /** The port others can ask this phone on; null while hidden. */
    open: () -> Int?, name: () -> String, user: () -> String, everyone: () -> Boolean, trusts: (String) -> Boolean,
    extraHosts: () -> List<String> = { emptyList() },
    ips: () -> List<String> = { emptyList() },
    peers: (String) -> List<NearbyPeerHint> = { emptyList() },
    onAnswer: (peerId: String, hello: NearbyHello, peer: InetAddress, port: Int) -> Unit = { _, _, _, _ -> },
    found: (List<NearbyDevice>) -> Unit
) = NearbyTailnet(
    worker, { ownTailnetAddress(context) },
    { (savedTailnetHosts(MachineRepository.shared(context)) + extraHosts()).distinct() },
    { host, port, own -> askWho(host, port, own, open(), name, user, identity(), everyone(), trusts, ips, peers, onAnswer) },
    onDevices = found
)
