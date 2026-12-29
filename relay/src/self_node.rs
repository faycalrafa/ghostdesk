use std::sync::atomic::Ordering;
use std::sync::Arc;

use serde_json::Value;
use tokio::sync::{mpsc, watch};

use crate::cache_node::CacheNode;
use crate::config::Mode;
use crate::registry::NodeRegistration;
use crate::signal_msg::{HoldingItem, Outbox};
use crate::AppState;

/// List a `MODE=all` server itself, without a challenge: as a relay when its public address is
/// known, as a caching node when it has a cache.
pub fn register_self(state: &AppState, has_cache: bool) -> bool {
    let config = &state.config;
    if config.mode != Mode::All {
        return false;
    }
    let mut capabilities = Vec::new();
    let mut endpoint = String::new();
    if let Some(ip) = config.node_public_ip {
        capabilities.push("stun".to_string());
        if !config.turn_secrets().is_empty() {
            capabilities.push("turn".to_string());
        }
        endpoint = format!("{ip}:{}", config.stun_port);
    }
    if has_cache {
        capabilities.push("cache_node".to_string());
    }
    if capabilities.is_empty() {
        return false;
    }
    let listed = state.registry.upsert(
        NodeRegistration {
            node_id: config.node_id.clone(),
            endpoint,
            region: config.node_region.clone(),
            lat: config.node_lat,
            lon: config.node_lon,
            capabilities,
            active_allocations: 0,
            latency_hint_ms: Some(0),
            turn_secret: config.relays_itself().then(|| config.session_secret.clone()),
        },
        0,
        Some(300),
    );
    if let Err(why) = listed {
        state.logs.warn("main", format!("this server cannot list itself: {why}"));
        return false;
    }
    if config.node_public_ip.is_some() {
        state.registry.set_listed(&config.node_id, "relay", true, 100);
    }
    if has_cache {
        state.registry.set_listed(&config.node_id, "cache", true, 100);
    }
    true
}

/// The master's own cache, as a node without a connection.
pub fn spawn_local_cache_node(
    state: Arc<AppState>,
    node: Arc<CacheNode>,
    mut shutdown: watch::Receiver<bool>,
) -> tokio::task::JoinHandle<()> {
    let (in_tx, mut in_rx) = mpsc::unbounded_channel::<String>();
    let outbox = Outbox::new(in_tx);
    let node_id = state.config.node_id.clone();
    state.jobs.register_node(&node_id, 0, outbox.clone());
    for batch in node.holding_batches() {
        if let Some(jobs_val) = batch.get("jobs").cloned() {
            if let Ok(items) = serde_json::from_value::<Vec<HoldingItem>>(jobs_val) {
                state.jobs.on_holding(&node_id, &outbox, items);
            }
        }
    }
    tokio::spawn(async move {
        loop {
            tokio::select! {
                Some(raw) = in_rx.recv() => {
                    // No connection writes these out, so what was read is what leaves the queue.
                    let _ = outbox.queued.fetch_update(Ordering::AcqRel, Ordering::Acquire, |v| Some(v.saturating_sub(raw.len())));
                    let Ok(msg) = serde_json::from_str::<Value>(&raw) else { continue };
                    for reply in node.handle(&msg) {
                        dispatch_local_reply(&state, &node_id, reply).await;
                    }
                }
                _ = shutdown.changed() => break,
            }
        }
    })
}

async fn dispatch_local_reply(state: &AppState, node_id: &str, reply: Value) {
    let Some(kind) = reply.get("type").and_then(Value::as_str) else {
        return;
    };
    match kind {
        "stored" => {
            if let Some(job) = reply.get("job").and_then(Value::as_str) {
                state.jobs.on_stored(node_id, job);
            }
        }
        "probe_ok" => {
            if let (Some(n), Some(from)) = (
                reply.get("n").and_then(Value::as_u64).and_then(|n| u32::try_from(n).ok()),
                reply.get("from").and_then(Value::as_u64),
            ) {
                state.distance.answer(node_id, from, n);
            }
        }
        "store_no" => {
            if let (Some(job), Some(why)) = (
                reply.get("job").and_then(Value::as_str),
                reply.get("why").and_then(Value::as_str),
            ) {
                state.jobs.on_store_no(node_id, job, why);
            }
        }
        "fetched" => {
            let Some(req) = reply.get("req").and_then(Value::as_u64) else {
                return;
            };
            let n = reply.get("n").and_then(Value::as_u64).unwrap_or(0) as u32;
            let data = reply.get("data").and_then(Value::as_str).map(ToString::to_string);
            let last = reply.get("last").and_then(Value::as_bool).unwrap_or(false);
            let gone = reply.get("gone").and_then(Value::as_bool).unwrap_or(false);
            state
                .jobs
                .on_fetched(node_id, req, n, data, last, gone, &state.registry)
                .await;
        }
        _ => {}
    }
}
