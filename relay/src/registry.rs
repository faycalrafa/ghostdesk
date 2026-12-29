use std::cmp::Ordering;
use std::collections::HashMap;
use std::net::{Ipv4Addr, SocketAddr};
use std::sync::RwLock;

use serde::{Deserialize, Serialize};

use crate::logbuf::now_ms;

pub const MAX_CANDIDATES: usize = 16;
pub const MIN_CANDIDATES: usize = 3;
pub const DIRECTORY_LIMIT: usize = 8;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct NodeRegistration {
    pub node_id: String,
    #[serde(default)]
    pub endpoint: String,
    #[serde(default = "default_region")]
    pub region: String,
    #[serde(default)]
    pub lat: Option<f64>,
    #[serde(default)]
    pub lon: Option<f64>,
    #[serde(default)]
    pub capabilities: Vec<String>,
    #[serde(default)]
    pub active_allocations: u64,
    #[serde(default)]
    pub latency_hint_ms: Option<u32>,
    #[serde(default)]
    pub turn_secret: Option<String>,
}

fn default_region() -> String { "default".to_string() }

#[derive(Debug, Clone, Serialize)]
pub struct NodeInfo {
    pub node_id: String,
    pub endpoint: String,
    pub region: String,
    pub lat: Option<f64>,
    pub lon: Option<f64>,
    pub capabilities: Vec<String>,
    pub last_heartbeat_ms: u64,
    pub ttl_secs: u64,
    pub remaining_ttl_secs: u64,
    pub active_allocations: u64,
    pub latency_hint_ms: Option<u32>,
    pub reliability: u8,
    pub listed: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct DiscoveryResult { pub endpoints: Vec<String>, pub nodes: Vec<NodeInfo> }

#[derive(Debug, Clone, Serialize)]
pub struct DirectoryNode {
    pub node_id: String,
    pub endpoint: String,
    pub region: String,
    pub capabilities: Vec<String>,
    pub active_allocations: u64,
    pub reliability: u8,
}

#[derive(Debug, Clone, Serialize)]
pub struct DirectoryTotal { pub relays: usize, pub caches: usize }

#[derive(Debug, Clone, Serialize)]
pub struct Directory {
    pub relays: Vec<DirectoryNode>,
    pub caches: Vec<DirectoryNode>,
    pub total: DirectoryTotal,
}

#[derive(Debug, Clone)]
pub struct ChallengeTarget {
    pub node_id: String,
    pub conn_id: u64,
    pub endpoint: String,
    pub has_relay: bool,
    pub has_turn: bool,
    pub has_cache: bool,
    pub turn_secret: Option<String>,
}

struct StoredNode {
    info: NodeInfo,
    conn_id: u64,
    #[allow(dead_code)]
    turn_secret: Option<String>,
    listed_relay: bool,
    listed_cache: bool,
    score_relay: u8,
    score_cache: u8,
}

impl StoredNode {
    fn remaining_secs(&self, now: u64) -> Option<u64> {
        let age = now.saturating_sub(self.info.last_heartbeat_ms);
        let ttl = self.info.ttl_secs.saturating_mul(1000);
        (age < ttl).then_some(ttl.saturating_sub(age) / 1000)
    }

    fn has_cap(&self, cap: &str) -> bool {
        self.info.capabilities.iter().any(|c| c.eq_ignore_ascii_case(cap))
    }

    fn is_relay(&self) -> bool {
        (self.has_cap("stun") || self.has_cap("turn")) && !self.info.endpoint.is_empty()
    }

    fn is_cache(&self) -> bool { self.has_cap("cache_node") }

