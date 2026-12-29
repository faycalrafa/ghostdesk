use std::collections::HashMap;
use std::sync::{Arc, RwLock};
use std::time::{Duration, Instant};

use futures_util::{SinkExt, StreamExt};
use http::Uri;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use tokio::sync::watch;
use tokio_tungstenite::tungstenite::Message;

pub const MAX_LIST_BYTES: usize = 8000;
pub const MAX_MASTERS: usize = 32;
const WATCH_INTERVAL_SECS: u64 = 60;
const PROBE_TIMEOUT_SECS: u64 = 5;
const ONLINE_WINDOW_SECS: u64 = 180;

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq)]
pub struct MasterEntry {
    pub id: String,
    pub signal_url: String,
    pub api_url: String,
    pub region: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub lat: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub lon: Option<f64>,
}

/// Parse and validate `masters.json` according to R16.
/// Invalid entries are skipped; a wrong version, broken JSON, or file over 8000 bytes returns empty.
pub fn parse_list(json: &str) -> Vec<MasterEntry> {
    if json.len() > MAX_LIST_BYTES {
        return Vec::new();
    }
    let Ok(root) = serde_json::from_str::<Value>(json) else {
        return Vec::new();
    };
    if root.get("version").and_then(Value::as_u64) != Some(1) {
        return Vec::new();
    }
    let Some(items) = root.get("masters").and_then(Value::as_array) else {
        return Vec::new();
    };

    let mut out = Vec::new();
    for item in items {
        if out.len() >= MAX_MASTERS {
            break;
        }
        if let Some(entry) = parse_entry(item) {
            out.push(entry);
        }
    }
    out
}

pub fn builtin() -> Vec<MasterEntry> {
    parse_list(include_str!("../masters.json"))
}

fn parse_entry(v: &Value) -> Option<MasterEntry> {
    let obj = v.as_object()?;
    let id = obj.get("id")?.as_str()?;
    let region = obj.get("region")?.as_str()?;
    let signal_url = obj.get("signal_url")?.as_str()?;
    let api_url = obj.get("api_url")?.as_str()?;

    if !is_slug(id) || !is_slug(region) {
        return None;
    }
    if !is_valid_url(signal_url, "wss://", true) || !is_valid_url(api_url, "https://", false) {
        return None;
    }

    let lat = parse_opt_coord(obj.get("lat"), -90.0, 90.0)?;
    let lon = parse_opt_coord(obj.get("lon"), -180.0, 180.0)?;

    Some(MasterEntry {
        id: id.to_string(),
        signal_url: signal_url.to_string(),
        api_url: api_url.to_string(),
        region: region.to_string(),
        lat,
        lon,
    })
}

fn is_slug(s: &str) -> bool {
    !s.is_empty()
        && s.len() <= 32
        && s.bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')
}

fn is_valid_url(url: &str, prefix: &str, allow_path: bool) -> bool {
    if url.len() > 256 || !url.starts_with(prefix) {
        return false;
    }
    if url.contains('?') || url.contains('#') || url.bytes().any(|b| b <= b' ' || b == 0x7f) {
        return false;
    }
    let rest = &url[prefix.len()..];
    let (authority, path) = match rest.find('/') {
        Some(idx) => (&rest[..idx], &rest[idx..]),
        None => (rest, ""),
    };
    if authority.is_empty() || authority.contains('@') {
        return false;
    }
    if !allow_path && !path.is_empty() && path != "/" {
        return false;
    }
    let Ok(uri) = url.parse::<Uri>() else {
        return false;
    };
    let Some(host) = uri.host() else {
        return false;
    };
    if host.is_empty() {
        return false;
    }
    if let Some(port) = uri.port_u16() {
        if port == 0 {
            return false;
        }
    }
    uri.query().is_none()
}

