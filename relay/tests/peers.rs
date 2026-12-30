use std::net::{IpAddr, SocketAddr};
use std::process::Command;
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::time::Duration;

use tokio::net::UdpSocket;
use tokio::sync::watch;

use lightsout_relay::config::{Config, Mode};
use lightsout_relay::logbuf::{now_secs, LogBuffer};
use lightsout_relay::metrics::Metrics;
use lightsout_relay::peer_rules::{PeerRules, Verdict};
use lightsout_relay::stun_wire::{
    compute_long_term_key, compute_turn_rest_password, encode_channel_data, parse_channel_data,
    StunBuilder, StunMessage, ATTR_CHANNEL_NUMBER, ATTR_DATA, ATTR_ERROR_CODE, ATTR_LIFETIME,
    ATTR_NONCE, ATTR_REALM, ATTR_REQUESTED_TRANSPORT, ATTR_USERNAME, ATTR_XOR_PEER_ADDRESS,
    ATTR_XOR_RELAYED_ADDRESS, MSG_ALLOCATE_REQUEST, MSG_ALLOCATE_RESPONSE, MSG_CHANNEL_BIND_ERROR,
    MSG_CHANNEL_BIND_REQUEST, MSG_CHANNEL_BIND_RESPONSE, MSG_CREATE_PERMISSION_ERROR,
    MSG_CREATE_PERMISSION_REQUEST, MSG_CREATE_PERMISSION_RESPONSE, MSG_DATA_INDICATION,
    MSG_REFRESH_ERROR, MSG_REFRESH_REQUEST, MSG_REFRESH_RESPONSE, MSG_SEND_INDICATION,
    TRANSPORT_UDP,
};
use lightsout_relay::turn::run_turn_server;

fn err_code(msg: &StunMessage) -> Option<u16> {
    let a = msg.attr(ATTR_ERROR_CODE)?;
    (a.value.len() >= 4).then(|| u16::from(a.value[2]) * 100 + u16::from(a.value[3]))
}

fn has_ipv4_or_hex32(s: &str) -> bool {
    let mut run = 0usize;
    for &b in s.as_bytes() {
        run = if b.is_ascii_hexdigit() { run + 1 } else { 0 };
        if run >= 32 { return true; }
    }
    let chars: Vec<char> = s.chars().collect();
    for i in 0..chars.len() {
        if !chars[i].is_ascii_digit() { continue; }
        let tok: String = chars[i..].iter().take_while(|c| c.is_ascii_digit() || **c == '.').collect();
        let parts: Vec<&str> = tok.split('.').collect();
        if parts.len() == 4 && parts.iter().all(|p| !p.is_empty() && p.parse::<u8>().is_ok()) {
            return true;
        }
    }
    false
}

fn turn_key(user: &str, realm: &str) -> [u8; 16] {
    compute_long_term_key(user, realm, &compute_turn_rest_password("test-turn-secret", user))
}

async fn recv_stun(sock: &UdpSocket) -> StunMessage {
    let mut buf = vec![0u8; 2048];
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), sock.recv_from(&mut buf)).await.unwrap().unwrap();
    StunMessage::parse(&buf[..n]).unwrap()
}