    fn is_listed_for(&self, capability: Option<&str>) -> Option<u8> {
        match capability.map(|c| c.trim().to_ascii_lowercase()).as_deref() {
            Some(c @ ("stun" | "turn")) => (self.listed_relay && self.has_cap(c)).then_some(self.score_relay),
            Some("cache_node") => (self.listed_cache && self.is_cache()).then_some(self.score_cache),
            Some(c) if !c.is_empty() => (self.has_cap(c) && (self.listed_relay || self.listed_cache))
                .then_some(self.score_relay.max(self.score_cache)),
            _ if self.listed_relay && self.is_relay() => Some(self.score_relay),
            _ if self.listed_cache && self.is_cache() => Some(self.score_cache),
            _ if self.listed_relay || self.listed_cache => Some(self.score_relay.max(self.score_cache)),
            _ => None,
        }
    }
}

pub struct NodeRegistry {
    default_ttl_secs: u64,
    allow_private: bool,
    nodes: RwLock<HashMap<String, StoredNode>>,
}

impl NodeRegistry {
    pub fn new(default_ttl_secs: u64) -> Self {
        Self { default_ttl_secs: default_ttl_secs.clamp(15, 300), allow_private: false, nodes: RwLock::new(HashMap::new()) }
    }

    pub fn with_allow_private(mut self, allow: bool) -> Self {
        self.allow_private = allow;
        self
    }

    pub fn upsert(&self, reg: NodeRegistration, conn_id: u64, ttl_override_secs: Option<u64>) -> Result<(), &'static str> {
        let node_id = reg.node_id.trim();
        if node_id.is_empty() || node_id.len() > 64 { return Err("invalid"); }
        let capabilities: Vec<String> = reg.capabilities.into_iter()
            .map(|c| c.trim().to_string())
            .filter(|c| !c.is_empty() && c.len() <= 32)
            .take(8)
            .collect();
        let needs_relay_ep = capabilities.iter().any(|c| c.eq_ignore_ascii_case("stun") || c.eq_ignore_ascii_case("turn"));
        let ep = reg.endpoint.trim();
        if ep.is_empty() {
            if needs_relay_ep { return Err("invalid"); }
        } else {
            validate_endpoint(ep, self.allow_private)?;
        }
        let ttl = ttl_override_secs.unwrap_or(self.default_ttl_secs).clamp(5, 300);
        let now = now_ms();
        let turn_secret = reg.turn_secret.map(|s| s.trim().to_string()).filter(|s| !s.is_empty() && s.len() <= 128);
        let region = reg.region.trim();
        let info = NodeInfo {
            node_id: node_id.to_string(),
            endpoint: ep.to_string(),
            region: if region.is_empty() { default_region() } else { region.to_string() },
            lat: sanitize_coord(reg.lat, -90.0, 90.0),
            lon: sanitize_coord(reg.lon, -180.0, 180.0),
            capabilities,
            last_heartbeat_ms: now,
            ttl_secs: ttl,
            remaining_ttl_secs: ttl,
            active_allocations: reg.active_allocations,
            latency_hint_ms: reg.latency_hint_ms,
            reliability: 0,
            listed: false,
        };
        let mut map = self.nodes.write().map_err(|_| "invalid")?;
        if map.get(&info.node_id).is_some_and(|e| e.remaining_secs(now).is_some() && e.conn_id != conn_id) {
            return Err("in use");
        }
        map.insert(
            info.node_id.clone(),
            StoredNode { info, conn_id, turn_secret, listed_relay: false, listed_cache: false, score_relay: 0, score_cache: 0 },
        );
        Ok(())
    }

    pub fn heartbeat(&self, node_id: &str, conn_id: u64, active_allocations: Option<u64>, latency_hint_ms: Option<u32>) -> bool {
        let Ok(mut map) = self.nodes.write() else { return false };
        let Some(entry) = map.get_mut(node_id).filter(|e| e.conn_id == conn_id) else { return false };
        entry.info.last_heartbeat_ms = now_ms();
        entry.info.remaining_ttl_secs = entry.info.ttl_secs;
        if let Some(allocs) = active_allocations { entry.info.active_allocations = allocs; }
        if latency_hint_ms.is_some() { entry.info.latency_hint_ms = latency_hint_ms; }
        true
    }

