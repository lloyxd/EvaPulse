//! Bluetooth LE GATT transfer state machine for EvaPulse `WirelessSync`.

use std::thread;
use std::time::{Duration, Instant};

use crate::esp32::{sha256_hex, Esp32Error, Esp32Info, UploadReport};
use crate::logs::Transport;
use crate::state::DeviceFile;

/// Advertised BLE name of EvaPulse in dedicated Bluetooth mode.
pub const BLE_DEVICE_NAME: &str = "EvaPulse-Sync";
/// GATT service UUID.
pub const BLE_SERVICE_UUID: &str = "e7a00001-5055-4c53-4500-000000000001";
/// Control characteristic (write + notify).
pub const BLE_CTRL_UUID: &str = "e7a00002-5055-4c53-4500-000000000001";
/// Data characteristic (write / write-without-response).
pub const BLE_DATA_UUID: &str = "e7a00003-5055-4c53-4500-000000000001";
/// ATT payload cap that avoids ESP32 Bluedroid long-writes.
pub const BLE_CHUNK_BYTES: usize = 240;
/// Sliding ACK window used with write-without-response.
pub const BLE_WINDOW_BYTES: usize = 8192;
/// Inter-chunk pacing for write-without-response.
pub const BLE_PACE_MS: u64 = 2;

const BLE_SCAN_TIMEOUT_MS: u64 = 6_000;
const BLE_CMD_TIMEOUT_MS: u64 = 8_000;
const BLE_ACK_TIMEOUT_MS: u64 = 15_000;

/// Platform-agnostic GATT pipe. Android implements this with JNI; tests use a mock.
pub trait BleTransport: Send + Sync {
    fn connect(&self, timeout_ms: u64) -> Result<(), Esp32Error>;
    fn disconnect(&self);
    fn write_ctrl(&self, data: &[u8]) -> Result<(), Esp32Error>;
    fn write_data(&self, data: &[u8], with_response: bool) -> Result<(), Esp32Error>;
    fn recv_notify(&self, timeout_ms: u64) -> Result<String, Esp32Error>;
    fn try_recv_notify(&self) -> Option<String>;
}

/// Desktop / host stub used when Bluetooth LE is unavailable.
#[derive(Debug, Default, Clone, Copy)]
pub struct NullBleTransport;

impl BleTransport for NullBleTransport {
    fn connect(&self, _timeout_ms: u64) -> Result<(), Esp32Error> {
        Err(Esp32Error::Offline(
            "Bluetooth LE is available on Android devices".into(),
        ))
    }

    fn disconnect(&self) {}

    fn write_ctrl(&self, _data: &[u8]) -> Result<(), Esp32Error> {
        Err(Esp32Error::Offline(
            "Bluetooth LE is available on Android devices".into(),
        ))
    }

    fn write_data(&self, _data: &[u8], _with_response: bool) -> Result<(), Esp32Error> {
        Err(Esp32Error::Offline(
            "Bluetooth LE is available on Android devices".into(),
        ))
    }

    fn recv_notify(&self, _timeout_ms: u64) -> Result<String, Esp32Error> {
        Err(Esp32Error::Offline(
            "Bluetooth LE is available on Android devices".into(),
        ))
    }

    fn try_recv_notify(&self) -> Option<String> {
        None
    }
}

/// Parsed `INFO:<fs_free>:<fs_total>:<ip_or_mode>` reply.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct BleInfoReply {
    pub fs_free: u64,
    pub fs_total: u64,
    pub fs_used: u64,
    pub ip_or_mode: String,
    pub mode: String,
    pub raw: String,
}

/// Parse `INFO:<fs_free>:<fs_total>:<ip_or_mode>`.
pub fn parse_ble_info(reply: &str) -> Result<BleInfoReply, Esp32Error> {
    if !reply.starts_with("INFO:") {
        return Err(Esp32Error::Protocol(format!(
            "Unexpected INFO reply: {reply}"
        )));
    }
    let parts: Vec<&str> = reply.splitn(4, ':').collect();
    let fs_free = parts
        .get(1)
        .and_then(|s| s.parse::<u64>().ok())
        .unwrap_or(0);
    let fs_total = parts
        .get(2)
        .and_then(|s| s.parse::<u64>().ok())
        .unwrap_or(0);
    let ip_or_mode = parts.get(3).copied().unwrap_or("ble").to_string();
    let mode = if ip_or_mode.is_empty()
        || ip_or_mode.eq_ignore_ascii_case("ble")
    {
        "ble".to_string()
    } else {
        "wifi".to_string()
    };
    Ok(BleInfoReply {
        fs_free,
        fs_total,
        fs_used: fs_total.saturating_sub(fs_free),
        ip_or_mode,
        mode,
        raw: reply.to_string(),
    })
}

