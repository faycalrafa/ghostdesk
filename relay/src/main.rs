use std::net::SocketAddr;
use std::sync::Arc;
use std::time::Duration;

use serde_json::Value;
use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::{mpsc, watch};

use lightsout_relay::cache::CacheStore;
use lightsout_relay::cache_node::CacheNode;
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::logbuf::{now_secs, LogBuffer, DEFAULT_LOG_CAPACITY};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::registry::NodeRegistration;
use lightsout_relay::relay_client::run_relay_client;
use lightsout_relay::signal_msg::{HoldingItem, Outbox};
use lightsout_relay::turn::{run_turn_server_with_hooks, TurnHooks};
use lightsout_relay::{build_http_router, AppState};

#[tokio::main]
async fn main() {
    let is_edge = std::env::var("MODE")
        .ok()
        .is_some_and(|v| v.trim().eq_ignore_ascii_case("edge"));
    let config = match Config::from_env() {
        Ok(c) => c,
        Err(e) => {
            if is_edge {
                eprintln!("config error: {e}");
            } else {
                let logs = LogBuffer::new(DEFAULT_LOG_CAPACITY);
                logs.error("config", e);
            }
            std::process::exit(2);
        }
    };

    if config.mode == Mode::Edge {
        let code = lightsout_relay::edge::run_edge(config).await;
        std::process::exit(code);
    }

    let logs = Arc::new(LogBuffer::new(DEFAULT_LOG_CAPACITY));
    let config = Arc::new(config);

    #[allow(deprecated)]
    let _ = rustls::crypto::ring::default_provider().install_default();

    let cache_node: Option<Arc<CacheNode>> = if let Some(dir) = config.cache_dir.as_deref() {
        let limit_bytes = config.cache_limit_mb.saturating_mul(1024 * 1024);
        match CacheStore::open(dir, limit_bytes, now_secs()) {
            Ok(store) => {
                logs.info(
                    "cache",
                    format!("enabled CACHE_DIR={dir} limit={} MiB", config.cache_limit_mb),
                );
                Some(Arc::new(CacheNode::new(Some(Arc::new(store)))))
            }
            Err(err) => {
                logs.error("cache", &err);
                eprintln!("{err}");
                std::process::exit(2);
            }
        }
    } else {
        None
    };

    let metrics = Arc::new(Metrics::new());
    let state = AppState::new(Arc::clone(&config), Arc::clone(&metrics), Arc::clone(&logs));
    if let Some(node) = cache_node.as_ref() {
        state.set_cache(Arc::clone(node));
    }

    logs.info(
        "main",
        format!(
            "starting lightsout-relay v{} mode={} node_id={} region={}",
            env!("CARGO_PKG_VERSION"),
            config.mode.as_str(),
            config.node_id,
            config.node_region
        ),
    );

    if config.mode == Mode::All && !config.has_admin_auth() {
        logs.info(
            "admin",
            "ADMIN_TOKEN and ADMIN_USER/ADMIN_PASS unset: /admin dashboard disabled (fail closed)",
        );
    } else if config.admin_enabled() {
        logs.info("admin", "embedded dashboard enabled at /admin");
    }

    if config.mode == Mode::All && config.turn_secret.is_none() {
        logs.warn(
            "turn",
            "TURN_SECRET unset: STUN enabled, TURN allocations disabled (fail closed 403)",
        );
    }

    let (shutdown_tx, shutdown_rx) = watch::channel(false);

    // Register self in MODE=all (relay if public IP known, cache if CACHE_DIR set), listed without challenge.
    let mut self_registered = false;
    if config.mode == Mode::All {
        let mut caps = Vec::new();
        let endpoint = if let Some(ip) = config.node_public_ip {
            caps.push("stun".to_string());
            caps.push("turn".to_string());
            format!("{ip}:{}", config.stun_port)
        } else {
            String::new()
        };
        if cache_node.is_some() {
            caps.push("cache_node".to_string());
        }
        if !caps.is_empty() {
            let _ = state.registry.upsert(
                NodeRegistration {
                    node_id: config.node_id.clone(),
                    endpoint,
                    region: config.node_region.clone(),
                    lat: config.node_lat,
                    lon: config.node_lon,
                    capabilities: caps,
                    active_allocations: 0,
                    latency_hint_ms: Some(0),
                    turn_secret: None,
                },
                0,
                Some(300),
            );
            if config.node_public_ip.is_some() {
                state.registry.set_listed(&config.node_id, "relay", true, 100);
            }
            if cache_node.is_some() {
                state.registry.set_listed(&config.node_id, "cache", true, 100);
            }
            self_registered = true;
        }
    }

    // Lightweight 1-second ticker for RPS/PPS counters, TTL pruning, and 60 s cache sweep.
    let tick_metrics = Arc::clone(&metrics);
    let tick_state = Arc::clone(&state);
    let tick_cache = cache_node.clone();
    let mut tick_shutdown = shutdown_rx.clone();
    let ticker = tokio::spawn(async move {
        let mut interval = tokio::time::interval(Duration::from_secs(1));
        let mut secs: u64 = 0;
        loop {
            tokio::select! {
                _ = interval.tick() => {
                    tick_metrics.tick_rates();
                    secs = secs.wrapping_add(1);
                    if tick_state.config.mode.runs_signal() && secs % 10 == 0 {
                        if self_registered {
                            tick_state.registry.heartbeat(&tick_state.config.node_id, 0, None, None);
                        }
                        tick_state.registry.prune_expired();
                    }
                    if secs % 60 == 0 {
                        if let Some(c) = tick_cache.as_ref() {
                            c.sweep(now_secs());
                        }
                    }
                }
                _ = tick_shutdown.changed() => break,
            }
        }
    });

    let mut tasks = Vec::new();

    if config.mode == Mode::All {
        if let Some(node) = cache_node.clone() {
            tasks.push(spawn_local_cache_node(
                Arc::clone(&state),
                node,
                shutdown_rx.clone(),
            ));
        }
    }

    let (seen_tx, seen_rx) = mpsc::channel(64);
    let turn_hooks = Arc::new(TurnHooks::new(seen_tx));

    if config.mode.runs_relay() {
        let bind_addr = SocketAddr::from(([0, 0, 0, 0], config.stun_port));
        let udp = match UdpSocket::bind(bind_addr).await {
            Ok(s) => Arc::new(s),
            Err(e) => {
                logs.error("turn", format!("failed binding UDP {bind_addr}: {e}"));
                std::process::exit(1);
            }
        };
        tasks.push(tokio::spawn(run_turn_server_with_hooks(
            udp,
            Arc::clone(&config),
            Arc::clone(&metrics),
            Arc::clone(&logs),
            Arc::clone(&turn_hooks),
            shutdown_rx.clone(),
        )));
    }

    if config.mode == Mode::Relay {
        tasks.push(tokio::spawn(run_relay_client(
            Arc::clone(&config),
            Arc::clone(&metrics),
            Arc::clone(&logs),
            turn_hooks,
            seen_rx,
            cache_node,
            shutdown_rx.clone(),
        )));
    }

    if config.mode.runs_signal() {
        tasks.push(state.masters.spawn(shutdown_rx.clone()));
        tasks.push(tokio::spawn(lightsout_relay::challenge::run_challenges(
            Arc::clone(&state),
            shutdown_rx.clone(),
        )));
        let http_addr = SocketAddr::from(([0, 0, 0, 0], config.port));
        let listener = match TcpListener::bind(http_addr).await {
            Ok(l) => l,
            Err(e) => {
                logs.error("signal", format!("failed binding TCP {http_addr}: {e}"));
                std::process::exit(1);
            }
        };
        logs.info("signal", format!("HTTP/WS control plane listening on {http_addr}"));
        let router = build_http_router(Arc::clone(&state));
        let mut http_shutdown = shutdown_rx.clone();
        tasks.push(tokio::spawn(async move {
            let svc = router.into_make_service_with_connect_info::<SocketAddr>();
            let server = axum::serve(listener, svc).with_graceful_shutdown(async move {
                let _ = http_shutdown.changed().await;
            });
            if let Err(e) = server.await {
                eprintln!("http server error: {e}");
            }
        }));
    }

    wait_for_shutdown_signal().await;
    logs.info("main", "shutdown signal received; draining tasks");
    let _ = shutdown_tx.send(true);

    ticker.abort();
    for task in tasks {
        let _ = tokio::time::timeout(Duration::from_secs(5), task).await;
    }
    logs.info("main", "lightsout-relay stopped cleanly");
}

