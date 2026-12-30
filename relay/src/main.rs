use std::net::SocketAddr;
use std::sync::Arc;
use std::time::Duration;

use tokio::net::{TcpSocket, UdpSocket};
use tokio::sync::{mpsc, watch};

use lightsout_relay::access::{AccessMode, AccessStore, Role};
use lightsout_relay::cache::CacheStore;
use lightsout_relay::cache_node::CacheNode;
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::limits::Limits;
use lightsout_relay::logbuf::{now_secs, LogBuffer, DEFAULT_LOG_CAPACITY};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::relay_client::run_relay_client;
use lightsout_relay::self_node::{register_self, spawn_local_cache_node};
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

    if config.allow_private_peers
        && config
            .node_public_ip
            .is_some_and(lightsout_relay::peer_rules::is_public_ip)
    {
        eprintln!("ALLOW_PRIVATE_PEERS is for isolated tests only");
        std::process::exit(2);
    }

    if config.mode == Mode::Edge {
        let code = lightsout_relay::edge::run_edge(config).await;
        std::process::exit(code);
    }

    if config.mode.runs_signal()
        && config.access != AccessMode::Public
        && config.cache_dir.is_none()
    {
        let msg = format!(
            "ACCESS={} needs CACHE_DIR to remember who is let in",
            config.access.as_str()
        );
        let logs = LogBuffer::new(DEFAULT_LOG_CAPACITY);
        logs.error("config", &msg);
        eprintln!("{msg}");
        std::process::exit(2);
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

    let access_store = if let Some(dir) = config.cache_dir.as_deref() {
        match AccessStore::open(dir, config.access, config.setup_code.clone()) {
            Ok(store) => {
                if store.is_damaged() {
                    logs.error(
                        "access",
                        "access.json could not be read and was moved to access.json.damaged; nobody is let in until it is repaired or removed",
                    );
                }
                Arc::new(store)
            }
            Err(err) => {
                logs.error("access", &err);
                eprintln!("{err}");
                std::process::exit(2);
            }
        }
    } else {
        Arc::new(AccessStore::in_memory(
            config.access,
            config.setup_code.clone(),
        ))
    };

    let access_env_unset = std::env::var("ACCESS")
        .ok()
        .is_none_or(|v| v.trim().is_empty());
    if config.open_nodes && access_env_unset {
        logs.warn(
            "access",
            "OPEN_NODES=1 no longer lets everybody in. Set ACCESS=public if you want that.",
        );
    }

    let default_role = if config.mode == Mode::Relay || config.access == AccessMode::Public { Role::Public } else { Role::Own };
    let limits_store = if let Some(dir) = config.cache_dir.as_deref() {
        let (store, corrupt) = Limits::open(dir, config.limit_config(), default_role);
        if corrupt {
            logs.warn("limits", "usage.json could not be read; starting with empty counters");
        }
        Arc::new(store)
    } else {
        Arc::new(Limits::in_memory(config.limit_config(), default_role))
    };

    let metrics = Arc::new(Metrics::new());
    let state = AppState::new_with_stores(
        Arc::clone(&config),
        Arc::clone(&metrics),
        Arc::clone(&logs),
        access_store,
        Arc::clone(&limits_store),
    );
    if let Some(node) = cache_node.as_ref() {
        state.set_cache(Arc::clone(node));
    }

    logs.info(
        "main",
        format!(
            "starting lightsout-relay v{} mode={} region={}",
            env!("CARGO_PKG_VERSION"),
            config.mode.as_str(),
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

    if config.mode == Mode::All && config.turn_secrets().is_empty() {
        logs.warn(
            "turn",
            "TURN_SECRET unset: STUN enabled, TURN allocations disabled (fail closed 403)",
        );
    }

    let (shutdown_tx, shutdown_rx) = watch::channel(false);

    let self_registered = register_self(&state, cache_node.is_some());

    // Lightweight 1-second ticker for RPS/PPS counters, TTL pruning, and 60 s cache sweep.
    let tick_metrics = Arc::clone(&metrics);
    let tick_state = Arc::clone(&state);
    let tick_cache = cache_node.clone();
    let tick_logs = Arc::clone(&logs);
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
                        if let Err(err) = tick_state.limits.save_usage() {
                            tick_logs.warn("limits", err);
                        }
                    }
                    if secs % 3600 == 0 {
                        tick_logs.info("stats", tick_metrics.hourly_summary().to_string());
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
    let mut turn_hooks = TurnHooks::new(seen_tx);
    turn_hooks.limits = Some(Arc::clone(&limits_store));
    if config.access != AccessMode::Public || config.mode.runs_signal() {
        turn_hooks.evictions = Some(state.access.eviction_sender());
    }
    let turn_hooks = Arc::new(turn_hooks);
    state.set_turn(Arc::clone(&turn_hooks));

    if config.mode.runs_relay() {
        let bind_addr = SocketAddr::from(([0, 0, 0, 0], config.stun_port));
        let udp = match UdpSocket::bind(bind_addr).await {
            Ok(s) => Arc::new(s),
            Err(e) => {
                logs.error(
                    "turn",
                    format!("failed binding UDP port {}: {:?}", config.stun_port, e.kind()),
                );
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
        let listener = match TcpSocket::new_v4().and_then(|sock| {
            sock.set_reuseaddr(true)?;
            sock.set_nodelay(true)?;
            sock.bind(http_addr)?;
            sock.listen(1024)
        }) {
            Ok(l) => l,
            Err(e) => {
                logs.error(
                    "signal",
                    format!("failed binding TCP port {}: {:?}", config.port, e.kind()),
                );
                std::process::exit(1);
            }
        };
        logs.info(
            "signal",
            format!("HTTP/WS control plane listening on port {}", config.port),
        );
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
    if let Err(err) = limits_store.save_usage() {
        logs.warn("limits", err);
    }
    logs.info("main", "lightsout-relay stopped cleanly");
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
