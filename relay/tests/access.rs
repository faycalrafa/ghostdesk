use std::net::SocketAddr;
use std::path::PathBuf;
use std::sync::Arc;
use std::time::{Duration, Instant};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use futures_util::{SinkExt, StreamExt};
use ring::rand::SystemRandom;
use ring::signature::{EcdsaKeyPair, KeyPair, ECDSA_P256_SHA256_ASN1_SIGNING};
use serde_json::{json, Value};
use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::{mpsc, watch};
use tokio_tungstenite::tungstenite::Message;

use lightsout_relay::access::{AccessMode, AccessStore, Role};
use lightsout_relay::client::{ClientId, Reply};
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::identity::device_of_key;
use lightsout_relay::logbuf::{now_secs, LogBuffer};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::session::Session;
use lightsout_relay::signal_msg::{ClientMsg, Outbox};
use lightsout_relay::turn::{run_turn_server_with_hooks, Allocation, TurnHooks};
use lightsout_relay::{build_http_router, AppState};

type WsStream =
    tokio_tungstenite::WebSocketStream<tokio_tungstenite::MaybeTlsStream<tokio::net::TcpStream>>;

const SETUP_CODE: &str = "setup-code-0123456789abcdef";

struct TestKey {
    kp: EcdsaKeyPair,
    device: String,
    key_b64: String,
}

impl TestKey {
    fn new() -> Self {
        let rng = SystemRandom::new();
        let doc = EcdsaKeyPair::generate_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &rng).unwrap();
        let kp =
            EcdsaKeyPair::from_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, doc.as_ref(), &rng).unwrap();
        let point = kp.public_key().as_ref();
        Self {
            device: device_of_key(point).unwrap(),
            key_b64: BASE64_STD.encode(point),
            kp,
        }
    }

    fn sign(&self, text: &str) -> String {
        BASE64_STD.encode(
            self.kp
                .sign(&SystemRandom::new(), text.as_bytes())
                .unwrap()
                .as_ref(),
        )
    }
}

