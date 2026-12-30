use std::net::SocketAddr;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

use axum::body::Body;
use axum::http::{Request, StatusCode};
use lightsout_relay::access::{AccessMode, AccessStore, Role};
use lightsout_relay::config::{Config, Mode};
use lightsout_relay::limits::{
    mark_from_username, next_month_start_secs, utc_ym, Bucket, Dir, LimitConfig, Limits,
    TakeResult, UsageFile, MBIT_TO_BYTES_PER_SEC, USAGE_FILE,
};
use lightsout_relay::logbuf::LogBuffer;
use lightsout_relay::metrics::Metrics;
use lightsout_relay::stun_wire::{
    compute_turn_rest_password, StunBuilder, StunMessage, ATTR_ERROR_CODE, ATTR_NONCE, ATTR_REALM,
    ATTR_REQUESTED_TRANSPORT, ATTR_USERNAME, MSG_ALLOCATE_ERROR, MSG_ALLOCATE_REQUEST,
    MSG_ALLOCATE_RESPONSE, TRANSPORT_UDP,
};
use lightsout_relay::turn::{run_turn_server_with_hooks, TurnHooks};
use lightsout_relay::{build_http_router, AppState};
use tokio::net::{TcpListener, UdpSocket};
use tokio::sync::{mpsc, watch};
use tokio_tungstenite::connect_async;
use tower::ServiceExt;

type MonoClock = Arc<dyn Fn() -> Duration + Send + Sync>;
type WallClock = Arc<dyn Fn() -> u64 + Send + Sync>;

fn fake_clocks(start_ns: u64, start_wall: u64) -> (Arc<AtomicU64>, Arc<AtomicU64>, MonoClock, WallClock) {
    let mono = Arc::new(AtomicU64::new(start_ns));
    let wall = Arc::new(AtomicU64::new(start_wall));
    let m2 = Arc::clone(&mono);
    let w2 = Arc::clone(&wall);
    (
        mono,
        wall,
        Arc::new(move || Duration::from_nanos(m2.load(Ordering::Relaxed))),
        Arc::new(move || w2.load(Ordering::Relaxed)),
    )
}

