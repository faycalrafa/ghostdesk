use std::collections::{HashMap, VecDeque};
use std::io::Write;
use std::net::IpAddr;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, AtomicU8, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, OnceLock, RwLock};
use std::time::{Duration, Instant};

use serde::{Deserialize, Serialize};
use tokio::sync::{broadcast, watch};

use crate::access::{AccessStore, Role};
use crate::logbuf::now_secs;

pub const NOT_LET_IN: &str = "Forbidden";
pub const USAGE_FILE: &str = "usage.json";
pub const MIN_BUCKET_BYTES: f64 = 256.0 * 1024.0;
pub const MBIT_TO_BYTES_PER_SEC: u64 = 125_000;
pub const GB_BYTES: u64 = 1_000_000_000;
pub const MAX_CONNS_PER_IP: usize = 30;
pub const PROVE_TIMEOUT: Duration = Duration::from_secs(10);
pub const DEFAULT_MONTH_GB: u64 = 500;
pub const DEFAULT_MAX_MBIT: u64 = 200;
const EVENT_CHANNEL_CAP: usize = 128;
const WRITE_ERR_LOG_SECS: u64 = 3600;
#[derive(Debug, Clone, Copy, PartialEq, Eq)] pub enum Dir { Up, Down }
#[derive(Debug, Clone, PartialEq, Eq)] pub enum TakeResult { Ok, ShaperDrop, MonthExceeded }
#[derive(Debug, Clone, Copy, PartialEq, Eq)] pub struct RoleLimits { pub bytes_per_sec: u64, pub month_bytes: u64, pub allocations: usize, pub connections: usize }

#[derive(Debug, Clone)]
pub struct LimitConfig {
    pub device_mbit: Option<u64>, pub device_month_gb: Option<u64>,
    pub device_allocations: Option<usize>, pub device_connections: Option<usize>,
    pub public_device_mbit: Option<u64>, pub public_device_month_gb: Option<u64>,
    pub public_device_allocations: Option<usize>, pub public_device_connections: Option<usize>,
    pub month_gb: u64, pub max_mbit: u64,
}

impl Default for LimitConfig {
    fn default() -> Self {
        Self {
            device_mbit: None, device_month_gb: None, device_allocations: None, device_connections: None,
            public_device_mbit: None, public_device_month_gb: None, public_device_allocations: None,
            public_device_connections: None, month_gb: DEFAULT_MONTH_GB, max_mbit: DEFAULT_MAX_MBIT,
        }
    }
}

impl LimitConfig {
    pub fn for_role(&self, role: Role) -> RoleLimits {
        if role == Role::Public {
            RoleLimits {
                bytes_per_sec: self.public_device_mbit.or(self.device_mbit).unwrap_or(4).saturating_mul(MBIT_TO_BYTES_PER_SEC),
                month_bytes: self.public_device_month_gb.or(self.device_month_gb).unwrap_or(5).saturating_mul(GB_BYTES),
                allocations: self.public_device_allocations.or(self.device_allocations).unwrap_or(4),
                connections: self.public_device_connections.or(self.device_connections).unwrap_or(2),
            }
        } else {
            RoleLimits {
                bytes_per_sec: self.device_mbit.unwrap_or(20).saturating_mul(MBIT_TO_BYTES_PER_SEC),
                month_bytes: self.device_month_gb.unwrap_or(50).saturating_mul(GB_BYTES),
                allocations: self.device_allocations.unwrap_or(8),
                connections: self.device_connections.unwrap_or(3),
            }
        }
    }
    pub fn server_bytes_per_sec(&self) -> u64 { self.max_mbit.saturating_mul(MBIT_TO_BYTES_PER_SEC) }
    pub fn server_month_bytes(&self) -> u64 { self.month_gb.saturating_mul(GB_BYTES) }
}

#[derive(Debug, Clone)]
pub struct Bucket { pub rate: f64, pub size: f64, pub level: f64, pub at: Duration }

