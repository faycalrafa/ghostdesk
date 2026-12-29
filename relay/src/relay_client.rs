use std::collections::HashSet;
use std::sync::atomic::Ordering;
use std::sync::{Arc, Mutex};
use std::time::Duration;

use futures_util::{SinkExt, StreamExt};
use serde_json::{json, Value};
use tokio::sync::{mpsc, watch, Notify};
use tokio_tungstenite::tungstenite::Message;

use crate::cache_node::CacheNode;
use crate::config::Config;
use crate::logbuf::{now_secs, LogBuffer};
use crate::metrics::Metrics;
use crate::turn::TurnHooks;

const CHALLENGE_WAIT: Duration = Duration::from_millis(2200);
const CACHE_SWEEP_SECS: u64 = 60;

/// Legacy wrapper without TurnHooks or disk cache.
pub async fn run_relay_heartbeat_client(
    config: Arc<Config>,
    metrics: Arc<Metrics>,
    logs: Arc<LogBuffer>,
    shutdown: watch::Receiver<bool>,
) {
    let (seen_tx, seen_rx) = mpsc::channel(16);
    let hooks = Arc::new(TurnHooks::new(seen_tx));
    run_relay_client(config, metrics, logs, hooks, seen_rx, None, shutdown).await;
}

/// Connects a `MODE=relay` node to `SIGNAL_URL`, handles R17 challenges and R19 cache messages,
/// reports `holding` after `registered`, and honours `evicted` `retry_after` backoff.
pub async fn run_relay_client(
    config: Arc<Config>,
    metrics: Arc<Metrics>,
    logs: Arc<LogBuffer>,
    turn_hooks: Arc<TurnHooks>,
    mut seen_rx: mpsc::Receiver<[u8; 12]>,
    cache: Option<Arc<CacheNode>>,
    mut shutdown: watch::Receiver<bool>,
) {
    let Some(signal_url) = config.signal_url.clone() else {
        logs.error("relay-client", "SIGNAL_URL missing; heartbeat disabled");
        return;
    };

    let is_wss = signal_url.trim().to_ascii_lowercase().starts_with("wss://");
    if !is_wss {
        logs.warn(
            "relay-client",
            "SIGNAL_URL is not wss://; omitting turn capability and turn_secret",
        );
    }

    let endpoint = format!(
        "{}:{}",
        config
            .node_public_ip
            .map(|ip| ip.to_string())
            .unwrap_or_else(|| "0.0.0.0".to_string()),
        config.stun_port
    );

    let mut capabilities = vec!["stun".to_string()];
    if is_wss {
        capabilities.push("turn".to_string());
    }
    if cache.is_some() {
        capabilities.push("cache_node".to_string());
    }

    let seen_txns: Arc<Mutex<HashSet<[u8; 12]>>> = Arc::new(Mutex::new(HashSet::new()));
    let seen_notify = Arc::new(Notify::new());

    let mut backoff = Duration::from_secs(1);
    let max_backoff = Duration::from_secs(30);

    loop {
        if *shutdown.borrow() {
            break;
        }
        logs.info("relay-client", format!("connecting to {signal_url}"));

        let mut next_wait: Option<Duration> = None;

        match tokio_tungstenite::connect_async(&signal_url).await {
            Ok((ws, _)) => {
                backoff = Duration::from_secs(1);
                logs.info("relay-client", "connected to signaling server");
                let (mut sink, mut stream) = ws.split();

                let mut register_msg = json!({
                    "type": "register",
                    "node_id": config.node_id,
                    "endpoint": endpoint,
                    "region": config.node_region,
                    "lat": config.node_lat,
                    "lon": config.node_lon,
                    "capabilities": capabilities,
                    "active_allocations": metrics.turn_allocations_active.load(Ordering::Relaxed),
                });
                if let Some(tok) = config.signal_auth_token.as_deref() {
                    register_msg["auth_token"] = Value::String(tok.to_string());
                }
                if is_wss {
                    register_msg["turn_secret"] = Value::String(config.session_secret.clone());
                }
                if sink
                    .send(Message::Text(register_msg.to_string().into()))
                    .await
                    .is_err()
                {
                    metrics.inc_error();
                    logs.warn("relay-client", "failed sending register message");
                    continue;
                }

                let (reply_tx, mut reply_rx) = mpsc::unbounded_channel::<String>();
                let mut hb_tick =
                    tokio::time::interval(Duration::from_secs(config.heartbeat_interval_secs));
                hb_tick.tick().await;
                let mut sweep_tick = tokio::time::interval(Duration::from_secs(CACHE_SWEEP_SECS));
                sweep_tick.tick().await;

                loop {
                    tokio::select! {
                        Some(txn) = seen_rx.recv() => {
                            if let Ok(mut set) = seen_txns.lock() {
                                set.insert(txn);
                            }
                            seen_notify.notify_waiters();
                        }
                        Some(out_text) = reply_rx.recv() => {
                            if sink.send(Message::Text(out_text.into())).await.is_err() {
                                logs.warn("relay-client", "reply send failed; reconnecting");
                                break;
                            }
                        }
                        _ = hb_tick.tick() => {
                            let mut hb = json!({
                                "type": "heartbeat",
                                "node_id": config.node_id,
                                "active_allocations": metrics.turn_allocations_active.load(Ordering::Relaxed),
                            });
                            if let Some(tok) = config.signal_auth_token.as_deref() {
                                hb["auth_token"] = Value::String(tok.to_string());
                            }
                            if sink.send(Message::Text(hb.to_string().into())).await.is_err() {
                                logs.warn("relay-client", "heartbeat send failed; reconnecting");
                                break;
                            }
                        }
                        _ = sweep_tick.tick() => {
                            if let Some(c) = cache.as_ref() {
                                c.sweep(now_secs());
                            }
                        }
                        frame = stream.next() => {
                            match frame {
                                Some(Ok(Message::Text(text))) => {
                                    if let Some(wait) = handle_server_text(
                                        &text,
                                        &cache,
                                        &turn_hooks,
                                        &seen_txns,
                                        &seen_notify,
                                        &reply_tx,
                                        &logs,
                                    ) {
                                        next_wait = Some(wait);
                                        break;
                                    }
                                }
                                Some(Ok(Message::Close(_))) | None => {
                                    logs.warn("relay-client", "signaling connection closed");
                                    break;
                                }
                                Some(Err(e)) => {
                                    metrics.inc_error();
                                    logs.warn("relay-client", format!("signaling read error: {e}"));
                                    break;
                                }
                                _ => {}
                            }
                        }
                        _ = shutdown.changed() => {
                            let mut unreg = json!({
                                "type": "unregister",
                                "node_id": config.node_id,
                            });
                            if let Some(tok) = config.signal_auth_token.as_deref() {
                                unreg["auth_token"] = Value::String(tok.to_string());
                            }
                            let _ = sink.send(Message::Text(unreg.to_string().into())).await;
                            let _ = sink.close().await;
                            logs.info("relay-client", "unregistered and disconnected cleanly");
                            return;
                        }
                    }
                }
            }
            Err(e) => {
                metrics.inc_error();
                logs.warn(
                    "relay-client",
                    format!("connect failed ({e}); retrying in {}s", backoff.as_secs()),
                );
            }
        }

        let sleep_for = match next_wait {
            Some(wait) => {
                backoff = Duration::from_secs(1);
                wait
            }
            None => {
                let d = backoff;
                backoff = (backoff * 2).min(max_backoff);
                d
            }
        };
        tokio::select! {
            _ = tokio::time::sleep(sleep_for) => {}
            _ = shutdown.changed() => break,
        }
    }
}

