use std::collections::HashMap;
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use tokio::net::UdpSocket;

use crate::config::Config;
use crate::logbuf::LogBuffer;
use crate::metrics::Metrics;
use crate::stun_wire::{
    encode_channel_data, StunBuilder, StunMessage, ATTR_DATA, ATTR_LIFETIME,
    ATTR_REQUESTED_TRANSPORT, ATTR_USERNAME, ATTR_XOR_MAPPED_ADDRESS, ATTR_XOR_PEER_ADDRESS,
    ATTR_XOR_RELAYED_ADDRESS, MSG_ALLOCATE_ERROR, MSG_ALLOCATE_RESPONSE, MSG_CHANNEL_BIND_ERROR,
    MSG_CHANNEL_BIND_RESPONSE, MSG_CREATE_PERMISSION_ERROR, MSG_CREATE_PERMISSION_RESPONSE,
    MSG_DATA_INDICATION, MSG_REFRESH_ERROR, MSG_REFRESH_RESPONSE, TRANSPORT_UDP,
};
use crate::turn::{
    mono_ms, next_alloc_id, AllocMap, Allocation, CHANNEL_TTL, MAX_UDP_PACKET, PERMISSION_TTL,
};
use crate::turn_auth::{check_auth, send_signed_err, verify_or_challenge};

pub async fn handle_channel_data(
    allocs: &AllocMap,
    metrics: &Metrics,
    client_addr: SocketAddr,
    channel: u16,
    data: &[u8],
) {
    let target = {
        let map = allocs.read().await;
        let Some(alloc) = map.get(&client_addr) else {
            return;
        };
        let Some((peer, exp)) = alloc.channels.get(&channel) else {
            return;
        };
        if *exp <= Instant::now() {
            return;
        }
        (Arc::clone(&alloc.relay_socket), *peer)
    };
    if target.0.send_to(data, target.1).await.is_ok() {
        metrics.record_relay_in(data.len() as u64);
        record_alloc_in(allocs, client_addr, target.1, data.len() as u64).await;
    } else {
        metrics.inc_error();
    }
}

#[allow(clippy::too_many_arguments)]
pub async fn handle_allocate(
    socket: &Arc<UdpSocket>,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    logs: &Arc<LogBuffer>,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() {
        let resp = StunBuilder::new(MSG_ALLOCATE_ERROR, msg.txn_id)
            .attr_error(403, "TURN disabled (no TURN_SECRET configured)")
            .build(None, false);
        let _ = socket.send_to(&resp, client_addr).await;
        return;
    }
    let Some(key) = check_auth(
        socket,
        metrics,
        logs,
        nonce_key,
        client_addr,
        &msg,
        MSG_ALLOCATE_ERROR,
        &secrets,
        &config.turn_realm,
    )
    .await
    else {
        return;
    };

    if let Some(proto) = msg.attr_u32(ATTR_REQUESTED_TRANSPORT) {
        if (proto >> 24) as u8 != TRANSPORT_UDP {
            send_signed_err(
                socket,
                client_addr,
                msg.txn_id,
                MSG_ALLOCATE_ERROR,
                442,
                "Unsupported Transport Protocol",
                &key,
            )
            .await;
            return;
        }
    }

    let lifetime = msg
        .attr_u32(ATTR_LIFETIME)
        .map(u64::from)
        .unwrap_or(config.turn_alloc_ttl_secs)
        .clamp(60, config.turn_alloc_ttl_secs);

    let mut map = allocs.write().await;
    if let Some(existing) = map.get(&client_addr) {
        send_alloc_ok(socket, client_addr, msg.txn_id, existing.relayed_addr, lifetime, &key).await;
        return;
    }
    if map.len() >= config.turn_max_allocations {
        send_signed_err(
            socket,
            client_addr,
            msg.txn_id,
            MSG_ALLOCATE_ERROR,
            486,
            "Allocation Quota Reached",
            &key,
        )
        .await;
        return;
    }

    let range = config.port_range();
    let relay_socket = match range.bind_tokio() {
        Ok(s) => Arc::new(s),
        Err(e) => {
            metrics.inc_error();
            logs.error("turn", format!("relay bind failed: {e}"));
            let (code, reason) = if range.bounds().is_some() {
                (508, "Insufficient Capacity")
            } else {
                (500, "Server Error")
            };
            send_signed_err(
                socket,
                client_addr,
                msg.txn_id,
                MSG_ALLOCATE_ERROR,
                code,
                reason,
                &key,
            )
            .await;
            return;
        }
    };
    let relay_port = relay_socket.local_addr().map(|a| a.port()).unwrap_or(0);
    let public_ip = config
        .node_public_ip
        .or_else(|| socket.local_addr().ok().map(|a| a.ip()))
        .unwrap_or(IpAddr::V4(Ipv4Addr::UNSPECIFIED));
    let relayed_addr = SocketAddr::new(public_ip, relay_port);

    let task = spawn_peer_forwarder(
        Arc::clone(&relay_socket),
        Arc::clone(socket),
        Arc::clone(allocs),
        Arc::clone(metrics),
        client_addr,
    );

    let now = Instant::now();
    map.insert(
        client_addr,
        Allocation {
            id: next_alloc_id(),
            user: parse_turn_user_label(&msg),
            relay_socket,
            relayed_addr,
            last_peer: Mutex::new(None),
            bytes_in: AtomicU64::new(0),
            bytes_out: AtomicU64::new(0),
            last_used: AtomicU64::new(mono_ms()),
            created: now,
            key,
            expires_at: now + Duration::from_secs(lifetime),
            permissions: HashMap::new(),
            channels: HashMap::new(),
            peer_to_channel: HashMap::new(),
            task,
        },
    );
    metrics.alloc_added();
    logs.info(
        "turn",
        format!("allocation created for {client_addr} -> {relayed_addr}"),
    );
    send_alloc_ok(socket, client_addr, msg.txn_id, relayed_addr, lifetime, &key).await;
}