async fn allocate_client(srv: SocketAddr, user: &str) -> (UdpSocket, String, String, [u8; 16], SocketAddr) {
    let sock = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let req0 = StunBuilder::new(MSG_ALLOCATE_REQUEST, [1u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24).build(None, false);
    sock.send_to(&req0, srv).await.unwrap();
    let chal = recv_stun(&sock).await;
    assert_eq!(err_code(&chal), Some(401));
    let (realm, nonce) = (chal.attr_str(ATTR_REALM).unwrap().to_string(), chal.attr_str(ATTR_NONCE).unwrap().to_string());
    let key = turn_key(user, &realm);
    let req = StunBuilder::new(MSG_ALLOCATE_REQUEST, [2u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, user).attr_str(ATTR_REALM, &realm).attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    sock.send_to(&req, srv).await.unwrap();
    let ok = recv_stun(&sock).await;
    assert_eq!(ok.msg_type, MSG_ALLOCATE_RESPONSE, "got error {:?}", err_code(&ok));
    (sock, realm, nonce, key, ok.attr_xor_addr(ATTR_XOR_RELAYED_ADDRESS).unwrap())
}

fn perm_pkt(peer: &str, user: &str, realm: &str, nonce: &str, key: &[u8; 16]) -> Vec<u8> {
    StunBuilder::new(MSG_CREATE_PERMISSION_REQUEST, [3u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer.parse().unwrap())
        .attr_str(ATTR_USERNAME, user).attr_str(ATTR_REALM, realm).attr_str(ATTR_NONCE, nonce)
        .build(Some(key), false)
}

fn bind_pkt(ch: u32, peer: &str, user: &str, realm: &str, nonce: &str, key: &[u8; 16]) -> Vec<u8> {
    StunBuilder::new(MSG_CHANNEL_BIND_REQUEST, [5u8; 12])
        .attr_u32(ATTR_CHANNEL_NUMBER, ch << 16)
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer.parse().unwrap())
        .attr_str(ATTR_USERNAME, user).attr_str(ATTR_REALM, realm).attr_str(ATTR_NONCE, nonce)
        .build(Some(key), false)
}

#[test]
fn peer_rules_prefix_table_and_ports() {
    let self_ip: IpAddr = "1.2.3.4".parse().unwrap();
    let rules = PeerRules::new(Some(self_ip), false);
    for s in [
        "0.0.0.0:5000", "0.1.2.3:5000", "10.0.0.5:5000", "100.64.0.9:5000", "100.127.255.254:5000",
        "127.0.0.1:5000", "169.254.169.254:5000", "172.16.0.1:5000", "172.17.0.1:5000", "172.31.255.254:5000",
        "192.0.0.1:5000", "192.0.2.1:5000", "192.88.99.1:5000", "192.168.1.1:5000", "198.18.0.1:5000",
        "198.51.100.1:5000", "203.0.113.1:5000", "224.0.0.1:5000", "240.0.0.1:5000", "255.255.255.255:5000",
        "[::]:5000", "[::1]:5000", "[::1.1.1.1]:5000", "[100::1]:5000", "[2001:2::1]:5000", "[2001:db8::1]:5000",
        "[64:ff9b:1::1]:5000", "[fc00::1]:5000", "[fd12:3456::1]:5000", "[fe80::1]:5000", "[fec0::1]:5000",
        "[ff02::1]:5000", "[::ffff:10.0.0.1]:5000", "[::ffff:127.0.0.1]:5000", "[::ffff:169.254.169.254]:5000",
        "[::ffff:100.64.0.9]:5000", "[64:ff9b::10.0.0.1]:5000", "[64:ff9b::192.168.1.1]:5000",
        "[2002:0a00:0001::1]:5000", "[2002:c0a8:0101::1]:5000", "[2002:7f00:0001::1]:5000",
        "1.1.1.1:0", "1.1.1.1:22", "1.1.1.1:53", "1.1.1.1:1023", "1.2.3.4:22", "[::ffff:1.2.3.4]:22",
    ] {
        assert_eq!(rules.allows(s.parse().unwrap()), Verdict::No, "expected No for {s}");
    }
    for s in [
        "1.1.1.1:1024", "8.8.8.8:3478", "100.63.255.254:5000", "100.128.0.1:5000",
        "172.15.255.254:5000", "172.32.0.1:5000", "[2606:4700:4700::1111]:5000",
        "[::ffff:1.1.1.1]:5000", "[64:ff9b::1.1.1.1]:5000", "[2002:0101:0101::1]:5000",
    ] {
        assert_eq!(rules.allows(s.parse().unwrap()), Verdict::Out, "expected Out for {s}");
    }
    assert_eq!(rules.allows("1.2.3.4:40000".parse().unwrap()), Verdict::Inside(40000));
    let open = PeerRules::new(Some(self_ip), true);
    assert_eq!(open.allows("10.0.0.5:53".parse().unwrap()), Verdict::Out);
    assert_eq!(open.allows("127.0.0.1:22".parse().unwrap()), Verdict::Out);
    assert_eq!(open.allows("1.2.3.4:40000".parse().unwrap()), Verdict::Inside(40000));
}

#[tokio::test]
async fn private_peers_are_refused() {
    let sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let srv_addr = sock.local_addr().unwrap();
    let mut cfg = Config::test_default(Mode::All);
    cfg.allow_private_peers = false;
    cfg.node_public_ip = Some("1.2.3.4".parse().unwrap());
    let (metrics, logs) = (Arc::new(Metrics::new()), Arc::new(LogBuffer::silent(64)));
    let (tx, rx) = watch::channel(false);
    let srv = tokio::spawn(run_turn_server(sock, Arc::new(cfg), Arc::clone(&metrics), Arc::clone(&logs), rx));

    let user = format!("{}:0123456789abcdef", now_secs() + 300);
    let (client, realm, nonce, key, _) = allocate_client(srv_addr, &user).await;
    for peer in [
        "10.0.0.5:5000", "172.17.0.1:5000", "192.168.1.1:5000", "100.64.0.9:5000",
        "169.254.169.254:80", "127.0.0.1:5000", "198.18.0.1:5000", "203.0.113.1:5000",
        "[::ffff:10.0.0.1]:5000", "[64:ff9b::10.0.0.1]:5000", "[2002:c0a8:0101::1]:5000", "[fd00::1]:5000",
    ] {
        client.send_to(&perm_pkt(peer, &user, &realm, &nonce, &key), srv_addr).await.unwrap();
        let resp = recv_stun(&client).await;
        assert_eq!((resp.msg_type, err_code(&resp)), (MSG_CREATE_PERMISSION_ERROR, Some(403)), "peer {peer}");
    }
    // Public IP perm succeeds (address alone), port 53 refused at ChannelBind & dropped at Send.
    client.send_to(&perm_pkt("1.1.1.1:0", &user, &realm, &nonce, &key), srv_addr).await.unwrap();
    assert_eq!(recv_stun(&client).await.msg_type, MSG_CREATE_PERMISSION_RESPONSE);
    client.send_to(&bind_pkt(0x4000, "1.1.1.1:53", &user, &realm, &nonce, &key), srv_addr).await.unwrap();
    let b = recv_stun(&client).await;
    assert_eq!((b.msg_type, err_code(&b)), (MSG_CHANNEL_BIND_ERROR, Some(403)));
    // Server IP perm succeeds, but port 22 is refused at ChannelBind & dropped at Send.
    client.send_to(&perm_pkt("1.2.3.4:0", &user, &realm, &nonce, &key), srv_addr).await.unwrap();
    assert_eq!(recv_stun(&client).await.msg_type, MSG_CREATE_PERMISSION_RESPONSE);
    client.send_to(&bind_pkt(0x4001, "1.2.3.4:22", &user, &realm, &nonce, &key), srv_addr).await.unwrap();
    assert_eq!(err_code(&recv_stun(&client).await), Some(403));

    let before = metrics.turn_refused.load(Ordering::Relaxed);
    for target in ["1.2.3.4:22", "1.1.1.1:53"] {
        let pkt = StunBuilder::new(MSG_SEND_INDICATION, [8u8; 12])
            .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, target.parse().unwrap())
            .attr_bytes(ATTR_DATA, b"nope").build(None, false);
        client.send_to(&pkt, srv_addr).await.unwrap();
    }
    tokio::time::sleep(Duration::from_millis(50)).await;
    assert!(metrics.turn_refused.load(Ordering::Relaxed) >= before + 2);
    for entry in logs.list(None, 64) {
        assert!(!has_ipv4_or_hex32(&entry.msg), "leaked in log: {}", entry.msg);
    }
    let _ = tx.send(true);
    let _ = srv.await;
}

#[tokio::test]
async fn two_allocations_talk_inside_and_require_permission() {
    let sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let srv_addr = sock.local_addr().unwrap();
    let mut cfg = Config::test_default(Mode::All);
    cfg.allow_private_peers = false;
    cfg.node_public_ip = Some("1.2.3.4".parse().unwrap());
    let (tx, rx) = watch::channel(false);
    let srv = tokio::spawn(run_turn_server(sock, Arc::new(cfg), Arc::new(Metrics::new()), Arc::new(LogBuffer::silent(64)), rx));

    let (ua, ub) = (format!("{}:aaaaaaaaaaaaaaaa", now_secs() + 300), format!("{}:bbbbbbbbbbbbbbbb", now_secs() + 300));
    let (a, ra, na, ka, relayed_a) = allocate_client(srv_addr, &ua).await;
    let (b, rb, nb, kb, relayed_b) = allocate_client(srv_addr, &ub).await;
    a.send_to(&perm_pkt(&relayed_b.to_string(), &ua, &ra, &na, &ka), srv_addr).await.unwrap();
    assert_eq!(recv_stun(&a).await.msg_type, MSG_CREATE_PERMISSION_RESPONSE);

    let send_ab = StunBuilder::new(MSG_SEND_INDICATION, [11u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, relayed_b).attr_bytes(ATTR_DATA, b"blocked").build(None, false);
    a.send_to(&send_ab, srv_addr).await.unwrap();
    let mut tmp = vec![0u8; 2048];
    assert!(tokio::time::timeout(Duration::from_millis(80), b.recv_from(&mut tmp)).await.is_err());

    b.send_to(&bind_pkt(0x4000, &relayed_a.to_string(), &ub, &rb, &nb, &kb), srv_addr).await.unwrap();
    assert_eq!(recv_stun(&b).await.msg_type, MSG_CHANNEL_BIND_RESPONSE);
    let send_ab2 = StunBuilder::new(MSG_SEND_INDICATION, [13u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, relayed_b).attr_bytes(ATTR_DATA, b"inside-hello").build(None, false);
    a.send_to(&send_ab2, srv_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), b.recv_from(&mut tmp)).await.unwrap().unwrap();
    assert_eq!(parse_channel_data(&tmp[..n]), Some((0x4000, b"inside-hello".as_slice())));

    b.send_to(&encode_channel_data(0x4000, b"inside-reply"), srv_addr).await.unwrap();
    let ind = recv_stun(&a).await;
    assert_eq!(ind.msg_type, MSG_DATA_INDICATION);
    assert_eq!(ind.attr_xor_addr(ATTR_XOR_PEER_ADDRESS), Some(relayed_b));
    assert_eq!(ind.attr(ATTR_DATA).unwrap().value, b"inside-reply");
    let _ = tx.send(true);
    let _ = srv.await;
}

#[tokio::test]
async fn wrong_credential_gets_441_and_renewed_mark_works() {
    let sock = Arc::new(UdpSocket::bind("127.0.0.1:0").await.unwrap());
    let srv_addr = sock.local_addr().unwrap();
    let (tx, rx) = watch::channel(false);
    let srv = tokio::spawn(run_turn_server(sock, Arc::new(Config::test_default(Mode::All)), Arc::new(Metrics::new()), Arc::new(LogBuffer::silent(64)), rx));

    let u1 = format!("{}:0123456789abcdef", now_secs() + 300);
    let (client, realm, nonce, k1, _) = allocate_client(srv_addr, &u1).await;
    let other = format!("{}:fedcba9876543210", now_secs() + 300);
    let k_other = turn_key(&other, &realm);
    let bad_ref = StunBuilder::new(MSG_REFRESH_REQUEST, [20u8; 12])
        .attr_u32(ATTR_LIFETIME, 0).attr_str(ATTR_USERNAME, &other)
        .attr_str(ATTR_REALM, &realm).attr_str(ATTR_NONCE, &nonce).build(Some(&k_other), false);
    client.send_to(&bad_ref, srv_addr).await.unwrap();
    let r = recv_stun(&client).await;
    assert_eq!((r.msg_type, err_code(&r)), (MSG_REFRESH_ERROR, Some(441)));
    client.send_to(&perm_pkt("1.1.1.1:0", &other, &realm, &nonce, &k_other), srv_addr).await.unwrap();
    assert_eq!(err_code(&recv_stun(&client).await), Some(441));
    client.send_to(&bind_pkt(0x4000, "1.1.1.1:5000", &other, &realm, &nonce, &k_other), srv_addr).await.unwrap();
    assert_eq!(err_code(&recv_stun(&client).await), Some(441));

    let u_new = format!("{}:0123456789abcdef", now_secs() + 900);
    let k_new = turn_key(&u_new, &realm);
    assert_ne!(k1, k_new);
    let ok_ref = StunBuilder::new(MSG_REFRESH_REQUEST, [23u8; 12])
        .attr_u32(ATTR_LIFETIME, 300).attr_str(ATTR_USERNAME, &u_new)
        .attr_str(ATTR_REALM, &realm).attr_str(ATTR_NONCE, &nonce).build(Some(&k_new), false);
    client.send_to(&ok_ref, srv_addr).await.unwrap();
    assert_eq!(recv_stun(&client).await.msg_type, MSG_REFRESH_RESPONSE);
    let end_ref = StunBuilder::new(MSG_REFRESH_REQUEST, [24u8; 12])
        .attr_u32(ATTR_LIFETIME, 0).attr_str(ATTR_USERNAME, &u_new)
        .attr_str(ATTR_REALM, &realm).attr_str(ATTR_NONCE, &nonce).build(Some(&k_new), false);
    client.send_to(&end_ref, srv_addr).await.unwrap();
    assert_eq!(recv_stun(&client).await.msg_type, MSG_REFRESH_RESPONSE);
    let _ = tx.send(true);
    let _ = srv.await;
}

#[test]
fn allow_private_peers_with_public_ip_exits_2() {
    let out = Command::new(env!("CARGO_BIN_EXE_lightsout-relay"))
        .env("MODE", "all").env("ALLOW_PRIVATE_PEERS", "1").env("NODE_PUBLIC_IP", "1.2.3.4")
        .output().unwrap();
    assert_eq!(out.status.code(), Some(2));
    assert!(String::from_utf8_lossy(&out.stderr).contains("ALLOW_PRIVATE_PEERS is for isolated tests only"));
}
