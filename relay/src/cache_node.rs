use std::collections::HashMap;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use serde_json::{json, Value};
use sha2::{Digest, Sha256};

use crate::cache::{is_valid_job_id, CacheStats, CacheStore, JobMeta, StoreError};
use crate::jobs::MAX_PART_BYTES;
use crate::logbuf::now_secs;

const MAX_PENDING_STORES: usize = 64;
const PENDING_STORE_TTL: Duration = Duration::from_secs(60);
const MAX_CHALLENGE_BLOCK_BYTES: usize = 4096;
const HOLDING_BATCH_SIZE: usize = 200;

enum PendingStore {
    Active {
        meta: JobMeta,
        next_n: u32,
        bytes: Vec<u8>,
        last_activity: Instant,
    },
    Reject(&'static str),
}

struct NodeState {
    pending: HashMap<String, PendingStore>,
    challenge_block: Option<(String, Vec<u8>)>,
}

/// Protocol handler for a caching node (`store*`, `fetch`, `drop`, `probe`, cache `challenge`).
pub struct CacheNode {
    store: Option<Arc<CacheStore>>,
    state: Mutex<NodeState>,
}

impl CacheNode {
    pub fn new(store: Option<Arc<CacheStore>>) -> Self {
        Self {
            store,
            state: Mutex::new(NodeState {
                pending: HashMap::new(),
                challenge_block: None,
            }),
        }
    }

    pub fn enabled(&self) -> bool {
        self.store.is_some()
    }

    pub fn stats(&self) -> CacheStats {
        match self.store.as_ref() {
            Some(store) => store.stats(),
            None => CacheStats::default(),
        }
    }

    pub fn sweep(&self, now: u64) -> usize {
        if let Ok(mut st) = self.state.lock() {
            let mono = Instant::now();
            st.pending.retain(|_, p| match p {
                PendingStore::Active { last_activity, .. } => {
                    mono.duration_since(*last_activity) < PENDING_STORE_TTL
                }
                PendingStore::Reject(_) => true,
            });
        }
        match self.store.as_ref() {
            Some(store) => store.sweep(now),
            None => 0,
        }
    }

    /// Build `holding` messages in batches of at most 200 items for reconnect reporting (R19).
    pub fn holding_batches(&self) -> Vec<Value> {
        let Some(store) = self.store.as_ref() else {
            return Vec::new();
        };
        let items = store.holding(now_secs());
        items
            .chunks(HOLDING_BATCH_SIZE)
            .map(|chunk| {
                json!({
                    "type": "holding",
                    "jobs": chunk,
                })
            })
            .collect()
    }

    /// Handle one master-to-node message and return all response frames to send back.
    pub fn handle(&self, msg: &Value) -> Vec<Value> {
        let Some(kind) = msg.get("type").and_then(Value::as_str) else {
            return Vec::new();
        };
        match kind {
            "store" => {
                self.on_store(msg);
                Vec::new()
            }
            "store_part" => {
                self.on_store_part(msg);
                Vec::new()
            }
            "store_end" => self.on_store_end(msg),
            "fetch" => self.on_fetch(msg),
            "drop" => {
                self.on_drop(msg);
                Vec::new()
            }
            "probe" => self.on_probe(msg),
            "challenge" => self.on_challenge(msg),
            _ => Vec::new(),
        }
    }

    /// Process only the cache part (`recall` / `store`) of an R17 challenge.
    /// Returns the hex SHA-256 of the recalled block when present and matching.
    pub fn handle_challenge_cache(&self, msg: &Value) -> Option<String> {
        let Ok(mut st) = self.state.lock() else {
            return None;
        };
        let recall_sha = msg
            .get("recall")
            .and_then(Value::as_str)
            .and_then(|recall_id| {
                let (saved_id, saved_bytes) = st.challenge_block.as_ref()?;
                if saved_id == recall_id {
                    Some(hex_encode(&Sha256::digest(saved_bytes)))
                } else {
                    None
                }
            });
        if let (Some(id), Some(data_b64)) = (
            msg.get("id").and_then(Value::as_str),
            msg.get("store").and_then(Value::as_str),
        ) {
            if let Ok(bytes) = BASE64_STD.decode(data_b64) {
                if bytes.len() <= MAX_CHALLENGE_BLOCK_BYTES {
                    st.challenge_block = Some((id.to_string(), bytes));
                }
            }
        }
        recall_sha
    }

