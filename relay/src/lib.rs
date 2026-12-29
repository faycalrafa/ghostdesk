pub mod admin;
pub mod cache;
pub mod cache_node;
pub mod challenge;
pub mod checks;
pub mod config;
pub mod distance;
pub mod edge;
pub mod identity;
pub mod job_route;
pub mod jobs;
pub mod logbuf;
pub mod masters;
pub mod metrics;
pub mod ports;
pub mod probe;
pub mod registry;
pub mod relay_client;
pub mod scores;
pub mod self_node;
pub mod session;
pub mod signal;
pub mod signal_msg;
pub mod stun_wire;
pub mod turn;
mod turn_auth;
mod turn_handlers;

use std::sync::Arc;

use axum::routing::get;
use axum::Router;
use tokio::sync::RwLock;

use crate::cache::CacheStats;
use crate::cache_node::CacheNode;
use crate::challenge::ChallengeHub;
use crate::config::Config;
use crate::distance::ProbeHub;
use crate::job_route::JobHub;
use crate::logbuf::LogBuffer;
use crate::masters::MasterWatch;
use crate::metrics::Metrics;
use crate::registry::NodeRegistry;
use crate::signal::PeerMap;

pub struct AppState {
    pub config: Arc<Config>,
    pub metrics: Arc<Metrics>,
    pub logs: Arc<LogBuffer>,
    pub registry: Arc<NodeRegistry>,
    pub challenges: Arc<ChallengeHub>,
    pub jobs: Arc<JobHub>,
    pub distance: ProbeHub,
    pub masters: Arc<MasterWatch>,
    pub cache: std::sync::RwLock<Option<Arc<CacheNode>>>,
    pub peers: PeerMap,
}

impl AppState {
    pub fn new(config: Arc<Config>, metrics: Arc<Metrics>, logs: Arc<LogBuffer>) -> Arc<Self> {
        let registry = Arc::new(
            NodeRegistry::new(config.node_ttl_secs).with_allow_private(config.allow_private_nodes),
        );
        let challenges = Arc::new(ChallengeHub::new());
        let jobs = Arc::new(JobHub::new());
        let masters = Arc::new(MasterWatch::from_builtin(config.master_id.clone()));
        Arc::new(Self {
            config,
            metrics,
            logs,
            registry,
            challenges,
            jobs,
            distance: ProbeHub::default(),
            masters,
            cache: std::sync::RwLock::new(None),
            peers: RwLock::new(std::collections::HashMap::new()),
        })
    }

    pub fn set_cache(&self, node: Arc<CacheNode>) {
        if let Ok(mut slot) = self.cache.write() {
            *slot = Some(node);
        }
    }

    pub fn cache_stats(&self) -> CacheStats {
        self.cache
            .read()
            .ok()
            .and_then(|slot| slot.as_ref().map(|n| n.stats()))
            .unwrap_or_default()
    }
}

/// Build the HTTP/WebSocket router. `/admin*` is only mounted in `MODE=all` with admin auth set.
pub fn build_http_router(state: Arc<AppState>) -> Router {
    let mut app = Router::new()
        .route("/healthz", get(signal::healthz_handler))
        .route("/ws", get(signal::ws_handler))
        .route("/signal", get(signal::ws_handler))
        .route("/api/nodes/discover", get(signal::discover_handler));

    if state.config.admin_enabled() {
        app = app.merge(admin::admin_router(Arc::clone(&state)));
    }

    app.with_state(state)
}
