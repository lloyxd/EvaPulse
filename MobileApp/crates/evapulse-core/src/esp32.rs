//! Dedicated Wi-Fi HTTP client for ESP32 `WirelessSync` firmware.

use std::io::{Read, Write};
use std::time::{Duration, Instant};

use serde::Deserialize;
use sha2::{Digest, Sha256};

use crate::logs::Transport;
use crate::state::DeviceFile;

/// Default mDNS hostname advertised by WirelessSync in Wi-Fi mode.
pub const DEFAULT_WIFI_HOST: &str = "evapulse.local";
/// LittleFS bytes reserved so the ESP32 never fills the partition completely.
pub const FS_SAFETY_MARGIN: u64 = 16_384;
/// Usable budget assumed when the device cannot be probed.
pub const OFFLINE_USABLE_BYTES: u64 = 800 * 1024;

const STATUS_TIMEOUT_S: f64 = 2.5;
const UPLOAD_TIMEOUT_S: f64 = 60.0;

/// Failures talking to EvaPulse over Wi-Fi or BLE.
#[derive(Debug, thiserror::Error)]
pub enum Esp32Error {
    #[error("{0}")]
    Offline(String),
    #[error("HTTP {0}: {1}")]
    Http(u16, String),
    #[error("{0}")]
    Protocol(String),
    #[error("SHA-256 mismatch: local {local} vs remote {remote}")]
    ChecksumMismatch { local: String, remote: String },
    #[error(transparent)]
    Io(#[from] std::io::Error),
}

/// Parsed `GET /api/info` payload. Optional firmware fields default cleanly.
#[derive(Debug, Clone, Deserialize)]
pub struct Esp32Info {
    #[serde(default)]
    pub device: Option<String>,
    #[serde(default)]
    pub mode: Option<String>,
    #[serde(default = "default_screen")]
    pub screen_w: u16,
    #[serde(default = "default_screen")]
    pub screen_h: u16,
    #[serde(default)]
    pub fs_total: u64,
    #[serde(default)]
    pub fs_used: u64,
    #[serde(default)]
    pub fs_free: u64,
    #[serde(default)]
    pub playing: Option<String>,
    #[serde(default)]
    pub ip: Option<String>,
    #[serde(default)]
    pub sta_connected: bool,
    #[serde(default)]
    pub board: Option<String>,
    #[serde(default)]
    pub chip: Option<String>,
    #[serde(default)]
    pub sta_ip: Option<String>,
}

fn default_screen() -> u16 {
    128
}

impl Default for Esp32Info {
    fn default() -> Self {
        Self {
            device: None,
            mode: None,
            screen_w: 128,
            screen_h: 128,
            fs_total: 0,
            fs_used: 0,
            fs_free: 0,
            playing: None,
            ip: None,
            sta_connected: false,
            board: None,
            chip: None,
            sta_ip: None,
        }
    }
}

impl Esp32Info {
    /// Fill `fs_used` / `fs_free` when firmware omitted one of the pair.
    pub fn normalized(mut self) -> Self {
        if self.fs_free == 0 && self.fs_total > 0 && self.fs_used > 0 {
            self.fs_free = self.fs_total.saturating_sub(self.fs_used);
        }
        if self.fs_used == 0 && self.fs_total > 0 {
            self.fs_used = self.fs_total.saturating_sub(self.fs_free);
        }
        if self.screen_w == 0 {
            self.screen_w = 128;
        }
        if self.screen_h == 0 {
            self.screen_h = 128;
        }
        if self.ip.is_none() {
            self.ip = self.sta_ip.clone();
        }
        self
    }
}

/// Result of a verified Wi-Fi or BLE upload.
#[derive(Debug, Clone)]
pub struct UploadReport {
    pub transport: Transport,
    pub name: String,
    pub bytes: u64,
    pub seconds: f64,
    pub kbps: f64,
    pub sha256: String,
}

/// Lowercase hex SHA-256 of `data`.
pub fn sha256_hex(data: &[u8]) -> String {
    let digest = Sha256::digest(data);
    digest.iter().map(|byte| format!("{byte:02x}")).collect()
}

/// Ensure a host string is an `http(s)` base URL without a trailing slash.
pub fn normalize_base_url(host: &str) -> String {
    let mut base = host.trim();
    if base.is_empty() {
        base = DEFAULT_WIFI_HOST;
    }
    let with_scheme = if base.starts_with("http://") || base.starts_with("https://") {
        base.to_string()
    } else {
        format!("http://{base}")
    };
    with_scheme.trim_end_matches('/').to_string()
}

/// Strip scheme and trailing slash, falling back to [`DEFAULT_WIFI_HOST`].
pub fn clean_host(host: &str) -> String {
    let mut cleaned = host.trim().to_string();
    if let Some(rest) = cleaned.strip_prefix("http://") {
        cleaned = rest.to_string();
    } else if let Some(rest) = cleaned.strip_prefix("https://") {
        cleaned = rest.to_string();
    }
    let cleaned = cleaned.trim_end_matches('/').trim().to_string();
    if cleaned.is_empty() {
        DEFAULT_WIFI_HOST.to_string()
    } else {
        cleaned
    }
}

/// Blocking HTTP client for the WirelessSync REST API.
#[derive(Debug, Clone)]
pub struct WifiClient {
    host: String,
    last_screen_w: u16,
    last_screen_h: u16,
}

impl WifiClient {
    pub fn new(host: impl Into<String>) -> Self {
        Self {
            host: clean_host(&host.into()),
            last_screen_w: 128,
            last_screen_h: 128,
        }
    }

