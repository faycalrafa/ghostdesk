pub mod admin;
pub mod config;
pub mod logbuf;
pub mod metrics;
pub mod registry;
pub mod relay_client;
pub mod signal;
pub mod stun_wire;
pub mod turn;
mod turn_handlers;

use std::sync::Arc;

use axum::routing::get;
use axum::Router;
use tokio::sync::RwLock;

use crate::config::Config;
use crate::logbuf::LogBuffer;
use crate::metrics::Metrics;
use crate::registry::NodeRegistry;
use crate::signal::PeerMap;

pub struct AppState {
    pub config: Arc<Config>,
    pub metrics: Arc<Metrics>,
    pub logs: Arc<LogBuffer>,
    pub registry: Arc<NodeRegistry>,
    pub peers: PeerMap,
}

impl AppState {
    pub fn new(config: Arc<Config>, metrics: Arc<Metrics>, logs: Arc<LogBuffer>) -> Arc<Self> {
        let registry = Arc::new(NodeRegistry::new(config.node_ttl_secs));
        Arc::new(Self {
            config,
            metrics,
            logs,
            registry,
            peers: RwLock::new(std::collections::HashMap::new()),
        })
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
