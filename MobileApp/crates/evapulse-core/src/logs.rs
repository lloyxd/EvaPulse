//! Persistent JSON transfer history with per-radio average throughput.

use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::Mutex;
use std::time::{SystemTime, UNIX_EPOCH};

const MAX_LOG_ENTRIES: usize = 100;

/// Radio used for a transfer.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Transport {
    Wifi,
    Ble,
}

/// One completed (or failed) media transfer.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct TransferLogEntry {
    pub id: String,
    pub title: String,
    pub filename: Option<String>,
    pub transport: Transport,
    pub ok: bool,
    pub timestamp_unix: u64,
    pub bytes: Option<u64>,
    pub duration_sec: Option<f64>,
    pub kbps: Option<f64>,
    pub detail: String,
    pub percent: u8,
    pub sha256: Option<String>,
}

/// Average successful throughput for each radio.
#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct ConnectionStats {
    pub wifi_avg_kbps: Option<f64>,
    pub ble_avg_kbps: Option<f64>,
}

/// JSON-backed transfer log store. Writes atomically via a temp file + rename.
pub struct LogStore {
    path: PathBuf,
    lock: Mutex<()>,
}

impl LogStore {
    /// Open (or create) a log store at `path`.
    pub fn open(path: PathBuf) -> Self {
        if let Some(parent) = path.parent() {
            let _ = fs::create_dir_all(parent);
        }
        if !path.exists() {
            let _ = atomic_write(&path, b"[]");
        }
        Self {
            path,
            lock: Mutex::new(()),
        }
    }

    /// Append a transfer record, assign id/timestamp/kbps, and persist.
    pub fn add_log(
        &self,
        title: impl Into<String>,
        filename: Option<String>,
        transport: Transport,
        ok: bool,
        bytes: Option<u64>,
        duration_sec: Option<f64>,
        kbps: Option<f64>,
        detail: impl Into<String>,
        percent: u8,
        sha256: Option<String>,
    ) -> TransferLogEntry {
        let title = title.into();
        let filename = filename.or_else(|| Some(title.clone()));
        let kbps = kbps.or_else(|| derive_kbps(bytes, duration_sec));
        let percent = if ok { 100 } else { percent.min(100) };
        let timestamp_unix = unix_now();
        let entry = TransferLogEntry {
            id: new_id(timestamp_unix),
            title,
            filename,
            transport,
            ok,
            timestamp_unix,
            bytes,
            duration_sec,
            kbps,
            detail: detail.into(),
            percent,
            sha256,
        };

        let _guard = self.lock.lock().unwrap_or_else(|e| e.into_inner());
        let mut logs = self.read_unlocked();
        logs.push(entry.clone());
        if logs.len() > MAX_LOG_ENTRIES {
            let drop = logs.len() - MAX_LOG_ENTRIES;
            logs.drain(0..drop);
        }
        let _ = self.write_unlocked(&logs);
        entry
    }

    /// Return stored logs, newest first, capped at 100 entries.
    pub fn list(&self) -> Vec<TransferLogEntry> {
        let _guard = self.lock.lock().unwrap_or_else(|e| e.into_inner());
        let mut logs = self.read_unlocked();
        if logs.len() > MAX_LOG_ENTRIES {
            let drop = logs.len() - MAX_LOG_ENTRIES;
            logs.drain(0..drop);
        }
        logs.reverse();
        logs
    }

    /// Remove every stored transfer record.
    pub fn clear(&self) {
        let _guard = self.lock.lock().unwrap_or_else(|e| e.into_inner());
        let _ = self.write_unlocked(&[]);
    }

