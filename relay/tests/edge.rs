use std::io::{BufRead, BufReader, Write};
use std::net::SocketAddr;
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

use serde_json::Value;
use tokio::net::UdpSocket;

use lightsout_relay::logbuf::now_secs;
use lightsout_relay::ports::PortRange;
use lightsout_relay::stun_wire::{
    compute_long_term_key, compute_turn_rest_password, StunBuilder, StunMessage, ATTR_DATA,
    ATTR_ERROR_CODE, ATTR_NONCE, ATTR_REALM, ATTR_REQUESTED_TRANSPORT, ATTR_USERNAME,
    ATTR_XOR_MAPPED_ADDRESS, ATTR_XOR_PEER_ADDRESS, ATTR_XOR_RELAYED_ADDRESS, MSG_ALLOCATE_ERROR,
    MSG_ALLOCATE_REQUEST, MSG_ALLOCATE_RESPONSE, MSG_BINDING_REQUEST, MSG_BINDING_RESPONSE,
    MSG_CREATE_PERMISSION_REQUEST, MSG_CREATE_PERMISSION_RESPONSE, MSG_DATA_INDICATION,
    MSG_SEND_INDICATION, TRANSPORT_UDP,
};

const BIN: &str = env!("CARGO_BIN_EXE_lightsout-relay");

fn read_json_line(reader: &mut BufReader<std::process::ChildStdout>) -> Value {
    let mut line = String::new();
    let n = reader.read_line(&mut line).expect("read stdout line");
    assert!(n > 0, "unexpected EOF from edge stdout");
    serde_json::from_str(line.trim()).unwrap_or_else(|e| panic!("bad json '{line}': {e}"))
}

fn read_until_type(
    reader: &mut BufReader<std::process::ChildStdout>,
    want: &str,
    max_lines: usize,
) -> Value {
    for _ in 0..max_lines {
        let v = read_json_line(reader);
        if v.get("t").and_then(Value::as_str) == Some(want) {
            return v;
        }
    }
    panic!("did not receive '{want}' within {max_lines} lines");
}

fn err_code(msg: &StunMessage) -> u16 {
    let v = &msg.attr(ATTR_ERROR_CODE).expect("error code").value;
    (v[2] as u16) * 100 + (v[3] as u16)
}

#[test]
fn edge_bad_start_exits_two() {
    let mut child = Command::new(BIN)
        .env("MODE", "edge")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .expect("spawn edge");
    {
        let mut stdin = child.stdin.take().unwrap();
        // Loopback without EDGE_TEST=1 must be rejected.
        writeln!(
            stdin,
            r#"{{"t":"start","secret":"0011223344556677","ip":"127.0.0.1","port":0,"min":49160,"max":49170}}"#
        )
        .unwrap();
        stdin.flush().unwrap();
    }
    let mut reader = BufReader::new(child.stdout.take().unwrap());
    let first = read_json_line(&mut reader);
    assert_eq!(first["t"], "failed");
    assert_eq!(first["why"], "start");
    let status = child.wait().expect("wait edge");
    assert_eq!(status.code(), Some(2));
}

#[test]
fn port_range_binds_within_bounds() {
    let range = PortRange::new(49300, 49305).expect("valid range");
    let s1 = range.bind().expect("bind 1");
    let p1 = s1.local_addr().unwrap().port();
    assert!((49300..=49305).contains(&p1));
    let s2 = range.bind().expect("bind 2");
    let p2 = s2.local_addr().unwrap().port();
    assert!((49300..=49305).contains(&p2));
    assert_ne!(p1, p2);
    assert!(PortRange::new(1023, 2000).is_none());
    assert!(PortRange::new(5000, 4000).is_none());
}

