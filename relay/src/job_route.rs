use std::collections::{HashMap, HashSet};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use crate::identity;
use crate::jobs::{FinishResult, JobIndex, JobSummary, MAX_PART_BYTES};
use crate::logbuf::now_secs;
use crate::registry::NodeRegistry;
use crate::signal_msg::{DoneReceipt, HoldingItem, Outbox};
use crate::AppState;

const PUT_IDLE_TIMEOUT: Duration = Duration::from_secs(60);
const TAKE_IDLE_TIMEOUT: Duration = Duration::from_secs(10);
const TAKE_ROOM_WAIT: Duration = Duration::from_secs(5);
const TAKE_ROOM_POLL: Duration = Duration::from_millis(20);
const MAX_PART_BASE64_LEN: usize = MAX_PART_BYTES.div_ceil(3) * 4;

struct ActivePut {
    job: String, nodes: Vec<String>, size: u64, next_n: u32, got: u64, last_part: Instant, giver_tx: Outbox,
}
struct StoreWaiter { giver_conn_id: u64, giver_tx: Outbox, job: String }
struct ActiveTake {
    job: String, taker_tx: Outbox, node_id: String, remaining_holders: Vec<String>, expected_n: u32, last_activity: Instant,
}

/// Live routing state for R19 sealed jobs. Never keeps job bytes.
#[derive(Default)]
pub struct JobHub {
    index: Mutex<JobIndex>,
    node_conns: Mutex<HashMap<String, (u64, Outbox)>>,
    device_conns: Mutex<HashMap<String, Vec<(u64, Outbox)>>>,
    active_puts: Mutex<HashMap<u64, ActivePut>>,
    store_waiters: Mutex<HashMap<(String, String), StoreWaiter>>,
    put_pending: Mutex<HashMap<(u64, String), usize>>,
    takes: Mutex<HashMap<u64, ActiveTake>>,
    next_req: AtomicU64,
    sweeper_started: AtomicBool,
}

impl JobHub {
    pub fn new() -> Self {
        Self { next_req: AtomicU64::new(1), ..Self::default() }
    }

    pub fn index_len(&self) -> usize { self.index.lock().map(|i| i.len()).unwrap_or(0) }

    pub fn ensure_sweeper(&self, state: &Arc<AppState>) {
        if self.sweeper_started.swap(true, Ordering::AcqRel) { return; }
        let weak = Arc::downgrade(state);
        tokio::spawn(async move {
            let mut ticker = tokio::time::interval(Duration::from_secs(1));
            ticker.tick().await;
            loop {
                ticker.tick().await;
                let Some(state) = weak.upgrade() else { break; };
                state.jobs.sweep_timeouts(Instant::now(), now_secs(), &state.registry);
            }
        });
    }

    pub fn on_device_welcome(&self, conn_id: u64, device: &str, tx: &Outbox) {
        if let Ok(mut devs) = self.device_conns.lock() {
            let list = devs.entry(device.to_string()).or_default();
            list.retain(|(cid, _)| *cid != conn_id);
            list.push((conn_id, tx.clone()));
        }
        let now = now_secs();
        let (jobs, dones) = self.index.lock().map(|mut idx| {
            idx.expire(now);
            (idx.list_for(device, now), idx.done_for_giver(device, now))
        }).unwrap_or_default();
        if !jobs.is_empty() { tx.send_json(&serde_json::json!({ "type": "jobs", "list": jobs })); }
        for done in dones { tx.send_json(&serde_json::json!({ "type": "job_done", "done": done })); }
    }

    pub fn register_node(&self, node_id: &str, conn_id: u64, tx: Outbox) {
        if let Ok(mut nodes) = self.node_conns.lock() { nodes.insert(node_id.to_string(), (conn_id, tx)); }
    }

    pub fn node_outbox(&self, node_id: &str) -> Option<Outbox> {
        self.node_conns.lock().ok()?.get(node_id).map(|(_, tx)| tx.clone())
    }

