use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::time::{Duration, Instant};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use ring::rand::SystemRandom;
use ring::signature::{EcdsaKeyPair, KeyPair, ECDSA_P256_SHA256_ASN1_SIGNING};
use serde_json::Value;
use tokio::sync::mpsc;

use lightsout_relay::access::AccessMode;
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::identity::device_of_key;
use lightsout_relay::logbuf::LogBuffer;
use lightsout_relay::metrics::Metrics;
use lightsout_relay::posts::{PostHub, MAX_CONNS_PER_KEY, MAX_POSTS_PER_MIN, MAX_POST_BYTES};
use lightsout_relay::session::Session;
use lightsout_relay::signal_msg::{ClientMsg, Outbox, MAX_OUTBOX_BYTES};
use lightsout_relay::AppState;

const KEY_A: &str = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const KEY_B: &str = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
const KEY_C: &str = "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";

struct TestDevice {
    id: String,
    key_b64: String,
    pair: EcdsaKeyPair,
}

impl TestDevice {
    fn new() -> Self {
        let rng = SystemRandom::new();
        let pkcs8 = EcdsaKeyPair::generate_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &rng).unwrap();
        let pair =
            EcdsaKeyPair::from_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, pkcs8.as_ref(), &rng).unwrap();
        let pub_bytes = pair.public_key().as_ref();
        let id = device_of_key(pub_bytes).unwrap();
        let key_b64 = BASE64_STD.encode(pub_bytes);
        Self { id, key_b64, pair }
    }

    fn sign_prove(&self, master: &str, nonce: &str) -> String {
        let rng = SystemRandom::new();
        let msg = format!("lightsout-master-v1\n{master}\n{nonce}");
        let sig = self.pair.sign(&rng, msg.as_bytes()).unwrap();
        BASE64_STD.encode(sig.as_ref())
    }
}

fn make_state(access: AccessMode) -> Arc<AppState> {
    let mut cfg = Config::test_default(Mode::Signal);
    cfg.access = access;
    AppState::new(Arc::new(cfg), Arc::new(Metrics::new()), Arc::new(LogBuffer::new(64)))
}

fn make_outbox() -> (Outbox, mpsc::UnboundedReceiver<String>) {
    let (tx, rx) = mpsc::unbounded_channel();
    (Outbox::new(tx), rx)
}

fn recv_json(rx: &mut mpsc::UnboundedReceiver<String>) -> Value {
    serde_json::from_str(&rx.try_recv().unwrap()).unwrap()
}

async fn welcome_session(
    state: &Arc<AppState>,
    conn_id: u64,
    dev: &TestDevice,
) -> (Session, mpsc::UnboundedReceiver<String>) {
    let (tx, mut rx) = make_outbox();
    let mut sess = Session::new(conn_id, tx, None);
    sess.handle(ClientMsg::Hello { v: 1 }, state).await;
    let nonce_msg = recv_json(&mut rx);
    let nonce = nonce_msg["nonce"].as_str().unwrap();
    let sig = dev.sign_prove(&state.config.master_id, nonce);
    sess.handle(
        ClientMsg::Prove { device: dev.id.clone(), key: dev.key_b64.clone(), sig },
        state,
    )
    .await;
    let welcome = recv_json(&mut rx);
    assert_eq!(welcome["type"], "welcome");
    (sess, rx)
}

