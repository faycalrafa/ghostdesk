use std::collections::HashMap;
use std::net::{IpAddr, SocketAddr};
use std::sync::Arc;
use std::time::{Duration, Instant};

use tokio::net::UdpSocket;
use tokio::sync::{watch, RwLock};
use tokio::task::JoinHandle;

use crate::config::Config;
use crate::logbuf::LogBuffer;
use crate::metrics::Metrics;
use crate::stun_wire::{
    parse_channel_data, StunBuilder, StunMessage, ATTR_XOR_MAPPED_ADDRESS, MSG_ALLOCATE_REQUEST,
    MSG_BINDING_REQUEST, MSG_BINDING_RESPONSE, MSG_CHANNEL_BIND_REQUEST,
    MSG_CREATE_PERMISSION_REQUEST, MSG_REFRESH_REQUEST, MSG_SEND_INDICATION,
};
use crate::turn_handlers::{
    handle_allocate, handle_channel_bind, handle_channel_data, handle_create_permission,
    handle_refresh, handle_send_indication,
};

pub const PERMISSION_TTL: Duration = Duration::from_secs(300);
pub const CHANNEL_TTL: Duration = Duration::from_secs(600);
pub const MAX_UDP_PACKET: usize = 2048;

pub struct Allocation {
    pub relay_socket: Arc<UdpSocket>,
    pub relayed_addr: SocketAddr,
    pub key: [u8; 16],
    pub expires_at: Instant,
    pub permissions: HashMap<IpAddr, Instant>,
    pub channels: HashMap<u16, (SocketAddr, Instant)>,
    pub peer_to_channel: HashMap<SocketAddr, u16>,
    pub task: JoinHandle<()>,
}

pub type AllocMap = Arc<RwLock<HashMap<SocketAddr, Allocation>>>;

pub async fn run_turn_server(
    socket: Arc<UdpSocket>,
    config: Arc<Config>,
    metrics: Arc<Metrics>,
    logs: Arc<LogBuffer>,
    mut shutdown: watch::Receiver<bool>,
) {
    let mut nonce_key = [0u8; 32];
    let _ = getrandom::getrandom(&mut nonce_key);
    let allocs: AllocMap = Arc::new(RwLock::new(HashMap::new()));

    let local_addr = socket.local_addr().ok();
    logs.info(
        "turn",
        format!(
            "STUN/TURN UDP listening on {} (turn_auth={})",
            local_addr
                .map(|a| a.to_string())
                .unwrap_or_else(|| format!("0.0.0.0:{}", config.stun_port)),
            if config.turn_secret.is_some() {
                "enabled"
            } else {
                "disabled-fail-closed"
            }
        ),
    );

    let reaper = spawn_reaper(Arc::clone(&allocs), Arc::clone(&metrics), shutdown.clone());
    let mut buf = vec![0u8; MAX_UDP_PACKET];

    loop {
        tokio::select! {
            recv = socket.recv_from(&mut buf) => {
                match recv {
                    Ok((len, client_addr)) => {
                        let pkt = &buf[..len];
                        if let Some((channel, data)) = parse_channel_data(pkt) {
                            handle_channel_data(&allocs, &metrics, client_addr, channel, data).await;
                        } else if let Some(msg) = StunMessage::parse(pkt) {
                            dispatch_stun(
                                &socket, &allocs, &config, &metrics, &logs,
                                &nonce_key, client_addr, msg,
                            ).await;
                        }
                    }
                    Err(e) => {
                        metrics.inc_error();
                        logs.warn("turn", format!("udp recv error: {e}"));
                    }
                }
            }
            _ = shutdown.changed() => break,
        }
    }

    reaper.abort();
    let mut map = allocs.write().await;
    for (_, a) in map.drain() {
        a.task.abort();
        metrics.alloc_removed();
    }
    logs.info("turn", "STUN/TURN server stopped");
}

fn spawn_reaper(
    allocs: AllocMap,
    metrics: Arc<Metrics>,
    mut shutdown: watch::Receiver<bool>,
) -> JoinHandle<()> {
    tokio::spawn(async move {
        let mut tick = tokio::time::interval(Duration::from_secs(15));
        loop {
            tokio::select! {
                _ = tick.tick() => {
                    let now = Instant::now();
                    let mut map = allocs.write().await;
                    let expired: Vec<SocketAddr> = map
                        .iter()
                        .filter(|(_, a)| a.expires_at <= now)
                        .map(|(k, _)| *k)
                        .collect();
                    for client in expired {
                        if let Some(a) = map.remove(&client) {
                            a.task.abort();
                            metrics.alloc_removed();
                        }
                    }
                    for a in map.values_mut() {
                        a.permissions.retain(|_, exp| *exp > now);
                        a.channels.retain(|_, (_, exp)| *exp > now);
                        a.peer_to_channel.retain(|_, ch| a.channels.contains_key(ch));
                    }
                }
                _ = shutdown.changed() => break,
            }
        }
    })
}

#[allow(clippy::too_many_arguments)]
async fn dispatch_stun(
    socket: &Arc<UdpSocket>,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    logs: &Arc<LogBuffer>,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: StunMessage,
) {
    match msg.msg_type {
        MSG_BINDING_REQUEST => {
            metrics.inc_stun();
            let resp = StunBuilder::new(MSG_BINDING_RESPONSE, msg.txn_id)
                .attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS, client_addr)
                .build(None, true);
            let _ = socket.send_to(&resp, client_addr).await;
        }
        MSG_ALLOCATE_REQUEST => {
            handle_allocate(
                socket,
                allocs,
                config,
                metrics,
                logs,
                nonce_key,
                client_addr,
                msg,
            )
            .await;
        }
        MSG_REFRESH_REQUEST => {
            handle_refresh(
                socket,
                allocs,
                config,
                metrics,
                nonce_key,
                client_addr,
                msg,
            )
            .await;
        }
        MSG_CREATE_PERMISSION_REQUEST => {
            handle_create_permission(
                socket,
                allocs,
                config,
                metrics,
                nonce_key,
                client_addr,
                msg,
            )
            .await;
        }
        MSG_CHANNEL_BIND_REQUEST => {
            handle_channel_bind(
                socket,
                allocs,
                config,
                metrics,
                nonce_key,
                client_addr,
                msg,
            )
            .await;
        }
        MSG_SEND_INDICATION => {
            handle_send_indication(allocs, metrics, client_addr, msg).await;
        }
        _ => {}
    }
}