    pub fn remove(&self, node_id: &str, conn_id: u64) -> bool {
        let Ok(mut map) = self.nodes.write() else { return false };
        if map.get(node_id).is_none_or(|e| e.conn_id != conn_id) { return false; }
        map.remove(node_id).is_some()
    }

    pub fn set_listed(&self, node_id: &str, class: &str, listed: bool, score: u8) {
        let Ok(mut map) = self.nodes.write() else { return };
        let Some(entry) = map.get_mut(node_id) else { return };
        let clamped = score.min(100);
        match class {
            "relay" => { entry.listed_relay = listed; entry.score_relay = clamped; }
            "cache" => { entry.listed_cache = listed; entry.score_cache = clamped; }
            _ => return,
        }
        entry.info.reliability = match (entry.listed_relay, entry.listed_cache) {
            (true, true) => entry.score_relay.min(entry.score_cache),
            (true, false) => entry.score_relay,
            (false, true) => entry.score_cache,
            (false, false) => clamped,
        };
        entry.info.listed = entry.listed_relay || entry.listed_cache;
    }

    pub fn evict_class(&self, node_id: &str, class: &str) {
        let Ok(mut map) = self.nodes.write() else { return };
        let Some(entry) = map.get_mut(node_id) else { return };
        match class {
            "relay" => {
                entry.listed_relay = false;
                entry.score_relay = 0;
                entry.info.capabilities.retain(|c| !c.eq_ignore_ascii_case("stun") && !c.eq_ignore_ascii_case("turn"));
            }
            "cache" => {
                entry.listed_cache = false;
                entry.score_cache = 0;
                entry.info.capabilities.retain(|c| !c.eq_ignore_ascii_case("cache_node"));
            }
            _ => return,
        }
        entry.info.reliability = match (entry.listed_relay, entry.listed_cache) {
            (true, true) => entry.score_relay.min(entry.score_cache),
            (true, false) => entry.score_relay,
            (false, true) => entry.score_cache,
            (false, false) => 0,
        };
        entry.info.listed = entry.listed_relay || entry.listed_cache;
    }

    pub fn challenge_targets(&self) -> Vec<ChallengeTarget> {
        let now = now_ms();
        let Ok(map) = self.nodes.read() else { return Vec::new() };
        map.values()
            .filter(|s| s.conn_id != 0 && s.remaining_secs(now).is_some())
            .map(|s| ChallengeTarget {
                node_id: s.info.node_id.clone(),
                conn_id: s.conn_id,
                endpoint: s.info.endpoint.clone(),
                has_relay: s.is_relay(),
                has_turn: s.has_cap("turn"),
                has_cache: s.is_cache(),
                turn_secret: s.turn_secret.clone(),
            })
            .collect()
    }

    pub fn get_turn_target(&self, node_id: &str) -> Option<(String, String)> {
        let now = now_ms();
        let map = self.nodes.read().ok()?;
        let s = map.get(node_id)?;
        if s.remaining_secs(now).is_none() || !s.listed_relay || !s.has_cap("turn") || s.info.endpoint.is_empty() {
            return None;
        }
        Some((s.info.endpoint.clone(), s.turn_secret.clone()?))
    }

    /// Return whether `node_id` is currently a live, listed caching node.
    pub fn is_listed_cache(&self, node_id: &str) -> bool {
        let now = now_ms();
        self.nodes
            .read()
            .ok()
            .and_then(|map| {
                let s = map.get(node_id)?;
                Some(s.remaining_secs(now).is_some() && s.listed_cache && s.is_cache())
            })
            .unwrap_or(false)
    }

    /// Return the live, listed caching node from `candidates` with the highest cache score.
    pub fn best_cache_holder(&self, candidates: &[String]) -> Option<String> {
        let now = now_ms();
        let map = self.nodes.read().ok()?;
        candidates
            .iter()
            .filter_map(|id| {
                let s = map.get(id)?;
                if s.remaining_secs(now).is_none() || !s.listed_cache || !s.is_cache() {
                    return None;
                }
                Some((s.score_cache, s.info.active_allocations, id.as_str()))
            })
            .max_by(|a, b| a.0.cmp(&b.0).then_with(|| b.1.cmp(&a.1)).then_with(|| b.2.cmp(a.2)))
            .map(|(_, _, id)| id.to_string())
    }

