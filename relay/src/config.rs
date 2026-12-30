use std::env;
use std::net::IpAddr;

use http::Uri;
use sha2::{Digest, Sha256};
use subtle::ConstantTimeEq;

use crate::access::AccessMode;
use crate::limits::LimitConfig;
use crate::ports::PortRange;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Mode {
    All,
    Relay,
    Signal,
    Edge,
}

impl Mode {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::All => "all",
            Self::Relay => "relay",
            Self::Signal => "signal",
            Self::Edge => "edge",
        }
    }

    pub fn parse(raw: &str) -> Result<Self, String> {
        match raw.trim().to_ascii_lowercase().as_str() {
            "" | "all" => Ok(Self::All),
            "relay" => Ok(Self::Relay),
            "signal" => Ok(Self::Signal),
            "edge" => Ok(Self::Edge),
            other => Err(format!(
                "invalid MODE '{other}' (expected 'all', 'relay', 'signal', or 'edge')"
            )),
        }
    }

    pub fn runs_signal(self) -> bool {
        matches!(self, Self::All | Self::Signal)
    }

    pub fn runs_relay(self) -> bool {
        matches!(self, Self::All | Self::Relay | Self::Edge)
    }
}

#[derive(Debug, Clone)]
pub struct Config {
    pub mode: Mode,
    pub port: u16,
    pub stun_port: u16,
    pub turn_secret: Option<String>,
    pub session_secret: String,
    pub turn_realm: String,
    pub turn_max_allocations: usize,
    pub turn_alloc_ttl_secs: u64,
    pub relay_port_min: Option<u16>,
    pub relay_port_max: Option<u16>,
    pub signal_url: Option<String>,
    pub signal_auth_token: Option<String>,
    pub node_id: String,
    pub master_id: String,
    pub open_nodes: bool,
    pub trust_proxy: bool,
    pub allow_private_nodes: bool,
    pub node_public_ip: Option<IpAddr>,
    pub node_region: String,
    pub node_lat: Option<f64>,
    pub node_lon: Option<f64>,
    pub node_ttl_secs: u64,
    pub heartbeat_interval_secs: u64,
    pub challenge_secs: u64,
    pub cache_dir: Option<String>,
    pub cache_limit_mb: u64,
    pub admin_token: Option<String>,
    pub admin_user: Option<String>,
    pub admin_pass: Option<String>,
    pub allow_private_peers: bool,
    pub access: AccessMode,
    pub setup_code: Option<String>,
    pub device_mbit: Option<u64>,
    pub device_month_gb: Option<u64>,
    pub device_allocations: Option<usize>,
    pub device_connections: Option<usize>,
    pub public_device_mbit: Option<u64>,
    pub public_device_month_gb: Option<u64>,
    pub public_device_allocations: Option<usize>,
    pub public_device_connections: Option<usize>,
    pub month_gb: u64,
    pub max_mbit: u64,
    pub public_url: Option<String>,
}

