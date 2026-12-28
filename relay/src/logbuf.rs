use std::collections::VecDeque;
use std::io::Write;
use std::sync::Mutex;
use std::time::{SystemTime, UNIX_EPOCH};

use serde::Serialize;

pub const DEFAULT_LOG_CAPACITY: usize = 400;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "UPPERCASE")]
pub enum LogLevel {
    Info,
    Warn,
    Error,
}

impl LogLevel {
    pub fn parse_opt(raw: Option<&str>) -> Option<Self> {
        match raw?.trim().to_ascii_uppercase().as_str() {
            "INFO" => Some(Self::Info),
            "WARN" | "WARNING" => Some(Self::Warn),
            "ERROR" | "ERR" => Some(Self::Error),
            _ => None,
        }
    }
}

#[derive(Debug, Clone, Serialize)]
pub struct LogEntry {
    pub ts_ms: u64,
    pub level: LogLevel,
    pub target: &'static str,
    pub msg: String,
}

pub struct LogBuffer {
    cap: usize,
    entries: Mutex<VecDeque<LogEntry>>,
    emit_stdout: bool,
}

impl Default for LogBuffer {
    fn default() -> Self {
        Self::new(DEFAULT_LOG_CAPACITY)
    }
}

impl LogBuffer {
    pub fn new(cap: usize) -> Self {
        Self {
            cap: cap.max(16),
            entries: Mutex::new(VecDeque::with_capacity(cap.max(16))),
            emit_stdout: true,
        }
    }

    pub fn silent(cap: usize) -> Self {
        Self {
            cap: cap.max(16),
            entries: Mutex::new(VecDeque::with_capacity(cap.max(16))),
            emit_stdout: false,
        }
    }

    pub fn log(&self, level: LogLevel, target: &'static str, msg: impl Into<String>) {
        let entry = LogEntry {
            ts_ms: now_ms(),
            level,
            target,
            msg: msg.into(),
        };
        if self.emit_stdout {
            if let Ok(line) = serde_json::to_string(&entry) {
                let mut out = std::io::stdout().lock();
                let _ = writeln!(out, "{line}");
            }
        }
        if let Ok(mut buf) = self.entries.lock() {
            if buf.len() >= self.cap {
                buf.pop_front();
            }
            buf.push_back(entry);
        }
    }

    pub fn info(&self, target: &'static str, msg: impl Into<String>) {
        self.log(LogLevel::Info, target, msg);
    }

    pub fn warn(&self, target: &'static str, msg: impl Into<String>) {
        self.log(LogLevel::Warn, target, msg);
    }

    pub fn error(&self, target: &'static str, msg: impl Into<String>) {
        self.log(LogLevel::Error, target, msg);
    }

    /// Return newest-first or chronological entries filtered by optional level.
    pub fn list(&self, level: Option<LogLevel>, limit: usize) -> Vec<LogEntry> {
        let capped = limit.clamp(1, self.cap);
        let Ok(buf) = self.entries.lock() else {
            return Vec::new();
        };
        buf.iter()
            .rev()
            .filter(|e| level.is_none_or(|l| e.level == l))
            .take(capped)
            .cloned()
            .collect()
    }
}

pub fn now_ms() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

pub fn now_secs() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs()
}
