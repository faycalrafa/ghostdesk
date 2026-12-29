use std::net::{IpAddr, SocketAddr};
use std::time::Instant;

use crate::challenge;
use crate::checks::{self, CheckState};
use crate::config::ct_eq_secret;
use crate::identity::{self, Nonces};
use crate::logbuf::now_secs;
use crate::registry::NodeRegistration;
use crate::scores::Class;
use crate::signal_msg::{ClientMsg, OkMsg, Outbox};
use crate::AppState;

/// Per-connection signaling session state.
pub struct Session {
    pub conn_id: u64,
    pub proved: Option<String>,
    pub token_ok: bool,
    pub nodes: Option<String>,
    pub tx: Outbox,
    pub peer_ip: Option<IpAddr>,
    peer_id: Option<String>,
    nonces: Nonces,
    last_nonce: Option<String>,
    checks: CheckState,
}

impl Session {
    pub fn new(conn_id: u64, tx: Outbox, peer_ip: Option<IpAddr>) -> Self {
        Self {
            conn_id,
            proved: None,
            token_ok: false,
            nodes: None,
            tx,
            peer_ip,
            peer_id: None,
            nonces: Nonces::new(),
            last_nonce: None,
            checks: CheckState::default(),
        }
    }

    pub async fn handle(&mut self, msg: ClientMsg, state: &AppState) {
        match msg {
            ClientMsg::Hello { v } => self.on_hello(v, state),
            ClientMsg::Prove { device, key, sig } => self.on_prove(&device, &key, &sig, state),
            ClientMsg::Directory { region, lat, lon } => {
                self.on_directory(lat, lon, region.as_deref(), state);
            }
            ClientMsg::Register {
                node_id, endpoint, region, lat, lon, capabilities,
                active_allocations, latency_hint_ms, auth_token, turn_secret,
            } => self.on_register(
                NodeRegistration {
                    node_id, endpoint,
                    region: region.unwrap_or_else(|| "default".to_string()),
                    lat, lon, capabilities, active_allocations, latency_hint_ms, turn_secret,
                },
                auth_token.as_deref(),
                state,
            ),
            ClientMsg::Heartbeat { node_id, active_allocations, latency_hint_ms, auth_token } => {
                self.on_heartbeat(&node_id, active_allocations, latency_hint_ms, auth_token.as_deref(), state);
            }
            ClientMsg::Unregister { node_id, auth_token } => {
                self.on_unregister(&node_id, auth_token.as_deref(), state);
            }
            ClientMsg::Discover { lat, lon, region, capability, limit } => {
                let res = state.registry.match_candidates_cap(lat, lon, region.as_deref(), capability.as_deref(), limit);
                self.tx.send_json(&serde_json::json!({ "type": "candidates", "endpoints": res.endpoints, "nodes": res.nodes }));
            }
            ClientMsg::Join { peer_id } => self.on_join(peer_id, state).await,
            ClientMsg::Signal { to, payload } => self.on_signal(to, payload, state).await,
            ClientMsg::ChallengeOk { id, seen, sha } => {
                let _ = challenge::on_challenge_ok(&state.challenges, self.conn_id, &id, seen, sha);
            }
            ClientMsg::Selftest { id, endpoints } => {
                checks::selftest(&mut self.checks, &id, &endpoints, state.config.allow_private_nodes, self.tx.raw_tx()).await;
            }
            ClientMsg::Speed { id } => checks::speed_start(&mut self.checks, &id, self.tx.raw_tx()),
            ClientMsg::SpeedPart { id, data } => checks::speed_part(&mut self.checks, &id, &data, self.tx.raw_tx()),
            ClientMsg::Turn { node_id } => self.on_turn(&node_id, state),
            ClientMsg::Probe { node_id, n } => self.on_probe(&node_id, n, state),
            ClientMsg::ProbeOk { n, from } => {
                if let Some(nid) = self.nodes.as_deref() { state.distance.answer(nid, from, n); }
            }
            ClientMsg::JobPut { job, to, till, size, nodes } => {
                let Some(giver) = self.proved.as_deref() else { self.tx.send_err("not proved"); return; };
                state.jobs.on_job_put(self.conn_id, giver, &self.tx, job, to, till, size, nodes, &state.registry);
            }
            ClientMsg::JobPart { job, n, data } => {
                if self.proved.is_none() { self.tx.send_err("not proved"); return; }
                state.jobs.on_job_part(self.conn_id, &self.tx, &job, n, &data);
            }
            ClientMsg::JobEnd { job } => {
                if self.proved.is_none() { self.tx.send_err("not proved"); return; }
                state.jobs.on_job_end(self.conn_id, &self.tx, &job);
            }
            ClientMsg::JobGet { job } => {
                let Some(dev) = self.proved.as_deref() else { self.tx.send_err("not proved"); return; };
                state.jobs.on_job_get(dev, &self.tx, &job, &state.registry);
            }
            ClientMsg::JobDone { done } => {
                if self.proved.is_none() { self.tx.send_err("not proved"); return; }
                state.jobs.on_job_done(&self.tx, done);
            }
            ClientMsg::Stored { job } => {
                if let Some(nid) = self.nodes.as_deref() { state.jobs.on_stored(nid, &job); }
            }
            ClientMsg::StoreNo { job, why } => {
                if let Some(nid) = self.nodes.as_deref() { state.jobs.on_store_no(nid, &job, &why); }
            }
            ClientMsg::Holding { jobs } => {
                let Some(nid) = self.nodes.as_deref() else { self.tx.send_err("node not registered"); return; };
                state.jobs.on_holding(nid, &self.tx, jobs);
            }
            ClientMsg::Fetched { job: _, req, n, data, last, gone } => {
                if let Some(nid) = self.nodes.as_deref() {
                    state.jobs.on_fetched(nid, req, n, data, last, gone, &state.registry).await;
                }
            }
            ClientMsg::Ping => self.send_ok("pong", None, None, None),
        }
    }

