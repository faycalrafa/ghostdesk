use std::collections::{HashMap, HashSet, VecDeque};

use crate::identity::is_lower_hex;
use crate::signal_msg::{DoneReceipt, HoldingItem};

pub const MAX_JOB_BYTES: u64 = 1_200_000;
pub const MAX_JOB_TTL_SECS: u64 = 48 * 3600;
pub const MAX_GIVER_BYTES: u64 = 5 * 1024 * 1024;
pub const MAX_GIVER_JOBS: usize = 200;
pub const MAX_HOLDERS: usize = 3;
pub const MAX_TO: usize = 64;
pub const MAX_PART_BYTES: usize = 32_768;
pub const MAX_INDEX_JOBS: usize = 200_000;
pub const MAX_DONE: usize = 10_000;
pub const DONE_TTL_SECS: u64 = 48 * 3600;

#[derive(Debug, Clone)]
pub struct Job {
    pub job: String,
    pub to: Vec<String>,
    pub till: u64,
    pub size: u64,
    pub giver: String,
    pub holders: Vec<String>,
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct GiverUsage {
    pub bytes: u64,
    pub count: usize,
}

#[derive(Debug, Clone)]
pub struct DoneEntry {
    pub done: DoneReceipt,
    pub stored_at: u64,
    pub giver: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Finished {
    pub holders: Vec<String>,
    pub giver: Option<String>,
}

#[derive(Debug, Clone, serde::Serialize, PartialEq, Eq)]
pub struct JobSummary {
    pub job: String,
    pub size: u64,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum FinishResult {
    Done(Finished),
    AlreadyDone,
    NotAllowed,
}

/// Pure in-memory index of sealed jobs stored on caching nodes (R19). Never holds job bytes.
#[derive(Default)]
pub struct JobIndex {
    jobs: HashMap<String, Job>,
    of_device: HashMap<String, HashSet<String>>,
    of_giver: HashMap<String, GiverUsage>,
    of_node: HashMap<String, HashSet<String>>,
    done: HashMap<String, DoneEntry>,
    done_order: VecDeque<(u64, String)>,
}

impl JobIndex {
    pub fn new() -> Self { Self::default() }
    pub fn len(&self) -> usize { self.jobs.len() }
    pub fn is_empty(&self) -> bool { self.jobs.is_empty() }
    pub fn done_len(&self) -> usize { self.done.len() }
    pub fn get(&self, job: &str) -> Option<&Job> { self.jobs.get(job) }
    pub fn is_done(&self, job: &str) -> bool { self.done.contains_key(job) }
    pub fn giver_usage(&self, giver: &str) -> GiverUsage {
        self.of_giver.get(giver).copied().unwrap_or_default()
    }

    /// Validate a `job_put` request against R19 limits and holder caps.
    #[allow(clippy::too_many_arguments)]
    pub fn check_put(
        &mut self,
        giver: &str,
        job: &str,
        to: &[String],
        till: u64,
        size: u64,
        nodes: &[String],
        now: u64,
    ) -> Result<(), &'static str> {
        self.expire(now);
        if !is_lower_hex(job, 64)
            || to.is_empty()
            || to.len() > MAX_TO
            || !is_lower_hex(giver, 32)
            || nodes.is_empty()
            || nodes.len() > MAX_HOLDERS
            || size == 0
            || till <= now
        {
            return Err("invalid");
        }
        if size > MAX_JOB_BYTES { return Err("size"); }
        if till > now.saturating_add(MAX_JOB_TTL_SECS) { return Err("till"); }
        if !all_unique_hex32(to) || !all_unique_node_ids(nodes) { return Err("invalid"); }
        if self.done.contains_key(job) { return Err("done"); }

        if let Some(existing) = self.jobs.get(job) {
            if existing.giver != giver || existing.size != size { return Err("invalid"); }
            let new_holders = nodes.iter().filter(|n| !existing.holders.iter().any(|h| h == *n)).count();
            if existing.holders.len() >= MAX_HOLDERS || existing.holders.len().saturating_add(new_holders) > MAX_HOLDERS {
                return Err("nodes");
            }
            return Ok(());
        }
        if self.jobs.len() >= MAX_INDEX_JOBS { return Err("busy"); }
        let usage = self.giver_usage(giver);
        if usage.count.saturating_add(1) > MAX_GIVER_JOBS || usage.bytes.saturating_add(size) > MAX_GIVER_BYTES {
            return Err("limit");
        }
        Ok(())
    }

