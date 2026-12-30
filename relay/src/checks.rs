use std::collections::VecDeque;
use std::net::SocketAddr;
use std::time::{Duration, Instant};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use tokio::sync::mpsc;

use crate::logbuf::now_secs;
use crate::probe;
use crate::registry::{is_public_ipv4, NodeRegistry};
use crate::signal_msg::{send_err, send_json};
use crate::stun_wire::compute_turn_rest_password;

const SELFTEST_COOLDOWN: Duration = Duration::from_secs(60);
const SPEED_COOLDOWN: Duration = Duration::from_secs(600);
const SPEED_PARTS: u32 = 32;
const SPEED_PART_BYTES: usize = 32_768;
const TURN_RATE_WINDOW: Duration = Duration::from_secs(60);
const TURN_RATE_MAX: usize = 10;
/// 8 nodes, 3 probes each, for a few rounds: one a minute and one for each change of network.
const PROBE_RATE_MAX: usize = 120;
const TURN_TTL_SECS: u64 = 3600;

struct SpeedRun {
    id: String,
    parts: u32,
    first_at: Option<Instant>,
}

/// Per-connection rate limits and in-progress speed test state (R16, R17).
#[derive(Default)]
pub struct CheckState {
    last_selftest: Option<Instant>,
    last_speed: Option<Instant>,
    active_speed: Option<SpeedRun>,
    turn_times: VecDeque<Instant>,
    probe_times: VecDeque<Instant>,
}

