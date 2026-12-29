use std::net::SocketAddr;
use std::sync::Arc;
use std::time::Duration;

use axum::body::{to_bytes, Body};
use axum::http::{header, Request, StatusCode};
use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use futures_util::{SinkExt, StreamExt};
use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::watch;
use tokio_tungstenite::tungstenite::Message;
use tower::ServiceExt;

use lightsout_relay::config::{Config, Mode};
use lightsout_relay::logbuf::{now_secs, LogBuffer};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::registry::{NodeRegistration, NodeRegistry};
use lightsout_relay::stun_wire::{
    compute_long_term_key, compute_turn_rest_password, StunBuilder, StunMessage, ATTR_DATA,
    ATTR_ERROR_CODE, ATTR_LIFETIME, ATTR_NONCE, ATTR_REALM, ATTR_REQUESTED_TRANSPORT,
    ATTR_USERNAME, ATTR_XOR_MAPPED_ADDRESS, ATTR_XOR_PEER_ADDRESS, ATTR_XOR_RELAYED_ADDRESS,
    MSG_ALLOCATE_ERROR, MSG_ALLOCATE_REQUEST, MSG_ALLOCATE_RESPONSE, MSG_BINDING_REQUEST,
    MSG_BINDING_RESPONSE, MSG_CREATE_PERMISSION_REQUEST, MSG_CREATE_PERMISSION_RESPONSE,
    MSG_DATA_INDICATION, MSG_REFRESH_REQUEST, MSG_REFRESH_RESPONSE, MSG_SEND_INDICATION,
    TRANSPORT_UDP,
};
use lightsout_relay::turn::run_turn_server;
use lightsout_relay::{build_http_router, AppState};

fn make_state(cfg: Config) -> Arc<AppState> {
    let logs = Arc::new(LogBuffer::silent(100));
    let metrics = Arc::new(Metrics::new());
    AppState::new(Arc::new(cfg), metrics, logs)
}

#[tokio::test]
async fn admin_fails_closed_when_unset_in_mode_all() {
    let state = make_state(Config::test_default(Mode::All));
    let app = build_http_router(state);

    for path in ["/admin", "/admin/api/stats", "/admin/api/nodes", "/admin/api/logs"] {
        let resp = app
            .clone()
            .oneshot(Request::builder().uri(path).body(Body::empty()).unwrap())
            .await
            .unwrap();
        assert_eq!(resp.status(), StatusCode::NOT_FOUND, "expected 404 on {path}");
    }

    let health = app
        .oneshot(Request::builder().uri("/healthz").body(Body::empty()).unwrap())
        .await
        .unwrap();
    assert_eq!(health.status(), StatusCode::OK);
}