fn spawn_peer_forwarder(
    relay_socket: Arc<UdpSocket>,
    main_socket: Arc<UdpSocket>,
    allocs: AllocMap,
    metrics: Arc<Metrics>,
    client_addr: SocketAddr,
) -> tokio::task::JoinHandle<()> {
    tokio::spawn(async move {
        let mut peer_buf = vec![0u8; MAX_UDP_PACKET];
        loop {
            let Ok((len, peer_addr)) = relay_socket.recv_from(&mut peer_buf).await else {
                break;
            };
            let payload = &peer_buf[..len];
            let channel_opt = {
                let map = allocs.read().await;
                let Some(alloc) = map.get(&client_addr) else {
                    break;
                };
                let now = Instant::now();
                let ok = alloc
                    .permissions
                    .get(&peer_addr.ip())
                    .is_some_and(|exp| *exp > now);
                if !ok {
                    continue;
                }
                alloc.peer_to_channel.get(&peer_addr).copied()
            };
            // Blind packet forwarding: zero payload inspection.
            let out = match channel_opt {
                Some(ch) => encode_channel_data(ch, payload),
                None => StunBuilder::new(MSG_DATA_INDICATION, [0u8; 12])
                    .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer_addr)
                    .attr_bytes(ATTR_DATA, payload)
                    .build(None, false),
            };
            if main_socket.send_to(&out, client_addr).await.is_ok() {
                metrics.record_relay_out(len as u64);
                record_alloc_out(&allocs, client_addr, peer_addr, len as u64).await;
            } else {
                metrics.inc_error();
            }
        }
    })
}

pub async fn handle_refresh(
    socket: &Arc<UdpSocket>,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() {
        return;
    }
    let Some(key) =
        verify_or_challenge(socket, metrics, nonce_key, client_addr, &msg, MSG_REFRESH_ERROR, &secrets, &config.turn_realm).await
    else {
        return;
    };
    let req_life = msg
        .attr_u32(ATTR_LIFETIME)
        .map(u64::from)
        .unwrap_or(config.turn_alloc_ttl_secs);
    let mut map = allocs.write().await;
    if req_life == 0 {
        if let Some(a) = map.remove(&client_addr) {
            a.task.abort();
            metrics.alloc_removed();
        }
        let resp = StunBuilder::new(MSG_REFRESH_RESPONSE, msg.txn_id)
            .attr_u32(ATTR_LIFETIME, 0)
            .build(Some(&key), false);
        let _ = socket.send_to(&resp, client_addr).await;
        return;
    }
    let granted = req_life.clamp(60, config.turn_alloc_ttl_secs);
    if let Some(a) = map.get_mut(&client_addr) {
        a.expires_at = Instant::now() + Duration::from_secs(granted);
        let resp = StunBuilder::new(MSG_REFRESH_RESPONSE, msg.txn_id)
            .attr_u32(ATTR_LIFETIME, granted as u32)
            .build(Some(&key), false);
        let _ = socket.send_to(&resp, client_addr).await;
    } else {
        send_signed_err(socket, client_addr, msg.txn_id, MSG_REFRESH_ERROR, 437, "Allocation Mismatch", &key).await;
    }
}

pub async fn handle_create_permission(
    socket: &Arc<UdpSocket>,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() {
        return;
    }
    let Some(key) = verify_or_challenge(
        socket, metrics, nonce_key, client_addr, &msg, MSG_CREATE_PERMISSION_ERROR, &secrets, &config.turn_realm,
    ).await else {
        return;
    };
    let Some(peer) = msg.attr_xor_addr(ATTR_XOR_PEER_ADDRESS) else {
        send_signed_err(socket, client_addr, msg.txn_id, MSG_CREATE_PERMISSION_ERROR, 400, "Missing XOR-PEER-ADDRESS", &key).await;
        return;
    };
    if !is_peer_ip_allowed(peer.ip(), config.allow_loopback_peers) {
        send_signed_err(socket, client_addr, msg.txn_id, MSG_CREATE_PERMISSION_ERROR, 403, "Forbidden Peer Address", &key).await;
        return;
    }
    let mut map = allocs.write().await;
    if let Some(a) = map.get_mut(&client_addr) {
        a.permissions.insert(peer.ip(), Instant::now() + PERMISSION_TTL);
        let resp = StunBuilder::new(MSG_CREATE_PERMISSION_RESPONSE, msg.txn_id).build(Some(&a.key), false);
        let _ = socket.send_to(&resp, client_addr).await;
    }
}