fn handle_server_text(
    text: &str,
    cache: &Option<Arc<CacheNode>>,
    turn_hooks: &Arc<TurnHooks>,
    seen_txns: &Arc<Mutex<HashSet<[u8; 12]>>>,
    seen_notify: &Arc<Notify>,
    reply_tx: &mpsc::UnboundedSender<String>,
    logs: &LogBuffer,
) -> Option<Duration> {
    let Ok(val) = serde_json::from_str::<Value>(text) else {
        return None;
    };
    let kind = val.get("type").and_then(Value::as_str)?;
    match kind {
        "registered" => {
            if let Some(c) = cache.as_ref() {
                for batch in c.holding_batches() {
                    let _ = reply_tx.send(batch.to_string());
                }
            }
        }
        "evicted" => {
            let class = val.get("class").and_then(Value::as_str).unwrap_or("unknown");
            let wait_secs = val
                .get("retry_after")
                .and_then(Value::as_u64)
                .unwrap_or(60)
                .max(1);
            logs.warn(
                "relay-client",
                format!("evicted ({class}); waiting {wait_secs}s before reconnect"),
            );
            return Some(Duration::from_secs(wait_secs));
        }
        "challenge" => {
            handle_challenge(&val, cache, turn_hooks, seen_txns, seen_notify, reply_tx);
        }
        "store" | "store_part" | "store_end" | "fetch" | "drop" | "probe" => {
            if let Some(c) = cache.as_ref() {
                for reply in c.handle(&val) {
                    let _ = reply_tx.send(reply.to_string());
                }
            } else if kind == "store_end" {
                if let Some(job) = val.get("job").and_then(Value::as_str) {
                    let msg = json!({ "type": "store_no", "job": job, "why": "off" });
                    let _ = reply_tx.send(msg.to_string());
                }
            } else if kind == "fetch" {
                if let (Some(job), Some(req)) = (
                    val.get("job").and_then(Value::as_str),
                    val.get("req").and_then(Value::as_u64),
                ) {
                    let msg = json!({ "type": "fetched", "job": job, "req": req, "gone": true });
                    let _ = reply_tx.send(msg.to_string());
                }
            }
        }
        _ => {}
    }
    None
}

