//! High-level staging, preparation, playback, and transfer orchestration.

use std::fs;
use std::path::{Path, PathBuf};
use std::time::{Instant, SystemTime, UNIX_EPOCH};

use crate::ble::{BleClient, BleTransport};
use crate::esp32::{Esp32Error, WifiClient, DEFAULT_WIFI_HOST, FS_SAFETY_MARGIN, OFFLINE_USABLE_BYTES};
use crate::logs::{LogStore, TransferLogEntry, Transport};
use crate::media::{
    extract_preview_jpeg, probe_media, process_audio_to_mp3, process_image, process_video_to_evav,
    MediaKind, VideoDecoder,
};
use crate::state::{
    file_stem, group_device_files, pretty_title, refresh_playing_labels, screen_kind_for_name,
    DeviceStatus, LibraryItem, PlaybackAction, PlaybackPatch, PlayingState, PrepareOptions,
    PreparedMedia, RadioStatus, SendMode, StagedJob, TransferProgress,
};

const DEFAULT_SCREEN: u16 = 128;

/// Shared app engine used by Android and Desktop UIs.
pub struct AppController {
    wifi: WifiClient,
    ble: BleClient,
    decoder: Box<dyn VideoDecoder>,
    logs: LogStore,
    data_dir: PathBuf,
    playing: PlayingState,
    staged: Option<StagedJob>,
    prepared: Option<PreparedMedia>,
    last_status: Option<DeviceStatus>,
}

impl AppController {
    pub fn new(
        data_dir: PathBuf,
        host: Option<String>,
        ble: Box<dyn BleTransport>,
        decoder: Box<dyn VideoDecoder>,
    ) -> Self {
        let _ = fs::create_dir_all(&data_dir);
        let logs = LogStore::open(data_dir.join("transfer_logs.json"));
        Self {
            wifi: WifiClient::new(host.unwrap_or_else(|| DEFAULT_WIFI_HOST.to_string())),
            ble: BleClient::new(ble),
            decoder,
            logs,
            data_dir,
            playing: PlayingState::default(),
            staged: None,
            prepared: None,
            last_status: None,
        }
    }

    pub fn host(&self) -> &str {
        self.wifi.host()
    }

    pub fn set_host(&mut self, host: &str) -> DeviceStatus {
        self.wifi.set_host(host);
        self.last_status = None;
        self.probe_status()
    }

    /// Probe Wi-Fi first, then BLE. Never panics when EvaPulse is offline.
    pub fn probe_status(&mut self) -> DeviceStatus {
        let stats = self.logs.stats();
        let mut status = DeviceStatus {
            connected: false,
            transport: None,
            host: self.wifi.host().to_string(),
            screen_w: self.wifi.last_screen_w().max(DEFAULT_SCREEN),
            screen_h: self.wifi.last_screen_h().max(DEFAULT_SCREEN),
            fs_total: 0,
            fs_used: 0,
            fs_free: 0,
            playing: self.playing.clone(),
            wifi: radio_status(false, format!("http://{}", self.wifi.host()), stats.wifi_avg_kbps),
            ble: radio_status(false, "EvaPulse-Sync".into(), stats.ble_avg_kbps),
        };
        refresh_playing_labels(&mut status.playing);

        if let Ok(info) = self.wifi.get_info() {
            if let Some(playing_name) = info.playing.clone().filter(|name| !name.is_empty()) {
                self.playing.screen_file = Some(playing_name.clone());
                self.playing.screen_kind = screen_kind_for_name(&playing_name);
            }
            self.ble.set_screen_size(info.screen_w, info.screen_h);
            refresh_playing_labels(&mut self.playing);
            status.connected = true;
            status.transport = Some(Transport::Wifi);
            status.screen_w = info.screen_w;
            status.screen_h = info.screen_h;
            status.fs_total = info.fs_total;
            status.fs_used = info.fs_used;
            status.fs_free = info.fs_free;
            status.playing = self.playing.clone();
            status.wifi = radio_status(
                true,
                format!("http://{}", self.wifi.host()),
                stats.wifi_avg_kbps,
            );
            self.last_status = Some(status.clone());
            return status;
        }

        if let Ok(info) = self.ble.get_info() {
            refresh_playing_labels(&mut self.playing);
            status.connected = true;
            status.transport = Some(Transport::Ble);
            status.screen_w = info.screen_w;
            status.screen_h = info.screen_h;
            status.fs_total = info.fs_total;
            status.fs_used = info.fs_used;
            status.fs_free = info.fs_free;
            status.playing = self.playing.clone();
            status.ble = radio_status(true, "EvaPulse-Sync".into(), stats.ble_avg_kbps);
        } else {
            refresh_playing_labels(&mut self.playing);
            status.playing = self.playing.clone();
        }

        self.last_status = Some(status.clone());
        status
    }

