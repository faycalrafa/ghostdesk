use std::collections::HashMap;
use std::net::{IpAddr, SocketAddr};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

use serde::{Deserialize, Serialize};
use tokio::net::UdpSocket;
use tokio::sync::{broadcast, mpsc, watch, RwLock};
use tokio::task::JoinHandle;

use crate::client::{ClientId, Reply};
use crate::config::Config;
use crate::limits::{AllocPermit, Limits, MarkState};
use crate::logbuf::LogBuffer;
use crate::metrics::Metrics;
use crate::peer_rules::PeerRules;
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
    pub mark: String,
    pub mark_state: Option<Arc<MarkState>>,
    pub _permit: Option<AllocPermit>,
    pub reply: Reply,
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

#[derive(Default)]
pub struct AllocTable {
    pub by_client: HashMap<ClientId, Allocation>,
    pub by_relay_port: HashMap<u16, ClientId>,
}

pub type AllocMap = Arc<RwLock<AllocTable>>;

pub struct TurnHooks {
    pub expected: Mutex<HashMap<[u8; 12], Instant>>,
    pub seen: mpsc::Sender<[u8; 12]>,
    pub allocs: AllocMap,
    pub evictions: Option<broadcast::Sender<String>>,
    pub limits: Option<Arc<Limits>>,
    pub nonce_key: [u8; 32],
    local_ip: Mutex<Option<IpAddr>>,
}

impl TurnHooks {
    pub fn new(seen: mpsc::Sender<[u8; 12]>) -> Self {
        let mut nonce_key = [0u8; 32];
        let _ = getrandom::getrandom(&mut nonce_key);
        Self {
            expected: Mutex::new(HashMap::new()),
            seen,
            allocs: Arc::new(RwLock::new(AllocTable::default())),
            evictions: None,
            limits: None,
            nonce_key,
            local_ip: Mutex::new(None),
        }
    }

    pub fn set_local_ip(&self, ip: IpAddr) {
        if let Ok(mut slot) = self.local_ip.lock() {
            *slot = Some(ip);
        }
    }

    pub fn local_ip(&self) -> Option<IpAddr> {
        self.local_ip.lock().ok().and_then(|slot| *slot)
    }

