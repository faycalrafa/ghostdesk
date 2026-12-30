use std::sync::Arc;
use std::time::{Duration, Instant};

use axum::body::{to_bytes, Body};
use axum::http::{header, Request, StatusCode};
use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use futures_util::{SinkExt, StreamExt};
use ring::rand::SystemRandom;
use ring::signature::{EcdsaKeyPair, KeyPair, ECDSA_P256_SHA256_ASN1_SIGNING};
use tokio::net::TcpListener;
use tokio_tungstenite::tungstenite::Message;
use tower::ServiceExt;

use lightsout_relay::config::{Config, Mode};
use lightsout_relay::identity::{device_of_key, verify_done, verify_proof, Nonces, NONCE_TTL_SECS};
use lightsout_relay::logbuf::LogBuffer;
use lightsout_relay::masters::{builtin, parse_list};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::registry::{NodeRegistration, NodeRegistry};
use lightsout_relay::{build_http_router, AppState};

struct TestKey {
    kp: EcdsaKeyPair,
    device: String,
    key_b64: String,
}

impl TestKey {
    fn new() -> Self {
        let rng = SystemRandom::new();
        let doc = EcdsaKeyPair::generate_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &rng).unwrap();
        let kp = EcdsaKeyPair::from_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, doc.as_ref(), &rng)
            .unwrap();
        let point = kp.public_key().as_ref();
        let device = device_of_key(point).unwrap();
        let key_b64 = BASE64_STD.encode(point);
        Self {
            kp,
            device,
            key_b64,
        }
    }

    fn sign(&self, text: &str) -> String {
        let rng = SystemRandom::new();
        let sig = self.kp.sign(&rng, text.as_bytes()).unwrap();
        BASE64_STD.encode(sig.as_ref())
    }
}

fn make_state(cfg: Config) -> Arc<AppState> {
    AppState::new(
        Arc::new(cfg),
        Arc::new(Metrics::new()),
        Arc::new(LogBuffer::silent(64)),
    )
}

async fn send_recv(
    ws: &mut tokio_tungstenite::WebSocketStream<
        tokio_tungstenite::MaybeTlsStream<tokio::net::TcpStream>,
    >,
    msg: serde_json::Value,
) -> (String, serde_json::Value) {
    ws.send(Message::Text(msg.to_string().into()))
        .await
        .unwrap();
    let text = ws.next().await.unwrap().unwrap().into_text().unwrap();
    let json = serde_json::from_str(&text).unwrap();
    (text.to_string(), json)
}

async fn handshake(
    ws: &mut tokio_tungstenite::WebSocketStream<
        tokio_tungstenite::MaybeTlsStream<tokio::net::TcpStream>,
    >,
    tk: &TestKey,
    expected_master: &str,
) -> serde_json::Value {
    let (_, nonce_msg) = send_recv(ws, serde_json::json!({ "type": "hello", "v": 1 })).await;
    assert_eq!(nonce_msg["type"], "nonce");
    assert_eq!(nonce_msg["master"], expected_master);
    let nonce = nonce_msg["nonce"].as_str().unwrap();
    let sig = tk.sign(&format!("lightsout-master-v1\n{expected_master}\n{nonce}"));
    let (_, welcome) = send_recv(
        ws,
        serde_json::json!({
            "type": "prove",
            "device": tk.device,
            "key": tk.key_b64,
            "sig": sig,
        }),
    )
    .await;
    welcome
}

#[test]
fn proof_done_and_nonce_rules() {
    let tk = TestKey::new();
    let mut nonces = Nonces::new();
    let t0 = Instant::now();
    let nonce = nonces.issue(t0);
    let sig = tk.sign(&format!("lightsout-master-v1\nmaster-a\n{nonce}"));

    assert!(verify_proof("master-a", &nonce, &tk.device, &tk.key_b64, &sig));
    assert!(!verify_proof("master-b", &nonce, &tk.device, &tk.key_b64, &sig));

    let done_sig = tk.sign("lightsout-done-v1\njob123\n1700000000");
    assert!(verify_done(
        "job123",
        &tk.device,
        &tk.key_b64,
        "1700000000",
        &done_sig
    ));
    assert!(!verify_done(
        "job999",
        &tk.device,
        &tk.key_b64,
        "1700000000",
        &done_sig
    ));

    // Used nonce refused.
    assert!(nonces.take(&nonce, t0 + Duration::from_secs(5)));
    assert!(!nonces.take(&nonce, t0 + Duration::from_secs(6)));

    // Expired nonce refused.
    let old = nonces.issue(t0);
    assert!(!nonces.take(&old, t0 + Duration::from_secs(NONCE_TTL_SECS + 1)));
}

