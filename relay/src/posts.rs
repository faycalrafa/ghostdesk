use std::collections::{HashMap, VecDeque};
use std::sync::Mutex;
use std::time::{Duration, Instant};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;

use crate::signal_msg::Outbox;

pub const MAX_KEYS_PER_CONN: usize = 2;
pub const MAX_CONNS_PER_KEY: usize = 8;
pub const MAX_POST_BYTES: usize = 4096;
const MAX_POST_B64_LEN: usize = 5464; // ceil(4096 / 3) * 4
pub const MAX_POSTS_PER_MIN: usize = 60;
const RATE_WINDOW: Duration = Duration::from_secs(60);
const RATE_SWEEP_THRESHOLD: usize = 1024;

#[derive(Default)]
struct Inner {
    by_key: HashMap<String, Vec<(u64, Outbox)>>,
    by_conn: HashMap<u64, Vec<String>>,
    rates: HashMap<String, VecDeque<Instant>>,
}

/// Ephemeral in-memory knock relay (R23). Stores no payloads, emits no logs.
#[derive(Default)]
pub struct PostHub {
    inner: Mutex<Inner>,
}

impl PostHub {
    pub fn new() -> Self {
        Self::default()
    }

    /// Replace the keys a connection listens to (at most 2, each 64 hex digits).
    pub fn listen(&self, conn_id: u64, tx: &Outbox, keys: Vec<String>) -> Result<(), &'static str> {
        if keys.len() > MAX_KEYS_PER_CONN {
            return Err("invalid");
        }
        let mut norm = Vec::with_capacity(keys.len());
        for k in keys {
            if !is_hex64(&k) {
                return Err("invalid");
            }
            let lower = k.to_ascii_lowercase();
            if !norm.contains(&lower) {
                norm.push(lower);
            }
        }
        let mut g = self.inner.lock().unwrap_or_else(|e| e.into_inner());
        remove_conn(&mut g, conn_id);
        let mut stored = Vec::with_capacity(norm.len());
        for key in norm {
            let list = g.by_key.entry(key.clone()).or_default();
            list.retain(|(_, out)| !out.is_closed());
            if list.len() < MAX_CONNS_PER_KEY {
                list.push((conn_id, tx.clone()));
                stored.push(key);
            }
        }
        if !stored.is_empty() {
            g.by_conn.insert(conn_id, stored);
        }
        Ok(())
    }

    /// Forward a sealed knock payload to every listener of `to` with outbox room.
    pub fn post(&self, mark: &str, to: &str, data: &str, now: Instant) -> Result<usize, &'static str> {
        if !is_hex64(to) || !is_valid_payload(data) {
            return Err("invalid");
        }
        let key = to.to_ascii_lowercase();
        let frame = serde_json::to_string(&serde_json::json!({ "type": "posted", "data": data }))
            .map_err(|_| "invalid")?;
        let mut g = self.inner.lock().unwrap_or_else(|e| e.into_inner());
        if !take_rate(&mut g.rates, mark, now) {
            return Err("rate limited");
        }
        let mut heard = 0usize;
        let frame_len = frame.len();
        let empty = match g.by_key.get_mut(&key) {
            Some(list) => {
                list.retain(|(_, out)| {
                    if out.is_closed() {
                        return false;
                    }
                    if out.room(frame_len) && out.send_text(frame.clone()) {
                        heard += 1;
                    }
                    true
                });
                list.is_empty()
            }
            None => false,
        };
        if empty {
            g.by_key.remove(&key);
        }
        Ok(heard)
    }

    /// Drop all subscriptions owned by `conn_id`, removing empty key entries.
    pub fn remove(&self, conn_id: u64) {
        let mut g = self.inner.lock().unwrap_or_else(|e| e.into_inner());
        remove_conn(&mut g, conn_id);
    }

    /// Number of keys currently having at least one listener.
    pub fn key_count(&self) -> usize {
        self.inner.lock().unwrap_or_else(|e| e.into_inner()).by_key.len()
    }
}

fn remove_conn(g: &mut Inner, conn_id: u64) {
    let Some(keys) = g.by_conn.remove(&conn_id) else {
        return;
    };
    for key in keys {
        let empty = match g.by_key.get_mut(&key) {
            Some(list) => {
                list.retain(|(id, _)| *id != conn_id);
                list.is_empty()
            }
            None => false,
        };
        if empty {
            g.by_key.remove(&key);
        }
    }
}

fn take_rate(rates: &mut HashMap<String, VecDeque<Instant>>, mark: &str, now: Instant) -> bool {
    if rates.len() >= RATE_SWEEP_THRESHOLD {
        rates.retain(|_, q| {
            prune_window(q, now);
            !q.is_empty()
        });
    }
    let q = rates.entry(mark.to_string()).or_default();
    prune_window(q, now);
    if q.len() >= MAX_POSTS_PER_MIN {
        return false;
    }
    q.push_back(now);
    true
}

fn prune_window(q: &mut VecDeque<Instant>, now: Instant) {
    while let Some(&front) = q.front() {
        if now.saturating_duration_since(front) >= RATE_WINDOW {
            q.pop_front();
        } else {
            break;
        }
    }
}

fn is_hex64(s: &str) -> bool {
    s.len() == 64 && s.bytes().all(|b| b.is_ascii_hexdigit())
}

fn is_valid_payload(data: &str) -> bool {
    if data.is_empty() || data.len() > MAX_POST_B64_LEN {
        return false;
    }
    BASE64_STD
        .decode(data)
        .is_ok_and(|bytes| !bytes.is_empty() && bytes.len() <= MAX_POST_BYTES)
}