fn temp_dir(name: &str) -> std::path::PathBuf {
    let p = std::env::temp_dir().join(format!("lo-limits-{name}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&p);
    std::fs::create_dir_all(&p).expect("create temp dir");
    p
}

#[test]
fn role_limits_and_overrides() {
    let cfg = LimitConfig::default();
    let own = cfg.for_role(Role::Own);
    let pub_l = cfg.for_role(Role::Public);
    assert_eq!((own.bytes_per_sec, own.allocations, own.connections), (20 * MBIT_TO_BYTES_PER_SEC, 8, 3));
    assert_eq!((pub_l.bytes_per_sec, pub_l.allocations, pub_l.connections), (4 * MBIT_TO_BYTES_PER_SEC, 4, 2));

    let ov = LimitConfig { device_mbit: Some(10), public_device_allocations: Some(2), ..LimitConfig::default() };
    assert_eq!(ov.for_role(Role::Friend).bytes_per_sec, 10 * MBIT_TO_BYTES_PER_SEC);
    assert_eq!(ov.for_role(Role::Public).bytes_per_sec, 10 * MBIT_TO_BYTES_PER_SEC);
    assert_eq!(ov.for_role(Role::Friend).allocations, 8);
    assert_eq!(ov.for_role(Role::Public).allocations, 2);
}

#[test]
fn mark_parsing_falls_back_to_whole_username() {
    assert_eq!(mark_from_username("1700000000:0123456789abcdef"), "0123456789abcdef");
    assert_eq!(mark_from_username("operator-user"), "operator-user");
    assert_eq!(mark_from_username("1700000000:not-hex-mark"), "1700000000:not-hex-mark");
}

#[test]
fn twenty_mbit_holds_within_5_percent_over_10s() {
    let mut b = Bucket::new(20 * MBIT_TO_BYTES_PER_SEC, Duration::ZERO);
    // Drain initial 1s burst so we measure sustained rate over exactly 10s.
    b.level = 0.0;
    let pkt = 1200u64;
    let mut passed = 0u64;
    let step = Duration::from_micros(100);
    let mut t = Duration::ZERO;
    while t < Duration::from_secs(10) {
        t += step;
        for _ in 0..2 {
            if b.take(pkt, t) {
                passed += pkt;
            }
        }
    }
    let expected = 20.0 * MBIT_TO_BYTES_PER_SEC as f64 * 10.0;
    let ratio = passed as f64 / expected;
    assert!((0.95..=1.05).contains(&ratio), "passed={passed} expected={expected} ratio={ratio}");
}

#[test]
fn two_allocations_share_bucket_two_devices_do_not_and_atomic_take() {
    let (mono, _wall, clock, wall_fn) = fake_clocks(0, 1_767_225_600); // 2026-01-01T00:00:00Z
    let limits = Limits::with_clocks(
        LimitConfig { device_mbit: Some(2), max_mbit: 4, ..LimitConfig::default() },
        Role::Own,
        None,
        UsageFile::new(utc_ym(1_767_225_600)),
        clock,
        wall_fn,
    );
    let a1 = limits.try_acquire_alloc("aaaa000000000001").unwrap();
    let a2 = limits.try_acquire_alloc("aaaa000000000001").unwrap();
    let b1 = limits.try_acquire_alloc("bbbb000000000002").unwrap();

    // 2 Mbit/s => 250_000 B/s, min bucket is 256 KiB (262_144 B).
    let ms_a1 = a1.mark_state();
    let ms_a2 = a2.mark_state();
    let ms_b1 = b1.mark_state();
    assert_eq!(limits.take_packet(&ms_a1, Dir::Up, 200_000), TakeResult::Ok);
    // Shared bucket: only 62_144 B left across a1 and a2.
    assert_eq!(limits.take_packet(&ms_a2, Dir::Up, 100_000), TakeResult::ShaperDrop);
    // Independent device B still has its full bucket.
    assert_eq!(limits.take_packet(&ms_b1, Dir::Up, 200_000), TakeResult::Ok);
    // Now server bucket (500_000 B) only has 100_000 B left, while B still has 62_144 B.
    assert_eq!(limits.take_packet(&ms_b1, Dir::Up, 60_000), TakeResult::Ok);
    // Advance clock 10ms, check atomic refusal doesn't consume mark bucket.
    mono.fetch_add(10_000_000, Ordering::Relaxed);
    assert_eq!(limits.take_packet(&ms_a2, Dir::Up, 60_000), TakeResult::ShaperDrop);
}

#[test]
fn month_ends_and_begins_and_restart_keeps_bytes() {
    let dir = temp_dir("month");
    let dec_start = 1_764_547_200u64; // 2025-12-01T00:00:00Z
    let (mono, wall, clock, wall_fn) = fake_clocks(0, dec_start);
    let cfg = LimitConfig {
        device_month_gb: Some(1),
        month_gb: 2,
        device_mbit: Some(100),
        max_mbit: 100,
        ..LimitConfig::default()
    };
    let limits = Limits::with_clocks(cfg.clone(), Role::Own, Some(dir.clone()), UsageFile::new(utc_ym(dec_start)), clock, wall_fn);
    let mut rx = limits.subscribe_events();
    let ms = limits.mark_state("1111222233334444");
    // Simulate near-quota state by advancing in chunks via save/reload with UsageFile.
    let mut u = UsageFile::new(utc_ym(dec_start));
    u.marks.insert("1111222233334444".into(), 999_999_500);
    u.save_atomic(&dir).unwrap();
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        let mode = std::fs::metadata(dir.join(USAGE_FILE)).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode, 0o600);
    }
    let (reloaded, corrupt) = UsageFile::load(&dir, &utc_ym(dec_start));
    assert!(!corrupt);
    assert_eq!(reloaded.marks.get("1111222233334444").copied(), Some(999_999_500));

    let (_, _, clock2, wall_fn2) = fake_clocks(mono.load(Ordering::Relaxed), wall.load(Ordering::Relaxed));
    let lim2 = Limits::with_clocks(cfg.clone(), Role::Own, Some(dir.clone()), reloaded, clock2, wall_fn2);
    let mut rx2 = lim2.subscribe_events();
    let ms2 = lim2.mark_state("1111222233334444");
    assert_eq!(lim2.take_packet(&ms2, Dir::Up, 1000), TakeResult::Ok);
    let ev = rx2.try_recv().expect("month event");
    assert_eq!(ev.what, "month");
    assert_eq!(ev.mark.as_deref(), Some("1111222233334444"));
    assert_eq!(ev.till, next_month_start_secs(dec_start));
    assert_eq!(lim2.take_packet(&ms2, Dir::Up, 10), TakeResult::MonthExceeded);
    assert!(lim2.try_acquire_alloc("1111222233334444").is_err());

    // Roll into January 2026: marks move to before, counters reset.
    let jan_start = next_month_start_secs(dec_start);
    let (mut u2, _) = UsageFile::load(&dir, &utc_ym(jan_start));
    assert_eq!(u2.month, "2026-01");
    assert!(u2.marks.is_empty());
    assert_eq!(u2.before.get("1111222233334444").copied(), Some(999_999_500));
    // Roll 2 months later: old data is cleared.
    u2.roll_month("2026-03");
    assert!(u2.before.is_empty() && u2.marks.is_empty());
    let _ = (&mut rx, &ms, std::fs::remove_dir_all(&dir));
}