    pub fn list_library(&mut self) -> Vec<LibraryItem> {
        let status = self.probe_status();
        let raw = match status.transport {
            Some(Transport::Wifi) => self.wifi.list_files(false).unwrap_or_default(),
            Some(Transport::Ble) => self.ble.list_files().unwrap_or_default(),
            None => self
                .wifi
                .list_files(false)
                .or_else(|_| self.ble.list_files())
                .unwrap_or_default(),
        };
        group_device_files(&raw, &self.playing)
    }

    pub fn apply_playback(&mut self, patch: PlaybackPatch) -> DeviceStatus {
        if let Some(screen) = patch.screen_file.clone() {
            self.playing.screen_file = screen.filter(|name| !name.is_empty());
            self.playing.screen_kind = self
                .playing
                .screen_file
                .as_deref()
                .and_then(screen_kind_for_name);
        }
        if let Some(speaker) = patch.speaker_file.clone() {
            self.playing.speaker_file = speaker.filter(|name| !name.is_empty());
        }
        if let Some(synced) = patch.synced {
            self.playing.synced = synced;
            if self.playing.synced
                && self.playing.screen_file.is_some()
                && self.playing.speaker_file.is_none()
            {
                if let Some(screen) = self.playing.screen_file.as_deref() {
                    self.playing.speaker_file = Some(format!("{}.mp3", file_stem(screen)));
                }
            }
        }
        if let Some(volume) = patch.volume {
            self.playing.volume = volume.min(100);
        }
        if let Some(paused) = patch.paused {
            self.playing.paused = paused;
        }
        if let Some(muted) = patch.muted {
            self.playing.muted = muted;
        }

        let mut play_target = None;
        match patch.action {
            Some(PlaybackAction::Both) | Some(PlaybackAction::Screen) | Some(PlaybackAction::Play) => {
                play_target = self.playing.screen_file.clone();
                if patch.action == Some(PlaybackAction::Both) {
                    if let Some(screen) = self.playing.screen_file.as_deref() {
                        if self.playing.speaker_file.is_none() {
                            self.playing.speaker_file = Some(format!("{}.mp3", file_stem(screen)));
                        }
                        self.playing.synced = true;
                    }
                }
            }
            Some(PlaybackAction::Speaker) => {
                play_target = None;
            }
            None => {
                if patch.screen_file.as_ref().and_then(|v| v.as_ref()).is_some() {
                    play_target = self.playing.screen_file.clone();
                }
            }
        }

        if let Some(name) = play_target {
            if !self.playing.paused {
                let _ = self.play_on_device(&name);
            }
        }

        refresh_playing_labels(&mut self.playing);
        self.last_status = None;
        self.probe_status()
    }

    pub fn delete_library_item(&mut self, item: &LibraryItem) -> Result<(), Esp32Error> {
        let transport = self.current_transport();
        if let Some(name) = item.screen_file.as_deref() {
            self.delete_named(transport, name)?;
            if self.playing.screen_file.as_deref() == Some(name) {
                self.playing.screen_file = None;
                self.playing.screen_kind = None;
            }
        }
        if let Some(name) = item.speaker_file.as_deref() {
            self.delete_named(transport, name)?;
            if self.playing.speaker_file.as_deref() == Some(name) {
                self.playing.speaker_file = None;
            }
        }
        refresh_playing_labels(&mut self.playing);
        self.last_status = None;
        Ok(())
    }

    pub fn clear_device_files(&mut self) -> Result<(), Esp32Error> {
        match self.current_transport() {
            Some(Transport::Ble) => self.ble.clear_all()?,
            _ => self.wifi.clear_all()?,
        }
        self.playing.screen_file = None;
        self.playing.screen_kind = None;
        self.playing.speaker_file = None;
        self.playing.synced = false;
        refresh_playing_labels(&mut self.playing);
        self.last_status = None;
        Ok(())
    }

