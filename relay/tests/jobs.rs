use std::sync::Arc;
use std::time::{SystemTime, UNIX_EPOCH};

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::identity::device_of_key;
use lightsout_relay::jobs::{
    FinishResult, JobIndex, MAX_GIVER_BYTES, MAX_JOB_BYTES, MAX_JOB_TTL_SECS, MAX_PART_BYTES,
};
use lightsout_relay::logbuf::LogBuffer;
use lightsout_relay::metrics::Metrics;
use lightsout_relay::session::Session;
use lightsout_relay::signal_msg::{ClientMsg, DoneReceipt, HoldingItem, Outbox, MAX_OUTBOX_BYTES};
use lightsout_relay::AppState;
use ring::rand::SystemRandom;
use ring::signature::{EcdsaKeyPair, KeyPair, ECDSA_P256_SHA256_ASN1_SIGNING};
use tokio::sync::mpsc;

fn make_key() -> (EcdsaKeyPair, String, String) {
    let rng = SystemRandom::new();
    let pkcs8 = EcdsaKeyPair::generate_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &rng).unwrap();
    let kp =
        EcdsaKeyPair::from_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, pkcs8.as_ref(), &rng).unwrap();
    let pub_b64 = BASE64_STD.encode(kp.public_key().as_ref());
    let dev = device_of_key(kp.public_key().as_ref()).unwrap();
    (kp, pub_b64, dev)
}

fn sign_proof(kp: &EcdsaKeyPair, master: &str, nonce: &str) -> String {
    let rng = SystemRandom::new();
    let msg = format!("lightsout-master-v1\n{master}\n{nonce}");
    let sig = kp.sign(&rng, msg.as_bytes()).unwrap();
    BASE64_STD.encode(sig.as_ref())
}

fn sign_done(kp: &EcdsaKeyPair, key_b64: &str, by: &str, job: &str, at: u64) -> DoneReceipt {
    let rng = SystemRandom::new();
    let msg = format!("lightsout-done-v1\n{job}\n{at}");
    let sig = kp.sign(&rng, msg.as_bytes()).unwrap();
    DoneReceipt {
        job: job.to_string(),
        by: by.to_string(),
        key: key_b64.to_string(),
        at: serde_json::json!(at),
        sig: BASE64_STD.encode(sig.as_ref()),
    }
}

fn job_hex(byte: u8) -> String {
    format!("{:02x}", byte).repeat(32)
}

fn now_secs() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs()
}

fn test_state() -> Arc<AppState> {
    let cfg = Arc::new(Config::test_default(Mode::Signal));
    AppState::new(cfg, Arc::new(Metrics::new()), Arc::new(LogBuffer::new(64)))
}

async fn connect_proved(
    state: &AppState,
    conn_id: u64,
    kp: &EcdsaKeyPair,
    key_b64: &str,
    dev: &str,
) -> (Session, mpsc::UnboundedReceiver<String>) {
    let (tx, mut rx) = mpsc::unbounded_channel();
    let mut sess = Session::new(conn_id, Outbox::new(tx), None);
    sess.handle(ClientMsg::Hello { v: 1 }, state).await;
    let nonce_msg: serde_json::Value = serde_json::from_str(&rx.recv().await.unwrap()).unwrap();
    let nonce = nonce_msg["nonce"].as_str().unwrap().to_string();
    let sig = sign_proof(kp, &state.config.master_id, &nonce);
    sess.handle(
        ClientMsg::Prove {
            device: dev.to_string(),
            key: key_b64.to_string(),
            sig,
        },
        state,
    )
    .await;
    let welcome: serde_json::Value = serde_json::from_str(&rx.recv().await.unwrap()).unwrap();
    assert_eq!(welcome["type"], "welcome");
    (sess, rx)
}

async fn connect_cache_node(
    state: &AppState,
    conn_id: u64,
    node_id: &str,
    score: u8,
) -> (Session, mpsc::UnboundedReceiver<String>) {
    let (tx, mut rx) = mpsc::unbounded_channel();
    let mut sess = Session::new(conn_id, Outbox::new(tx), None);
    sess.handle(
        ClientMsg::Register {
            node_id: node_id.to_string(),
            endpoint: String::new(),
            region: Some("eu".to_string()),
            lat: None,
            lon: None,
            capabilities: vec!["cache_node".to_string()],
            active_allocations: 0,
            latency_hint_ms: None,
            auth_token: None,
            turn_secret: None,
        },
        state,
    )
    .await;
    let ok: serde_json::Value = serde_json::from_str(&rx.recv().await.unwrap()).unwrap();
    assert_eq!(ok["type"], "registered");
    state.registry.set_listed(node_id, "cache", true, score);
    (sess, rx)
}

