use std::net::{IpAddr, SocketAddr};
use std::sync::Arc;
use std::time::Duration;

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use futures_util::{SinkExt, StreamExt};
use ring::rand::SystemRandom;
use ring::signature::{EcdsaKeyPair, KeyPair, ECDSA_P256_SHA256_ASN1_SIGNING};
use sha2::{Digest, Sha256};
use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::watch;
use tokio_tungstenite::tungstenite::Message;

use lightsout_relay::challenge::{run_challenges, run_one_challenge};
use lightsout_relay::checks::{self, CheckState};
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::identity::device_of_key;
use lightsout_relay::logbuf::LogBuffer;
use lightsout_relay::metrics::Metrics;
use lightsout_relay::probe;
use lightsout_relay::scores::{Class, ScoreBoard, Verdict};
use lightsout_relay::stun_wire::{StunBuilder, StunMessage, ATTR_XOR_MAPPED_ADDRESS, MSG_BINDING_REQUEST, MSG_BINDING_RESPONSE};
use lightsout_relay::turn::run_turn_server;
use lightsout_relay::{build_http_router, AppState};

type WsStream = tokio_tungstenite::WebSocketStream<tokio_tungstenite::MaybeTlsStream<tokio::net::TcpStream>>;

struct TestKey { kp: EcdsaKeyPair, device: String, key_b64: String }

impl TestKey {
    fn new() -> Self {
        let rng = SystemRandom::new();
        let doc = EcdsaKeyPair::generate_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &rng).unwrap();
        let kp = EcdsaKeyPair::from_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, doc.as_ref(), &rng).unwrap();
        let point = kp.public_key().as_ref();
        Self { device: device_of_key(point).unwrap(), key_b64: BASE64_STD.encode(point), kp }
    }
    fn sign(&self, text: &str) -> String {
        BASE64_STD.encode(self.kp.sign(&SystemRandom::new(), text.as_bytes()).unwrap().as_ref())
    }
}

fn hex_sha256(data: &[u8]) -> String {
    Sha256::digest(data).iter().map(|b| format!("{b:02x}")).collect()
}

async fn send_json(ws: &mut WsStream, msg: serde_json::Value) {
    ws.send(Message::Text(msg.to_string().into())).await.unwrap();
}

async fn recv_json(ws: &mut WsStream) -> serde_json::Value {
    let text = tokio::time::timeout(Duration::from_secs(5), ws.next()).await.unwrap().unwrap().unwrap().into_text().unwrap();
    serde_json::from_str(&text).unwrap()
}

async fn handshake(ws: &mut WsStream, tk: &TestKey, master: &str) {
    send_json(ws, serde_json::json!({ "type": "hello", "v": 1 })).await;
    let n = recv_json(ws).await;
    let sig = tk.sign(&format!("lightsout-master-v1\n{master}\n{}", n["nonce"].as_str().unwrap()));
    send_json(ws, serde_json::json!({ "type": "prove", "device": tk.device, "key": tk.key_b64, "sig": sig })).await;
    assert_eq!(recv_json(ws).await["type"], "welcome");
}

async fn spawn_turn(secret: &str) -> (SocketAddr, watch::Sender<bool>) {
    let sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let addr = sock.local_addr().unwrap();
    let mut cfg = Config::test_default(Mode::All);
    cfg.turn_secret = Some(secret.to_string());
    let (tx, rx) = watch::channel(false);
    tokio::spawn(run_turn_server(sock, Arc::new(cfg), Arc::new(Metrics::new()), Arc::new(LogBuffer::silent(32)), rx));
    (addr, tx)
}

async fn spawn_master() -> (SocketAddr, Arc<AppState>) {
    let mut cfg = Config::test_default(Mode::Signal);
    cfg.master_id = "master-ch".to_string();
    cfg.challenge_secs = 10;
    cfg.open_nodes = true;
    let state = AppState::new(Arc::new(cfg), Arc::new(Metrics::new()), Arc::new(LogBuffer::silent(64)));
    let app = build_http_router(Arc::clone(&state));
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    tokio::spawn(async move { let _ = axum::serve(listener, app).await; });
    (addr, state)
}