    fn on_store(&self, msg: &Value) {
        let Some(job) = msg.get("job").and_then(Value::as_str) else {
            return;
        };
        let Ok(mut st) = self.state.lock() else {
            return;
        };
        let Some(store) = self.store.as_ref() else {
            st.pending.insert(job.to_string(), PendingStore::Reject("off"));
            return;
        };
        if st.pending.len() >= MAX_PENDING_STORES && !st.pending.contains_key(job) {
            let mono = Instant::now();
            st.pending.retain(|_, p| match p {
                PendingStore::Active { last_activity, .. } => {
                    mono.duration_since(*last_activity) < PENDING_STORE_TTL
                }
                PendingStore::Reject(_) => false,
            });
        }
        let to: Option<Vec<String>> = msg.get("to").and_then(Value::as_array).map(|arr| {
            arr.iter()
                .filter_map(Value::as_str)
                .map(ToString::to_string)
                .collect()
        });
        let (Some(to), Some(till), Some(size), Some(giver)) = (
            to,
            msg.get("till").and_then(Value::as_u64),
            msg.get("size").and_then(Value::as_u64),
            msg.get("giver").and_then(Value::as_str),
        ) else {
            st.pending.insert(job.to_string(), PendingStore::Reject("off"));
            return;
        };
        if !is_valid_job_id(job) || to.is_empty() || to.len() > 64 {
            st.pending.insert(job.to_string(), PendingStore::Reject("off"));
            return;
        }
        match store.check_can_store(job, giver, size, till, now_secs()) {
            Ok(()) => {
                if st.pending.len() >= MAX_PENDING_STORES && !st.pending.contains_key(job) {
                    st.pending.insert(job.to_string(), PendingStore::Reject("full"));
                    return;
                }
                let meta = JobMeta {
                    job: job.to_string(),
                    to,
                    till,
                    size,
                    giver: giver.to_string(),
                };
                st.pending.insert(
                    job.to_string(),
                    PendingStore::Active {
                        meta,
                        next_n: 0,
                        bytes: Vec::with_capacity(size as usize),
                        last_activity: Instant::now(),
                    },
                );
            }
            Err(StoreError::Full) => {
                st.pending.insert(job.to_string(), PendingStore::Reject("full"));
            }
            Err(StoreError::Limit) => {
                st.pending.insert(job.to_string(), PendingStore::Reject("limit"));
            }
            Err(StoreError::Invalid | StoreError::Io) => {
                st.pending.insert(job.to_string(), PendingStore::Reject("off"));
            }
        }
    }

    fn on_store_part(&self, msg: &Value) {
        let (Some(job), Some(n), Some(data_b64)) = (
            msg.get("job").and_then(Value::as_str),
            msg.get("n").and_then(Value::as_u64).and_then(|v| u32::try_from(v).ok()),
            msg.get("data").and_then(Value::as_str),
        ) else {
            return;
        };
        let Ok(mut st) = self.state.lock() else {
            return;
        };
        let Some(entry) = st.pending.get_mut(job) else {
            return;
        };
        let PendingStore::Active {
            meta,
            next_n,
            bytes,
            last_activity,
        } = entry
        else {
            return;
        };
        let Ok(chunk) = BASE64_STD.decode(data_b64) else {
            *entry = PendingStore::Reject("off");
            return;
        };
        if n != *next_n
            || chunk.is_empty()
            || chunk.len() > MAX_PART_BYTES
            || (bytes.len() as u64).saturating_add(chunk.len() as u64) > meta.size
        {
            *entry = PendingStore::Reject("off");
            return;
        }
        bytes.extend_from_slice(&chunk);
        *next_n = next_n.saturating_add(1);
        *last_activity = Instant::now();
    }