fn recv_json(rx: &mut mpsc::UnboundedReceiver<String>) -> serde_json::Value {
    serde_json::from_str(&rx.try_recv().expect("expected message")).unwrap()
}

#[test]
fn index_limits_holders_and_done_rules() {
    let mut idx = JobIndex::new();
    let now = 1_700_000_000u64;
    let till = now + 3600;
    let (_, _, giver) = make_key();
    let (_, _, recip) = make_key();
    let (_, _, other) = make_key();
    let job1 = job_hex(0x11);
    let nodes3 = vec!["n1".into(), "n2".into(), "n3".into()];

    // 5 MiB + 1 byte of one giver is `limit`.
    let chunk = MAX_JOB_BYTES;
    for i in 0..4u8 {
        let j = job_hex(0x20 + i);
        assert!(idx
            .check_put(&giver, &j, &[recip.clone()], till, chunk, &["n1".into()], now)
            .is_ok());
        idx.insert_job(&giver, &j, vec![recip.clone()], till, chunk);
        assert!(idx.add_holder(&j, "n1"));
    }
    let rem = MAX_GIVER_BYTES - 4 * chunk;
    assert_eq!(
        idx.check_put(&giver, &job1, &[recip.clone()], till, rem + 1, &["n1".into()], now),
        Err("limit")
    );
    assert!(idx
        .check_put(&giver, &job1, &[recip.clone()], till, rem, &nodes3, now)
        .is_ok());

    // `till` of 48 h + 120 s is `till`.
    assert_eq!(
        idx.check_put(
            &giver,
            &job_hex(0x33),
            &[recip.clone()],
            now + MAX_JOB_TTL_SECS + 120,
            10,
            &["n1".into()],
            now
        ),
        Err("till")
    );

    // Kept by 3, a fourth refused, also by a second give.
    idx.insert_job(&giver, &job1, vec![recip.clone()], till, rem);
    assert!(idx.add_holder(&job1, "n1"));
    assert!(idx.add_holder(&job1, "n2"));
    assert!(idx.add_holder(&job1, "n3"));
    assert!(!idx.add_holder(&job1, "n4"));
    assert_eq!(
        idx.check_put(&giver, &job1, &[recip.clone()], till, rem, &["n4".into()], now),
        Err("nodes")
    );

    // A device not in `to` gets nothing.
    assert!(idx.holders_for(&job1, &other, now).is_none());
    assert!(idx.list_for(&other, now).is_empty());
    assert_eq!(idx.holders_for(&job1, &recip, now).unwrap().len(), 3);

    // Done by a device outside `to` changes nothing.
    let bad_done = DoneReceipt {
        job: job1.clone(),
        by: other.clone(),
        key: String::new(),
        at: serde_json::json!(now),
        sig: String::new(),
    };
    assert_eq!(idx.finish(bad_done, now), FinishResult::NotAllowed);
    assert!(idx.holders_for(&job1, &recip, now).is_some());

    // Right done removes job and returns all 3 holders and giver.
    let ok_done = DoneReceipt {
        job: job1.clone(),
        by: recip.clone(),
        key: String::new(),
        at: serde_json::json!(now),
        sig: String::new(),
    };
    match idx.finish(ok_done, now) {
        FinishResult::Done(fin) => {
            assert_eq!(fin.holders, nodes3);
            assert_eq!(fin.giver.as_deref(), Some(giver.as_str()));
        }
        other => panic!("unexpected finish result: {other:?}"),
    }
    assert!(idx.holders_for(&job1, &recip, now).is_none());
    assert_eq!(idx.done_for_giver(&giver, now).len(), 1);
}

