use std::cmp::Ordering;
use std::collections::HashMap;
use std::sync::RwLock;

use serde::{Deserialize, Serialize};

use crate::logbuf::now_ms;

pub const MAX_CANDIDATES: usize = 5;
pub const MIN_CANDIDATES: usize = 3;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct NodeRegistration {
    pub node_id: String,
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
}

fn default_region() -> String {
    "default".to_string()
}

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
}

#[derive(Debug, Clone, Serialize)]
pub struct DiscoveryResult {
    pub endpoints: Vec<String>,
    pub nodes: Vec<NodeInfo>,
}

struct StoredNode {
    info: NodeInfo,
}

pub struct NodeRegistry {
    default_ttl_secs: u64,
    nodes: RwLock<HashMap<String, StoredNode>>,
}

impl NodeRegistry {
    pub fn new(default_ttl_secs: u64) -> Self {
        Self {
            default_ttl_secs: default_ttl_secs.clamp(15, 300),
            nodes: RwLock::new(HashMap::new()),
        }
    }

    pub fn upsert(&self, reg: NodeRegistration, ttl_override_secs: Option<u64>) -> bool {
        if reg.node_id.trim().is_empty() || !is_valid_endpoint(&reg.endpoint) {
            return false;
        }
        let ttl = ttl_override_secs
            .unwrap_or(self.default_ttl_secs)
            .clamp(5, 300);
        let now = now_ms();
        let node = NodeInfo {
            node_id: reg.node_id.trim().to_string(),
            endpoint: reg.endpoint.trim().to_string(),
            region: if reg.region.trim().is_empty() {
                default_region()
            } else {
                reg.region.trim().to_string()
            },
            lat: sanitize_coord(reg.lat, -90.0, 90.0),
            lon: sanitize_coord(reg.lon, -180.0, 180.0),
            capabilities: reg
                .capabilities
                .into_iter()
                .map(|c| c.trim().to_string())
                .filter(|c| !c.is_empty() && c.len() <= 32)
                .take(8)
                .collect(),
            last_heartbeat_ms: now,
            ttl_secs: ttl,
            remaining_ttl_secs: ttl,
            active_allocations: reg.active_allocations,
            latency_hint_ms: reg.latency_hint_ms,
        };
        if let Ok(mut map) = self.nodes.write() {
            map.insert(node.node_id.clone(), StoredNode { info: node });
            return true;
        }
        false
    }

    pub fn heartbeat(
        &self,
        node_id: &str,
        active_allocations: Option<u64>,
        latency_hint_ms: Option<u32>,
    ) -> bool {
        let Ok(mut map) = self.nodes.write() else {
            return false;
        };
        let Some(entry) = map.get_mut(node_id) else {
            return false;
        };
        entry.info.last_heartbeat_ms = now_ms();
        entry.info.remaining_ttl_secs = entry.info.ttl_secs;
        if let Some(allocs) = active_allocations {
            entry.info.active_allocations = allocs;
        }
        if latency_hint_ms.is_some() {
            entry.info.latency_hint_ms = latency_hint_ms;
        }
        true
    }

    pub fn remove(&self, node_id: &str) -> bool {
        self.nodes
            .write()
            .ok()
            .and_then(|mut map| map.remove(node_id))
            .is_some()
    }

    pub fn prune_expired(&self) -> usize {
        self.prune_expired_at(now_ms())
    }

    pub fn prune_expired_at(&self, now: u64) -> usize {
        let Ok(mut map) = self.nodes.write() else {
            return 0;
        };
        let before = map.len();
        map.retain(|_, stored| {
            let age_ms = now.saturating_sub(stored.info.last_heartbeat_ms);
            age_ms < stored.info.ttl_secs.saturating_mul(1000)
        });
        before.saturating_sub(map.len())
    }

