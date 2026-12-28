use std::collections::HashMap;
use std::sync::Arc;

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{Query, State};
use axum::response::IntoResponse;
use axum::Json;
use futures_util::{SinkExt, StreamExt};
use serde::{Deserialize, Serialize};
use tokio::sync::{mpsc, RwLock};

use crate::config::ct_eq_secret;
use crate::registry::NodeRegistration;
use crate::AppState;

const MAX_WS_MESSAGE_BYTES: usize = 64 * 1024;

pub type PeerMap = RwLock<HashMap<String, mpsc::UnboundedSender<String>>>;

#[derive(Debug, Deserialize)]
pub struct DiscoverQuery {
    pub lat: Option<f64>,
    pub lon: Option<f64>,
    pub region: Option<String>,
    pub limit: Option<usize>,
}

#[derive(Debug, Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
enum ClientMsg {
    Register {
        node_id: String,
        endpoint: String,
        #[serde(default)]
        region: Option<String>,
        #[serde(default)]
        lat: Option<f64>,
        #[serde(default)]
        lon: Option<f64>,
        #[serde(default)]
        capabilities: Vec<String>,
        #[serde(default)]
        active_allocations: u64,
        #[serde(default)]
        latency_hint_ms: Option<u32>,
        #[serde(default)]
        auth_token: Option<String>,
    },
    Heartbeat {
        node_id: String,
        #[serde(default)]
        active_allocations: Option<u64>,
        #[serde(default)]
        latency_hint_ms: Option<u32>,
        #[serde(default)]
        auth_token: Option<String>,
    },
    Unregister {
        node_id: String,
        #[serde(default)]
        auth_token: Option<String>,
    },
    Discover {
        #[serde(default)]
        lat: Option<f64>,
        #[serde(default)]
        lon: Option<f64>,
        #[serde(default)]
        region: Option<String>,
        #[serde(default)]
        limit: Option<usize>,
    },
    Join {
        peer_id: String,
    },
    Signal {
        to: String,
        payload: serde_json::Value,
    },
    Ping,
}

#[derive(Debug, Serialize)]
struct OkMsg<'a> {
    #[serde(rename = "type")]
    kind: &'a str,
    #[serde(skip_serializing_if = "Option::is_none")]
    node_id: Option<&'a str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    peer_id: Option<&'a str>,
}

#[derive(Debug, Serialize)]
struct ErrMsg<'a> {
    #[serde(rename = "type")]
    kind: &'static str,
    error: &'a str,
}

pub async fn healthz_handler(State(state): State<Arc<AppState>>) -> impl IntoResponse {
    let body = serde_json::json!({
        "status": "ok",
        "mode": state.config.mode.as_str(),
        "version": env!("CARGO_PKG_VERSION"),
        "active_nodes": state.registry.count_active(),
    });
    Json(body)
}

pub async fn discover_handler(
    State(state): State<Arc<AppState>>,
    Query(q): Query<DiscoverQuery>,
) -> impl IntoResponse {
    let result = state
        .registry
        .match_candidates(q.lat, q.lon, q.region.as_deref(), q.limit);
    Json(result)
}

pub async fn ws_handler(
    ws: WebSocketUpgrade,
    State(state): State<Arc<AppState>>,
) -> impl IntoResponse {
    ws.max_message_size(MAX_WS_MESSAGE_BYTES)
        .max_frame_size(MAX_WS_MESSAGE_BYTES)
        .on_upgrade(move |socket| handle_ws(socket, state))
}