    pub fn on_node_gone(&self, node_id: &str, conn_id: u64, registry: &NodeRegistry) {
        let removed = self.node_conns.lock().is_ok_and(|mut nodes| {
            if nodes.get(node_id).is_some_and(|(cid, _)| *cid == conn_id) { nodes.remove(node_id); true } else { false }
        });
        if !removed { return; }
        if let Ok(mut idx) = self.index.lock() { idx.node_gone(node_id); }
        let failed: Vec<StoreWaiter> = self.store_waiters.lock().map(|mut ws| {
            let keys: Vec<(String, String)> = ws.keys().filter(|(nid, _)| nid == node_id).cloned().collect();
            keys.into_iter().filter_map(|k| ws.remove(&k)).collect()
        }).unwrap_or_default();
        for w in failed {
            send_job_no(&w.giver_tx, &w.job, "nodes");
            self.finish_waiter(w.giver_conn_id, &w.job);
        }
        let affected = self.drain_takes(|t| t.node_id == node_id);
        for take in affected { self.start_take_from(&take.job, &take.taker_tx, take.remaining_holders, registry); }
    }

    pub fn on_conn_close(&self, conn_id: u64, proved: Option<&str>, node_id: Option<&str>, registry: &NodeRegistry) {
        if let Some(dev) = proved {
            if let Ok(mut devs) = self.device_conns.lock() {
                if let Some(list) = devs.get_mut(dev) {
                    list.retain(|(cid, _)| *cid != conn_id);
                    if list.is_empty() { devs.remove(dev); }
                }
            }
        }
        if let Some(put) = self.active_puts.lock().ok().and_then(|mut m| m.remove(&conn_id)) { self.abort_put(put); }
        if let Some(nid) = node_id { self.on_node_gone(nid, conn_id, registry); }
    }

    #[allow(clippy::too_many_arguments)]
    pub fn on_job_put(
        &self, conn_id: u64, giver: &str, tx: &Outbox, job: String,
        to: Vec<String>, till: u64, size: u64, nodes: Vec<String>, registry: &NodeRegistry,
    ) {
        if !tx.room(64) || self.active_puts.lock().is_ok_and(|p| p.contains_key(&conn_id)) {
            send_job_no(tx, &job, "busy");
            return;
        }
        let node_txs = self.resolve_cache_nodes(&nodes, registry);
        if node_txs.len() != nodes.len() { send_job_no(tx, &job, "nodes"); return; }
        let Ok(store_text) = serde_json::to_string(&serde_json::json!({
            "type": "store", "job": job, "to": to, "till": till, "size": size, "giver": giver,
        })) else { send_job_no(tx, &job, "invalid"); return; };
        if node_txs.iter().any(|(_, ntx)| !ntx.room(store_text.len())) { send_job_no(tx, &job, "busy"); return; }
        let Ok(mut idx) = self.index.lock() else { send_job_no(tx, &job, "busy"); return; };
        if let Err(why) = idx.check_put(giver, &job, &to, till, size, &nodes, now_secs()) {
            send_job_no(tx, &job, why);
            return;
        }
        idx.insert_job(giver, &job, to, till, size);
        drop(idx);
        for (_, ntx) in &node_txs { ntx.send_text(store_text.clone()); }
        if let Ok(mut puts) = self.active_puts.lock() {
            puts.insert(conn_id, ActivePut {
                job: job.clone(), nodes, size, next_n: 0, got: 0, last_part: Instant::now(), giver_tx: tx.clone(),
            });
        }
        tx.send_json(&serde_json::json!({ "type": "job_go", "job": job }));
    }

    pub fn on_job_part(&self, conn_id: u64, tx: &Outbox, job: &str, n: u32, data: &str) {
        let Some(part_len) = base64_decoded_len(data) else { self.fail_put(conn_id, tx, job, "invalid"); return; };
        if part_len == 0 || part_len > MAX_PART_BYTES || data.len() > MAX_PART_BASE64_LEN {
            self.fail_put(conn_id, tx, job, "invalid");
            return;
        }
        let nodes = {
            let Ok(mut puts) = self.active_puts.lock() else { send_job_no(tx, job, "busy"); return; };
            let Some(put) = puts.get_mut(&conn_id) else { send_job_no(tx, job, "invalid"); return; };
            if put.job != job || n != put.next_n || put.got.saturating_add(part_len as u64) > put.size {
                let put = puts.remove(&conn_id).expect("put present");
                drop(puts);
                self.abort_put(put);
                send_job_no(tx, job, "invalid");
                return;
            }
            put.next_n = put.next_n.saturating_add(1);
            put.got = put.got.saturating_add(part_len as u64);
            put.last_part = Instant::now();
            put.nodes.clone()
        };
        let Ok(part_text) = serde_json::to_string(&serde_json::json!({
            "type": "store_part", "job": job, "n": n, "data": data,
        })) else { self.fail_put(conn_id, tx, job, "invalid"); return; };
        let txs = self.connected_nodes(&nodes);
        if txs.iter().any(|(_, ntx)| !ntx.room(part_text.len())) { self.fail_put(conn_id, tx, job, "busy"); return; }
        for (_, ntx) in txs { ntx.send_text(part_text.clone()); }
    }

