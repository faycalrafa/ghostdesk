use std::net::{IpAddr, Ipv4Addr, Ipv6Addr, SocketAddr};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use hmac::{Hmac, Mac};
use md5::{Digest as Md5Digest, Md5};
use sha1::Sha1;
use sha2::Sha256;
use subtle::ConstantTimeEq;

use crate::logbuf::now_secs;

pub const MAGIC_COOKIE: u32 = 0x2112_A442;
pub const FINGERPRINT_XOR: u32 = 0x5354_554e;
pub const STUN_HEADER_LEN: usize = 20;
pub const NONCE_MAX_AGE_SECS: u64 = 600;

// STUN / TURN message types (RFC 5389 / RFC 5766)
pub const MSG_BINDING_REQUEST: u16 = 0x0001;
pub const MSG_BINDING_RESPONSE: u16 = 0x0101;
pub const MSG_ALLOCATE_REQUEST: u16 = 0x0003;
pub const MSG_ALLOCATE_RESPONSE: u16 = 0x0103;
pub const MSG_ALLOCATE_ERROR: u16 = 0x0113;
pub const MSG_REFRESH_REQUEST: u16 = 0x0004;
pub const MSG_REFRESH_RESPONSE: u16 = 0x0104;
pub const MSG_REFRESH_ERROR: u16 = 0x0114;
pub const MSG_SEND_INDICATION: u16 = 0x0016;
pub const MSG_DATA_INDICATION: u16 = 0x0017;
pub const MSG_CREATE_PERMISSION_REQUEST: u16 = 0x0008;
pub const MSG_CREATE_PERMISSION_RESPONSE: u16 = 0x0108;
pub const MSG_CREATE_PERMISSION_ERROR: u16 = 0x0118;
pub const MSG_CHANNEL_BIND_REQUEST: u16 = 0x0009;
pub const MSG_CHANNEL_BIND_RESPONSE: u16 = 0x0109;
pub const MSG_CHANNEL_BIND_ERROR: u16 = 0x0119;

// STUN / TURN attribute types
pub const ATTR_USERNAME: u16 = 0x0006;
pub const ATTR_MESSAGE_INTEGRITY: u16 = 0x0008;
pub const ATTR_ERROR_CODE: u16 = 0x0009;
pub const ATTR_CHANNEL_NUMBER: u16 = 0x000C;
pub const ATTR_LIFETIME: u16 = 0x000D;
pub const ATTR_XOR_PEER_ADDRESS: u16 = 0x0012;
pub const ATTR_DATA: u16 = 0x0013;
pub const ATTR_REALM: u16 = 0x0014;
pub const ATTR_NONCE: u16 = 0x0015;
pub const ATTR_XOR_RELAYED_ADDRESS: u16 = 0x0016;
pub const ATTR_REQUESTED_TRANSPORT: u16 = 0x0019;
pub const ATTR_XOR_MAPPED_ADDRESS: u16 = 0x0020;
pub const ATTR_FINGERPRINT: u16 = 0x8028;

pub const TRANSPORT_UDP: u8 = 17;

#[derive(Debug, Clone)]
pub struct StunAttr {
    pub kind: u16,
    pub value: Vec<u8>,
    pub offset: usize,
}

#[derive(Debug, Clone)]
pub struct StunMessage {
    pub msg_type: u16,
    pub txn_id: [u8; 12],
    pub attrs: Vec<StunAttr>,
    pub raw: Vec<u8>,
}

