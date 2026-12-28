package com.ghostdesk.android.nearby

import java.net.InetAddress

/**
 * Asks a device on Tailscale who it is. While hidden ([open] null), this phone does not say who asks, not even by its
 * key; with paired devices only, just to those.
 */
internal fun askWho(
    host: String, port: Int, own: InetAddress, open: Int?, name: () -> String, user: () -> String,
    identity: NearbyIdentity, everyone: Boolean, trusts: (String) -> Boolean,
    ips: () -> List<String> = { emptyList() }, peers: (String) -> List<NearbyPeerHint> = { emptyList() },
    onAnswer: (peerId: String, hello: NearbyHello, peer: InetAddress, port: Int) -> Unit = { _, _, _, _ -> }
): NearbyDevice {
    val makeHello: (String) -> NearbyHello = { peerId ->
        if (open == null) NearbyHello() else NearbyHello(name(), "phone", open, user(), ips(), peers(peerId))
    }
    val allowed = { peer: InetAddress, local: InetAddress -> isOverTailnet(peer, local, own) }
    if (everyone) {
        return askHello(host, port, identity, makeHello(""), onAnswer = { id, ans, addr -> onAnswer(id, ans, addr, port) }, allowed = allowed)
    }
    return askHelloIfPaired(host, port, identity, makeHello, trusts, onAnswer = { id, ans, addr -> onAnswer(id, ans, addr, port) }, allowed = allowed)
}

internal fun askWhoLan(
    host: String, port: Int, subnets: List<NearbySubnet>, open: Int?, name: () -> String, user: () -> String,
    identity: NearbyIdentity, everyone: Boolean, trusts: (String) -> Boolean,
    ips: () -> List<String> = { emptyList() }, peers: (String) -> List<NearbyPeerHint> = { emptyList() },
    /** Networks behind the router: our address there is the router's, so naming a port would list us wrongly. */
    outer: List<NearbySubnet> = emptyList(),
    onAnswer: (peerId: String, hello: NearbyHello, peer: InetAddress, port: Int) -> Unit = { _, _, _, _ -> }
): NearbyDevice {
    val behind = outer.isNotEmpty() && isNearbyAddress(InetAddress.getByName(host), outer) &&
        !InetAddress.getByName(host).isLoopbackAddress
    val makeHello: (String) -> NearbyHello = { peerId ->
        if (open == null || behind) NearbyHello() else NearbyHello(name(), "phone", open, user(), ips(), peers(peerId))
    }
    val allowed = { peer: InetAddress, _: InetAddress -> !peer.isLoopbackAddress && isNearbyAddress(peer, subnets) }
    val asSelf = behind && open != null
    val dev = if (everyone) {
        askHello(host, port, identity, makeHello(""), onAnswer = { id, ans, addr -> onAnswer(id, ans, addr, port) }, allowed = allowed, asSelf = asSelf)
    } else {
        askHelloIfPaired(host, port, identity, makeHello, trusts, onAnswer = { id, ans, addr -> onAnswer(id, ans, addr, port) }, allowed = allowed, asSelf = asSelf)
    }
    return dev.copy(routes = dev.routes.map { it.copy(kind = NearbyRouteKind.LAN, host = "", outer = behind) })
}