#[tokio::test]
async fn two_devices_exchange_knock_and_replace_keys() {
    let state = make_state(AccessMode::Public);
    let dev_a = TestDevice::new();
    let dev_b = TestDevice::new();
    let (mut a, mut rx_a) = welcome_session(&state, 1, &dev_a).await;
    let (mut b, mut rx_b) = welcome_session(&state, 2, &dev_b).await;

    let listen_msg: ClientMsg =
        serde_json::from_str(&format!(r#"{{"type":"listen","keys":["{KEY_A}"]}}"#)).unwrap();
    a.handle(listen_msg, &state).await;
    assert_eq!(recv_json(&mut rx_a)["type"], "ok");

    let payload = BASE64_STD.encode(b"sealed-knock-bytes");
    let post_msg: ClientMsg = serde_json::from_str(&format!(
        r#"{{"type":"post","to":"{KEY_A}","data":"{payload}"}}"#
    ))
    .unwrap();
    b.handle(post_msg, &state).await;
    let ok = recv_json(&mut rx_b);
    assert_eq!(ok["type"], "post_ok");
    assert_eq!(ok["heard"], 1);
    let posted = recv_json(&mut rx_a);
    assert_eq!(posted["type"], "posted");
    assert_eq!(posted["data"], payload);

    // Replacing keys drops KEY_A and listens on KEY_B (case-insensitive hex).
    a.handle(ClientMsg::Listen { keys: vec![KEY_B.to_ascii_uppercase()] }, &state).await;
    assert_eq!(recv_json(&mut rx_a)["type"], "ok");
    b.handle(ClientMsg::Post { to: KEY_A.into(), data: payload.clone() }, &state).await;
    assert_eq!(recv_json(&mut rx_b)["heard"], 0);
    assert!(rx_a.try_recv().is_err());

    b.handle(ClientMsg::Post { to: KEY_B.into(), data: payload.clone() }, &state).await;
    assert_eq!(recv_json(&mut rx_b)["heard"], 1);
    assert_eq!(recv_json(&mut rx_a)["data"], payload);
}

#[tokio::test]
async fn two_listeners_on_one_key_and_limits() {
    let state = make_state(AccessMode::Public);
    let (dev_a, dev_b, dev_c) = (TestDevice::new(), TestDevice::new(), TestDevice::new());
    let (mut a, mut rx_a) = welcome_session(&state, 1, &dev_a).await;
    let (mut b, mut rx_b) = welcome_session(&state, 2, &dev_b).await;
    let (mut c, mut rx_c) = welcome_session(&state, 3, &dev_c).await;

    a.handle(ClientMsg::Listen { keys: vec![KEY_A.into()] }, &state).await;
    b.handle(ClientMsg::Listen { keys: vec![KEY_A.into(), KEY_A.into()] }, &state).await;
    assert_eq!(recv_json(&mut rx_a)["type"], "ok");
    assert_eq!(recv_json(&mut rx_b)["type"], "ok");

    let payload = BASE64_STD.encode(b"shared");
    c.handle(ClientMsg::Post { to: KEY_A.into(), data: payload.clone() }, &state).await;
    assert_eq!(recv_json(&mut rx_c)["heard"], 2);
    assert_eq!(recv_json(&mut rx_a)["data"], payload);
    assert_eq!(recv_json(&mut rx_b)["data"], payload);
    assert!(rx_b.try_recv().is_err());

    // At most 8 outboxes per key.
    let hub = PostHub::new();
    let mut rxs = Vec::new();
    for id in 1..=(MAX_CONNS_PER_KEY as u64 + 2) {
        let (tx, rx) = make_outbox();
        assert!(hub.listen(id, &tx, vec![KEY_C.into()]).is_ok());
        rxs.push(rx);
    }
    assert_eq!(hub.post("m1", KEY_C, &payload, Instant::now()).unwrap(), MAX_CONNS_PER_KEY);
}

#[tokio::test]
async fn stranger_and_unproved_cannot_listen_or_post() {
    let payload = BASE64_STD.encode(b"x");

    for msg in [
        ClientMsg::Listen { keys: vec![KEY_A.into()] },
        ClientMsg::Post { to: KEY_A.into(), data: payload.clone() },
    ] {
        let state = make_state(AccessMode::Owner);
        let (tx, mut rx) = make_outbox();
        let mut sess = Session::new(10, tx, None);
        sess.handle(msg, &state).await;
        let err = recv_json(&mut rx);
        assert_eq!(err["error"], "not allowed");
        assert!(sess.should_close());
    }

    let state = make_state(AccessMode::Public);
    let (tx, mut rx) = make_outbox();
    let mut sess = Session::new(11, tx, None);
    sess.handle(ClientMsg::Listen { keys: vec![KEY_A.into()] }, &state).await;
    assert_eq!(recv_json(&mut rx)["error"], "not proved");
    sess.handle(ClientMsg::Post { to: KEY_A.into(), data: payload }, &state).await;
    assert_eq!(recv_json(&mut rx)["error"], "not proved");
    assert_eq!(state.posts.key_count(), 0);
}

#[test]
fn sixty_one_posts_rate_limit_and_validation() {
    let hub = PostHub::new();
    let (tx, mut rx) = make_outbox();
    hub.listen(1, &tx, vec![KEY_A.into()]).unwrap();
    let payload = BASE64_STD.encode(b"ok");
    let t0 = Instant::now();

    for i in 0..MAX_POSTS_PER_MIN {
        let now = t0 + Duration::from_millis(i as u64 * 100);
        assert_eq!(hub.post("mark-a", KEY_A, &payload, now).unwrap(), 1);
    }
    assert_eq!(
        hub.post("mark-a", KEY_A, &payload, t0 + Duration::from_secs(10)),
        Err("rate limited")
    );
    // Different mark is unaffected.
    assert_eq!(hub.post("mark-b", KEY_A, &payload, t0 + Duration::from_secs(10)).unwrap(), 1);
    // After 60 s the window opens again.
    assert_eq!(hub.post("mark-a", KEY_A, &payload, t0 + Duration::from_secs(60)).unwrap(), 1);
    while rx.try_recv().is_ok() {}

    // Validation errors.
    assert_eq!(hub.listen(2, &tx, vec![KEY_A.into(), KEY_B.into(), KEY_C.into()]), Err("invalid"));
    assert_eq!(hub.listen(2, &tx, vec!["short".into()]), Err("invalid"));
    assert_eq!(hub.post("mark-v", "not-hex", &payload, t0), Err("invalid"));
    assert_eq!(hub.post("mark-v", KEY_A, "", t0), Err("invalid"));
    assert_eq!(hub.post("mark-v", KEY_A, "!!!", t0), Err("invalid"));
    let max_ok = BASE64_STD.encode(vec![7u8; MAX_POST_BYTES]);
    assert_eq!(hub.post("mark-v", KEY_A, &max_ok, t0).unwrap(), 1);
    let too_big = BASE64_STD.encode(vec![7u8; MAX_POST_BYTES + 1]);
    assert_eq!(hub.post("mark-v", KEY_A, &too_big, t0), Err("invalid"));

    // Outbox without room is skipped and not counted.
    tx.queued.store(MAX_OUTBOX_BYTES, Ordering::Release);
    assert_eq!(hub.post("mark-room", KEY_A, &payload, t0).unwrap(), 0);
}

#[tokio::test]
async fn closing_connection_leaves_no_key_behind() {
    let state = make_state(AccessMode::Public);
    let dev = TestDevice::new();
    let (mut sess, mut rx) = welcome_session(&state, 42, &dev).await;
    sess.handle(ClientMsg::Listen { keys: vec![KEY_A.into(), KEY_B.into()] }, &state).await;
    assert_eq!(recv_json(&mut rx)["type"], "ok");
    assert_eq!(state.posts.key_count(), 2);

    sess.close(&state).await;
    assert_eq!(state.posts.key_count(), 0);
    let payload = BASE64_STD.encode(b"after-close");
    assert_eq!(state.posts.post("mark-x", KEY_A, &payload, Instant::now()).unwrap(), 0);
    assert_eq!(state.posts.post("mark-x", KEY_B, &payload, Instant::now()).unwrap(), 0);
}