    pub fn prune_expired(&self) -> usize { self.prune_expired_at(now_ms()) }

    pub fn prune_expired_at(&self, now: u64) -> usize {
        let Ok(mut map) = self.nodes.write() else { return 0 };
        let before = map.len();
        map.retain(|_, s| s.remaining_secs(now).is_some());
        before.saturating_sub(map.len())
    }

    pub fn list_active(&self) -> Vec<NodeInfo> {
        let now = now_ms();
        let Ok(map) = self.nodes.read() else { return Vec::new() };
        let mut out: Vec<NodeInfo> = map.values().filter_map(|s| {
            let mut info = s.info.clone();
            info.remaining_ttl_secs = s.remaining_secs(now)?;
            Some(info)
        }).collect();
        out.sort_by(|a, b| a.node_id.cmp(&b.node_id));
        out
    }

    pub fn count_active(&self) -> usize { self.list_active().len() }

    pub fn match_candidates(&self, lat: Option<f64>, lon: Option<f64>, region: Option<&str>, limit: Option<usize>) -> DiscoveryResult {
        self.match_candidates_cap(lat, lon, region, None, limit)
    }

    /// Return up to 16 listed candidate nodes for `/api/nodes/discover` and WS `discover`.
    pub fn match_candidates_cap(&self, lat: Option<f64>, lon: Option<f64>, region: Option<&str>, capability: Option<&str>, limit: Option<usize>) -> DiscoveryResult {
        let k = limit.unwrap_or(MAX_CANDIDATES).clamp(1, MAX_CANDIDATES);
        let now = now_ms();
        let Ok(map) = self.nodes.read() else {
            return DiscoveryResult { endpoints: Vec::new(), nodes: Vec::new() };
        };
        let mut scored: Vec<ScoredNode> = map.values().filter_map(|s| {
            let rem = s.remaining_secs(now)?;
            let score = s.is_listed_for(capability)?;
            let mut info = s.info.clone();
            info.remaining_ttl_secs = rem;
            info.reliability = score;
            Some(score_node(info, lat, lon, region, score))
        }).collect();
        sort_scored(&mut scored);
        let nodes: Vec<NodeInfo> = scored.into_iter().take(k).map(|s| s.node).collect();
        let endpoints = nodes.iter().map(|n| n.endpoint.clone()).collect();
        DiscoveryResult { endpoints, nodes }
    }

    /// Return the R16 directory of up to 8 listed relays and 8 listed caching nodes.
    pub fn directory(&self, lat: Option<f64>, lon: Option<f64>, region: Option<&str>) -> Directory {
        let now = now_ms();
        let Ok(map) = self.nodes.read() else {
            return Directory { relays: Vec::new(), caches: Vec::new(), total: DirectoryTotal { relays: 0, caches: 0 } };
        };
        let (mut relays, mut caches) = (Vec::new(), Vec::new());
        for s in map.values() {
            if s.remaining_secs(now).is_none() { continue; }
            if s.listed_relay && s.is_relay() {
                let mut info = s.info.clone();
                info.reliability = s.score_relay;
                relays.push(score_node(info, lat, lon, region, s.score_relay));
            }
            if s.listed_cache && s.is_cache() {
                let mut info = s.info.clone();
                if !s.is_relay() { info.endpoint.clear(); }
                info.reliability = s.score_cache;
                caches.push(score_node(info, lat, lon, region, s.score_cache));
            }
        }
        let total = DirectoryTotal { relays: relays.len(), caches: caches.len() };
        sort_scored(&mut relays);
        sort_scored(&mut caches);
        Directory {
            relays: relays.into_iter().take(DIRECTORY_LIMIT).map(into_dir_node).collect(),
            caches: caches.into_iter().take(DIRECTORY_LIMIT).map(into_dir_node).collect(),
            total,
        }
    }

