use std::collections::HashMap;
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::sync::atomic::AtomicU64;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use tokio::net::UdpSocket;

use crate::client::{ClientId, Reply};
use crate::config::Config;
use crate::limits::{mark_from_username, Dir, Limits, MarkState, TakeResult, NOT_LET_IN};
use crate::logbuf::LogBuffer;
use crate::metrics::Metrics;
use crate::peer_rules::{canonical_ip, PeerRules, Verdict};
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
use crate::turn_count::{
    check_alloc_owner, parse_turn_user_label, record_alloc_in, record_alloc_out,
};

#[allow(clippy::too_many_arguments)]
pub async fn handle_channel_data(
    allocs: &AllocMap,
    metrics: &Metrics,
    rules: &PeerRules,
    limits: Option<&Limits>,
    client_id: ClientId,
    channel: u16,
    data: &[u8],
) {
    let target = {
        let map = allocs.read().await;
        let Some(alloc) = map.by_client.get(&client_id) else { return };
        let Some((peer, exp)) = alloc.channels.get(&channel) else { return };
        if *exp <= Instant::now() { return; }
        (Arc::clone(&alloc.relay_socket), alloc.relayed_addr, *peer, alloc.mark_state.clone())
    };
    forward_payload(allocs, metrics, rules, limits, target.3.as_deref(), client_id, target.1, target.0, target.2, data).await;
}

#[allow(clippy::too_many_arguments)]
pub async fn handle_allocate(
    reply: &Reply,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    logs: &Arc<LogBuffer>,
    limits: Option<&Arc<Limits>>,
    local_ip: Option<IpAddr>,
    nonce_key: &[u8; 32],
    client_id: ClientId,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() {
        let resp = StunBuilder::new(MSG_ALLOCATE_ERROR, msg.txn_id)
            .attr_error(403, "TURN disabled (no TURN_SECRET configured)")
            .build(None, false);
        let _ = reply.send(&resp).await;
        return;
    }
    let Some(key) = check_auth(
        reply, metrics, logs, nonce_key, &msg,
        MSG_ALLOCATE_ERROR, &secrets, &config.turn_realm,
    ).await else { return };

    if let Some(proto) = msg.attr_u32(ATTR_REQUESTED_TRANSPORT) {
        if (proto >> 24) as u8 != TRANSPORT_UDP {
            send_signed_err(reply, msg.txn_id, MSG_ALLOCATE_ERROR, 442, "Unsupported Transport Protocol", &key).await;
            return;
        }
    }

    let lifetime = msg.attr_u32(ATTR_LIFETIME).map(u64::from).unwrap_or(config.turn_alloc_ttl_secs).clamp(60, config.turn_alloc_ttl_secs);

    let mut map = allocs.write().await;
    if let Some(existing) = map.by_client.get(&client_id) {
        let relayed = existing.relayed_addr;
        drop(map);
        send_alloc_ok(reply, msg.txn_id, relayed, lifetime, &key).await;
        return;
    }
    if map.by_client.len() >= config.turn_max_allocations {
        drop(map);
        metrics.inc_refused();
        send_signed_err(reply, msg.txn_id, MSG_ALLOCATE_ERROR, 486, "Allocation Quota Reached", &key).await;
        return;
    }

    let mark = mark_from_username(msg.attr_str(ATTR_USERNAME).unwrap_or_default());
    let permit = match limits {
        Some(lim) => match lim.try_acquire_alloc(&mark) {
            Ok(p) => Some(p),
            Err(reason) => {
                drop(map);
                metrics.inc_refused();
                let code = if reason == NOT_LET_IN { 403 } else { 486 };
                send_signed_err(reply, msg.txn_id, MSG_ALLOCATE_ERROR, code, reason, &key).await;
                return;
            }
        },
        None => None,
    };
    let mark_state = permit.as_ref().map(|p| p.mark_state());

    let range = config.port_range();
    let relay_socket = match range.bind_tokio() {
        Ok(s) => Arc::new(s),
        Err(e) => {
            drop(map);
            metrics.inc_error();
            logs.error("turn", format!("relay bind failed: {:?}", e.kind()));
            let (code, reason) = if range.bounds().is_some() { (508, "Insufficient Capacity") } else { (500, "Server Error") };
            send_signed_err(reply, msg.txn_id, MSG_ALLOCATE_ERROR, code, reason, &key).await;
            return;
        }
    };
    let relay_port = relay_socket.local_addr().map(|a| a.port()).unwrap_or(0);
    let public_ip = config.node_public_ip.or(local_ip).unwrap_or(IpAddr::V4(Ipv4Addr::UNSPECIFIED));
    let relayed_addr = SocketAddr::new(public_ip, relay_port);

    let task = spawn_peer_forwarder(
        Arc::clone(&relay_socket),
        reply.clone(),
        Arc::clone(allocs),
        Arc::clone(metrics),
        limits.cloned(),
        mark_state.clone(),
        client_id,
    );
    let now = Instant::now();
    map.by_relay_port.insert(relay_port, client_id);
    map.by_client.insert(client_id, Allocation {
        id: next_alloc_id(),
        user: parse_turn_user_label(&msg),
        mark,
        mark_state,
        _permit: permit,
        reply: reply.clone(),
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
    });
    drop(map);
    metrics.alloc_added();
    send_alloc_ok(reply, msg.txn_id, relayed_addr, lifetime, &key).await;
}