    pub fn host(&self) -> &str {
        &self.host
    }

    pub fn last_screen_w(&self) -> u16 {
        self.last_screen_w
    }

    pub fn last_screen_h(&self) -> u16 {
        self.last_screen_h
    }

    pub fn set_host(&mut self, host: &str) -> String {
        self.host = clean_host(host);
        self.host.clone()
    }

    /// `GET /api/info`
    pub fn get_info(&mut self) -> Result<Esp32Info, Esp32Error> {
        let mut info: Esp32Info = self.get_json("/api/info", STATUS_TIMEOUT_S, &[])?;
        info = info.normalized();
        if info.screen_w == 0 {
            info.screen_w = self.last_screen_w;
        }
        if info.screen_h == 0 {
            info.screen_h = self.last_screen_h;
        }
        self.last_screen_w = info.screen_w;
        self.last_screen_h = info.screen_h;
        Ok(info)
    }

    /// `GET /api/files` (`?hash=1` when `include_hash` is true).
    pub fn list_files(&self, include_hash: bool) -> Result<Vec<DeviceFile>, Esp32Error> {
        let query = if include_hash {
            vec![("hash", "1")]
        } else {
            Vec::new()
        };
        let value: serde_json::Value = self.get_json("/api/files", STATUS_TIMEOUT_S, &query)?;
        Ok(parse_file_list(&value))
    }