    pub fn switch_radio_mode(&mut self, mode: Transport) -> Result<(), Esp32Error> {
        let current = self.current_transport();
        match (mode, current) {
            (Transport::Wifi, Some(Transport::Ble)) => self.ble.set_mode("wifi")?,
            (Transport::Ble, Some(Transport::Wifi)) => self.wifi.set_mode("ble")?,
            (Transport::Ble, Some(Transport::Ble)) => self.ble.set_mode("ble")?,
            (Transport::Wifi, Some(Transport::Wifi)) => self.wifi.set_mode("wifi")?,
            (Transport::Wifi, None) => {
                if self.ble.set_mode("wifi").is_err() {
                    self.wifi.set_mode("wifi")?;
                }
            }
            (Transport::Ble, None) => {
                if self.wifi.set_mode("ble").is_err() {
                    self.ble.set_mode("ble")?;
                }
            }
        }
        self.last_status = None;
        Ok(())
    }

    pub fn save_device_wifi(&mut self, ssid: &str, password: &str) -> Result<(), Esp32Error> {
        match self.current_transport() {
            Some(Transport::Ble) => self.ble.configure_wifi(ssid, password)?,
            _ => self.wifi.configure_wifi(ssid, password)?,
        }
        self.last_status = None;
        Ok(())
    }

    pub fn stage_files(
        &mut self,
        mode: SendMode,
        visual_path: Option<PathBuf>,
        audio_path: Option<PathBuf>,
    ) -> Result<StagedJob, String> {
        if matches!(mode, SendMode::Av | SendMode::Video | SendMode::Mix) && visual_path.is_none() {
            return Err("A visual file is required for this mode".into());
        }
        if mode == SendMode::Sound && audio_path.is_none() && visual_path.is_none() {
            return Err("An audio file is required for sound mode".into());
        }

        let job_id = new_job_id();
        let job_dir = self.data_dir.join("staging").join(&job_id);
        fs::create_dir_all(&job_dir).map_err(|err| err.to_string())?;

        let visual_saved = if let Some(src) = visual_path.as_ref() {
            Some(copy_into(&job_dir, src)?)
        } else {
            None
        };

        let mut audio_saved = None;
        if mode == SendMode::Sound && audio_path.is_none() {
            audio_saved = visual_saved.clone();
        } else if let Some(src) = audio_path.as_ref() {
            let dest_name = src
                .file_name()
                .map(|n| n.to_string_lossy().into_owned())
                .unwrap_or_else(|| "audio.bin".into());
            let mut dest = job_dir.join(&dest_name);
            if visual_saved.as_ref() == Some(&dest) {
                dest = job_dir.join(format!("audio_{dest_name}"));
            }
            fs::copy(src, &dest).map_err(|err| err.to_string())?;
            audio_saved = Some(dest);
        }

        let visual_info = if let Some(path) = visual_saved.as_ref() {
            Some(probe_media(path, self.decoder.as_ref()).map_err(|err| err.to_string())?)
        } else {
            None
        };
        let audio_info = if let Some(path) = audio_saved.as_ref() {
            Some(probe_media(path, self.decoder.as_ref()).map_err(|err| err.to_string())?)
        } else {
            None
        };

        let preview_src = visual_saved.as_ref().or(audio_saved.as_ref());
        let preview_path = job_dir.join("preview.jpg");
        if let Some(src) = preview_src {
            extract_preview_jpeg(src, &preview_path, self.decoder.as_ref())
                .map_err(|err| err.to_string())?;
        }

        let title_src = visual_path
            .as_ref()
            .or(audio_path.as_ref())
            .and_then(|p| p.file_name())
            .map(|n| n.to_string_lossy().into_owned())
            .unwrap_or_else(|| "Untitled".into());
        let has_visual = visual_info
            .as_ref()
            .is_some_and(|info| matches!(info.kind, MediaKind::Video | MediaKind::Image))
            && mode != SendMode::Sound;
        let visual_kind = if has_visual {
            visual_info.as_ref().map(|info| match info.kind {
                MediaKind::Image => "image".to_string(),
                MediaKind::Video => "video".to_string(),
                MediaKind::Audio => "audio".to_string(),
            })
        } else {
            None
        };
        let has_audio = audio_info.as_ref().is_some_and(|info| info.has_audio)
            || visual_info
                .as_ref()
                .is_some_and(|info| info.has_audio && matches!(mode, SendMode::Av | SendMode::Mix))
            || mode == SendMode::Sound;
        let (duration_sec, source_width, source_height) = if let Some(info) = visual_info.as_ref() {
            (
                info.duration_sec,
                nonzero(info.width),
                nonzero(info.height),
            )
        } else if let Some(info) = audio_info.as_ref() {
            (info.duration_sec, None, None)
        } else {
            (0.0, None, None)
        };

        let job = StagedJob {
            job_id,
            mode,
            title: {
                let title = pretty_title(&title_src);
                if title.is_empty() {
                    file_stem(&title_src).to_string()
                } else {
                    title
                }
            },
            has_visual,
            visual_kind,
            has_audio,
            duration_sec,
            source_width,
            source_height,
            visual_path: visual_saved,
            audio_path: audio_saved,
            preview_path: Some(preview_path),
        };
        self.staged = Some(job.clone());
        self.prepared = None;
        Ok(job)
    }

