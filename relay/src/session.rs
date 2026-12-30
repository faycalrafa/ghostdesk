use std::net::{IpAddr, SocketAddr};
use std::time::{Duration, Instant};

use tokio::sync::watch;

use crate::access::{AccessMode, Role};
use crate::challenge;
use crate::checks::{self, CheckState};
use crate::config::ct_eq_secret;
use crate::identity::{self, Nonces};
use crate::limits::{mark_from_device, PROVE_TIMEOUT};
use crate::logbuf::now_secs;
use crate::registry::NodeRegistration;
use crate::scores::Class;
use crate::signal_msg::{ClientMsg, OkMsg, Outbox};
use crate::AppState;

/// Per-connection signaling session state.
pub struct Session {
    pub conn_id: u64,
    pub proved: Option<String>,
    pub role: Option<Role>,
    pub pending_device: Option<String>,
    pub closed: bool,
    pub token_ok: bool,
    pub nodes: Option<String>,
    pub tx: Outbox,
    pub peer_ip: Option<IpAddr>,
    nonces: Nonces,
    last_nonce: Option<String>,
    prove_deadline: Option<Instant>,
    enter_deadline: Option<Instant>,
    drop_rx: Option<watch::Receiver<bool>>,
    conn_drop_rx: Option<watch::Receiver<bool>>,
    mark: Option<String>,
    checks: CheckState,
}

impl Session {
    pub fn new(conn_id: u64, tx: Outbox, peer_ip: Option<IpAddr>) -> Self {
        Self {
            conn_id, proved: None, role: None, pending_device: None, closed: false, token_ok: false,
            nodes: None, tx, peer_ip, nonces: Nonces::new(), last_nonce: None,
            prove_deadline: Some(Instant::now() + PROVE_TIMEOUT), enter_deadline: None,
            drop_rx: None, conn_drop_rx: None, mark: None, checks: CheckState::default(),
        }
    }

    pub fn should_close(&self) -> bool { self.closed }
    pub fn prove_deadline(&self) -> Option<Instant> { self.prove_deadline }
    pub fn enter_deadline(&self) -> Option<Instant> { self.enter_deadline }
    pub fn mark(&self) -> Option<&str> { self.mark.as_deref() }
    pub fn drop_rxs_mut(&mut self) -> (Option<&mut watch::Receiver<bool>>, Option<&mut watch::Receiver<bool>>) {
        (self.drop_rx.as_mut(), self.conn_drop_rx.as_mut())
    }

    pub fn on_prove_timeout(&mut self) {
        // A node that registered without a token, where that is allowed, proves itself by its challenges.
        if self.proved.is_none() && !self.token_ok && self.nodes.is_none() && self.pending_device.is_none() && !self.closed {
            self.prove_deadline = None;
            self.closed = true;
        }
    }

    pub fn on_enter_timeout(&mut self) {
        if self.pending_device.take().is_some() && !self.closed {
            self.enter_deadline = None;
            self.deny_and_close();
        }
    }

    fn deny_and_close(&mut self) { self.tx.send_err("not allowed"); self.closed = true; }

    fn is_token_msg(&self, msg: &ClientMsg, state: &AppState) -> bool {
        match msg {
            ClientMsg::Register { auth_token, .. }
            | ClientMsg::Heartbeat { auth_token, .. }
            | ClientMsg::Unregister { auth_token, .. } => {
                self.token_ok || check_exact_token(state, auth_token.as_deref())
            }
            _ => false,
        }
    }