#[tokio::test]
async fn admin_disabled_in_mode_signal_even_with_token() {
    let mut cfg = Config::test_default(Mode::Signal);
    cfg.admin_token = Some("topsecret".to_string());
    let app = build_http_router(make_state(cfg));

    let resp = app
        .oneshot(
            Request::builder()
                .uri("/admin")
                .header(header::AUTHORIZATION, "Bearer topsecret")
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(resp.status(), StatusCode::NOT_FOUND);
}

#[tokio::test]
async fn admin_auth_token_and_basic_enforcement() {
    let mut cfg = Config::test_default(Mode::All);
    cfg.admin_token = Some("s3cr3t-token".to_string());
    cfg.admin_user = Some("ops".to_string());
    cfg.admin_pass = Some("p@ssw0rd".to_string());
    let state = make_state(cfg);
    state.logs.info("test", "hello info");
    state.logs.warn("test", "hello warn");
    state.logs.error("test", "hello error");
    let app = build_http_router(Arc::clone(&state));

    // Missing auth -> 401
    let r = app
        .clone()
        .oneshot(Request::builder().uri("/admin").body(Body::empty()).unwrap())
        .await
        .unwrap();
    assert_eq!(r.status(), StatusCode::UNAUTHORIZED);

    // Bad token -> 401
    let r = app
        .clone()
        .oneshot(
            Request::builder()
                .uri("/admin/api/stats")
                .header(header::AUTHORIZATION, "Bearer wrong")
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(r.status(), StatusCode::UNAUTHORIZED);

    // Valid Bearer token -> 200 on dashboard & stats
    let r = app
        .clone()
        .oneshot(
            Request::builder()
                .uri("/admin")
                .header(header::AUTHORIZATION, "Bearer s3cr3t-token")
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(r.status(), StatusCode::OK);
    let html = to_bytes(r.into_body(), 128 * 1024).await.unwrap();
    assert!(std::str::from_utf8(&html).unwrap().contains("lightsout-relay"));

    // Valid X-Admin-Token -> 200 on stats & auth_failures == 2
    let r = app
        .clone()
        .oneshot(
            Request::builder()
                .uri("/admin/api/stats")
                .header("x-admin-token", "s3cr3t-token")
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(r.status(), StatusCode::OK);
    let stats_json: serde_json::Value =
        serde_json::from_slice(&to_bytes(r.into_body(), 64 * 1024).await.unwrap()).unwrap();
    assert_eq!(stats_json["metrics"]["auth_failures"], 2);

    // Valid Basic auth -> 200 on logs filtered to WARN (includes the 2 unauthorized WARN logs + "hello warn")
    let basic = BASE64_STD.encode("ops:p@ssw0rd");
    let r = app
        .clone()
        .oneshot(
            Request::builder()
                .uri("/admin/api/logs?level=WARN")
                .header(header::AUTHORIZATION, format!("Basic {basic}"))
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(r.status(), StatusCode::OK);
    let logs_json: serde_json::Value =
        serde_json::from_slice(&to_bytes(r.into_body(), 64 * 1024).await.unwrap()).unwrap();
    assert_eq!(logs_json["count"], 3);
    let entries = logs_json["entries"].as_array().unwrap();
    assert!(entries.iter().all(|e| e["level"] == "WARN"));
    assert!(entries.iter().any(|e| e["msg"] == "hello warn"));

    // Valid Basic auth -> 200 on nodes
    let r = app
        .oneshot(
            Request::builder()
                .uri("/admin/api/nodes")
                .header(header::AUTHORIZATION, format!("Basic {basic}"))
                .body(Body::empty())
                .unwrap(),
        )
        .await
        .unwrap();
    assert_eq!(r.status(), StatusCode::OK);
}

#[test]
fn registry_ttl_expiry_and_closest_matching() {
    let reg = NodeRegistry::new(30).with_allow_private(true);
    reg.upsert(
        NodeRegistration {
            node_id: "paris".into(),
            endpoint: "203.0.113.10:3478".into(),
            region: "eu-west".into(),
            lat: Some(48.8566),
            lon: Some(2.3522),
            capabilities: vec!["stun".into(), "turn".into()],
            active_allocations: 1,
            latency_hint_ms: Some(12),
            turn_secret: None,
        },
        1,
        None,
    )
    .unwrap();
    reg.upsert(
        NodeRegistration {
            node_id: "tokyo".into(),
            endpoint: "203.0.113.20:3478".into(),
            region: "ap-east".into(),
            lat: Some(35.6762),
            lon: Some(139.6503),
            capabilities: vec!["stun".into(), "turn".into()],
            active_allocations: 0,
            latency_hint_ms: Some(180),
            turn_secret: None,
        },
        2,
        None,
    )
    .unwrap();
    reg.upsert(
        NodeRegistration {
            node_id: "london".into(),
            endpoint: "203.0.113.30:3478".into(),
            region: "eu-west".into(),
            lat: Some(51.5072),
            lon: Some(-0.1276),
            capabilities: vec!["stun".into(), "turn".into()],
            active_allocations: 0,
            latency_hint_ms: Some(18),
            turn_secret: None,
        },
        3,
        None,
    )
    .unwrap();

    // Mark nodes listed as Slice 5 defaults registrations to pending until challenged.
    for id in ["paris", "tokyo", "london"] {
        reg.set_listed(id, "relay", true, 100);
    }

    // Near Brussels -> London/Paris first, Tokyo last.
    let res = reg.match_candidates(Some(50.85), Some(4.35), None, Some(3));
    assert_eq!(res.endpoints.len(), 3);
    assert_eq!(res.endpoints[0], "203.0.113.10:3478");
    assert_eq!(res.endpoints[1], "203.0.113.30:3478");
    assert_eq!(res.endpoints[2], "203.0.113.20:3478");

    // Expire paris -> pruned.
    reg.expire_node_for_test("paris", 60_000);
    assert_eq!(reg.prune_expired(), 1);
    assert_eq!(reg.count_active(), 2);
}

#[tokio::test]
async fn stun_binding_and_turn_blind_relay_udp() {
    let server_sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let server_addr = server_sock.local_addr().unwrap();
    let cfg = Arc::new(Config::test_default(Mode::All));
    let metrics = Arc::new(Metrics::new());
    let logs = Arc::new(LogBuffer::silent(64));
    let (tx, rx) = watch::channel(false);

    let srv = tokio::spawn(run_turn_server(
        server_sock,
        Arc::clone(&cfg),
        Arc::clone(&metrics),
        logs,
        rx,
    ));

    let client = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let peer = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let peer_addr = peer.local_addr().unwrap();
    let mut buf = vec![0u8; 2048];

    // 1. STUN Binding Request
    let bind_req = StunBuilder::new(MSG_BINDING_REQUEST, [1u8; 12]).build(None, true);
    client.send_to(&bind_req, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let resp = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(resp.msg_type, MSG_BINDING_RESPONSE);
    assert_eq!(
        resp.attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS),
        Some(client.local_addr().unwrap())
    );

    // 2. Unauthenticated TURN Allocate -> 401 challenge with REALM + NONCE
    let alloc_req = StunBuilder::new(MSG_ALLOCATE_REQUEST, [2u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .build(None, false);
    client.send_to(&alloc_req, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let challenge = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(challenge.msg_type, MSG_ALLOCATE_ERROR);
    let err = challenge.attr(ATTR_ERROR_CODE).unwrap();
    assert_eq!(err.value[2], 4);
    assert_eq!(err.value[3], 1);
    let realm = challenge.attr_str(ATTR_REALM).unwrap().to_string();
    let nonce = challenge.attr_str(ATTR_NONCE).unwrap().to_string();

    // 3. Expired credentials -> 401
    let expired_user = format!("{}:old", now_secs() - 60);
    let bad_pw = compute_turn_rest_password("test-turn-secret", &expired_user);
    let bad_key = compute_long_term_key(&expired_user, &realm, &bad_pw);
    let bad_alloc = StunBuilder::new(MSG_ALLOCATE_REQUEST, [3u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, &expired_user)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&bad_key), false);
    client.send_to(&bad_alloc, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let bad_resp = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(bad_resp.msg_type, MSG_ALLOCATE_ERROR);

    // 4. Valid short-lived TURN REST Allocate -> 0x0103
    let user = format!("{}:alice", now_secs() + 300);
    let pw = compute_turn_rest_password("test-turn-secret", &user);
    let key = compute_long_term_key(&user, &realm, &pw);
    let ok_alloc = StunBuilder::new(MSG_ALLOCATE_REQUEST, [4u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, &user)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client.send_to(&ok_alloc, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let alloc_ok = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(alloc_ok.msg_type, MSG_ALLOCATE_RESPONSE);
    let relayed: SocketAddr = alloc_ok.attr_xor_addr(ATTR_XOR_RELAYED_ADDRESS).unwrap();
    assert_ne!(relayed.port(), 0);

    // 5. CreatePermission for peer
    let perm_req = StunBuilder::new(MSG_CREATE_PERMISSION_REQUEST, [5u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer_addr)
        .attr_str(ATTR_USERNAME, &user)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client.send_to(&perm_req, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    assert_eq!(
        StunMessage::parse(&buf[..n]).unwrap().msg_type,
        MSG_CREATE_PERMISSION_RESPONSE
    );

    // 6. SendIndication client -> peer (blind payload)
    let send_ind = StunBuilder::new(MSG_SEND_INDICATION, [6u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer_addr)
        .attr_bytes(ATTR_DATA, b"lightsout-opaque-bytes")
        .build(None, false);
    client.send_to(&send_ind, server_addr).await.unwrap();
    let (n, from_relay) = tokio::time::timeout(Duration::from_secs(2), peer.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    assert_eq!(&buf[..n], b"lightsout-opaque-bytes");

    // 7. Peer replies -> DataIndication back to client
    peer.send_to(b"peer-pong", from_relay).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let data_ind = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(data_ind.msg_type, MSG_DATA_INDICATION);
    assert_eq!(data_ind.attr(ATTR_DATA).unwrap().value, b"peer-pong");

    // 8. Refresh lifetime=0 cleans up allocation
    let refresh = StunBuilder::new(MSG_REFRESH_REQUEST, [7u8; 12])
        .attr_u32(ATTR_LIFETIME, 0)
        .attr_str(ATTR_USERNAME, &user)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client.send_to(&refresh, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    assert_eq!(
        StunMessage::parse(&buf[..n]).unwrap().msg_type,
        MSG_REFRESH_RESPONSE
    );

    let snap = metrics.snapshot();
    assert_eq!(snap.stun_requests, 1);
    assert_eq!(snap.auth_failures, 1);
    assert_eq!(snap.turn_allocations_active, 0);
    assert_eq!(snap.turn_packets_relayed, 2);

    let _ = tx.send(true);
    let _ = srv.await;
}

#[tokio::test]
async fn websocket_register_discover_and_signal() {
    let state = make_state(Config::test_default(Mode::Signal));
    let app = build_http_router(Arc::clone(&state));
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let server = tokio::spawn(async move {
        let _ = axum::serve(listener, app).await;
    });

    let url = format!("ws://{addr}/ws");
    let (mut ws_a, _) = tokio_tungstenite::connect_async(&url).await.unwrap();
    let (mut ws_b, _) = tokio_tungstenite::connect_async(&url).await.unwrap();

    // Register node from ws_a
    ws_a.send(Message::Text(
        serde_json::json!({
            "type": "register",
            "node_id": "edge-eu-1",
            "endpoint": "198.51.100.7:3478",
            "region": "eu-west",
            "lat": 48.85,
            "lon": 2.35,
            "capabilities": ["stun", "turn"]
        })
        .to_string()
        .into(),
    ))
    .await
    .unwrap();
    let ack: serde_json::Value =
        serde_json::from_str(&ws_a.next().await.unwrap().unwrap().into_text().unwrap()).unwrap();
    assert_eq!(ack["type"], "registered");
    state.registry.set_listed("edge-eu-1", "relay", true, 100);

    // Discover from ws_b
    ws_b.send(Message::Text(
        serde_json::json!({ "type": "discover", "region": "eu-west", "limit": 3 })
            .to_string()
            .into(),
    ))
    .await
    .unwrap();
    let cand: serde_json::Value =
        serde_json::from_str(&ws_b.next().await.unwrap().unwrap().into_text().unwrap()).unwrap();
    assert_eq!(cand["type"], "candidates");
    assert_eq!(cand["endpoints"][0], "198.51.100.7:3478");

    // Join & blind signal forwarding
    ws_a.send(Message::Text(r#"{"type":"join","peer_id":"host"}"#.into()))
        .await
        .unwrap();
    ws_b.send(Message::Text(r#"{"type":"join","peer_id":"client"}"#.into()))
        .await
        .unwrap();
    let _ = ws_a.next().await;
    let _ = ws_b.next().await;

    ws_b.send(Message::Text(
        r#"{"type":"signal","to":"host","payload":{"opaque":"sdp-offer"}}"#.into(),
    ))
    .await
    .unwrap();
    let fwd: serde_json::Value =
        serde_json::from_str(&ws_a.next().await.unwrap().unwrap().into_text().unwrap()).unwrap();
    assert_eq!(fwd["type"], "signal");
    assert_eq!(fwd["from"], "client");
    assert_eq!(fwd["payload"]["opaque"], "sdp-offer");

    server.abort();
}
