use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Arc;

use serde::{Deserialize, Serialize};
use tokio::sync::mpsc;

pub const MAX_OUTBOX_BYTES: usize = 4 * 1024 * 1024;

/// Bounded-accounting outbound frame sender for one WebSocket connection (R19).
#[derive(Clone)]
pub struct Outbox {
    pub tx: mpsc::UnboundedSender<String>,
    pub queued: Arc<AtomicUsize>,
}

impl Outbox {
    pub fn new(tx: mpsc::UnboundedSender<String>) -> Self {
        Self {
            tx,
            queued: Arc::new(AtomicUsize::new(0)),
        }
    }

    pub fn from_parts(tx: mpsc::UnboundedSender<String>, queued: Arc<AtomicUsize>) -> Self {
        Self { tx, queued }
    }

    pub fn raw_tx(&self) -> &mpsc::UnboundedSender<String> {
        &self.tx
    }

    pub fn room(&self, n: usize) -> bool {
        self.queued
            .load(Ordering::Acquire)
            .checked_add(n)
            .is_some_and(|total| total <= MAX_OUTBOX_BYTES)
    }

    pub fn queued_bytes(&self) -> usize {
        self.queued.load(Ordering::Acquire)
    }

    pub fn is_closed(&self) -> bool {
        self.tx.is_closed()
    }

    pub fn send_text(&self, text: String) -> bool {
        let len = text.len();
        self.queued.fetch_add(len, Ordering::AcqRel);
        if self.tx.send(text).is_err() {
            let _ = self
                .queued
                .fetch_update(Ordering::AcqRel, Ordering::Acquire, |v| {
                    Some(v.saturating_sub(len))
                });
            return false;
        }
        true
    }

    pub fn send_json<T: Serialize>(&self, value: &T) -> bool {
        match serde_json::to_string(value) {
            Ok(s) => self.send_text(s),
            Err(_) => false,
        }
    }

    pub fn send_err(&self, msg: &str) {
        self.send_json(&ErrMsg {
            kind: "error",
            error: msg,
        });
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DoneReceipt {
    pub job: String,
    pub by: String,
    pub key: String,
    pub at: serde_json::Value,
    pub sig: String,
}

impl DoneReceipt {
    pub fn at_string(&self) -> Option<String> {
        match &self.at {
            serde_json::Value::Number(n) => n
                .as_u64()
                .map(|v| v.to_string())
                .or_else(|| n.as_i64().filter(|&v| v >= 0).map(|v| v.to_string())),
            serde_json::Value::String(s)
                if !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit()) =>
            {
                Some(s.clone())
            }
            _ => None,
        }
    }
}

#[derive(Debug, Clone, Deserialize)]
pub struct HoldingItem {
    pub job: String,
    pub to: Vec<String>,
    pub till: u64,
    pub size: u64,
    pub giver: String,
}

#[derive(Debug, Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
pub enum ClientMsg {
    Hello {
        v: u32,
    },
    Prove {
        device: String,
        key: String,
        sig: String,
    },
    Directory {
        #[serde(default)]
        region: Option<String>,
        #[serde(default)]
        lat: Option<f64>,
        #[serde(default)]
        lon: Option<f64>,
    },
    Register {
        node_id: String,
        #[serde(default)]
        endpoint: String,
        #[serde(default)]
        region: Option<String>,
        #[serde(default)]
        lat: Option<f64>,
        #[serde(default)]
        lon: Option<f64>,
        #[serde(default)]
        capabilities: Vec<String>,
        #[serde(default)]
        active_allocations: u64,
        #[serde(default)]
        latency_hint_ms: Option<u32>,
        #[serde(default)]
        auth_token: Option<String>,
        #[serde(default)]
        turn_secret: Option<String>,
    },
    Heartbeat {
        node_id: String,
        #[serde(default)]
        active_allocations: Option<u64>,
        #[serde(default)]
        latency_hint_ms: Option<u32>,
        #[serde(default)]
        auth_token: Option<String>,
    },
    Unregister {
        node_id: String,
        #[serde(default)]
        auth_token: Option<String>,
    },
    ChallengeOk {
        id: String,
        #[serde(default)]
        seen: bool,
        #[serde(default)]
        sha: Option<String>,
    },
    Selftest {
        id: String,
        endpoints: Vec<String>,
    },
    Speed {
        id: String,
    },
    SpeedPart {
        id: String,
        data: String,
    },
    Turn {
        node_id: String,
    },
    Probe {
        node_id: String,
        n: u32,
    },
    ProbeOk {
        n: u32,
        from: u64,
    },
    JobPut {
        job: String,
        to: Vec<String>,
        till: u64,
        size: u64,
        nodes: Vec<String>,
    },
    JobPart {
        job: String,
        n: u32,
        data: String,
    },
    JobEnd {
        job: String,
    },
    JobGet {
        job: String,
    },
    JobDone {
        done: DoneReceipt,
    },
    Stored {
        job: String,
    },
    StoreNo {
        job: String,
        why: String,
    },
    Holding {
        jobs: Vec<HoldingItem>,
    },
    Fetched {
        #[serde(default)]
        job: Option<String>,
        req: u64,
        #[serde(default)]
        n: u32,
        #[serde(default)]
        data: Option<String>,
        #[serde(default)]
        last: bool,
        #[serde(default)]
        gone: bool,
    },
    Enter {
        code: String,
    },
    PeopleSet {
        #[serde(default)]
        own: Vec<String>,
        #[serde(default)]
        friends: Vec<String>,
    },
    Invite {
        uses: u32,
        days: u32,
    },
    Uninvite {
        code: String,
    },
    Remove {
        device: String,
    },
    People,
    Listen {
        keys: Vec<String>,
    },
    Post {
        to: String,
        data: String,
    },
    Ping,
}

#[derive(Debug, Serialize)]
pub struct OkMsg<'a> {
    #[serde(rename = "type")]
    pub kind: &'a str,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub node_id: Option<&'a str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub peer_id: Option<&'a str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub state: Option<&'a str>,
}

#[derive(Debug, Serialize)]
pub struct ErrMsg<'a> {
    #[serde(rename = "type")]
    pub kind: &'static str,
    pub error: &'a str,
}

pub fn send_json<T: Serialize>(tx: &mpsc::UnboundedSender<String>, value: &T) {
    if let Ok(s) = serde_json::to_string(value) {
        let _ = tx.send(s);
    }
}

pub fn send_err(tx: &mpsc::UnboundedSender<String>, msg: &str) {
    send_json(
        tx,
        &ErrMsg {
            kind: "error",
            error: msg,
        },
    );
}