impl Bucket {
    pub fn new(rate_bytes_per_sec: u64, now: Duration) -> Self {
        let rate = rate_bytes_per_sec as f64;
        let size = rate.max(MIN_BUCKET_BYTES);
        Self { rate, size, level: size, at: now }
    }
    pub fn refill(&mut self, now: Duration) {
        if now > self.at {
            self.level = (self.level + now.saturating_sub(self.at).as_secs_f64() * self.rate).min(self.size);
            self.at = now;
        }
    }
    pub fn take(&mut self, bytes: u64, now: Duration) -> bool {
        self.refill(now);
        let cost = bytes as f64;
        if self.level >= cost { self.level -= cost; true } else { false }
    }
    fn retune(&mut self, rate: f64, size: f64, now: Duration) {
        self.refill(now);
        self.rate = rate;
        self.size = size;
        self.level = self.level.min(size);
    }
}

/// Extract the device mark from a TURN username (<= 16 lowercase hex chars after `:`),
/// falling back to the entire username when the operator used `TURN_SECRET` without a mark.
pub fn mark_from_username(username: &str) -> String {
    if let Some((_, label)) = username.split_once(':') {
        if !label.is_empty() && label.len() <= 16
            && label.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
        {
            return label.to_string();
        }
    }
    username.to_string()
}