impl Config {
    pub fn from_env() -> Result<Self, String> {
        let mode = Mode::parse(&env::var("MODE").unwrap_or_default())?;
        let port = parse_env_u16("PORT", 8080)?;
        let stun_port = parse_env_u16("STUN_PORT", 3478)?;
        let turn_secret = non_empty_env("TURN_SECRET");
        let session_secret = generate_hex_secret();
        let turn_realm = non_empty_env("TURN_REALM").unwrap_or_else(|| "lightsout".to_string());
        let turn_max_allocations = parse_env_usize("TURN_MAX_ALLOCATIONS", 256)?.clamp(1, 65536);
        let turn_alloc_ttl_secs = parse_env_u64("TURN_ALLOC_TTL_SECS", 600)?.clamp(60, 3600);
        let (relay_port_min, relay_port_max) = parse_relay_port_range()?;
        let signal_url = non_empty_env("SIGNAL_URL");
        let signal_auth_token = non_empty_env("SIGNAL_AUTH_TOKEN");
        let node_id = non_empty_env("NODE_ID").unwrap_or_else(generate_node_id);
        let master_id = non_empty_env("MASTER_ID").unwrap_or_else(|| node_id.clone());
        let open_nodes = env_is_one("OPEN_NODES");
        let trust_proxy = env_is_one("TRUST_PROXY");
        let allow_private_nodes = env_is_one("ALLOW_PRIVATE_NODES");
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
        let challenge_secs = parse_env_u64("CHALLENGE_SECS", 60)?.clamp(10, 600);
        let cache_dir = non_empty_env("CACHE_DIR");
        let cache_limit_mb = parse_env_u64("CACHE_LIMIT_MB", 200)?.clamp(50, 10_000);
        let admin_token = non_empty_env("ADMIN_TOKEN");
        let admin_user = non_empty_env("ADMIN_USER");
        let admin_pass = non_empty_env("ADMIN_PASS");
        let allow_private_peers = env_is_one("ALLOW_PRIVATE_PEERS");
        let access = AccessMode::parse(&env::var("ACCESS").unwrap_or_default())?;
        let setup_code = non_empty_env("SETUP_CODE");
        let device_mbit = parse_env_u64_opt("DEVICE_MBIT")?;
        let device_month_gb = parse_env_u64_opt("DEVICE_MONTH_GB")?;
        let device_allocations = parse_env_usize_opt("DEVICE_ALLOCATIONS")?;
        let device_connections = parse_env_usize_opt("DEVICE_CONNECTIONS")?;
        let public_device_mbit = parse_env_u64_opt("PUBLIC_DEVICE_MBIT")?;
        let public_device_month_gb = parse_env_u64_opt("PUBLIC_DEVICE_MONTH_GB")?;
        let public_device_allocations = parse_env_usize_opt("PUBLIC_DEVICE_ALLOCATIONS")?;
        let public_device_connections = parse_env_usize_opt("PUBLIC_DEVICE_CONNECTIONS")?;
        let month_gb = parse_env_u64("MONTH_GB", crate::limits::DEFAULT_MONTH_GB)?;
        let max_mbit = parse_env_u64("MAX_MBIT", crate::limits::DEFAULT_MAX_MBIT)?;
        let public_url = match non_empty_env("PUBLIC_URL") {
            Some(s) => {
                if !is_valid_public_url(&s) {
                    return Err(format!("invalid PUBLIC_URL '{s}' (expected https://host[:port])"));
                }
                Some(s.trim_end_matches('/').to_string())
            }
            None => None,
        };

        if let Some(ref sc) = setup_code {
            if sc.chars().count() < 16 {
                return Err("SETUP_CODE must be at least 16 characters".to_string());
            }
        }

        if mode == Mode::Relay && signal_url.is_none() {
            return Err("SIGNAL_URL is required when MODE=relay".to_string());
        }

        Ok(Self {
            mode,
            port,
            stun_port,
            turn_secret,
            session_secret,
            turn_realm,
            turn_max_allocations,
            turn_alloc_ttl_secs,
            relay_port_min,
            relay_port_max,
            signal_url,
            signal_auth_token,
            node_id,
            master_id,
            open_nodes,
            trust_proxy,
            allow_private_nodes,
            node_public_ip,
            node_region,
            node_lat,
            node_lon,
            node_ttl_secs,
            heartbeat_interval_secs,
            challenge_secs,
            cache_dir,
            cache_limit_mb,
            admin_token,
            admin_user,
            admin_pass,
            allow_private_peers,
            access,
            setup_code,
            device_mbit,
            device_month_gb,
            device_allocations,
            device_connections,
            public_device_mbit,
            public_device_month_gb,
            public_device_allocations,
            public_device_connections,
            month_gb,
            max_mbit,
            public_url,
        })
    }