#[test]
fn parse_list_validates_version_scheme_and_cap() {
    assert!(builtin().len() <= 32);

    let v2 = r#"{"version":2,"updated_at":"2026-12-29","masters":[{"id":"m1","signal_url":"wss://a.example/ws","api_url":"https://a.example","region":"eu"}]}"#;
    assert!(parse_list(v2).is_empty());

    let mixed = r#"{"version":1,"updated_at":"2026-12-29","masters":[
        {"id":"bad","signal_url":"http://a.example/ws","api_url":"https://a.example","region":"eu"},
        {"id":"good","signal_url":"wss://b.example/ws","api_url":"https://b.example","region":"eu"}
    ]}"#;
    let parsed = parse_list(mixed);
    assert_eq!(parsed.len(), 1);
    assert_eq!(parsed[0].id, "good");

    let mut entries = Vec::new();
    for i in 0..40 {
        entries.push(serde_json::json!({
            "id": format!("m-{i}"),
            "signal_url": format!("wss://m{i}.example/ws"),
            "api_url": format!("https://m{i}.example"),
            "region": "eu"
        }));
    }
    let many = serde_json::json!({
        "version": 1,
        "updated_at": "2026-12-29",
        "masters": entries
    })
    .to_string();
    assert!(many.len() <= 8000);
    assert_eq!(parse_list(&many).len(), 32);
}

#[test]
fn registry_private_ip_and_directory_ranking() {
    let strict = NodeRegistry::new(30);
    let priv_res = strict.upsert(
        NodeRegistration {
            node_id: "priv".into(),
            endpoint: "10.0.0.5:3478".into(),
            region: "eu".into(),
            lat: None,
            lon: None,
            capabilities: vec!["stun".into(), "turn".into()],
            active_allocations: 0,
            latency_hint_ms: None,
            turn_secret: None,
        },
        1,
        None,
    );
    assert_eq!(priv_res, Err("private address"));

    // Ownership enforcement directly on NodeRegistry.
    let reg_own = NodeRegistry::new(30).with_allow_private(true);
    let own_reg = NodeRegistration {
        node_id: "owned-node".into(),
        endpoint: "198.51.100.1:3478".into(),
        region: "eu".into(),
        lat: None,
        lon: None,
        capabilities: vec!["stun".into(), "turn".into()],
        active_allocations: 0,
        latency_hint_ms: None,
        turn_secret: None,
    };
    assert_eq!(reg_own.upsert(own_reg.clone(), 1, None), Ok(()));
    assert_eq!(reg_own.upsert(own_reg, 2, None), Err("in use"));
    assert!(!reg_own.heartbeat("owned-node", 2, None, None));
    assert!(!reg_own.remove("owned-node", 2));
    assert!(reg_own.heartbeat("owned-node", 1, Some(3), None));
    assert!(reg_own.remove("owned-node", 1));

    let reg = NodeRegistry::new(30).with_allow_private(true);
    // 12 relays around Paris: mix distance, load, reliability.
    for i in 0..12u64 {
        let (lat, lon, load, score) = match i {
            0 => (48.86, 2.35, 5, 100), // closest, higher load
            1 => (48.86, 2.35, 1, 70),  // closest, low load, lower reliability
            2 => (48.86, 2.35, 1, 95),  // closest, low load, higher reliability -> #1
            3 => (51.50, -0.12, 0, 80), // London
            _ => (35.0 + i as f64, 130.0, i, 50 + (i as u8 * 2)),
        };
        let id = format!("r-{i:02}");
        reg.upsert(
            NodeRegistration {
                node_id: id.clone(),
                endpoint: format!("198.51.100.{}:3478", 10 + i),
                region: "eu".into(),
                lat: Some(lat),
                lon: Some(lon),
                capabilities: vec!["stun".into(), "turn".into()],
                active_allocations: load,
                latency_hint_ms: None,
                turn_secret: Some(format!("sec-{i}")),
            },
            i + 1,
            None,
        )
        .unwrap();
        reg.set_listed(&id, "relay", true, score);
    }

    let dir = reg.directory(Some(48.86), Some(2.35), None);
    assert_eq!(dir.total.relays, 12);
    assert_eq!(dir.relays.len(), 8);
    assert_eq!(dir.relays[0].node_id, "r-02");
    assert_eq!(dir.relays[1].node_id, "r-01");
    assert_eq!(dir.relays[2].node_id, "r-00");
    assert_eq!(dir.relays[3].node_id, "r-03");

    // Capability filter & secret omission.
    reg.upsert(
        NodeRegistration {
            node_id: "cache-only".into(),
            endpoint: "".into(),
            region: "eu".into(),
            lat: Some(48.86),
            lon: Some(2.35),
            capabilities: vec!["cache_node".into()],
            active_allocations: 0,
            latency_hint_ms: None,
            turn_secret: Some("super-hidden-secret".into()),
        },
        99,
        None,
    )
    .unwrap();
    reg.set_listed("cache-only", "cache", true, 100);
    let dir2 = reg.directory(Some(48.86), Some(2.35), None);
    assert_eq!(dir2.caches.len(), 1);
    assert_eq!(dir2.caches[0].endpoint, "");
    let raw = serde_json::to_string(&dir2).unwrap();
    assert!(!raw.contains("super-hidden-secret"));
    assert!(!raw.contains("sec-0"));
}