/// Parse `LIST:<name>=<size>,...` into device files.
pub fn parse_ble_list(reply: &str) -> Result<Vec<DeviceFile>, Esp32Error> {
    if !reply.starts_with("LIST:") {
        return Err(Esp32Error::Protocol(format!(
            "Unexpected LIST reply: {reply}"
        )));
    }
    let body = reply[5..].trim();
    if body.is_empty() {
        return Ok(Vec::new());
    }
    let mut files = Vec::new();
    for item in body.split(',') {
        let Some((name, size_s)) = item.rsplit_once('=') else {
            continue;
        };
        files.push(DeviceFile {
            name: name.to_string(),
            size: size_s.parse::<u64>().unwrap_or(0),
            sha256: None,
        });
    }
    Ok(files)
}

/// Parse `DONE:<size>:<sha256>:<ms>`.
pub fn parse_ble_done(reply: &str) -> Result<(u64, String, u64), Esp32Error> {
    if !reply.starts_with("DONE:") {
        return Err(Esp32Error::Protocol(format!(
            "Unexpected DONE reply: {reply}"
        )));
    }
    let parts: Vec<&str> = reply.split(':').collect();
    if parts.len() < 4 {
        return Err(Esp32Error::Protocol(format!(
            "Malformed DONE reply: {reply}"
        )));
    }
    let size = parts[1]
        .parse::<u64>()
        .map_err(|_| Esp32Error::Protocol(format!("Malformed DONE reply: {reply}")))?;
    let sha = parts[2].to_ascii_lowercase();
    let ms = parts[3]
        .parse::<u64>()
        .map_err(|_| Esp32Error::Protocol(format!("Malformed DONE reply: {reply}")))?;
    Ok((size, sha, ms))
}

/// Split `data` into 240-byte (or smaller) GATT writes.
pub fn iter_chunks(data: &[u8], chunk_size: usize) -> impl Iterator<Item = &[u8]> {
    let step = chunk_size.clamp(1, BLE_CHUNK_BYTES);
    data.chunks(step)
}

/// High-level BLE client wrapping a [`BleTransport`].
pub struct BleClient {
    transport: Box<dyn BleTransport>,
    last_screen_w: u16,
    last_screen_h: u16,
}

impl BleClient {
    pub fn new(transport: Box<dyn BleTransport>) -> Self {
        Self {
            transport,
            last_screen_w: 128,
            last_screen_h: 128,
        }
    }

    pub fn set_screen_size(&mut self, width: u16, height: u16) {
        if width > 0 {
            self.last_screen_w = width;
        }
        if height > 0 {
            self.last_screen_h = height;
        }
    }

    pub fn get_info(&self) -> Result<Esp32Info, Esp32Error> {
        let reply = self.command(b"INFO", BLE_CMD_TIMEOUT_MS, BLE_SCAN_TIMEOUT_MS)?;
        let parsed = parse_ble_info(&reply)?;
        Ok(Esp32Info {
            device: Some(BLE_DEVICE_NAME.into()),
            mode: Some("ble".into()),
            screen_w: self.last_screen_w,
            screen_h: self.last_screen_h,
            fs_total: parsed.fs_total,
            fs_used: parsed.fs_used,
            fs_free: parsed.fs_free,
            playing: None,
            ip: if parsed.mode == "wifi" {
                Some(parsed.ip_or_mode)
            } else {
                None
            },
            sta_connected: parsed.mode == "wifi",
            board: None,
            chip: None,
            sta_ip: None,
        })
    }

    pub fn list_files(&self) -> Result<Vec<DeviceFile>, Esp32Error> {
        let reply = self.command(b"LIST", BLE_CMD_TIMEOUT_MS, BLE_SCAN_TIMEOUT_MS)?;
        parse_ble_list(&reply)
    }

    pub fn play_file(&self, name: &str) -> Result<(), Esp32Error> {
        let reply = self.command(
            format!("PLAY:{name}").as_bytes(),
            BLE_CMD_TIMEOUT_MS,
            BLE_SCAN_TIMEOUT_MS,
        )?;
        reject_err(&reply)
    }