fn spawn_peer_forwarder(
    relay_socket: Arc<UdpSocket>,
    reply: Reply,
    allocs: AllocMap,
    metrics: Arc<Metrics>,
    limits: Option<Arc<Limits>>,
    mark_state: Option<Arc<MarkState>>,
    client_id: ClientId,
) -> tokio::task::JoinHandle<()> {
    tokio::spawn(async move {
        let mut peer_buf = vec![0u8; MAX_UDP_PACKET];
        loop {
            let Ok((len, peer_addr)) = relay_socket.recv_from(&mut peer_buf).await else { break };
            let payload = &peer_buf[..len];
            let channel_opt = {
                let map = allocs.read().await;
                let Some(alloc) = map.by_client.get(&client_id) else { break };
                let now = Instant::now();
                if alloc.permissions.get(&canonical_ip(peer_addr.ip())).is_none_or(|exp| *exp <= now) {
                    continue;
                }
                alloc.peer_to_channel.get(&peer_addr).copied()
            };
            if let (Some(lim), Some(ms)) = (limits.as_deref(), mark_state.as_deref()) {
                match lim.take_packet(ms, Dir::Down, len as u64) {
                    TakeResult::Ok => {}
                    TakeResult::ShaperDrop | TakeResult::MonthExceeded => continue,
                }
            }
            // Blind packet forwarding: zero payload inspection.
            let out = match channel_opt {
                Some(ch) => encode_channel_data(ch, payload),
                None => StunBuilder::new(MSG_DATA_INDICATION, [0u8; 12])
                    .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer_addr)
                    .attr_bytes(ATTR_DATA, payload)
                    .build(None, false),
            };
            if reply.send(&out).await.is_ok() {
                metrics.record_relay_out(len as u64);
                record_alloc_out(&allocs, client_id, peer_addr, len as u64).await;
            } else {
                metrics.inc_error();
            }
        }
    })
}

pub async fn handle_refresh(
    reply: &Reply,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    nonce_key: &[u8; 32],
    client_id: ClientId,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() { return; }
    let Some(key) = verify_or_challenge(
        reply, metrics, nonce_key, &msg, MSG_REFRESH_ERROR, &secrets, &config.turn_realm,
    ).await else { return };
    let req_life = msg.attr_u32(ATTR_LIFETIME).map(u64::from).unwrap_or(config.turn_alloc_ttl_secs);
    let resp = {
        let mut map = allocs.write().await;
        let Some(a) = map.by_client.get_mut(&client_id) else {
            drop(map);
            send_signed_err(reply, msg.txn_id, MSG_REFRESH_ERROR, 437, "Allocation Mismatch", &key).await;
            return;
        };
        if !check_alloc_owner(a, key, &msg) {
            drop(map);
            metrics.inc_auth_failure();
            send_signed_err(reply, msg.txn_id, MSG_REFRESH_ERROR, 441, "Wrong Credentials", &key).await;
            return;
        }
        if req_life == 0 {
            if let Some(removed) = map.by_client.remove(&client_id) {
                map.by_relay_port.remove(&removed.relayed_addr.port());
                removed.task.abort();
                metrics.alloc_removed();
            }
            StunBuilder::new(MSG_REFRESH_RESPONSE, msg.txn_id).attr_u32(ATTR_LIFETIME, 0).build(Some(&key), false)
        } else {
            let granted = req_life.clamp(60, config.turn_alloc_ttl_secs);
            a.expires_at = Instant::now() + Duration::from_secs(granted);
            StunBuilder::new(MSG_REFRESH_RESPONSE, msg.txn_id).attr_u32(ATTR_LIFETIME, granted as u32).build(Some(&key), false)
        }
    };
    let _ = reply.send(&resp).await;
}

