use std::collections::HashMap;
use std::net::{IpAddr, SocketAddr};
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::Arc;

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{ConnectInfo, Extension, Query, State};
use axum::http::HeaderMap;
use axum::response::IntoResponse;
use axum::Json;
use futures_util::{SinkExt, StreamExt};
use serde::Deserialize;
use tokio::sync::{mpsc, RwLock};

use crate::session::Session;
use crate::signal_msg::{ClientMsg, Outbox};
use crate::AppState;

const MAX_WS_MESSAGE_BYTES: usize = 64 * 1024;
static NEXT_CONN_ID: AtomicU64 = AtomicU64::new(1);

pub type PeerMap = RwLock<HashMap<String, Outbox>>;

#[derive(Debug, Deserialize)]
pub struct DiscoverQuery {
    pub lat: Option<f64>,
    pub lon: Option<f64>,
    pub region: Option<String>,
    pub capability: Option<String>,
    pub limit: Option<usize>,
}

pub fn client_ip(headers: &HeaderMap, peer: Option<IpAddr>, trust_proxy: bool) -> Option<IpAddr> {
    if trust_proxy {
        if let Some(val) = headers.get("x-forwarded-for").and_then(|h| h.to_str().ok()) {
            if let Some(last) = val.rsplit(',').next().map(str::trim) {
                if let Ok(ip) = last.parse::<IpAddr>() {
                    return Some(ip);
                }
            }
        }
    }
    peer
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
    let result = state.registry.match_candidates_cap(
        q.lat,
        q.lon,
        q.region.as_deref(),
        q.capability.as_deref(),
        q.limit,
    );
    Json(result)
}

pub async fn ws_handler(
    ws: WebSocketUpgrade,
    headers: HeaderMap,
    connect: Option<Extension<ConnectInfo<SocketAddr>>>,
    State(state): State<Arc<AppState>>,
) -> impl IntoResponse {
    let ip = client_ip(&headers, connect.map(|c| c.0 .0.ip()), state.config.trust_proxy);
    ws.max_message_size(MAX_WS_MESSAGE_BYTES)
        .max_frame_size(MAX_WS_MESSAGE_BYTES)
        .on_upgrade(move |socket| handle_ws(socket, state, ip))
}

async fn handle_ws(socket: WebSocket, state: Arc<AppState>, peer_ip: Option<IpAddr>) {
    state.metrics.ws_opened();
    state.jobs.ensure_sweeper(&state);
    let (mut sender, mut receiver) = socket.split();
    let (tx, mut rx) = mpsc::unbounded_channel::<String>();
    let queued = Arc::new(AtomicUsize::new(0));
    let outbox = Outbox::from_parts(tx, Arc::clone(&queued));

    let writer = tokio::spawn(async move {
        while let Some(text) = rx.recv().await {
            let len = text.len();
            let res = sender.send(Message::Text(text.into())).await;
            let _ = queued.fetch_update(Ordering::AcqRel, Ordering::Acquire, |v| {
                Some(v.saturating_sub(len))
            });
            if res.is_err() {
                break;
            }
        }
    });

    let conn_id = NEXT_CONN_ID.fetch_add(1, Ordering::Relaxed);
    let mut session = Session::new(conn_id, outbox.clone(), peer_ip);

    while let Some(Ok(frame)) = receiver.next().await {
        let text = match frame {
            Message::Text(t) => t.to_string(),
            Message::Close(_) => break,
            Message::Ping(_) | Message::Pong(_) => continue,
            Message::Binary(_) => continue,
        };
        if text.len() > MAX_WS_MESSAGE_BYTES {
            outbox.send_err("message too large");
            continue;
        }
        state.metrics.inc_ws_message();

        let msg: ClientMsg = match serde_json::from_str(&text) {
            Ok(m) => m,
            Err(_) => {
                outbox.send_err("invalid json message");
                continue;
            }
        };
        session.handle(msg, &state).await;
    }

    session.close(&state).await;
    drop(outbox);
    writer.abort();
    state.metrics.ws_closed();
}