fn handle_challenge(
    val: &Value,
    cache: &Option<Arc<CacheNode>>,
    turn_hooks: &Arc<TurnHooks>,
    seen_txns: &Arc<Mutex<HashSet<[u8; 12]>>>,
    seen_notify: &Arc<Notify>,
    reply_tx: &mpsc::UnboundedSender<String>,
) {
    let Some(id) = val.get("id").and_then(Value::as_str).map(ToString::to_string) else {
        return;
    };
    let sha = cache.as_ref().and_then(|c| c.handle_challenge_cache(val));
    let txn_opt = val
        .get("txn")
        .and_then(Value::as_str)
        .and_then(parse_txn_hex);

    let Some(txn) = txn_opt else {
        let mut msg = json!({ "type": "challenge_ok", "id": id, "seen": false });
        if let Some(h) = sha {
            msg["sha"] = Value::String(h);
        }
        let _ = reply_tx.send(msg.to_string());
        return;
    };

    turn_hooks.expect(txn);
    let txns = Arc::clone(seen_txns);
    let notify = Arc::clone(seen_notify);
    let out = reply_tx.clone();
    tokio::spawn(async move {
        let seen = wait_for_txn(&txns, &notify, txn, CHALLENGE_WAIT).await;
        let mut msg = json!({ "type": "challenge_ok", "id": id, "seen": seen });
        if let Some(h) = sha {
            msg["sha"] = Value::String(h);
        }
        let _ = out.send(msg.to_string());
    });
}

async fn wait_for_txn(
    seen_txns: &Mutex<HashSet<[u8; 12]>>,
    notify: &Notify,
    txn: [u8; 12],
    timeout: Duration,
) -> bool {
    let deadline = tokio::time::Instant::now() + timeout;
    loop {
        if seen_txns.lock().is_ok_and(|mut s| s.remove(&txn)) {
            return true;
        }
        let notified = notify.notified();
        let rem = deadline.saturating_duration_since(tokio::time::Instant::now());
        if rem.is_zero() {
            return seen_txns.lock().is_ok_and(|mut s| s.remove(&txn));
        }
        if tokio::time::timeout(rem, notified).await.is_err() {
            return seen_txns.lock().is_ok_and(|mut s| s.remove(&txn));
        }
    }
}

fn parse_txn_hex(s: &str) -> Option<[u8; 12]> {
    if s.len() != 24 {
        return None;
    }
    let mut out = [0u8; 12];
    for (i, byte) in out.iter_mut().enumerate() {
        *byte = u8::from_str_radix(&s[i * 2..i * 2 + 2], 16).ok()?;
    }
    Some(out)
}
