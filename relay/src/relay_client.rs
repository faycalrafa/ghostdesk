use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::time::Duration;

use futures_util::{SinkExt, StreamExt};
use tokio::sync::watch;
use tokio_tungstenite::tungstenite::Message;

use crate::config::Config;
use crate::logbuf::LogBuffer;
use crate::metrics::Metrics;

/// Connects a `MODE=relay` instance to `SIGNAL_URL` and maintains TTL registration via heartbeat.
pub async fn run_relay_heartbeat_client(
    config: Arc<Config>,
    metrics: Arc<Metrics>,
    logs: Arc<LogBuffer>,
    mut shutdown: watch::Receiver<bool>,
) {
    let Some(signal_url) = config.signal_url.clone() else {
        logs.error("relay-client", "SIGNAL_URL missing; heartbeat disabled");
        return;
    };

    let endpoint = format!(
        "{}:{}",
        config
            .node_public_ip
            .map(|ip| ip.to_string())
            .unwrap_or_else(|| "0.0.0.0".to_string()),
        config.stun_port
    );

    let mut backoff = Duration::from_secs(1);
    let max_backoff = Duration::from_secs(30);

    loop {
        if *shutdown.borrow() {
            break;
        }
        logs.info("relay-client", format!("connecting to {signal_url}"));

        match tokio_tungstenite::connect_async(&signal_url).await {
            Ok((ws, _)) => {
                backoff = Duration::from_secs(1);
                logs.info("relay-client", "connected to signaling server");
                let (mut sink, mut stream) = ws.split();

                let register_msg = serde_json::json!({
                    "type": "register",
                    "node_id": config.node_id,
                    "endpoint": endpoint,
                    "region": config.node_region,
                    "lat": config.node_lat,
                    "lon": config.node_lon,
                    "capabilities": ["stun", "turn"],
                    "active_allocations": metrics.turn_allocations_active.load(Ordering::Relaxed),
                    "auth_token": config.signal_auth_token,
                });
                if sink
                    .send(Message::Text(register_msg.to_string().into()))
                    .await
                    .is_err()
                {
                    metrics.inc_error();
                    logs.warn("relay-client", "failed sending register message");
                    continue;
                }

                let mut hb_tick =
                    tokio::time::interval(Duration::from_secs(config.heartbeat_interval_secs));
                hb_tick.tick().await; // skip immediate tick right after register

                loop {
                    tokio::select! {
                        _ = hb_tick.tick() => {
                            let hb = serde_json::json!({
                                "type": "heartbeat",
                                "node_id": config.node_id,
                                "active_allocations": metrics.turn_allocations_active.load(Ordering::Relaxed),
                                "auth_token": config.signal_auth_token,
                            });
                            if sink.send(Message::Text(hb.to_string().into())).await.is_err() {
                                logs.warn("relay-client", "heartbeat send failed; reconnecting");
                                break;
                            }
                        }
                        frame = stream.next() => {
                            match frame {
                                Some(Ok(Message::Close(_))) | None => {
                                    logs.warn("relay-client", "signaling connection closed");
                                    break;
                                }
                                Some(Err(e)) => {
                                    metrics.inc_error();
                                    logs.warn("relay-client", format!("signaling read error: {e}"));
                                    break;
                                }
                                _ => {}
                            }
                        }
                        _ = shutdown.changed() => {
                            let unreg = serde_json::json!({
                                "type": "unregister",
                                "node_id": config.node_id,
                                "auth_token": config.signal_auth_token,
                            });
                            let _ = sink.send(Message::Text(unreg.to_string().into())).await;
                            let _ = sink.close().await;
                            logs.info("relay-client", "unregistered and disconnected cleanly");
                            return;
                        }
                    }
                }
            }
            Err(e) => {
                metrics.inc_error();
                logs.warn(
                    "relay-client",
                    format!("connect failed ({e}); retrying in {}s", backoff.as_secs()),
                );
            }
        }

        tokio::select! {
            _ = tokio::time::sleep(backoff) => {
                backoff = (backoff * 2).min(max_backoff);
            }
            _ = shutdown.changed() => break,
        }
    }
}