    pub fn prepare_staged(&mut self, options: PrepareOptions) -> Result<PreparedMedia, String> {
        let job = self
            .staged
            .clone()
            .ok_or_else(|| "Nothing staged. Pick files first.".to_string())?;
        let status = self.probe_status();
        let width = status.screen_w.max(DEFAULT_SCREEN);
        let height = status.screen_h.max(DEFAULT_SCREEN);
        let usable = usable_bytes(status.fs_free, status.connected);
        let usable_kb = (usable / 1024).max(32) as usize;

        let include_sound = if job.mode == SendMode::Sound {
            true
        } else {
            options.include_sound && job.mode != SendMode::Video
        };
        let want_visual = job.visual_path.is_some() && job.mode != SendMode::Sound && job.has_visual;
        let want_audio = include_sound
            && (job.audio_path.is_some()
                || (matches!(job.mode, SendMode::Av | SendMode::Mix) && job.has_audio));

        let out_dir = self
            .data_dir
            .join("staging")
            .join(&job.job_id)
            .join("prepared");
        if out_dir.exists() {
            let _ = fs::remove_dir_all(&out_dir);
        }
        fs::create_dir_all(&out_dir).map_err(|err| err.to_string())?;

        let mut screen_name = None;
        let mut screen_path = None;
        let mut screen_label = None;
        let mut speaker_name = None;
        let mut speaker_path = None;
        let mut speaker_label = None;
        let mut total_bytes = 0u64;

        if want_visual {
            let visual_path = job
                .visual_path
                .as_ref()
                .ok_or_else(|| "Visual file missing".to_string())?;
            let visual_kind = job.visual_kind.as_deref().unwrap_or("video");
            if visual_kind == "image" {
                let prepared = process_image(
                    visual_path,
                    &out_dir,
                    width,
                    height,
                    options.fit_mode,
                    options.pan.to_pan_x(),
                    80,
                )
                .map_err(|err| err.to_string())?;
                screen_name = Some(prepared.filename);
                screen_path = Some(prepared.path);
                screen_label = Some("Screen: Image".into());
                total_bytes += prepared.bytes as u64;
            } else {
                let video_budget = if want_audio {
                    (usable_kb * 7 / 10).max(32)
                } else {
                    usable_kb
                };
                let prepared = process_video_to_evav(
                    visual_path,
                    &out_dir,
                    self.decoder.as_ref(),
                    width,
                    height,
                    options.fit_mode,
                    options.pan.to_pan_x(),
                    options.trim_start,
                    options.trim_end,
                    options.quality_preset,
                    video_budget.min(520),
                )
                .map_err(|err| err.to_string())?;
                screen_name = Some(prepared.filename);
                screen_path = Some(prepared.path);
                screen_label = Some("Screen: Video".into());
                total_bytes += prepared.bytes as u64;
            }
        }

        if want_audio {
            let source = job
                .audio_path
                .as_ref()
                .or(job.visual_path.as_ref())
                .ok_or_else(|| "No audio source available".to_string())?;
            let remaining_kb = usable_kb.saturating_sub((total_bytes / 1024) as usize).max(32);
            let prepared = process_audio_to_mp3(
                source,
                &out_dir,
                self.decoder.as_ref(),
                options.trim_start,
                options.trim_end,
                remaining_kb.min(280),
            )
            .map_err(|err| err.to_string())?;
            speaker_label = Some(
                if screen_name
                    .as_deref()
                    .is_some_and(|screen| file_stem(screen) == file_stem(&prepared.filename))
                {
                    "Speaker: Synced Sound".into()
                } else {
                    "Speaker: Music".into()
                },
            );
            speaker_name = Some(prepared.filename);
            speaker_path = Some(prepared.path);
            total_bytes += prepared.bytes as u64;
        }

        let prepared = PreparedMedia {
            screen_name,
            screen_path,
            screen_label,
            speaker_name,
            speaker_path,
            speaker_label,
            total_bytes,
            fits_device: total_bytes > 0 && total_bytes <= usable,
        };
        self.prepared = Some(prepared.clone());
        Ok(prepared)
    }

