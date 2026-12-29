use std::fs;
use std::net::SocketAddr;
use std::path::PathBuf;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;
use std::time::Duration;

use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::{mpsc, watch};
use tower::ServiceExt;

use lightsout_relay::cache::{
    is_valid_job_id, CacheStore, JobMeta, StoreError, MAX_GIVER_JOBS, MAX_JOB_BYTES,
    MAX_JOB_TTL_SECS,
};
use lightsout_relay::cache_node::CacheNode;
use lightsout_relay::challenge::run_challenges;
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::jobs::MAX_PART_BYTES;
use lightsout_relay::logbuf::{now_secs, LogBuffer};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::relay_client::run_relay_client;
use lightsout_relay::signal_msg::Outbox;
use lightsout_relay::turn::{run_turn_server_with_hooks, TurnHooks};
use lightsout_relay::{build_http_router, AppState};

static DIR_SEQ: AtomicU64 = AtomicU64::new(1);

struct TempDir(PathBuf);

impl TempDir {
    fn new(prefix: &str) -> Self {
        let id = DIR_SEQ.fetch_add(1, Ordering::Relaxed);
        let pid = std::process::id();
        let path = std::env::temp_dir().join(format!("lo-cache-test-{prefix}-{pid}-{id}"));
        let _ = fs::remove_dir_all(&path);
        fs::create_dir_all(&path).expect("create temp dir");
        Self(path)
    }
}