    pub fn delete_file(&self, name: &str) -> Result<(), Esp32Error> {
        let reply = self.command(
            format!("DEL:{name}").as_bytes(),
            BLE_CMD_TIMEOUT_MS,
            BLE_SCAN_TIMEOUT_MS,
        )?;
        reject_err(&reply)
    }

    pub fn clear_all(&self) -> Result<(), Esp32Error> {
        let reply = self.command(b"CLEAR", BLE_CMD_TIMEOUT_MS, BLE_SCAN_TIMEOUT_MS)?;
        reject_err(&reply)
    }

    pub fn set_mode(&self, mode: &str) -> Result<(), Esp32Error> {
        let mode = mode.trim().to_ascii_lowercase();
        if mode == "wifi" {
            match self.command(b"MODE:WIFI", 6_000, BLE_SCAN_TIMEOUT_MS) {
                Ok(reply) => reject_err(&reply),
                Err(Esp32Error::Offline(_)) => Ok(()),
                Err(err) => Err(err),
            }
        } else if mode == "ble" {
            Ok(())
        } else {
            Err(Esp32Error::Protocol("mode must be wifi or ble".into()))
        }
    }

    pub fn configure_wifi(&self, ssid: &str, password: &str) -> Result<(), Esp32Error> {
        let cmd = format!("WIFI:{ssid}\t{password}");
        match self.command(cmd.as_bytes(), 12_000, BLE_SCAN_TIMEOUT_MS) {
            Ok(reply) => reject_err(&reply),
            Err(Esp32Error::Offline(_)) => Ok(()),
            Err(err) => Err(err),
        }
    }

    /// Exact WirelessSync BLE upload: INFO → START → READY → 240 B chunks → END → DONE.
    pub fn upload_file(
        &self,
        name: &str,
        data: &[u8],
        on_progress: Option<&dyn Fn(f32, f64)>,
    ) -> Result<UploadReport, Esp32Error> {
        let local_sha = sha256_hex(data);
        if let Some(cb) = on_progress {
            cb(0.0, 0.0);
        }

        self.transport.connect(BLE_SCAN_TIMEOUT_MS)?;
        let result = self.upload_file_connected(name, data, &local_sha, on_progress);
        if result.is_err() {
            let _ = self.transport.write_ctrl(b"ABORT");
        }
        self.transport.disconnect();
        result
    }

    fn upload_file_connected(
        &self,
        name: &str,
        data: &[u8],
        local_sha: &str,
        on_progress: Option<&dyn Fn(f32, f64)>,
    ) -> Result<UploadReport, Esp32Error> {
        self.transport.write_ctrl(b"INFO")?;
        let _ = self.transport.recv_notify(BLE_CMD_TIMEOUT_MS)?;

        let start_cmd = format!("START:{name}:{}", data.len());
        self.transport.write_ctrl(start_cmd.as_bytes())?;
        let ready_msg = self.transport.recv_notify(BLE_CMD_TIMEOUT_MS)?;
        if !ready_msg.starts_with("READY:") {
            return Err(Esp32Error::Protocol(format!(
                "ESP32 rejected BLE transfer: {ready_msg}"
            )));
        }
        let window_bytes = parse_ready_window(&ready_msg);

        let mut used_fallback = false;
        let transfer = self.stream_chunks(data, window_bytes, true, on_progress);
        let started = match transfer {
            Ok(started) => started,
            Err(fast_exc) => {
                used_fallback = true;
                let _ = self.transport.write_ctrl(b"ABORT");
                let _ = self.transport.recv_notify(4_000);
                while self.transport.try_recv_notify().is_some() {}
                self.transport.write_ctrl(start_cmd.as_bytes())?;
                let ready_retry = self.transport.recv_notify(BLE_CMD_TIMEOUT_MS)?;
                if !ready_retry.starts_with("READY:") {
                    return Err(Esp32Error::Protocol(format!(
                        "BLE fast transfer failed ({fast_exc}); reliable retry rejected: {ready_retry}"
                    )));
                }
                self.stream_chunks(data, window_bytes, false, on_progress)?
            }
        };

        self.transport.write_ctrl(b"END")?;
        let done_msg = loop {
            let msg = self.transport.recv_notify(BLE_ACK_TIMEOUT_MS)?;
            if msg.starts_with("ACK:") {
                continue;
            }
            if msg.starts_with("DONE:") {
                break msg;
            }
            if msg.starts_with("ERR:") {
                return Err(Esp32Error::Protocol(format!(
                    "ESP32 BLE error on finish: {msg}"
                )));
            }
        };

        let elapsed = started.elapsed().as_secs_f64().max(0.001);
        let (remote_size, remote_sha, _esp_ms) = parse_ble_done(&done_msg)?;
        if remote_size != data.len() as u64 || remote_sha != local_sha {
            return Err(Esp32Error::ChecksumMismatch {
                local: local_sha.to_string(),
                remote: remote_sha,
            });
        }
        let kbps = (data.len() as f64 / 1024.0) / elapsed;
        if let Some(cb) = on_progress {
            cb(100.0, kbps);
        }
        let _ = used_fallback;
        Ok(UploadReport {
            transport: Transport::Ble,
            name: name.to_string(),
            bytes: data.len() as u64,
            seconds: elapsed,
            kbps,
            sha256: local_sha.to_string(),
        })
    }

