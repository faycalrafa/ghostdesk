use std::collections::{HashMap, HashSet};
use std::io::Write;
use std::net::{IpAddr, Ipv4Addr};
use std::path::{Path, PathBuf};
use std::sync::Mutex;

use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use tokio::sync::{broadcast, watch};

use crate::config::ct_eq_secret;

const ACCESS_FILE: &str = "access.json";
const DAMAGED_FILE: &str = "access.json.damaged";
const INVITE_ALPHABET: &[u8; 32] = b"23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
const INVITE_LEN: usize = 12;
const MAX_OWN: usize = 64;
const MAX_FRIENDS: usize = 512;
const MAX_CODE_LEN: usize = 64;
const WRONG_CODE_LIMIT: usize = 5;
const WRONG_CODE_WINDOW_SECS: u64 = 600;
const EVICTION_CHANNEL_CAP: usize = 128;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AccessMode { Owner, Invite, Public }

impl AccessMode {
    pub fn as_str(self) -> &'static str {
        match self { Self::Owner => "owner", Self::Invite => "invite", Self::Public => "public" }
    }

    pub fn parse(raw: &str) -> Result<Self, String> {
        match raw.trim().to_ascii_lowercase().as_str() {
            "" | "owner" => Ok(Self::Owner),
            "invite" => Ok(Self::Invite),
            "public" => Ok(Self::Public),
            other => Err(format!("invalid ACCESS '{other}' (expected 'owner', 'invite', or 'public')")),
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Role { Owner, Own, Friend, Guest, Public }

impl Role {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Owner => "owner", Self::Own => "own", Self::Friend => "friend",
            Self::Guest => "guest", Self::Public => "public",
        }
    }

    pub fn can_manage(self) -> bool {
        matches!(self, Self::Owner | Self::Own)
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct InviteEntry { pub id: String, pub hash: String, pub left: u32, pub till: u64 }

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Access {
    pub v: u32,
    pub mode: AccessMode,
    #[serde(default)] pub owner: Option<String>,
    #[serde(default)] pub own: Vec<String>,
    #[serde(default)] pub friends: Vec<String>,
    #[serde(default)] pub guests: Vec<String>,
    #[serde(default)] pub invites: Vec<InviteEntry>,
    #[serde(default)] pub seen: HashMap<String, String>,
}

impl Access {
    pub fn new(mode: AccessMode) -> Self {
        Self {
            v: 1, mode, owner: None, own: Vec::new(), friends: Vec::new(),
            guests: Vec::new(), invites: Vec::new(), seen: HashMap::new(),
        }
    }
}

#[derive(Default)]
struct WrongCodes { attempts: Vec<u64>, blocked_until: u64 }

struct Inner {
    data: Access,
    damaged: bool,
    setup_code: Option<String>,
    dir: Option<PathBuf>,
    drop_tx: HashMap<String, watch::Sender<bool>>,
    wrong_codes: HashMap<IpAddr, WrongCodes>,
}

pub struct AccessStore {
    mode: AccessMode,
    inner: Mutex<Inner>,
    evictions: broadcast::Sender<String>,
}

impl AccessStore {
    pub fn in_memory(mode: AccessMode, setup_code: Option<String>) -> Self {
        let (evictions, _) = broadcast::channel(EVICTION_CHANNEL_CAP);
        Self {
            mode,
            inner: Mutex::new(Inner {
                data: Access::new(mode), damaged: false, setup_code, dir: None,
                drop_tx: HashMap::new(), wrong_codes: HashMap::new(),
            }),
            evictions,
        }
    }

    pub fn open(dir: impl AsRef<Path>, mode: AccessMode, setup_code: Option<String>) -> Result<Self, String> {
        let dir = dir.as_ref().to_path_buf();
        let err_msg = || format!("ACCESS={} needs CACHE_DIR to remember who is let in", mode.as_str());
        std::fs::create_dir_all(&dir).map_err(|_| err_msg())?;
        let probe = dir.join(".access-write-check");
        std::fs::write(&probe, b"").map_err(|_| err_msg())?;
        let _ = std::fs::remove_file(&probe);

        let path = dir.join(ACCESS_FILE);
        let (mut data, damaged) = if path.exists() {
            match std::fs::read_to_string(&path)
                .ok()
                .and_then(|s| serde_json::from_str::<Access>(&s).ok())
                .filter(|a| a.v == 1)
            {
                Some(a) => (a, false),
                None => {
                    let _ = std::fs::rename(&path, dir.join(DAMAGED_FILE));
                    (Access::new(mode), true)
                }
            }
        } else {
            (Access::new(mode), false)
        };
        data.mode = mode;

        let (evictions, _) = broadcast::channel(EVICTION_CHANNEL_CAP);
        Ok(Self {
            mode,
            inner: Mutex::new(Inner {
                data, damaged, setup_code, dir: Some(dir),
                drop_tx: HashMap::new(), wrong_codes: HashMap::new(),
            }),
            evictions,
        })
    }

    pub fn mode(&self) -> AccessMode { self.mode }
    pub fn is_damaged(&self) -> bool { self.inner.lock().map(|g| g.damaged).unwrap_or(true) }
    pub fn eviction_sender(&self) -> broadcast::Sender<String> { self.evictions.clone() }
    pub fn role(&self, device: &str) -> Option<Role> {
        let inner = self.inner.lock().ok()?;
        role_of(&inner, self.mode, device)
    }

    /// Is a device with this mark let in now? A credential lives an hour, a permission may end before.
    pub fn mark_let_in(&self, mark: &str) -> bool {
        if self.mode == AccessMode::Public { return true; }
        let Ok(inner) = self.inner.lock() else { return false };
        let d = &inner.data;
        let mut all = d.owner.iter().chain(&d.own).chain(&d.friends).chain(&d.guests);
        !inner.damaged && all.any(|id| id.get(..16) == Some(mark) && role_of(&inner, self.mode, id).is_some())
    }

    pub fn subscribe_drop(&self, device: &str) -> watch::Receiver<bool> {
        let Ok(mut inner) = self.inner.lock() else {
            let (_tx, rx) = watch::channel(true);
            return rx;
        };
        if let Some(tx) = inner.drop_tx.get(device) {
            if !*tx.borrow() { return tx.subscribe(); }
        }
        let (tx, rx) = watch::channel(false);
        inner.drop_tx.insert(device.to_string(), tx);
        rx
    }

    pub fn touch_seen(&self, device: &str, now: u64) {
        let Ok(mut inner) = self.inner.lock() else { return };
        if inner.damaged { return; }
        let day = utc_day(now);
        if inner.data.seen.get(device).map(String::as_str) == Some(day.as_str()) { return; }
        let prev = inner.data.seen.insert(device.to_string(), day);
        if save_if_configured(&inner).is_err() {
            restore_seen(&mut inner.data.seen, device, prev);
        }
    }

    pub fn enter(&self, device: &str, code: &str, peer_ip: Option<IpAddr>, now: u64) -> Result<Role, &'static str> {
        let Ok(mut inner) = self.inner.lock() else { return Err("not allowed") };
        if inner.damaged { return Err("not allowed"); }
        // Let in meanwhile, by another connection of the same device: the code is not needed, nor used up.
        if let Some(role) = role_of(&inner, AccessMode::Invite, device) { return Ok(role); }
        let ip = peer_ip.unwrap_or(IpAddr::V4(Ipv4Addr::UNSPECIFIED));
        if inner.wrong_codes.get(&ip).is_some_and(|w| w.blocked_until > now) {
            return Err("not allowed");
        }
        if code.is_empty() || code.len() > MAX_CODE_LEN {
            record_wrong_code(&mut inner, ip, now);
            return Err("not allowed");
        }
        // First-time setup code claims ownership; persisted before clearing setup_code.
        if inner.data.owner.is_none()
            && inner.setup_code.as_deref().is_some_and(|sc| ct_eq_secret(code, sc))
        {
            let prev_seen = inner.data.seen.insert(device.to_string(), utc_day(now));
            inner.data.owner = Some(device.to_string());
            if save_if_configured(&inner).is_err() {
                inner.data.owner = None;
                restore_seen(&mut inner.data.seen, device, prev_seen);
                return Err("not allowed");
            }
            inner.setup_code = None;
            return Ok(Role::Owner);
        }
        let code_hash = sha256_hex(code.as_bytes());
        let mut matched = None;
        for (i, inv) in inner.data.invites.iter().enumerate() {
            if ct_eq_secret(&inv.hash, &code_hash) { matched = Some(i); }
        }
        if let Some(idx) = matched.filter(|&i| {
            inner.data.invites[i].left > 0 && inner.data.invites[i].till > now
        }) {
            let prev_inv = inner.data.invites.clone();
            let prev_guests = inner.data.guests.clone();
            let prev_seen = inner.data.seen.insert(device.to_string(), utc_day(now));
            inner.data.invites[idx].left -= 1;
            if inner.data.invites[idx].left == 0 { inner.data.invites.remove(idx); }
            if role_of(&inner, AccessMode::Invite, device).is_none() {
                inner.data.guests.push(device.to_string());
            }
            if save_if_configured(&inner).is_err() {
                inner.data.invites = prev_inv;
                inner.data.guests = prev_guests;
                restore_seen(&mut inner.data.seen, device, prev_seen);
                return Err("not allowed");
            }
            return Ok(role_of(&inner, self.mode, device).unwrap_or(Role::Guest));
        }
        record_wrong_code(&mut inner, ip, now);
        Err("not allowed")
    }

    pub fn people_set(&self, own: Vec<String>, friends: Vec<String>) -> Result<(), &'static str> {
        if own.len() > MAX_OWN || friends.len() > MAX_FRIENDS { return Err("invalid"); }
        let (own, friends) = (dedup(own), dedup(friends));
        let Ok(mut inner) = self.inner.lock() else { return Err("not allowed") };
        if inner.damaged { return Err("not allowed"); }
        let prev_own = std::mem::replace(&mut inner.data.own, own);
        let prev_friends = std::mem::replace(&mut inner.data.friends, friends);
        if save_if_configured(&inner).is_err() {
            inner.data.own = prev_own;
            inner.data.friends = prev_friends;
            return Err("storage error");
        }
        let kept: HashSet<&str> = inner.data.owner.iter()
            .chain(&inner.data.own).chain(&inner.data.friends).chain(&inner.data.guests)
            .map(String::as_str).collect();
        let mut dropped = Vec::new();
        for d in prev_own.into_iter().chain(prev_friends) {
            if !kept.contains(d.as_str()) && !dropped.contains(&d) { dropped.push(d); }
        }
        self.evict_locked(&mut inner, &dropped);
        Ok(())
    }

    pub fn invite(&self, uses: u32, days: u32, now: u64) -> Result<(String, u64), &'static str> {
        if !(1..=50).contains(&uses) || !(1..=90).contains(&days) { return Err("invalid"); }
        let raw = generate_invite_code();
        let hash = sha256_hex(raw.as_bytes());
        let id = hash[..8].to_string();
        let till = now.saturating_add(u64::from(days).saturating_mul(86_400));
        let Ok(mut inner) = self.inner.lock() else { return Err("not allowed") };
        if inner.damaged { return Err("not allowed"); }
        inner.data.invites.push(InviteEntry { id, hash, left: uses, till });
        if save_if_configured(&inner).is_err() {
            inner.data.invites.pop();
            return Err("storage error");
        }
        Ok((raw, till))
    }

    pub fn uninvite(&self, code: &str) -> Result<(), &'static str> {
        let code = code.trim();
        if code.is_empty() || code.len() > MAX_CODE_LEN { return Err("invalid"); }
        let code_hash = sha256_hex(code.as_bytes());
        let Ok(mut inner) = self.inner.lock() else { return Err("not allowed") };
        if inner.damaged { return Err("not allowed"); }
        let prev = inner.data.invites.clone();
        inner.data.invites.retain(|inv| {
            !(ct_eq_secret(&inv.hash, &code_hash) || ct_eq_secret(&inv.id, code))
        });
        if inner.data.invites.len() == prev.len() { return Err("not found"); }
        if save_if_configured(&inner).is_err() {
            inner.data.invites = prev;
            return Err("storage error");
        }
        Ok(())
    }

    pub fn remove(&self, device: &str, _now: u64) -> Result<(), &'static str> {
        let device = device.trim();
        let Ok(mut inner) = self.inner.lock() else { return Err("not allowed") };
        if inner.damaged || inner.data.owner.as_deref() == Some(device) {
            return Err("not allowed");
        }
        let prev = (inner.data.own.clone(), inner.data.friends.clone(), inner.data.guests.clone());
        inner.data.own.retain(|d| d != device);
        inner.data.friends.retain(|d| d != device);
        inner.data.guests.retain(|d| d != device);
        if save_if_configured(&inner).is_err() {
            (inner.data.own, inner.data.friends, inner.data.guests) = prev;
            return Err("storage error");
        }
        self.evict_locked(&mut inner, &[device.to_string()]);
        Ok(())
    }

    pub fn people(&self, now: u64) -> serde_json::Value {
        let Ok(inner) = self.inner.lock() else {
            return serde_json::json!({ "type": "error", "error": "not allowed" });
        };
        let entry = |d: &str| {
            let seen = inner.data.seen.get(d).map(String::as_str).unwrap_or("");
            serde_json::json!({ "device": d, "bytes": 0, "seen": seen })
        };
        let mut own = Vec::new();
        if let Some(owner) = inner.data.owner.as_deref() { own.push(entry(owner)); }
        for d in &inner.data.own {
            if inner.data.owner.as_deref() != Some(d.as_str()) { own.push(entry(d)); }
        }
        let friends: Vec<_> = inner.data.friends.iter().map(|d| entry(d)).collect();
        let guests: Vec<_> = inner.data.guests.iter().map(|d| entry(d)).collect();
        let invites: Vec<_> = inner.data.invites.iter()
            .filter(|i| i.left > 0 && i.till > now)
            .map(|i| serde_json::json!({ "code": i.id, "left": i.left, "till": i.till }))
            .collect();
        serde_json::json!({
            "type": "people", "own": own, "friends": friends, "guests": guests,
            "invites": invites, "month": utc_ym(now), "bytes": 0, "limit": 0,
        })
    }

    fn evict_locked(&self, inner: &mut Inner, devices: &[String]) {
        for dev in devices {
            if let Some(tx) = inner.drop_tx.remove(dev) { let _ = tx.send(true); }
            let _ = self.evictions.send(dev.chars().take(16).collect());
        }
    }
}

