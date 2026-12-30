use std::io::{self, BufRead, Write};
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::time::Duration;

use serde::{Deserialize, Serialize};
use tokio::net::UdpSocket;
use tokio::sync::{mpsc, watch};

use crate::access::Role;
use crate::config::{Config, Mode};
use crate::limits::Limits;
use crate::logbuf::{LogBuffer, DEFAULT_LOG_CAPACITY};
use crate::metrics::Metrics;
use crate::ports::PortRange;
use crate::stun_wire::{
    StunBuilder, StunMessage, ATTR_XOR_MAPPED_ADDRESS, MSG_BINDING_REQUEST, MSG_BINDING_RESPONSE,
};
use crate::turn::{flows, run_turn_server_with_hooks, Flow, TurnHooks, MAX_UDP_PACKET};

const MAX_STDIN_LINE: usize = 4096;
const MAX_FLOWS_REPORTED: usize = 64;
const OPEN_PORT_TTL: Duration = Duration::from_secs(20);

#[derive(Debug, Clone, Deserialize)]
#[serde(tag = "t", rename_all = "snake_case")]
pub enum EdgeIn {
    Start {
        secret: String,
        ip: String,
        port: u16,
        min: u16,
        max: u16,
        #[serde(default)]
        mbit: Option<u64>,
        #[serde(default)]
        month_gb: Option<u64>,
        #[serde(default)]
        used: Option<u64>,
    },
    Expect {
        txn: String,
    },
    Open {
        n: usize,
    },
}

#[derive(Debug, Clone, Serialize)]
#[serde(tag = "t", rename_all = "snake_case")]
pub enum EdgeOut {
    Ready {
        port: u16,
    },
    Failed {
        why: &'static str,
    },
    Seen {
        txn: String,
    },
    Opened {
        ports: Vec<u16>,
    },
    Stats {
        allocations: usize,
        #[serde(rename = "in")]
        bytes_in: u64,
        out: u64,
        month: u64,
        flows: Vec<Flow>,
    },
}

struct StartParams {
    secret: String,
    ip: Ipv4Addr,
    port: u16,
    min: u16,
    max: u16,
    mbit: Option<u64>,
    month_gb: Option<u64>,
    used: Option<u64>,
}

