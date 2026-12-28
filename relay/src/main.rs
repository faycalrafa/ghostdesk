use std::net::SocketAddr;
use std::sync::Arc;
use std::time::Duration;

use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::watch;

use lightsout_relay::config::{Config, Mode};
use lightsout_relay::logbuf::{LogBuffer, DEFAULT_LOG_CAPACITY};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::registry::NodeRegistration;
use lightsout_relay::relay_client::run_relay_heartbeat_client;
use lightsout_relay::turn::run_turn_server;
use lightsout_relay::{build_http_router, AppState};

#[tokio::main]
async fn main() {
    let logs = Arc::new(LogBuffer::new(DEFAULT_LOG_CAPACITY));
    let config = match Config::from_env() {
        Ok(c) => Arc::new(c),
        Err(e) => {
            logs.error("config", e);
            std::process::exit(2);
        }
    };

    if config.mode == Mode::Relay {
        #[allow(deprecated)]
        let _ = rustls::crypto::ring::default_provider().install_default();
    }

    let metrics = Arc::new(Metrics::new());
    let state = AppState::new(Arc::clone(&config), Arc::clone(&metrics), Arc::clone(&logs));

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

    if config.mode.runs_relay() && config.turn_secret.is_none() {
        logs.warn(
            "turn",
            "TURN_SECRET unset: STUN enabled, TURN allocations disabled (fail closed 403)",
        );
    }

    let (shutdown_tx, shutdown_rx) = watch::channel(false);

    // Register self in MODE=all if a public IP is known.
    if config.mode == Mode::All {
        if let Some(ip) = config.node_public_ip {
            state.registry.upsert(
                NodeRegistration {
                    node_id: config.node_id.clone(),
                    endpoint: format!("{ip}:{}", config.stun_port),
                    region: config.node_region.clone(),
                    lat: config.node_lat,
                    lon: config.node_lon,
                    capabilities: vec!["stun".to_string(), "turn".to_string()],
                    active_allocations: 0,
                    latency_hint_ms: Some(0),
                },
                Some(300),
            );
        }
    }

    // Lightweight 1-second ticker for RPS/PPS counters and TTL pruning.
    let tick_metrics = Arc::clone(&metrics);
    let tick_state = Arc::clone(&state);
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
                        tick_state.registry.prune_expired();
                    }
                }
                _ = tick_shutdown.changed() => break,
            }
        }
    });

    let mut tasks = Vec::new();

    if config.mode.runs_relay() {
        let bind_addr = SocketAddr::from(([0, 0, 0, 0], config.stun_port));
        let udp = match UdpSocket::bind(bind_addr).await {
            Ok(s) => Arc::new(s),
            Err(e) => {
                logs.error("turn", format!("failed binding UDP {bind_addr}: {e}"));
                std::process::exit(1);
            }
        };
        tasks.push(tokio::spawn(run_turn_server(
            udp,
            Arc::clone(&config),
            Arc::clone(&metrics),
            Arc::clone(&logs),
            shutdown_rx.clone(),
        )));
    }

    if config.mode == Mode::Relay {
        tasks.push(tokio::spawn(run_relay_heartbeat_client(
            Arc::clone(&config),
            Arc::clone(&metrics),
            Arc::clone(&logs),
            shutdown_rx.clone(),
        )));
    }

    if config.mode.runs_signal() {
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
            let server = axum::serve(listener, router).with_graceful_shutdown(async move {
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