impl StunMessage {
    pub fn parse(packet: &[u8]) -> Option<Self> {
        if packet.len() < STUN_HEADER_LEN {
            return None;
        }
        // Top two bits of a STUN message are always 0.
        if (packet[0] & 0xC0) != 0 {
            return None;
        }
        let msg_type = u16::from_be_bytes([packet[0], packet[1]]);
        let msg_len = u16::from_be_bytes([packet[2], packet[3]]) as usize;
        let cookie = u32::from_be_bytes([packet[4], packet[5], packet[6], packet[7]]);
        if cookie != MAGIC_COOKIE || (msg_len & 3) != 0 {
            return None;
        }
        let total_len = STUN_HEADER_LEN.checked_add(msg_len)?;
        if packet.len() < total_len {
            return None;
        }
        let mut txn_id = [0u8; 12];
        txn_id.copy_from_slice(&packet[8..20]);

        let mut attrs = Vec::new();
        let mut pos = STUN_HEADER_LEN;
        while pos + 4 <= total_len {
            let kind = u16::from_be_bytes([packet[pos], packet[pos + 1]]);
            let val_len = u16::from_be_bytes([packet[pos + 2], packet[pos + 3]]) as usize;
            let val_start = pos + 4;
            let val_end = val_start.checked_add(val_len)?;
            if val_end > total_len {
                return None;
            }
            attrs.push(StunAttr {
                kind,
                value: packet[val_start..val_end].to_vec(),
                offset: pos,
            });
            let padded = (val_len + 3) & !3;
            pos = val_start.checked_add(padded)?;
        }

        Some(Self {
            msg_type,
            txn_id,
            attrs,
            raw: packet[..total_len].to_vec(),
        })
    }

    pub fn attr(&self, kind: u16) -> Option<&StunAttr> {
        self.attrs.iter().find(|a| a.kind == kind)
    }

    pub fn attr_str(&self, kind: u16) -> Option<&str> {
        std::str::from_utf8(&self.attr(kind)?.value).ok()
    }

    pub fn attr_u32(&self, kind: u16) -> Option<u32> {
        let v = &self.attr(kind)?.value;
        if v.len() != 4 {
            return None;
        }
        Some(u32::from_be_bytes([v[0], v[1], v[2], v[3]]))
    }

    pub fn attr_channel(&self) -> Option<u16> {
        let v = &self.attr(ATTR_CHANNEL_NUMBER)?.value;
        if v.len() < 4 {
            return None;
        }
        let ch = u16::from_be_bytes([v[0], v[1]]);
        (0x4000..=0x7FFF).contains(&ch).then_some(ch)
    }

    pub fn attr_xor_addr(&self, kind: u16) -> Option<SocketAddr> {
        decode_xor_addr(&self.attr(kind)?.value, &self.txn_id)
    }
}

pub struct StunBuilder {
    msg_type: u16,
    txn_id: [u8; 12],
    body: Vec<u8>,
}

impl StunBuilder {
    pub fn new(msg_type: u16, txn_id: [u8; 12]) -> Self {
        Self {
            msg_type,
            txn_id,
            body: Vec::with_capacity(128),
        }
    }

    pub fn attr_bytes(mut self, kind: u16, value: &[u8]) -> Self {
        self.body.extend_from_slice(&kind.to_be_bytes());
        self.body
            .extend_from_slice(&(value.len() as u16).to_be_bytes());
        self.body.extend_from_slice(value);
        let pad = (4 - (value.len() & 3)) & 3;
        self.body.resize(self.body.len() + pad, 0);
        self
    }

    pub fn attr_str(self, kind: u16, s: &str) -> Self {
        self.attr_bytes(kind, s.as_bytes())
    }

    pub fn attr_u32(self, kind: u16, v: u32) -> Self {
        self.attr_bytes(kind, &v.to_be_bytes())
    }

    pub fn attr_xor_addr(self, kind: u16, addr: SocketAddr) -> Self {
        let enc = encode_xor_addr(addr, &self.txn_id);
        self.attr_bytes(kind, &enc)
    }

    pub fn attr_error(self, code: u16, reason: &str) -> Self {
        let class = (code / 100) as u8;
        let num = (code % 100) as u8;
        let mut buf = Vec::with_capacity(4 + reason.len());
        buf.extend_from_slice(&[0, 0, class, num]);
        buf.extend_from_slice(reason.as_bytes());
        self.attr_bytes(ATTR_ERROR_CODE, &buf)
    }