/// A device's own mark; an operator's credential made with `TURN_SECRET` has none.
fn is_device_mark(mark: &str) -> bool { mark.len() == 16 && mark.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f')) }
pub fn mark_from_device(device: &str) -> String { device.chars().take(16).collect() }

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct UsageFile {
    pub v: u32, pub month: String,
    #[serde(default)] pub marks: HashMap<String, u64>,
    #[serde(default)] pub before: HashMap<String, u64>,
}

impl UsageFile {
    pub fn new(month: String) -> Self { Self { v: 1, month, marks: HashMap::new(), before: HashMap::new() } }

    pub fn load(dir: &Path, current_ym: &str) -> (Self, bool) {
        let path = dir.join(USAGE_FILE);
        if !path.exists() { return (Self::new(current_ym.to_string()), false); }
        match std::fs::read_to_string(&path).ok()
            .and_then(|s| serde_json::from_str::<UsageFile>(&s).ok()).filter(|u| u.v == 1)
        {
            Some(mut u) => { u.roll_month(current_ym); (u, false) }
            None => (Self::new(current_ym.to_string()), true),
        }
    }

    pub fn roll_month(&mut self, current_ym: &str) -> bool {
        if self.month == current_ym { return false; }
        match months_diff(&self.month, current_ym) {
            Some(d) if d > 1 => { self.before.clear(); self.marks.clear(); }
            _ => self.before = std::mem::take(&mut self.marks),
        }
        self.month = current_ym.to_string();
        true
    }

    pub fn save_atomic(&self, dir: &Path) -> std::io::Result<()> {
        std::fs::create_dir_all(dir)?;
        let json = serde_json::to_vec(self).map_err(|e| std::io::Error::new(std::io::ErrorKind::InvalidData, e))?;
        let (tmp, dst) = (dir.join("usage.json.tmp"), dir.join(USAGE_FILE));
        let mut opts = std::fs::OpenOptions::new();
        opts.write(true).create(true).truncate(true);
        #[cfg(unix)] { use std::os::unix::fs::OpenOptionsExt; opts.mode(0o600); }
        let mut file = opts.open(&tmp)?;
        file.write_all(&json)?;
        file.sync_all()?;
        drop(file);
        #[cfg(unix)] { use std::os::unix::fs::PermissionsExt; let _ = std::fs::set_permissions(&tmp, std::fs::Permissions::from_mode(0o600)); }
        std::fs::rename(&tmp, &dst)
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LimitEvent { pub mark: Option<String>, pub what: &'static str, pub till: u64 }
#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct MarkEntry { pub mark: String, pub role: String, pub bytes: u64, pub allocations: usize }
#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct UsageSnapshot { pub month: String, pub server_bytes: u64, pub server_limit: u64, pub marks: Vec<MarkEntry> }

pub struct MarkState {
    pub mark: String, role: AtomicU8, allocs: AtomicUsize, bytes_month: AtomicU64,
    notified: AtomicBool, buckets: Mutex<(Bucket, Bucket)>,
}

impl MarkState {
    fn new(mark: String, role: Role, rate_bps: u64, bytes: u64, now: Duration) -> Self {
        Self {
            mark, role: AtomicU8::new(role_to_u8(role)), allocs: AtomicUsize::new(0),
            bytes_month: AtomicU64::new(bytes), notified: AtomicBool::new(false),
            buckets: Mutex::new((Bucket::new(rate_bps, now), Bucket::new(rate_bps, now))),
        }
    }
    pub fn role(&self) -> Role { u8_to_role(self.role.load(Ordering::Relaxed)) }
    fn set_role(&self, role: Role, rate_bps: u64, now: Duration) {
        self.role.store(role_to_u8(role), Ordering::Relaxed);
        if let Ok(mut b) = self.buckets.lock() {
            let new_rate = rate_bps as f64;
            if (b.0.rate - new_rate).abs() > f64::EPSILON {
                let new_size = new_rate.max(MIN_BUCKET_BYTES);
                b.0.retune(new_rate, new_size, now);
                b.1.retune(new_rate, new_size, now);
            }
        }
    }
}

pub struct AllocPermit { state: Arc<MarkState> }
impl AllocPermit {
    pub fn mark_state(&self) -> Arc<MarkState> { Arc::clone(&self.state) }
    pub fn mark(&self) -> &str { &self.state.mark }
}
impl Drop for AllocPermit {
    fn drop(&mut self) {
        let _ = self.state.allocs.fetch_update(Ordering::AcqRel, Ordering::Acquire, |v| Some(v.saturating_sub(1)));
    }
}

pub struct IpConnGuard { limits: Arc<Limits>, ip: IpAddr }
impl Drop for IpConnGuard {
    fn drop(&mut self) {
        if let Ok(mut map) = self.limits.ip_conns.lock() {
            if let Some(c) = map.get_mut(&self.ip) {
                *c = c.saturating_sub(1);
                if *c == 0 { map.remove(&self.ip); }
            }
        }
    }
}

struct MonthState { month: String, next_month_ts: u64, before: HashMap<String, u64>, last_write_err: Option<u64> }
type ConnQueue = VecDeque<(u64, watch::Sender<bool>)>;

pub struct Limits {
    cfg: LimitConfig, default_role: Role, dir: Option<PathBuf>,
    clock: Arc<dyn Fn() -> Duration + Send + Sync>, wall: Arc<dyn Fn() -> u64 + Send + Sync>,
    events: broadcast::Sender<LimitEvent>, server_buckets: Mutex<(Bucket, Bucket)>,
    server_bytes: AtomicU64, server_notified: AtomicBool, next_month_ts: AtomicU64,
    month_state: Mutex<MonthState>, marks: RwLock<HashMap<String, Arc<MarkState>>>,
    ip_conns: Mutex<HashMap<IpAddr, usize>>, mark_conns: Mutex<HashMap<String, ConnQueue>>,
    access: OnceLock<Arc<AccessStore>>,
}

impl Limits {
    pub fn in_memory(cfg: LimitConfig, default_role: Role) -> Self {
        let (o, wall): (Instant, Arc<dyn Fn() -> u64 + Send + Sync>) = (Instant::now(), Arc::new(now_secs));
        Self::with_clocks(cfg, default_role, None, UsageFile::new(utc_ym(wall())), Arc::new(move || o.elapsed()), wall)
    }

    pub fn open(dir: impl AsRef<Path>, cfg: LimitConfig, default_role: Role) -> (Self, bool) {
        let dir = dir.as_ref().to_path_buf();
        let (o, wall): (Instant, Arc<dyn Fn() -> u64 + Send + Sync>) = (Instant::now(), Arc::new(now_secs));
        let (usage, corrupt) = UsageFile::load(&dir, &utc_ym(wall()));
        (Self::with_clocks(cfg, default_role, Some(dir), usage, Arc::new(move || o.elapsed()), wall), corrupt)
    }

    pub fn with_clocks(
        cfg: LimitConfig, default_role: Role, dir: Option<PathBuf>, mut usage: UsageFile,
        clock: Arc<dyn Fn() -> Duration + Send + Sync>, wall: Arc<dyn Fn() -> u64 + Send + Sync>,
    ) -> Self {
        let (now, now_w) = (clock(), wall());
        usage.roll_month(&utc_ym(now_w));
        let next_ts = next_month_start_secs(now_w);
        let (events, _) = broadcast::channel(EVENT_CHANNEL_CAP);
        let (srv_bps, def_bps) = (cfg.server_bytes_per_sec(), cfg.for_role(default_role).bytes_per_sec);
        let mut server_total = 0u64;
        let mut mark_map = HashMap::with_capacity(usage.marks.len());
        for (m, b) in usage.marks {
            server_total = server_total.saturating_add(b);
            mark_map.insert(m.clone(), Arc::new(MarkState::new(m, default_role, def_bps, b, now)));
        }
        Self {
            cfg, default_role, dir, clock, wall, events,
            server_buckets: Mutex::new((Bucket::new(srv_bps, now), Bucket::new(srv_bps, now))),
            server_bytes: AtomicU64::new(server_total), server_notified: AtomicBool::new(false),
            next_month_ts: AtomicU64::new(next_ts),
            month_state: Mutex::new(MonthState { month: usage.month, next_month_ts: next_ts, before: usage.before, last_write_err: None }),
            marks: RwLock::new(mark_map), ip_conns: Mutex::new(HashMap::new()), mark_conns: Mutex::new(HashMap::new()),
            access: OnceLock::new(),
        }
    }

    pub fn config(&self) -> &LimitConfig { &self.cfg }
    pub fn subscribe_events(&self) -> broadcast::Receiver<LimitEvent> { self.events.subscribe() }
    pub fn server_bytes(&self) -> u64 { self.maybe_roll(); self.server_bytes.load(Ordering::Relaxed) }
    pub fn seed_server_bytes(&self, bytes: u64) { self.server_bytes.store(bytes, Ordering::Relaxed); }
    pub fn server_month_used(&self) -> u64 { self.maybe_roll(); self.server_bytes.load(Ordering::Relaxed) }
    pub fn server_month_bytes(&self) -> u64 { self.cfg.server_month_bytes() }
    pub fn next_month_ts(&self) -> u64 { self.maybe_roll(); self.next_month_ts.load(Ordering::Relaxed) }

    pub fn mark_bytes(&self, mark: &str) -> u64 {
        self.maybe_roll();
        self.marks.read().ok().and_then(|m| m.get(mark).map(|s| s.bytes_month.load(Ordering::Relaxed))).unwrap_or(0)
    }

    pub fn mark_state(&self, mark: &str) -> Arc<MarkState> {
        if let Ok(map) = self.marks.read() {
            if let Some(s) = map.get(mark) { return Arc::clone(s); }
        }
        let (now, rate) = ((self.clock)(), self.cfg.for_role(self.default_role).bytes_per_sec);
        let mut map = self.marks.write().unwrap_or_else(|e| e.into_inner());
        Arc::clone(map.entry(mark.to_string()).or_insert_with(|| Arc::new(MarkState::new(mark.to_string(), self.default_role, rate, 0, now))))
    }

    pub fn set_role(&self, mark: &str, role: Role) {
        self.mark_state(mark).set_role(role, self.cfg.for_role(role).bytes_per_sec, (self.clock)());
    }

    pub fn month_limit_hit(&self, mark: &str) -> Option<(&'static str, u64)> {
        self.maybe_roll();
        let till = self.next_month_ts.load(Ordering::Relaxed);
        if self.server_bytes.load(Ordering::Relaxed) >= self.cfg.server_month_bytes() { return Some(("server", till)); }
        let s = self.mark_state(mark);
        (s.bytes_month.load(Ordering::Relaxed) >= self.cfg.for_role(s.role()).month_bytes).then_some(("month", till))
    }

    /// From now on only a mark that `access` lets in gets an allocation.
    pub fn follow(&self, access: Arc<AccessStore>) { let _ = self.access.set(access); }

    pub fn try_acquire_alloc(&self, mark: &str) -> Result<AllocPermit, &'static str> {
        if is_device_mark(mark) && self.access.get().is_some_and(|a| !a.mark_let_in(mark)) { return Err(NOT_LET_IN); }
        if self.month_limit_hit(mark).is_some() { return Err("Month Limit Reached"); }
        let s = self.mark_state(mark);
        let max_allocs = self.cfg.for_role(s.role()).allocations;
        let mut cur = s.allocs.load(Ordering::Acquire);
        loop {
            if cur >= max_allocs { return Err("Allocation Quota Reached"); }
            match s.allocs.compare_exchange_weak(cur, cur + 1, Ordering::AcqRel, Ordering::Acquire) {
                Ok(_) => return Ok(AllocPermit { state: s }),
                Err(next) => cur = next,
            }
        }
    }

    /// Take tokens from both mark and server buckets (or neither) and charge monthly byte quotas.
    pub fn take_packet(&self, state: &MarkState, dir: Dir, bytes: u64) -> TakeResult {
        self.maybe_roll();
        let till = self.next_month_ts.load(Ordering::Relaxed);
        let srv_lim = self.cfg.server_month_bytes();
        if self.server_bytes.load(Ordering::Relaxed) >= srv_lim {
            self.emit_once(&self.server_notified, None, "server", till);
            return TakeResult::MonthExceeded;
        }
        let mark_lim = self.cfg.for_role(state.role()).month_bytes;
        if state.bytes_month.load(Ordering::Relaxed) >= mark_lim {
            self.emit_once(&state.notified, Some(&state.mark), "month", till);
            return TakeResult::MonthExceeded;
        }
        let (now, cost) = ((self.clock)(), bytes as f64);
        let taken = {
            let Ok(mut mb) = state.buckets.lock() else { return TakeResult::ShaperDrop };
            let Ok(mut sb) = self.server_buckets.lock() else { return TakeResult::ShaperDrop };
            let (m_b, s_b) = match dir { Dir::Up => (&mut mb.0, &mut sb.0), Dir::Down => (&mut mb.1, &mut sb.1) };
            m_b.refill(now);
            s_b.refill(now);
            if m_b.level >= cost && s_b.level >= cost { m_b.level -= cost; s_b.level -= cost; true } else { false }
        };
        if !taken { return TakeResult::ShaperDrop; }
        let new_mark = state.bytes_month.fetch_add(bytes, Ordering::Relaxed).saturating_add(bytes);
        let new_srv = self.server_bytes.fetch_add(bytes, Ordering::Relaxed).saturating_add(bytes);
        if new_srv >= srv_lim { self.emit_once(&self.server_notified, None, "server", till); }
        else if new_mark >= mark_lim { self.emit_once(&state.notified, Some(&state.mark), "month", till); }
        TakeResult::Ok
    }

    fn emit_once(&self, flag: &AtomicBool, mark: Option<&str>, what: &'static str, till: u64) {
        if !flag.swap(true, Ordering::AcqRel) {
            let _ = self.events.send(LimitEvent { mark: mark.map(str::to_string), what, till });
        }
    }

    pub fn try_acquire_ip(self: &Arc<Self>, ip: IpAddr) -> Option<IpConnGuard> {
        let mut map = self.ip_conns.lock().ok()?;
        let cur = map.get(&ip).copied().unwrap_or(0);
        if cur >= MAX_CONNS_PER_IP { return None; }
        map.insert(ip, cur + 1);
        Some(IpConnGuard { limits: Arc::clone(self), ip })
    }

    pub fn register_conn(&self, mark: &str, role: Role, conn_id: u64) -> watch::Receiver<bool> {
        self.set_role(mark, role);
        let max_conns = self.cfg.for_role(role).connections.max(1);
        let (tx, rx) = watch::channel(false);
        if let Ok(mut map) = self.mark_conns.lock() {
            let q = map.entry(mark.to_string()).or_default();
            while q.len() >= max_conns {
                if let Some((_, old_tx)) = q.pop_front() { let _ = old_tx.send(true); }
            }
            q.push_back((conn_id, tx));
        }
        rx
    }

    pub fn unregister_conn(&self, mark: &str, conn_id: u64) {
        if let Ok(mut map) = self.mark_conns.lock() {
            if let Some(q) = map.get_mut(mark) {
                q.retain(|(id, _)| *id != conn_id);
                if q.is_empty() { map.remove(mark); }
            }
        }
    }

    pub fn maybe_roll(&self) {
        let now_w = (self.wall)();
        if now_w < self.next_month_ts.load(Ordering::Acquire) { return; }
        let Ok(mut ms) = self.month_state.lock() else { return };
        if now_w < ms.next_month_ts { return; }
        let cur_ym = utc_ym(now_w);
        let diff = months_diff(&ms.month, &cur_ym);
        let mut cur_marks = HashMap::new();
        if let Ok(map) = self.marks.read() {
            for (k, s) in map.iter() {
                let b = s.bytes_month.swap(0, Ordering::AcqRel);
                s.notified.store(false, Ordering::Release);
                if b > 0 { cur_marks.insert(k.clone(), b); }
            }
        }
        ms.before = if diff == Some(1) { cur_marks } else { HashMap::new() };
        self.server_bytes.store(0, Ordering::Release);
        self.server_notified.store(false, Ordering::Release);
        ms.month = cur_ym;
        ms.next_month_ts = next_month_start_secs(now_w);
        self.next_month_ts.store(ms.next_month_ts, Ordering::Release);
    }

    pub fn save_usage(&self) -> Result<(), String> {
        let Some(dir) = self.dir.as_deref() else { return Ok(()) };
        self.maybe_roll();
        let marks_snap: HashMap<String, u64> = self.marks.read().ok().map(|m| {
            m.iter().filter_map(|(k, s)| {
                let b = s.bytes_month.load(Ordering::Relaxed);
                (b > 0).then(|| (k.clone(), b))
            }).collect()
        }).unwrap_or_default();
        let (file, err_now) = {
            let Ok(ms) = self.month_state.lock() else { return Ok(()) };
            (UsageFile { v: 1, month: ms.month.clone(), marks: marks_snap, before: ms.before.clone() }, (self.wall)())
        };
        match file.save_atomic(dir) {
            Ok(()) => Ok(()),
            Err(e) => {
                if let Ok(mut ms) = self.month_state.lock() {
                    if ms.last_write_err.is_none_or(|t| err_now.saturating_sub(t) >= WRITE_ERR_LOG_SECS) {
                        ms.last_write_err = Some(err_now);
                        return Err(format!("usage.json write failed: {:?}", e.kind()));
                    }
                }
                Ok(())
            }
        }
    }

    pub fn snapshot(&self) -> UsageSnapshot {
        self.maybe_roll();
        let month = self.month_state.lock().map(|m| m.month.clone()).unwrap_or_default();
        let mut marks = Vec::new();
        if let Ok(map) = self.marks.read() {
            for s in map.values() {
                let (bytes, allocations) = (s.bytes_month.load(Ordering::Relaxed), s.allocs.load(Ordering::Relaxed));
                if bytes > 0 || allocations > 0 {
                    marks.push(MarkEntry { mark: s.mark.clone(), role: s.role().as_str().to_string(), bytes, allocations });
                }
            }
        }
        marks.sort_by(|a, b| b.bytes.cmp(&a.bytes).then_with(|| a.mark.cmp(&b.mark)));
        UsageSnapshot { month, server_bytes: self.server_bytes.load(Ordering::Relaxed), server_limit: self.cfg.server_month_bytes(), marks }
    }
}

fn role_to_u8(r: Role) -> u8 { match r { Role::Owner => 0, Role::Own => 1, Role::Friend => 2, Role::Guest => 3, Role::Public => 4 } }
fn u8_to_role(v: u8) -> Role { match v { 0 => Role::Owner, 1 => Role::Own, 2 => Role::Friend, 3 => Role::Guest, _ => Role::Public } }

fn civil_from_secs(unix_secs: u64) -> (i64, u32, u32) {
    let z = (unix_secs / 86_400) as i64 + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z.rem_euclid(146_097) as u64;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    (yoe as i64 + era * 400 + i64::from(m <= 2), m, (doy - (153 * mp + 2) / 5 + 1) as u32)
}

fn days_from_civil(y: i64, m: u32, d: u32) -> i64 {
    let y = y - i64::from(m <= 2);
    let era = y.div_euclid(400);
    let yoe = y.rem_euclid(400) as u64;
    let m = m as u64;
    let doy = (153 * (if m > 2 { m - 3 } else { m + 9 }) + 2) / 5 + u64::from(d) - 1;
    era * 146_097 + (yoe * 365 + yoe / 4 - yoe / 100 + doy) as i64 - 719_468
}

pub fn utc_ym(unix_secs: u64) -> String { let (y, m, _) = civil_from_secs(unix_secs); format!("{y:04}-{m:02}") }

pub fn next_month_start_secs(unix_secs: u64) -> u64 {
    let (y, m, _) = civil_from_secs(unix_secs);
    let (ny, nm) = if m == 12 { (y + 1, 1) } else { (y, m + 1) };
    days_from_civil(ny, nm, 1).max(0) as u64 * 86_400
}

fn months_diff(from_ym: &str, to_ym: &str) -> Option<i64> {
    let p = |s: &str| {
        let (y, m) = s.split_once('-')?;
        let (y, m): (i64, i64) = (y.parse().ok()?, m.parse().ok()?);
        (1..=12).contains(&m).then_some(y * 12 + (m - 1))
    };
    Some(p(to_ym)? - p(from_ym)?)
}