    pub fn limit_config(&self) -> LimitConfig {
        LimitConfig {
            device_mbit: self.device_mbit,
            device_month_gb: self.device_month_gb,
            device_allocations: self.device_allocations,
            device_connections: self.device_connections,
            public_device_mbit: self.public_device_mbit,
            public_device_month_gb: self.public_device_month_gb,
            public_device_allocations: self.public_device_allocations,
            public_device_connections: self.public_device_connections,
            month_gb: self.month_gb,
            max_mbit: self.max_mbit,
        }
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

    pub fn port_range(&self) -> PortRange {
        PortRange::from_opts(self.relay_port_min, self.relay_port_max)
    }

    /// A public master (`OPEN_NODES=1`) hands out credentials for its own relay as for any other.
    /// Without it a server stays closed to strangers.
    pub fn relays_itself(&self) -> bool {
        self.mode == Mode::All
            && self.node_public_ip.is_some()
            && (self.access != AccessMode::Public || self.open_nodes)
    }

    /// Secrets accepted for TURN REST authentication.
    /// `MODE=relay`, `MODE=edge` and a public master include the ephemeral `session_secret`.
    pub fn turn_secrets(&self) -> Vec<&str> {
        let mut out = Vec::with_capacity(2);
        if let Some(s) = self.turn_secret.as_deref() {
            if !s.is_empty() {
                out.push(s);
            }
        }
        if (matches!(self.mode, Mode::Relay | Mode::Edge) || self.relays_itself()) && !self.session_secret.is_empty() {
            out.push(self.session_secret.as_str());
        }
        out
    }

    /// The id that a device signs which knows this server only by its address (R22): a readable part of the host
    /// and 16 hex digits of the SHA-256 of `host[:port]`, without the usual port.
    pub fn host_id(&self) -> Option<String> {
        let rest = self.public_url.as_deref()?.strip_prefix("https://")?.trim_end_matches('/').to_ascii_lowercase();
        let host = rest.strip_suffix(":443").unwrap_or(&rest);
        let mut name = String::new();
        for c in host.split(':').next().unwrap_or("").chars() {
            if name.len() >= 15 {
                break;
            }
            if c.is_ascii_lowercase() || c.is_ascii_digit() {
                name.push(c);
            } else if !name.is_empty() && !name.ends_with('-') {
                name.push('-');
            }
        }
        if !name.is_empty() && !name.ends_with('-') {
            name.push('-');
        }
        let sha = Sha256::digest(host.as_bytes());
        Some(sha.iter().take(8).fold(name, |s, b| format!("{s}{b:02x}")))
    }

    pub fn turn_wss_url(&self) -> Option<String> {
        let url = self.public_url.as_deref()?;
        let rest = url.strip_prefix("https://")?.trim_end_matches('/');
        Some(format!("wss://{rest}/relay"))
    }

    pub fn test_default(mode: Mode) -> Self {
        Self {
            mode,
            port: 0,
            stun_port: 0,
            turn_secret: Some("test-turn-secret".to_string()),
            session_secret: generate_hex_secret(),
            turn_realm: "lightsout".to_string(),
            turn_max_allocations: 32,
            turn_alloc_ttl_secs: 600,
            relay_port_min: None,
            relay_port_max: None,
            signal_url: None,
            signal_auth_token: None,
            node_id: "test-node-1".to_string(),
            master_id: "test-node-1".to_string(),
            open_nodes: false,
            trust_proxy: false,
            allow_private_nodes: true,
            node_public_ip: Some("127.0.0.1".parse().expect("valid ip")),
            node_region: "eu-west".to_string(),
            node_lat: Some(48.8566),
            node_lon: Some(2.3522),
            node_ttl_secs: 45,
            heartbeat_interval_secs: 15,
            challenge_secs: 60,
            cache_dir: None,
            cache_limit_mb: 200,
            admin_token: None,
            admin_user: None,
            admin_pass: None,
            allow_private_peers: true,
            access: AccessMode::Public,
            setup_code: None,
            device_mbit: None,
            device_month_gb: None,
            device_allocations: None,
            device_connections: None,
            public_device_mbit: None,
            public_device_month_gb: None,
            public_device_allocations: None,
            public_device_connections: None,
            month_gb: crate::limits::DEFAULT_MONTH_GB,
            max_mbit: crate::limits::DEFAULT_MAX_MBIT,
            public_url: None,
        }
    }
}

/// Validate `PUBLIC_URL` using the same rules as `api_url` in R16 (`https://host[:port]`).
pub fn is_valid_public_url(url: &str) -> bool {
    if url.len() > 256 || !url.starts_with("https://") {
        return false;
    }
    if url.contains('?') || url.contains('#') || url.bytes().any(|b| b <= b' ' || b == 0x7f) {
        return false;
    }
    let rest = &url["https://".len()..];
    let (authority, path) = match rest.find('/') {
        Some(idx) => (&rest[..idx], &rest[idx..]),
        None => (rest, ""),
    };
    if authority.is_empty() || authority.contains('@') || (!path.is_empty() && path != "/") {
        return false;
    }
    let Ok(uri) = url.parse::<Uri>() else {
        return false;
    };
    if uri.host().is_none_or(str::is_empty) || uri.port_u16() == Some(0) {
        return false;
    }
    uri.query().is_none()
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

pub fn generate_hex_secret() -> String {
    let mut bytes = [0u8; 32];
    let _ = getrandom::getrandom(&mut bytes);
    let mut out = String::with_capacity(64);
    for b in bytes {
        out.push_str(&format!("{b:02x}"));
    }
    out
}

fn parse_relay_port_range() -> Result<(Option<u16>, Option<u16>), String> {
    let min_raw = non_empty_env("RELAY_PORT_MIN");
    let max_raw = non_empty_env("RELAY_PORT_MAX");
    match (min_raw, max_raw) {
        (None, None) => Ok((None, None)),
        (Some(_), None) | (None, Some(_)) => {
            Err("RELAY_PORT_MIN and RELAY_PORT_MAX must both be set".to_string())
        }
        (Some(a), Some(b)) => {
            let min = a
                .parse::<u16>()
                .map_err(|e| format!("invalid RELAY_PORT_MIN '{a}': {e}"))?;
            let max = b
                .parse::<u16>()
                .map_err(|e| format!("invalid RELAY_PORT_MAX '{b}': {e}"))?;
            if min < 1024 || min > max {
                return Err(
                    "RELAY_PORT_MIN and RELAY_PORT_MAX must satisfy 1024 <= min <= max".to_string(),
                );
            }
            Ok((Some(min), Some(max)))
        }
    }
}

fn env_is_one(name: &str) -> bool {
    non_empty_env(name).is_some_and(|v| v == "1")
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

fn parse_env_u64_opt(name: &str) -> Result<Option<u64>, String> {
    non_empty_env(name).map(|s| s.parse::<u64>().map_err(|e| format!("invalid {name} '{s}': {e}"))).transpose()
}

fn parse_env_usize_opt(name: &str) -> Result<Option<usize>, String> {
    non_empty_env(name).map(|s| s.parse::<usize>().map_err(|e| format!("invalid {name} '{s}': {e}"))).transpose()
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
