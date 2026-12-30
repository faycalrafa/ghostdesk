use std::fs;
use std::sync::atomic::{AtomicU64, Ordering};
use std::time::Instant;

use serde::Serialize;

#[derive(Debug, Clone, Serialize)]
pub struct ProcessFootprint {
    pub rss_kib: u64,
    pub vsize_kib: u64,
    pub cpu_user_ticks: u64,
    pub cpu_sys_ticks: u64,
}

impl ProcessFootprint {
    /// Read lightweight memory and CPU counters directly from Linux procfs (zero heavy deps).
    pub fn read_linux() -> Self {
        let (rss_kib, vsize_kib) = fs::read_to_string("/proc/self/statm")
            .ok()
            .and_then(|s| parse_statm(&s))
            .unwrap_or((0, 0));
        let (cpu_user_ticks, cpu_sys_ticks) = fs::read_to_string("/proc/self/stat")
            .ok()
            .and_then(|s| parse_proc_stat_cpu(&s))
            .unwrap_or((0, 0));
        Self {
            rss_kib,
            vsize_kib,
            cpu_user_ticks,
            cpu_sys_ticks,
        }
    }
}

fn parse_statm(raw: &str) -> Option<(u64, u64)> {
    let mut parts = raw.split_whitespace();
    let vsize_pages = parts.next()?.parse::<u64>().ok()?;
    let rss_pages = parts.next()?.parse::<u64>().ok()?;
    // Linux default page size is 4 KiB; avoids libc sysconf dependency in scratch/musl builds.
    Some((rss_pages.saturating_mul(4), vsize_pages.saturating_mul(4)))
}

fn parse_proc_stat_cpu(raw: &str) -> Option<(u64, u64)> {
    let after_comm = raw.rsplit_once(')')?.1;
    let fields: Vec<&str> = after_comm.split_whitespace().collect();
    // Fields after ')': 0=state, ..., 11=utime (14th overall), 12=stime (15th overall).
    if fields.len() < 13 {
        return None;
    }
    let utime = fields[11].parse::<u64>().ok()?;
    let stime = fields[12].parse::<u64>().ok()?;
    Some((utime, stime))
}

#[derive(Debug, Clone, Serialize)]
pub struct MetricsSnapshot {
    pub uptime_secs: u64,
    pub stun_requests: u64,
    pub stun_rps: u64,
    pub turn_allocations_active: u64,
    pub turn_allocations_total: u64,
    pub turn_bytes_in: u64,
    pub turn_bytes_out: u64,
    pub turn_packets_relayed: u64,
    pub turn_pps: u64,
    pub auth_failures: u64,
    pub errors: u64,
    pub ws_connections_active: u64,
    pub ws_messages_total: u64,
    pub process: ProcessFootprint,
}

pub struct Metrics {
    started_at: Instant,
    pub stun_requests: AtomicU64,
    pub stun_rps: AtomicU64,
    last_stun_sample: AtomicU64,
    pub turn_allocations_active: AtomicU64,
    pub turn_allocations_total: AtomicU64,
    pub turn_bytes_in: AtomicU64,
    pub turn_bytes_out: AtomicU64,
    pub turn_packets_relayed: AtomicU64,
    pub turn_pps: AtomicU64,
    last_pkt_sample: AtomicU64,
    pub auth_failures: AtomicU64,
    pub turn_refused: AtomicU64,
    pub nodes_registered: AtomicU64,
    pub errors: AtomicU64,
    pub ws_connections_active: AtomicU64,
    pub ws_connections_total: AtomicU64,
    pub ws_messages_total: AtomicU64,
}

impl Default for Metrics {
    fn default() -> Self {
        Self::new()
    }
}

impl Metrics {
    pub fn new() -> Self {
        Self {
            started_at: Instant::now(),
            stun_requests: AtomicU64::new(0),
            stun_rps: AtomicU64::new(0),
            last_stun_sample: AtomicU64::new(0),
            turn_allocations_active: AtomicU64::new(0),
            turn_allocations_total: AtomicU64::new(0),
            turn_bytes_in: AtomicU64::new(0),
            turn_bytes_out: AtomicU64::new(0),
            turn_packets_relayed: AtomicU64::new(0),
            turn_pps: AtomicU64::new(0),
            last_pkt_sample: AtomicU64::new(0),
            auth_failures: AtomicU64::new(0),
            turn_refused: AtomicU64::new(0),
            nodes_registered: AtomicU64::new(0),
            errors: AtomicU64::new(0),
            ws_connections_active: AtomicU64::new(0),
            ws_connections_total: AtomicU64::new(0),
            ws_messages_total: AtomicU64::new(0),
        }
    }