fn role_of(inner: &Inner, mode: AccessMode, device: &str) -> Option<Role> {
    if inner.damaged { return None; }
    if inner.data.owner.as_deref() == Some(device) { return Some(Role::Owner); }
    if inner.data.own.iter().any(|d| d == device) { return Some(Role::Own); }
    if inner.data.friends.iter().any(|d| d == device) { return Some(Role::Friend); }
    if inner.data.guests.iter().any(|d| d == device) { return Some(Role::Guest); }
    (mode == AccessMode::Public).then_some(Role::Public)
}

fn record_wrong_code(inner: &mut Inner, ip: IpAddr, now: u64) {
    let w = inner.wrong_codes.entry(ip).or_default();
    w.attempts.retain(|&t| t >= now.saturating_sub(WRONG_CODE_WINDOW_SECS));
    w.attempts.push(now);
    if w.attempts.len() >= WRONG_CODE_LIMIT {
        w.blocked_until = now.saturating_add(WRONG_CODE_WINDOW_SECS);
        w.attempts.clear();
    }
}

fn restore_seen(seen: &mut HashMap<String, String>, device: &str, prev: Option<String>) {
    match prev {
        Some(old) => { seen.insert(device.to_string(), old); }
        None => { seen.remove(device); }
    }
}

fn dedup(items: Vec<String>) -> Vec<String> {
    let mut seen = HashSet::new();
    items.into_iter().map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty() && seen.insert(s.clone())).collect()
}