    /// Average kbps of successful transfers, grouped by radio.
    pub fn stats(&self) -> ConnectionStats {
        let _guard = self.lock.lock().unwrap_or_else(|e| e.into_inner());
        let logs = self.read_unlocked();
        let mut wifi = Vec::new();
        let mut ble = Vec::new();
        for item in logs {
            if !item.ok {
                continue;
            }
            let kbps = item.kbps.or_else(|| derive_kbps(item.bytes, item.duration_sec));
            let Some(kbps) = kbps else {
                continue;
            };
            match item.transport {
                Transport::Wifi => wifi.push(kbps),
                Transport::Ble => ble.push(kbps),
            }
        }
        ConnectionStats {
            wifi_avg_kbps: average(&wifi),
            ble_avg_kbps: average(&ble),
        }
    }

    /// Format a byte count the same way as the companion UI (`—`, `N B`, `X.Y KB`).
    pub fn format_bytes(bytes: Option<u64>) -> String {
        match bytes {
            None => "—".to_string(),
            Some(n) if n < 1024 => format!("{n} B"),
            Some(n) => {
                let kb = n as f64 / 1024.0;
                if n >= 10240 {
                    format!("{:.0} KB", kb)
                } else {
                    format!("{:.1} KB", kb)
                }
            }
        }
    }

    /// Format a duration as `m:ss`, matching the companion `formatClock`.
    pub fn format_clock(seconds: f64) -> String {
        let safe = if seconds.is_finite() {
            seconds.max(0.0).floor() as u64
        } else {
            0
        };
        let m = safe / 60;
        let s = safe % 60;
        format!("{m}:{s:02}")
    }

    fn read_unlocked(&self) -> Vec<TransferLogEntry> {
        let Ok(raw) = fs::read_to_string(&self.path) else {
            return Vec::new();
        };
        if let Ok(logs) = serde_json::from_str::<Vec<TransferLogEntry>>(&raw) {
            return logs;
        }
        if let Ok(wrapper) = serde_json::from_str::<LogFile>(&raw) {
            return wrapper.logs;
        }
        Vec::new()
    }

    fn write_unlocked(&self, logs: &[TransferLogEntry]) -> std::io::Result<()> {
        if let Some(parent) = self.path.parent() {
            fs::create_dir_all(parent)?;
        }
        let json = serde_json::to_vec_pretty(logs).unwrap_or_else(|_| b"[]".to_vec());
        atomic_write(&self.path, &json)
    }
}

#[derive(Deserialize)]
struct LogFile {
    logs: Vec<TransferLogEntry>,
}

fn derive_kbps(bytes: Option<u64>, duration_sec: Option<f64>) -> Option<f64> {
    match (bytes, duration_sec) {
        (Some(bytes), Some(duration)) if duration > 0.0 && bytes > 0 => {
            Some((bytes as f64 / 1024.0) / duration)
        }
        _ => None,
    }
}

fn average(values: &[f64]) -> Option<f64> {
    if values.is_empty() {
        None
    } else {
        Some(values.iter().sum::<f64>() / values.len() as f64)
    }
}

fn unix_now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0)
}

fn new_id(timestamp_unix: u64) -> String {
    use std::sync::atomic::{AtomicU64, Ordering};
    static COUNTER: AtomicU64 = AtomicU64::new(1);
    let n = COUNTER.fetch_add(1, Ordering::Relaxed);
    format!("{timestamp_unix:x}-{n:x}")
}

fn atomic_write(path: &Path, data: &[u8]) -> std::io::Result<()> {
    let tmp = tmp_path(path);
    fs::write(&tmp, data)?;
    match fs::rename(&tmp, path) {
        Ok(()) => Ok(()),
        Err(_) => {
            let _ = fs::remove_file(path);
            fs::rename(&tmp, path)
        }
    }
}