#[tokio::test]
async fn ninth_allocation_refused_and_other_device_allowed() {
    let mut cfg = Config::test_default(Mode::All);
    cfg.access = AccessMode::Owner;
    cfg.turn_max_allocations = 64;
    let cfg = Arc::new(cfg);
    let limits = Arc::new(Limits::in_memory(cfg.limit_config(), Role::Own));
    let mut hooks = TurnHooks::new(mpsc::channel(4).0);
    hooks.limits = Some(Arc::clone(&limits));
    let sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let server_addr = sock.local_addr().unwrap();
    let (tx, rx) = watch::channel(false);
    let task = tokio::spawn(run_turn_server_with_hooks(
        sock, Arc::clone(&cfg), Arc::new(Metrics::new()), Arc::new(LogBuffer::new(64)), Arc::new(hooks), rx,
    ));

    let secret = cfg.turn_secret.as_deref().unwrap();
    let do_alloc = |user: String| async move {
        let c = UdpSocket::bind("127.0.0.1:0").await.unwrap();
        let req1 = StunBuilder::new(MSG_ALLOCATE_REQUEST, [1; 12])
            .attr_u32(ATTR_REQUESTED_TRANSPORT, u32::from(TRANSPORT_UDP) << 24)
            .build(None, false);
        c.send_to(&req1, server_addr).await.unwrap();
        let mut buf = [0u8; 2048];
        let (n, _) = c.recv_from(&mut buf).await.unwrap();
        let m1 = StunMessage::parse(&buf[..n]).unwrap();
        let realm = m1.attr_str(ATTR_REALM).unwrap();
        let nonce = m1.attr_str(ATTR_NONCE).unwrap();
        let pass = compute_turn_rest_password(secret, &user);
        let key = lightsout_relay::stun_wire::compute_long_term_key(&user, realm, &pass);
        let req2 = StunBuilder::new(MSG_ALLOCATE_REQUEST, [2; 12])
            .attr_u32(ATTR_REQUESTED_TRANSPORT, u32::from(TRANSPORT_UDP) << 24)
            .attr_str(ATTR_USERNAME, &user)
            .attr_str(ATTR_REALM, realm)
            .attr_str(ATTR_NONCE, nonce)
            .build(Some(&key), false);
        c.send_to(&req2, server_addr).await.unwrap();
        let (n, _) = c.recv_from(&mut buf).await.unwrap();
        let m2 = StunMessage::parse(&buf[..n]).unwrap();
        (c, m2.msg_type, m2.attr(ATTR_ERROR_CODE).map(|a| u16::from(a.value[2] & 0x07) * 100 + u16::from(a.value[3])))
    };

    let mut held = Vec::new();
    for i in 0..8 {
        let (c, mt, _) = do_alloc("9999999999:aaaa000000000001".into()).await;
        assert_eq!(mt, MSG_ALLOCATE_RESPONSE, "alloc {i}");
        held.push(c);
    }
    let (_, mt9, err9) = do_alloc("9999999999:aaaa000000000001".into()).await;
    assert_eq!(mt9, MSG_ALLOCATE_ERROR);
    assert_eq!(err9, Some(486));
    let (_, mt_b, _) = do_alloc("9999999999:bbbb000000000002".into()).await;
    assert_eq!(mt_b, MSG_ALLOCATE_RESPONSE);

    let _ = tx.send(true);
    let _ = task.await;
    drop(held);
}