    pub fn expire_node_for_test(&self, node_id: &str, age_ms: u64) {
        if let Ok(mut map) = self.nodes.write() {
            if let Some(entry) = map.get_mut(node_id) {
                entry.info.last_heartbeat_ms = now_ms().saturating_sub(age_ms);
            }
        }
    }
}

struct ScoredNode { region_match: bool, dist_km: f64, load: u64, reliability: u8, node: NodeInfo }

fn score_node(node: NodeInfo, lat: Option<f64>, lon: Option<f64>, region: Option<&str>, reliability: u8) -> ScoredNode {
    let target_region = region.map(|r| r.trim().to_ascii_lowercase());
    let region_match = target_region.as_deref().is_some_and(|r| !r.is_empty() && node.region.eq_ignore_ascii_case(r));
    let dist_km = match (sanitize_coord(lat, -90.0, 90.0), sanitize_coord(lon, -180.0, 180.0), node.lat, node.lon) {
        (Some(a), Some(b), Some(c), Some(d)) => haversine_km(a, b, c, d),
        _ => f64::INFINITY,
    };
    ScoredNode { region_match, dist_km, load: node.active_allocations, reliability, node }
}

fn sort_scored(scored: &mut [ScoredNode]) {
    scored.sort_by(|a, b| {
        let (ha, hb) = (a.dist_km.is_finite(), b.dist_km.is_finite());
        if ha && hb {
            a.dist_km.partial_cmp(&b.dist_km).unwrap_or(Ordering::Equal)
        } else {
            b.region_match.cmp(&a.region_match).then_with(|| hb.cmp(&ha)).then_with(|| a.load.cmp(&b.load))
        }
        .then_with(|| a.load.cmp(&b.load))
        .then_with(|| b.reliability.cmp(&a.reliability))
        .then_with(|| a.node.node_id.cmp(&b.node.node_id))
    });
}

fn into_dir_node(s: ScoredNode) -> DirectoryNode {
    DirectoryNode {
        node_id: s.node.node_id, endpoint: s.node.endpoint, region: s.node.region,
        capabilities: s.node.capabilities, active_allocations: s.node.active_allocations, reliability: s.reliability,
    }
}

pub fn haversine_km(lat1: f64, lon1: f64, lat2: f64, lon2: f64) -> f64 {
    let (d_lat, d_lon) = ((lat2 - lat1).to_radians(), (lon2 - lon1).to_radians());
    let a = (d_lat / 2.0).sin().powi(2) + lat1.to_radians().cos() * lat2.to_radians().cos() * (d_lon / 2.0).sin().powi(2);
    6371.0 * 2.0 * a.sqrt().atan2((1.0 - a).max(0.0).sqrt())
}

pub fn is_public_ipv4(ip: Ipv4Addr) -> bool {
    let o = ip.octets();
    let is_cgnat = o[0] == 100 && (64..=127).contains(&o[1]);
    !(ip.is_private() || ip.is_loopback() || ip.is_link_local() || ip.is_broadcast()
        || ip.is_unspecified() || ip.is_multicast() || ip.is_documentation() || is_cgnat || o[0] == 0 || o[0] >= 240)
}

fn sanitize_coord(v: Option<f64>, min: f64, max: f64) -> Option<f64> {
    v.filter(|x| x.is_finite() && *x >= min && *x <= max)
}

fn validate_endpoint(ep: &str, allow_private: bool) -> Result<(), &'static str> {
    if ep.len() > 64 { return Err("invalid"); }
    let addr = ep.parse::<SocketAddr>().map_err(|_| "invalid")?;
    if addr.port() == 0 { return Err("invalid"); }
    match addr {
        SocketAddr::V4(v4) if !allow_private && !is_public_ipv4(*v4.ip()) => Err("private address"),
        SocketAddr::V6(_) if !allow_private => Err("invalid"),
        _ => Ok(()),
    }
}