    /// Ensure job metadata is present before its first holder acknowledges storage.
    pub fn insert_job(&mut self, giver: &str, job_id: &str, to: Vec<String>, till: u64, size: u64) {
        if self.jobs.contains_key(job_id) { return; }
        for dev in &to {
            self.of_device.entry(dev.clone()).or_default().insert(job_id.to_string());
        }
        let usage = self.of_giver.entry(giver.to_string()).or_default();
        usage.count = usage.count.saturating_add(1);
        usage.bytes = usage.bytes.saturating_add(size);
        self.jobs.insert(job_id.to_string(), Job {
            job: job_id.to_string(), to, till, size, giver: giver.to_string(), holders: Vec::new(),
        });
    }

    /// Add `node` as a holder of `job` if present, not already recorded, and fewer than 3 holders.
    pub fn add_holder(&mut self, job_id: &str, node: &str) -> bool {
        let Some(job) = self.jobs.get_mut(job_id) else { return false; };
        if job.holders.iter().any(|h| h == node) || job.holders.len() >= MAX_HOLDERS {
            return false;
        }
        job.holders.push(node.to_string());
        self.of_node.entry(node.to_string()).or_default().insert(job_id.to_string());
        true
    }

    /// Remove a job that failed to land on any holder so giver quota is released.
    pub fn drop_if_empty(&mut self, job_id: &str) -> bool {
        if self.jobs.get(job_id).is_some_and(|j| j.holders.is_empty()) {
            self.remove_job(job_id);
            return true;
        }
        false
    }

    /// Rebuild index state from a reconnecting node's `holding` report; returns job ids to drop.
    pub fn holding(&mut self, node: &str, list: Vec<HoldingItem>, now: u64) -> Vec<String> {
        self.expire(now);
        let mut drops = Vec::new();
        for item in list {
            let valid = is_lower_hex(&item.job, 64)
                && is_lower_hex(&item.giver, 32)
                && !item.to.is_empty()
                && item.to.len() <= MAX_TO
                && all_unique_hex32(&item.to)
                && item.size > 0
                && item.size <= MAX_JOB_BYTES
                && item.till > now
                && !self.done.contains_key(&item.job);
            if !valid {
                drops.push(item.job);
                continue;
            }
            if let Some(existing) = self.jobs.get_mut(&item.job) {
                if existing.holders.iter().any(|h| h == node) { continue; }
                if existing.holders.len() >= MAX_HOLDERS {
                    drops.push(item.job);
                    continue;
                }
                existing.holders.push(node.to_string());
                self.of_node.entry(node.to_string()).or_default().insert(item.job);
            } else if self.jobs.len() >= MAX_INDEX_JOBS {
                drops.push(item.job);
            } else {
                let id = item.job.clone();
                self.insert_job(&item.giver, &id, item.to, item.till, item.size);
                let _ = self.add_holder(&id, node);
            }
        }
        drops
    }

    /// Return all live jobs addressed to `device`.
    pub fn list_for(&self, device: &str, now: u64) -> Vec<JobSummary> {
        let Some(ids) = self.of_device.get(device) else { return Vec::new(); };
        let mut out: Vec<JobSummary> = ids
            .iter()
            .filter_map(|id| {
                let j = self.jobs.get(id)?;
                (j.till > now && !j.holders.is_empty()).then(|| JobSummary { job: j.job.clone(), size: j.size })
            })
            .collect();
        out.sort_by(|a, b| a.job.cmp(&b.job));
        out
    }

    /// Return the holders of `job` only if `device` is in `to` and the job is live.
    pub fn holders_for(&self, job_id: &str, device: &str, now: u64) -> Option<Vec<String>> {
        let j = self.jobs.get(job_id)?;
        (j.till > now && !j.holders.is_empty() && j.to.iter().any(|d| d == device))
            .then(|| j.holders.clone())
    }

