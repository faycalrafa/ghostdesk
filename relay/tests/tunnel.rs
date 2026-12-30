use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::sync::Arc;
use std::time::Duration;

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use futures_util::{SinkExt, StreamExt};
use ring::rand::SystemRandom;
use ring::signature::{EcdsaKeyPair, KeyPair, ECDSA_P256_SHA256_ASN1_SIGNING};
use serde_json::{json, Value};
use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::{mpsc, watch, Semaphore};
use tokio_tungstenite::tungstenite::Message;

use lightsout_relay::client::{
    TunnelPacket, TunnelTx, TUNNEL_DEFAULT_PORT, TUNNEL_QUEUE_BYTES, TUNNEL_QUEUE_SLOTS,
};
use lightsout_relay::config::{is_valid_public_url, Config, Mode};
use lightsout_relay::identity::device_of_key;
use lightsout_relay::logbuf::{now_secs, LogBuffer};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::registry::NodeRegistration;
use lightsout_relay::stun_wire::{
    compute_long_term_key, compute_turn_rest_password, StunBuilder, StunMessage, ATTR_DATA,
    ATTR_ERROR_CODE, ATTR_NONCE, ATTR_REALM, ATTR_REQUESTED_TRANSPORT, ATTR_USERNAME,
    ATTR_XOR_MAPPED_ADDRESS, ATTR_XOR_PEER_ADDRESS, ATTR_XOR_RELAYED_ADDRESS, MSG_ALLOCATE_ERROR,
    MSG_ALLOCATE_REQUEST, MSG_ALLOCATE_RESPONSE, MSG_CREATE_PERMISSION_REQUEST,
    MSG_CREATE_PERMISSION_RESPONSE, MSG_DATA_INDICATION, MSG_SEND_INDICATION, TRANSPORT_UDP,
};
use lightsout_relay::turn::{run_turn_server_with_hooks, TurnHooks};
use lightsout_relay::{build_http_router, AppState};

type WsStream =
    tokio_tungstenite::WebSocketStream<tokio_tungstenite::MaybeTlsStream<tokio::net::TcpStream>>;

fn txn(seed: u8) -> [u8; 12] {
    [seed; 12]
}

async fn spawn_server(
    cfg: Config,
) -> (
    SocketAddr,
    Arc<AppState>,
    Arc<TurnHooks>,
    watch::Sender<bool>,
    tokio::task::JoinHandle<()>,
) {
    let state = AppState::new(
        Arc::new(cfg),
        Arc::new(Metrics::new()),
        Arc::new(LogBuffer::silent(64)),
    );
    let hooks = state.turn_hooks();
    let udp = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let (stop_tx, stop_rx) = watch::channel(false);
    tokio::spawn(run_turn_server_with_hooks(
        udp,
        Arc::clone(&state.config),
        Arc::clone(&state.metrics),
        Arc::clone(&state.logs),
        Arc::clone(&hooks),
        stop_rx,
    ));

    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let app = build_http_router(Arc::clone(&state))
        .into_make_service_with_connect_info::<SocketAddr>();
    let srv = tokio::spawn(async move {
        let _ = axum::serve(listener, app).await;
    });
    (addr, state, hooks, stop_tx, srv)
}

async fn recv_bin(ws: &mut WsStream) -> Vec<u8> {
    tokio::time::timeout(Duration::from_secs(3), async {
        while let Some(Ok(msg)) = ws.next().await {
            if let Message::Binary(b) = msg {
                return b.to_vec();
            }
        }
        panic!("tunnel closed before binary frame");
    })
    .await
    .expect("timed out waiting for binary frame")
}