pub async fn handle_channel_bind(
    socket: &Arc<UdpSocket>,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() {
        return;
    }
    let Some(key) = verify_or_challenge(
        socket, metrics, nonce_key, client_addr, &msg, MSG_CHANNEL_BIND_ERROR, &secrets, &config.turn_realm,
    ).await else {
        return;
    };
    let (Some(ch), Some(peer)) = (msg.attr_channel(), msg.attr_xor_addr(ATTR_XOR_PEER_ADDRESS)) else {
        send_signed_err(socket, client_addr, msg.txn_id, MSG_CHANNEL_BIND_ERROR, 400, "Bad ChannelBind Request", &key).await;
        return;
    };
    if !is_peer_ip_allowed(peer.ip(), config.allow_loopback_peers) {
        send_signed_err(socket, client_addr, msg.txn_id, MSG_CHANNEL_BIND_ERROR, 403, "Forbidden Peer Address", &key).await;
        return;
    }
    let mut map = allocs.write().await;
    if let Some(a) = map.get_mut(&client_addr) {
        let now = Instant::now();
        a.permissions.insert(peer.ip(), now + PERMISSION_TTL);
        a.channels.insert(ch, (peer, now + CHANNEL_TTL));
        a.peer_to_channel.insert(peer, ch);
        let resp = StunBuilder::new(MSG_CHANNEL_BIND_RESPONSE, msg.txn_id).build(Some(&a.key), false);
        let _ = socket.send_to(&resp, client_addr).await;
    }
}

pub async fn handle_send_indication(
    allocs: &AllocMap,
    metrics: &Metrics,
    client_addr: SocketAddr,
    msg: StunMessage,
) {
    let (Some(peer), Some(data_attr)) = (msg.attr_xor_addr(ATTR_XOR_PEER_ADDRESS), msg.attr(ATTR_DATA)) else {
        return;
    };
    let relay_socket = {
        let map = allocs.read().await;
        let Some(a) = map.get(&client_addr) else {
            return;
        };
        if a.permissions
            .get(&peer.ip())
            .is_none_or(|exp| *exp <= Instant::now())
        {
            return;
        }
        Arc::clone(&a.relay_socket)
    };
    if relay_socket.send_to(&data_attr.value, peer).await.is_ok() {
        metrics.record_relay_in(data_attr.value.len() as u64);
        record_alloc_in(allocs, client_addr, peer, data_attr.value.len() as u64).await;
    } else {
        metrics.inc_error();
    }
}

async fn record_alloc_in(allocs: &AllocMap, client_addr: SocketAddr, peer: SocketAddr, bytes: u64) {
    let map = allocs.read().await;
    if let Some(a) = map.get(&client_addr) {
        a.bytes_in.fetch_add(bytes, Ordering::Relaxed);
        a.last_used.store(mono_ms(), Ordering::Relaxed);
        if let Ok(mut p) = a.last_peer.lock() {
            *p = Some(peer);
        }
    }
}

async fn record_alloc_out(allocs: &AllocMap, client_addr: SocketAddr, peer: SocketAddr, bytes: u64) {
    let map = allocs.read().await;
    if let Some(a) = map.get(&client_addr) {
        a.bytes_out.fetch_add(bytes, Ordering::Relaxed);
        a.last_used.store(mono_ms(), Ordering::Relaxed);
        if let Ok(mut p) = a.last_peer.lock() {
            *p = Some(peer);
        }
    }
}

fn parse_turn_user_label(msg: &StunMessage) -> String {
    let Some(username) = msg.attr_str(ATTR_USERNAME) else {
        return String::new();
    };
    let Some((_, label)) = username.split_once(':') else {
        return String::new();
    };
    if label.len() <= 16
        && label
            .bytes()
            .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
    {
        label.to_string()
    } else {
        String::new()
    }
}

async fn send_alloc_ok(
    socket: &UdpSocket,
    client_addr: SocketAddr,
    txn_id: [u8; 12],
    relayed_addr: SocketAddr,
    lifetime: u64,
    key: &[u8; 16],
) {
    let resp = StunBuilder::new(MSG_ALLOCATE_RESPONSE, txn_id)
        .attr_xor_addr(ATTR_XOR_RELAYED_ADDRESS, relayed_addr)
        .attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS, client_addr)
        .attr_u32(ATTR_LIFETIME, lifetime as u32)
        .build(Some(key), false);
    let _ = socket.send_to(&resp, client_addr).await;
}

fn is_peer_ip_allowed(ip: IpAddr, allow_loopback: bool) -> bool {
    if ip.is_unspecified() || ip.is_multicast() {
        return false;
    }
    if ip.is_loopback() {
        return allow_loopback;
    }
    match ip {
        IpAddr::V4(v4) => !v4.is_link_local(),
        IpAddr::V6(v6) => (v6.segments()[0] & 0xffc0) != 0xfe80,
    }
}