    pub async fn close(&mut self, state: &AppState) {
        if let Some(id) = self.peer_id.take() {
            state.peers.write().await.remove(&id);
        }
        let nid = self.nodes.take();
        state.jobs.on_conn_close(self.conn_id, self.proved.as_deref(), nid.as_deref(), &state.registry);
        if let Some(id) = nid {
            state.challenges.unregister_conn(self.conn_id, &id);
            if state.registry.remove(&id, self.conn_id) {
                state.logs.info("signal", format!("node disconnected: {id}"));
            }
        }
    }

    fn send_ok(&self, kind: &str, node_id: Option<&str>, peer_id: Option<&str>, state: Option<&str>) {
        self.tx.send_json(&OkMsg { kind, node_id, peer_id, state });
    }

    fn on_hello(&mut self, v: u32, state: &AppState) {
        if v != 1 {
            self.tx.send_err("unsupported version");
            return;
        }
        let nonce = self.nonces.issue(Instant::now());
        self.last_nonce = Some(nonce.clone());
        self.tx.send_json(&serde_json::json!({ "type": "nonce", "master": state.config.master_id, "nonce": nonce }));
    }

    fn on_prove(&mut self, device: &str, key: &str, sig: &str, state: &AppState) {
        let Some(nonce) = self.last_nonce.take() else {
            state.metrics.inc_auth_failure();
            self.tx.send_err("not proved");
            return;
        };
        if !self.nonces.take(&nonce, Instant::now())
            || !identity::verify_proof(&state.config.master_id, &nonce, device, key, sig)
        {
            state.metrics.inc_auth_failure();
            self.tx.send_err("not proved");
            return;
        }
        self.proved = Some(device.to_string());
        self.tx.send_json(&serde_json::json!({
            "type": "welcome",
            "master": state.config.master_id,
            "region": state.config.node_region,
            "open": state.config.open_nodes,
        }));
        state.jobs.on_device_welcome(self.conn_id, device, &self.tx);
    }