#[allow(clippy::too_many_arguments)]
pub async fn handle_create_permission(
    reply: &Reply,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    rules: &PeerRules,
    nonce_key: &[u8; 32],
    client_id: ClientId,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() { return; }
    let Some(key) = verify_or_challenge(
        reply, metrics, nonce_key, &msg, MSG_CREATE_PERMISSION_ERROR, &secrets, &config.turn_realm,
    ).await else { return };
    let Some(peer) = msg.attr_xor_addr(ATTR_XOR_PEER_ADDRESS) else {
        send_signed_err(reply, msg.txn_id, MSG_CREATE_PERMISSION_ERROR, 400, "Missing XOR-PEER-ADDRESS", &key).await;
        return;
    };
    let perm_ok = rules.allows(SocketAddr::new(peer.ip(), 1024)) != Verdict::No;
    let resp = {
        let mut map = allocs.write().await;
        let Some(a) = map.by_client.get_mut(&client_id) else {
            drop(map);
            if !perm_ok {
                metrics.inc_refused();
                send_signed_err(reply, msg.txn_id, MSG_CREATE_PERMISSION_ERROR, 403, "Forbidden Peer Address", &key).await;
            }
            return;
        };
        if !check_alloc_owner(a, key, &msg) {
            drop(map);
            metrics.inc_auth_failure();
            send_signed_err(reply, msg.txn_id, MSG_CREATE_PERMISSION_ERROR, 441, "Wrong Credentials", &key).await;
            return;
        }
        if !perm_ok {
            drop(map);
            metrics.inc_refused();
            send_signed_err(reply, msg.txn_id, MSG_CREATE_PERMISSION_ERROR, 403, "Forbidden Peer Address", &key).await;
            return;
        }
        a.permissions.insert(canonical_ip(peer.ip()), Instant::now() + PERMISSION_TTL);
        StunBuilder::new(MSG_CREATE_PERMISSION_RESPONSE, msg.txn_id).build(Some(&a.key), false)
    };
    let _ = reply.send(&resp).await;
}

#[allow(clippy::too_many_arguments)]
pub async fn handle_channel_bind(
    reply: &Reply,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    rules: &PeerRules,
    nonce_key: &[u8; 32],
    client_id: ClientId,
    msg: StunMessage,
) {
    let secrets = config.turn_secrets();
    if secrets.is_empty() { return; }
    let Some(key) = verify_or_challenge(
        reply, metrics, nonce_key, &msg, MSG_CHANNEL_BIND_ERROR, &secrets, &config.turn_realm,
    ).await else { return };
    let (Some(ch), Some(peer)) = (msg.attr_channel(), msg.attr_xor_addr(ATTR_XOR_PEER_ADDRESS)) else {
        send_signed_err(reply, msg.txn_id, MSG_CHANNEL_BIND_ERROR, 400, "Bad ChannelBind Request", &key).await;
        return;
    };
    let verdict = rules.allows(peer);
    let resp = {
        let mut map = allocs.write().await;
        let allowed = match verdict {
            Verdict::Out => true,
            Verdict::Inside(port) => map.by_relay_port.contains_key(&port) || rules.allow_private,
            Verdict::No => false,
        };
        let Some(a) = map.by_client.get_mut(&client_id) else {
            drop(map);
            if !allowed {
                metrics.inc_refused();
                send_signed_err(reply, msg.txn_id, MSG_CHANNEL_BIND_ERROR, 403, "Forbidden Peer Address", &key).await;
            }
            return;
        };
        if !check_alloc_owner(a, key, &msg) {
            drop(map);
            metrics.inc_auth_failure();
            send_signed_err(reply, msg.txn_id, MSG_CHANNEL_BIND_ERROR, 441, "Wrong Credentials", &key).await;
            return;
        }
        if !allowed {
            drop(map);
            metrics.inc_refused();
            send_signed_err(reply, msg.txn_id, MSG_CHANNEL_BIND_ERROR, 403, "Forbidden Peer Address", &key).await;
            return;
        }
        let now = Instant::now();
        a.permissions.insert(canonical_ip(peer.ip()), now + PERMISSION_TTL);
        a.channels.insert(ch, (peer, now + CHANNEL_TTL));
        a.peer_to_channel.insert(peer, ch);
        StunBuilder::new(MSG_CHANNEL_BIND_RESPONSE, msg.txn_id).build(Some(&a.key), false)
    };
    let _ = reply.send(&resp).await;
}

pub async fn handle_send_indication(
    allocs: &AllocMap,
    metrics: &Metrics,
    rules: &PeerRules,
    limits: Option<&Limits>,
    client_id: ClientId,
    msg: StunMessage,
) {
    let (Some(peer), Some(data_attr)) = (msg.attr_xor_addr(ATTR_XOR_PEER_ADDRESS), msg.attr(ATTR_DATA)) else { return };
    let sender = {
        let map = allocs.read().await;
        let Some(a) = map.by_client.get(&client_id) else { return };
        if a.permissions.get(&canonical_ip(peer.ip())).is_none_or(|exp| *exp <= Instant::now()) { return; }
        (Arc::clone(&a.relay_socket), a.relayed_addr, a.mark_state.clone())
    };
    forward_payload(allocs, metrics, rules, limits, sender.2.as_deref(), client_id, sender.1, sender.0, peer, &data_attr.value).await;
}

