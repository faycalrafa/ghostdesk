use std::net::SocketAddr;

use tokio::net::UdpSocket;

use crate::logbuf::LogBuffer;
use crate::metrics::Metrics;
use crate::stun_wire::{
    generate_nonce, verify_turn_rest_auth, AuthResult, StunBuilder, StunMessage, ATTR_NONCE,
    ATTR_REALM,
};

fn verify_any(
    msg: &StunMessage,
    secrets: &[&str],
    realm: &str,
    nonce_key: &[u8; 32],
) -> AuthResult {
    let mut last = AuthResult::MissingAuth;
    for secret in secrets {
        match verify_turn_rest_auth(msg, secret, realm, nonce_key) {
            AuthResult::Ok(key) => return AuthResult::Ok(key),
            AuthResult::MissingAuth => return AuthResult::MissingAuth,
            AuthResult::StaleNonce => return AuthResult::StaleNonce,
            AuthResult::Unauthorized => last = AuthResult::Unauthorized,
        }
    }
    last
}

#[allow(clippy::too_many_arguments)]
pub async fn check_auth(
    socket: &UdpSocket,
    metrics: &Metrics,
    logs: &LogBuffer,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: &StunMessage,
    err_type: u16,
    secrets: &[&str],
    realm: &str,
) -> Option<[u8; 16]> {
    match verify_any(msg, secrets, realm, nonce_key) {
        AuthResult::Ok(key) => Some(key),
        AuthResult::MissingAuth => {
            send_nonce_err(
                socket,
                client_addr,
                msg,
                err_type,
                401,
                "Unauthorized",
                realm,
                nonce_key,
            )
            .await;
            None
        }
        AuthResult::StaleNonce => {
            send_nonce_err(
                socket,
                client_addr,
                msg,
                err_type,
                438,
                "Stale Nonce",
                realm,
                nonce_key,
            )
            .await;
            None
        }
        AuthResult::Unauthorized => {
            metrics.inc_auth_failure();
            logs.warn("turn", format!("auth failed from {client_addr}"));
            send_nonce_err(
                socket,
                client_addr,
                msg,
                err_type,
                401,
                "Unauthorized",
                realm,
                nonce_key,
            )
            .await;
            None
        }
    }
}

#[allow(clippy::too_many_arguments)]
pub async fn verify_or_challenge(
    socket: &UdpSocket,
    metrics: &Metrics,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: &StunMessage,
    err_type: u16,
    secrets: &[&str],
    realm: &str,
) -> Option<[u8; 16]> {
    match verify_any(msg, secrets, realm, nonce_key) {
        AuthResult::Ok(key) => Some(key),
        AuthResult::StaleNonce => {
            send_nonce_err(
                socket,
                client_addr,
                msg,
                err_type,
                438,
                "Stale Nonce",
                realm,
                nonce_key,
            )
            .await;
            None
        }
        _ => {
            metrics.inc_auth_failure();
            send_nonce_err(
                socket,
                client_addr,
                msg,
                err_type,
                401,
                "Unauthorized",
                realm,
                nonce_key,
            )
            .await;
            None
        }
    }
}

pub async fn send_signed_err(
    socket: &UdpSocket,
    client_addr: SocketAddr,
    txn_id: [u8; 12],
    err_type: u16,
    code: u16,
    reason: &str,
    key: &[u8; 16],
) {
    let resp = StunBuilder::new(err_type, txn_id)
        .attr_error(code, reason)
        .build(Some(key), false);
    let _ = socket.send_to(&resp, client_addr).await;
}

#[allow(clippy::too_many_arguments)]
pub async fn send_nonce_err(
    socket: &UdpSocket,
    client_addr: SocketAddr,
    msg: &StunMessage,
    err_type: u16,
    code: u16,
    reason: &str,
    realm: &str,
    nonce_key: &[u8; 32],
) {
    let nonce = generate_nonce(nonce_key);
    let resp = StunBuilder::new(err_type, msg.txn_id)
        .attr_error(code, reason)
        .attr_str(ATTR_REALM, realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(None, false);
    let _ = socket.send_to(&resp, client_addr).await;
}