    fn on_directory(&self, lat: Option<f64>, lon: Option<f64>, region: Option<&str>, state: &AppState) {
        if self.proved.is_none() {
            self.tx.send_err("not proved");
            return;
        }
        let dir = state.registry.directory(lat, lon, region);
        self.tx.send_json(&serde_json::json!({
            "type": "directory",
            "source": { "id": state.config.master_id, "region": state.config.node_region },
            "masters": state.masters.online(),
            "relays": dir.relays,
            "caches": dir.caches,
            "total": dir.total,
        }));
    }

    fn on_register(&mut self, mut reg: NodeRegistration, auth_token: Option<&str>, state: &AppState) {
        let id = reg.node_id.trim().to_string();
        let is_hex32 = identity::is_hex32(&id);
        let token_configured = state.config.signal_auth_token.is_some();

        if check_exact_token(state, auth_token) {
            self.token_ok = true;
            if is_hex32 && self.proved.as_deref() != Some(id.as_str()) {
                self.tx.send_err("not proved");
                return;
            }
        } else if let Some(dev) = self.proved.as_deref() {
            if token_configured && !state.config.open_nodes {
                state.metrics.inc_auth_failure();
                self.tx.send_err("unauthorized");
                return;
            }
            if id != dev {
                self.tx.send_err("not proved");
                return;
            }
        } else if token_configured {
            state.metrics.inc_auth_failure();
            if auth_token.is_some() {
                state.logs.warn("signal", "node register rejected: bad signal auth token");
                self.tx.send_err("unauthorized");
            } else {
                self.tx.send_err("not proved");
            }
            return;
        } else if is_hex32 {
            self.tx.send_err("not proved");
            return;
        }

        reg.node_id = id.clone();
        let ip: Option<IpAddr> = reg.endpoint.trim().parse::<SocketAddr>().ok().map(|a| a.ip()).or(self.peer_ip);
        let now = now_secs();
        let req_relay = reg.capabilities.iter().any(|c| c.eq_ignore_ascii_case("stun") || c.eq_ignore_ascii_case("turn"));
        let req_cache = reg.capabilities.iter().any(|c| c.eq_ignore_ascii_case("cache_node"));
        let mut kept_relay = req_relay;
        let mut kept_cache = req_cache;
        let mut blocked_class = "";
        let mut max_wait: u64 = 0;

        if req_relay {
            if let Err(wait) = state.challenges.may_register(&id, ip, Class::Relay, now) {
                kept_relay = false;
                blocked_class = Class::Relay.as_str();
                max_wait = max_wait.max(wait);
                reg.capabilities.retain(|c| !c.eq_ignore_ascii_case("stun") && !c.eq_ignore_ascii_case("turn"));
            }
        }
        if req_cache {
            if let Err(wait) = state.challenges.may_register(&id, ip, Class::Cache, now) {
                kept_cache = false;
                blocked_class = Class::Cache.as_str();
                max_wait = max_wait.max(wait);
                reg.capabilities.retain(|c| !c.eq_ignore_ascii_case("cache_node"));
            }
        }
        if (req_relay || req_cache) && !kept_relay && !kept_cache {
            self.tx.send_json(&serde_json::json!({
                "type": "evicted",
                "class": blocked_class,
                "reason": "evicted",
                "retry_after": max_wait,
            }));
            return;
        }

        match state.registry.upsert(reg, self.conn_id, None) {
            Ok(()) => {
                self.nodes = Some(id.clone());
                state.challenges.register_conn(self.conn_id, &id, self.tx.raw_tx().clone(), self.peer_ip);
                state.jobs.register_node(&id, self.conn_id, self.tx.clone());
                state.logs.info("signal", format!("node registered: {id}"));
                self.send_ok("registered", Some(&id), None, Some("pending"));
            }
            Err("in use") => self.tx.send_err("node_id in use"),
            Err("private address") => self.tx.send_err("private address"),
            Err(_) => self.tx.send_err("invalid node_id or endpoint (expected ip:port)"),
        }
    }