    pub fn build(self, integrity_key: Option<&[u8; 16]>, add_fingerprint: bool) -> Vec<u8> {
        let mut out = Vec::with_capacity(STUN_HEADER_LEN + self.body.len() + 32);
        out.extend_from_slice(&self.msg_type.to_be_bytes());
        out.extend_from_slice(&(self.body.len() as u16).to_be_bytes());
        out.extend_from_slice(&MAGIC_COOKIE.to_be_bytes());
        out.extend_from_slice(&self.txn_id);
        out.extend_from_slice(&self.body);

        if let Some(key) = integrity_key {
            let len_with_mi = (out.len() - STUN_HEADER_LEN + 24) as u16;
            out[2..4].copy_from_slice(&len_with_mi.to_be_bytes());
            let mut mac = <Hmac<Sha1>>::new_from_slice(key).expect("hmac key size");
            mac.update(&out);
            let digest = mac.finalize().into_bytes();
            out.extend_from_slice(&ATTR_MESSAGE_INTEGRITY.to_be_bytes());
            out.extend_from_slice(&20u16.to_be_bytes());
            out.extend_from_slice(&digest);
        }

        if add_fingerprint {
            let len_with_fp = (out.len() - STUN_HEADER_LEN + 8) as u16;
            out[2..4].copy_from_slice(&len_with_fp.to_be_bytes());
            let fp = crc32fast::hash(&out) ^ FINGERPRINT_XOR;
            out.extend_from_slice(&ATTR_FINGERPRINT.to_be_bytes());
            out.extend_from_slice(&4u16.to_be_bytes());
            out.extend_from_slice(&fp.to_be_bytes());
        }

        out
    }
}

pub fn parse_channel_data(packet: &[u8]) -> Option<(u16, &[u8])> {
    if packet.len() < 4 {
        return None;
    }
    let ch = u16::from_be_bytes([packet[0], packet[1]]);
    if !(0x4000..=0x7FFF).contains(&ch) {
        return None;
    }
    let len = u16::from_be_bytes([packet[2], packet[3]]) as usize;
    if packet.len() < 4 + len {
        return None;
    }
    Some((ch, &packet[4..4 + len]))
}

pub fn encode_channel_data(channel: u16, payload: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(4 + payload.len());
    out.extend_from_slice(&channel.to_be_bytes());
    out.extend_from_slice(&(payload.len() as u16).to_be_bytes());
    out.extend_from_slice(payload);
    out
}

pub fn encode_xor_addr(addr: SocketAddr, txn_id: &[u8; 12]) -> Vec<u8> {
    let xport = addr.port() ^ ((MAGIC_COOKIE >> 16) as u16);
    match addr.ip() {
        IpAddr::V4(ip) => {
            let octets = ip.octets();
            let cookie = MAGIC_COOKIE.to_be_bytes();
            vec![
                0,
                0x01,
                (xport >> 8) as u8,
                (xport & 0xFF) as u8,
                octets[0] ^ cookie[0],
                octets[1] ^ cookie[1],
                octets[2] ^ cookie[2],
                octets[3] ^ cookie[3],
            ]
        }
        IpAddr::V6(ip) => {
            let octets = ip.octets();
            let cookie = MAGIC_COOKIE.to_be_bytes();
            let mut out = Vec::with_capacity(20);
            out.extend_from_slice(&[0, 0x02, (xport >> 8) as u8, (xport & 0xFF) as u8]);
            for i in 0..4 {
                out.push(octets[i] ^ cookie[i]);
            }
            for i in 0..12 {
                out.push(octets[4 + i] ^ txn_id[i]);
            }
            out
        }
    }
}

pub fn decode_xor_addr(val: &[u8], txn_id: &[u8; 12]) -> Option<SocketAddr> {
    if val.len() < 8 {
        return None;
    }
    let family = val[1];
    let xport = u16::from_be_bytes([val[2], val[3]]);
    let port = xport ^ ((MAGIC_COOKIE >> 16) as u16);
    let cookie = MAGIC_COOKIE.to_be_bytes();
    match family {
        0x01 => {
            let ip = Ipv4Addr::new(
                val[4] ^ cookie[0],
                val[5] ^ cookie[1],
                val[6] ^ cookie[2],
                val[7] ^ cookie[3],
            );
            Some(SocketAddr::new(IpAddr::V4(ip), port))
        }
        0x02 if val.len() >= 20 => {
            let mut ip = [0u8; 16];
            for i in 0..4 {
                ip[i] = val[4 + i] ^ cookie[i];
            }
            for i in 0..12 {
                ip[4 + i] = val[8 + i] ^ txn_id[i];
            }
            Some(SocketAddr::new(IpAddr::V6(Ipv6Addr::from(ip)), port))
        }
        _ => None,
    }
}