fn parse_opt_coord(val: Option<&Value>, min: f64, max: f64) -> Option<Option<f64>> {
    match val {
        None | Some(Value::Null) => Some(None),
        Some(v) => {
            let f = v.as_f64()?;
            if f.is_finite() && f >= min && f <= max {
                Some(Some(f))
            } else {
                None
            }
        }
    }
}

/// Tracks peer masters from `masters.json` that answered `ping` with `pong` within 180 s.
#[derive(Clone)]
pub struct MasterWatch {
    entries: Arc<Vec<MasterEntry>>,
    self_id: String,
    seen: Arc<RwLock<HashMap<String, Instant>>>,
}

impl MasterWatch {
    pub fn new(entries: Vec<MasterEntry>, self_id: String) -> Self {
        Self {
            entries: Arc::new(entries),
            self_id,
            seen: Arc::new(RwLock::new(HashMap::new())),
        }
    }

    pub fn from_builtin(self_id: String) -> Self {
        Self::new(builtin(), self_id)
    }

    pub fn mark_seen(&self, id: &str, now: Instant) {
        if let Ok(mut map) = self.seen.write() {
            map.insert(id.to_string(), now);
        }
    }

    pub fn online(&self) -> Vec<MasterEntry> {
        self.online_at(Instant::now())
    }

    pub fn online_at(&self, now: Instant) -> Vec<MasterEntry> {
        let window = Duration::from_secs(ONLINE_WINDOW_SECS);
        let Ok(map) = self.seen.read() else {
            return Vec::new();
        };
        self.entries
            .iter()
            .filter(|e| {
                e.id == self.self_id
                    || map
                        .get(&e.id)
                        .is_some_and(|t| now.saturating_duration_since(*t) <= window)
            })
            .cloned()
            .collect()
    }

    pub fn spawn(&self, shutdown: watch::Receiver<bool>) -> tokio::task::JoinHandle<()> {
        let watch_self = self.clone();
        tokio::spawn(async move {
            watch_self.run(shutdown).await;
        })
    }

    async fn run(&self, mut shutdown: watch::Receiver<bool>) {
        let mut interval = tokio::time::interval(Duration::from_secs(WATCH_INTERVAL_SECS));
        loop {
            tokio::select! {
                _ = interval.tick() => {
                    self.probe_all().await;
                }
                _ = shutdown.changed() => break,
            }
        }
    }

    async fn probe_all(&self) {
        let window = Duration::from_secs(ONLINE_WINDOW_SECS);
        let now = Instant::now();
        if let Ok(mut map) = self.seen.write() {
            map.retain(|_, t| now.saturating_duration_since(*t) <= window);
        }
        let mut tasks = Vec::new();
        for entry in self.entries.iter() {
            if entry.id == self.self_id {
                continue;
            }
            let url = entry.signal_url.clone();
            let id = entry.id.clone();
            let seen = Arc::clone(&self.seen);
            tasks.push(tokio::spawn(async move {
                if tokio::time::timeout(Duration::from_secs(PROBE_TIMEOUT_SECS), probe_master(&url))
                    .await
                    .is_ok_and(|r| r)
                {
                    if let Ok(mut map) = seen.write() {
                        map.insert(id, Instant::now());
                    }
                }
            }));
        }
        for t in tasks {
            let _ = t.await;
        }
    }
}

async fn probe_master(url: &str) -> bool {
    let Ok((mut ws, _)) = tokio_tungstenite::connect_async(url).await else {
        return false;
    };
    if ws
        .send(Message::Text(r#"{"type":"ping"}"#.into()))
        .await
        .is_err()
    {
        return false;
    }
    let mut ok = false;
    while let Some(Ok(frame)) = ws.next().await {
        if let Message::Text(text) = frame {
            if let Ok(v) = serde_json::from_str::<Value>(&text) {
                if v.get("type").and_then(Value::as_str) == Some("pong") {
                    ok = true;
                    break;
                }
            }
        } else if matches!(frame, Message::Close(_)) {
            break;
        }
    }
    let _ = ws.close(None).await;
    ok
}