impl Drop for TempDir {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn job_id(seed: u64) -> String {
    let hash = Sha256::digest(seed.to_le_bytes());
    hex_encode(&hash)
}

fn hex_encode(bytes: &[u8]) -> String {
    let mut out = String::with_capacity(bytes.len() * 2);
    for b in bytes {
        out.push_str(&format!("{b:02x}"));
    }
    out
}

fn make_meta(id: String, giver: &str, size: u64, till: u64) -> JobMeta {
    JobMeta {
        job: id,
        to: vec!["aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa".to_string()],
        till,
        size,
        giver: giver.to_string(),
    }
}

#[test]
fn cache_limits_and_expiry() {
    let tmp = TempDir::new("limits");
    let now = 1_700_000_000u64;
    let total_limit = 6 * 1024 * 1024u64;
    let store = CacheStore::open(&tmp.0, total_limit, now).expect("open cache");

    // Job size > 1 200 000 rejected.
    let big = vec![7u8; MAX_JOB_BYTES as usize + 1];
    let err = store
        .put(&make_meta(job_id(1), "g1", big.len() as u64, now + 60), &big, now)
        .unwrap_err();
    assert_eq!(err, StoreError::Invalid);

    // TTL > 48 h rejected.
    let small = vec![1u8; 16];
    let err = store
        .put(
            &make_meta(job_id(2), "g1", small.len() as u64, now + MAX_JOB_TTL_SECS + 1),
            &small,
            now,
        )
        .unwrap_err();
    assert_eq!(err, StoreError::Invalid);

    // Already expired rejected.
    let err = store
        .put(&make_meta(job_id(3), "g1", small.len() as u64, now), &small, now)
        .unwrap_err();
    assert_eq!(err, StoreError::Invalid);

    // 5 MiB per giver limit.
    let chunk = vec![0x42u8; 1024 * 1024];
    for i in 0..5u64 {
        store
            .put(&make_meta(job_id(10 + i), "g-bytes", chunk.len() as u64, now + 3600), &chunk, now)
            .expect("within 5 MiB giver limit");
    }
    let one_byte = vec![0x42u8; 1];
    let err = store
        .put(&make_meta(job_id(20), "g-bytes", 1, now + 3600), &one_byte, now)
        .unwrap_err();
    assert_eq!(err, StoreError::Limit);

    // Full total limit never evicts existing jobs.
    let fill = vec![0x11u8; 1024 * 1024];
    store
        .put(&make_meta(job_id(21), "g-other", fill.len() as u64, now + 3600), &fill, now)
        .expect("fill 6th MiB");
    let err = store
        .put(&make_meta(job_id(22), "g-other", 1, now + 3600), &one_byte, now)
        .unwrap_err();
    assert_eq!(err, StoreError::Full);
    assert!(store.get(&job_id(10), now).is_some(), "existing job must stay on full");

    // 200 jobs per giver limit.
    let tmp2 = TempDir::new("count");
    let store2 = CacheStore::open(&tmp2.0, 10 * 1024 * 1024, now).expect("open cache 2");
    for i in 0..(MAX_GIVER_JOBS as u64) {
        store2
            .put(&make_meta(job_id(100 + i), "g-cnt", 1, now + 100), &one_byte, now)
            .expect("within 200 job limit");
    }
    let err = store2
        .put(&make_meta(job_id(999), "g-cnt", 1, now + 100), &one_byte, now)
        .unwrap_err();
    assert_eq!(err, StoreError::Limit);

    // Sweep removes expired files.
    let removed = store2.sweep(now + 101);
    assert_eq!(removed, MAX_GIVER_JOBS);
    assert_eq!(store2.stats().jobs, 0);
    assert_eq!(store2.stats().bytes, 0);
}

#[test]
fn cache_restart_cleans_damaged_and_keeps_valid() {
    let tmp = TempDir::new("restart");
    let now = 1_700_000_000u64;
    let payload: Vec<u8> = (0..50_000u32).map(|i| (i % 251) as u8).collect();
    let expected_sha = Sha256::digest(&payload);
    let valid_id = job_id(42);
    let corrupt_id = job_id(43);

    {
        let store = CacheStore::open(&tmp.0, 10 * 1024 * 1024, now).expect("open 1");
        store
            .put(&make_meta(valid_id.clone(), "g1", payload.len() as u64, now + 600), &payload, now)
            .expect("store valid");
    }

    // Plant a damaged job file and a stray .new file.
    let jobs_dir = tmp.0.join("jobs");
    fs::write(jobs_dir.join(&corrupt_id), b"not-json\n1234").expect("write corrupt");
    fs::write(jobs_dir.join(format!("{valid_id}.new")), b"partial").expect("write stray .new");

    let reopened = CacheStore::open(&tmp.0, 10 * 1024 * 1024, now + 1).expect("open 2");
    assert_eq!(reopened.stats().jobs, 1);
    assert!(!jobs_dir.join(&corrupt_id).exists());
    assert!(!jobs_dir.join(format!("{valid_id}.new")).exists());

    let holding = reopened.holding(now + 1);
    assert_eq!(holding.len(), 1);
    assert_eq!(holding[0].job, valid_id);

    let (_, got) = reopened.get(&valid_id, now + 1).expect("read after restart");
    assert_eq!(Sha256::digest(&got), expected_sha);

    // Unwritable CACHE_DIR (regular file path) returns the required message.
    let bad_path = tmp.0.join("not-a-dir");
    fs::write(&bad_path, b"block").expect("create blocking file");
    let err = match CacheStore::open(&bad_path, 1024 * 1024, now) {
        Ok(_) => panic!("expected unwritable error"),
        Err(e) => e,
    };
    assert_eq!(err, "CACHE_DIR is not writable");
}

#[test]
fn rejects_path_traversal_job_ids() {
    let tmp = TempDir::new("traversal");
    let now = 1_700_000_000u64;
    let store = CacheStore::open(&tmp.0, 10 * 1024 * 1024, now).expect("open");

    let bad_ids = [
        "../secret",
        "../../etc/passwd",
        "jobs/../outside",
        &"A".repeat(64),
        &"a".repeat(63),
        &"a".repeat(65),
        &format!("{}g", "a".repeat(63)),
    ];
    for id in bad_ids {
        assert!(!is_valid_job_id(id), "must reject {id}");
        let err = store
            .put(&make_meta(id.to_string(), "g1", 1, now + 60), &[1u8], now)
            .unwrap_err();
        assert_eq!(err, StoreError::Invalid);
        assert!(store.get(id, now).is_none());
        assert!(!store.remove(id));
    }
}

#[test]
fn cache_node_store_fetch_hash_drop_probe_and_challenge() {
    let tmp = TempDir::new("node");
    let now = now_secs();
    let store = Arc::new(CacheStore::open(&tmp.0, 10 * 1024 * 1024, now).expect("open"));
    let node = CacheNode::new(Some(store));

    let id = job_id(777);
    let payload: Vec<u8> = (0..100_000u32).map(|i| ((i * 37) % 256) as u8).collect();
    let expected_sha = Sha256::digest(&payload);

    assert!(node
        .handle(&json!({
            "type": "store",
            "job": id,
            "to": ["bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"],
            "till": now + 600,
            "size": payload.len(),
            "giver": "cccccccccccccccccccccccccccccccc",
        }))
        .is_empty());

    for (n, chunk) in payload.chunks(MAX_PART_BYTES).enumerate() {
        assert!(node
            .handle(&json!({
                "type": "store_part",
                "job": id,
                "n": n,
                "data": BASE64_STD.encode(chunk),
            }))
            .is_empty());
    }

    let end_replies = node.handle(&json!({ "type": "store_end", "job": id }));
    assert_eq!(end_replies, vec![json!({ "type": "stored", "job": id })]);

    let fetched = node.handle(&json!({ "type": "fetch", "job": id, "req": 9 }));
    assert_eq!(fetched.len(), 4);
    let mut rebuilt = Vec::new();
    for (i, frame) in fetched.iter().enumerate() {
        assert_eq!(frame["type"], "fetched");
        assert_eq!(frame["req"], 9);
        assert_eq!(frame["n"], i);
        assert_eq!(frame["last"], i == 3);
        let bytes = BASE64_STD
            .decode(frame["data"].as_str().expect("base64 data"))
            .expect("decode");
        rebuilt.extend_from_slice(&bytes);
    }
    assert_eq!(Sha256::digest(&rebuilt), expected_sha);

    assert!(node.handle(&json!({ "type": "drop", "job": id })).is_empty());
    let gone = node.handle(&json!({ "type": "fetch", "job": id, "req": 10 }));
    assert_eq!(gone, vec![json!({ "type": "fetched", "job": id, "req": 10, "gone": true })]);

    let probe = node.handle(&json!({ "type": "probe", "n": 2, "from": 55 }));
    assert_eq!(probe, vec![json!({ "type": "probe_ok", "n": 2, "from": 55 })]);

    // Challenge store + recall.
    let blk = vec![0x5au8; 1024];
    let blk_sha = hex_encode(&Sha256::digest(&blk));
    let c1 = node.handle(&json!({
        "type": "challenge",
        "id": "0011223344556677",
        "store": BASE64_STD.encode(&blk),
    }));
    assert_eq!(c1.len(), 1);
    assert_eq!(c1[0]["type"], "challenge_ok");
    assert!(c1[0].get("sha").is_none());

    let c2 = node.handle(&json!({
        "type": "challenge",
        "id": "8899aabbccddeeff",
        "recall": "0011223344556677",
    }));
    assert_eq!(c2[0]["sha"], blk_sha);

    let c3 = node.handle(&json!({
        "type": "challenge",
        "id": "1122334455667788",
        "recall": "0000000000000000",
    }));
    assert!(c3[0].get("sha").is_none());
}

#[tokio::test]
async fn mode_relay_against_master_in_one_process() {
    let mut master_cfg = Config::test_default(Mode::All);
    master_cfg.admin_token = Some("admin-test-secret".to_string());
    master_cfg.challenge_secs = 10;
    let master_state = AppState::new(
        Arc::new(master_cfg),
        Arc::new(Metrics::new()),
        Arc::new(LogBuffer::silent(64)),
    );
    let master_router = build_http_router(Arc::clone(&master_state));
    let listener = TcpListener::bind("127.0.0.1:0").await.expect("bind master");
    let master_addr: SocketAddr = listener.local_addr().expect("master addr");

    let (shutdown_tx, shutdown_rx) = watch::channel(false);
    let mut http_stop = shutdown_rx.clone();
    let http_task = tokio::spawn(async move {
        let svc = master_router.into_make_service_with_connect_info::<SocketAddr>();
        let _ = axum::serve(listener, svc)
            .with_graceful_shutdown(async move {
                let _ = http_stop.changed().await;
            })
            .await;
    });
    let challenge_task = tokio::spawn(run_challenges(Arc::clone(&master_state), shutdown_rx.clone()));

    // Start relay node with real UDP socket + TurnHooks + CacheNode + relay_client.
    let udp = Arc::new(UdpSocket::bind("127.0.0.1:0").await.expect("bind relay udp"));
    let stun_port = udp.local_addr().expect("relay udp addr").port();
    let (seen_tx, seen_rx) = mpsc::channel(32);
    let hooks = Arc::new(TurnHooks::new(seen_tx));

    let tmp = TempDir::new("e2e");
    let cache_store = Arc::new(CacheStore::open(&tmp.0, 10 * 1024 * 1024, now_secs()).expect("cache"));
    let cache_node = Arc::new(CacheNode::new(Some(cache_store)));

    let mut relay_cfg = Config::test_default(Mode::Relay);
    relay_cfg.node_id = "edge-node-1".to_string();
    relay_cfg.stun_port = stun_port;
    relay_cfg.node_public_ip = Some("127.0.0.1".parse().expect("ip"));
    relay_cfg.signal_url = Some(format!("ws://{master_addr}/ws"));
    let relay_cfg = Arc::new(relay_cfg);

    let turn_task = tokio::spawn(run_turn_server_with_hooks(
        udp,
        Arc::clone(&relay_cfg),
        Arc::new(Metrics::new()),
        Arc::new(LogBuffer::silent(64)),
        Arc::clone(&hooks),
        shutdown_rx.clone(),
    ));
    let client_task = tokio::spawn(run_relay_client(
        Arc::clone(&relay_cfg),
        Arc::new(Metrics::new()),
        Arc::new(LogBuffer::silent(64)),
        hooks,
        seen_rx,
        Some(Arc::clone(&cache_node)),
        shutdown_rx.clone(),
    ));

    // Wait for registration and first relay challenge pass (listed_relay = true).
    let mut listed_relay = false;
    for _ in 0..80 {
        let dir = master_state.registry.directory(None, None, None);
        if dir.relays.iter().any(|n| n.node_id == "edge-node-1") {
            listed_relay = true;
            break;
        }
        tokio::time::sleep(Duration::from_millis(100)).await;
    }
    assert!(listed_relay, "relay node should pass STUN challenge and be listed");

    // Capabilities must omit `turn` over ws:// and include `stun` + `cache_node`.
    let active = master_state.registry.list_active();
    let info = active.iter().find(|n| n.node_id == "edge-node-1").expect("node active");
    assert!(info.capabilities.iter().any(|c| c == "stun"));
    assert!(info.capabilities.iter().any(|c| c == "cache_node"));
    assert!(!info.capabilities.iter().any(|c| c == "turn"));

    // Mark cache listed after verifying challenge works in second round via run_one_challenge.
    let target = master_state
        .registry
        .challenge_targets()
        .into_iter()
        .find(|t| t.node_id == "edge-node-1")
        .expect("challenge target");
    lightsout_relay::challenge::run_one_challenge(Arc::clone(&master_state), target).await;
    assert!(
        master_state.registry.is_listed_cache("edge-node-1"),
        "relay node should pass cache recall challenge and be listed for cache"
    );

    // Store and fetch a job through master's JobHub -> WS -> relay CacheNode -> disk -> back.
    let jid = job_id(2026);
    let payload: Vec<u8> = (0..40_000u32).map(|i| (i % 253) as u8).collect();
    let expected_sha = Sha256::digest(&payload);
    let (gtx, mut grx) = mpsc::unbounded_channel();
    let giver_out = Outbox::new(gtx);
    let giver = "11111111111111111111111111111111";
    let recip = "22222222222222222222222222222222";
    master_state.jobs.on_job_put(
        900,
        giver,
        &giver_out,
        jid.clone(),
        vec![recip.to_string()],
        now_secs() + 600,
        payload.len() as u64,
        vec!["edge-node-1".to_string()],
        &master_state.registry,
    );
    let go: Value = serde_json::from_str(&grx.recv().await.expect("job_go")).expect("json");
    assert_eq!(go["type"], "job_go");
    for (n, chunk) in payload.chunks(MAX_PART_BYTES).enumerate() {
        master_state
            .jobs
            .on_job_part(900, &giver_out, &jid, n as u32, &BASE64_STD.encode(chunk));
    }
    master_state.jobs.on_job_end(900, &giver_out, &jid);
    let kept: Value = serde_json::from_str(&grx.recv().await.expect("job_kept")).expect("json");
    assert_eq!(kept["type"], "job_kept");
    assert_eq!(kept["node_id"], "edge-node-1");

    // Fetch back as recipient.
    let (rtx, mut rrx) = mpsc::unbounded_channel();
    let recip_out = Outbox::new(rtx);
    master_state
        .jobs
        .on_job_get(recip, &recip_out, &jid, &master_state.registry);
    let mut rebuilt = Vec::new();
    loop {
        let frame: Value = serde_json::from_str(&rrx.recv().await.expect("job_data")).expect("json");
        assert_eq!(frame["type"], "job_data");
        assert_ne!(frame.get("gone").and_then(Value::as_bool), Some(true));
        let data = BASE64_STD
            .decode(frame["data"].as_str().expect("b64"))
            .expect("decode");
        rebuilt.extend_from_slice(&data);
        if frame["last"] == true {
            break;
        }
    }
    assert_eq!(Sha256::digest(&rebuilt), expected_sha);

    // Check /admin/api/stats and /admin/api/nodes fields.
    let stats_resp = build_http_router(Arc::clone(&master_state))
        .oneshot(
            http::Request::builder()
                .uri("/admin/api/stats")
                .header("Authorization", "Bearer admin-test-secret")
                .body(axum::body::Body::empty())
                .unwrap(),
        )
        .await
        .expect("stats resp");
    let stats_bytes = axum::body::to_bytes(stats_resp.into_body(), usize::MAX).await.unwrap();
    let stats_json: Value = serde_json::from_slice(&stats_bytes).unwrap();
    assert_eq!(stats_json["cache"]["enabled"], false);
    assert_eq!(stats_json["index_jobs"], 1);

    let nodes_resp = build_http_router(Arc::clone(&master_state))
        .oneshot(
            http::Request::builder()
                .uri("/admin/api/nodes")
                .header("Authorization", "Bearer admin-test-secret")
                .body(axum::body::Body::empty())
                .unwrap(),
        )
        .await
        .expect("nodes resp");
    let nodes_bytes = axum::body::to_bytes(nodes_resp.into_body(), usize::MAX).await.unwrap();
    let nodes_json: Value = serde_json::from_slice(&nodes_bytes).unwrap();
    let n0 = &nodes_json["nodes"][0];
    assert_eq!(n0["listed"], true);
    assert!(n0["reliability"].as_u64().is_some());
    assert!(n0["capabilities"].as_array().is_some());

    let _ = shutdown_tx.send(true);
    let _ = tokio::time::timeout(Duration::from_secs(3), client_task).await;
    let _ = tokio::time::timeout(Duration::from_secs(3), turn_task).await;
    let _ = tokio::time::timeout(Duration::from_secs(3), challenge_task).await;
    let _ = tokio::time::timeout(Duration::from_secs(3), http_task).await;
}