#[tokio::test]
async fn edge_full_protocol_and_clean_exit() {
    let range_min: u16 = 49400;
    let range_max: u16 = 49420;
    let secret = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    let mut child = Command::new(BIN)
        .env("MODE", "edge")
        .env("EDGE_TEST", "1")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .expect("spawn edge");

    let mut stdin = child.stdin.take().unwrap();
    let mut stdout = BufReader::new(child.stdout.take().unwrap());

    writeln!(
        stdin,
        r#"{{"t":"start","secret":"{secret}","ip":"127.0.0.1","port":0,"min":{range_min},"max":{range_max}}}"#
    )
    .unwrap();
    stdin.flush().unwrap();

    // 1. ready
    let ready = read_json_line(&mut stdout);
    assert_eq!(ready["t"], "ready");
    let main_port = ready["port"].as_u64().expect("ready port") as u16;
    assert!(main_port > 0);
    let server_addr: SocketAddr = format!("127.0.0.1:{main_port}").parse().unwrap();

    // 2. expect -> STUN Binding Request -> seen
    let txn_hex = "0102030405060708090a0b0c";
    let txn_bytes: [u8; 12] = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12];
    writeln!(stdin, r#"{{"t":"expect","txn":"{txn_hex}"}}"#).unwrap();
    stdin.flush().unwrap();
    // Give the child's stdin reader a moment to register the expected txn before UDP arrives.
    tokio::time::sleep(Duration::from_millis(100)).await;

    let client = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let mut buf = vec![0u8; 2048];
    let bind_req = StunBuilder::new(MSG_BINDING_REQUEST, txn_bytes).build(None, true);
    client.send_to(&bind_req, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let bind_resp = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(bind_resp.msg_type, MSG_BINDING_RESPONSE);
    assert_eq!(bind_resp.txn_id, txn_bytes);

    let seen = read_until_type(&mut stdout, "seen", 10);
    assert_eq!(seen["txn"], txn_hex);

    // 3. open -> two ports in range that both answer STUN Binding Requests
    writeln!(stdin, r#"{{"t":"open","n":2}}"#).unwrap();
    stdin.flush().unwrap();
    let opened = read_until_type(&mut stdout, "opened", 10);
    let ports = opened["ports"].as_array().expect("opened ports");
    assert_eq!(ports.len(), 2);
    let p0 = ports[0].as_u64().unwrap() as u16;
    let p1 = ports[1].as_u64().unwrap() as u16;
    assert_ne!(p0, p1);
    for p in [p0, p1] {
        assert!((range_min..=range_max).contains(&p));
        let target: SocketAddr = format!("127.0.0.1:{p}").parse().unwrap();
        let req = StunBuilder::new(MSG_BINDING_REQUEST, [9u8; 12]).build(None, true);
        client.send_to(&req, target).await.unwrap();
        let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
            .await
            .unwrap()
            .unwrap();
        assert_eq!(StunMessage::parse(&buf[..n]).unwrap().msg_type, MSG_BINDING_RESPONSE);
    }

    // 4. Unauthenticated allocate -> 401 challenge
    let alloc0 = StunBuilder::new(MSG_ALLOCATE_REQUEST, [2u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .build(None, false);
    client.send_to(&alloc0, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let chall = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(chall.msg_type, MSG_ALLOCATE_ERROR);
    assert_eq!(err_code(&chall), 401);
    let realm = chall.attr_str(ATTR_REALM).unwrap().to_string();
    let nonce = chall.attr_str(ATTR_NONCE).unwrap().to_string();

    // 5. Wrong secret -> 401
    let user_label = "a1b2c3d4e5f60708";
    let username = format!("{}:{user_label}", now_secs() + 600);
    let wrong_pw = compute_turn_rest_password("wrong-secret", &username);
    let wrong_key = compute_long_term_key(&username, &realm, &wrong_pw);
    let bad_alloc = StunBuilder::new(MSG_ALLOCATE_REQUEST, [3u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, &username)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&wrong_key), false);
    client.send_to(&bad_alloc, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let bad_resp = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(bad_resp.msg_type, MSG_ALLOCATE_ERROR);
    assert_eq!(err_code(&bad_resp), 401);

    // 6. Valid allocate using start.secret -> relayed port within range
    let pw = compute_turn_rest_password(secret, &username);
    let key = compute_long_term_key(&username, &realm, &pw);
    let ok_alloc = StunBuilder::new(MSG_ALLOCATE_REQUEST, [4u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, &username)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client.send_to(&ok_alloc, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let ok_resp = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(ok_resp.msg_type, MSG_ALLOCATE_RESPONSE);
    let relayed = ok_resp.attr_xor_addr(ATTR_XOR_RELAYED_ADDRESS).unwrap();
    assert!((range_min..=range_max).contains(&relayed.port()));
    assert_eq!(ok_resp.attr_xor_addr(ATTR_XOR_MAPPED_ADDRESS), Some(client.local_addr().unwrap()));

    // 7. Relay data both ways so stats show rising bytes & flow user
    let peer = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let peer_addr = peer.local_addr().unwrap();
    let perm = StunBuilder::new(MSG_CREATE_PERMISSION_REQUEST, [5u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer_addr)
        .attr_str(ATTR_USERNAME, &username)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client.send_to(&perm, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    assert_eq!(
        StunMessage::parse(&buf[..n]).unwrap().msg_type,
        MSG_CREATE_PERMISSION_RESPONSE
    );

    let send_ind = StunBuilder::new(MSG_SEND_INDICATION, [6u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, peer_addr)
        .attr_bytes(ATTR_DATA, b"hello-edge")
        .build(None, false);
    client.send_to(&send_ind, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), peer.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    assert_eq!(&buf[..n], b"hello-edge");

    peer.send_to(b"reply-edge!!", relayed).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let data_ind = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(data_ind.msg_type, MSG_DATA_INDICATION);
    assert_eq!(data_ind.attr(ATTR_DATA).unwrap().value, b"reply-edge!!");

    let stats = read_until_type(&mut stdout, "stats", 10);
    assert!(stats["allocations"].as_u64().unwrap() >= 1);
    assert!(stats["in"].as_u64().unwrap() >= 10);
    assert!(stats["out"].as_u64().unwrap() >= 12);
    assert!(stats["month"].as_u64().expect("stats month") >= 22);
    let flow_list = stats["flows"].as_array().expect("flows");
    assert_eq!(flow_list.len(), 1);
    assert_eq!(flow_list[0]["user"], user_label);
    assert!(flow_list[0]["in"].as_u64().unwrap() >= 10);
    assert!(flow_list[0]["out"].as_u64().unwrap() >= 12);

    // 8. Closing stdin stops the process with exit code 0 within 2 s.
    drop(stdin);
    let start = Instant::now();
    loop {
        if let Some(status) = child.try_wait().expect("try_wait") {
            assert_eq!(status.code(), Some(0));
            break;
        }
        assert!(start.elapsed() < Duration::from_secs(2), "edge did not exit within 2 s");
        std::thread::sleep(Duration::from_millis(25));
    }
}

async fn edge_auth_and_alloc(
    client: &UdpSocket,
    server_addr: SocketAddr,
    secret: &str,
    user_label: &str,
) -> (String, String, String, [u8; 16], StunMessage) {
    let mut buf = vec![0u8; 2048];
    let alloc0 = StunBuilder::new(MSG_ALLOCATE_REQUEST, [10u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .build(None, false);
    client.send_to(&alloc0, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let chall = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(err_code(&chall), 401);
    let realm = chall.attr_str(ATTR_REALM).unwrap().to_string();
    let nonce = chall.attr_str(ATTR_NONCE).unwrap().to_string();
    let username = format!("{}:{user_label}", now_secs() + 600);
    let pw = compute_turn_rest_password(secret, &username);
    let key = compute_long_term_key(&username, &realm, &pw);
    let req = StunBuilder::new(MSG_ALLOCATE_REQUEST, [11u8; 12])
        .attr_u32(ATTR_REQUESTED_TRANSPORT, (TRANSPORT_UDP as u32) << 24)
        .attr_str(ATTR_USERNAME, &username)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client.send_to(&req, server_addr).await.unwrap();
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let resp = StunMessage::parse(&buf[..n]).unwrap();
    (username, realm, nonce, key, resp)
}

#[tokio::test]
async fn edge_refuses_private_peer_without_edge_test() {
    let secret = "11223344556677889900aabbccddeeff11223344556677889900aabbccddeeff";
    let mut child = Command::new(BIN)
        .env("MODE", "edge")
        .env_remove("EDGE_TEST")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .expect("spawn edge");
    let mut stdin = child.stdin.take().unwrap();
    let mut stdout = BufReader::new(child.stdout.take().unwrap());
    writeln!(
        stdin,
        r#"{{"t":"start","secret":"{secret}","ip":"1.2.3.4","port":0,"min":49440,"max":49450}}"#
    )
    .unwrap();
    stdin.flush().unwrap();
    let ready = read_json_line(&mut stdout);
    assert_eq!(ready["t"], "ready");
    let server_addr: SocketAddr = format!("127.0.0.1:{}", ready["port"].as_u64().unwrap()).parse().unwrap();

    let client = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let (username, realm, nonce, key, alloc_resp) =
        edge_auth_and_alloc(&client, server_addr, secret, "1122334455667788").await;
    assert_eq!(alloc_resp.msg_type, MSG_ALLOCATE_RESPONSE);

    let priv_peer: SocketAddr = "10.0.0.5:4000".parse().unwrap();
    let perm = StunBuilder::new(MSG_CREATE_PERMISSION_REQUEST, [12u8; 12])
        .attr_xor_addr(ATTR_XOR_PEER_ADDRESS, priv_peer)
        .attr_str(ATTR_USERNAME, &username)
        .attr_str(ATTR_REALM, &realm)
        .attr_str(ATTR_NONCE, &nonce)
        .build(Some(&key), false);
    client.send_to(&perm, server_addr).await.unwrap();
    let mut buf = vec![0u8; 2048];
    let (n, _) = tokio::time::timeout(Duration::from_secs(2), client.recv_from(&mut buf))
        .await
        .unwrap()
        .unwrap();
    let perm_resp = StunMessage::parse(&buf[..n]).unwrap();
    assert_eq!(err_code(&perm_resp), 403);

    drop(stdin);
    assert_eq!(child.wait().unwrap().code(), Some(0));
}

#[tokio::test]
async fn edge_month_limit_refuses_allocate_with_486() {
    let secret = "ffeeddccbbaa99887766554433221100ffeeddccbbaa99887766554433221100";
    let mut child = Command::new(BIN)
        .env("MODE", "edge")
        .env("EDGE_TEST", "1")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .expect("spawn edge");
    let mut stdin = child.stdin.take().unwrap();
    let mut stdout = BufReader::new(child.stdout.take().unwrap());
    writeln!(
        stdin,
        r#"{{"t":"start","secret":"{secret}","ip":"127.0.0.1","port":0,"min":49460,"max":49470,"mbit":50,"month_gb":1,"used":1000000000}}"#
    )
    .unwrap();
    stdin.flush().unwrap();
    let ready = read_json_line(&mut stdout);
    assert_eq!(ready["t"], "ready");
    let server_addr: SocketAddr = format!("127.0.0.1:{}", ready["port"].as_u64().unwrap()).parse().unwrap();

    let client = UdpSocket::bind("127.0.0.1:0").await.unwrap();
    let (_, _, _, _, alloc_resp) =
        edge_auth_and_alloc(&client, server_addr, secret, "9988776655443322").await;
    assert_eq!(alloc_resp.msg_type, MSG_ALLOCATE_ERROR);
    assert_eq!(err_code(&alloc_resp), 486);

    let stats = read_until_type(&mut stdout, "stats", 10);
    assert_eq!(stats["month"].as_u64(), Some(1_000_000_000));

    drop(stdin);
    assert_eq!(child.wait().unwrap().code(), Some(0));
}