    pub fn on_job_end(&self, conn_id: u64, tx: &Outbox, job: &str) {
        let Some(put) = self.active_puts.lock().ok().and_then(|mut p| p.remove(&conn_id)) else {
            send_job_no(tx, job, "invalid");
            return;
        };
        if put.job != job || put.got != put.size {
            self.abort_put(put);
            send_job_no(tx, job, "invalid");
            return;
        }
        let live = self.connected_nodes(&put.nodes);
        let live_ids: HashSet<String> = live.iter().map(|(id, _)| id.clone()).collect();
        for nid in &put.nodes { if !live_ids.contains(nid) { send_job_no(tx, &put.job, "nodes"); } }
        if live.is_empty() {
            if let Ok(mut idx) = self.index.lock() { idx.drop_if_empty(&put.job); }
            return;
        }
        if let Ok(mut pending) = self.put_pending.lock() { pending.insert((conn_id, put.job.clone()), live.len()); }
        if let Ok(mut waiters) = self.store_waiters.lock() {
            for (nid, _) in &live {
                waiters.insert((nid.clone(), put.job.clone()), StoreWaiter {
                    giver_conn_id: conn_id, giver_tx: put.giver_tx.clone(), job: put.job.clone(),
                });
            }
        }
        let end_msg = serde_json::json!({ "type": "store_end", "job": put.job });
        for (_, ntx) in live { ntx.send_json(&end_msg); }
    }

    pub fn on_stored(&self, node_id: &str, job: &str) {
        let Some(waiter) = self.take_waiter(node_id, job) else { return; };
        let (added, notify) = self.index.lock().map(|mut idx| {
            let added = idx.add_holder(job, node_id);
            let notify = added.then(|| idx.get(job)).flatten().filter(|j| j.holders.len() == 1).map(|j| (j.to.clone(), j.size));
            (added, notify)
        }).unwrap_or((false, None));
        if added {
            waiter.giver_tx.send_json(&serde_json::json!({ "type": "job_kept", "job": job, "node_id": node_id }));
            if let Some((to, size)) = notify { self.notify_recipients(&to, job, size); }
        } else {
            send_job_no(&waiter.giver_tx, job, "nodes");
        }
        self.finish_waiter(waiter.giver_conn_id, job);
    }

    pub fn on_store_no(&self, node_id: &str, job: &str, why: &str) {
        let Some(waiter) = self.take_waiter(node_id, job) else { return; };
        let safe_why = match why { "full" | "limit" | "off" => why, _ => "nodes" };
        send_job_no(&waiter.giver_tx, job, safe_why);
        self.finish_waiter(waiter.giver_conn_id, job);
    }

    pub fn on_holding(&self, node_id: &str, tx: &Outbox, jobs: Vec<HoldingItem>) {
        let Ok(mut idx) = self.index.lock() else { return; };
        for job in idx.holding(node_id, jobs, now_secs()) {
            tx.send_json(&serde_json::json!({ "type": "drop", "job": job }));
        }
    }

    pub fn on_job_get(&self, device: &str, tx: &Outbox, job: &str, registry: &NodeRegistry) {
        let Some(holders) = self.index.lock().ok().and_then(|idx| idx.holders_for(job, device, now_secs())) else {
            tx.send_json(&serde_json::json!({ "type": "job_data", "job": job, "gone": true }));
            return;
        };
        self.start_take_from(job, tx, holders, registry);
    }