#[tokio::test]
async fn ws_put_take_failover_done_and_holding() {
    let state = test_state();
    let now = now_secs();
    let till = now + 3600;
    let (gkp, gkey, gdev) = make_key();
    let (rkp, rkey, rdev) = make_key();
    let (okp, okey, odev) = make_key();
    let job = job_hex(0xab);

    let (mut n1, mut n1_rx) = connect_cache_node(&state, 1, "n1", 80).await;
    let (mut n2, mut n2_rx) = connect_cache_node(&state, 2, "n2", 95).await;
    let (mut n3, mut n3_rx) = connect_cache_node(&state, 3, "n3", 70).await;
    let (mut n4, mut n4_rx) = connect_cache_node(&state, 4, "n4", 60).await;

    let (mut giver, mut giver_rx) = connect_proved(&state, 10, &gkp, &gkey, &gdev).await;
    let payload = b"sealed-job-payload-bytes";
    let b64 = BASE64_STD.encode(payload);

    giver
        .handle(
            ClientMsg::JobPut {
                job: job.clone(),
                to: vec![rdev.clone()],
                till,
                size: payload.len() as u64,
                nodes: vec!["n1".into(), "n2".into(), "n3".into()],
            },
            &state,
        )
        .await;
    assert_eq!(recv_json(&mut giver_rx)["type"], "job_go");
    for rx in [&mut n1_rx, &mut n2_rx, &mut n3_rx] {
        assert_eq!(recv_json(rx)["type"], "store");
    }

    giver
        .handle(ClientMsg::JobPart { job: job.clone(), n: 0, data: b64.clone() }, &state)
        .await;
    for rx in [&mut n1_rx, &mut n2_rx, &mut n3_rx] {
        assert_eq!(recv_json(rx)["type"], "store_part");
    }

    giver.handle(ClientMsg::JobEnd { job: job.clone() }, &state).await;
    for rx in [&mut n1_rx, &mut n2_rx, &mut n3_rx] {
        assert_eq!(recv_json(rx)["type"], "store_end");
    }

    n1.handle(ClientMsg::Stored { job: job.clone() }, &state).await;
    n2.handle(ClientMsg::Stored { job: job.clone() }, &state).await;
    n3.handle(ClientMsg::Stored { job: job.clone() }, &state).await;
    for _ in 0..3 {
        assert_eq!(recv_json(&mut giver_rx)["type"], "job_kept");
    }

    // Second give attempting a fourth holder is refused with `nodes`.
    giver
        .handle(
            ClientMsg::JobPut {
                job: job.clone(),
                to: vec![rdev.clone()],
                till,
                size: payload.len() as u64,
                nodes: vec!["n4".into()],
            },
            &state,
        )
        .await;
    let refused = recv_json(&mut giver_rx);
    assert_eq!(refused["type"], "job_no");
    assert_eq!(refused["why"], "nodes");

    // Giver disconnects before done arrives.
    giver.close(&state).await;

    // Device outside `to` gets nothing.
    let (mut outsider, mut out_rx) = connect_proved(&state, 11, &okp, &okey, &odev).await;
    outsider.handle(ClientMsg::JobGet { job: job.clone() }, &state).await;
    assert_eq!(recv_json(&mut out_rx)["gone"], true);

    // Forged done and outsider done change nothing.
    let mut forged = sign_done(&rkp, &rkey, &rdev, &job, now);
    forged.sig = BASE64_STD.encode(b"not-a-valid-signature");
    outsider.handle(ClientMsg::JobDone { done: forged }, &state).await;
    assert_eq!(recv_json(&mut out_rx)["type"], "error");
    let wrong_by = sign_done(&okp, &okey, &odev, &job, now);
    outsider.handle(ClientMsg::JobDone { done: wrong_by }, &state).await;
    assert_eq!(recv_json(&mut out_rx)["type"], "error");
    assert!(n1_rx.try_recv().is_err());

    // Recipient connects -> gets `jobs` list after `welcome`.
    let (mut recip, mut recip_rx) = connect_proved(&state, 12, &rkp, &rkey, &rdev).await;
    let jobs_msg = recv_json(&mut recip_rx);
    assert_eq!(jobs_msg["type"], "jobs");
    assert_eq!(jobs_msg["list"][0]["job"], job);

    // Take starts on best-score node (n2: score 95), which drops mid-take -> replaced by n1 (80).
    recip.handle(ClientMsg::JobGet { job: job.clone() }, &state).await;
    let fetch1 = recv_json(&mut n2_rx);
    assert_eq!(fetch1["type"], "fetch");
    n2.close(&state).await;
    let fetch2 = recv_json(&mut n1_rx);
    assert_eq!(fetch2["type"], "fetch");
    let req2 = fetch2["req"].as_u64().unwrap();
    n1.handle(
        ClientMsg::Fetched {
            job: Some(job.clone()),
            req: req2,
            n: 0,
            data: Some(b64.clone()),
            last: true,
            gone: false,
        },
        &state,
    )
    .await;
    let got = recv_json(&mut recip_rx);
    assert_eq!(got["type"], "job_data");
    assert_eq!(got["n"], 0);
    assert_eq!(got["last"], true);
    assert_eq!(got["data"], b64);

    // Valid done drops remaining holders and notifies giver on reconnect.
    let valid_done = sign_done(&rkp, &rkey, &rdev, &job, now);
    recip.handle(ClientMsg::JobDone { done: valid_done }, &state).await;
    assert_eq!(recv_json(&mut n1_rx)["type"], "drop");
    assert_eq!(recv_json(&mut n3_rx)["type"], "drop");

    let (_giver2, mut giver2_rx) = connect_proved(&state, 13, &gkp, &gkey, &gdev).await;
    let done_notice = recv_json(&mut giver2_rx);
    assert_eq!(done_notice["type"], "job_done");
    assert_eq!(done_notice["done"]["job"], job);

    // `holding` after master restart rebuilds index and drops a fourth copy.
    let fresh = test_state();
    let (mut h1, mut h1_rx) = connect_cache_node(&fresh, 1, "n1", 90).await;
    let (mut h2, mut h2_rx) = connect_cache_node(&fresh, 2, "n2", 90).await;
    let (mut h3, mut h3_rx) = connect_cache_node(&fresh, 3, "n3", 90).await;
    let (mut h4, mut h4_rx) = connect_cache_node(&fresh, 4, "n4", 90).await;
    let rjob = job_hex(0xcd);
    let item = HoldingItem {
        job: rjob.clone(),
        to: vec![rdev.clone()],
        till: now + 3600,
        size: 128,
        giver: gdev.clone(),
    };
    h1.handle(ClientMsg::Holding { jobs: vec![item.clone()] }, &fresh).await;
    h2.handle(ClientMsg::Holding { jobs: vec![item.clone()] }, &fresh).await;
    h3.handle(ClientMsg::Holding { jobs: vec![item.clone()] }, &fresh).await;
    assert!(h1_rx.try_recv().is_err());
    assert!(h2_rx.try_recv().is_err());
    assert!(h3_rx.try_recv().is_err());
    h4.handle(ClientMsg::Holding { jobs: vec![item] }, &fresh).await;
    let drop_msg = recv_json(&mut h4_rx);
    assert_eq!(drop_msg["type"], "drop");
    assert_eq!(drop_msg["job"], rjob);
    let (_r2, mut r2_rx) = connect_proved(&fresh, 20, &rkp, &rkey, &rdev).await;
    let rebuilt = recv_json(&mut r2_rx);
    assert_eq!(rebuilt["type"], "jobs");
    assert_eq!(rebuilt["list"][0]["job"], rjob);
    n4.handle(ClientMsg::Ping, &state).await;
    assert!(n4_rx.try_recv().is_ok());
}