#[allow(clippy::too_many_arguments)]
async fn forward_payload(
    allocs: &AllocMap,
    metrics: &Metrics,
    rules: &PeerRules,
    limits: Option<&Limits>,
    sender_ms: Option<&MarkState>,
    sender_id: ClientId,
    sender_relayed: SocketAddr,
    relay_socket: Arc<UdpSocket>,
    peer: SocketAddr,
    data: &[u8],
) {
    match rules.allows(peer) {
        Verdict::No => metrics.inc_refused(),
        Verdict::Inside(target_port) => {
            match deliver_inside(allocs, metrics, limits, sender_ms, sender_id, sender_relayed, target_port, data, rules.allow_private).await {
                Some(true) => {}
                Some(false) => metrics.inc_refused(),
                None => send_out(&relay_socket, allocs, metrics, limits, sender_ms, sender_id, peer, data).await,
            }
        }
        Verdict::Out => send_out(&relay_socket, allocs, metrics, limits, sender_ms, sender_id, peer, data).await,
    }
}

#[allow(clippy::too_many_arguments)]
async fn send_out(
    relay_socket: &UdpSocket,
    allocs: &AllocMap,
    metrics: &Metrics,
    limits: Option<&Limits>,
    sender_ms: Option<&MarkState>,
    sender_id: ClientId,
    peer: SocketAddr,
    data: &[u8],
) {
    let len = data.len() as u64;
    if let (Some(lim), Some(ms)) = (limits, sender_ms) {
        if lim.take_packet(ms, Dir::Up, len) != TakeResult::Ok { return; }
    }
    if relay_socket.send_to(data, peer).await.is_ok() {
        metrics.record_relay_in(len);
        record_alloc_in(allocs, sender_id, peer, len).await;
    } else {
        metrics.inc_error();
    }
}

#[allow(clippy::too_many_arguments)]
async fn deliver_inside(
    allocs: &AllocMap,
    metrics: &Metrics,
    limits: Option<&Limits>,
    sender_ms: Option<&MarkState>,
    sender_id: ClientId,
    sender_relayed: SocketAddr,
    target_port: u16,
    data: &[u8],
    allow_private: bool,
) -> Option<bool> {
    let server_ip = canonical_ip(sender_relayed.ip());
    let (dst_id, dst_reply, dst_ms, out) = {
        let map = allocs.read().await;
        let Some(&dst_id) = map.by_relay_port.get(&target_port) else {
            return if allow_private { None } else { Some(false) };
        };
        let Some(dst) = map.by_client.get(&dst_id) else { return Some(false) };
        let now = Instant::now();
        if dst.permissions.get(&server_ip).is_none_or(|exp| *exp <= now) { return Some(false); }
        let ch = dst.peer_to_channel.get(&sender_relayed).copied()
            .filter(|c| dst.channels.get(c).is_some_and(|(_, exp)| *exp > now));
        let frame = match ch {
            Some(c) => encode_channel_data(c, data),
            None => StunBuilder::new(MSG_DATA_INDICATION, [0u8; 12])
                .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, sender_relayed)
                .attr_bytes(ATTR_DATA, data)
                .build(None, false),
        };
        (dst_id, dst.reply.clone(), dst.mark_state.clone(), frame)
    };
    let len = data.len() as u64;
    if let (Some(lim), Some(ms)) = (limits, sender_ms) {
        if lim.take_packet(ms, Dir::Up, len) != TakeResult::Ok { return Some(true); }
    }
    if let (Some(lim), Some(ms)) = (limits, dst_ms.as_deref()) {
        if lim.take_packet(ms, Dir::Down, len) != TakeResult::Ok { return Some(true); }
    }
    if dst_reply.send(&out).await.is_ok() {
        metrics.record_relay_in(len);
        record_alloc_in(allocs, sender_id, SocketAddr::new(server_ip, target_port), len).await;
        metrics.record_relay_out(len);
        record_alloc_out(allocs, dst_id, sender_relayed, len).await;
    } else {
        metrics.inc_error();
    }
    Some(true)
}

async fn send_alloc_ok(reply: &Reply, txn_id: [u8; 12], relayed_addr: SocketAddr, lifetime: u64, key: &[u8; 16]) {
    let resp = StunBuilder::new(MSG_ALLOCATE_RESPONSE, txn_id)
        .attr_xor_addr(ATTR_XOR_RELAYED_ADDRESS, relayed_addr)
        .attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS, reply.mapped_addr())
        .attr_u32(ATTR_LIFETIME, lifetime as u32)
        .build(Some(key), false);
    let _ = reply.send(&resp).await;
}