#[tokio::test]
async fn thirty_one_connections_from_one_ip_refused_with_429() {
    let cfg = Arc::new(Config::test_default(Mode::All));
    let state = AppState::new(cfg, Arc::new(Metrics::new()), Arc::new(LogBuffer::new(64)));
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let router = build_http_router(Arc::clone(&state));
    let srv = tokio::spawn(async move {
        let _ = axum::serve(listener, router.into_make_service_with_connect_info::<SocketAddr>()).await;
    });

    let mut conns = Vec::new();
    for _ in 0..30 {
        let (ws, _) = connect_async(format!("ws://{addr}/ws")).await.expect("ws ok");
        conns.push(ws);
    }
    let res = connect_async(format!("ws://{addr}/ws")).await;
    match res {
        Err(tokio_tungstenite::tungstenite::Error::Http(resp)) => assert_eq!(resp.status(), StatusCode::TOO_MANY_REQUESTS),
        other => panic!("expected 429, got {other:?}"),
    }
    for mut ws in conns { let _ = ws.close(None).await; }
    srv.abort();
}

#[tokio::test]
async fn oldest_connection_gives_way_and_admin_usage_has_no_ip() {
    let mut cfg = Config::test_default(Mode::All);
    cfg.access = AccessMode::Owner;
    cfg.admin_token = Some("adm-secret".into());
    let cfg = Arc::new(cfg);
    let access = Arc::new(AccessStore::in_memory(AccessMode::Owner, Some("setup-code-123456".into())));
    let state = AppState::new_with_access(Arc::clone(&cfg), Arc::new(Metrics::new()), Arc::new(LogBuffer::new(64)), access);

    // Trigger 4 registrations for same Own mark (limit 3): oldest watch fires.
    let rx1 = state.limits.register_conn("0123456789abcdef", Role::Own, 1);
    let rx2 = state.limits.register_conn("0123456789abcdef", Role::Own, 2);
    let rx3 = state.limits.register_conn("0123456789abcdef", Role::Own, 3);
    let rx4 = state.limits.register_conn("0123456789abcdef", Role::Own, 4);
    assert!(*rx1.borrow());
    assert!(!*rx2.borrow() && !*rx3.borrow() && !*rx4.borrow());

    let app = build_http_router(Arc::clone(&state));
    let req = Request::builder()
        .uri("/admin/api/usage")
        .header("x-admin-token", "adm-secret")
        .body(Body::empty())
        .unwrap();
    let resp = app.oneshot(req).await.unwrap();
    assert_eq!(resp.status(), StatusCode::OK);
    let body = axum::body::to_bytes(resp.into_body(), 64 * 1024).await.unwrap();
    let txt = String::from_utf8(body.to_vec()).unwrap();
    assert!(!txt.contains("127.0.0.1"));
    assert!(txt.contains("month") && txt.contains("server_bytes") && txt.contains("server_limit"));
}

#[test]
#[ignore]
fn cost() {
    let (_, _, clock, wall_fn) = fake_clocks(0, 1_767_225_600);
    let limits = Limits::with_clocks(
        LimitConfig { device_mbit: Some(200), max_mbit: 200, ..LimitConfig::default() },
        Role::Own,
        None,
        UsageFile::new(utc_ym(1_767_225_600)),
        clock,
        wall_fn,
    );
    let marks: Vec<_> = (0..256).map(|i| limits.mark_state(&format!("{i:016x}"))).collect();
    let start = Instant::now();
    // 200 Mbit/s ≈ 25 MB/s ≈ 20_834 packets of 1200 B.
    let mut ok = 0u64;
    for p in 0..20_834usize {
        if limits.take_packet(&marks[p & 255], Dir::Up, 1200) == TakeResult::Ok {
            ok += 1;
        }
    }
    let elapsed = start.elapsed();
    eprintln!("cost: 256 allocs, 200 Mbit/s (1s), accepted={ok}, elapsed={elapsed:?}");
    assert!(elapsed < Duration::from_secs(1));
}