#[test]
fn scoreboard_eviction_backoff_and_decay() {
    let mut sb = ScoreBoard::new();
    let ip: IpAddr = "198.51.100.1".parse().unwrap();

    // 3 consecutive failures evict for 600 s.
    assert_eq!(sb.push("n1", Some(ip), Class::Relay, false, 1000), Verdict::Keep(0));
    assert_eq!(sb.push("n1", Some(ip), Class::Relay, false, 1010), Verdict::Keep(0));
    assert_eq!(sb.push("n1", Some(ip), Class::Relay, false, 1020), Verdict::Evict { retry_after: 600 });

    assert_eq!(sb.may_register("n1", Some(ip), Class::Relay, 1020), Err(600));
    assert_eq!(sb.may_register("n1", Some(ip), Class::Relay, 1619), Err(1));
    assert_eq!(sb.may_register("other", Some(ip), Class::Relay, 1020), Err(600));
    assert_eq!(sb.may_register("n1", Some(ip), Class::Relay, 1620), Ok(()));

    // Second eviction within 24 h doubles to 1200 s.
    sb.push("n1", Some(ip), Class::Relay, false, 1620);
    sb.push("n1", Some(ip), Class::Relay, false, 1630);
    assert_eq!(sb.push("n1", Some(ip), Class::Relay, false, 1640), Verdict::Evict { retry_after: 1200 });

    // After 86 400 s without eviction, strike count resets to 600 s.
    let later = 1640 + 86_400;
    sb.push("n1", Some(ip), Class::Relay, false, later);
    sb.push("n1", Some(ip), Class::Relay, false, later + 1);
    assert_eq!(sb.push("n1", Some(ip), Class::Relay, false, later + 2), Verdict::Evict { retry_after: 600 });
}

#[test]
fn scoreboard_five_of_ten_evicts_six_keeps() {
    let mut sb = ScoreBoard::new();
    // Alternating T/F never hits 3 consecutive failures, so eviction proves the <60% rule.
    let seq = [true, false, true, false, true, false, true, false, true, false];
    let mut evicted = None;
    for (i, pass) in seq.into_iter().enumerate() {
        if let Verdict::Evict { retry_after } = sb.push("n5", None, Class::Relay, pass, 100 + i as u64) {
            evicted = Some(retry_after);
            break;
        }
    }
    assert_eq!(evicted, Some(600));
    assert_eq!(sb.last_reason("n5", Class::Relay), "low reliability");

    let mut sb2 = ScoreBoard::new();
    let seq_ok = [true, true, true, true, true, false, false, true, false, false];
    let mut last = Verdict::Keep(0);
    for (i, pass) in seq_ok.into_iter().enumerate() {
        last = sb2.push("n6", None, Class::Relay, pass, 100 + i as u64);
    }
    assert_eq!(last, Verdict::Keep(60));
}

#[tokio::test]
async fn node_listed_after_one_pass_and_recall() {
    let (stun_addr, stun_tx) = spawn_turn("sec-ok").await;
    let (ws_addr, state) = spawn_master().await;
    let (ch_tx, ch_rx) = watch::channel(false);
    tokio::spawn(run_challenges(Arc::clone(&state), ch_rx));

    let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://{ws_addr}/ws")).await.unwrap();
    let tk = TestKey::new();
    handshake(&mut ws, &tk, "master-ch").await;
    send_json(&mut ws, serde_json::json!({
        "type": "register", "node_id": tk.device, "endpoint": stun_addr.to_string(),
        "capabilities": ["stun", "turn", "cache_node"], "turn_secret": "sec-ok",
    })).await;
    assert_eq!(recv_json(&mut ws).await["type"], "registered");
    assert_eq!(state.registry.directory(None, None, None).relays.len(), 0);

    // Wait for background run_challenges to send the first challenge.
    let c1 = recv_json(&mut ws).await;
    assert_eq!(c1["type"], "challenge");
    let block1 = BASE64_STD.decode(c1["store"].as_str().unwrap()).unwrap();
    let sha1 = hex_sha256(&block1);
    send_json(&mut ws, serde_json::json!({ "type": "challenge_ok", "id": c1["id"], "seen": true })).await;

    // Poll briefly until relay pass completes and lists the node (cache still pending recall).
    let mut listed = false;
    for _ in 0..40 {
        if state.registry.directory(None, None, None).relays.len() == 1 { listed = true; break; }
        tokio::time::sleep(Duration::from_millis(100)).await;
    }
    assert!(listed, "relay should be listed after one pass");
    assert_eq!(state.registry.directory(None, None, None).caches.len(), 0);

    // Second challenge includes recall -> cache listed after first right recall.
    let target = state.registry.challenge_targets().into_iter().find(|t| t.node_id == tk.device).unwrap();
    let st = Arc::clone(&state);
    let runner = tokio::spawn(async move { run_one_challenge(st, target).await });
    let c2 = recv_json(&mut ws).await;
    assert_eq!(c2["recall"], c1["id"]);
    send_json(&mut ws, serde_json::json!({ "type": "challenge_ok", "id": c2["id"], "seen": true, "sha": sha1 })).await;
    runner.await.unwrap();
    assert_eq!(state.registry.directory(None, None, None).caches.len(), 1);

    let _ = ch_tx.send(true);
    let _ = stun_tx.send(true);
}