async fn handle_ws(socket: WebSocket, state: Arc<AppState>) {
    state.metrics.ws_opened();
    let (mut sender, mut receiver) = socket.split();
    let (tx, mut rx) = mpsc::unbounded_channel::<String>();

    let writer = tokio::spawn(async move {
        while let Some(text) = rx.recv().await {
            if sender.send(Message::Text(text.into())).await.is_err() {
                break;
            }
        }
    });

    let mut bound_node_id: Option<String> = None;
    let mut bound_peer_id: Option<String> = None;

    while let Some(Ok(frame)) = receiver.next().await {
        let text = match frame {
            Message::Text(t) => t.to_string(),
            Message::Close(_) => break,
            Message::Ping(_) | Message::Pong(_) => continue,
            Message::Binary(_) => continue,
        };
        if text.len() > MAX_WS_MESSAGE_BYTES {
            send_err(&tx, "message too large");
            continue;
        }
        state.metrics.inc_ws_message();

        let msg: ClientMsg = match serde_json::from_str(&text) {
            Ok(m) => m,
            Err(_) => {
                send_err(&tx, "invalid json message");
                continue;
            }
        };

        match msg {
            ClientMsg::Register {
                node_id,
                endpoint,
                region,
                lat,
                lon,
                capabilities,
                active_allocations,
                latency_hint_ms,
                auth_token,
            } => {
                if !check_signal_token(&state, auth_token.as_deref()) {
                    state.metrics.inc_auth_failure();
                    state
                        .logs
                        .warn("signal", "node register rejected: bad signal auth token");
                    send_err(&tx, "unauthorized");
                    continue;
                }
                let reg = NodeRegistration {
                    node_id: node_id.clone(),
                    endpoint,
                    region: region.unwrap_or_else(|| "default".to_string()),
                    lat,
                    lon,
                    capabilities,
                    active_allocations,
                    latency_hint_ms,
                };
                if state.registry.upsert(reg, None) {
                    bound_node_id = Some(node_id.clone());
                    state
                        .logs
                        .info("signal", format!("node registered: {node_id}"));
                    send_json(
                        &tx,
                        &OkMsg {
                            kind: "registered",
                            node_id: Some(&node_id),
                            peer_id: None,
                        },
                    );
                } else {
                    send_err(&tx, "invalid node_id or endpoint (expected ip:port)");
                }
            }
            ClientMsg::Heartbeat {
                node_id,
                active_allocations,
                latency_hint_ms,
                auth_token,
            } => {
                if !check_signal_token(&state, auth_token.as_deref()) {
                    state.metrics.inc_auth_failure();
                    send_err(&tx, "unauthorized");
                    continue;
                }
                if state
                    .registry
                    .heartbeat(&node_id, active_allocations, latency_hint_ms)
                {
                    send_json(
                        &tx,
                        &OkMsg {
                            kind: "heartbeat_ack",
                            node_id: Some(&node_id),
                            peer_id: None,
                        },
                    );
                } else {
                    send_err(&tx, "node not registered");
                }
            }
            ClientMsg::Unregister {
                node_id,
                auth_token,
            } => {
                if !check_signal_token(&state, auth_token.as_deref()) {
                    state.metrics.inc_auth_failure();
                    send_err(&tx, "unauthorized");
                    continue;
                }
                state.registry.remove(&node_id);
                if bound_node_id.as_deref() == Some(node_id.as_str()) {
                    bound_node_id = None;
                }
                state
                    .logs
                    .info("signal", format!("node unregistered: {node_id}"));
            }
            ClientMsg::Discover {
                lat,
                lon,
                region,
                limit,
            } => {
                let res = state
                    .registry
                    .match_candidates(lat, lon, region.as_deref(), limit);
                let out = serde_json::json!({
                    "type": "candidates",
                    "endpoints": res.endpoints,
                    "nodes": res.nodes,
                });
                send_json(&tx, &out);
            }
            ClientMsg::Join { peer_id } => {
                let id = peer_id.trim().to_string();
                if id.is_empty() || id.len() > 64 {
                    send_err(&tx, "invalid peer_id");
                    continue;
                }
                if let Some(prev) = bound_peer_id.replace(id.clone()) {
                    state.peers.write().await.remove(&prev);
                }
                state.peers.write().await.insert(id.clone(), tx.clone());
                send_json(
                    &tx,
                    &OkMsg {
                        kind: "joined",
                        node_id: None,
                        peer_id: Some(&id),
                    },
                );
            }
            ClientMsg::Signal { to, payload } => {
                // Blind control-plane forwarding: never inspect signaling payload contents.
                let from = bound_peer_id.as_deref().unwrap_or("anonymous");
                let target_tx = state.peers.read().await.get(&to).cloned();
                if let Some(peer_tx) = target_tx {
                    let fwd = serde_json::json!({
                        "type": "signal",
                        "from": from,
                        "payload": payload,
                    });
                    send_json(&peer_tx, &fwd);
                } else {
                    send_err(&tx, "peer not found");
                }
            }
            ClientMsg::Ping => {
                send_json(
                    &tx,
                    &OkMsg {
                        kind: "pong",
                        node_id: None,
                        peer_id: None,
                    },
                );
            }
        }
    }

    if let Some(id) = bound_peer_id {
        state.peers.write().await.remove(&id);
    }
    if let Some(id) = bound_node_id {
        state.registry.remove(&id);
        state
            .logs
            .info("signal", format!("node disconnected: {id}"));
    }
    drop(tx);
    writer.abort();
    state.metrics.ws_closed();
}

fn check_signal_token(state: &AppState, provided: Option<&str>) -> bool {
    match state.config.signal_auth_token.as_deref() {
        Some(expected) => provided.is_some_and(|p| ct_eq_secret(p, expected)),
        None => true,
    }
}

fn send_json<T: Serialize>(tx: &mpsc::UnboundedSender<String>, value: &T) {
    if let Ok(s) = serde_json::to_string(value) {
        let _ = tx.send(s);
    }
}

fn send_err(tx: &mpsc::UnboundedSender<String>, msg: &str) {
    send_json(
        tx,
        &ErrMsg {
            kind: "error",
            error: msg,
        },
    );
}
