use std::collections::HashMap;
use std::time::{Duration, Instant};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use ring::signature::{UnparsedPublicKey, ECDSA_P256_SHA256_ASN1};
use sha2::{Digest, Sha256};

/// DER SubjectPublicKeyInfo prefix for an uncompressed P-256 public key (R7, R16).
const SPKI_P256_PREFIX: [u8; 26] = [
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01, 0x06, 0x08,
    0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00,
];

pub const NONCE_TTL_SECS: u64 = 30;
const MAX_NONCES: usize = 4096;
const MAX_SIG_BYTES: usize = 128;

pub fn hex_encode(bytes: &[u8]) -> String {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let mut out = String::with_capacity(bytes.len() * 2);
    for &b in bytes {
        out.push(HEX[(b >> 4) as usize] as char);
        out.push(HEX[(b & 0x0f) as usize] as char);
    }
    out
}

pub fn is_hex32(s: &str) -> bool {
    s.len() == 32 && s.bytes().all(|b| b.is_ascii_hexdigit())
}

pub fn is_lower_hex(s: &str, len: usize) -> bool {
    s.len() == len && s.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

/// Derive the 32-hex device id from a 65-byte uncompressed P-256 public key point.
pub fn device_of_key(point: &[u8]) -> Option<String> {
    if point.len() != 65 || point[0] != 0x04 {
        return None;
    }
    let mut hasher = Sha256::new();
    hasher.update(SPKI_P256_PREFIX);
    hasher.update(point);
    let digest = hasher.finalize();
    Some(hex_encode(&digest[..16]))
}

fn verify_sig(key_b64: &str, sig_b64: &str, message: &[u8]) -> Option<String> {
    let point = BASE64_STD.decode(key_b64.trim()).ok()?;
    let device = device_of_key(&point)?;
    let sig = BASE64_STD.decode(sig_b64.trim()).ok()?;
    if sig.is_empty() || sig.len() > MAX_SIG_BYTES {
        return None;
    }
    let pubkey = UnparsedPublicKey::new(&ECDSA_P256_SHA256_ASN1, &point);
    pubkey.verify(message, &sig).ok()?;
    Some(device)
}

/// Verify an R16 handshake proof over `lightsout-master-v1\n<master>\n<nonce>`.
pub fn verify_proof(master: &str, nonce: &str, device: &str, key_b64: &str, sig_b64: &str) -> bool {
    if !is_lower_hex(device, 32) || !is_lower_hex(nonce, 64) {
        return false;
    }
    let msg = format!("lightsout-master-v1\n{master}\n{nonce}");
    verify_sig(key_b64, sig_b64, msg.as_bytes()).is_some_and(|d| d == device)
}

/// Verify an R7/R19 done receipt signature over `lightsout-done-v1\n<job>\n<at>`.
pub fn verify_done(job: &str, by: &str, key_b64: &str, at: &str, sig_b64: &str) -> bool {
    if job.is_empty() || !is_lower_hex(by, 32) || at.is_empty() {
        return false;
    }
    let msg = format!("lightsout-done-v1\n{job}\n{at}");
    verify_sig(key_b64, sig_b64, msg.as_bytes()).is_some_and(|d| d == by)
}

/// Single-use handshake nonces with a 30-second lifetime (R16).
#[derive(Default)]
pub struct Nonces {
    map: HashMap<String, Instant>,
}

impl Nonces {
    pub fn new() -> Self {
        Self {
            map: HashMap::new(),
        }
    }

    pub fn issue(&mut self, now: Instant) -> String {
        self.prune(now);
        if self.map.len() >= MAX_NONCES {
            if let Some(oldest) = self
                .map
                .iter()
                .min_by_key(|(_, t)| *t)
                .map(|(k, _)| k.clone())
            {
                self.map.remove(&oldest);
            }
        }
        let mut raw = [0u8; 32];
        let _ = getrandom::getrandom(&mut raw);
        let nonce = hex_encode(&raw);
        self.map.insert(nonce.clone(), now);
        nonce
    }

    /// Consume a nonce once; returns true only if it existed and is still within 30 s.
    pub fn take(&mut self, nonce: &str, now: Instant) -> bool {
        self.prune(now);
        self.map
            .remove(nonce)
            .is_some_and(|issued| now.saturating_duration_since(issued) <= Duration::from_secs(NONCE_TTL_SECS))
    }

    fn prune(&mut self, now: Instant) {
        let ttl = Duration::from_secs(NONCE_TTL_SECS);
        self.map
            .retain(|_, issued| now.saturating_duration_since(*issued) <= ttl);
    }
}