    pub fn inc_stun(&self) {
        self.stun_requests.fetch_add(1, Ordering::Relaxed);
    }

    pub fn inc_auth_failure(&self) {
        self.auth_failures.fetch_add(1, Ordering::Relaxed);
    }

    pub fn inc_refused(&self) {
        self.turn_refused.fetch_add(1, Ordering::Relaxed);
    }

    pub fn inc_node_registered(&self) {
        self.nodes_registered.fetch_add(1, Ordering::Relaxed);
    }

    pub fn inc_error(&self) {
        self.errors.fetch_add(1, Ordering::Relaxed);
    }

    pub fn inc_ws_message(&self) {
        self.ws_messages_total.fetch_add(1, Ordering::Relaxed);
    }

    pub fn alloc_added(&self) {
        self.turn_allocations_active.fetch_add(1, Ordering::Relaxed);
        self.turn_allocations_total.fetch_add(1, Ordering::Relaxed);
    }

    pub fn alloc_removed(&self) {
        let _ = self
            .turn_allocations_active
            .fetch_update(Ordering::Relaxed, Ordering::Relaxed, |v| {
                Some(v.saturating_sub(1))
            });
    }

    pub fn ws_opened(&self) {
        self.ws_connections_active.fetch_add(1, Ordering::Relaxed);
        self.ws_connections_total.fetch_add(1, Ordering::Relaxed);
    }

    pub fn ws_closed(&self) {
        let _ = self
            .ws_connections_active
            .fetch_update(Ordering::Relaxed, Ordering::Relaxed, |v| {
                Some(v.saturating_sub(1))
            });
    }

    pub fn record_relay_in(&self, bytes: u64) {
        self.turn_bytes_in.fetch_add(bytes, Ordering::Relaxed);
        self.turn_packets_relayed.fetch_add(1, Ordering::Relaxed);
    }

    pub fn record_relay_out(&self, bytes: u64) {
        self.turn_bytes_out.fetch_add(bytes, Ordering::Relaxed);
        self.turn_packets_relayed.fetch_add(1, Ordering::Relaxed);
    }

    /// Called once per second to compute lightweight STUN RPS and packet relay rate.
    pub fn tick_rates(&self) {
        let stun_now = self.stun_requests.load(Ordering::Relaxed);
        let stun_prev = self.last_stun_sample.swap(stun_now, Ordering::Relaxed);
        self.stun_rps
            .store(stun_now.saturating_sub(stun_prev), Ordering::Relaxed);

        let pkt_now = self.turn_packets_relayed.load(Ordering::Relaxed);
        let pkt_prev = self.last_pkt_sample.swap(pkt_now, Ordering::Relaxed);
        self.turn_pps
            .store(pkt_now.saturating_sub(pkt_prev), Ordering::Relaxed);
    }

    pub fn hourly_summary(&self) -> serde_json::Value {
        let bytes = self
            .turn_bytes_in
            .load(Ordering::Relaxed)
            .saturating_add(self.turn_bytes_out.load(Ordering::Relaxed));
        serde_json::json!({
            "allocations": self.turn_allocations_total.load(Ordering::Relaxed),
            "refused": self.turn_refused.load(Ordering::Relaxed),
            "auth_failures": self.auth_failures.load(Ordering::Relaxed),
            "connections": self.ws_connections_total.load(Ordering::Relaxed),
            "bytes": bytes,
        })
    }

    pub fn snapshot(&self) -> MetricsSnapshot {
        MetricsSnapshot {
            uptime_secs: self.started_at.elapsed().as_secs(),
            stun_requests: self.stun_requests.load(Ordering::Relaxed),
            stun_rps: self.stun_rps.load(Ordering::Relaxed),
            turn_allocations_active: self.turn_allocations_active.load(Ordering::Relaxed),
            turn_allocations_total: self.turn_allocations_total.load(Ordering::Relaxed),
            turn_bytes_in: self.turn_bytes_in.load(Ordering::Relaxed),
            turn_bytes_out: self.turn_bytes_out.load(Ordering::Relaxed),
            turn_packets_relayed: self.turn_packets_relayed.load(Ordering::Relaxed),
            turn_pps: self.turn_pps.load(Ordering::Relaxed),
            auth_failures: self.auth_failures.load(Ordering::Relaxed),
            errors: self.errors.load(Ordering::Relaxed),
            ws_connections_active: self.ws_connections_active.load(Ordering::Relaxed),
            ws_messages_total: self.ws_messages_total.load(Ordering::Relaxed),
            process: ProcessFootprint::read_linux(),
        }
    }
}
