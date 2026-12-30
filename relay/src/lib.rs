pub mod access;
pub mod admin;
pub mod cache;
pub mod cache_node;
pub mod challenge;
pub mod checks;
pub mod client;
pub mod config;
pub mod distance;
pub mod edge;
pub mod identity;
pub mod job_route;
pub mod jobs;
pub mod limits;
pub mod logbuf;
pub mod masters;
pub mod metrics;
pub mod peer_rules;
pub mod ports;
pub mod posts;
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
pub mod tunnel;
mod turn_auth;
mod turn_count;
mod turn_handlers;

use std::sync::Arc;

use axum::routing::get;
use axum::Router;

use crate::access::{AccessMode, AccessStore, Role};
use crate::cache::CacheStats;
use crate::cache_node::CacheNode;
use crate::challenge::ChallengeHub;
use crate::config::{Config, Mode};
use crate::distance::ProbeHub;
use crate::job_route::JobHub;
use crate::limits::Limits;
use crate::logbuf::LogBuffer;
use crate::masters::MasterWatch;
use crate::metrics::Metrics;
use crate::posts::PostHub;
use crate::registry::NodeRegistry;
use crate::turn::TurnHooks;

pub struct AppState {
    pub config: Arc<Config>,
    pub metrics: Arc<Metrics>,
    pub logs: Arc<LogBuffer>,
    pub registry: Arc<NodeRegistry>,
    pub challenges: Arc<ChallengeHub>,
    pub jobs: Arc<JobHub>,
    pub posts: Arc<PostHub>,
    pub distance: ProbeHub,
    pub masters: Arc<MasterWatch>,
    pub access: Arc<AccessStore>,
    pub limits: Arc<Limits>,
    pub cache: std::sync::RwLock<Option<Arc<CacheNode>>>,
    pub turn: std::sync::RwLock<Option<Arc<TurnHooks>>>,
}

impl AppState {
    pub fn new(config: Arc<Config>, metrics: Arc<Metrics>, logs: Arc<LogBuffer>) -> Arc<Self> {
        let access = Arc::new(AccessStore::in_memory(
            config.access,
            config.setup_code.clone(),
        ));
        Self::new_with_access(config, metrics, logs, access)
    }

    pub fn new_with_access(
        config: Arc<Config>,
        metrics: Arc<Metrics>,
        logs: Arc<LogBuffer>,
        access: Arc<AccessStore>,
    ) -> Arc<Self> {
        let default_role = if config.access == AccessMode::Public { Role::Public } else { Role::Own };
        let limits = Arc::new(Limits::in_memory(config.limit_config(), default_role));
        Self::new_with_stores(config, metrics, logs, access, limits)
    }

    pub fn new_with_stores(
        config: Arc<Config>,
        metrics: Arc<Metrics>,
        logs: Arc<LogBuffer>,
        access: Arc<AccessStore>,
        limits: Arc<Limits>,
    ) -> Arc<Self> {
        let registry = Arc::new(
            NodeRegistry::new(config.node_ttl_secs).with_allow_private(config.allow_private_nodes),
        );
        let challenges = Arc::new(ChallengeHub::new());
        let jobs = Arc::new(JobHub::new());
        let posts = Arc::new(PostHub::new());
        // A relay of its own has no list: who may use it was decided by the master that gave the credential.
        if config.mode != Mode::Relay {
            limits.follow(Arc::clone(&access));
        }
        let masters = Arc::new(MasterWatch::from_builtin(config.master_id.clone()));
        Arc::new(Self {
            config,
            metrics,
            logs,
            registry,
            challenges,
            jobs,
            posts,
            distance: ProbeHub::default(),
            masters,
            access,
            limits,
            cache: std::sync::RwLock::new(None),
            turn: std::sync::RwLock::new(None),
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

    pub fn set_turn(&self, hooks: Arc<TurnHooks>) {
        if let Ok(mut slot) = self.turn.write() {
            *slot = Some(hooks);
        }
    }

    pub fn turn_hooks(&self) -> Arc<TurnHooks> {
        if let Ok(slot) = self.turn.read() {
            if let Some(h) = slot.as_ref() {
                return Arc::clone(h);
            }
        }
        let mut hooks = TurnHooks::noop();
        hooks.limits = Some(Arc::clone(&self.limits));
        if self.config.access != AccessMode::Public || self.config.mode.runs_signal() {
            hooks.evictions = Some(self.access.eviction_sender());
        }
        let hooks = Arc::new(hooks);
        if let Ok(mut slot) = self.turn.write() {
            if let Some(existing) = slot.as_ref() {
                return Arc::clone(existing);
            }
            *slot = Some(Arc::clone(&hooks));
        }
        hooks
    }
}

/// Build the HTTP/WebSocket router. `/admin*` is only mounted in `MODE=all` with admin auth set.
pub fn build_http_router(state: Arc<AppState>) -> Router {
    let mut app = Router::new()
        .route("/healthz", get(signal::healthz_handler))
        .route("/ws", get(signal::ws_handler))
        .route("/signal", get(signal::ws_handler));

    if state.config.mode.runs_relay() {
        app = app.route("/relay", get(tunnel::tunnel_handler));
    }

    if state.config.admin_enabled() {
        app = app.merge(admin::admin_router(Arc::clone(&state)));
    }

    app.with_state(state)
}