/// Run `MODE=edge`: a STUN/TURN server driven strictly by JSON lines on stdin/stdout.
/// No HTTP listener, no master connection, and logs go to stderr without addresses.
pub async fn run_edge(base_config: Config) -> i32 {
    let allow_loopback = std::env::var("EDGE_TEST")
        .ok()
        .is_some_and(|v| v.trim() == "1");
    let mut line_rx = spawn_stdin_reader();

    let Some(start) = read_start(&mut line_rx, allow_loopback).await else {
        let _ = write_out(&EdgeOut::Failed { why: "start" });
        return 2;
    };

    let range = PortRange::from_opts(Some(start.min), Some(start.max));
    let main_addr = SocketAddr::from(([0, 0, 0, 0], start.port));
    let socket = match UdpSocket::bind(main_addr).await {
        Ok(s) => Arc::new(s),
        Err(e) => {
            eprintln!("edge: failed to bind main udp port: {e}");
            let _ = write_out(&EdgeOut::Failed { why: "port" });
            return 1;
        }
    };
    let bound_port = match socket.local_addr() {
        Ok(a) => a.port(),
        Err(_) => {
            let _ = write_out(&EdgeOut::Failed { why: "port" });
            return 1;
        }
    };

    let mut limit_cfg = base_config.limit_config();
    limit_cfg.max_mbit = start.mbit.unwrap_or(base_config.max_mbit).max(1);
    limit_cfg.month_gb = start.month_gb.unwrap_or(200);
    let limits = Arc::new(Limits::in_memory(limit_cfg, Role::Public));
    limits.seed_server_bytes(start.used.unwrap_or(0));

    let mut cfg = base_config;
    cfg.mode = Mode::Edge;
    cfg.stun_port = bound_port;
    cfg.turn_secret = None;
    cfg.session_secret = start.secret;
    cfg.node_public_ip = Some(IpAddr::V4(start.ip));
    cfg.relay_port_min = Some(start.min);
    cfg.relay_port_max = Some(start.max);
    cfg.allow_private_peers |= allow_loopback; // from the environment only in a test build of the host
    let config = Arc::new(cfg);

    let metrics = Arc::new(Metrics::new());
    let logs = Arc::new(LogBuffer::silent(DEFAULT_LOG_CAPACITY));
    let (seen_tx, mut seen_rx) = mpsc::channel::<[u8; 12]>(64);
    let mut hooks = TurnHooks::new(seen_tx);
    hooks.limits = Some(Arc::clone(&limits));
    let hooks = Arc::new(hooks);
    let (shutdown_tx, shutdown_rx) = watch::channel(false);

    let turn_task = tokio::spawn(run_turn_server_with_hooks(
        socket,
        config,
        Arc::clone(&metrics),
        logs,
        Arc::clone(&hooks),
        shutdown_rx.clone(),
    ));

    if write_out(&EdgeOut::Ready { port: bound_port }).is_err() {
        let _ = shutdown_tx.send(true);
        let _ = tokio::time::timeout(Duration::from_secs(1), turn_task).await;
        return 0;
    }

    let mut stats_tick = tokio::time::interval(Duration::from_secs(1));
    // Skip the immediate first tick so stats are emitted once per elapsed second.
    stats_tick.tick().await;
    let mut open_tasks = Vec::new();

    loop {
        tokio::select! {
            line = line_rx.recv() => {
                match line {
                    Some(Ok(raw)) => {
                        let trimmed = raw.trim();
                        if trimmed.is_empty() {
                            continue;
                        }
                        match serde_json::from_str::<EdgeIn>(trimmed) {
                            Ok(EdgeIn::Expect { txn }) => {
                                if let Some(tid) = decode_txn_hex(&txn) {
                                    hooks.expect(tid);
                                } else {
                                    eprintln!("edge: invalid expect txn");
                                }
                            }
                            Ok(EdgeIn::Open { n }) => {
                                let count = n.clamp(1, 8);
                                let ports = open_probe_ports(range, count, shutdown_rx.clone(), &mut open_tasks);
                                if write_out(&EdgeOut::Opened { ports }).is_err() {
                                    break;
                                }
                            }
                            Ok(EdgeIn::Start { .. }) => {
                                eprintln!("edge: duplicate start ignored");
                            }
                            Err(_) => {
                                eprintln!("edge: invalid command json");
                            }
                        }
                    }
                    None => break,
                    Some(Err(_)) => {
                        eprintln!("edge: stdin read error or line too long");
                        break;
                    }
                }
            }
            Some(tid) = seen_rx.recv() => {
                if write_out(&EdgeOut::Seen { txn: encode_hex(&tid) }).is_err() {
                    break;
                }
            }
            _ = stats_tick.tick() => {
                let flow_list = flows(&hooks.allocs, MAX_FLOWS_REPORTED).await;
                let msg = EdgeOut::Stats {
                    allocations: metrics.turn_allocations_active.load(Ordering::Relaxed) as usize,
                    bytes_in: metrics.turn_bytes_in.load(Ordering::Relaxed),
                    out: metrics.turn_bytes_out.load(Ordering::Relaxed),
                    month: limits.server_month_used(),
                    flows: flow_list,
                };
                if write_out(&msg).is_err() {
                    break;
                }
            }
        }
    }

    let _ = shutdown_tx.send(true);
    for t in open_tasks {
        t.abort();
    }
    let _ = tokio::time::timeout(Duration::from_secs(1), turn_task).await;
    0
}

async fn read_start(
    line_rx: &mut mpsc::Receiver<io::Result<String>>,
    allow_loopback: bool,
) -> Option<StartParams> {
    let raw = line_rx.recv().await?.ok()?;
    let EdgeIn::Start {
        secret,
        ip,
        port,
        min,
        max,
        mbit,
        month_gb,
        used,
    } = serde_json::from_str::<EdgeIn>(raw.trim()).ok()?
    else {
        return None;
    };
    if secret.is_empty()
        || secret.len() > 128
        || secret.len() % 2 != 0
        || !secret.bytes().all(|b| b.is_ascii_hexdigit())
    {
        return None;
    }
    let ipv4: Ipv4Addr = ip.parse().ok()?;
    if !is_allowed_edge_ip(ipv4, allow_loopback) {
        return None;
    }
    if min < 1024 || min > max {
        return None;
    }
    Some(StartParams {
        secret,
        ip: ipv4,
        port,
        min,
        max,
        mbit,
        month_gb,
        used,
    })
}

