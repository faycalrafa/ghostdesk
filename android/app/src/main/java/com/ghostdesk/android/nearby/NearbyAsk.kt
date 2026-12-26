package com.ghostdesk.android.nearby

import java.net.InetAddress

/**
 * Asks a device on Tailscale who it is. While hidden ([open] null), this phone does not say who asks, not even by its
 * key; with paired devices only, just to those.
 */
internal fun askWho(
    host: String, port: Int, own: InetAddress, open: Int?, name: () -> String, user: () -> String,
    identity: NearbyIdentity, everyone: Boolean, trusts: (String) -> Boolean
): NearbyDevice {
    val hello = if (open == null) NearbyHello() else NearbyHello(name(), "phone", open, user())
    val allowed = { peer: InetAddress, local: InetAddress -> isOverTailnet(peer, local, own) }
    if (everyone) return askHello(host, port, identity, hello, allowed = allowed)
    return askHelloIfPaired(host, port, identity, hello, trusts, allowed)
}