    /// `POST /api/upload?name=` with multipart `file`, live progress, and SHA-256 check.
    pub fn upload_file(
        &self,
        name: &str,
        data: &[u8],
        on_progress: Option<&dyn Fn(f32, f64)>,
    ) -> Result<UploadReport, Esp32Error> {
        if let Some(cb) = on_progress {
            cb(0.0, 0.0);
        }
        let local_sha = sha256_hex(data);
        let boundary = format!("----EvaPulse{}", sha256_hex(name.as_bytes()));
        let body = build_multipart_body(&boundary, name, data);
        let started = Instant::now();
        let mut reader = ProgressReader::new(&body, data.len(), started, on_progress);
        let agent = status_agent(UPLOAD_TIMEOUT_S);
        let url = format!("{}/api/upload", normalize_base_url(&self.host));
        let mut resp = agent
            .post(&url)
            .query("name", name)
            .header(
                "Content-Type",
                format!("multipart/form-data; boundary={boundary}"),
            )
            .header("Content-Length", body.len().to_string())
            .send(ureq::SendBody::from_reader(&mut reader))
            .map_err(|err| map_ureq_error(&self.host, err))?;
        let status = resp.status().as_u16();
        let text = resp
            .body_mut()
            .read_to_string()
            .map_err(|err| Esp32Error::Protocol(format!("Wi-Fi upload body: {err}")))?;
        if status >= 400 {
            return Err(Esp32Error::Http(status, truncate(&text, 200)));
        }
        let result: serde_json::Value = serde_json::from_str(&text).map_err(|_| {
            Esp32Error::Protocol("Wi-Fi upload returned non-JSON".into())
        })?;
        if result.get("ok").and_then(|v| v.as_bool()) == Some(false) {
            return Err(Esp32Error::Protocol(format!(
                "Wi-Fi upload rejected: {result}"
            )));
        }
        let elapsed = started.elapsed().as_secs_f64().max(0.001);
        let kbps = (data.len() as f64 / 1024.0) / elapsed;
        if let Some(cb) = on_progress {
            cb(100.0, kbps);
        }
        let remote_sha = result
            .get("sha256")
            .and_then(|v| v.as_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        let remote_size = result
            .get("size")
            .and_then(|v| v.as_u64())
            .unwrap_or(data.len() as u64);
        if !remote_sha.is_empty() && remote_sha != local_sha {
            return Err(Esp32Error::ChecksumMismatch {
                local: local_sha,
                remote: remote_sha,
            });
        }
        if remote_size != data.len() as u64 {
            return Err(Esp32Error::Protocol(format!(
                "Wi-Fi upload size mismatch: local {} vs remote {remote_size}",
                data.len()
            )));
        }
        Ok(UploadReport {
            transport: Transport::Wifi,
            name: result
                .get("name")
                .and_then(|v| v.as_str())
                .unwrap_or(name)
                .to_string(),
            bytes: data.len() as u64,
            seconds: elapsed,
            kbps,
            sha256: local_sha,
        })
    }

    /// `DELETE /api/files?name=`
    pub fn delete_file(&self, name: &str) -> Result<(), Esp32Error> {
        self.request_ok("DELETE", "/api/files", STATUS_TIMEOUT_S, &[("name", name)])
    }

    /// `DELETE /api/files?all=1`
    pub fn clear_all(&self) -> Result<(), Esp32Error> {
        self.request_ok("DELETE", "/api/files", STATUS_TIMEOUT_S, &[("all", "1")])
    }

    /// `POST /api/play?name=`
    pub fn play_file(&self, name: &str) -> Result<(), Esp32Error> {
        self.request_ok("POST", "/api/play", STATUS_TIMEOUT_S, &[("name", name)])
    }

    /// `POST /api/mode?m=` — a reboot disconnect is treated as success.
    pub fn set_mode(&self, mode: &str) -> Result<(), Esp32Error> {
        let mode = mode.trim().to_ascii_lowercase();
        if mode != "wifi" && mode != "ble" {
            return Err(Esp32Error::Protocol("mode must be wifi or ble".into()));
        }
        match self.request_ok("POST", "/api/mode", STATUS_TIMEOUT_S, &[("m", mode.as_str())]) {
            Ok(()) => Ok(()),
            Err(Esp32Error::Offline(_)) => Ok(()),
            Err(err) => Err(err),
        }
    }

    /// `POST /api/wifi?ssid=&pass=` — a reboot disconnect is treated as success.
    pub fn configure_wifi(&self, ssid: &str, password: &str) -> Result<(), Esp32Error> {
        match self.request_ok(
            "POST",
            "/api/wifi",
            STATUS_TIMEOUT_S,
            &[("ssid", ssid), ("pass", password)],
        ) {
            Ok(()) => Ok(()),
            Err(Esp32Error::Offline(_)) => Ok(()),
            Err(err) => Err(err),
        }
    }

    fn get_json<T: serde::de::DeserializeOwned>(
        &self,
        path: &str,
        timeout_s: f64,
        query: &[(&str, &str)],
    ) -> Result<T, Esp32Error> {
        let mut resp = self.send("GET", path, timeout_s, query)?;
        let status = resp.status().as_u16();
        if status >= 400 {
            let text = resp.body_mut().read_to_string().unwrap_or_default();
            return Err(Esp32Error::Http(status, truncate(&text, 200)));
        }
        resp.body_mut()
            .read_json::<T>()
            .map_err(|_| Esp32Error::Protocol(format!("Wi-Fi returned non-JSON from {path}")))
    }

    fn request_ok(
        &self,
        method: &str,
        path: &str,
        timeout_s: f64,
        query: &[(&str, &str)],
    ) -> Result<(), Esp32Error> {
        let mut resp = self.send(method, path, timeout_s, query)?;
        let status = resp.status().as_u16();
        let text = resp.body_mut().read_to_string().unwrap_or_default();
        if status >= 400 {
            return Err(Esp32Error::Http(status, truncate(&text, 200)));
        }
        Ok(())
    }

    fn send(
        &self,
        method: &str,
        path: &str,
        timeout_s: f64,
        query: &[(&str, &str)],
    ) -> Result<ureq::http::Response<ureq::Body>, Esp32Error> {
        let agent = status_agent(timeout_s);
        let url = format!("{}{path}", normalize_base_url(&self.host));
        let result = match method {
            "GET" => {
                let mut req = agent.get(&url);
                for (key, value) in query {
                    req = req.query(*key, *value);
                }
                req.call()
            }
            "DELETE" => {
                let mut req = agent.delete(&url);
                for (key, value) in query {
                    req = req.query(*key, *value);
                }
                req.call()
            }
            "POST" => {
                let mut req = agent.post(&url);
                for (key, value) in query {
                    req = req.query(*key, *value);
                }
                req.send_empty()
            }
            other => {
                return Err(Esp32Error::Protocol(format!(
                    "unsupported HTTP method {other}"
                )))
            }
        };
        result.map_err(|err| map_ureq_error(&self.host, err))
    }
}

fn status_agent(timeout_s: f64) -> ureq::Agent {
    ureq::Agent::new_with_config(
        ureq::config::Config::builder()
            .timeout_global(Some(Duration::from_secs_f64(timeout_s)))
            .http_status_as_error(false)
            .build(),
    )
}

fn map_ureq_error(host: &str, err: ureq::Error) -> Esp32Error {
    Esp32Error::Offline(format!("Wi-Fi unreachable at {host}: {err}"))
}

fn parse_file_list(payload: &serde_json::Value) -> Vec<DeviceFile> {
    let files = if let Some(array) = payload.get("files").and_then(|v| v.as_array()) {
        array.clone()
    } else if let Some(array) = payload.as_array() {
        array.clone()
    } else {
        Vec::new()
    };
    files
        .into_iter()
        .filter_map(|item| {
            let name = item.get("name")?.as_str()?.to_string();
            if name.is_empty() {
                return None;
            }
            Some(DeviceFile {
                name,
                size: item.get("size").and_then(|v| v.as_u64()).unwrap_or(0),
                sha256: item
                    .get("sha256")
                    .and_then(|v| v.as_str())
                    .filter(|s| !s.is_empty())
                    .map(|s| s.to_string()),
            })
        })
        .collect()
}

fn build_multipart_body(boundary: &str, name: &str, data: &[u8]) -> Vec<u8> {
    let safe_name = name.replace('"', "");
    let mut body = Vec::with_capacity(data.len() + 256);
    let _ = write!(
        body,
        "--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"{safe_name}\"\r\nContent-Type: application/octet-stream\r\n\r\n"
    );
    body.extend_from_slice(data);
    let _ = write!(body, "\r\n--{boundary}--\r\n");
    body
}

struct ProgressReader<'a> {
    data: &'a [u8],
    offset: usize,
    payload_len: usize,
    started: Instant,
    on_progress: Option<&'a dyn Fn(f32, f64)>,
    last_emit: Instant,
}

impl<'a> ProgressReader<'a> {
    fn new(
        data: &'a [u8],
        payload_len: usize,
        started: Instant,
        on_progress: Option<&'a dyn Fn(f32, f64)>,
    ) -> Self {
        Self {
            data,
            offset: 0,
            payload_len,
            started,
            on_progress,
            last_emit: started,
        }
    }
}

impl Read for ProgressReader<'_> {
    fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
        if self.offset >= self.data.len() {
            return Ok(0);
        }
        let n = buf.len().min(self.data.len() - self.offset);
        buf[..n].copy_from_slice(&self.data[self.offset..self.offset + n]);
        self.offset += n;
        if let Some(cb) = self.on_progress {
            let now = Instant::now();
            let done = self.offset >= self.data.len();
            if done || now.duration_since(self.last_emit) >= Duration::from_millis(50) {
                let sent_payload = self.offset.min(self.payload_len.max(1));
                let pct = (sent_payload as f32 * 100.0) / self.payload_len.max(1) as f32;
                let elapsed = self.started.elapsed().as_secs_f64().max(0.001);
                let kbps = (self.offset as f64 / 1024.0) / elapsed;
                cb(pct.min(99.0), kbps);
                self.last_emit = now;
            }
        }
        Ok(n)
    }
}

