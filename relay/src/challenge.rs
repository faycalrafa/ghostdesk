use std::collections::{HashMap, HashSet};
use std::net::{IpAddr, SocketAddr};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use sha2::{Digest, Sha256};
use tokio::sync::{mpsc, oneshot, watch, Semaphore};

use crate::logbuf::now_secs;
use crate::probe;
use crate::registry::ChallengeTarget;
use crate::scores::{Class, ScoreBoard, Verdict};
use crate::signal_msg::send_json;
use crate::stun_wire::compute_turn_rest_password;
use crate::AppState;

const MAX_CONCURRENT_CHALLENGES: usize = 16;
const BINDING_DELAY: Duration = Duration::from_millis(500);
const CHALLENGE_TIMEOUT: Duration = Duration::from_secs(5);
const CACHE_BLOCK_BYTES: usize = 1024;

struct PendingChallenge {
    conn_id: u64,
    tx: oneshot::Sender<(bool, Option<String>)>,
}

/// Shared challenge scheduler state, reliability scoreboard, and node message senders (R17).
pub struct ChallengeHub {
    pub scores: Mutex<ScoreBoard>,
    pending: Mutex<HashMap<String, PendingChallenge>>,
    recall_blocks: Mutex<HashMap<String, (String, String)>>,
    next_due: Mutex<HashMap<String, Instant>>,
    in_flight: Mutex<HashSet<String>>,
    node_txs: Mutex<HashMap<u64, mpsc::UnboundedSender<String>>>,
    conn_ips: Mutex<HashMap<u64, IpAddr>>,
}

impl Default for ChallengeHub {
    fn default() -> Self {
        Self::new()
    }
}

impl ChallengeHub {
    pub fn new() -> Self {
        Self {
            scores: Mutex::new(ScoreBoard::new()),
            pending: Mutex::new(HashMap::new()),
            recall_blocks: Mutex::new(HashMap::new()),
            next_due: Mutex::new(HashMap::new()),
            in_flight: Mutex::new(HashSet::new()),
            node_txs: Mutex::new(HashMap::new()),
            conn_ips: Mutex::new(HashMap::new()),
        }
    }

    pub fn register_conn(&self, conn_id: u64, node_id: &str, tx: mpsc::UnboundedSender<String>, peer_ip: Option<IpAddr>) {
        if let Ok(mut txs) = self.node_txs.lock() { txs.insert(conn_id, tx); }
        if let Some(ip) = peer_ip {
            if let Ok(mut ips) = self.conn_ips.lock() { ips.insert(conn_id, ip); }
        }
        if let Ok(mut due) = self.next_due.lock() { due.insert(node_id.to_string(), Instant::now()); }
    }

    pub fn unregister_conn(&self, conn_id: u64, node_id: &str) {
        if let Ok(mut txs) = self.node_txs.lock() { txs.remove(&conn_id); }
        if let Ok(mut ips) = self.conn_ips.lock() { ips.remove(&conn_id); }
        if let Ok(mut due) = self.next_due.lock() { due.remove(node_id); }
        if let Ok(mut blocks) = self.recall_blocks.lock() { blocks.remove(node_id); }
        if let Ok(mut scores) = self.scores.lock() { scores.clear_listed(node_id); }
    }

    fn peer_ip_for(&self, conn_id: u64) -> Option<IpAddr> {
        self.conn_ips.lock().ok()?.get(&conn_id).copied()
    }

    pub fn may_register(&self, node_id: &str, ip: Option<IpAddr>, class: Class, now: u64) -> Result<(), u64> {
        let Ok(mut scores) = self.scores.lock() else { return Ok(()) };
        scores.may_register(node_id, ip, class, now)
    }

    fn sender_for(&self, conn_id: u64) -> Option<mpsc::UnboundedSender<String>> {
        self.node_txs.lock().ok()?.get(&conn_id).cloned()
    }
}

/// Deliver a node's `challenge_ok` response when both challenge `id` and `conn_id` match.
pub fn on_challenge_ok(
    hub: &ChallengeHub,
    conn_id: u64,
    id: &str,
    seen: bool,
    sha: Option<String>,
) -> bool {
    let Ok(mut pending) = hub.pending.lock() else {
        return false;
    };
    if pending.get(id).is_none_or(|p| p.conn_id != conn_id) {
        return false;
    }
    if let Some(entry) = pending.remove(id) {
        let _ = entry.tx.send((seen, sha));
        return true;
    }
    false
}

