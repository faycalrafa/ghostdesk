use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;
use std::time::Duration;

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{ConnectInfo, Extension, State};
use axum::http::{HeaderMap, StatusCode};
use axum::response::IntoResponse;
use axum::Json;
use futures_util::{SinkExt, StreamExt};
use tokio::sync::{mpsc, Semaphore};

use crate::client::{
    ClientId, Reply, TunnelPacket, TunnelTx, MAX_TUNNEL_FRAME, TUNNEL_QUEUE_BYTES,
    TUNNEL_QUEUE_SLOTS,
};
use crate::limits::IpConnGuard;
use crate::signal::client_ip;
use crate::turn::{dispatch_packet, remove_client};
use crate::AppState;

const ALLOCATE_TIMEOUT: Duration = Duration::from_secs(10);
static NEXT_TUNNEL_ID: AtomicU64 = AtomicU64::new(1);

pub async fn tunnel_handler(
    ws: WebSocketUpgrade,
    headers: HeaderMap,
    connect: Option<Extension<ConnectInfo<SocketAddr>>>,
    State(state): State<Arc<AppState>>,
) -> impl IntoResponse {
    let ip = client_ip(
        &headers,
        connect.map(|c| c.0 .0.ip()),
        state.config.trust_proxy,
    );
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
    ws.max_message_size(MAX_TUNNEL_FRAME)
        .max_frame_size(MAX_TUNNEL_FRAME)
        .on_upgrade(move |socket| handle_tunnel(socket, state, ip, ip_guard))
        .into_response()
}

async fn handle_tunnel(
    socket: WebSocket,
    state: Arc<AppState>,
    peer_ip: Option<IpAddr>,
    _ip_guard: Option<IpConnGuard>,
) {
    state.metrics.ws_opened();
    let hooks = state.turn_hooks();
    let (mut sender, mut receiver) = socket.split();
    let (tx, mut rx) = mpsc::channel::<TunnelPacket>(TUNNEL_QUEUE_SLOTS);
    let budget = Arc::new(Semaphore::new(TUNNEL_QUEUE_BYTES));
    let client_ip = peer_ip.unwrap_or(IpAddr::V4(Ipv4Addr::UNSPECIFIED));
    let tunnel_tx = TunnelTx::new(tx, budget, client_ip);
    let reply = Reply::Tunnel(tunnel_tx);
    let client_id = ClientId::Tunnel(NEXT_TUNNEL_ID.fetch_add(1, Ordering::Relaxed));

    let writer = tokio::spawn(async move {
        while let Some(pkt) = rx.recv().await {
            let TunnelPacket { data, _permit } = pkt;
            if sender.send(Message::Binary(data)).await.is_err() {
                break;
            }
            drop(_permit);
        }
    });

    let deadline = tokio::time::Instant::now() + ALLOCATE_TIMEOUT;
    let mut allocated = false;

    loop {
        tokio::select! {
            _ = tokio::time::sleep_until(deadline), if !allocated => {
                break;
            }
            frame = receiver.next() => {
                match frame {
                    Some(Ok(Message::Binary(data))) => {
                        if data.len() > MAX_TUNNEL_FRAME {
                            break;
                        }
                        let rules = hooks.rules_for(&state.config);
                        dispatch_packet(
                            &reply,
                            &hooks.allocs,
                            &state.config,
                            &state.metrics,
                            &state.logs,
                            &hooks,
                            &rules,
                            &hooks.nonce_key,
                            client_id,
                            &data,
                        )
                        .await;
                        if !allocated
                            && hooks.allocs.read().await.by_client.contains_key(&client_id)
                        {
                            allocated = true;
                        }
                    }
                    Some(Ok(Message::Text(_))) => break,
                    Some(Ok(Message::Ping(_))) | Some(Ok(Message::Pong(_))) => {}
                    Some(Ok(Message::Close(_))) | Some(Err(_)) | None => break,
                }
            }
        }
    }

    remove_client(&hooks.allocs, &state.metrics, client_id).await;
    drop(reply);
    writer.abort();
    state.metrics.ws_closed();
}