fn generate_invite_code() -> String {
    let mut bytes = [0u8; INVITE_LEN];
    let _ = getrandom::getrandom(&mut bytes);
    bytes.iter().map(|&b| INVITE_ALPHABET[(b % 32) as usize] as char).collect()
}

fn sha256_hex(data: &[u8]) -> String {
    Sha256::digest(data).iter().map(|b| format!("{b:02x}")).collect()
}

fn save_if_configured(inner: &Inner) -> Result<(), std::io::Error> {
    let Some(dir) = inner.dir.as_deref() else { return Ok(()) };
    let json = serde_json::to_vec(&inner.data)
        .map_err(|e| std::io::Error::new(std::io::ErrorKind::InvalidData, e))?;
    let (tmp, dst) = (dir.join("access.json.tmp"), dir.join(ACCESS_FILE));
    let mut opts = std::fs::OpenOptions::new();
    opts.write(true).create(true).truncate(true);
    #[cfg(unix)]
    { use std::os::unix::fs::OpenOptionsExt; opts.mode(0o600); }
    let mut file = opts.open(&tmp)?;
    file.write_all(&json)?;
    file.sync_all()?;
    drop(file);
    #[cfg(unix)]
    { use std::os::unix::fs::PermissionsExt; let _ = std::fs::set_permissions(&tmp, std::fs::Permissions::from_mode(0o600)); }
    std::fs::rename(&tmp, &dst)
}

fn civil_from_secs(unix_secs: u64) -> (i64, u32, u32) {
    let z = (unix_secs / 86_400) as i64 + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z.rem_euclid(146_097) as u64;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = yoe as i64 + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = (doy - (153 * mp + 2) / 5 + 1) as u32;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    (y + i64::from(m <= 2), m, d)
}

pub fn utc_ym(unix_secs: u64) -> String { let (y, m, _) = civil_from_secs(unix_secs); format!("{y:04}-{m:02}") }
pub fn utc_day(unix_secs: u64) -> String { let (y, m, d) = civil_from_secs(unix_secs); format!("{y:04}-{m:02}-{d:02}") }