#[tokio::test]
async fn bad_part_and_outbox_room() {
    let state = test_state();
    let now = now_secs();
    let (gkp, gkey, gdev) = make_key();
    let (_, _, rdev) = make_key();
    let (_n1, mut n1_rx) = connect_cache_node(&state, 1, "n1", 90).await;
    let (mut giver, mut giver_rx) = connect_proved(&state, 2, &gkp, &gkey, &gdev).await;
    let job = job_hex(0xef);

    giver
        .handle(
            ClientMsg::JobPut {
                job: job.clone(),
                to: vec![rdev],
                till: now + 3600,
                size: 100,
                nodes: vec!["n1".into()],
            },
            &state,
        )
        .await;
    assert_eq!(recv_json(&mut giver_rx)["type"], "job_go");
    assert_eq!(recv_json(&mut n1_rx)["type"], "store");

    // Part over 32 768 bytes aborts with invalid and store_end{bad:true}.
    let too_big = BASE64_STD.encode(vec![0u8; MAX_PART_BYTES + 1]);
    giver
        .handle(ClientMsg::JobPart { job: job.clone(), n: 0, data: too_big }, &state)
        .await;
    let no = recv_json(&mut giver_rx);
    assert_eq!(no["type"], "job_no");
    assert_eq!(no["why"], "invalid");
    let end = recv_json(&mut n1_rx);
    assert_eq!(end["type"], "store_end");
    assert_eq!(end["bad"], true);
    assert_eq!(state.jobs.index_len(), 0);

    let (tx, _rx) = mpsc::unbounded_channel();
    let box_out = Outbox::new(tx);
    assert!(box_out.room(MAX_OUTBOX_BYTES));
    assert!(!box_out.room(MAX_OUTBOX_BYTES + 1));
}