#[tokio::test]
async fn ws_proof_ownership_32hex_and_secret_redaction() {
    let mut cfg = Config::test_default(Mode::All);
    cfg.master_id = "master-test".to_string();
    cfg.admin_token = Some("adm-tok".to_string());
    cfg.open_nodes = true;
    let state = make_state(cfg);
    let app = build_http_router(Arc::clone(&state));
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let server = tokio::spawn(async move {
        let _ = axum::serve(listener, app).await;
    });

    let url = format!("ws://{addr}/ws");
    let (mut ws_a, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    let (mut ws_b, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    let tk_a = TestKey::new();
    let tk_b = TestKey::new();

    // Unproved 32-hex registration refused.
    let unproved_id = "0123456789abcdef0123456789abcdef";
    let (_, err) = send_recv(
        &mut ws_a,
        serde_json::json!({
            "type": "register",
            "node_id": unproved_id,
            "endpoint": "198.51.100.5:3478",
            "capabilities": ["stun", "turn"]
        }),
    )
    .await;
    assert_eq!(err["type"], "error");
    assert_eq!(err["error"], "not proved");

    // Unproved directory refused.
    let (_, dir_err) = send_recv(&mut ws_a, serde_json::json!({ "type": "directory" })).await;
    assert_eq!(dir_err["error"], "not proved");

    // Handshake with wrong master id refused.
    let (_, bad_n) = send_recv(&mut ws_a, serde_json::json!({ "type": "hello", "v": 1 })).await;
    let wrong_sig = tk_a.sign(&format!(
        "lightsout-master-v1\nother-master\n{}",
        bad_n["nonce"].as_str().unwrap()
    ));
    let (_, bad_w) = send_recv(
        &mut ws_a,
        serde_json::json!({
            "type": "prove",
            "device": tk_a.device,
            "key": tk_a.key_b64,
            "sig": wrong_sig,
        }),
    )
    .await;
    assert_eq!(bad_w["error"], "not proved");

    // Valid handshake succeeds; replaying the same proof fails.
    let welcome = handshake(&mut ws_a, &tk_a, "master-test").await;
    assert_eq!(welcome["type"], "welcome");
    assert_eq!(welcome["master"], "master-test");

    let secret = "turn-secret-must-never-leak-9f3a";
    let (reg_text, reg_ack) = send_recv(
        &mut ws_a,
        serde_json::json!({
            "type": "register",
            "node_id": tk_a.device,
            "endpoint": "198.51.100.42:3478",
            "region": "eu-west",
            "capabilities": ["stun", "turn"],
            "turn_secret": secret,
        }),
    )
    .await;
    assert_eq!(reg_ack["type"], "registered");
    assert_eq!(reg_ack["state"], "pending");
    assert!(!reg_text.contains(secret));
    state.registry.set_listed(&tk_a.device, "relay", true, 100);

    // Connection B cannot take over, refresh, or unregister A's node.
    let wb = handshake(&mut ws_b, &tk_b, "master-test").await;
    assert_eq!(wb["type"], "welcome");
    let (_, take) = send_recv(
        &mut ws_b,
        serde_json::json!({
            "type": "register",
            "node_id": tk_a.device,
            "endpoint": "198.51.100.43:3478",
            "capabilities": ["stun", "turn"],
        }),
    )
    .await;
    assert_eq!(take["type"], "error");

    let (_, hb) = send_recv(
        &mut ws_b,
        serde_json::json!({ "type": "heartbeat", "node_id": tk_a.device }),
    )
    .await;
    assert_eq!(hb["type"], "error");

    let (_, unreg) = send_recv(
        &mut ws_b,
        serde_json::json!({ "type": "unregister", "node_id": tk_a.device }),
    )
    .await;
    assert_eq!(unreg["type"], "error");
    assert_eq!(state.registry.count_active(), 1);

    // Search directory, discover, and admin responses for secret.
    let (dir_text, dir_json) = send_recv(&mut ws_b, serde_json::json!({ "type": "directory" })).await;
    assert_eq!(dir_json["type"], "directory");
    assert_eq!(dir_json["relays"].as_array().unwrap().len(), 1);
    assert!(!dir_text.contains(secret));

    // Removed WS discover returns invalid json message; HTTP discover route returns 404.
    let (_, cand_err) = send_recv(&mut ws_b, serde_json::json!({ "type": "discover" })).await;
    assert_eq!(cand_err["type"], "error");
    assert_eq!(cand_err["error"], "invalid json message");

    let router = build_http_router(Arc::clone(&state));
    let disc = router
        .clone()
        .oneshot(
            Request::builder()
                .uri("/api/nodes/discover?capability=turn")
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(disc.status(), StatusCode::NOT_FOUND);

    let adm = router
        .oneshot(
            Request::builder()
                .uri("/admin/api/nodes")
                .header(header::AUTHORIZATION, "Bearer adm-tok")
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(adm.status(), StatusCode::OK);
    let adm_body = to_bytes(adm.into_body(), 64 * 1024).await.unwrap();
    assert!(!std::str::from_utf8(&adm_body).unwrap().contains(secret));

    server.abort();
}