fn is_valid_hex_len(s: &str, len: usize) -> bool {
    s.len() == len && s.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

fn is_valid_speed_id(s: &str) -> bool {
    !s.is_empty()
        && s.len() <= 32
        && s.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_')
}

fn random_txn() -> [u8; 12] {
    let mut txn = [0u8; 12];
    let _ = getrandom::getrandom(&mut txn);
    txn
}

/// Run the R17 `selftest` check: probe 3 endpoints of a single public IPv4 address.
pub async fn selftest(
    checks: &mut CheckState,
    id: &str,
    endpoints: &[String],
    allow_private: bool,
    tx: &mpsc::UnboundedSender<String>,
) {
    if !is_valid_hex_len(id, 16) || endpoints.len() != 3 {
        send_err(tx, "invalid");
        return;
    }
    let mut addrs = Vec::with_capacity(3);
    for ep in endpoints {
        let Ok(addr) = ep.trim().parse::<SocketAddr>() else {
            send_err(tx, "invalid");
            return;
        };
        if addr.port() == 0 {
            send_err(tx, "invalid");
            return;
        }
        match addr {
            SocketAddr::V4(v4) if !allow_private && !is_public_ipv4(*v4.ip()) => {
                send_err(tx, "invalid");
                return;
            }
            SocketAddr::V6(_) if !allow_private => {
                send_err(tx, "invalid");
                return;
            }
            _ => {}
        }
        addrs.push(addr);
    }
    let first_ip = addrs[0].ip();
    if addrs.iter().any(|a| a.ip() != first_ip) {
        send_err(tx, "invalid");
        return;
    }

    let now = Instant::now();
    if checks
        .last_selftest
        .is_some_and(|prev| now.duration_since(prev) < SELFTEST_COOLDOWN)
    {
        send_err(tx, "rate limited");
        return;
    }
    checks.last_selftest = Some(now);

    let (r0, r1, r2) = tokio::join!(
        probe::binding(addrs[0], random_txn(), 3),
        probe::binding(addrs[1], random_txn(), 3),
        probe::binding(addrs[2], random_txn(), 3),
    );
    send_json(
        tx,
        &serde_json::json!({
            "type": "selftest",
            "id": id,
            "reached": [r0.is_some(), r1.is_some(), r2.is_some()],
        }),
    );
}

/// Start an R17 `speed` test (once per 10 min per connection).
pub fn speed_start(checks: &mut CheckState, id: &str, tx: &mpsc::UnboundedSender<String>) {
    if !is_valid_speed_id(id) {
        send_err(tx, "invalid");
        return;
    }
    let now = Instant::now();
    if checks
        .last_speed
        .is_some_and(|prev| now.duration_since(prev) < SPEED_COOLDOWN)
    {
        send_err(tx, "rate limited");
        return;
    }
    checks.last_speed = Some(now);
    checks.active_speed = Some(SpeedRun {
        id: id.to_string(),
        parts: 0,
        first_at: None,
    });
    send_json(tx, &serde_json::json!({ "type": "speed_go", "id": id }));
}

/// Receive one 32 768-byte chunk of an active R17 `speed` test.
pub fn speed_part(
    checks: &mut CheckState,
    id: &str,
    data_b64: &str,
    tx: &mpsc::UnboundedSender<String>,
) {
    let Some(run) = checks.active_speed.as_mut() else {
        send_err(tx, "invalid");
        return;
    };
    if run.id != id {
        send_err(tx, "invalid");
        return;
    }
    let Ok(bytes) = BASE64_STD.decode(data_b64) else {
        checks.active_speed = None;
        send_err(tx, "invalid");
        return;
    };
    if bytes.len() != SPEED_PART_BYTES {
        checks.active_speed = None;
        send_err(tx, "invalid");
        return;
    }
    let now = Instant::now();
    if run.first_at.is_none() {
        run.first_at = Some(now);
    }
    run.parts += 1;
    if run.parts == SPEED_PARTS {
        let ms = run
            .first_at
            .map_or(0, |start| now.duration_since(start).as_millis() as u64);
        let done_id = run.id.clone();
        checks.active_speed = None;
        send_json(
            tx,
            &serde_json::json!({ "type": "speed", "id": done_id, "ms": ms }),
        );
    }
}

/// Whether a client may send one more distance probe (R16).
pub fn may_probe(checks: &mut CheckState) -> bool {
    let now = Instant::now();
    while checks.probe_times.front().is_some_and(|t| now.duration_since(*t) >= TURN_RATE_WINDOW) {
        checks.probe_times.pop_front();
    }
    let free = checks.probe_times.len() < PROBE_RATE_MAX;
    if free {
        checks.probe_times.push_back(now);
    }
    free
}

/// Issue short-lived R16 TURN REST credentials for a listed relay node (max 10/min per conn).
pub fn mint_turn(
    checks: &mut CheckState,
    registry: &NodeRegistry,
    device: &str,
    node_id: &str,
    own_node_id: &str,
    own_wss: Option<&str>,
    tx: &mpsc::UnboundedSender<String>,
) {
    let now = Instant::now();
    while checks
        .turn_times
        .front()
        .is_some_and(|t| now.duration_since(*t) >= TURN_RATE_WINDOW)
    {
        checks.turn_times.pop_front();
    }
    if checks.turn_times.len() >= TURN_RATE_MAX {
        send_err(tx, "rate limited");
        return;
    }
    let Some((endpoint, turn_secret)) = registry.get_turn_target(node_id.trim()) else {
        send_err(tx, "node not found");
        return;
    };
    checks.turn_times.push_back(now);
    let expiry = now_secs().saturating_add(TURN_TTL_SECS);
    let dev_prefix = &device[..device.len().min(16)];
    let username = format!("{expiry}:{dev_prefix}");
    let credential = compute_turn_rest_password(&turn_secret, &username);
    let mut body = serde_json::json!({
        "type": "turn",
        "node_id": node_id.trim(),
        "urls": format!("turn:{endpoint}?transport=udp"),
        "username": username,
        "credential": credential,
        "ttl": TURN_TTL_SECS,
    });
    if node_id.trim() == own_node_id {
        if let Some(wss) = own_wss {
            body["wss"] = serde_json::Value::String(wss.to_string());
        }
    }
    send_json(tx, &body);
}