    fn on_store_end(&self, msg: &Value) -> Vec<Value> {
        let Some(job) = msg.get("job").and_then(Value::as_str) else {
            return Vec::new();
        };
        let bad = msg.get("bad").and_then(Value::as_bool).unwrap_or(false);
        let pending = self.state.lock().ok().and_then(|mut st| st.pending.remove(job));
        if bad {
            return Vec::new();
        }
        let Some(store) = self.store.as_ref() else {
            return vec![json!({ "type": "store_no", "job": job, "why": "off" })];
        };
        let (meta, bytes) = match pending {
            Some(PendingStore::Active { meta, bytes, .. }) => (meta, bytes),
            Some(PendingStore::Reject(why)) => {
                return vec![json!({ "type": "store_no", "job": job, "why": why })];
            }
            None => return vec![json!({ "type": "store_no", "job": job, "why": "off" })],
        };
        if bytes.len() as u64 != meta.size {
            return vec![json!({ "type": "store_no", "job": job, "why": "off" })];
        }
        match store.put(&meta, &bytes, now_secs()) {
            Ok(()) => vec![json!({ "type": "stored", "job": job })],
            Err(StoreError::Full) => vec![json!({ "type": "store_no", "job": job, "why": "full" })],
            Err(StoreError::Limit) => vec![json!({ "type": "store_no", "job": job, "why": "limit" })],
            Err(StoreError::Invalid | StoreError::Io) => {
                vec![json!({ "type": "store_no", "job": job, "why": "off" })]
            }
        }
    }

    fn on_fetch(&self, msg: &Value) -> Vec<Value> {
        let (Some(job), Some(req)) = (
            msg.get("job").and_then(Value::as_str),
            msg.get("req").and_then(Value::as_u64),
        ) else {
            return Vec::new();
        };
        let Some((_meta, data)) = self.store.as_ref().and_then(|s| s.get(job, now_secs())) else {
            return vec![json!({ "type": "fetched", "job": job, "req": req, "gone": true })];
        };
        let chunks: Vec<&[u8]> = data.chunks(MAX_PART_BYTES).collect();
        if chunks.is_empty() {
            return vec![json!({ "type": "fetched", "job": job, "req": req, "gone": true })];
        }
        let last_idx = chunks.len() - 1;
        chunks
            .into_iter()
            .enumerate()
            .map(|(i, chunk)| {
                json!({
                    "type": "fetched",
                    "job": job,
                    "req": req,
                    "n": i,
                    "data": BASE64_STD.encode(chunk),
                    "last": i == last_idx,
                })
            })
            .collect()
    }

    fn on_drop(&self, msg: &Value) {
        let Some(job) = msg.get("job").and_then(Value::as_str) else {
            return;
        };
        if let Ok(mut st) = self.state.lock() {
            st.pending.remove(job);
        }
        if let Some(store) = self.store.as_ref() {
            store.remove(job);
        }
    }

    fn on_probe(&self, msg: &Value) -> Vec<Value> {
        let (Some(n), Some(from)) = (msg.get("n"), msg.get("from")) else {
            return Vec::new();
        };
        vec![json!({ "type": "probe_ok", "n": n, "from": from })]
    }

    fn on_challenge(&self, msg: &Value) -> Vec<Value> {
        let Some(id) = msg.get("id").and_then(Value::as_str) else {
            return Vec::new();
        };
        let sha = self.handle_challenge_cache(msg);
        let mut out = json!({ "type": "challenge_ok", "id": id, "seen": false });
        if let Some(hash) = sha {
            out["sha"] = Value::String(hash);
        }
        vec![out]
    }
}

fn hex_encode(bytes: &[u8]) -> String {
    let mut out = String::with_capacity(bytes.len() * 2);
    for b in bytes {
        out.push_str(&format!("{b:02x}"));
    }
    out
}