/// Apply one challenge verdict to the scoreboard, registry, and node connection.
pub fn apply_verdict(
    state: &AppState,
    node_id: &str,
    ip: Option<IpAddr>,
    class: Class,
    pass: bool,
    tx: &mpsc::UnboundedSender<String>,
) -> Verdict {
    let now = now_secs();
    let (verdict, is_listed, reason) = {
        let mut scores = state.challenges.scores.lock().expect("scores lock");
        let v = scores.push(node_id, ip, class, pass, now);
        let listed = scores.is_listed(node_id, class);
        let reason = scores.last_reason(node_id, class);
        (v, listed, reason)
    };
    match verdict {
        Verdict::List(score) => {
            state.registry.set_listed(node_id, class.as_str(), true, score);
        }
        Verdict::Keep(score) => {
            state
                .registry
                .set_listed(node_id, class.as_str(), is_listed, score);
        }
        Verdict::Evict { retry_after } => {
            state.registry.evict_class(node_id, class.as_str());
            send_json(
                tx,
                &serde_json::json!({
                    "type": "evicted",
                    "class": class.as_str(),
                    "reason": reason,
                    "retry_after": retry_after,
                }),
            );
            state.logs.warn(
                "challenge",
                format!("node evicted: {node_id} {} {reason}", class.as_str()),
            );
        }
    }
    verdict
}

/// Background task waking every second to run due node challenges (at most 16 concurrently).
pub async fn run_challenges(state: Arc<AppState>, mut shutdown: watch::Receiver<bool>) {
    let sem = Arc::new(Semaphore::new(MAX_CONCURRENT_CHALLENGES));
    let mut tick = tokio::time::interval(Duration::from_secs(1));

    loop {
        tokio::select! {
            _ = tick.tick() => {
                let now = Instant::now();
                let targets = state.registry.challenge_targets();
                for target in targets {
                    if !target.has_relay && !target.has_cache {
                        continue;
                    }
                    let due_now = {
                        let Ok(due) = state.challenges.next_due.lock() else { continue };
                        due.get(&target.node_id).is_none_or(|t| *t <= now)
                    };
                    if !due_now {
                        continue;
                    }
                    let Ok(permit) = Arc::clone(&sem).try_acquire_owned() else { break };
                    let started = {
                        let Ok(mut flight) = state.challenges.in_flight.lock() else { continue };
                        flight.insert(target.node_id.clone())
                    };
                    if !started {
                        drop(permit);
                        continue;
                    }
                    let next = now + jittered_interval(state.config.challenge_secs);
                    if let Ok(mut due) = state.challenges.next_due.lock() {
                        due.insert(target.node_id.clone(), next);
                    }
                    let st = Arc::clone(&state);
                    tokio::spawn(async move {
                        run_one_challenge(st, target).await;
                        drop(permit);
                    });
                }
            }
            _ = shutdown.changed() => break,
        }
    }
}