async fn allocate_tunnel(
    ws: &mut WsStream,
    secret: &str,
    realm: &str,
    mark: &str,
    seed: u8,
) -> (SocketAddr, SocketAddr, String, String, [u8; 16]) {
    let req1 = StunBuilder::new(MSG_ALLOCATE_REQUEST, txn(seed))
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .build(None, false);
    ws.send(Message::Binary(req1.into())).await.unwrap();
    let raw1 = recv_bin(ws).await;
    let err = StunMessage::parse(&raw1).unwrap();
    assert_eq!(err.msg_type, MSG_ALLOCATE_ERROR);
    let err_code = err.attr(ATTR_ERROR_CODE).unwrap();
    assert_eq!(err_code.value[2] as u16 * 100 + err_code.value[3] as u16, 401);
    let nonce = err.attr_str(ATTR_NONCE).unwrap().to_string();
    let got_realm = err.attr_str(ATTR_REALM).unwrap().to_string();
    assert_eq!(got_realm, realm);

    let username = format!("{}:{mark}", now_secs() + 600);
    let password = compute_turn_rest_password(secret, &username);
    let key = compute_long_term_key(&username, realm, &password);
    let req2 = StunBuilder::new(MSG_ALLOCATE_REQUEST, txn(seed.wrapping_add(1)))
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, &username)
        .attr_str(ATTR_REALM, realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    ws.send(Message::Binary(req2.into())).await.unwrap();
    let raw2 = recv_bin(ws).await;
    let ok = StunMessage::parse(&raw2).unwrap();
    assert_eq!(ok.msg_type, MSG_ALLOCATE_RESPONSE);
    let relayed = ok.attr_xor_addr(ATTR_XOR_RELAYED_ADDRESS).unwrap();
    let mapped = ok.attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS).unwrap();
    (relayed, mapped, username, nonce, key)
}

async fn allow_peer(
    ws: &mut WsStream,
    peer_ip: IpAddr,
    username: &str,
    realm: &str,
    nonce: &str,
    key: &[u8; 16],
    seed: u8,
) {
    let req = StunBuilder::new(MSG_CREATE_PERMISSION_REQUEST, txn(seed))
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, SocketAddr::new(peer_ip, 0))
        .attr_str(ATTR_USERNAME, username)
        .attr_str(ATTR_REALM, realm)
        .attr_str(ATTR_NONCE, nonce)
        .build(Some(key), false);
    ws.send(Message::Binary(req.into())).await.unwrap();
    let raw = recv_bin(ws).await;
    let ok = StunMessage::parse(&raw).unwrap();
    assert_eq!(ok.msg_type, MSG_CREATE_PERMISSION_RESPONSE);
}

#[tokio::test]
async fn tunnel_to_udp_peer_both_ways_and_cleanup_on_close() {
    let cfg = Config::test_default(Mode::All);
    let secret = cfg.turn_secret.clone().unwrap();
    let realm = cfg.turn_realm.clone();
    let (addr, _state, hooks, stop_tx, srv) = spawn_server(cfg).await;

    let peer = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let peer_addr = peer.local_addr().unwrap();

    let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/relay"))
        .await
        .unwrap();
    let (relayed, mapped, user, nonce, key) =
        allocate_tunnel(&mut ws, &secret, &realm, "0011223344556677", 1).await;
    assert_eq!(mapped.ip(), IpAddr::V4(Ipv4Addr::LOCALHOST));
    assert_eq!(mapped.port(), TUNNEL_DEFAULT_PORT);

    allow_peer(&mut ws, peer_addr.ip(), &user, &realm, &nonce, &key, 3).await;

    let send_ind = StunBuilder::new(MSG_SEND_INDICATION, txn(4))
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer_addr)
        .attr_bytes(ATTR_DATA, b"hello-from-tunnel")
        .build(None, false);
    ws.send(Message::Binary(send_ind.into())).await.unwrap();

    let mut buf = [0u8; 256];
    let (n, from) = tokio::time::timeout(Duration::from_secs(3), peer.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    assert_eq!(&buf[..n], b"hello-from-tunnel");
    assert_eq!(from, relayed);

    peer.send_to(b"reply-from-udp", relayed).await.unwrap();
    let back_raw = recv_bin(&mut ws).await;
    let back = StunMessage::parse(&back_raw).unwrap();
    assert_eq!(back.msg_type, MSG_DATA_INDICATION);
    assert_eq!(back.attr_xor_addr(ATTR_XOR_PEER_ADDRESS), Some(peer_addr));
    assert_eq!(back.attr(ATTR_DATA).unwrap().value, b"reply-from-udp");

    // Closing the WebSocket removes the allocation.
    let _ = ws.close(None).await;
    drop(ws);
    let gone = tokio::time::timeout(Duration::from_secs(3), async {
        loop {
            let map = hooks.allocs.read().await;
            if map.by_client.is_empty() && map.by_relay_port.is_empty() {
                break;
            }
            drop(map);
            tokio::time::sleep(Duration::from_millis(20)).await;
        }
    })
    .await;
    assert!(gone.is_ok(), "allocation must end when tunnel closes");

    let _ = stop_tx.send(true);
    srv.abort();
}