fn tmp_path(path: &Path) -> PathBuf {
    let mut tmp = path.as_os_str().to_os_string();
    tmp.push(".tmp");
    PathBuf::from(tmp)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp_store() -> (tempfile::TempDir, LogStore) {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("nested").join("transfer_logs.json");
        let store = LogStore::open(path);
        (dir, store)
    }

    #[test]
    fn add_list_newest_first_and_persist() {
        let (_dir, store) = temp_store();
        store.add_log(
            "clip-wifi",
            Some("clip.evav".into()),
            Transport::Wifi,
            true,
            Some(20480),
            Some(0.170),
            Some(120.0),
            "Sent to EvaPulse",
            100,
            None,
        );
        store.add_log(
            "clip-ble",
            Some("clip.evav".into()),
            Transport::Ble,
            true,
            Some(10240),
            Some(0.820),
            Some(12.5),
            "Sent to EvaPulse",
            100,
            Some("abc".into()),
        );
        let listed = store.list();
        assert_eq!(listed.len(), 2);
        assert_eq!(listed[0].title, "clip-ble");
        assert_eq!(listed[1].title, "clip-wifi");
        assert_eq!(listed[0].transport, Transport::Ble);

        let reloaded = LogStore::open(store.path.clone());
        let again = reloaded.list();
        assert_eq!(again.len(), 2);
        assert_eq!(again[0].title, "clip-ble");
    }

    #[test]
    fn stats_average_successful_kbps_only() {
        let (_dir, store) = temp_store();
        store.add_log("w1", None, Transport::Wifi, true, None, None, Some(100.0), "", 100, None);
        store.add_log("w2", None, Transport::Wifi, true, None, None, Some(200.0), "", 100, None);
        store.add_log("w-fail", None, Transport::Wifi, false, None, None, Some(999.0), "", 40, None);
        store.add_log("b1", None, Transport::Ble, true, None, None, Some(10.0), "", 100, None);
        store.add_log("b2", None, Transport::Ble, true, None, None, Some(14.0), "", 100, None);
        store.add_log("b-fail", None, Transport::Ble, false, None, None, Some(50.0), "", 40, None);

        let stats = store.stats();
        assert!((stats.wifi_avg_kbps.unwrap() - 150.0).abs() < 1e-9);
        assert!((stats.ble_avg_kbps.unwrap() - 12.0).abs() < 1e-9);
    }

    #[test]
    fn stats_derive_kbps_from_size_and_duration() {
        let (_dir, store) = temp_store();
        store.add_log(
            "derived",
            None,
            Transport::Wifi,
            true,
            Some(10240),
            Some(1.0),
            None,
            "",
            100,
            None,
        );
        let listed = store.list();
        assert!((listed[0].kbps.unwrap() - 10.0).abs() < 1e-9);
        let stats = store.stats();
        assert!((stats.wifi_avg_kbps.unwrap() - 10.0).abs() < 1e-9);
        assert!(stats.ble_avg_kbps.is_none());
    }

    #[test]
    fn clear_and_cap_at_100() {
        let (_dir, store) = temp_store();
        for i in 0..105 {
            store.add_log(
                format!("item-{i}"),
                None,
                Transport::Wifi,
                true,
                Some(1024),
                Some(1.0),
                Some(1.0),
                "",
                100,
                None,
            );
        }
        let listed = store.list();
        assert_eq!(listed.len(), 100);
        assert_eq!(listed[0].title, "item-104");
        assert_eq!(listed[99].title, "item-5");

        store.clear();
        assert!(store.list().is_empty());
        let reloaded = LogStore::open(store.path.clone());
        assert!(reloaded.list().is_empty());
        assert!(store.path.exists());
    }

    #[test]
    fn format_bytes_and_clock() {
        assert_eq!(LogStore::format_bytes(None), "—");
        assert_eq!(LogStore::format_bytes(Some(512)), "512 B");
        assert_eq!(LogStore::format_bytes(Some(2048)), "2.0 KB");
        assert_eq!(LogStore::format_bytes(Some(20480)), "20 KB");
        assert_eq!(LogStore::format_clock(0.0), "0:00");
        assert_eq!(LogStore::format_clock(65.9), "1:05");
        assert_eq!(LogStore::format_clock(-3.0), "0:00");
    }
}