fn temp_dir(name: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("lo-access-{name}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).unwrap();
    dir
}

fn make_state(mode: AccessMode, dir: Option<&PathBuf>, setup: Option<&str>) -> Arc<AppState> {
    let mut cfg = Config::test_default(Mode::All);
    cfg.master_id = "master-acc".to_string();
    cfg.access = mode;
    cfg.setup_code = setup.map(String::from);
    let access = match dir {
        Some(d) => Arc::new(AccessStore::open(d, mode, cfg.setup_code.clone()).unwrap()),
        None => Arc::new(AccessStore::in_memory(mode, cfg.setup_code.clone())),
    };
    AppState::new_with_access(
        Arc::new(cfg),
        Arc::new(Metrics::new()),
        Arc::new(LogBuffer::silent(64)),
        access,
    )
}

async fn spawn_ws(state: Arc<AppState>) -> (SocketAddr, tokio::task::JoinHandle<()>) {
    let app = build_http_router(state);
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let handle = tokio::spawn(async move {
        let _ = axum::serve(listener, app).await;
    });
    (addr, handle)
}

async fn send_json(ws: &mut WsStream, msg: Value) {
    ws.send(Message::Text(msg.to_string().into())).await.unwrap();
}

async fn recv_json(ws: &mut WsStream) -> Value {
    let text = tokio::time::timeout(Duration::from_secs(5), ws.next())
        .await
        .unwrap()
        .unwrap()
        .unwrap()
        .into_text()
        .unwrap();
    serde_json::from_str(&text).unwrap()
}

async fn prove_raw(ws: &mut WsStream, tk: &TestKey) {
    send_json(ws, json!({ "type": "hello", "v": 1 })).await;
    let n = recv_json(ws).await;
    let sig = tk.sign(&format!(
        "lightsout-master-v1\nmaster-acc\n{}",
        n["nonce"].as_str().unwrap()
    ));
    send_json(
        ws,
        json!({ "type": "prove", "device": tk.device, "key": tk.key_b64, "sig": sig }),
    )
    .await;
}

fn all_client_msgs() -> Vec<Value> {
    vec![
        json!({ "type": "hello", "v": 1 }),
        json!({ "type": "prove", "device": "a".repeat(32), "key": "AA==", "sig": "AA==" }),
        json!({ "type": "directory" }),
        json!({ "type": "register", "node_id": "a".repeat(32), "endpoint": "198.51.100.1:3478" }),
        json!({ "type": "heartbeat", "node_id": "a".repeat(32) }),
        json!({ "type": "unregister", "node_id": "a".repeat(32) }),
        json!({ "type": "challenge_ok", "id": "c1", "seen": true }),
        json!({ "type": "selftest", "id": "0123456789abcdef", "endpoints": [] }),
        json!({ "type": "speed", "id": "s1" }),
        json!({ "type": "speed_part", "id": "s1", "data": "AA==" }),
        json!({ "type": "turn", "node_id": "n1" }),
        json!({ "type": "probe", "node_id": "n1", "n": 1 }),
        json!({ "type": "probe_ok", "n": 1, "from": 1 }),
        json!({ "type": "job_put", "job": "0".repeat(64), "to": ["b".repeat(32)], "till": 9999999999u64, "size": 10, "nodes": ["n1"] }),
        json!({ "type": "job_part", "job": "0".repeat(64), "n": 0, "data": "AA==" }),
        json!({ "type": "job_end", "job": "0".repeat(64) }),
        json!({ "type": "job_get", "job": "0".repeat(64) }),
        json!({ "type": "job_done", "done": { "job": "0".repeat(64), "by": "b".repeat(32), "key": "AA==", "at": 1, "sig": "AA==" } }),
        json!({ "type": "stored", "job": "0".repeat(64) }),
        json!({ "type": "store_no", "job": "0".repeat(64), "why": "full" }),
        json!({ "type": "holding", "jobs": [] }),
        json!({ "type": "fetched", "req": 1 }),
        json!({ "type": "enter", "code": "bad-code" }),
        json!({ "type": "people_set", "own": [], "friends": [] }),
        json!({ "type": "invite", "uses": 1, "days": 1 }),
        json!({ "type": "uninvite", "code": "deadbeef" }),
        json!({ "type": "remove", "device": "b".repeat(32) }),
        json!({ "type": "people" }),
        json!({ "type": "ping" }),
    ]
}

#[tokio::test]
async fn modes_roles_setup_code_and_persistence() {
    let dir = temp_dir("modes");
    let state = make_state(AccessMode::Owner, Some(&dir), Some(SETUP_CODE));
    let (addr, server) = spawn_ws(Arc::clone(&state)).await;
    let url = format!("ws://{addr}/ws");

    let owner = TestKey::new();
    let own_dev = TestKey::new();
    let friend = TestKey::new();
    let guest = TestKey::new();
    let stranger = TestKey::new();

    // First device claims owner using setup code.
    let (mut ws_o, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    prove_raw(&mut ws_o, &owner).await;
    send_json(&mut ws_o, json!({ "type": "enter", "code": SETUP_CODE })).await;
    let w = recv_json(&mut ws_o).await;
    assert_eq!(w["type"], "welcome");
    assert_eq!(w["role"], "owner");
    assert_eq!(w["features"], json!(["post", "limits"]));

    // Setup code is used up: stranger cannot reuse it.
    let (mut ws_s, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    prove_raw(&mut ws_s, &stranger).await;
    send_json(&mut ws_s, json!({ "type": "enter", "code": SETUP_CODE })).await;
    assert_eq!(recv_json(&mut ws_s).await["error"], "not allowed");

    // Owner sets own + friends (owner omitted -> owner stays).
    send_json(&mut ws_o, json!({ "type": "people_set", "own": [own_dev.device], "friends": [friend.device] })).await;
    assert_eq!(recv_json(&mut ws_o).await["type"], "ok");
    assert_eq!(state.access.role(&owner.device), Some(Role::Owner));
    assert_eq!(state.access.role(&own_dev.device), Some(Role::Own));
    assert_eq!(state.access.role(&friend.device), Some(Role::Friend));

    // Owner creates invite; plaintext code is NOT stored in access.json.
    send_json(&mut ws_o, json!({ "type": "invite", "uses": 2, "days": 7 })).await;
    let inv = recv_json(&mut ws_o).await;
    let raw_code = inv["code"].as_str().unwrap().to_string();
    assert_eq!(raw_code.len(), 12);
    let disk = std::fs::read_to_string(dir.join("access.json")).unwrap();
    assert!(!disk.contains(&raw_code));

    // Guest enters with invite code.
    let (mut ws_g, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    prove_raw(&mut ws_g, &guest).await;
    send_json(&mut ws_g, json!({ "type": "enter", "code": raw_code })).await;
    let wg = recv_json(&mut ws_g).await;
    assert_eq!(wg["role"], "guest");

    // Friend and guest cannot manage people.
    let (mut ws_f, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    prove_raw(&mut ws_f, &friend).await;
    assert_eq!(recv_json(&mut ws_f).await["role"], "friend");
    // Its code comes after the proof let it in: the connection stays.
    send_json(&mut ws_f, json!({ "type": "enter", "code": SETUP_CODE })).await;
    send_json(&mut ws_f, json!({ "type": "directory" })).await;
    assert_eq!(recv_json(&mut ws_f).await["type"], "directory");
    send_json(&mut ws_f, json!({ "type": "people" })).await;
    assert_eq!(recv_json(&mut ws_f).await["error"], "not allowed");
    send_json(&mut ws_g, json!({ "type": "invite", "uses": 1, "days": 1 })).await;
    assert_eq!(recv_json(&mut ws_g).await["error"], "not allowed");

    // Owner reads people -> invites shows 8-hex id, uninvite accepts id.
    send_json(&mut ws_o, json!({ "type": "people" })).await;
    let p = recv_json(&mut ws_o).await;
    assert_eq!(p["type"], "people");
    let inv_id = p["invites"][0]["code"].as_str().unwrap().to_string();
    assert_eq!(inv_id.len(), 8);
    assert_ne!(inv_id, raw_code);
    send_json(&mut ws_o, json!({ "type": "uninvite", "code": inv_id })).await;
    assert_eq!(recv_json(&mut ws_o).await["type"], "ok");

    // Own device creates another invite and uninvites by raw code.
    let (mut ws_own, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    prove_raw(&mut ws_own, &own_dev).await;
    assert_eq!(recv_json(&mut ws_own).await["role"], "own");
    send_json(&mut ws_own, json!({ "type": "invite", "uses": 1, "days": 1 })).await;
    let raw2 = recv_json(&mut ws_own).await["code"].as_str().unwrap().to_string();
    send_json(&mut ws_own, json!({ "type": "uninvite", "code": raw2 })).await;
    assert_eq!(recv_json(&mut ws_own).await["type"], "ok");

    // Restart keeps lists and setup code cannot be reused.
    server.abort();
    let restarted = make_state(AccessMode::Invite, Some(&dir), Some(SETUP_CODE));
    assert_eq!(restarted.access.role(&owner.device), Some(Role::Owner));
    assert_eq!(restarted.access.role(&own_dev.device), Some(Role::Own));
    assert_eq!(restarted.access.role(&friend.device), Some(Role::Friend));
    assert_eq!(restarted.access.role(&guest.device), Some(Role::Guest));
    assert!(restarted.access.enter(&stranger.device, SETUP_CODE, None, now_secs()).is_err());

    // Public mode reports role "public" and features.
    let pub_state = make_state(AccessMode::Public, None, None);
    let (pub_addr, pub_srv) = spawn_ws(pub_state).await;
    let (mut ws_p, _) = tokio_tungstenite::connect_async(format!("ws://{pub_addr}/ws")).await.unwrap();
    prove_raw(&mut ws_p, &stranger).await;
    let wp = recv_json(&mut ws_p).await;
    assert_eq!(wp["role"], "public");
    assert_eq!(wp["features"], json!(["post", "limits"]));
    pub_srv.abort();
    let _ = std::fs::remove_dir_all(dir);
}

#[tokio::test]
async fn stranger_gets_not_allowed_for_every_client_msg_variant() {
    let state = make_state(AccessMode::Owner, None, Some(SETUP_CODE));
    let tk = TestKey::new();
    let nonce_str = "0123456789abcdef";
    let _ = nonce_str;

    for raw in all_client_msgs() {
        // 1. Before prove: only hello, prove, and token-auth messages pass gate.
        let (tx, mut rx) = mpsc::unbounded_channel();
        let mut s = Session::new(1, Outbox::new(tx), None);
        let msg: ClientMsg = serde_json::from_value(raw.clone()).unwrap();
        let kind = raw["type"].as_str().unwrap();
        s.handle(msg, &state).await;
        if kind != "hello" && kind != "prove" {
            let reply: Value = serde_json::from_str(&rx.try_recv().unwrap()).unwrap();
            assert_eq!(reply["error"], "not allowed", "before prove: {kind}");
            assert!(s.should_close(), "should close before prove: {kind}");
            // After close, further messages are dropped.
            s.handle(ClientMsg::Ping, &state).await;
            assert!(rx.try_recv().is_err(), "after close: {kind}");
        }

        // 2. While pending_device (after valid prove, before welcome): ONLY enter passes.
        let (tx2, mut rx2) = mpsc::unbounded_channel();
        let mut s2 = Session::new(2, Outbox::new(tx2), None);
        s2.handle(ClientMsg::Hello { v: 1 }, &state).await;
        let nonce_val: Value = serde_json::from_str(&rx2.try_recv().unwrap()).unwrap();
        let sig = tk.sign(&format!("lightsout-master-v1\nmaster-acc\n{}", nonce_val["nonce"].as_str().unwrap()));
        s2.handle(ClientMsg::Prove { device: tk.device.clone(), key: tk.key_b64.clone(), sig }, &state).await;
        assert!(s2.pending_device.is_some());
        assert!(s2.proved.is_none());

        let msg2: ClientMsg = serde_json::from_value(raw.clone()).unwrap();
        s2.handle(msg2, &state).await;
        let reply2: Value = serde_json::from_str(&rx2.try_recv().unwrap()).unwrap();
        assert_eq!(reply2["error"], "not allowed", "while pending: {kind}");
        assert!(s2.should_close(), "should close while pending: {kind}");
        s2.handle(ClientMsg::Ping, &state).await;
        assert!(rx2.try_recv().is_err(), "after pending close: {kind}");
    }
}

#[test]
fn five_wrong_codes_block_and_damaged_file_locks_down() {
    let store = AccessStore::in_memory(AccessMode::Owner, Some(SETUP_CODE.to_string()));
    let ip = Some("198.51.100.7".parse().unwrap());
    let now = now_secs();
    for _ in 0..5 {
        assert!(store.enter(&"a".repeat(32), "wrong-code-1234", ip, now).is_err());
    }
    // Even the real setup code is refused during the 10-minute block.
    assert!(store.enter(&"a".repeat(32), SETUP_CODE, ip, now + 60).is_err());
    // Allowed again after 10 minutes.
    assert_eq!(store.enter(&"a".repeat(32), SETUP_CODE, ip, now + 601), Ok(Role::Owner));

    // Damaged access.json becomes access.json.damaged and blocks even Public mode.
    let dir = temp_dir("damaged");
    std::fs::write(dir.join("access.json"), b"{ not json").unwrap();
    let damaged = AccessStore::open(&dir, AccessMode::Public, None).unwrap();
    assert!(damaged.is_damaged());
    assert!(dir.join("access.json.damaged").exists());
    assert!(!dir.join("access.json").exists());
    assert_eq!(damaged.role(&"b".repeat(32)), None);
    let _ = std::fs::remove_dir_all(dir);
}

#[tokio::test]
async fn remove_ends_open_session_and_allocation_within_5s() {
    let state = make_state(AccessMode::Owner, None, Some(SETUP_CODE));
    let owner = TestKey::new();
    let friend = TestKey::new();
    state.access.enter(&owner.device, SETUP_CODE, None, now_secs()).unwrap();
    // Two connections of one device use the code at the same time: both are let in.
    assert!(state.access.enter(&owner.device, SETUP_CODE, None, now_secs()).is_ok());
    state.access.people_set(vec![], vec![friend.device.clone()]).unwrap();

    let sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let mut hooks = TurnHooks::new(mpsc::channel(1).0);
    hooks.evictions = Some(state.access.eviction_sender());
    let hooks = Arc::new(hooks);
    let (stop_tx, stop_rx) = watch::channel(false);
    tokio::spawn(run_turn_server_with_hooks(
        sock, Arc::clone(&state.config), Arc::clone(&state.metrics), Arc::clone(&state.logs),
        Arc::clone(&hooks), stop_rx,
    ));

    // Insert a living allocation carrying the friend's 16-char mark.
    let relay_sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let relayed_addr = relay_sock.local_addr().unwrap();
    let client_addr: SocketAddr = "127.0.0.1:45001".parse().unwrap();
    let client_id = ClientId::Udp(client_addr);
    let mark: String = friend.device.chars().take(16).collect();
    {
        let mut map = hooks.allocs.write().await;
        map.by_relay_port.insert(relayed_addr.port(), client_id);
        map.by_client.insert(client_id, Allocation {
            id: 1, user: mark.clone(), mark, mark_state: None, _permit: None,
            reply: Reply::Udp(Arc::clone(&relay_sock), client_addr),
            relay_socket: relay_sock, relayed_addr,
            last_peer: std::sync::Mutex::new(None),
            bytes_in: 0.into(), bytes_out: 0.into(), last_used: 0.into(),
            created: Instant::now(), key: [0u8; 16],
            expires_at: Instant::now() + Duration::from_secs(300),
            permissions: Default::default(), channels: Default::default(),
            peer_to_channel: Default::default(),
            task: tokio::spawn(std::future::pending()),
        });
    }

    let (addr, server) = spawn_ws(Arc::clone(&state)).await;
    let url = format!("ws://{addr}/ws");
    let (mut ws_o, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    prove_raw(&mut ws_o, &owner).await;
    assert_eq!(recv_json(&mut ws_o).await["role"], "owner");

    let (mut ws_f, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    prove_raw(&mut ws_f, &friend).await;
    assert_eq!(recv_json(&mut ws_f).await["role"], "friend");

    send_json(&mut ws_o, json!({ "type": "remove", "device": friend.device })).await;
    assert_eq!(recv_json(&mut ws_o).await["type"], "ok");

    // A plain relay node has no list of its own: the master decided.
    let mut node = Config::test_default(Mode::Relay);
    node.access = AccessMode::Owner;
    let node = AppState::new(Arc::new(node), Arc::new(Metrics::new()), Arc::new(LogBuffer::silent(64)));
    assert!(node.limits.try_acquire_alloc(&friend.device[..16]).is_ok());

    // Its credential is worth nothing any more, however long it still lives.
    let friend_mark = &friend.device[..16];
    assert_eq!(state.limits.try_acquire_alloc(friend_mark).err(), Some("Forbidden"));
    assert!(state.limits.try_acquire_alloc(&owner.device[..16]).is_ok());

    // Friend's open WS closes promptly.
    let closed = tokio::time::timeout(Duration::from_secs(5), async {
        while let Some(Ok(frame)) = ws_f.next().await {
            if matches!(frame, Message::Close(_)) {
                return true;
            }
        }
        true
    }).await;
    assert_eq!(closed, Ok(true));

    // Friend's allocation is removed promptly.
    let gone = tokio::time::timeout(Duration::from_secs(5), async {
        loop {
            let map = hooks.allocs.read().await;
            if map.by_client.is_empty() && map.by_relay_port.is_empty() {
                break;
            }
            drop(map);
            tokio::time::sleep(Duration::from_millis(20)).await;
        }
    }).await;
    assert!(gone.is_ok(), "allocation should be evicted within 5 s");

    let _ = stop_tx.send(true);
    server.abort();
}

#[tokio::test]
async fn a_server_added_by_its_address_takes_the_id_made_from_it() {
    let mut cfg = Config::test_default(Mode::All);
    assert_eq!(cfg.host_id(), None);
    for (url, id) in [
        // The same three as in test_servers.c and MastersTest.kt.
        ("https://relay.example.com:8443", "relay-example-c-46c7ad83dae2a907"),
        ("https://Relay.example.com", "relay-example-c-c5294ed03a553459"),
        ("https://relay.example.com:443/", "relay-example-c-c5294ed03a553459"),
        ("https://203.0.113.20", "203-0-113-20-89d523ed9039790f"),
    ] {
        cfg.public_url = Some(url.to_string());
        assert_eq!(cfg.host_id().as_deref(), Some(id));
    }
    cfg.master_id = "home-1".to_string();
    cfg.access = AccessMode::Public;
    let state = AppState::new_with_access(
        Arc::new(cfg),
        Arc::new(Metrics::new()),
        Arc::new(LogBuffer::silent(64)),
        Arc::new(AccessStore::in_memory(AccessMode::Public, None)),
    );
    let (addr, server) = spawn_ws(state).await;
    let tk = TestKey::new();
    for (id, good) in [("home-1", true), ("203-0-113-20-89d523ed9039790f", true), ("203-0-113-20-0000000000000000", false)] {
        let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/ws")).await.unwrap();
        send_json(&mut ws, json!({ "type": "hello", "v": 1 })).await;
        let nonce = recv_json(&mut ws).await["nonce"].as_str().unwrap().to_string();
        let sig = tk.sign(&format!("lightsout-master-v1\n{id}\n{nonce}"));
        send_json(&mut ws, json!({ "type": "prove", "device": tk.device, "key": tk.key_b64, "sig": sig })).await;
        assert_eq!(recv_json(&mut ws).await["type"] == "welcome", good, "{id}");
    }
    server.abort();
}