#[tokio::test]
async fn tunnel_to_tunnel_via_inside() {
    let cfg = Config::test_default(Mode::All);
    let secret = cfg.turn_secret.clone().unwrap();
    let realm = cfg.turn_realm.clone();
    let (addr, _state, _hooks, stop_tx, srv) = spawn_server(cfg).await;

    let (mut ws_a, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/relay"))
        .await
        .unwrap();
    let (mut ws_b, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/relay"))
        .await
        .unwrap();

    let (rel_a, _, user_a, nonce_a, key_a) =
        allocate_tunnel(&mut ws_a, &secret, &realm, "aaaaaaaaaaaaaaaa", 10).await;
    let (rel_b, _, user_b, nonce_b, key_b) =
        allocate_tunnel(&mut ws_b, &secret, &realm, "bbbbbbbbbbbbbbbb", 20).await;

    allow_peer(&mut ws_a, rel_b.ip(), &user_a, &realm, &nonce_a, &key_a, 12).await;
    allow_peer(&mut ws_b, rel_a.ip(), &user_b, &realm, &nonce_b, &key_b, 22).await;

    let ind = StunBuilder::new(MSG_SEND_INDICATION, txn(30))
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, rel_b)
        .attr_bytes(ATTR_DATA, b"inside-a-to-b")
        .build(None, false);
    ws_a.send(Message::Binary(ind.into())).await.unwrap();

    let got_b = StunMessage::parse(&recv_bin(&mut ws_b).await).unwrap();
    assert_eq!(got_b.msg_type, MSG_DATA_INDICATION);
    assert_eq!(got_b.attr_xor_addr(ATTR_XOR_PEER_ADDRESS), Some(rel_a));
    assert_eq!(got_b.attr(ATTR_DATA).unwrap().value, b"inside-a-to-b");

    let _ = stop_tx.send(true);
    srv.abort();
}

#[tokio::test]
async fn oversized_1501_and_text_close_tunnel() {
    let cfg = Config::test_default(Mode::All);
    let (addr, _state, _hooks, stop_tx, srv) = spawn_server(cfg).await;

    let (mut ws1, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/relay"))
        .await
        .unwrap();
    ws1.send(Message::Binary(vec![0u8; 1501].into()))
        .await
        .unwrap();
    let closed1 = tokio::time::timeout(Duration::from_secs(3), async {
        while let Some(Ok(msg)) = ws1.next().await {
            if matches!(msg, Message::Close(_)) {
                return true;
            }
        }
        true
    })
    .await;
    assert_eq!(closed1, Ok(true));

    let (mut ws2, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/relay"))
        .await
        .unwrap();
    ws2.send(Message::Text("nope".into())).await.unwrap();
    let closed2 = tokio::time::timeout(Duration::from_secs(3), async {
        while let Some(Ok(msg)) = ws2.next().await {
            if matches!(msg, Message::Close(_)) {
                return true;
            }
        }
        true
    })
    .await;
    assert_eq!(closed2, Ok(true));

    let _ = stop_tx.send(true);
    srv.abort();
}

#[tokio::test]
async fn no_allocate_closes_after_10s() {
    let cfg = Config::test_default(Mode::All);
    let (addr, _state, _hooks, stop_tx, srv) = spawn_server(cfg).await;

    let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/relay"))
        .await
        .unwrap();
    let closed = tokio::time::timeout(Duration::from_secs(12), async {
        while let Some(Ok(msg)) = ws.next().await {
            if matches!(msg, Message::Close(_)) {
                return true;
            }
        }
        true
    })
    .await;
    assert_eq!(closed, Ok(true), "idle tunnel must close after 10 s");

    let _ = stop_tx.send(true);
    srv.abort();
}

#[test]
fn slow_reader_drops_above_256k_without_growing() {
    let (tx, mut rx) = mpsc::channel::<TunnelPacket>(TUNNEL_QUEUE_SLOTS);
    let budget = Arc::new(Semaphore::new(TUNNEL_QUEUE_BYTES));
    let sender = TunnelTx::new(tx, budget, IpAddr::V4(Ipv4Addr::LOCALHOST));

    let payload = vec![7u8; 1024];
    let mut accepted = 0usize;
    for _ in 0..512 {
        if sender.try_send(&payload) {
            accepted += payload.len();
        }
    }
    assert_eq!(accepted, TUNNEL_QUEUE_BYTES);
    assert!(!sender.try_send(&payload));

    // Draining frees permits immediately.
    let mut drained = 0usize;
    while let Ok(pkt) = rx.try_recv() {
        drained += pkt.data.len();
    }
    assert_eq!(drained, TUNNEL_QUEUE_BYTES);
    assert!(sender.try_send(&payload));
}

#[tokio::test]
async fn public_url_controls_wss_feature_and_turn_field() {
    assert!(is_valid_public_url("https://relay.example.com"));
    assert!(is_valid_public_url("https://relay.example.com:8443/"));
    assert!(!is_valid_public_url("http://relay.example.com"));
    assert!(!is_valid_public_url("https://relay.example.com/path"));
    assert!(!is_valid_public_url("https://user@relay.example.com"));
    assert!(!is_valid_public_url("https://relay.example.com?a=1"));

    let mut cfg = Config::test_default(Mode::All);
    cfg.public_url = Some("https://relay.example.com:8443".to_string());
    cfg.open_nodes = true;
    let own_id = cfg.node_id.clone();
    let (addr, state, _hooks, stop_tx, srv) = spawn_server(cfg).await;
    state
        .registry
        .upsert(
            NodeRegistration {
                node_id: own_id.clone(),
                endpoint: "198.51.100.1:3478".to_string(),
                region: "eu-west".to_string(),
                lat: None,
                lon: None,
                capabilities: vec!["turn".to_string()],
                active_allocations: 0,
                latency_hint_ms: None,
                turn_secret: Some("secret-1".to_string()),
            },
            1,
            None,
        )
        .unwrap();
    state.registry.set_listed(&own_id, "relay", true, 100);
    state
        .registry
        .upsert(
            NodeRegistration {
                node_id: "other-relay-1".to_string(),
                endpoint: "198.51.100.2:3478".to_string(),
                region: "eu-west".to_string(),
                lat: None,
                lon: None,
                capabilities: vec!["turn".to_string()],
                active_allocations: 0,
                latency_hint_ms: None,
                turn_secret: Some("secret-2".to_string()),
            },
            2,
            None,
        )
        .unwrap();
    state.registry.set_listed("other-relay-1", "relay", true, 100);

    let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://{addr}/ws"))
        .await
        .unwrap();
    let rng = SystemRandom::new();
    let pkcs8 = EcdsaKeyPair::generate_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &rng).unwrap();
    let kp = EcdsaKeyPair::from_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, pkcs8.as_ref(), &rng).unwrap();
    let pub_b64 = BASE64_STD.encode(kp.public_key().as_ref());
    let device = device_of_key(kp.public_key().as_ref()).unwrap();

    ws.send(Message::Text(json!({ "type": "hello", "v": 1 }).to_string().into()))
        .await
        .unwrap();
    let ch: Value = serde_json::from_str(&ws.next().await.unwrap().unwrap().into_text().unwrap()).unwrap();
    let nonce = ch["nonce"].as_str().unwrap();
    let msg = format!("lightsout-master-v1\n{own_id}\n{nonce}");
    let sig = BASE64_STD.encode(kp.sign(&rng, msg.as_bytes()).unwrap().as_ref());
    ws.send(
        Message::Text(
            json!({ "type": "prove", "device": device, "key": pub_b64, "sig": sig })
                .to_string()
                .into(),
        ),
    )
    .await
    .unwrap();
    let welcome: Value =
        serde_json::from_str(&ws.next().await.unwrap().unwrap().into_text().unwrap()).unwrap();
    assert_eq!(welcome["features"], json!(["post", "wss", "limits"]));

    ws.send(
        Message::Text(
            json!({ "type": "turn", "node_id": own_id })
                .to_string()
                .into(),
        ),
    )
    .await
    .unwrap();
    let own_turn: Value =
        serde_json::from_str(&ws.next().await.unwrap().unwrap().into_text().unwrap()).unwrap();
    assert_eq!(own_turn["wss"], "wss://relay.example.com:8443/relay");

    ws.send(
        Message::Text(
            json!({ "type": "turn", "node_id": "other-relay-1" })
                .to_string()
                .into(),
        ),
    )
    .await
    .unwrap();
    let other_turn: Value =
        serde_json::from_str(&ws.next().await.unwrap().unwrap().into_text().unwrap()).unwrap();
    assert!(other_turn.get("wss").is_none());

    let _ = stop_tx.send(true);
    srv.abort();
}
