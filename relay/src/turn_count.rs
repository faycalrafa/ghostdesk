use std::net::SocketAddr;
use std::sync::atomic::Ordering;

use crate::client::ClientId;
use crate::stun_wire::{StunMessage, ATTR_USERNAME};
use crate::turn::{mono_ms, AllocMap, Allocation};

pub async fn record_alloc_in(
    allocs: &AllocMap,
    client_id: ClientId,
    peer: SocketAddr,
    bytes: u64,
) {
    let map = allocs.read().await;
    if let Some(a) = map.by_client.get(&client_id) {
        a.bytes_in.fetch_add(bytes, Ordering::Relaxed);
        a.last_used.store(mono_ms(), Ordering::Relaxed);
        if let Ok(mut p) = a.last_peer.lock() {
            *p = Some(peer);
        }
    }
}

pub async fn record_alloc_out(
    allocs: &AllocMap,
    client_id: ClientId,
    peer: SocketAddr,
    bytes: u64,
) {
    let map = allocs.read().await;
    if let Some(a) = map.by_client.get(&client_id) {
        a.bytes_out.fetch_add(bytes, Ordering::Relaxed);
        a.last_used.store(mono_ms(), Ordering::Relaxed);
        if let Ok(mut p) = a.last_peer.lock() {
            *p = Some(peer);
        }
    }
}

pub fn parse_turn_user_label(msg: &StunMessage) -> String {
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

/// Confirm the credential belongs to the allocation owner.
/// A renewed credential has a new key: accept it when its username carries the same non-empty mark
/// and store the new key.
pub fn check_alloc_owner(alloc: &mut Allocation, req_key: [u8; 16], msg: &StunMessage) -> bool {
    if req_key == alloc.key {
        return true;
    }
    let mark = parse_turn_user_label(msg);
    if !mark.is_empty() && mark == alloc.user {
        alloc.key = req_key;
        return true;
    }
    false
}