    fn stream_chunks(
        &self,
        data: &[u8],
        window_bytes: usize,
        use_wnr: bool,
        on_progress: Option<&dyn Fn(f32, f64)>,
    ) -> Result<Instant, Esp32Error> {
        let started = Instant::now();
        let mut sent = 0usize;
        let mut acked = 0usize;
        for chunk in iter_chunks(data, BLE_CHUNK_BYTES) {
            self.drain_acks(&mut acked, sent, window_bytes, false)?;
            if use_wnr && sent.saturating_sub(acked) >= window_bytes {
                self.drain_acks(&mut acked, sent, window_bytes, true)?;
            }
            self.transport.write_data(chunk, !use_wnr)?;
            sent += chunk.len();
            if use_wnr && BLE_PACE_MS > 0 {
                thread::sleep(Duration::from_millis(BLE_PACE_MS));
            }
            if let Some(cb) = on_progress {
                let pct = (sent as f32 * 100.0) / data.len().max(1) as f32;
                let kbps = (sent as f64 / 1024.0) / started.elapsed().as_secs_f64().max(0.001);
                cb(pct, kbps);
            }
        }
        Ok(started)
    }

    fn drain_acks(
        &self,
        acked: &mut usize,
        sent: usize,
        window_bytes: usize,
        until_caught_up: bool,
    ) -> Result<(), Esp32Error> {
        while let Some(msg) = self.transport.try_recv_notify() {
            apply_ack(&msg, acked)?;
        }
        if until_caught_up {
            while *acked < sent {
                let msg = self.transport.recv_notify(BLE_ACK_TIMEOUT_MS)?;
                apply_ack(&msg, acked)?;
                if sent.saturating_sub(*acked) < window_bytes {
                    break;
                }
            }
        }
        Ok(())
    }

    fn command(
        &self,
        payload: &[u8],
        timeout_ms: u64,
        scan_timeout_ms: u64,
    ) -> Result<String, Esp32Error> {
        self.transport.connect(scan_timeout_ms)?;
        let result = (|| {
            self.transport.write_ctrl(payload)?;
            self.transport.recv_notify(timeout_ms)
        })();
        self.transport.disconnect();
        result
    }
}

fn parse_ready_window(ready_msg: &str) -> usize {
    let mut window_bytes = BLE_WINDOW_BYTES;
    let parts: Vec<&str> = ready_msg.split(':').collect();
    if parts.len() > 1 {
        if let Ok(value) = parts[1].parse::<usize>() {
            window_bytes = value.max(BLE_CHUNK_BYTES);
        }
    }
    window_bytes.min(BLE_WINDOW_BYTES)
}

fn apply_ack(msg: &str, acked: &mut usize) -> Result<(), Esp32Error> {
    if let Some(rest) = msg.strip_prefix("ACK:") {
        if let Ok(value) = rest.parse::<usize>() {
            *acked = value;
        }
        Ok(())
    } else if msg.starts_with("ERR:") {
        Err(Esp32Error::Protocol(format!(
            "ESP32 BLE error mid-transfer: {msg}"
        )))
    } else {
        Ok(())
    }
}