pub fn compute_turn_rest_password(secret: &str, username: &str) -> String {
    let mut mac = <Hmac<Sha1>>::new_from_slice(secret.as_bytes()).expect("hmac key size");
    mac.update(username.as_bytes());
    BASE64_STD.encode(mac.finalize().into_bytes())
}

pub fn compute_long_term_key(username: &str, realm: &str, password: &str) -> [u8; 16] {
    let mut h = Md5::new();
    h.update(username.as_bytes());
    h.update(b":");
    h.update(realm.as_bytes());
    h.update(b":");
    h.update(password.as_bytes());
    h.finalize().into()
}

pub fn generate_nonce(key: &[u8; 32]) -> String {
    let ts = now_secs();
    let ts_hex = format!("{ts:x}");
    let sig = sign_nonce_ts(key, &ts_hex);
    format!("{ts_hex}.{sig}")
}

pub fn verify_nonce(key: &[u8; 32], nonce: &str) -> bool {
    let Some((ts_hex, sig)) = nonce.split_once('.') else {
        return false;
    };
    let Ok(ts) = u64::from_str_radix(ts_hex, 16) else {
        return false;
    };
    let expected = sign_nonce_ts(key, ts_hex);
    let sig_ok: bool = expected.as_bytes().ct_eq(sig.as_bytes()).into();
    if !sig_ok {
        return false;
    }
    let now = now_secs();
    now.saturating_sub(ts) <= NONCE_MAX_AGE_SECS && ts <= now.saturating_add(30)
}

fn sign_nonce_ts(key: &[u8; 32], ts_hex: &str) -> String {
    let mut mac = <Hmac<Sha256>>::new_from_slice(key).expect("hmac key size");
    mac.update(ts_hex.as_bytes());
    let digest = mac.finalize().into_bytes();
    let mut out = String::with_capacity(24);
    for b in &digest[..12] {
        out.push_str(&format!("{b:02x}"));
    }
    out
}

pub enum AuthResult {
    Ok([u8; 16]),
    MissingAuth,
    StaleNonce,
    Unauthorized,
}

/// Verify RFC 5766 MESSAGE-INTEGRITY using short-lived TURN REST HMAC-SHA1 credentials.
pub fn verify_turn_rest_auth(
    msg: &StunMessage,
    turn_secret: &str,
    realm: &str,
    nonce_key: &[u8; 32],
) -> AuthResult {
    let Some(username) = msg.attr_str(ATTR_USERNAME) else {
        return AuthResult::MissingAuth;
    };
    let Some(msg_realm) = msg.attr_str(ATTR_REALM) else {
        return AuthResult::MissingAuth;
    };
    let Some(nonce) = msg.attr_str(ATTR_NONCE) else {
        return AuthResult::MissingAuth;
    };
    let Some(mi_attr) = msg.attr(ATTR_MESSAGE_INTEGRITY) else {
        return AuthResult::MissingAuth;
    };
    if mi_attr.value.len() != 20 {
        return AuthResult::Unauthorized;
    }
    if !verify_nonce(nonce_key, nonce) {
        return AuthResult::StaleNonce;
    }
    if msg_realm != realm {
        return AuthResult::Unauthorized;
    }
    // TURN REST username format: "<expiry_unix>" or "<expiry_unix>:<label>".
    let expiry_part = username.split(':').next().unwrap_or("");
    let Ok(expiry) = expiry_part.parse::<u64>() else {
        return AuthResult::Unauthorized;
    };
    if expiry < now_secs() {
        return AuthResult::Unauthorized;
    }

    let password = compute_turn_rest_password(turn_secret, username);
    let key = compute_long_term_key(username, realm, &password);

    let mut signed_slice = msg.raw[..mi_attr.offset].to_vec();
    let adjusted_len = (mi_attr.offset - STUN_HEADER_LEN + 24) as u16;
    signed_slice[2..4].copy_from_slice(&adjusted_len.to_be_bytes());
    let mut mac = <Hmac<Sha1>>::new_from_slice(&key).expect("hmac key size");
    mac.update(&signed_slice);
    let expected = mac.finalize().into_bytes();

    if bool::from(expected.ct_eq(mi_attr.value.as_slice())) {
        AuthResult::Ok(key)
    } else {
        AuthResult::Unauthorized
    }
}
