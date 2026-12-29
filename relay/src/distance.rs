use std::collections::HashMap;
use std::sync::Mutex;
use std::time::{Duration, Instant};

use crate::signal_msg::Outbox;

const WAIT: Duration = Duration::from_secs(5);
const SWEEP_AT: usize = 1024;
const MAX_WAITING: usize = 8192;

struct Asked {
    client: Outbox,
    node_id: String,
    n: u32,
    at: Instant,
}

/// Distance probes on their way to a caching node and back (R16).
#[derive(Default)]
pub struct ProbeHub {
    inner: Mutex<(u64, HashMap<u64, Asked>)>,
}

impl ProbeHub {
    /// Pass a client's probe on. `from` is a number of ours, good once and for this node only, so
    /// that no node can answer for another one or write to a client that did not ask it.
    pub fn ask(&self, client: &Outbox, node: &Outbox, node_id: &str, n: u32) -> bool {
        let Ok(mut inner) = self.inner.lock() else { return false };
        if inner.1.len() >= SWEEP_AT {
            inner.1.retain(|_, a| a.at.elapsed() < WAIT);
        }
        if inner.1.len() >= MAX_WAITING {
            return false;
        }
        inner.0 += 1;
        let from = inner.0;
        inner.1.insert(from, Asked { client: client.clone(), node_id: node_id.to_string(), n, at: Instant::now() });
        drop(inner);
        node.send_json(&serde_json::json!({ "type": "probe", "n": n, "from": from }))
    }

    pub fn answer(&self, node_id: &str, from: u64, n: u32) {
        let Ok(mut inner) = self.inner.lock() else { return };
        if inner.1.get(&from).is_none_or(|a| a.node_id != node_id || a.n != n) {
            return;
        }
        let Some(asked) = inner.1.remove(&from) else { return };
        drop(inner);
        if asked.at.elapsed() < WAIT {
            asked.client.send_json(&serde_json::json!({ "type": "probe_ok", "node_id": node_id, "n": n }));
        }
    }
}
