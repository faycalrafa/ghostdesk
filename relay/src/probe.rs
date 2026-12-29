use std::net::SocketAddr;
use std::time::{Duration, Instant};

use tokio::net::UdpSocket;

use crate::stun_wire::{
    compute_long_term_key, StunBuilder, StunMessage, ATTR_DATA, ATTR_LIFETIME, ATTR_NONCE,
    ATTR_REALM, ATTR_REQUESTED_TRANSPORT, ATTR_USERNAME, ATTR_XOR_MAPPED_ADDRESS,
    ATTR_XOR_PEER_ADDRESS, ATTR_XOR_RELAYED_ADDRESS, MSG_ALLOCATE_ERROR, MSG_ALLOCATE_REQUEST,
    MSG_ALLOCATE_RESPONSE, MSG_BINDING_REQUEST, MSG_BINDING_RESPONSE,
    MSG_CREATE_PERMISSION_REQUEST, MSG_CREATE_PERMISSION_RESPONSE, MSG_DATA_INDICATION,
    MSG_REFRESH_REQUEST, TRANSPORT_UDP,
};

const BINDING_RETRY_MS: u64 = 300;
const ROUND_TRIP_TIMEOUT: Duration = Duration::from_secs(3);

fn bind_addr_for(target: SocketAddr) -> &'static str {
    if target.is_ipv4() {
        "0.0.0.0:0"
    } else {
        "[::]:0"
    }
}

fn random_txn() -> [u8; 12] {
    let mut txn = [0u8; 12];
    let _ = getrandom::getrandom(&mut txn);
    txn
}

/// Send STUN binding requests to `to` from a fresh socket and return the mapped address.
/// Only a valid binding response originating from `to` with the exact `txn` is accepted.
pub async fn binding(to: SocketAddr, txn: [u8; 12], tries: u8) -> Option<SocketAddr> {
    if tries == 0 {
        return None;
    }
    let sock = UdpSocket::bind(bind_addr_for(to)).await.ok()?;
    let req = StunBuilder::new(MSG_BINDING_REQUEST, txn).build(None, true);
    let mut buf = [0u8; 2048];
    let wait = Duration::from_millis(BINDING_RETRY_MS);

    for _ in 0..tries {
        if sock.send_to(&req, to).await.is_err() {
            return None;
        }
        let deadline = Instant::now() + wait;
        loop {
            let rem = deadline.saturating_duration_since(Instant::now());
            if rem.is_zero() {
                break;
            }
            match tokio::time::timeout(rem, sock.recv_from(&mut buf)).await {
                Ok(Ok((n, from))) => {
                    if from != to {
                        continue;
                    }
                    if let Some(msg) = StunMessage::parse(&buf[..n]) {
                        if msg.msg_type == MSG_BINDING_RESPONSE && msg.txn_id == txn {
                            if let Some(mapped) = msg.attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS) {
                                return Some(mapped);
                            }
                        }
                    }
                }
                Ok(Err(_)) | Err(_) => break,
            }
        }
    }
    None
}

async fn recv_stun_matching(
    sock: &UdpSocket,
    to: SocketAddr,
    txn: [u8; 12],
    deadline: Instant,
    buf: &mut [u8],
) -> Option<StunMessage> {
    loop {
        let rem = deadline.saturating_duration_since(Instant::now());
        if rem.is_zero() {
            return None;
        }
        match tokio::time::timeout(rem, sock.recv_from(buf)).await {
            Ok(Ok((n, from))) => {
                if from != to {
                    continue;
                }
                if let Some(msg) = StunMessage::parse(&buf[..n]) {
                    if msg.txn_id == txn {
                        return Some(msg);
                    }
                }
            }
            Ok(Err(_)) | Err(_) => return None,
        }
    }
}

