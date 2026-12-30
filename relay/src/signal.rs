use std::net::{IpAddr, SocketAddr};
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::Arc;
use std::time::Duration;

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{ConnectInfo, Extension, State};
use axum::http::{HeaderMap, StatusCode};
use axum::response::IntoResponse;
use axum::Json;
use futures_util::{SinkExt, StreamExt};
use tokio::sync::{broadcast, mpsc};

use crate::limits::IpConnGuard;
use crate::session::Session;
use crate::signal_msg::{ClientMsg, Outbox};
use crate::AppState;

const MAX_WS_MESSAGE_BYTES: usize = 64 * 1024;
static NEXT_CONN_ID: AtomicU64 = AtomicU64::new(1);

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

pub async fn ws_handler(
    ws: WebSocketUpgrade,
    headers: HeaderMap,
    connect: Option<Extension<ConnectInfo<SocketAddr>>>,
    State(state): State<Arc<AppState>>,
) -> impl IntoResponse {
    let ip = client_ip(&headers, connect.map(|c| c.0 .0.ip()), state.config.trust_proxy);
    let ip_guard = match ip {
        Some(addr) => match state.limits.try_acquire_ip(addr) {
            Some(g) => Some(g),
            None => {
                state.metrics.inc_refused();
                return (
                    StatusCode::TOO_MANY_REQUESTS,
                    Json(serde_json::json!({ "error": "too many connections" })),
                )
                    .into_response();
            }
        },
        None => None,
    };
    ws.max_message_size(MAX_WS_MESSAGE_BYTES)
        .max_frame_size(MAX_WS_MESSAGE_BYTES)
        .on_upgrade(move |socket| handle_ws(socket, state, ip, ip_guard))
        .into_response()
}

async fn handle_ws(socket: WebSocket, state: Arc<AppState>, peer_ip: Option<IpAddr>, _ip_guard: Option<IpConnGuard>) {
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
    let mut limit_rx = state.limits.subscribe_events();

    loop {
        let prove_deadline = session.prove_deadline();
        let prove_sleep = async {
            match prove_deadline {
                Some(deadline) => tokio::time::sleep_until(tokio::time::Instant::from_std(deadline)).await,
                None => std::future::pending::<()>().await,
            }
        };
        let enter_deadline = session.enter_deadline();
        let enter_sleep = async {
            match enter_deadline {
                Some(deadline) => tokio::time::sleep_until(tokio::time::Instant::from_std(deadline)).await,
                None => std::future::pending::<()>().await,
            }
        };
        let (drop_rx, conn_drop_rx) = session.drop_rxs_mut();
        let drop_wait = async {
            match drop_rx {
                Some(rx) => { if *rx.borrow() { return; } let _ = rx.changed().await; }
                None => std::future::pending::<()>().await,
            }
        };
        let conn_drop_wait = async {
            match conn_drop_rx {
                Some(rx) => { if *rx.borrow() { return; } let _ = rx.changed().await; }
                None => std::future::pending::<()>().await,
            }
        };
        tokio::select! {
            frame = receiver.next() => {
                let Some(Ok(frame)) = frame else { break };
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
                if session.should_close() {
                    break;
                }
            }
            _ = prove_sleep => {
                session.on_prove_timeout();
                if session.should_close() { break; }
            }
            _ = enter_sleep => {
                session.on_enter_timeout();
                if session.should_close() { break; }
            }
            _ = drop_wait => break,
            _ = conn_drop_wait => {
                outbox.send_json(&serde_json::json!({ "type": "limit", "what": "connections" }));
                break;
            }
            ev = limit_rx.recv() => {
                match ev {
                    Ok(ev) => {
                        let hit = ev.mark.is_none() || (ev.mark.as_deref() == session.mark());
                        if hit && session.proved.is_some() {
                            outbox.send_json(&serde_json::json!({ "type": "limit", "what": ev.what, "till": ev.till }));
                        }
                    }
                    Err(broadcast::error::RecvError::Lagged(_)) => {}
                    Err(broadcast::error::RecvError::Closed) => {}
                }
            }
        }
    }

    session.close(&state).await;
    drop(outbox);
    drop(session);
    let mut writer = writer;
    if tokio::time::timeout(Duration::from_millis(500), &mut writer)
        .await
        .is_err()
    {
        writer.abort();
    }
    state.metrics.ws_closed();
}