    pub fn send_prepared(
        &mut self,
        transport: Transport,
        on_progress: &dyn Fn(TransferProgress),
    ) -> Result<(), String> {
        let started = Instant::now();
        let title = self
            .staged
            .as_ref()
            .map(|job| job.title.clone())
            .unwrap_or_else(|| "Transfer".into());
        let mut total_bytes = 0u64;
        let mut last_sha = None;
        let mut last_percent = 0.0f32;

        let emit = |percent: f32, status: &str, message: String, kbps: f64, done: bool, ok: bool, error: Option<String>| {
            on_progress(TransferProgress {
                percent,
                status: status.into(),
                message,
                kbps,
                done,
                ok,
                error,
            });
        };

        let result = (|| -> Result<(), String> {
            let prepared = self
                .prepared
                .clone()
                .ok_or_else(|| "Nothing prepared to send. Run prepare first.".to_string())?;

            emit(
                4.0,
                "checking",
                "Checking EvaPulse storage…".into(),
                0.0,
                false,
                false,
                None,
            );
            last_percent = 4.0;

            let mut payloads: Vec<(String, Vec<u8>)> = Vec::new();
            if let (Some(name), Some(path)) = (prepared.speaker_name.clone(), prepared.speaker_path.clone())
            {
                let data = fs::read(&path).map_err(|_| format!("Prepared file missing: {}", path.display()))?;
                total_bytes += data.len() as u64;
                payloads.push((name, data));
            }
            if let (Some(name), Some(path)) = (prepared.screen_name.clone(), prepared.screen_path.clone())
            {
                let data = fs::read(&path).map_err(|_| format!("Prepared file missing: {}", path.display()))?;
                total_bytes += data.len() as u64;
                payloads.push((name, data));
            }
            if payloads.is_empty() {
                return Err("Nothing prepared to send. Run prepare first.".into());
            }

            let status = self.probe_status();
            let usable = usable_bytes(status.fs_free, status.connected);
            if total_bytes > usable {
                return Err(format!(
                    "This send needs {total_bytes} bytes. Only {usable} bytes are free after the 16 KB safety margin."
                ));
            }

            let mut uploaded = 0u64;
            for (name, data) in &payloads {
                let base = 10.0 + (uploaded as f32 / total_bytes.max(1) as f32) * 80.0;
                let size = data.len() as u64;
                let progress_name = name.clone();
                let progress = |percent: f32, kbps: f64| {
                    let overall = base + (percent / 100.0) * (80.0 * size as f32 / total_bytes.max(1) as f32);
                    on_progress(TransferProgress {
                        percent: overall.min(95.0),
                        status: "sending".into(),
                        message: format!("Sending {progress_name} · {kbps:.1} KB/s"),
                        kbps,
                        done: false,
                        ok: false,
                        error: None,
                    });
                };
                let report = match transport {
                    Transport::Ble => self
                        .ble
                        .upload_file(name, data, Some(&progress))
                        .map_err(|err| err.to_string())?,
                    Transport::Wifi => self
                        .wifi
                        .upload_file(name, data, Some(&progress))
                        .map_err(|err| err.to_string())?,
                };
                last_sha = Some(report.sha256);
                uploaded += size;
                last_percent = 10.0 + (uploaded as f32 / total_bytes.max(1) as f32) * 80.0;
                emit(
                    last_percent,
                    "sending",
                    format!("Verified {name}"),
                    report.kbps,
                    false,
                    false,
                    None,
                );
            }

            if let Some(screen_name) = prepared.screen_name.clone() {
                self.playing.screen_file = Some(screen_name.clone());
                self.playing.screen_kind = screen_kind_for_name(&screen_name);
                let _ = self.play_named(transport, &screen_name);
            }
            if let Some(speaker_name) = prepared.speaker_name.clone() {
                self.playing.speaker_file = Some(speaker_name.clone());
                self.playing.muted = false;
            }
            if let (Some(screen), Some(speaker)) =
                (prepared.screen_name.as_deref(), prepared.speaker_name.as_deref())
            {
                if file_stem(screen) == file_stem(speaker) {
                    self.playing.synced = true;
                }
            } else if prepared.speaker_name.is_some() && prepared.screen_name.is_none() {
                self.playing.synced = false;
            }
            self.playing.paused = false;
            refresh_playing_labels(&mut self.playing);
            self.last_status = None;
            Ok(())
        })();

        let elapsed = started.elapsed().as_secs_f64().max(0.001);
        let duration_sec = Some(elapsed);
        match result {
            Ok(()) => {
                let kbps = (total_bytes as f64 / 1024.0) / elapsed;
                let filename = self
                    .prepared
                    .as_ref()
                    .and_then(|p| p.screen_name.clone().or(p.speaker_name.clone()));
                self.logs.add_log(
                    title,
                    filename,
                    transport,
                    true,
                    Some(total_bytes),
                    duration_sec,
                    Some((kbps * 100.0).round() / 100.0),
                    "Sent & playing on EvaPulse",
                    100,
                    last_sha,
                );
                emit(
                    100.0,
                    "done",
                    "Sent & playing on EvaPulse!".into(),
                    kbps,
                    true,
                    true,
                    None,
                );
                Ok(())
            }
            Err(message) => {
                self.logs.add_log(
                    title,
                    None,
                    transport,
                    false,
                    Some(total_bytes),
                    duration_sec,
                    None,
                    message.clone(),
                    last_percent.round() as u8,
                    None,
                );
                emit(
                    last_percent,
                    "failed",
                    message.clone(),
                    0.0,
                    true,
                    false,
                    Some(message.clone()),
                );
                Err(message)
            }
        }
    }