    #[allow(clippy::too_many_arguments)]
    pub async fn on_fetched(
        &self, node_id: &str, req: u64, n: u32, data: Option<String>, last: bool, gone: bool, registry: &NodeRegistry,
    ) {
        let Some(mut take) = self.takes.lock().ok().and_then(|mut ts| ts.remove(&req)) else { return; };
        if take.node_id != node_id {
            if let Ok(mut ts) = self.takes.lock() { ts.insert(req, take); }
            return;
        }
        if gone || n != take.expected_n || data.as_ref().is_none_or(|d| d.len() > MAX_PART_BASE64_LEN) {
            self.start_take_from(&take.job, &take.taker_tx, take.remaining_holders, registry);
            return;
        }
        let Ok(frame) = serde_json::to_string(&serde_json::json!({
            "type": "job_data", "job": take.job, "n": n, "data": data.expect("checked some"), "last": last,
        })) else {
            self.start_take_from(&take.job, &take.taker_tx, take.remaining_holders, registry);
            return;
        };
        if !wait_for_room(&take.taker_tx, frame.len()).await || !take.taker_tx.send_text(frame) { return; }
        if !last {
            take.expected_n = take.expected_n.saturating_add(1);
            take.last_activity = Instant::now();
            if let Ok(mut ts) = self.takes.lock() { ts.insert(req, take); }
        }
    }

    pub fn on_job_done(&self, tx: &Outbox, done: DoneReceipt) {
        let Some(at_str) = done.at_string() else { tx.send_err("invalid done"); return; };
        if !identity::verify_done(&done.job, &done.by, &done.key, &at_str, &done.sig) {
            tx.send_err("invalid done");
            return;
        }
        let Ok(mut idx) = self.index.lock() else { return; };
        match idx.finish(done.clone(), now_secs()) {
            FinishResult::NotAllowed => tx.send_err("not allowed"),
            FinishResult::AlreadyDone => {}
            FinishResult::Done(fin) => {
                drop(idx);
                let drop_msg = serde_json::json!({ "type": "drop", "job": done.job });
                for (_, ntx) in self.connected_nodes(&fin.holders) { ntx.send_json(&drop_msg); }
                if let Some(giver) = fin.giver {
                    let msg = serde_json::json!({ "type": "job_done", "done": done });
                    if let Ok(devs) = self.device_conns.lock() {
                        if let Some(conns) = devs.get(&giver) { for (_, dtx) in conns { dtx.send_json(&msg); } }
                    }
                }
            }
        }
    }

    /// Expire idle puts, silent takes, and expired index entries.
    pub fn sweep_timeouts(&self, mono_now: Instant, wall_now: u64, registry: &NodeRegistry) {
        if let Ok(mut idx) = self.index.lock() { idx.expire(wall_now); }
        let stale_puts: Vec<ActivePut> = self.active_puts.lock().map(|mut puts| {
            let ids: Vec<u64> = puts.iter().filter(|(_, p)| mono_now.duration_since(p.last_part) >= PUT_IDLE_TIMEOUT).map(|(c, _)| *c).collect();
            ids.into_iter().filter_map(|c| puts.remove(&c)).collect()
        }).unwrap_or_default();
        for put in stale_puts {
            let (tx, job) = (put.giver_tx.clone(), put.job.clone());
            self.abort_put(put);
            send_job_no(&tx, &job, "invalid");
        }
        let stale_takes = self.drain_takes(|t| mono_now.duration_since(t.last_activity) >= TAKE_IDLE_TIMEOUT);
        for take in stale_takes { self.start_take_from(&take.job, &take.taker_tx, take.remaining_holders, registry); }
    }

    fn start_take_from(&self, job: &str, taker_tx: &Outbox, holders: Vec<String>, registry: &NodeRegistry) {
        let live = self.connected_nodes(&holders);
        let live_ids: Vec<String> = live.iter().map(|(id, _)| id.clone()).collect();
        let chosen = registry.best_cache_holder(&live_ids).or_else(|| live_ids.first().cloned());
        let Some((node_id, ntx)) = chosen.and_then(|cid| live.into_iter().find(|(id, _)| id == &cid)) else {
            taker_tx.send_json(&serde_json::json!({ "type": "job_data", "job": job, "gone": true }));
            return;
        };
        let remaining_holders: Vec<String> = holders.into_iter().filter(|id| id != &node_id).collect();
        let req = self.next_req.fetch_add(1, Ordering::Relaxed);
        if let Ok(mut ts) = self.takes.lock() {
            ts.insert(req, ActiveTake {
                job: job.to_string(), taker_tx: taker_tx.clone(), node_id, remaining_holders, expected_n: 0, last_activity: Instant::now(),
            });
        }
        ntx.send_json(&serde_json::json!({ "type": "fetch", "job": job, "req": req }));
    }