/// Verify a TURN server end-to-end within 3 s (R17):
/// allocate, check relayed IP matches `to`, allow self, send 16 random bytes from a second socket,
/// require them back in a Data indication, and release the allocation.
pub async fn relay_round_trip(
    to: SocketAddr,
    username: &str,
    credential: &str,
) -> Result<(), &'static str> {
    let deadline = Instant::now() + ROUND_TRIP_TIMEOUT;
    let client = UdpSocket::bind(bind_addr_for(to))
        .await
        .map_err(|_| "allocate")?;
    let peer = UdpSocket::bind(bind_addr_for(to))
        .await
        .map_err(|_| "permission")?;
    let mut buf = [0u8; 2048];

    // 1. Unauthenticated Allocate to obtain REALM and NONCE.
    let txn1 = random_txn();
    let req1 = StunBuilder::new(MSG_ALLOCATE_REQUEST, txn1)
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .build(None, false);
    client
        .send_to(&req1, to)
        .await
        .map_err(|_| "allocate")?;
    let challenge = recv_stun_matching(&client, to, txn1, deadline, &mut buf)
        .await
        .ok_or("allocate")?;
    if challenge.msg_type != MSG_ALLOCATE_ERROR {
        return Err("allocate");
    }
    let realm = challenge.attr_str(ATTR_REALM).ok_or("allocate")?.to_string();
    let nonce = challenge.attr_str(ATTR_NONCE).ok_or("allocate")?.to_string();

    // 2. Authenticated Allocate.
    let key = compute_long_term_key(username, &realm, credential);
    let txn2 = random_txn();
    let req2 = StunBuilder::new(MSG_ALLOCATE_REQUEST, txn2)
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, username)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client
        .send_to(&req2, to)
        .await
        .map_err(|_| "allocate")?;
    let alloc = recv_stun_matching(&client, to, txn2, deadline, &mut buf)
        .await
        .ok_or("allocate")?;
    if alloc.msg_type != MSG_ALLOCATE_RESPONSE {
        return Err("allocate");
    }

    let relayed = alloc
        .attr_xor_addr(ATTR_XOR_RELAYED_ADDRESS)
        .ok_or("address")?;
    if relayed.ip() != to.ip() || relayed.port() == 0 {
        release_alloc(&client, to, username, &realm, &nonce, &key).await;
        return Err("address");
    }

    // 3. CreatePermission for this host's outside address as seen by the relay.
    let mapped = alloc
        .attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS)
        .or_else(|| peer.local_addr().ok())
        .ok_or("permission")?;
    let txn3 = random_txn();
    let perm_req = StunBuilder::new(MSG_CREATE_PERMISSION_REQUEST, txn3)
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, mapped)
        .attr_str(ATTR_USERNAME, username)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    if client.send_to(&perm_req, to).await.is_err() {
        release_alloc(&client, to, username, &realm, &nonce, &key).await;
        return Err("permission");
    }
    let perm_ok = recv_stun_matching(&client, to, txn3, deadline, &mut buf).await;
    if perm_ok.is_none_or(|m| m.msg_type != MSG_CREATE_PERMISSION_RESPONSE) {
        release_alloc(&client, to, username, &realm, &nonce, &key).await;
        return Err("permission");
    }

    // 4. Send 16 random bytes from the second socket to the relayed address.
    let mut payload = [0u8; 16];
    let _ = getrandom::getrandom(&mut payload);
    if peer.send_to(&payload, relayed).await.is_err() {
        release_alloc(&client, to, username, &realm, &nonce, &key).await;
        return Err("data");
    }

    let mut matched = false;
    loop {
        let rem = deadline.saturating_duration_since(Instant::now());
        if rem.is_zero() {
            break;
        }
        match tokio::time::timeout(rem, client.recv_from(&mut buf)).await {
            Ok(Ok((n, from))) => {
                if from != to {
                    continue;
                }
                if let Some(msg) = StunMessage::parse(&buf[..n]) {
                    if msg.msg_type == MSG_DATA_INDICATION
                        && msg.attr(ATTR_DATA).is_some_and(|a| a.value == payload)
                    {
                        matched = true;
                        break;
                    }
                }
            }
            Ok(Err(_)) | Err(_) => break,
        }
    }

    // 5. Release the allocation cleanly.
    release_alloc(&client, to, username, &realm, &nonce, &key).await;
    if matched {
        Ok(())
    } else {
        Err("data")
    }
}

async fn release_alloc(
    client: &UdpSocket,
    to: SocketAddr,
    username: &str,
    realm: &str,
    nonce: &str,
    key: &[u8; 16],
) {
    let req = StunBuilder::new(MSG_REFRESH_REQUEST, random_txn())
        .attr_u32(ATTR_LIFETIME, 0)
        .attr_str(ATTR_USERNAME, username)
        .attr_str(ATTR_REALM, realm)
        .attr_str(ATTR_NONCE, nonce)
        .build(Some(key), false);
    let _ = client.send_to(&req, to).await;
}
