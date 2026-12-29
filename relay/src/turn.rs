use std::collections::HashMap;
use std::net::{IpAddr, SocketAddr};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

use serde::{Deserialize, Serialize};
use tokio::net::UdpSocket;
use tokio::sync::{mpsc, watch, RwLock};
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
const MAX_EXPECTED_TXNS: usize = 16;
const EXPECTED_TXN_TTL: Duration = Duration::from_secs(20);

static NEXT_ALLOC_ID: AtomicU64 = AtomicU64::new(1);
static MONO_ORIGIN: OnceLock<Instant> = OnceLock::new();

pub fn next_alloc_id() -> u64 {
    NEXT_ALLOC_ID.fetch_add(1, Ordering::Relaxed)
}

pub fn mono_ms() -> u64 {
    let origin = MONO_ORIGIN.get_or_init(Instant::now);
    Instant::now().saturating_duration_since(*origin).as_millis() as u64
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct Flow {
    pub id: u64,
    pub user: String,
    pub client: String,
    pub peer: String,
    #[serde(rename = "in")]
    pub bytes_in: u64,
    #[serde(rename = "out")]
    pub bytes_out: u64,
    pub age: u64,
    pub idle: u64,
}

pub struct Allocation {
    pub id: u64,
    pub user: String,
    pub relay_socket: Arc<UdpSocket>,
    pub relayed_addr: SocketAddr,
    pub last_peer: Mutex<Option<SocketAddr>>,
    pub bytes_in: AtomicU64,
    pub bytes_out: AtomicU64,
    pub last_used: AtomicU64,
    pub created: Instant,
    pub key: [u8; 16],
    pub expires_at: Instant,
    pub permissions: HashMap<IpAddr, Instant>,
    pub channels: HashMap<u16, (SocketAddr, Instant)>,
    pub peer_to_channel: HashMap<SocketAddr, u16>,
    pub task: JoinHandle<()>,
}

pub type AllocMap = Arc<RwLock<HashMap<SocketAddr, Allocation>>>;

pub struct TurnHooks {
    pub expected: Mutex<HashMap<[u8; 12], Instant>>,
    pub seen: mpsc::Sender<[u8; 12]>,
    pub allocs: AllocMap,
}

impl TurnHooks {
    pub fn new(seen: mpsc::Sender<[u8; 12]>) -> Self {
        Self {
            expected: Mutex::new(HashMap::new()),
            seen,
            allocs: Arc::new(RwLock::new(HashMap::new())),
        }
    }

    pub fn noop() -> Self {
        let (tx, _rx) = mpsc::channel(1);
        Self::new(tx)
    }

    pub fn expect(&self, txn: [u8; 12]) {
        let now = Instant::now();
        let Ok(mut map) = self.expected.lock() else {
            return;
        };
        map.retain(|_, exp| *exp > now);
        if map.len() >= MAX_EXPECTED_TXNS && !map.contains_key(&txn) {
            if let Some(oldest) = map.iter().min_by_key(|(_, exp)| **exp).map(|(k, _)| *k) {
                map.remove(&oldest);
            }
        }
        map.insert(txn, now + EXPECTED_TXN_TTL);
    }

    pub fn take_expected(&self, txn: [u8; 12]) -> bool {
        let now = Instant::now();
        let Ok(mut map) = self.expected.lock() else {
            return false;
        };
        map.retain(|_, exp| *exp > now);
        map.remove(&txn).is_some()
    }
}

/// Snapshot up to `max` active flows ordered most-recently-used first.
pub async fn flows(allocs: &AllocMap, max: usize) -> Vec<Flow> {
    if max == 0 {
        return Vec::new();
    }
    let now = Instant::now();
    let now_m = mono_ms();
    let map = allocs.read().await;
    let mut items: Vec<(u64, Flow)> = map
        .iter()
        .map(|(client, a)| {
            let last_used = a.last_used.load(Ordering::Relaxed);
            let peer = a
                .last_peer
                .lock()
                .ok()
                .and_then(|p| *p)
                .map(|p| p.to_string())
                .unwrap_or_default();
            (
                last_used,
                Flow {
                    id: a.id,
                    user: a.user.clone(),
                    client: client.to_string(),
                    peer,
                    bytes_in: a.bytes_in.load(Ordering::Relaxed),
                    bytes_out: a.bytes_out.load(Ordering::Relaxed),
                    age: now.saturating_duration_since(a.created).as_secs(),
                    idle: now_m.saturating_sub(last_used) / 1000,
                },
            )
        })
        .collect();
    items.sort_by(|a, b| b.0.cmp(&a.0).then_with(|| b.1.id.cmp(&a.1.id)));
    items.into_iter().take(max).map(|(_, f)| f).collect()
}

pub async fn run_turn_server(
    socket: Arc<UdpSocket>,
    config: Arc<Config>,
    metrics: Arc<Metrics>,
    logs: Arc<LogBuffer>,
    shutdown: watch::Receiver<bool>,
) {
    let hooks = Arc::new(TurnHooks::noop());
    run_turn_server_with_hooks(socket, config, metrics, logs, hooks, shutdown).await;
}

pub async fn run_turn_server_with_hooks(
    socket: Arc<UdpSocket>,
    config: Arc<Config>,
    metrics: Arc<Metrics>,
    logs: Arc<LogBuffer>,
    hooks: Arc<TurnHooks>,
    mut shutdown: watch::Receiver<bool>,
) {
    let mut nonce_key = [0u8; 32];
    let _ = getrandom::getrandom(&mut nonce_key);
    let allocs = Arc::clone(&hooks.allocs);

    let local_addr = socket.local_addr().ok();
    let turn_enabled = !config.turn_secrets().is_empty();
    logs.info(
        "turn",
        format!(
            "STUN/TURN UDP listening on {} (turn_auth={})",
            local_addr
                .map(|a| a.to_string())
                .unwrap_or_else(|| format!("0.0.0.0:{}", config.stun_port)),
            if turn_enabled {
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
                                &socket, &allocs, &config, &metrics, &logs, &hooks,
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
    hooks: &TurnHooks,
    nonce_key: &[u8; 32],
    client_addr: SocketAddr,
    msg: StunMessage,
) {
    match msg.msg_type {
        MSG_BINDING_REQUEST => {
            metrics.inc_stun();
            if hooks.take_expected(msg.txn_id) {
                let _ = hooks.seen.try_send(msg.txn_id);
            }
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