    pub fn get_logs(&self) -> (Vec<TransferLogEntry>, RadioStatus, RadioStatus) {
        let stats = self.logs.stats();
        let (wifi_connected, ble_connected) = self
            .last_status
            .as_ref()
            .map(|status| (status.wifi.connected, status.ble.connected))
            .unwrap_or((false, false));
        (
            self.logs.list(),
            radio_status(
                wifi_connected,
                format!("http://{}", self.wifi.host()),
                stats.wifi_avg_kbps,
            ),
            radio_status(ble_connected, "EvaPulse-Sync".into(), stats.ble_avg_kbps),
        )
    }

    pub fn clear_logs(&self) {
        self.logs.clear();
    }

    pub fn staged_job(&self) -> Option<&StagedJob> {
        self.staged.as_ref()
    }

    pub fn prepared_media(&self) -> Option<&PreparedMedia> {
        self.prepared.as_ref()
    }

    fn current_transport(&mut self) -> Option<Transport> {
        if let Some(status) = self.last_status.as_ref() {
            if status.connected {
                return status.transport;
            }
        }
        let status = self.probe_status();
        if status.connected {
            status.transport
        } else {
            None
        }
    }

    fn play_on_device(&mut self, name: &str) -> Result<(), Esp32Error> {
        let transport = self.current_transport();
        self.play_named(transport.unwrap_or(Transport::Wifi), name)
    }

    fn play_named(&self, transport: Transport, name: &str) -> Result<(), Esp32Error> {
        let lower = name.to_ascii_lowercase();
        if !(lower.ends_with(".evav") || lower.ends_with(".jpg") || lower.ends_with(".jpeg")) {
            return Ok(());
        }
        match transport {
            Transport::Ble => self.ble.play_file(name),
            Transport::Wifi => self.wifi.play_file(name),
        }
    }

    fn delete_named(&self, transport: Option<Transport>, name: &str) -> Result<(), Esp32Error> {
        match transport {
            Some(Transport::Ble) => self.ble.delete_file(name),
            _ => self.wifi.delete_file(name),
        }
    }
}

fn radio_status(connected: bool, label: String, avg: Option<f64>) -> RadioStatus {
    RadioStatus {
        connected,
        label,
        avg_kbps: avg.filter(|value| *value > 0.0),
    }
}

fn usable_bytes(fs_free: u64, connected: bool) -> u64 {
    if connected {
        fs_free.saturating_sub(FS_SAFETY_MARGIN)
    } else {
        OFFLINE_USABLE_BYTES
    }
}

fn copy_into(dir: &Path, src: &Path) -> Result<PathBuf, String> {
    let name = src
        .file_name()
        .ok_or_else(|| format!("Invalid path {}", src.display()))?;
    let dest = dir.join(name);
    fs::copy(src, &dest).map_err(|err| err.to_string())?;
    Ok(dest)
}

fn new_job_id() -> String {
    let nanos = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_nanos())
        .unwrap_or(0);
    format!("{nanos:x}").chars().rev().take(12).collect()
}

fn nonzero(value: u32) -> Option<u32> {
    if value == 0 {
        None
    } else {
        Some(value)
    }
}