fn reject_err(reply: &str) -> Result<(), Esp32Error> {
    if reply.starts_with("ERR:") {
        Err(Esp32Error::Protocol(reply.to_string()))
    } else {
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::VecDeque;
    use std::sync::Mutex;

    #[test]
    fn parse_ble_protocol_replies() {
        let info = parse_ble_info("INFO:1200:8000:ble").unwrap();
        assert_eq!(info.fs_free, 1200);
        assert_eq!(info.fs_total, 8000);
        assert_eq!(info.fs_used, 6800);
        assert_eq!(info.mode, "ble");

        let files = parse_ble_list("LIST:clip.evav=1234,song.mp3=50").unwrap();
        assert_eq!(files.len(), 2);
        assert_eq!(files[0].name, "clip.evav");
        assert_eq!(files[1].size, 50);
        assert!(parse_ble_list("LIST:").unwrap().is_empty());

        let (size, sha, ms) = parse_ble_done("DONE:12:AABBCC:34").unwrap();
        assert_eq!(size, 12);
        assert_eq!(sha, "aabbcc");
        assert_eq!(ms, 34);
    }

    #[test]
    fn chunks_are_capped_at_240_bytes() {
        let data = vec![7u8; 500];
        let chunks: Vec<_> = iter_chunks(&data, 999).collect();
        assert_eq!(chunks.len(), 3);
        assert_eq!(chunks[0].len(), 240);
        assert_eq!(chunks[1].len(), 240);
        assert_eq!(chunks[2].len(), 20);
    }

    #[test]
    fn null_transport_reports_android_only() {
        let client = BleClient::new(Box::new(NullBleTransport));
        let err = client.get_info().unwrap_err();
        match err {
            Esp32Error::Offline(msg) => {
                assert!(msg.contains("Android"));
            }
            other => panic!("unexpected {other:?}"),
        }
    }

    #[test]
    fn mock_upload_uses_240b_chunks_and_8kb_ack_window() {
        let mock = MockBle::new();
        let client = BleClient::new(Box::new(mock.clone()));
        let payload = vec![0x5Au8; 20_000];
        let report = client
            .upload_file("clip.evav", &payload, None)
            .expect("upload");
        assert_eq!(report.bytes, 20_000);
        assert_eq!(report.sha256, sha256_hex(&payload));
        assert_eq!(report.transport, Transport::Ble);

        let state = mock.state.lock().unwrap();
        assert!(state.data_writes.iter().all(|chunk| chunk.len() <= 240));
        assert_eq!(
            state.data_writes.iter().map(|c| c.len()).sum::<usize>(),
            20_000
        );
        assert!(state.max_unacked <= BLE_WINDOW_BYTES + BLE_CHUNK_BYTES);
        assert!(state.used_wnr);
        assert!(!state.used_wwr_retry);
        assert!(state.saw_end);
    }

    #[test]
    fn mock_falls_back_from_wnr_to_write_with_response() {
        let mock = MockBle::new();
        mock.state.lock().unwrap().fail_first_wnr = true;
        let client = BleClient::new(Box::new(mock.clone()));
        let payload = vec![1u8; 600];
        client
            .upload_file("clip.evav", &payload, None)
            .expect("fallback upload");
        let state = mock.state.lock().unwrap();
        assert!(state.saw_abort);
        assert!(state.used_wwr_retry);
        assert!(state
            .data_writes
            .iter()
            .skip(1)
            .all(|chunk| chunk.len() <= 240));
    }

    #[test]
    fn mock_sha_mismatch_is_an_error() {
        let mock = MockBle::new();
        mock.state.lock().unwrap().corrupt_done_sha = true;
        let client = BleClient::new(Box::new(mock));
        let err = client
            .upload_file("clip.evav", b"abcdef", None)
            .unwrap_err();
        match err {
            Esp32Error::ChecksumMismatch { local, remote } => {
                assert_eq!(local, sha256_hex(b"abcdef"));
                assert_ne!(remote, local);
            }
            other => panic!("expected checksum mismatch, got {other:?}"),
        }
    }

    #[derive(Clone)]
    struct MockBle {
        state: std::sync::Arc<Mutex<MockState>>,
    }

    struct MockState {
        connected: bool,
        notify: VecDeque<String>,
        incoming: Vec<u8>,
        expected_name: String,
        expected_len: usize,
        written: usize,
        last_ack: usize,
        data_writes: Vec<Vec<u8>>,
        max_unacked: usize,
        used_wnr: bool,
        used_wwr_retry: bool,
        fail_first_wnr: bool,
        wnr_failed: bool,
        saw_abort: bool,
        saw_end: bool,
        corrupt_done_sha: bool,
        start_count: u32,
    }

    impl MockBle {
        fn new() -> Self {
            Self {
                state: std::sync::Arc::new(Mutex::new(MockState {
                    connected: false,
                    notify: VecDeque::new(),
                    incoming: Vec::new(),
                    expected_name: String::new(),
                    expected_len: 0,
                    written: 0,
                    last_ack: 0,
                    data_writes: Vec::new(),
                    max_unacked: 0,
                    used_wnr: false,
                    used_wwr_retry: false,
                    fail_first_wnr: false,
                    wnr_failed: false,
                    saw_abort: false,
                    saw_end: false,
                    corrupt_done_sha: false,
                    start_count: 0,
                })),
            }
        }
    }

    impl BleTransport for MockBle {
        fn connect(&self, _timeout_ms: u64) -> Result<(), Esp32Error> {
            self.state.lock().unwrap().connected = true;
            Ok(())
        }

        fn disconnect(&self) {
            self.state.lock().unwrap().connected = false;
        }

        fn write_ctrl(&self, data: &[u8]) -> Result<(), Esp32Error> {
            let mut state = self.state.lock().unwrap();
            if !state.connected {
                return Err(Esp32Error::Offline("mock BLE not connected".into()));
            }
            let cmd = String::from_utf8_lossy(data).to_string();
            if cmd == "INFO" {
                state.notify.push_back("INFO:700000:900000:ble".into());
            } else if cmd == "LIST" {
                state.notify.push_back("LIST:clip.evav=12".into());
            } else if let Some(rest) = cmd.strip_prefix("START:") {
                let (name, len_s) = rest.rsplit_once(':').unwrap();
                state.expected_name = name.to_string();
                state.expected_len = len_s.parse().unwrap();
                state.incoming.clear();
                state.written = 0;
                state.last_ack = 0;
                state.start_count += 1;
                if state.start_count > 1 {
                    state.used_wwr_retry = true;
                }
                state
                    .notify
                    .push_back(format!("READY:{BLE_WINDOW_BYTES}:700000"));
            } else if cmd == "ABORT" {
                state.saw_abort = true;
                state.incoming.clear();
                state.written = 0;
                state.notify.push_back("ABORT_OK".into());
            } else if cmd == "END" {
                state.saw_end = true;
                let sha = if state.corrupt_done_sha {
                    "00".repeat(32)
                } else {
                    sha256_hex(&state.incoming)
                };
                let done_len = state.incoming.len();
                state
                    .notify
                    .push_back(format!("DONE:{done_len}:{sha}:12"));
            } else if cmd.starts_with("PLAY:")
                || cmd.starts_with("DEL:")
                || cmd == "CLEAR"
                || cmd.starts_with("MODE:")
                || cmd.starts_with("WIFI:")
            {
                state.notify.push_back("OK".into());
            } else {
                state.notify.push_back(format!("ERR:unknown {cmd}"));
            }
            Ok(())
        }

        fn write_data(&self, data: &[u8], with_response: bool) -> Result<(), Esp32Error> {
            let mut state = self.state.lock().unwrap();
            if !with_response {
                state.used_wnr = true;
                if state.fail_first_wnr && !state.wnr_failed {
                    state.wnr_failed = true;
                    return Err(Esp32Error::Protocol("WNR dropped".into()));
                }
            }
            state.data_writes.push(data.to_vec());
            state.incoming.extend_from_slice(data);
            state.written += data.len();
            let unacked = state.written.saturating_sub(state.last_ack);
            if unacked > state.max_unacked {
                state.max_unacked = unacked;
            }
            if state.written - state.last_ack >= BLE_WINDOW_BYTES
                || state.written == state.expected_len
            {
                state.last_ack = state.written;
                let ack = state.written;
                state.notify.push_back(format!("ACK:{ack}"));
            }
            Ok(())
        }

        fn recv_notify(&self, _timeout_ms: u64) -> Result<String, Esp32Error> {
            self.state
                .lock()
                .unwrap()
                .notify
                .pop_front()
                .ok_or_else(|| Esp32Error::Offline("mock notify timeout".into()))
        }

        fn try_recv_notify(&self) -> Option<String> {
            self.state.lock().unwrap().notify.pop_front()
        }
    }
}