#[tokio::test]
async fn foreign_stun_server_never_listed() {
    let (stun_addr, stun_tx) = spawn_turn("sec-foreign").await;
    let (ws_addr, state) = spawn_master().await;
    let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://{ws_addr}/ws")).await.unwrap();
    let tk = TestKey::new();
    handshake(&mut ws, &tk, "master-ch").await;
    send_json(&mut ws, serde_json::json!({
        "type": "register", "node_id": tk.device, "endpoint": stun_addr.to_string(),
        "capabilities": ["stun", "turn"], "turn_secret": "sec-foreign",
    })).await;
    assert_eq!(recv_json(&mut ws).await["type"], "registered");

    let target = state.registry.challenge_targets().into_iter().find(|t| t.node_id == tk.device).unwrap();
    let st = Arc::clone(&state);
    let runner = tokio::spawn(async move { run_one_challenge(st, target).await });
    let c = recv_json(&mut ws).await;
    // Foreign server: registrant never saw the txn.
    send_json(&mut ws, serde_json::json!({ "type": "challenge_ok", "id": c["id"], "seen": false })).await;
    runner.await.unwrap();
    assert_eq!(state.registry.directory(None, None, None).relays.len(), 0);
    let _ = stun_tx.send(true);
}

#[tokio::test]
async fn wrong_cache_block_evicts_cache_keeps_turn() {
    let (stun_addr, stun_tx) = spawn_turn("sec-cache").await;
    let (ws_addr, state) = spawn_master().await;
    let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://{ws_addr}/ws")).await.unwrap();
    let tk = TestKey::new();
    handshake(&mut ws, &tk, "master-ch").await;
    send_json(&mut ws, serde_json::json!({
        "type": "register", "node_id": tk.device, "endpoint": stun_addr.to_string(),
        "capabilities": ["stun", "turn", "cache_node"], "turn_secret": "sec-cache",
    })).await;
    assert_eq!(recv_json(&mut ws).await["type"], "registered");

    // First pass: relay passes and cache stores block.
    let target = state.registry.challenge_targets().into_iter().find(|t| t.node_id == tk.device).unwrap();
    let st = Arc::clone(&state);
    let r0 = tokio::spawn(async move { run_one_challenge(st, target).await });
    let c0 = recv_json(&mut ws).await;
    send_json(&mut ws, serde_json::json!({ "type": "challenge_ok", "id": c0["id"], "seen": true })).await;
    r0.await.unwrap();
    assert_eq!(state.registry.directory(None, None, None).relays.len(), 1);

    // Three wrong recall hashes evict cache_node while relay/turn stays listed.
    let bad_sha = "0".repeat(64);
    let mut got_evicted = false;
    for _ in 0..3 {
        let t = state.registry.challenge_targets().into_iter().find(|t| t.node_id == tk.device).unwrap();
        let st = Arc::clone(&state);
        let r = tokio::spawn(async move { run_one_challenge(st, t).await });
        let c = recv_json(&mut ws).await;
        send_json(&mut ws, serde_json::json!({ "type": "challenge_ok", "id": c["id"], "seen": true, "sha": bad_sha })).await;
        r.await.unwrap();
    }
    let ev = recv_json(&mut ws).await;
    if ev["type"] == "evicted" && ev["class"] == "cache" { got_evicted = true; }
    assert!(got_evicted);
    assert_eq!(state.registry.directory(None, None, None).caches.len(), 0);
    assert_eq!(state.registry.directory(None, None, None).relays.len(), 1);
    assert!(state.registry.get_turn_target(&tk.device).is_some());
    let _ = stun_tx.send(true);
}

