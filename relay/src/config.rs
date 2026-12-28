use std::env;
use std::net::IpAddr;

use sha2::{Digest, Sha256};
use subtle::ConstantTimeEq;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Mode {
    All,
    Relay,
    Signal,
}

impl Mode {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::All => "all",
            Self::Relay => "relay",
            Self::Signal => "signal",
        }
    }

    pub fn parse(raw: &str) -> Result<Self, String> {
        match raw.trim().to_ascii_lowercase().as_str() {
            "" | "all" => Ok(Self::All),
            "relay" => Ok(Self::Relay),
            "signal" => Ok(Self::Signal),
            other => Err(format!(
                "invalid MODE '{other}' (expected 'all', 'relay', or 'signal')"
            )),
        }
    }

    pub fn runs_signal(self) -> bool {
        matches!(self, Self::All | Self::Signal)
    }

    pub fn runs_relay(self) -> bool {
        matches!(self, Self::All | Self::Relay)
    }
}

#[derive(Debug, Clone)]
pub struct Config {
    pub mode: Mode,
    pub port: u16,
    pub stun_port: u16,
    pub turn_secret: Option<String>,
    pub turn_realm: String,
    pub turn_max_allocations: usize,
    pub turn_alloc_ttl_secs: u64,
    pub signal_url: Option<String>,
    pub signal_auth_token: Option<String>,
    pub node_id: String,
    pub node_public_ip: Option<IpAddr>,
    pub node_region: String,
    pub node_lat: Option<f64>,
    pub node_lon: Option<f64>,
    pub node_ttl_secs: u64,
    pub heartbeat_interval_secs: u64,
    pub admin_token: Option<String>,
    pub admin_user: Option<String>,
    pub admin_pass: Option<String>,
    pub allow_loopback_peers: bool,
}

impl Config {
    pub fn from_env() -> Result<Self, String> {
        let mode = Mode::parse(&env::var("MODE").unwrap_or_default())?;
        let port = parse_env_u16("PORT", 8080)?;
        let stun_port = parse_env_u16("STUN_PORT", 3478)?;
        let turn_secret = non_empty_env("TURN_SECRET");
        let turn_realm = non_empty_env("TURN_REALM").unwrap_or_else(|| "lightsout".to_string());
        let turn_max_allocations = parse_env_usize("TURN_MAX_ALLOCATIONS", 256)?.clamp(1, 65536);
        let turn_alloc_ttl_secs = parse_env_u64("TURN_ALLOC_TTL_SECS", 600)?.clamp(60, 3600);
        let signal_url = non_empty_env("SIGNAL_URL");
        let signal_auth_token = non_empty_env("SIGNAL_AUTH_TOKEN");
        let node_id = non_empty_env("NODE_ID").unwrap_or_else(generate_node_id);
        let node_public_ip = match non_empty_env("NODE_PUBLIC_IP") {
            Some(s) => Some(
                s.parse::<IpAddr>()
                    .map_err(|e| format!("invalid NODE_PUBLIC_IP '{s}': {e}"))?,
            ),
            None => None,
        };
        let node_region = non_empty_env("NODE_REGION").unwrap_or_else(|| "default".to_string());
        let node_lat = parse_env_f64_opt("NODE_LAT")?;
        let node_lon = parse_env_f64_opt("NODE_LON")?;
        let node_ttl_secs = parse_env_u64("NODE_TTL_SECS", 45)?.clamp(15, 300);
        let heartbeat_interval_secs = parse_env_u64("HEARTBEAT_INTERVAL_SECS", 15)?.clamp(5, 120);
        let admin_token = non_empty_env("ADMIN_TOKEN");
        let admin_user = non_empty_env("ADMIN_USER");
        let admin_pass = non_empty_env("ADMIN_PASS");

        if mode == Mode::Relay && signal_url.is_none() {
            return Err("SIGNAL_URL is required when MODE=relay".to_string());
        }

        Ok(Self {
            mode,
            port,
            stun_port,
            turn_secret,
            turn_realm,
            turn_max_allocations,
            turn_alloc_ttl_secs,
            signal_url,
            signal_auth_token,
            node_id,
            node_public_ip,
            node_region,
            node_lat,
            node_lon,
            node_ttl_secs,
            heartbeat_interval_secs,
            admin_token,
            admin_user,
            admin_pass,
            allow_loopback_peers: false,
        })
    }