fn spawn_local_cache_node(
    state: Arc<AppState>,
    node: Arc<CacheNode>,
    mut shutdown: watch::Receiver<bool>,
) -> tokio::task::JoinHandle<()> {
    let (in_tx, mut in_rx) = mpsc::unbounded_channel::<String>();
    let outbox = Outbox::new(in_tx);
    let node_id = state.config.node_id.clone();
    state.jobs.register_node(&node_id, 0, outbox.clone());
    for batch in node.holding_batches() {
        if let Some(jobs_val) = batch.get("jobs").cloned() {
            if let Ok(items) = serde_json::from_value::<Vec<HoldingItem>>(jobs_val) {
                state.jobs.on_holding(&node_id, &outbox, items);
            }
        }
    }
    tokio::spawn(async move {
        loop {
            tokio::select! {
                Some(raw) = in_rx.recv() => {
                    let Ok(msg) = serde_json::from_str::<Value>(&raw) else { continue };
                    for reply in node.handle(&msg) {
                        dispatch_local_reply(&state, &node_id, reply).await;
                    }
                }
                _ = shutdown.changed() => break,
            }
        }
    })
}

async fn dispatch_local_reply(state: &AppState, node_id: &str, reply: Value) {
    let Some(kind) = reply.get("type").and_then(Value::as_str) else {
        return;
    };
    match kind {
        "stored" => {
            if let Some(job) = reply.get("job").and_then(Value::as_str) {
                state.jobs.on_stored(node_id, job);
            }
        }
        "store_no" => {
            if let (Some(job), Some(why)) = (
                reply.get("job").and_then(Value::as_str),
                reply.get("why").and_then(Value::as_str),
            ) {
                state.jobs.on_store_no(node_id, job, why);
            }
        }
        "fetched" => {
            let Some(req) = reply.get("req").and_then(Value::as_u64) else {
                return;
            };
            let n = reply.get("n").and_then(Value::as_u64).unwrap_or(0) as u32;
            let data = reply.get("data").and_then(Value::as_str).map(ToString::to_string);
            let last = reply.get("last").and_then(Value::as_bool).unwrap_or(false);
            let gone = reply.get("gone").and_then(Value::as_bool).unwrap_or(false);
            state
                .jobs
                .on_fetched(node_id, req, n, data, last, gone, &state.registry)
                .await;
        }
        _ => {}
    }
}

async fn wait_for_shutdown_signal() {
    let ctrl_c = async {
        let _ = tokio::signal::ctrl_c().await;
    };

    #[cfg(unix)]
    let terminate = async {
        match tokio::signal::unix::signal(tokio::signal::unix::SignalKind::terminate()) {
            Ok(mut sig) => {
                sig.recv().await;
            }
            Err(_) => std::future::pending::<()>().await,
        }
    };

    #[cfg(not(unix))]
    let terminate = std::future::pending::<()>();

    tokio::select! {
        _ = ctrl_c => {},
        _ = terminate => {},
    }
}