pub async fn run_one_challenge(state: Arc<AppState>, target: ChallengeTarget) {
    let node_id = target.node_id.clone();
    let Some(tx) = state.challenges.sender_for(target.conn_id) else {
        finish_flight(&state.challenges, &node_id);
        return;
    };

    let ch_id = hex_random(8);
    let mut msg = serde_json::json!({ "type": "challenge", "id": ch_id });

    let relay_txn = if target.has_relay {
        let mut t = [0u8; 12];
        let _ = getrandom::getrandom(&mut t);
        msg["txn"] = serde_json::Value::String(hex_encode(&t));
        Some(t)
    } else {
        None
    };

    let mut new_block: Option<(String, String)> = None;
    let mut expected_recall: Option<String> = None;
    if target.has_cache {
        let mut block = vec![0u8; CACHE_BLOCK_BYTES];
        let _ = getrandom::getrandom(&mut block);
        let sha_hex = hex_encode(&Sha256::digest(&block));
        msg["store"] = serde_json::Value::String(BASE64_STD.encode(&block));
        new_block = Some((ch_id.clone(), sha_hex));
        if let Ok(blocks) = state.challenges.recall_blocks.lock() {
            if let Some((prev_id, prev_sha)) = blocks.get(&node_id) {
                msg["recall"] = serde_json::Value::String(prev_id.clone());
                expected_recall = Some(prev_sha.clone());
            }
        }
    }

    let (ans_tx, ans_rx) = oneshot::channel();
    if let Ok(mut pending) = state.challenges.pending.lock() {
        pending.insert(
            ch_id.clone(),
            PendingChallenge {
                conn_id: target.conn_id,
                tx: ans_tx,
            },
        );
    }

    // Send the challenge first so the node knows what txn to expect.
    send_json(&tx, &msg);
    let deadline = Instant::now() + CHALLENGE_TIMEOUT;

    let relay_addr = target.endpoint.parse::<SocketAddr>().ok();
    let ban_ip = relay_addr
        .map(|a| a.ip())
        .or_else(|| state.challenges.peer_ip_for(target.conn_id));

    let binding_task = if let (Some(addr), Some(txn)) = (relay_addr, relay_txn) {
        Some(tokio::spawn(async move {
            tokio::time::sleep(BINDING_DELAY).await;
            probe::binding(addr, txn, 3).await
        }))
    } else {
        None
    };

    let wait_rem = deadline.saturating_duration_since(Instant::now());
    let answer = tokio::time::timeout(wait_rem, ans_rx).await.ok().and_then(Result::ok);
    let answered = answer.is_some();
    if !answered {
        if let Ok(mut pending) = state.challenges.pending.lock() {
            pending.remove(&ch_id);
        }
    }
    let (seen, got_sha) = answer.unwrap_or((false, None));

    if target.has_relay {
        let mapped = match binding_task {
            Some(h) => {
                let rem = deadline.saturating_duration_since(Instant::now());
                tokio::time::timeout(rem, h).await.ok().and_then(Result::ok).flatten()
            }
            None => None,
        };
        let mut relay_pass = mapped.is_some() && seen;
        if relay_pass && target.has_turn {
            relay_pass = match (relay_addr, target.turn_secret.as_deref()) {
                (Some(addr), Some(secret)) if !secret.is_empty() => {
                    let user = format!("{}:challenge", now_secs().saturating_add(60));
                    let cred = compute_turn_rest_password(secret, &user);
                    probe::relay_round_trip(addr, &user, &cred).await.is_ok()
                }
                _ => false,
            };
        }
        apply_verdict(&state, &node_id, ban_ip, Class::Relay, relay_pass, &tx);
    }

    if target.has_cache {
        if let Some(expected) = expected_recall {
            let cache_pass = got_sha
                .as_deref()
                .is_some_and(|s| s.eq_ignore_ascii_case(&expected));
            apply_verdict(&state, &node_id, ban_ip, Class::Cache, cache_pass, &tx);
        } else if !answered {
            // Unresponsive node on its very first store challenge still accrues a failure.
            apply_verdict(&state, &node_id, ban_ip, Class::Cache, false, &tx);
        }
        if answered {
            if let Some(pair) = new_block {
                if let Ok(mut blocks) = state.challenges.recall_blocks.lock() {
                    blocks.insert(node_id.clone(), pair);
                }
            }
        }
    }

    finish_flight(&state.challenges, &node_id);
}

fn finish_flight(hub: &ChallengeHub, node_id: &str) {
    if let Ok(mut flight) = hub.in_flight.lock() {
        flight.remove(node_id);
    }
}

fn jittered_interval(base_secs: u64) -> Duration {
    let base_ms = base_secs.saturating_mul(1000);
    let span = (base_ms * 2) / 5; // +/- 20%
    if span == 0 {
        return Duration::from_millis(base_ms);
    }
    let mut b = [0u8; 4];
    let _ = getrandom::getrandom(&mut b);
    let off = (u32::from_le_bytes(b) as u64) % (span + 1);
    Duration::from_millis(base_ms.saturating_sub(span / 2).saturating_add(off))
}

fn hex_random(len_bytes: usize) -> String {
    let mut buf = vec![0u8; len_bytes];
    let _ = getrandom::getrandom(&mut buf);
    hex_encode(&buf)
}

fn hex_encode(bytes: &[u8]) -> String {
    let mut out = String::with_capacity(bytes.len() * 2);
    for b in bytes {
        out.push_str(&format!("{b:02x}"));
    }
    out
}
