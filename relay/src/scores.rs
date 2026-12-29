use std::collections::{HashMap, VecDeque};
use std::net::IpAddr;

pub const HISTORY_CAP: usize = 10;
pub const BASE_BAN_SECS: u64 = 600;
pub const MAX_BAN_SECS: u64 = 86_400;
pub const STRIKE_DECAY_SECS: u64 = 86_400;
pub const CONSECUTIVE_FAIL_LIMIT: usize = 3;
pub const MIN_RESULTS_FOR_RATE: usize = 5;
pub const MIN_RELIABILITY_PCT: u64 = 60;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum Class {
    Relay,
    Cache,
}

impl Class {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Relay => "relay",
            Self::Cache => "cache",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Verdict {
    Keep(u8),
    List(u8),
    Evict { retry_after: u64 },
}

struct NodeScore {
    results: VecDeque<bool>,
    listed: bool,
    last_reason: &'static str,
}

impl NodeScore {
    fn new() -> Self {
        Self {
            results: VecDeque::with_capacity(HISTORY_CAP),
            listed: false,
            last_reason: "",
        }
    }
}

#[derive(Debug, Clone, Copy)]
struct BanEntry {
    strikes: u32,
    last_evict: u64,
    until: u64,
}

impl BanEntry {
    fn record_evict(&mut self, now: u64) -> u64 {
        if now.saturating_sub(self.last_evict) >= STRIKE_DECAY_SECS {
            self.strikes = 0;
        }
        self.strikes = self.strikes.saturating_add(1);
        let shift = self.strikes.saturating_sub(1).min(10);
        let ban = BASE_BAN_SECS.saturating_mul(1u64 << shift).min(MAX_BAN_SECS);
        self.last_evict = now;
        self.until = now.saturating_add(ban);
        ban
    }

    fn remaining(&self, now: u64) -> Option<u64> {
        (self.until > now).then_some(self.until - now)
    }

    fn is_stale(&self, now: u64) -> bool {
        self.until <= now && now.saturating_sub(self.last_evict) >= STRIKE_DECAY_SECS
    }
}

/// Pure reliability tracker and eviction backoff ledger keyed by node id and IP (R17).
#[derive(Default)]
pub struct ScoreBoard {
    history: HashMap<(String, Class), NodeScore>,
    bans_by_id: HashMap<(String, Class), BanEntry>,
    bans_by_ip: HashMap<(IpAddr, Class), BanEntry>,
    last_evict_reason: HashMap<(String, Class), &'static str>,
}

impl ScoreBoard {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn push(
        &mut self,
        node_id: &str,
        ip: Option<IpAddr>,
        class: Class,
        pass: bool,
        now: u64,
    ) -> Verdict {
        let key = (node_id.to_string(), class);
        let entry = self.history.entry(key.clone()).or_insert_with(NodeScore::new);
        if entry.results.len() == HISTORY_CAP {
            entry.results.pop_front();
        }
        entry.results.push_back(pass);

        let total = entry.results.len();
        let passes = entry.results.iter().filter(|&&b| b).count();
        let pct = ((passes * 100) / total) as u8;
        let tail_fails = entry.results.iter().rev().take_while(|&&b| !b).count();

        let reason = if tail_fails >= CONSECUTIVE_FAIL_LIMIT {
            Some("consecutive failures")
        } else if total >= MIN_RESULTS_FOR_RATE && (passes as u64) * 100 < MIN_RELIABILITY_PCT * (total as u64) {
            Some("low reliability")
        } else {
            None
        };

        if let Some(why) = reason {
            self.history.remove(&key);
            self.last_evict_reason.insert(key.clone(), why);
            let id_ban = self
                .bans_by_id
                .entry(key)
                .or_insert(BanEntry { strikes: 0, last_evict: now, until: 0 })
                .record_evict(now);
            let ip_ban = ip.map(|addr| {
                self.bans_by_ip
                    .entry((addr, class))
                    .or_insert(BanEntry { strikes: 0, last_evict: now, until: 0 })
                    .record_evict(now)
            });
            let retry_after = ip_ban.map_or(id_ban, |b| b.max(id_ban));
            return Verdict::Evict { retry_after };
        }

        entry.last_reason = "";
        if !entry.listed && pass {
            entry.listed = true;
            Verdict::List(pct)
        } else {
            Verdict::Keep(pct)
        }
    }

    pub fn may_register(
        &mut self,
        node_id: &str,
        ip: Option<IpAddr>,
        class: Class,
        now: u64,
    ) -> Result<(), u64> {
        self.prune_stale(now);
        let id_wait = self
            .bans_by_id
            .get(&(node_id.to_string(), class))
            .and_then(|b| b.remaining(now));
        let ip_wait = ip.and_then(|addr| {
            self.bans_by_ip
                .get(&(addr, class))
                .and_then(|b| b.remaining(now))
        });
        match (id_wait, ip_wait) {
            (Some(a), Some(b)) => Err(a.max(b)),
            (Some(a), None) | (None, Some(a)) => Err(a),
            (None, None) => Ok(()),
        }
    }

    pub fn is_listed(&self, node_id: &str, class: Class) -> bool {
        self.history
            .get(&(node_id.to_string(), class))
            .is_some_and(|s| s.listed)
    }

    pub fn last_reason(&self, node_id: &str, class: Class) -> &'static str {
        self.last_evict_reason
            .get(&(node_id.to_string(), class))
            .copied()
            .unwrap_or("evicted")
    }

    /// Clear listed flags when a node disconnects while keeping failure history and bans.
    pub fn clear_listed(&mut self, node_id: &str) {
        for class in [Class::Relay, Class::Cache] {
            if let Some(entry) = self.history.get_mut(&(node_id.to_string(), class)) {
                entry.listed = false;
            }
        }
    }

    fn prune_stale(&mut self, now: u64) {
        self.bans_by_id.retain(|_, b| !b.is_stale(now));
        self.bans_by_ip.retain(|_, b| !b.is_stale(now));
    }
}