    /// Record a verified `DoneReceipt`. For a known job `done.by` must be in `to`.
    pub fn finish(&mut self, done: DoneReceipt, now: u64) -> FinishResult {
        self.expire(now);
        if self.done.contains_key(&done.job) { return FinishResult::AlreadyDone; }
        let (holders, giver) = if let Some(job) = self.jobs.get(&done.job) {
            if !job.to.iter().any(|d| d == &done.by) { return FinishResult::NotAllowed; }
            let removed = self.remove_job(&done.job).expect("job checked present");
            (removed.holders, Some(removed.giver))
        } else {
            (Vec::new(), None)
        };
        while self.done.len() >= MAX_DONE {
            match self.done_order.pop_front() {
                Some((_, oldest)) => { self.done.remove(&oldest); }
                None => break,
            }
        }
        let id = done.job.clone();
        self.done_order.push_back((now, id.clone()));
        self.done.insert(id, DoneEntry { done, stored_at: now, giver: giver.clone() });
        FinishResult::Done(Finished { holders, giver })
    }

    /// Return unexpired `DoneReceipt`s belonging to `giver`.
    pub fn done_for_giver(&self, giver: &str, now: u64) -> Vec<DoneReceipt> {
        let mut out: Vec<(u64, DoneReceipt)> = self
            .done
            .values()
            .filter(|e| e.giver.as_deref() == Some(giver) && now.saturating_sub(e.stored_at) < DONE_TTL_SECS)
            .map(|e| (e.stored_at, e.done.clone()))
            .collect();
        out.sort_by(|a, b| a.0.cmp(&b.0).then_with(|| a.1.job.cmp(&b.1.job)));
        out.into_iter().map(|(_, d)| d).collect()
    }

    /// Remove `node` from all jobs it holds; delete any job left with zero holders.
    pub fn node_gone(&mut self, node: &str) {
        let Some(job_ids) = self.of_node.remove(node) else { return; };
        let mut emptied = Vec::new();
        for id in job_ids {
            if let Some(job) = self.jobs.get_mut(&id) {
                job.holders.retain(|h| h != node);
                if job.holders.is_empty() { emptied.push(id); }
            }
        }
        for id in emptied { self.remove_job(&id); }
    }

    /// Remove expired jobs and done receipts older than 48 h.
    pub fn expire(&mut self, now: u64) {
        let expired: Vec<String> = self.jobs.iter().filter(|(_, j)| j.till <= now).map(|(id, _)| id.clone()).collect();
        for id in expired { self.remove_job(&id); }
        self.done.retain(|_, e| now.saturating_sub(e.stored_at) < DONE_TTL_SECS);
        if self.done_order.len() != self.done.len() {
            self.done_order.retain(|(_, id)| self.done.contains_key(id));
        }
    }

    fn remove_job(&mut self, job_id: &str) -> Option<Job> {
        let job = self.jobs.remove(job_id)?;
        for dev in &job.to {
            if let Some(set) = self.of_device.get_mut(dev) {
                set.remove(job_id);
                if set.is_empty() { self.of_device.remove(dev); }
            }
        }
        if let Some(usage) = self.of_giver.get_mut(&job.giver) {
            usage.count = usage.count.saturating_sub(1);
            usage.bytes = usage.bytes.saturating_sub(job.size);
            if usage.count == 0 && usage.bytes == 0 { self.of_giver.remove(&job.giver); }
        }
        for h in &job.holders {
            if let Some(set) = self.of_node.get_mut(h) {
                set.remove(job_id);
                if set.is_empty() { self.of_node.remove(h); }
            }
        }
        Some(job)
    }
}

fn all_unique_hex32(list: &[String]) -> bool {
    let mut seen = HashSet::with_capacity(list.len());
    list.iter().all(|id| is_lower_hex(id, 32) && seen.insert(id.as_str()))
}

fn all_unique_node_ids(list: &[String]) -> bool {
    let mut seen = HashSet::with_capacity(list.len());
    list.iter().all(|id| !id.is_empty() && id.len() <= 64 && seen.insert(id.as_str()))
}