fn truncate(text: &str, max: usize) -> String {
    text.chars().take(max).collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::{BufRead, BufReader};
    use std::net::TcpListener;
    use std::sync::{Arc, Mutex};
    use std::thread;

    #[test]
    fn sha256_hex_matches_known_empty_digest() {
        assert_eq!(
            sha256_hex(b""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
        );
        assert_eq!(
            sha256_hex(b"abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
    }

    #[test]
    fn normalize_and_clean_host() {
        assert_eq!(normalize_base_url(""), "http://evapulse.local");
        assert_eq!(
            normalize_base_url("evapulse.local/"),
            "http://evapulse.local"
        );
        assert_eq!(
            normalize_base_url("http://192.168.4.1/"),
            "http://192.168.4.1"
        );
        assert_eq!(clean_host("http://evapulse.local/"), "evapulse.local");
        assert_eq!(clean_host("  "), DEFAULT_WIFI_HOST);
    }

    #[test]
    fn info_json_defaults_optional_fields() {
        let info: Esp32Info = serde_json::from_str(r#"{"fs_free":1000,"fs_total":2000}"#).unwrap();
        let info = info.normalized();
        assert_eq!(info.screen_w, 128);
        assert_eq!(info.screen_h, 128);
        assert_eq!(info.fs_used, 1000);
        assert!(!info.sta_connected);
        assert!(info.device.is_none());
    }

    #[test]
    fn wifi_client_talks_to_local_firmware_stub() {
        let sha = sha256_hex(b"hello-evapulse");
        let server = StubServer::start(sha.clone());
        let mut client = WifiClient::new(format!("127.0.0.1:{}", server.port));

        let info = client.get_info().expect("info");
        assert_eq!(info.screen_w, 128);
        assert_eq!(info.fs_free, 700_000);
        assert_eq!(client.last_screen_w(), 128);

        let files = client.list_files(true).expect("files");
        assert_eq!(files.len(), 1);
        assert_eq!(files[0].name, "clip.evav");
        assert_eq!(files[0].sha256.as_deref(), Some(sha.as_str()));

        let progress = Arc::new(Mutex::new(Vec::new()));
        let progress_cb = progress.clone();
        let report = client
            .upload_file(
                "clip.evav",
                b"hello-evapulse",
                Some(&move |pct, kbps| {
                    progress_cb.lock().unwrap().push((pct, kbps));
                }),
            )
            .expect("upload");
        assert_eq!(report.sha256, sha);
        assert_eq!(report.bytes, 14);
        assert!(!progress.lock().unwrap().is_empty());

        client.play_file("clip.evav").unwrap();
        client.delete_file("clip.evav").unwrap();
        client.clear_all().unwrap();
        client.set_mode("ble").unwrap();
        client.configure_wifi("Lab", "secret").unwrap();
        assert_eq!(client.set_host("http://evapulse.local/"), "evapulse.local");
    }

    #[test]
    fn wifi_upload_detects_sha_mismatch() {
        let server = StubServer::start("deadbeef".into());
        let client = WifiClient::new(format!("127.0.0.1:{}", server.port));
        let err = client
            .upload_file("clip.evav", b"hello-evapulse", None)
            .unwrap_err();
        match err {
            Esp32Error::ChecksumMismatch { remote, .. } => assert_eq!(remote, "deadbeef"),
            other => panic!("expected checksum mismatch, got {other:?}"),
        }
    }

    struct StubServer {
        port: u16,
        _thread: thread::JoinHandle<()>,
    }

    impl StubServer {
        fn start(upload_sha: String) -> Self {
            let listener = TcpListener::bind("127.0.0.1:0").unwrap();
            let port = listener.local_addr().unwrap().port();
            let thread = thread::spawn(move || {
                for stream in listener.incoming().take(16) {
                    let mut stream = match stream {
                        Ok(s) => s,
                        Err(_) => break,
                    };
                    let _ = handle_stub(&mut stream, &upload_sha);
                }
            });
            Self {
                port,
                _thread: thread,
            }
        }
    }

    fn handle_stub(stream: &mut std::net::TcpStream, upload_sha: &str) -> std::io::Result<()> {
        stream.set_read_timeout(Some(Duration::from_secs(2)))?;
        let mut reader = BufReader::new(stream.try_clone()?);
        let mut request_line = String::new();
        reader.read_line(&mut request_line)?;
        let mut content_length = 0usize;
        loop {
            let mut line = String::new();
            reader.read_line(&mut line)?;
            if line == "\r\n" || line.is_empty() {
                break;
            }
            let lower = line.to_ascii_lowercase();
            if let Some(value) = lower.strip_prefix("content-length:") {
                content_length = value.trim().parse().unwrap_or(0);
            }
        }
        if content_length > 0 {
            let mut body = vec![0u8; content_length];
            reader.read_exact(&mut body)?;
        }
        let (status, body) = route_stub(request_line.trim(), upload_sha);
        let response = format!(
            "HTTP/1.1 {status} OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",
            body.len()
        );
        stream.write_all(response.as_bytes())?;
        stream.flush()?;
        Ok(())
    }

    fn route_stub(request_line: &str, upload_sha: &str) -> (&'static str, String) {
        if request_line.starts_with("GET /api/info") {
            (
                "200",
                r#"{"device":"EvaPulse","mode":"wifi","screen_w":128,"screen_h":128,"fs_total":900000,"fs_used":200000,"fs_free":700000,"playing":"clip.evav","ip":"192.168.4.1","sta_connected":false}"#.into(),
            )
        } else if request_line.starts_with("GET /api/files") {
            (
                "200",
                format!(
                    r#"{{"files":[{{"name":"clip.evav","size":14,"sha256":"{upload_sha}"}}]}}"#
                ),
            )
        } else if request_line.starts_with("POST /api/upload") {
            (
                "200",
                format!(
                    r#"{{"ok":true,"name":"clip.evav","size":14,"sha256":"{upload_sha}","playing":"clip.evav"}}"#
                ),
            )
        } else if request_line.starts_with("POST /api/play")
            || request_line.starts_with("DELETE /api/files")
            || request_line.starts_with("POST /api/mode")
            || request_line.starts_with("POST /api/wifi")
        {
            ("200", r#"{"ok":true}"#.into())
        } else {
            ("404", r#"{"ok":false}"#.into())
        }
    }
}