    pub fn rules_for(&self, config: &Config) -> PeerRules {
        PeerRules::new(
            config.node_public_ip.or_else(|| self.local_ip()),
            config.allow_private_peers,
        )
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
        .by_client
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
    let nonce_key = hooks.nonce_key;
    let allocs = Arc::clone(&hooks.allocs);

    let local_addr = socket.local_addr().ok();
    if let Some(ip) = local_addr.map(|a| a.ip()).filter(|ip| !ip.is_unspecified()) {
        hooks.set_local_ip(ip);
    }
    let rules = hooks.rules_for(&config);
    let turn_enabled = !config.turn_secrets().is_empty();
    logs.info(
        "turn",
        format!(
            "STUN/TURN UDP listening on port {} (turn_auth={})",
            local_addr
                .map(|a| a.port())
                .unwrap_or(config.stun_port),
            if turn_enabled {
                "enabled"
            } else {
                "disabled-fail-closed"
            }
        ),
    );

    let reaper = spawn_reaper(Arc::clone(&allocs), Arc::clone(&metrics), shutdown.clone());
    let mut evict_rx = hooks.evictions.as_ref().map(|tx| tx.subscribe());
    let mut limit_rx = hooks.limits.as_ref().map(|l| l.subscribe_events());
    let mut buf = vec![0u8; MAX_UDP_PACKET];

    loop {
        tokio::select! {
            recv = socket.recv_from(&mut buf) => {
                match recv {
                    Ok((len, client_addr)) => {
                        let reply = Reply::Udp(Arc::clone(&socket), client_addr);
                        dispatch_packet(
                            &reply, &allocs, &config, &metrics, &logs, &hooks, &rules,
                            &nonce_key, ClientId::Udp(client_addr), &buf[..len],
                        ).await;
                    }
                    Err(e) => {
                        metrics.inc_error();
                        logs.warn("turn", format!("udp recv error: {:?}", e.kind()));
                    }
                }
            }
            evicted = async {
                match evict_rx.as_mut() {
                    Some(rx) => rx.recv().await,
                    None => std::future::pending().await,
                }
            } => {
                match evicted {
                    Ok(mark) => evict_mark(&allocs, &metrics, &mark).await,
                    Err(broadcast::error::RecvError::Lagged(_)) => {}
                    Err(broadcast::error::RecvError::Closed) => evict_rx = None,
                }
            }
            lim = async {
                match limit_rx.as_mut() {
                    Some(rx) => rx.recv().await,
                    None => std::future::pending().await,
                }
            } => {
                match lim {
                    Ok(ev) => match ev.mark {
                        Some(m) => evict_mark(&allocs, &metrics, &m).await,
                        None => evict_all(&allocs, &metrics).await,
                    },
                    Err(broadcast::error::RecvError::Lagged(_)) => {}
                    Err(broadcast::error::RecvError::Closed) => limit_rx = None,
                }
            }
            _ = shutdown.changed() => break,
        }
    }

    reaper.abort();
    let mut map = allocs.write().await;
    map.by_relay_port.clear();
    for (_, a) in map.by_client.drain() {
        a.task.abort();
        metrics.alloc_removed();
    }
    logs.info("turn", "STUN/TURN server stopped");
}

pub async fn remove_client(allocs: &AllocMap, metrics: &Metrics, client_id: ClientId) {
    let mut map = allocs.write().await;
    if let Some(a) = map.by_client.remove(&client_id) {
        map.by_relay_port.remove(&a.relayed_addr.port());
        a.task.abort();
        metrics.alloc_removed();
    }
}

async fn evict_mark(allocs: &AllocMap, metrics: &Metrics, mark: &str) {
    if mark.is_empty() { return; }
    let mut map = allocs.write().await;
    let doomed: Vec<ClientId> = map.by_client.iter()
        .filter(|(_, a)| a.mark == mark || a.user == mark || a.user.split_once(':').is_some_and(|(_, m)| m == mark))
        .map(|(k, _)| *k).collect();
    for client in doomed {
        if let Some(a) = map.by_client.remove(&client) {
            map.by_relay_port.remove(&a.relayed_addr.port());
            a.task.abort();
            metrics.alloc_removed();
        }
    }
}

async fn evict_all(allocs: &AllocMap, metrics: &Metrics) {
    let mut map = allocs.write().await;
    map.by_relay_port.clear();
    for (_, a) in map.by_client.drain() {
        a.task.abort();
        metrics.alloc_removed();
    }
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
                    let expired: Vec<ClientId> = map
                        .by_client
                        .iter()
                        .filter(|(_, a)| a.expires_at <= now)
                        .map(|(k, _)| *k)
                        .collect();
                    for client in expired {
                        if let Some(a) = map.by_client.remove(&client) {
                            map.by_relay_port.remove(&a.relayed_addr.port());
                            a.task.abort();
                            metrics.alloc_removed();
                        }
                    }
                    for a in map.by_client.values_mut() {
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
pub async fn dispatch_packet(
    reply: &Reply,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    logs: &Arc<LogBuffer>,
    hooks: &TurnHooks,
    rules: &PeerRules,
    nonce_key: &[u8; 32],
    client_id: ClientId,
    pkt: &[u8],
) {
    if let Some((channel, data)) = parse_channel_data(pkt) {
        handle_channel_data(allocs, metrics, rules, hooks.limits.as_deref(), client_id, channel, data).await;
    } else if let Some(msg) = StunMessage::parse(pkt) {
        dispatch_stun(reply, allocs, config, metrics, logs, hooks, rules, nonce_key, client_id, msg).await;
    }
}

#[allow(clippy::too_many_arguments)]
async fn dispatch_stun(
    reply: &Reply,
    allocs: &AllocMap,
    config: &Arc<Config>,
    metrics: &Arc<Metrics>,
    logs: &Arc<LogBuffer>,
    hooks: &TurnHooks,
    rules: &PeerRules,
    nonce_key: &[u8; 32],
    client_id: ClientId,
    msg: StunMessage,
) {
    match msg.msg_type {
        MSG_BINDING_REQUEST => {
            metrics.inc_stun();
            if hooks.take_expected(msg.txn_id) {
                let _ = hooks.seen.try_send(msg.txn_id);
            }
            let resp = StunBuilder::new(MSG_BINDING_RESPONSE, msg.txn_id)
                .attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS, reply.mapped_addr())
                .build(None, true);
            let _ = reply.send(&resp).await;
        }
        MSG_ALLOCATE_REQUEST => {
            handle_allocate(
                reply, allocs, config, metrics, logs, hooks.limits.as_ref(),
                hooks.local_ip(), nonce_key, client_id, msg,
            )
            .await;
        }
        MSG_REFRESH_REQUEST => {
            handle_refresh(
                reply,
                allocs,
                config,
                metrics,
                nonce_key,
                client_id,
                msg,
            )
            .await;
        }
        MSG_CREATE_PERMISSION_REQUEST => {
            handle_create_permission(
                reply,
                allocs,
                config,
                metrics,
                rules,
                nonce_key,
                client_id,
                msg,
            )
            .await;
        }
        MSG_CHANNEL_BIND_REQUEST => {
            handle_channel_bind(
                reply,
                allocs,
                config,
                metrics,
                rules,
                nonce_key,
                client_id,
                msg,
            )
            .await;
        }
        MSG_SEND_INDICATION => {
            handle_send_indication(allocs, metrics, rules, hooks.limits.as_deref(), client_id, msg).await;
        }
        _ => {}
    }
}