    fn on_turn(&mut self, node_id: &str, state: &AppState) {
        let Some(dev) = self.proved.as_deref() else {
            self.tx.send_err("not proved");
            return;
        };
        checks::mint_turn(&mut self.checks, &state.registry, dev, node_id, self.tx.raw_tx());
    }

    fn on_probe(&mut self, node_id: &str, n: u32, state: &AppState) {
        if self.proved.is_none() {
            self.tx.send_err("not proved");
            return;
        }
        if !checks::may_probe(&mut self.checks) {
            self.tx.send_err("rate limited");
            return;
        }
        let node = state.registry.is_listed_cache(node_id).then(|| state.jobs.node_outbox(node_id)).flatten();
        if !node.is_some_and(|ntx| state.distance.ask(&self.tx, &ntx, node_id, n)) {
            self.tx.send_err("node not found");
        }
    }

    fn check_node_caller(&mut self, node_id: &str, auth_token: Option<&str>, state: &AppState) -> bool {
        if check_exact_token(state, auth_token) {
            self.token_ok = true;
            return true;
        }
        if self.proved.is_some() || self.token_ok {
            return true;
        }
        if state.config.signal_auth_token.is_some() {
            state.metrics.inc_auth_failure();
            self.tx.send_err(if auth_token.is_some() { "unauthorized" } else { "not proved" });
            return false;
        }
        if identity::is_hex32(node_id.trim()) {
            self.tx.send_err("not proved");
            return false;
        }
        true
    }

    fn on_heartbeat(&mut self, node_id: &str, active_allocations: Option<u64>, latency_hint_ms: Option<u32>, auth_token: Option<&str>, state: &AppState) {
        if !self.check_node_caller(node_id, auth_token, state) {
            return;
        }
        let id = node_id.trim();
        if state.registry.heartbeat(id, self.conn_id, active_allocations, latency_hint_ms) {
            self.send_ok("heartbeat_ack", Some(id), None, None);
        } else {
            self.tx.send_err("node not registered");
        }
    }

    fn on_unregister(&mut self, node_id: &str, auth_token: Option<&str>, state: &AppState) {
        if !self.check_node_caller(node_id, auth_token, state) {
            return;
        }
        let id = node_id.trim();
        if state.registry.remove(id, self.conn_id) {
            state.challenges.unregister_conn(self.conn_id, id);
            state.jobs.on_node_gone(id, self.conn_id, &state.registry);
            if self.nodes.as_deref() == Some(id) {
                self.nodes = None;
            }
            state.logs.info("signal", format!("node unregistered: {id}"));
        } else {
            self.tx.send_err("node not registered");
        }
    }

    async fn on_join(&mut self, peer_id: String, state: &AppState) {
        let id = peer_id.trim().to_string();
        if id.is_empty() || id.len() > 64 {
            self.tx.send_err("invalid peer_id");
            return;
        }
        if let Some(prev) = self.peer_id.replace(id.clone()) {
            state.peers.write().await.remove(&prev);
        }
        state.peers.write().await.insert(id.clone(), self.tx.clone());
        self.send_ok("joined", None, Some(&id), None);
    }

    async fn on_signal(&self, to: String, payload: serde_json::Value, state: &AppState) {
        // Blind control-plane forwarding: never inspect signaling payload contents.
        let from = self.peer_id.as_deref().unwrap_or("anonymous");
        let target_tx = state.peers.read().await.get(&to).cloned();
        if let Some(peer_tx) = target_tx {
            peer_tx.send_json(&serde_json::json!({ "type": "signal", "from": from, "payload": payload }));
        } else {
            self.tx.send_err("peer not found");
        }
    }
}

fn check_exact_token(state: &AppState, provided: Option<&str>) -> bool {
    state
        .config
        .signal_auth_token
        .as_deref()
        .is_some_and(|expected| provided.is_some_and(|p| ct_eq_secret(p, expected)))
}