    pub async fn handle(&mut self, msg: ClientMsg, state: &AppState) {
        if self.closed {
            return;
        }
        if self.pending_device.is_some() {
            match msg {
                ClientMsg::Enter { code } => self.on_enter(&code, state),
                _ => self.deny_and_close(),
            }
            return;
        }
        let gated_mode = state.config.access != AccessMode::Public || state.access.is_damaged();
        if gated_mode && self.proved.is_none() && !self.token_ok {
            let allowed = matches!(msg, ClientMsg::Hello { .. } | ClientMsg::Prove { .. })
                || self.is_token_msg(&msg, state);
            if !allowed {
                self.deny_and_close();
                return;
            }
        }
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
            // Let in by its proof before its code arrived: nothing to do.
            ClientMsg::Enter { .. } => if self.proved.is_none() { self.deny_and_close() },
            ClientMsg::PeopleSet { own, friends } => {
                if self.require_manager() { self.reply_unit(state.access.people_set(own, friends)); }
            }
            ClientMsg::Invite { uses, days } => {
                if self.require_manager() {
                    match state.access.invite(uses, days, now_secs()) {
                        Ok((code, till)) => { self.tx.send_json(&serde_json::json!({ "type": "invite", "code": code, "till": till })); }
                        Err(e) => self.tx.send_err(e),
                    }
                }
            }
            ClientMsg::Uninvite { code } => {
                if self.require_manager() { self.reply_unit(state.access.uninvite(&code)); }
            }
            ClientMsg::Remove { device } => {
                if self.require_manager() { self.reply_unit(state.access.remove(&device, now_secs())); }
            }
            ClientMsg::People => {
                if self.require_manager() { self.tx.send_json(&people_with_usage(state)); }
            }
            ClientMsg::Listen { keys } => {
                if self.proved.is_none() { self.tx.send_err("not proved"); return; }
                self.reply_unit(state.posts.listen(self.conn_id, &self.tx, keys));
            }
            ClientMsg::Post { to, data } => {
                let (Some(_), Some(mark)) = (self.proved.as_deref(), self.mark.as_deref()) else { self.tx.send_err("not proved"); return; };
                match state.posts.post(mark, &to, &data, Instant::now()) {
                    Ok(heard) => { self.tx.send_json(&serde_json::json!({ "type": "post_ok", "heard": heard })); }
                    Err(e) => self.tx.send_err(e),
                }
            }
            ClientMsg::Ping => self.send_ok("pong", None, None, None),
        }
    }

    fn reply_unit(&self, res: Result<(), &'static str>) {
        match res {
            Ok(()) => self.send_ok("ok", None, None, None),
            Err(e) => self.tx.send_err(e),
        }
    }

    pub async fn close(&mut self, state: &AppState) {
        state.posts.remove(self.conn_id);
        if let Some(mark) = self.mark.take() { state.limits.unregister_conn(&mark, self.conn_id); }
        let nid = self.nodes.take();
        state.jobs.on_conn_close(self.conn_id, self.proved.as_deref(), nid.as_deref(), &state.registry);
        if let Some(id) = nid {
            state.challenges.unregister_conn(self.conn_id, &id);
            if state.registry.remove(&id, self.conn_id) { state.logs.info("signal", "node disconnected"); }
        }
    }

    fn send_ok(&self, kind: &str, node_id: Option<&str>, peer_id: Option<&str>, state: Option<&str>) {
        self.tx.send_json(&OkMsg { kind, node_id, peer_id, state });
    }

    fn on_hello(&mut self, v: u32, state: &AppState) {
        if v != 1 { self.tx.send_err("unsupported version"); return; }
        let nonce = self.nonces.issue(Instant::now());
        self.last_nonce = Some(nonce.clone());
        self.tx.send_json(&serde_json::json!({ "type": "nonce", "master": state.config.master_id, "nonce": nonce }));
    }

    fn on_prove(&mut self, device: &str, key: &str, sig: &str, state: &AppState) {
        let Some(nonce) = self.last_nonce.take() else {
            state.metrics.inc_auth_failure(); self.tx.send_err("not proved"); return;
        };
        let good = |id: &str| identity::verify_proof(id, &nonce, device, key, sig);
        if !self.nonces.take(&nonce, Instant::now()) || !(good(&state.config.master_id) || state.config.host_id().is_some_and(|id| good(&id))) {
            state.metrics.inc_auth_failure(); self.tx.send_err("not proved"); return;
        }
        if state.access.is_damaged() { self.deny_and_close(); return; }
        match state.access.role(device) {
            Some(role) => self.finish_welcome(device.to_string(), role, state),
            None => {
                self.prove_deadline = None;
                self.pending_device = Some(device.to_string());
                self.enter_deadline = Some(Instant::now() + Duration::from_secs(3));
            }
        }
    }

    fn on_enter(&mut self, code: &str, state: &AppState) {
        let Some(device) = self.pending_device.take() else { self.deny_and_close(); return; };
        self.enter_deadline = None;
        match state.access.enter(&device, code, self.peer_ip, now_secs()) {
            Ok(role) => self.finish_welcome(device, role, state),
            Err(_) => self.deny_and_close(),
        }
    }

    fn finish_welcome(&mut self, device: String, role: Role, state: &AppState) {
        self.pending_device = None;
        self.prove_deadline = None;
        self.enter_deadline = None;
        self.proved = Some(device.clone());
        self.role = Some(role);
        let mark = mark_from_device(&device);
        self.conn_drop_rx = Some(state.limits.register_conn(&mark, role, self.conn_id));
        self.mark = Some(mark.clone());
        self.drop_rx = Some(state.access.subscribe_drop(&device));
        state.access.touch_seen(&device, now_secs());
        let role_str = match state.config.access {
            AccessMode::Public => "public",
            AccessMode::Owner | AccessMode::Invite => role.as_str(),
        };
        let features: &[&str] = if state.config.public_url.is_some() { &["post", "wss", "limits"] } else { &["post", "limits"] };
        self.tx.send_json(&serde_json::json!({
            "type": "welcome", "master": state.config.master_id, "region": state.config.node_region,
            "open": state.config.open_nodes, "role": role_str, "features": features,
        }));
        if let Some((what, till)) = state.limits.month_limit_hit(&mark) {
            self.tx.send_json(&serde_json::json!({ "type": "limit", "what": what, "till": till }));
        }
        state.jobs.on_device_welcome(self.conn_id, &device, &self.tx);
    }

    fn require_manager(&self) -> bool {
        if self.proved.is_some() && self.role.is_some_and(Role::can_manage) { true } else { self.tx.send_err("not allowed"); false }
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
            self.prove_deadline = None;
            if is_hex32 && self.proved.as_deref() != Some(id.as_str()) {
                self.tx.send_err("not proved");
                return;
            }
        } else if let Some(dev) = self.proved.as_deref() {
            if !state.config.open_nodes {
                state.metrics.inc_auth_failure();
                self.tx.send_err("not allowed");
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
                state.metrics.inc_node_registered();
                self.send_ok("registered", Some(&id), None, Some("pending"));
            }
            Err("in use") => self.tx.send_err("node_id in use"),
            Err("private address") => self.tx.send_err("private address"),
            Err(_) => self.tx.send_err("invalid node_id or endpoint (expected ip:port)"),
        }
    }

    fn on_turn(&mut self, node_id: &str, state: &AppState) {
        let Some(dev) = self.proved.as_deref() else { self.tx.send_err("not proved"); return; };
        let own_wss = state.config.turn_wss_url();
        checks::mint_turn(&mut self.checks, &state.registry, dev, node_id, &state.config.node_id, own_wss.as_deref(), self.tx.raw_tx());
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
            self.prove_deadline = None;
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
            state.logs.info("signal", "node unregistered");
        } else {
            self.tx.send_err("node not registered");
        }
    }
}

fn people_with_usage(state: &AppState) -> serde_json::Value {
    let mut doc = state.access.people(now_secs());
    if let Some(obj) = doc.as_object_mut() {
        obj.insert("bytes".into(), serde_json::json!(state.limits.server_bytes()));
        obj.insert("limit".into(), serde_json::json!(state.limits.server_month_bytes()));
        for key in ["own", "friends", "guests"] {
            if let Some(arr) = obj.get_mut(key).and_then(|v| v.as_array_mut()) {
                for item in arr {
                    if let Some(dev) = item.get("device").and_then(|v| v.as_str()).map(str::to_string) {
                        let bytes = state.limits.mark_bytes(&mark_from_device(&dev));
                        if let Some(io) = item.as_object_mut() { io.insert("bytes".into(), serde_json::json!(bytes)); }
                    }
                }
            }
        }
    }
    doc
}

fn check_exact_token(state: &AppState, provided: Option<&str>) -> bool {
    state
        .config
        .signal_auth_token
        .as_deref()
        .is_some_and(|expected| provided.is_some_and(|p| ct_eq_secret(p, expected)))
}