    pub fn has_admin_auth(&self) -> bool {
        let has_token = self.admin_token.as_deref().is_some_and(|s| !s.is_empty());
        let has_basic = self.admin_user.as_deref().is_some_and(|s| !s.is_empty())
            && self.admin_pass.as_deref().is_some_and(|s| !s.is_empty());
        has_token || has_basic
    }

    pub fn admin_enabled(&self) -> bool {
        self.mode == Mode::All && self.has_admin_auth()
    }

    pub fn test_default(mode: Mode) -> Self {
        Self {
            mode,
            port: 0,
            stun_port: 0,
            turn_secret: Some("test-turn-secret".to_string()),
            turn_realm: "lightsout".to_string(),
            turn_max_allocations: 32,
            turn_alloc_ttl_secs: 600,
            signal_url: None,
            signal_auth_token: None,
            node_id: "test-node-1".to_string(),
            node_public_ip: Some("127.0.0.1".parse().expect("valid ip")),
            node_region: "eu-west".to_string(),
            node_lat: Some(48.8566),
            node_lon: Some(2.3522),
            node_ttl_secs: 45,
            heartbeat_interval_secs: 15,
            admin_token: None,
            admin_user: None,
            admin_pass: None,
            allow_loopback_peers: true,
        }
    }
}

/// Constant-time comparison of two secret strings without leaking length via SHA-256 digests.
pub fn ct_eq_secret(a: &str, b: &str) -> bool {
    let ha = Sha256::digest(a.as_bytes());
    let hb = Sha256::digest(b.as_bytes());
    ha.ct_eq(&hb).into()
}

pub fn generate_node_id() -> String {
    let mut bytes = [0u8; 6];
    let _ = getrandom::getrandom(&mut bytes);
    let mut out = String::with_capacity(15);
    out.push_str("lo-");
    for b in bytes {
        out.push_str(&format!("{b:02x}"));
    }
    out
}

fn non_empty_env(name: &str) -> Option<String> {
    env::var(name).ok().and_then(|v| {
        let t = v.trim();
        if t.is_empty() {
            None
        } else {
            Some(t.to_string())
        }
    })
}

fn parse_env_u16(name: &str, default: u16) -> Result<u16, String> {
    match non_empty_env(name) {
        Some(s) => s
            .parse::<u16>()
            .map_err(|e| format!("invalid {name} '{s}': {e}")),
        None => Ok(default),
    }
}

fn parse_env_u64(name: &str, default: u64) -> Result<u64, String> {
    match non_empty_env(name) {
        Some(s) => s
            .parse::<u64>()
            .map_err(|e| format!("invalid {name} '{s}': {e}")),
        None => Ok(default),
    }
}

fn parse_env_usize(name: &str, default: usize) -> Result<usize, String> {
    match non_empty_env(name) {
        Some(s) => s
            .parse::<usize>()
            .map_err(|e| format!("invalid {name} '{s}': {e}")),
        None => Ok(default),
    }
}

fn parse_env_f64_opt(name: &str) -> Result<Option<f64>, String> {
    match non_empty_env(name) {
        Some(s) => {
            let v = s
                .parse::<f64>()
                .map_err(|e| format!("invalid {name} '{s}': {e}"))?;
            if !v.is_finite() {
                return Err(format!("invalid {name} '{s}': must be finite"));
            }
            Ok(Some(v))
        }
        None => Ok(None),
    }
}