#[tokio::test]
async fn turn_credentials_work_and_eleventh_refused() {
    let (stun_addr, stun_tx) = spawn_turn("sec-turn").await;
    let (ws_addr, state) = spawn_master().await;
    let (mut ws_node, _) = tokio_tungstenite::connect_async(format!("ws://{ws_addr}/ws")).await.unwrap();
    let (mut ws_cli, _) = tokio_tungstenite::connect_async(format!("ws://{ws_addr}/ws")).await.unwrap();
    let tk_n = TestKey::new();
    let tk_c = TestKey::new();
    handshake(&mut ws_node, &tk_n, "master-ch").await;
    handshake(&mut ws_cli, &tk_c, "master-ch").await;

    send_json(&mut ws_node, serde_json::json!({
        "type": "register", "node_id": tk_n.device, "endpoint": stun_addr.to_string(),
        "capabilities": ["stun", "turn"], "turn_secret": "sec-turn",
    })).await;
    assert_eq!(recv_json(&mut ws_node).await["type"], "registered");
    state.registry.set_listed(&tk_n.device, "relay", true, 100);

    // 1st turn credential works against real run_turn_server.
    send_json(&mut ws_cli, serde_json::json!({ "type": "turn", "node_id": tk_n.device })).await;
    let t1 = recv_json(&mut ws_cli).await;
    assert_eq!(t1["type"], "turn");
    assert_eq!(t1["ttl"], 3600);
    let user = t1["username"].as_str().unwrap();
    let cred = t1["credential"].as_str().unwrap();
    assert_eq!(probe::relay_round_trip(stun_addr, user, cred).await, Ok(()));

    // Remaining 9 succeed, 11th is refused.
    for _ in 0..9 {
        send_json(&mut ws_cli, serde_json::json!({ "type": "turn", "node_id": tk_n.device })).await;
        assert_eq!(recv_json(&mut ws_cli).await["type"], "turn");
    }
    send_json(&mut ws_cli, serde_json::json!({ "type": "turn", "node_id": tk_n.device })).await;
    assert_eq!(recv_json(&mut ws_cli).await["type"], "error");
    let _ = stun_tx.send(true);
}

#[tokio::test]
async fn selftest_validation_and_speed_limit() {
    let (tx, mut rx) = tokio::sync::mpsc::unbounded_channel();
    let mut cs = CheckState::default();

    // Private IP rejected when allow_private is false.
    let priv_eps = ["10.0.0.1:3478", "10.0.0.1:3479", "10.0.0.1:3480"].map(String::from);
    checks::selftest(&mut cs, "0123456789abcdef", &priv_eps, false, &tx).await;
    assert_eq!(serde_json::from_str::<serde_json::Value>(&rx.recv().await.unwrap()).unwrap()["error"], "invalid");

    // Mixed IPs rejected.
    let mixed = ["198.51.100.1:3478", "198.51.100.2:3478", "198.51.100.1:3479"].map(String::from);
    checks::selftest(&mut cs, "0123456789abcdef", &mixed, false, &tx).await;
    assert_eq!(serde_json::from_str::<serde_json::Value>(&rx.recv().await.unwrap()).unwrap()["error"], "invalid");

    // Three local STUN responders succeed.
    let mut eps = Vec::new();
    for _ in 0..3 {
        let s = UdpSocket::bind("127.0.0.1:0").await.unwrap();
        eps.push(s.local_addr().unwrap().to_string());
        tokio::spawn(async move {
            let mut buf = [0u8; 512];
            if let Ok((n, from)) = s.recv_from(&mut buf).await {
                if let Some(m) = StunMessage::parse(&buf[..n]) {
                    if m.msg_type == MSG_BINDING_REQUEST {
                        let resp = StunBuilder::new(MSG_BINDING_RESPONSE, m.txn_id).attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS, from).build(None, true);
                        let _ = s.send_to(&resp, from).await;
                    }
                }
            }
        });
    }
    checks::selftest(&mut cs, "0123456789abcdef", &eps, true, &tx).await;
    let res: serde_json::Value = serde_json::from_str(&rx.recv().await.unwrap()).unwrap();
    assert_eq!(res["reached"], serde_json::json!([true, true, true]));

    // Speed test returns speed_go, finishes after 32 chunks, and rejects immediate retry.
    checks::speed_start(&mut cs, "spd-1", &tx);
    assert_eq!(serde_json::from_str::<serde_json::Value>(&rx.recv().await.unwrap()).unwrap()["type"], "speed_go");
    let chunk = BASE64_STD.encode(vec![7u8; 32_768]);
    for _ in 0..32 {
        checks::speed_part(&mut cs, "spd-1", &chunk, &tx);
    }
    assert_eq!(serde_json::from_str::<serde_json::Value>(&rx.recv().await.unwrap()).unwrap()["type"], "speed");
    checks::speed_start(&mut cs, "spd-2", &tx);
    assert_eq!(serde_json::from_str::<serde_json::Value>(&rx.recv().await.unwrap()).unwrap()["error"], "rate limited");
}