    pub fn list_active(&self) -> Vec<NodeInfo> {
        let now = now_ms();
        let Ok(map) = self.nodes.read() else {
            return Vec::new();
        };
        let mut out: Vec<NodeInfo> = map
            .values()
            .filter_map(|stored| {
                let age_ms = now.saturating_sub(stored.info.last_heartbeat_ms);
                let ttl_ms = stored.info.ttl_secs.saturating_mul(1000);
                if age_ms >= ttl_ms {
                    return None;
                }
                let mut info = stored.info.clone();
                info.remaining_ttl_secs = ttl_ms.saturating_sub(age_ms) / 1000;
                Some(info)
            })
            .collect();
        out.sort_by(|a, b| a.node_id.cmp(&b.node_id));
        out
    }

    pub fn count_active(&self) -> usize {
        self.list_active().len()
    }

    /// Return the top 3-5 closest candidate relay nodes as bare `IP:port` endpoints + metadata.
    pub fn match_candidates(
        &self,
        lat: Option<f64>,
        lon: Option<f64>,
        region: Option<&str>,
        limit: Option<usize>,
    ) -> DiscoveryResult {
        let k = limit.unwrap_or(MAX_CANDIDATES).clamp(1, MAX_CANDIDATES);
        let target_lat = sanitize_coord(lat, -90.0, 90.0);
        let target_lon = sanitize_coord(lon, -180.0, 180.0);
        let target_region = region.map(|r| r.trim().to_ascii_lowercase());

        let mut scored: Vec<(bool, f64, u64, NodeInfo)> = self
            .list_active()
            .into_iter()
            .map(|node| {
                let region_match = target_region
                    .as_deref()
                    .is_some_and(|r| !r.is_empty() && node.region.eq_ignore_ascii_case(r));
                let dist_km = match (target_lat, target_lon, node.lat, node.lon) {
                    (Some(a), Some(b), Some(c), Some(d)) => haversine_km(a, b, c, d),
                    _ => f64::INFINITY,
                };
                (region_match, dist_km, node.active_allocations, node)
            })
            .collect();

        scored.sort_by(|a, b| {
            let has_dist_a = a.1.is_finite();
            let has_dist_b = b.1.is_finite();
            if has_dist_a && has_dist_b {
                a.1.partial_cmp(&b.1).unwrap_or(Ordering::Equal)
            } else {
                // Prefer matching region, then finite distance, then lowest allocation load.
                b.0.cmp(&a.0)
                    .then_with(|| has_dist_b.cmp(&has_dist_a))
                    .then_with(|| a.2.cmp(&b.2))
            }
            .then_with(|| a.2.cmp(&b.2))
            .then_with(|| a.3.node_id.cmp(&b.3.node_id))
        });

        let nodes: Vec<NodeInfo> = scored.into_iter().take(k).map(|(_, _, _, n)| n).collect();
        let endpoints = nodes.iter().map(|n| n.endpoint.clone()).collect();
        DiscoveryResult { endpoints, nodes }
    }

    pub fn expire_node_for_test(&self, node_id: &str, age_ms: u64) {
        if let Ok(mut map) = self.nodes.write() {
            if let Some(entry) = map.get_mut(node_id) {
                entry.info.last_heartbeat_ms = now_ms().saturating_sub(age_ms);
            }
        }
    }
}

pub fn haversine_km(lat1: f64, lon1: f64, lat2: f64, lon2: f64) -> f64 {
    const EARTH_RADIUS_KM: f64 = 6371.0;
    let d_lat = (lat2 - lat1).to_radians();
    let d_lon = (lon2 - lon1).to_radians();
    let a = (d_lat / 2.0).sin().powi(2)
        + lat1.to_radians().cos() * lat2.to_radians().cos() * (d_lon / 2.0).sin().powi(2);
    let c = 2.0 * a.sqrt().atan2((1.0 - a).max(0.0).sqrt());
    EARTH_RADIUS_KM * c
}

fn sanitize_coord(v: Option<f64>, min: f64, max: f64) -> Option<f64> {
    v.filter(|x| x.is_finite() && *x >= min && *x <= max)
}

fn is_valid_endpoint(ep: &str) -> bool {
    let ep = ep.trim();
    if ep.is_empty() || ep.len() > 64 {
        return false;
    }
    ep.parse::<std::net::SocketAddr>().is_ok()
}