    fn drain_takes<F: Fn(&ActiveTake) -> bool>(&self, pred: F) -> Vec<ActiveTake> {
        self.takes.lock().map(|mut ts| {
            let ids: Vec<u64> = ts.iter().filter(|(_, t)| pred(t)).map(|(r, _)| *r).collect();
            ids.into_iter().filter_map(|r| ts.remove(&r)).collect()
        }).unwrap_or_default()
    }

    fn take_waiter(&self, node_id: &str, job: &str) -> Option<StoreWaiter> {
        self.store_waiters.lock().ok()?.remove(&(node_id.to_string(), job.to_string()))
    }

    fn finish_waiter(&self, giver_conn_id: u64, job: &str) {
        let done = self.put_pending.lock().is_ok_and(|mut p| {
            let key = (giver_conn_id, job.to_string());
            let Some(left) = p.get_mut(&key) else { return false; };
            *left = left.saturating_sub(1);
            if *left == 0 { p.remove(&key); true } else { false }
        });
        if done {
            if let Ok(mut idx) = self.index.lock() { idx.drop_if_empty(job); }
        }
    }

    fn fail_put(&self, conn_id: u64, tx: &Outbox, job: &str, why: &str) {
        if let Some(put) = self.active_puts.lock().ok().and_then(|mut p| p.remove(&conn_id)) { self.abort_put(put); }
        send_job_no(tx, job, why);
    }

    fn abort_put(&self, put: ActivePut) {
        let msg = serde_json::json!({ "type": "store_end", "job": put.job, "bad": true });
        for (_, ntx) in self.connected_nodes(&put.nodes) { ntx.send_json(&msg); }
        if let Ok(mut idx) = self.index.lock() { idx.drop_if_empty(&put.job); }
    }

    fn resolve_cache_nodes(&self, ids: &[String], registry: &NodeRegistry) -> Vec<(String, Outbox)> {
        let Ok(nodes) = self.node_conns.lock() else { return Vec::new(); };
        ids.iter().filter_map(|id| {
            registry.is_listed_cache(id).then(|| nodes.get(id).map(|(_, tx)| (id.clone(), tx.clone()))).flatten()
        }).collect()
    }

    fn connected_nodes(&self, ids: &[String]) -> Vec<(String, Outbox)> {
        let Ok(nodes) = self.node_conns.lock() else { return Vec::new(); };
        ids.iter().filter_map(|id| nodes.get(id).map(|(_, tx)| (id.clone(), tx.clone()))).collect()
    }

    fn notify_recipients(&self, to: &[String], job: &str, size: u64) {
        let msg = serde_json::json!({ "type": "jobs", "list": [JobSummary { job: job.to_string(), size }] });
        if let Ok(devs) = self.device_conns.lock() {
            for dev in to {
                if let Some(conns) = devs.get(dev) { for (_, dtx) in conns { dtx.send_json(&msg); } }
            }
        }
    }
}

fn send_job_no(tx: &Outbox, job: &str, why: &str) {
    tx.send_json(&serde_json::json!({ "type": "job_no", "job": job, "why": why }));
}

/// Compute decoded byte length of standard padded base64 without decoding it.
pub fn base64_decoded_len(s: &str) -> Option<usize> {
    let b = s.as_bytes();
    if b.is_empty() || b.len() % 4 != 0 { return None; }
    let pad = if b.ends_with(b"==") { 2 } else if b.ends_with(b"=") { 1 } else { 0 };
    if !b[..b.len() - pad].iter().all(|c| c.is_ascii_alphanumeric() || *c == b'+' || *c == b'/') { return None; }
    Some((b.len() / 4) * 3 - pad)
}

async fn wait_for_room(tx: &Outbox, len: usize) -> bool {
    let deadline = Instant::now() + TAKE_ROOM_WAIT;
    while !tx.room(len) {
        if tx.is_closed() || Instant::now() >= deadline { return false; }
        tokio::time::sleep(TAKE_ROOM_POLL).await;
    }
    !tx.is_closed()
}
