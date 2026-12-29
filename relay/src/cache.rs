use std::collections::HashMap;
use std::fs::{self, File, OpenOptions};
use std::io::{BufRead, BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::sync::Mutex;

use serde::{Deserialize, Serialize};

pub const MAX_JOB_BYTES: u64 = 1_200_000;
pub const MAX_GIVER_BYTES: u64 = 5 * 1024 * 1024;
pub const MAX_GIVER_JOBS: usize = 200;
pub const MAX_JOB_TTL_SECS: u64 = 48 * 3600;
pub const MAX_RECIPIENTS: usize = 64;
const MAX_HEADER_BYTES: usize = 16 * 1024;

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct JobMeta {
    pub job: String,
    pub to: Vec<String>,
    pub till: u64,
    pub size: u64,
    pub giver: String,
}

#[derive(Debug, Clone, Copy, Serialize, Default, PartialEq, Eq)]
pub struct CacheStats {
    pub enabled: bool,
    pub jobs: usize,
    pub bytes: u64,
    pub limit: u64,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum StoreError {
    Full,
    Limit,
    Invalid,
    Io,
}

#[derive(Default)]
struct CacheIndex {
    jobs: HashMap<String, JobMeta>,
    total_bytes: u64,
    by_giver: HashMap<String, (usize, u64)>,
}

impl CacheIndex {
    fn insert(&mut self, meta: JobMeta) {
        if let Some(prev) = self.jobs.remove(&meta.job) {
            self.dec_counters(&prev);
        }
        self.total_bytes = self.total_bytes.saturating_add(meta.size);
        let entry = self.by_giver.entry(meta.giver.clone()).or_insert((0, 0));
        entry.0 = entry.0.saturating_add(1);
        entry.1 = entry.1.saturating_add(meta.size);
        self.jobs.insert(meta.job.clone(), meta);
    }

    fn remove(&mut self, job: &str) -> Option<JobMeta> {
        let meta = self.jobs.remove(job)?;
        self.dec_counters(&meta);
        Some(meta)
    }

    fn dec_counters(&mut self, meta: &JobMeta) {
        self.total_bytes = self.total_bytes.saturating_sub(meta.size);
        if let Some(entry) = self.by_giver.get_mut(&meta.giver) {
            entry.0 = entry.0.saturating_sub(1);
            entry.1 = entry.1.saturating_sub(meta.size);
            if entry.0 == 0 {
                self.by_giver.remove(&meta.giver);
            }
        }
    }

    fn check_limits(&self, job: &str, giver: &str, size: u64, limit_bytes: u64) -> Result<(), StoreError> {
        if self.jobs.contains_key(job) {
            return Ok(());
        }
        let (count, used) = self.by_giver.get(giver).copied().unwrap_or((0, 0));
        if count >= MAX_GIVER_JOBS || used.saturating_add(size) > MAX_GIVER_BYTES {
            return Err(StoreError::Limit);
        }
        if self.total_bytes.saturating_add(size) > limit_bytes {
            return Err(StoreError::Full);
        }
        Ok(())
    }
}

/// On-disk sealed-job store (`<dir>/jobs/<job>`), matching R7 and R19 limits.
pub struct CacheStore {
    jobs_dir: PathBuf,
    limit_bytes: u64,
    inner: Mutex<CacheIndex>,
}

impl CacheStore {
    /// Open or create the cache directory, verify writability, and rebuild the index.
    pub fn open(dir: impl AsRef<Path>, limit_bytes: u64, now: u64) -> Result<Self, String> {
        let jobs_dir = dir.as_ref().join("jobs");
        fs::create_dir_all(&jobs_dir).map_err(|_| "CACHE_DIR is not writable".to_string())?;
        verify_writable(&jobs_dir).map_err(|_| "CACHE_DIR is not writable".to_string())?;

        let store = Self {
            jobs_dir,
            limit_bytes,
            inner: Mutex::new(CacheIndex::default()),
        };
        store.scan_disk(now);
        Ok(store)
    }

    pub fn limit_bytes(&self) -> u64 {
        self.limit_bytes
    }

    pub fn check_can_store(&self, job: &str, giver: &str, size: u64, till: u64, now: u64) -> Result<(), StoreError> {
        if !is_valid_job_id(job) || !is_valid_fields(giver, size, till, now) {
            return Err(StoreError::Invalid);
        }
        let idx = self.inner.lock().map_err(|_| StoreError::Io)?;
        idx.check_limits(job, giver, size, self.limit_bytes)
    }

    pub fn put(&self, meta: &JobMeta, data: &[u8], now: u64) -> Result<(), StoreError> {
        if !validate_meta(meta, now) || meta.size != data.len() as u64 {
            return Err(StoreError::Invalid);
        }
        let mut idx = self.inner.lock().map_err(|_| StoreError::Io)?;
        if idx.jobs.contains_key(&meta.job) {
            return Ok(());
        }
        idx.check_limits(&meta.job, &meta.giver, meta.size, self.limit_bytes)?;

        let final_path = self.jobs_dir.join(&meta.job);
        let tmp_path = self.jobs_dir.join(format!("{}.new", meta.job));
        write_atomic(&tmp_path, &final_path, &self.jobs_dir, meta, data).map_err(|_| {
            let _ = fs::remove_file(&tmp_path);
            StoreError::Io
        })?;
        idx.insert(meta.clone());
        Ok(())
    }

    pub fn get(&self, job: &str, now: u64) -> Option<(JobMeta, Vec<u8>)> {
        if !is_valid_job_id(job) {
            return None;
        }
        let mut idx = self.inner.lock().ok()?;
        let path = self.jobs_dir.join(job);
        match read_job_file(&path, job) {
            Some((meta, data)) if meta.till > now => Some((meta, data)),
            _ => {
                let _ = fs::remove_file(&path);
                idx.remove(job);
                None
            }
        }
    }

    pub fn remove(&self, job: &str) -> bool {
        if !is_valid_job_id(job) {
            return false;
        }
        let Ok(mut idx) = self.inner.lock() else {
            return false;
        };
        let existed = idx.remove(job).is_some();
        let file_removed = fs::remove_file(self.jobs_dir.join(job)).is_ok();
        existed || file_removed
    }

    /// Delete expired, damaged, or stray files and update the in-memory index.
    pub fn sweep(&self, now: u64) -> usize {
        let Ok(mut idx) = self.inner.lock() else {
            return 0;
        };
        let mut removed = 0usize;
        let expired: Vec<String> = idx
            .jobs
            .iter()
            .filter(|(_, m)| m.till <= now)
            .map(|(k, _)| k.clone())
            .collect();
        for job in expired {
            idx.remove(&job);
            let _ = fs::remove_file(self.jobs_dir.join(&job));
            removed += 1;
        }
        let Ok(entries) = fs::read_dir(&self.jobs_dir) else {
            return removed;
        };
        for entry in entries.flatten() {
            let path = entry.path();
            if !path.is_file() {
                continue;
            }
            let name = entry.file_name();
            let Some(name_str) = name.to_str() else {
                let _ = fs::remove_file(&path);
                removed += 1;
                continue;
            };
            if !is_valid_job_id(name_str) {
                let _ = fs::remove_file(&path);
                removed += 1;
                continue;
            }
            let valid = idx.jobs.contains_key(name_str)
                || read_job_header(&path, name_str).is_some_and(|m| m.till > now);
            if !valid {
                let _ = fs::remove_file(&path);
                idx.remove(name_str);
                removed += 1;
            }
        }
        removed
    }

    pub fn holding(&self, now: u64) -> Vec<JobMeta> {
        let Ok(idx) = self.inner.lock() else {
            return Vec::new();
        };
        let mut items: Vec<JobMeta> = idx
            .jobs
            .values()
            .filter(|m| m.till > now)
            .cloned()
            .collect();
        items.sort_by(|a, b| a.job.cmp(&b.job));
        items
    }

    pub fn stats(&self) -> CacheStats {
        let Ok(idx) = self.inner.lock() else {
            return CacheStats {
                enabled: true,
                jobs: 0,
                bytes: 0,
                limit: self.limit_bytes,
            };
        };
        CacheStats {
            enabled: true,
            jobs: idx.jobs.len(),
            bytes: idx.total_bytes,
            limit: self.limit_bytes,
        }
    }

    fn scan_disk(&self, now: u64) {
        let Ok(mut idx) = self.inner.lock() else {
            return;
        };
        let Ok(entries) = fs::read_dir(&self.jobs_dir) else {
            return;
        };
        for entry in entries.flatten() {
            let path = entry.path();
            if !path.is_file() {
                continue;
            }
            let name = entry.file_name();
            let Some(name_str) = name.to_str() else {
                let _ = fs::remove_file(&path);
                continue;
            };
            if !is_valid_job_id(name_str) {
                let _ = fs::remove_file(&path);
                continue;
            }
            match read_job_header(&path, name_str) {
                Some(meta) if meta.till > now => {
                    idx.insert(meta);
                }
                _ => {
                    let _ = fs::remove_file(&path);
                }
            }
        }
    }
}

/// Strictly require 64 lower-case ASCII hex characters before using a job id as a filename.
pub fn is_valid_job_id(id: &str) -> bool {
    id.len() == 64
        && id
            .bytes()
            .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

fn is_valid_fields(giver: &str, size: u64, till: u64, now: u64) -> bool {
    !giver.is_empty()
        && giver.len() <= 64
        && size > 0
        && size <= MAX_JOB_BYTES
        && till > now
        && till <= now.saturating_add(MAX_JOB_TTL_SECS)
}

fn validate_meta(meta: &JobMeta, now: u64) -> bool {
    is_valid_job_id(&meta.job)
        && is_valid_fields(&meta.giver, meta.size, meta.till, now)
        && !meta.to.is_empty()
        && meta.to.len() <= MAX_RECIPIENTS
        && meta.to.iter().all(|t| !t.is_empty() && t.len() <= 64)
}

fn verify_writable(jobs_dir: &Path) -> std::io::Result<()> {
    let probe = jobs_dir.join(".write_test");
    let mut file = open_private_write(&probe)?;
    file.write_all(b"ok")?;
    file.sync_all()?;
    drop(file);
    fs::remove_file(&probe)
}

fn open_private_write(path: &Path) -> std::io::Result<File> {
    let mut opts = OpenOptions::new();
    opts.write(true).create(true).truncate(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        opts.mode(0o600);
    }
    opts.open(path)
}

fn write_atomic(
    tmp_path: &Path,
    final_path: &Path,
    dir: &Path,
    meta: &JobMeta,
    data: &[u8],
) -> std::io::Result<()> {
    let header = serde_json::to_vec(meta)
        .map_err(|e| std::io::Error::new(std::io::ErrorKind::InvalidData, e))?;
    let mut file = open_private_write(tmp_path)?;
    file.write_all(&header)?;
    file.write_all(b"\n")?;
    file.write_all(data)?;
    file.sync_all()?;
    drop(file);
    fs::rename(tmp_path, final_path)?;
    if let Ok(dir_file) = File::open(dir) {
        let _ = dir_file.sync_all();
    }
    Ok(())
}

fn parse_header_and_remaining(file: File, expected_job: &str) -> Option<(JobMeta, BufReader<File>, u64)> {
    let file_len = file.metadata().ok()?.len();
    let mut reader = BufReader::new(file);
    let mut line = Vec::new();
    let n = (&mut reader)
        .take((MAX_HEADER_BYTES + 1) as u64)
        .read_until(b'\n', &mut line)
        .ok()?;
    if n == 0 || n > MAX_HEADER_BYTES || !line.ends_with(b"\n") {
        return None;
    }
    let meta: JobMeta = serde_json::from_slice(&line[..line.len() - 1]).ok()?;
    if meta.job != expected_job
        || !is_valid_job_id(&meta.job)
        || meta.size == 0
        || meta.size > MAX_JOB_BYTES
        || meta.to.is_empty()
        || meta.to.len() > MAX_RECIPIENTS
        || meta.giver.is_empty()
    {
        return None;
    }
    let payload_len = file_len.checked_sub(n as u64)?;
    if payload_len != meta.size {
        return None;
    }
    Some((meta, reader, payload_len))
}

fn read_job_header(path: &Path, expected_job: &str) -> Option<JobMeta> {
    let file = File::open(path).ok()?;
    let (meta, _, _) = parse_header_and_remaining(file, expected_job)?;
    Some(meta)
}

fn read_job_file(path: &Path, expected_job: &str) -> Option<(JobMeta, Vec<u8>)> {
    let file = File::open(path).ok()?;
    let (meta, mut reader, payload_len) = parse_header_and_remaining(file, expected_job)?;
    let mut data = Vec::with_capacity(payload_len as usize);
    reader.read_to_end(&mut data).ok()?;
    if data.len() as u64 != payload_len {
        return None;
    }
    Some((meta, data))
}