fn is_allowed_edge_ip(ip: Ipv4Addr, allow_loopback: bool) -> bool {
    if ip.is_loopback() {
        return allow_loopback;
    }
    let oct = ip.octets();
    let is_cgnat = oct[0] == 100 && (64..=127).contains(&oct[1]);
    !ip.is_private()
        && !ip.is_link_local()
        && !ip.is_unspecified()
        && !ip.is_broadcast()
        && !ip.is_multicast()
        && !is_cgnat
}

fn open_probe_ports(
    range: PortRange,
    count: usize,
    shutdown: watch::Receiver<bool>,
    tasks: &mut Vec<tokio::task::JoinHandle<()>>,
) -> Vec<u16> {
    let mut ports = Vec::with_capacity(count);
    for _ in 0..count {
        let Ok(sock) = range.bind_tokio() else {
            continue;
        };
        let Ok(addr) = sock.local_addr() else {
            continue;
        };
        ports.push(addr.port());
        let mut sd = shutdown.clone();
        tasks.push(tokio::spawn(async move {
            let mut buf = vec![0u8; MAX_UDP_PACKET];
            let deadline = tokio::time::sleep(OPEN_PORT_TTL);
            tokio::pin!(deadline);
            loop {
                tokio::select! {
                    _ = &mut deadline => break,
                    _ = sd.changed() => break,
                    recv = sock.recv_from(&mut buf) => {
                        let Ok((len, from)) = recv else { break; };
                        let Some(msg) = StunMessage::parse(&buf[..len]) else { continue; };
                        if msg.msg_type == MSG_BINDING_REQUEST {
                            let resp = StunBuilder::new(MSG_BINDING_RESPONSE, msg.txn_id)
                                .attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS, from)
                                .build(None, true);
                            let _ = sock.send_to(&resp, from).await;
                        }
                    }
                }
            }
        }));
    }
    ports
}

fn spawn_stdin_reader() -> mpsc::Receiver<io::Result<String>> {
    let (tx, rx) = mpsc::channel(16);
    std::thread::spawn(move || {
        let stdin = io::stdin();
        let mut reader = io::BufReader::new(stdin.lock());
        loop {
            match read_bounded_line(&mut reader, MAX_STDIN_LINE) {
                Ok(Some(line)) => {
                    if tx.blocking_send(Ok(line)).is_err() {
                        break;
                    }
                }
                Ok(None) => break,
                Err(e) => {
                    let _ = tx.blocking_send(Err(e));
                    break;
                }
            }
        }
    });
    rx
}

fn read_bounded_line<R: BufRead>(
    reader: &mut R,
    max_bytes: usize,
) -> io::Result<Option<String>> {
    let mut buf = Vec::new();
    loop {
        let chunk = reader.fill_buf()?;
        if chunk.is_empty() {
            if buf.is_empty() {
                return Ok(None);
            }
            return String::from_utf8(buf)
                .map(Some)
                .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e));
        }
        if let Some(pos) = chunk.iter().position(|&b| b == b'\n') {
            if buf.len() + pos + 1 > max_bytes {
                reader.consume(pos + 1);
                return Err(io::Error::new(io::ErrorKind::InvalidData, "line too long"));
            }
            buf.extend_from_slice(&chunk[..pos]);
            reader.consume(pos + 1);
            return String::from_utf8(buf)
                .map(Some)
                .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e));
        }
        if buf.len() + chunk.len() > max_bytes {
            return Err(io::Error::new(io::ErrorKind::InvalidData, "line too long"));
        }
        buf.extend_from_slice(chunk);
        let consumed = chunk.len();
        reader.consume(consumed);
    }
}

fn write_out(msg: &EdgeOut) -> io::Result<()> {
    let line = serde_json::to_string(msg)
        .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e))?;
    let mut out = io::stdout().lock();
    writeln!(out, "{line}")?;
    out.flush()
}

fn decode_txn_hex(s: &str) -> Option<[u8; 12]> {
    if s.len() != 24 {
        return None;
    }
    let mut out = [0u8; 12];
    for (i, slot) in out.iter_mut().enumerate() {
        *slot = u8::from_str_radix(&s[i * 2..i * 2 + 2], 16).ok()?;
    }
    Some(out)
}

fn encode_hex(bytes: &[u8]) -> String {
    let mut out = String::with_capacity(bytes.len() * 2);
    for b in bytes {
        out.push_str(&format!("{b:02x}"));
    }
    out
}
