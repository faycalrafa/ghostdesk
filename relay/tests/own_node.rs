//! A public master as its own relay and caching node, and distance probes (R16, R17).
use std::sync::Arc;
use std::time::Duration;

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use serde_json::{json, Value};
use tokio::net::UdpSocket;
use tokio::sync::{mpsc, watch};

use lightsout_relay::cache::CacheStore;
use lightsout_relay::cache_node::CacheNode;
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::logbuf::{now_secs, LogBuffer};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::probe;
use lightsout_relay::self_node::{register_self, spawn_local_cache_node};
use lightsout_relay::session::Session;
use lightsout_relay::signal_msg::{ClientMsg, Outbox, MAX_OUTBOX_BYTES};
use lightsout_relay::turn::run_turn_server;
use lightsout_relay::AppState;

fn state_of(cfg: Config) -> Arc<AppState> {
    AppState::new(Arc::new(cfg), Arc::new(Metrics::new()), Arc::new(LogBuffer::silent(32)))
}

fn session(conn_id: u64, proved: &str) -> (Session, mpsc::UnboundedReceiver<String>) {
    let (tx, rx) = mpsc::unbounded_channel();
    let mut s = Session::new(conn_id, Outbox::new(tx), None);
    s.proved = Some(proved.to_string());
    (s, rx)
}

async fn next(rx: &mut mpsc::UnboundedReceiver<String>) -> Value {
    let text = tokio::time::timeout(Duration::from_secs(5), rx.recv()).await.unwrap().unwrap();
    serde_json::from_str(&text).unwrap()
}

fn msg(v: Value) -> ClientMsg {
    serde_json::from_value(v).unwrap()
}

#[tokio::test]
async fn probe_goes_to_the_node_and_back_once() {
    let mut cfg = Config::test_default(Mode::Signal);
    cfg.open_nodes = true;
    let state = state_of(cfg);
    let (node_id, other_id) = ("a".repeat(32), "b".repeat(32));
    let (mut client, mut client_rx) = session(1, &"c".repeat(32));
    let (mut node, mut node_rx) = session(2, &node_id);
    let (mut other, mut other_rx) = session(3, &other_id);
    for (s, rx, id) in [(&mut node, &mut node_rx, &node_id), (&mut other, &mut other_rx, &other_id)] {
        s.handle(msg(json!({ "type": "register", "node_id": id, "capabilities": ["cache_node"] })), &state).await;
        assert_eq!(next(rx).await["type"], "registered");
    }

    // Not listed yet: it is not asked.
    client.handle(msg(json!({ "type": "probe", "node_id": node_id, "n": 0 })), &state).await;
    assert_eq!(next(&mut client_rx).await["error"], "node not found");

    state.registry.set_listed(&node_id, "cache", true, 100);
    client.handle(msg(json!({ "type": "probe", "node_id": node_id, "n": 2 })), &state).await;
    let asked = next(&mut node_rx).await;
    assert_eq!((asked["type"].as_str(), asked["n"].as_u64()), (Some("probe"), Some(2)));
    let answer = json!({ "type": "probe_ok", "n": 2, "from": asked["from"] });

    // Another node cannot answer for it, and an answer counts once.
    other.handle(msg(answer.clone()), &state).await;
    assert!(client_rx.try_recv().is_err());
    node.handle(msg(answer.clone()), &state).await;
    assert_eq!(next(&mut client_rx).await, json!({ "type": "probe_ok", "node_id": node_id, "n": 2 }));
    node.handle(msg(answer), &state).await;
    assert!(client_rx.try_recv().is_err());

    // Who did not prove a device gets nothing, and there is a limit for the others.
    client.proved = None;
    client.handle(msg(json!({ "type": "probe", "node_id": node_id, "n": 0 })), &state).await;
    assert_eq!(next(&mut client_rx).await["error"], "not proved");
    client.proved = Some("c".repeat(32));
    for _ in 0..130 {
        client.handle(msg(json!({ "type": "probe", "node_id": node_id, "n": 0 })), &state).await;
    }
    assert_eq!(next(&mut client_rx).await["error"], "rate limited");
}

#[tokio::test]
async fn public_master_gives_credentials_for_its_own_relay() {
    let sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let addr = sock.local_addr().unwrap();
    let mut cfg = Config::test_default(Mode::All);
    cfg.turn_secret = None;
    cfg.node_id = "master-own".to_string();
    cfg.node_public_ip = Some(addr.ip());
    cfg.stun_port = addr.port();

    // Closed to strangers without OPEN_NODES: no TURN, and it does not claim any.
    let closed = state_of(cfg.clone());
    assert!(cfg.turn_secrets().is_empty());
    assert!(register_self(&closed, false));
    assert!(closed.registry.get_turn_target("master-own").is_none());

    cfg.open_nodes = true;
    let state = state_of(cfg);
    let (stop, stopped) = watch::channel(false);
    tokio::spawn(run_turn_server(sock, Arc::clone(&state.config), Arc::clone(&state.metrics), Arc::clone(&state.logs), stopped));
    assert!(register_self(&state, false));
    let (mut client, mut rx) = session(1, &"c".repeat(32));
    client.handle(msg(json!({ "type": "turn", "node_id": "master-own" })), &state).await;
    let got = next(&mut rx).await;
    assert_eq!(got["type"], "turn", "{got}");
    let (user, cred) = (got["username"].as_str().unwrap(), got["credential"].as_str().unwrap());
    assert_eq!(probe::relay_round_trip(addr, user, cred).await, Ok(()));
    let _ = stop.send(true);
}

#[tokio::test]
async fn own_cache_answers_probes_and_never_fills_its_queue() {
    let dir = std::env::temp_dir().join(format!("lo-own-{}", std::process::id()));
    let store = CacheStore::open(dir.to_str().unwrap(), 200 << 20, now_secs()).unwrap();
    let mut cfg = Config::test_default(Mode::All);
    cfg.node_id = "master-own".to_string();
    cfg.node_public_ip = None;
    let state = state_of(cfg);
    let (stop, stopped) = watch::channel(false);
    assert!(register_self(&state, true));
    spawn_local_cache_node(Arc::clone(&state), Arc::new(CacheNode::new(Some(Arc::new(store)))), stopped);

    let (mut client, mut rx) = session(1, &"c".repeat(32));
    client.handle(msg(json!({ "type": "probe", "node_id": "master-own", "n": 1 })), &state).await;
    assert_eq!(next(&mut rx).await, json!({ "type": "probe_ok", "node_id": "master-own", "n": 1 }));

    // More than the queue holds passes through it, 1 MiB for each of several givers.
    let part = BASE64_STD.encode(vec![7u8; 32_768]);
    let total = 32 * part.len() * 6;
    assert!(total > MAX_OUTBOX_BYTES);
    for k in 0..6u64 {
        let (mut giver, mut grx) = session(10 + k, &format!("{k:032x}"));
        let job = format!("{k:064x}");
        giver.handle(msg(json!({ "type": "job_put", "job": job, "to": ["d".repeat(32)], "till": now_secs() + 3600, "size": 32 * 32_768, "nodes": ["master-own"] })), &state).await;
        assert_eq!(next(&mut grx).await["type"], "job_go", "giver {k}");
        for n in 0..32 {
            giver.handle(msg(json!({ "type": "job_part", "job": job, "n": n, "data": part })), &state).await;
        }
        giver.handle(msg(json!({ "type": "job_end", "job": job })), &state).await;
        assert_eq!(next(&mut grx).await["type"], "job_kept", "giver {k}");
    }
    let _ = stop.send(true);
    let _ = std::fs::remove_dir_all(dir);
}
