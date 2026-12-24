//! Desktop Slint <-> [`AppController`] wiring.
//!
//! The 60 fps UI thread only posts typed [`UiCommand`] messages. A dedicated
//! worker owns HTTP polling, FFmpeg conversion, framing previews, and ESP32
//! transfers, then pushes snapshots back with [`slint::invoke_from_event_loop`].

use std::collections::HashSet;
use std::path::{Path, PathBuf};
use std::sync::mpsc::{self, Receiver, Sender};
use std::sync::{Arc, Mutex, OnceLock};
use std::thread;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

use evapulse_core::ble::NullBleTransport;
use evapulse_core::controller::AppController;
use evapulse_core::logs::{LogStore, Transport};
use evapulse_core::media::{
    extract_preview_jpeg, fit_rgb_image, probe_media, FfmpegVideoDecoder, FitMode, MediaKind,
    QualityPreset,
};
use evapulse_core::state::{
    DeviceStatus, LibraryFilter, LibraryItem, LibraryKind, LogFilter, PanChoice, PlaybackAction,
    PlaybackPatch, PrepareOptions, SendMode, TransferProgress,
};
use evapulse_ui::{LibraryRowData, MainWindow, TransferLogRowData};
use image::RgbImage;
use slint::{ComponentHandle, Image, ModelRc, SharedPixelBuffer, VecModel, Weak};

static COMMAND_TX: OnceLock<Sender<UiCommand>> = OnceLock::new();

/// Commands posted from Slint callbacks onto the background worker.
#[derive(Debug, Clone)]
pub enum UiCommand {
    Probe,
    TabChanged(i32),
    ToggleHost,
    SaveHost(String),
    SendMedia,
    VolumeChanged(i32),
    TogglePause,
    ToggleMute,
    SetSynced(bool),
    SetSendMode(i32),
    PickedVisual(PathBuf),
    PickedAudio(PathBuf),
    ChooseContinue,
    SetFitMode(i32),
    SetPan(i32),
    SetTrimOn(bool),
    TrimStart(f32),
    TrimEnd(f32),
    ToggleIncludeSound,
    SetQuality(i32),
    PrepareContinue,
    SendBack,
    SetSendTransport(String),
    StartSend,
    GoHome,
    SetLibraryFilter(i32),
    PlayBoth(String),
    PlayScreen(String),
    PlaySpeaker(String),
    DeleteItem(String),
    SetLibraryTransport(String),
    ToggleWifiSetup,
    SaveWifi(String, String),
    RequestClearAll,
    ConfirmClearAll,
    CancelClearAll,
    SetLogFilter(i32),
    ClearLogs,
    ToggleLog(String),
}

struct WorkerState {
    controller: AppController,
    decoder: FfmpegVideoDecoder,
    cache_dir: PathBuf,
    visual_path: Option<PathBuf>,
    audio_path: Option<PathBuf>,
    source_rgb: Option<RgbImage>,
    send_mode: SendMode,
    fit_mode: FitMode,
    pan: PanChoice,
    trim_on: bool,
    trim_start: f64,
    trim_end: f64,
    include_sound: bool,
    quality: QualityPreset,
    send_transport: Transport,
    library_filter: LibraryFilter,
    log_filter: LogFilter,
    library_items: Vec<LibraryItem>,
    expanded_logs: HashSet<String>,
    paused: bool,
    muted: bool,
    synced: bool,
    volume: u8,
    send_step: i32,
    screen_w: u32,
    screen_h: u32,
    busy: bool,
}

/// Bind every MainWindow callback and start the background worker.
pub fn attach(window: &MainWindow) {
    let (tx, rx) = mpsc::channel::<UiCommand>();
    let send_mode = Arc::new(Mutex::new(0i32));
    bind_callbacks(window, tx.clone(), send_mode);

    let ui_weak = window.as_weak();
    thread::Builder::new()
        .name("evapulse-desktop-worker".into())
        .spawn(move || worker_loop(rx, ui_weak))
        .expect("failed to spawn EvaPulse desktop worker thread");

    let _ = COMMAND_TX.set(tx.clone());
    let _ = tx.send(UiCommand::Probe);
}

/// Queue an initial (or follow-up) device status probe on the worker.
pub fn probe_device() {
    if let Some(tx) = COMMAND_TX.get() {
        let _ = tx.send(UiCommand::Probe);
    }
}

/// Local staging / log directory: `evapulse-mobile-data` under user data or temp.
pub fn desktop_data_dir() -> PathBuf {
    let base = std::env::var_os("LOCALAPPDATA")
        .or_else(|| std::env::var_os("XDG_DATA_HOME"))
        .map(PathBuf::from)
        .or_else(|| {
            std::env::var_os("HOME").map(|home| PathBuf::from(home).join(".local").join("share"))
        })
        .or_else(|| std::env::var_os("USERPROFILE").map(PathBuf::from))
        .unwrap_or_else(std::env::temp_dir);
    base.join("evapulse-mobile-data")
}

fn bind_callbacks(window: &MainWindow, tx: Sender<UiCommand>, send_mode: Arc<Mutex<i32>>) {
    let send = |cmd: UiCommand| {
        let tx = tx.clone();
        move || {
            let _ = tx.send(cmd.clone());
        }
    };

    window.on_tab_changed({
        let tx = tx.clone();
        move |tab| {
            let _ = tx.send(UiCommand::TabChanged(tab));
        }
    });
    window.on_toggle_host(send(UiCommand::ToggleHost));
    window.on_save_host({
        let tx = tx.clone();
        move |host| {
            let _ = tx.send(UiCommand::SaveHost(host.to_string()));
        }
    });
    window.on_send_media(send(UiCommand::SendMedia));
    window.on_change_screen(send(UiCommand::TabChanged(2)));
    window.on_change_sound(send(UiCommand::TabChanged(2)));
    window.on_volume_changed({
        let tx = tx.clone();
        move |volume| {
            let _ = tx.send(UiCommand::VolumeChanged(volume));
        }
    });
    window.on_toggle_pause(send(UiCommand::TogglePause));
    window.on_toggle_mute(send(UiCommand::ToggleMute));
    window.on_set_synced({
        let tx = tx.clone();
        move |synced| {
            let _ = tx.send(UiCommand::SetSynced(synced));
        }
    });
    window.on_set_send_mode({
        let tx = tx.clone();
        let send_mode = send_mode.clone();
        move |mode| {
            if let Ok(mut current) = send_mode.lock() {
                *current = mode;
            }
            let _ = tx.send(UiCommand::SetSendMode(mode));
        }
    });
    window.on_pick_visual({
        let tx = tx.clone();
        let send_mode = send_mode.clone();
        move || {
            let mode = send_mode.lock().map(|value| *value).unwrap_or(0);
            if let Some(path) = pick_visual_file(mode) {
                let _ = tx.send(UiCommand::PickedVisual(path));
            }
        }
    });
    window.on_pick_audio({
        let tx = tx.clone();
        move || {
            if let Some(path) = pick_audio_file() {
                let _ = tx.send(UiCommand::PickedAudio(path));
            }
        }
    });
    window.on_choose_continue(send(UiCommand::ChooseContinue));
    window.on_set_fit_mode({
        let tx = tx.clone();
        move |mode| {
            let _ = tx.send(UiCommand::SetFitMode(mode));
        }
    });
    window.on_set_pan({
        let tx = tx.clone();
        move |pan| {
            let _ = tx.send(UiCommand::SetPan(pan));
        }
    });
    window.on_set_trim_on({
        let tx = tx.clone();
        move |on| {
            let _ = tx.send(UiCommand::SetTrimOn(on));
        }
    });
    window.on_trim_start_changed({
        let tx = tx.clone();
        move |value| {
            let _ = tx.send(UiCommand::TrimStart(value));
        }
    });
    window.on_trim_end_changed({
        let tx = tx.clone();
        move |value| {
            let _ = tx.send(UiCommand::TrimEnd(value));
        }
    });
    window.on_toggle_include_sound(send(UiCommand::ToggleIncludeSound));
    window.on_set_quality({
        let tx = tx.clone();
        move |quality| {
            let _ = tx.send(UiCommand::SetQuality(quality));
        }
    });
    window.on_prepare_continue(send(UiCommand::PrepareContinue));
    window.on_send_back(send(UiCommand::SendBack));
    window.on_set_send_transport({
        let tx = tx.clone();
        move |transport| {
            let _ = tx.send(UiCommand::SetSendTransport(transport.to_string()));
        }
    });
    window.on_start_send(send(UiCommand::StartSend));
    window.on_go_home(send(UiCommand::GoHome));
    window.on_set_library_filter({
        let tx = tx.clone();
        move |filter| {
            let _ = tx.send(UiCommand::SetLibraryFilter(filter));
        }
    });
    window.on_play_both({
        let tx = tx.clone();
        move |id| {
            let _ = tx.send(UiCommand::PlayBoth(id.to_string()));
        }
    });
    window.on_play_screen({
        let tx = tx.clone();
        move |id| {
            let _ = tx.send(UiCommand::PlayScreen(id.to_string()));
        }
    });
    window.on_play_speaker({
        let tx = tx.clone();
        move |id| {
            let _ = tx.send(UiCommand::PlaySpeaker(id.to_string()));
        }
    });
    window.on_delete_item({
        let tx = tx.clone();
        move |id| {
            let _ = tx.send(UiCommand::DeleteItem(id.to_string()));
        }
    });
    window.on_set_library_transport({
        let tx = tx.clone();
        move |transport| {
            let _ = tx.send(UiCommand::SetLibraryTransport(transport.to_string()));
        }
    });
    window.on_toggle_wifi_setup(send(UiCommand::ToggleWifiSetup));
    window.on_save_wifi({
        let tx = tx.clone();
        move |ssid, password| {
            let _ = tx.send(UiCommand::SaveWifi(ssid.to_string(), password.to_string()));
        }
    });
    window.on_request_clear_all(send(UiCommand::RequestClearAll));
    window.on_confirm_clear_all(send(UiCommand::ConfirmClearAll));
    window.on_cancel_clear_all(send(UiCommand::CancelClearAll));
    window.on_set_log_filter({
        let tx = tx.clone();
        move |filter| {
            let _ = tx.send(UiCommand::SetLogFilter(filter));
        }
    });
    window.on_clear_logs(send(UiCommand::ClearLogs));
    window.on_toggle_log({
        let tx = tx.clone();
        move |id| {
            let _ = tx.send(UiCommand::ToggleLog(id.to_string()));
        }
    });
}

fn pick_visual_file(send_mode: i32) -> Option<PathBuf> {
    let mut dialog = rfd::FileDialog::new().set_title("Pick EvaPulse media");
    dialog = match send_mode {
        1 => dialog.add_filter("Video or GIF", &["mp4", "mov", "avi", "mkv", "webm", "m4v", "gif"]),
        2 => dialog.add_filter("Audio", &["mp3", "m4a", "wav", "ogg", "flac", "aac", "wma"]),
        3 => dialog.add_filter(
            "Image or video",
            &[
                "jpg", "jpeg", "png", "webp", "bmp", "gif", "mp4", "mov", "avi", "mkv", "webm",
                "m4v",
            ],
        ),
        _ => dialog.add_filter("Video", &["mp4", "mov", "avi", "mkv", "webm", "m4v"]),
    };
    dialog.pick_file()
}

fn pick_audio_file() -> Option<PathBuf> {
    rfd::FileDialog::new()
        .set_title("Pick EvaPulse audio")
        .add_filter("Audio", &["mp3", "m4a", "wav", "ogg", "flac", "aac", "wma"])
        .pick_file()
}

fn worker_loop(rx: Receiver<UiCommand>, ui: Weak<MainWindow>) {
    let data_dir = desktop_data_dir();
    let _ = std::fs::create_dir_all(&data_dir);
    let cache_dir = data_dir.join("cache");
    let _ = std::fs::create_dir_all(&cache_dir);

    let mut state = WorkerState {
        controller: AppController::new(
            data_dir,
            None,
            Box::new(NullBleTransport),
            Box::new(FfmpegVideoDecoder),
        ),
        decoder: FfmpegVideoDecoder,
        cache_dir,
        visual_path: None,
        audio_path: None,
        source_rgb: None,
        send_mode: SendMode::Av,
        fit_mode: FitMode::Crop,
        pan: PanChoice::Center,
        trim_on: false,
        trim_start: 0.0,
        trim_end: 0.0,
        include_sound: true,
        quality: QualityPreset::Auto,
        send_transport: Transport::Wifi,
        library_filter: LibraryFilter::All,
        log_filter: LogFilter::All,
        library_items: Vec::new(),
        expanded_logs: HashSet::new(),
        paused: false,
        muted: false,
        synced: true,
        volume: 62,
        send_step: 1,
        screen_w: 128,
        screen_h: 128,
        busy: false,
    };

    loop {
        match rx.recv_timeout(Duration::from_secs(4)) {
            Ok(cmd) => handle_command(&mut state, &ui, cmd),
            Err(mpsc::RecvTimeoutError::Timeout) => {
                if !state.busy {
                    handle_command(&mut state, &ui, UiCommand::Probe);
                }
            }
            Err(mpsc::RecvTimeoutError::Disconnected) => break,
        }
    }
}

fn handle_command(state: &mut WorkerState, ui: &Weak<MainWindow>, cmd: UiCommand) {
    match cmd {
        UiCommand::Probe | UiCommand::ToggleHost => {
            refresh_device(state, ui);
        }
        UiCommand::TabChanged(tab) => {
            if tab == 2 {
                state.library_items = state.controller.list_library();
                push_library(state, ui);
            } else if tab == 3 {
                push_logs(state, ui);
            } else {
                refresh_device(state, ui);
            }
        }
        UiCommand::SaveHost(host) => {
            state.controller.set_host(&clean_host(&host));
            refresh_device(state, ui);
            invoke_ui(ui, |ui| ui.set_host_open(false));
        }
        UiCommand::SendMedia => {
            state.send_step = 1;
            invoke_ui(ui, |ui| {
                ui.set_current_tab(1);
                ui.set_send_step(1);
                ui.set_error_text("".into());
            });
        }
        UiCommand::VolumeChanged(volume) => {
            state.volume = volume.clamp(0, 100) as u8;
            let status = state.controller.apply_playback(PlaybackPatch {
                volume: Some(state.volume),
                muted: Some(state.volume == 0),
                ..PlaybackPatch::default()
            });
            apply_status(state, ui, &status);
        }
        UiCommand::TogglePause => {
            state.paused = !state.paused;
            let status = state.controller.apply_playback(PlaybackPatch {
                paused: Some(state.paused),
                ..PlaybackPatch::default()
            });
            apply_status(state, ui, &status);
        }
        UiCommand::ToggleMute => {
            state.muted = !state.muted;
            let status = state.controller.apply_playback(PlaybackPatch {
                muted: Some(state.muted),
                ..PlaybackPatch::default()
            });
            apply_status(state, ui, &status);
        }
        UiCommand::SetSynced(synced) => {
            state.synced = synced;
            let status = state.controller.apply_playback(PlaybackPatch {
                synced: Some(synced),
                ..PlaybackPatch::default()
            });
            apply_status(state, ui, &status);
        }
        UiCommand::SetSendMode(mode) => {
            state.send_mode = send_mode_from_int(mode);
            state.visual_path = None;
            state.audio_path = None;
            state.source_rgb = None;
            state.include_sound = !matches!(state.send_mode, SendMode::Video);
            let has_visual = !matches!(state.send_mode, SendMode::Sound);
            let include_sound = state.include_sound;
            invoke_ui(ui, move |ui| {
                ui.set_send_mode(mode);
                ui.set_has_visual(has_visual);
                ui.set_include_sound(include_sound);
                ui.set_visual_file_name("".into());
                ui.set_audio_file_name("".into());
                ui.set_has_source_preview(false);
                ui.set_has_device_preview(false);
                ui.set_error_text("".into());
            });
        }
        UiCommand::PickedVisual(path) => {
            if matches!(state.send_mode, SendMode::Sound) {
                state.audio_path = Some(path.clone());
                let name = file_name(&path);
                invoke_ui(ui, move |ui| ui.set_audio_file_name(name.into()));
            } else {
                state.visual_path = Some(path.clone());
                if matches!(state.send_mode, SendMode::Av) {
                    state.audio_path = Some(path.clone());
                }
                let name = file_name(&path);
                invoke_ui(ui, move |ui| ui.set_visual_file_name(name.into()));
            }
        }
        UiCommand::PickedAudio(path) => {
            state.audio_path = Some(path.clone());
            let name = file_name(&path);
            invoke_ui(ui, move |ui| ui.set_audio_file_name(name.into()));
        }
        UiCommand::ChooseContinue => choose_continue(state, ui),
        UiCommand::SetFitMode(mode) => {
            state.fit_mode = if mode == 1 {
                FitMode::Letterbox
            } else {
                FitMode::Crop
            };
            refresh_device_preview(state, ui);
        }
        UiCommand::SetPan(pan) => {
            state.pan = match pan {
                0 => PanChoice::Left,
                2 => PanChoice::Right,
                _ => PanChoice::Center,
            };
            refresh_device_preview(state, ui);
        }
        UiCommand::SetTrimOn(on) => state.trim_on = on,
        UiCommand::TrimStart(value) => state.trim_start = value as f64,
        UiCommand::TrimEnd(value) => state.trim_end = value as f64,
        UiCommand::ToggleIncludeSound => {
            if !matches!(state.send_mode, SendMode::Video | SendMode::Sound) {
                state.include_sound = !state.include_sound;
            }
        }
        UiCommand::SetQuality(quality) => {
            state.quality = match quality {
                1 => QualityPreset::Smoother,
                2 => QualityPreset::Sharper,
                _ => QualityPreset::Auto,
            };
        }
        UiCommand::PrepareContinue => prepare_continue(state, ui),
        UiCommand::SendBack => {
            state.send_step = (state.send_step - 1).max(1);
            let step = state.send_step;
            invoke_ui(ui, move |ui| {
                ui.set_send_step(step);
                ui.set_error_text("".into());
            });
        }
        UiCommand::SetSendTransport(transport) => {
            state.send_transport = parse_transport(&transport);
        }
        UiCommand::StartSend => start_send(state, ui),
        UiCommand::GoHome => {
            state.send_step = 1;
            invoke_ui(ui, |ui| {
                ui.set_current_tab(0);
                ui.set_send_step(1);
                ui.set_transfer_sent(false);
                ui.set_transfer_busy(false);
                ui.set_transfer_percent(0.0);
            });
            refresh_device(state, ui);
        }
        UiCommand::SetLibraryFilter(filter) => {
            state.library_filter = match filter {
                1 => LibraryFilter::Video,
                2 => LibraryFilter::Image,
                3 => LibraryFilter::Sound,
                _ => LibraryFilter::All,
            };
            push_library(state, ui);
        }
        UiCommand::PlayBoth(id) => play_item(state, ui, &id, PlaybackAction::Both),
        UiCommand::PlayScreen(id) => play_item(state, ui, &id, PlaybackAction::Screen),
        UiCommand::PlaySpeaker(id) => play_item(state, ui, &id, PlaybackAction::Speaker),
        UiCommand::DeleteItem(id) => delete_item(state, ui, &id),
        UiCommand::SetLibraryTransport(transport) => {
            let mode = parse_transport(&transport);
            if let Err(err) = state.controller.switch_radio_mode(mode) {
                set_error(ui, err.to_string());
            }
            refresh_device(state, ui);
        }
        UiCommand::ToggleWifiSetup | UiCommand::RequestClearAll | UiCommand::CancelClearAll => {}
        UiCommand::SaveWifi(ssid, password) => {
            if let Err(err) = state.controller.save_device_wifi(&ssid, &password) {
                set_error(ui, err.to_string());
            } else {
                invoke_ui(ui, |ui| ui.set_wifi_setup_open(false));
            }
        }
        UiCommand::ConfirmClearAll => {
            if let Err(err) = state.controller.clear_device_files() {
                set_error(ui, err.to_string());
            }
            invoke_ui(ui, |ui| ui.set_clear_confirm(false));
            refresh_device(state, ui);
        }
        UiCommand::SetLogFilter(filter) => {
            state.log_filter = match filter {
                1 => LogFilter::Wifi,
                2 => LogFilter::Ble,
                _ => LogFilter::All,
            };
            push_logs(state, ui);
        }
        UiCommand::ClearLogs => {
            state.controller.clear_logs();
            push_logs(state, ui);
        }
        UiCommand::ToggleLog(id) => {
            if !state.expanded_logs.insert(id.clone()) {
                state.expanded_logs.remove(&id);
            }
            push_logs(state, ui);
        }
    }
}

fn choose_continue(state: &mut WorkerState, ui: &Weak<MainWindow>) {
    state.busy = true;
    invoke_ui(ui, |ui| {
        ui.set_busy(true);
        ui.set_error_text("".into());
    });
    match state.controller.stage_files(
        state.send_mode,
        state.visual_path.clone(),
        state.audio_path.clone(),
    ) {
        Ok(job) => {
            state.trim_end = job.duration_sec;
            state.trim_start = 0.0;
            state.trim_on = false;
            state.include_sound = job.has_audio && state.send_mode != SendMode::Video;
            if state.send_mode == SendMode::Sound {
                state.include_sound = true;
            }
            let aspect = match (job.source_width, job.source_height) {
                (Some(w), Some(h)) if h > 0 => w as f32 / h as f32,
                _ => 1.777,
            };
            let duration = job.duration_sec as f32;
            let has_visual = job.has_visual;
            let include_sound = state.include_sound;
            let title = job.title.clone();
            invoke_ui(ui, move |ui| {
                ui.set_busy(false);
                ui.set_send_step(2);
                ui.set_has_visual(has_visual);
                ui.set_duration_sec(duration);
                ui.set_trim_start(0.0);
                ui.set_trim_end(duration);
                ui.set_trim_on(false);
                ui.set_include_sound(include_sound);
                ui.set_source_aspect(aspect);
                ui.set_send_title(title.into());
                ui.set_transfer_percent(0.0);
                ui.set_transfer_sent(false);
                ui.set_transfer_busy(false);
            });
            if let Some(path) = job.preview_path.as_ref() {
                if let Some(rgb) = load_rgb(path) {
                    state.source_rgb = Some(rgb.clone());
                    if let Some(buffer) = rgb_to_buffer(&rgb) {
                        invoke_ui(ui, move |ui| {
                            let image = Image::from_rgb8(buffer);
                            ui.set_source_preview(image.clone());
                            ui.set_has_source_preview(true);
                            ui.set_send_thumb(image);
                            ui.set_has_send_thumb(true);
                        });
                    }
                }
            }
            state.send_step = 2;
            refresh_device_preview(state, ui);
        }
        Err(err) => {
            invoke_ui(ui, |ui| ui.set_busy(false));
            set_error(ui, err);
        }
    }
    state.busy = false;
}

fn prepare_continue(state: &mut WorkerState, ui: &Weak<MainWindow>) {
    state.busy = true;
    invoke_ui(ui, |ui| {
        ui.set_preparing(true);
        ui.set_error_text("".into());
    });
    let options = PrepareOptions {
        fit_mode: state.fit_mode,
        pan: state.pan,
        trim_start: if state.trim_on { state.trim_start } else { 0.0 },
        trim_end: if state.trim_on {
            Some(state.trim_end)
        } else {
            None
        },
        include_sound: state.include_sound && !matches!(state.send_mode, SendMode::Video),
        quality_preset: state.quality,
    };
    match state.controller.prepare_staged(options) {
        Ok(prepared) => {
            if !prepared.fits_device {
                invoke_ui(ui, |ui| ui.set_preparing(false));
                set_error(
                    ui,
                    "This send is a bit large for EvaPulse. Try a shorter trim or a simpler optimize setting.".into(),
                );
            } else {
                let screen = prepared
                    .screen_label
                    .clone()
                    .unwrap_or_else(|| "Screen unchanged".into());
                let speaker = prepared
                    .speaker_label
                    .clone()
                    .unwrap_or_else(|| "No Sound".into());
                invoke_ui(ui, move |ui| {
                    ui.set_preparing(false);
                    ui.set_send_step(3);
                    ui.set_screen_pill(screen.into());
                    ui.set_speaker_pill(speaker.into());
                    ui.set_transfer_percent(0.0);
                    ui.set_transfer_sent(false);
                    ui.set_transfer_busy(false);
                });
                state.send_step = 3;
            }
        }
        Err(err) => {
            invoke_ui(ui, |ui| ui.set_preparing(false));
            set_error(ui, err);
        }
    }
    state.busy = false;
}

fn start_send(state: &mut WorkerState, ui: &Weak<MainWindow>) {
    state.busy = true;
    invoke_ui(ui, |ui| {
        ui.set_transfer_busy(true);
        ui.set_transfer_sent(false);
        ui.set_transfer_percent(0.0);
        ui.set_error_text("".into());
    });
    let ui_progress = ui.clone();
    let result = state
        .controller
        .send_prepared(state.send_transport, &|progress: TransferProgress| {
            let percent = progress.percent;
            let done = progress.done;
            let ok = progress.ok;
            let error = progress.error.clone();
            invoke_ui(&ui_progress, move |ui| {
                ui.set_transfer_percent(percent);
                if done {
                    ui.set_transfer_busy(false);
                    ui.set_transfer_sent(ok);
                    if let Some(err) = error {
                        ui.set_error_text(err.into());
                    }
                }
            });
        });
    if let Err(err) = result {
        invoke_ui(ui, |ui| ui.set_transfer_busy(false));
        set_error(ui, err);
    }
    refresh_device(state, ui);
    push_logs(state, ui);
    state.busy = false;
}

fn play_item(state: &mut WorkerState, ui: &Weak<MainWindow>, id: &str, action: PlaybackAction) {
    let Some(item) = state
        .library_items
        .iter()
        .find(|item| item.id == id)
        .cloned()
    else {
        set_error(ui, "That library item is no longer available".into());
        return;
    };
    let patch = match action {
        PlaybackAction::Both | PlaybackAction::Play => PlaybackPatch {
            action: Some(PlaybackAction::Both),
            screen_file: Some(item.screen_file.clone()),
            speaker_file: Some(item.speaker_file.clone()),
            synced: Some(true),
            ..PlaybackPatch::default()
        },
        PlaybackAction::Screen => PlaybackPatch {
            action: Some(PlaybackAction::Screen),
            screen_file: Some(item.screen_file.clone()),
            synced: Some(false),
            ..PlaybackPatch::default()
        },
        PlaybackAction::Speaker => PlaybackPatch {
            action: Some(PlaybackAction::Speaker),
            speaker_file: Some(item.speaker_file.clone()),
            synced: Some(false),
            ..PlaybackPatch::default()
        },
    };
    let status = state.controller.apply_playback(patch);
    apply_status(state, ui, &status);
    state.library_items = state.controller.list_library();
    push_library(state, ui);
}

fn delete_item(state: &mut WorkerState, ui: &Weak<MainWindow>, id: &str) {
    let Some(item) = state
        .library_items
        .iter()
        .find(|item| item.id == id)
        .cloned()
    else {
        return;
    };
    if let Err(err) = state.controller.delete_library_item(&item) {
        set_error(ui, err.to_string());
    }
    refresh_device(state, ui);
}

fn refresh_device(state: &mut WorkerState, ui: &Weak<MainWindow>) {
    let status = state.controller.probe_status();
    apply_status(state, ui, &status);
    state.library_items = state.controller.list_library();
    push_library(state, ui);
    push_logs(state, ui);
}

fn apply_status(state: &mut WorkerState, ui: &Weak<MainWindow>, status: &DeviceStatus) {
    state.paused = status.playing.paused;
    state.muted = status.playing.muted;
    state.synced = status.playing.synced;
    state.volume = status.playing.volume;
    state.screen_w = u32::from(status.screen_w.max(128));
    state.screen_h = u32::from(status.screen_h.max(128));
    push_status(ui, status);
}

fn push_status(ui: &Weak<MainWindow>, status: &DeviceStatus) {
    let connected = status.connected;
    let transport = match status.transport {
        Some(Transport::Ble) => "ble",
        _ => "wifi",
    }
    .to_string();
    let host = status.host.clone();
    let screen_title = status
        .playing
        .screen_title
        .clone()
        .unwrap_or_else(|| "Nothing playing".into());
    let screen_kind = match status.playing.screen_kind.as_deref() {
        Some("video") => "Video",
        Some("image") => "Image",
        _ => "Nothing playing",
    }
    .to_string();
    let speaker_status = if status.playing.speaker_status.is_empty() {
        "Muted".into()
    } else {
        status.playing.speaker_status.clone()
    };
    let volume = status.playing.volume as i32;
    let paused = status.playing.paused;
    let muted = status.playing.muted;
    let synced = status.playing.synced;
    let wifi_connected = status.wifi.connected;
    let ble_connected = status.ble.connected;
    let wifi_label = if status.wifi.label.is_empty() {
        format!("http://{}", status.host)
    } else {
        status.wifi.label.clone()
    };
    let ble_label = if status.ble.label.is_empty() {
        "EvaPulse-Sync".into()
    } else {
        status.ble.label.clone()
    };
    let wifi_avg = avg_label(status.wifi.avg_kbps);
    let ble_avg = avg_label(status.ble.avg_kbps);
    let library_transport = transport.clone();
    invoke_ui(ui, move |ui| {
        ui.set_connected(connected);
        ui.set_transport(transport.into());
        ui.set_host_draft(host.into());
        ui.set_screen_title(screen_title.into());
        ui.set_screen_kind(screen_kind.into());
        ui.set_speaker_status(speaker_status.into());
        ui.set_volume(volume);
        ui.set_paused(paused);
        ui.set_muted(muted);
        ui.set_synced(synced);
        ui.set_wifi_connected(wifi_connected);
        ui.set_ble_connected(ble_connected);
        ui.set_wifi_label(wifi_label.into());
        ui.set_ble_label(ble_label.into());
        ui.set_wifi_avg_label(wifi_avg.into());
        ui.set_ble_avg_label(ble_avg.into());
        ui.set_library_transport(library_transport.into());
    });
}

fn push_library(state: &WorkerState, ui: &Weak<MainWindow>) {
    let rows: Vec<LibraryRowData> = state
        .library_items
        .iter()
        .filter(|item| library_matches(item, state.library_filter))
        .map(|item| LibraryRowData {
            id: item.id.clone().into(),
            title: item.title.clone().into(),
            kind: library_kind_key(item.kind).into(),
            kind_label: library_kind_label(item.kind).into(),
            on_screen: item.on_screen,
            on_speaker: item.on_speaker,
        })
        .collect();
    invoke_ui(ui, move |ui| {
        ui.set_library_rows(ModelRc::new(VecModel::from(rows)));
    });
}

fn push_logs(state: &WorkerState, ui: &Weak<MainWindow>) {
    let (entries, wifi, ble) = state.controller.get_logs();
    let rows: Vec<TransferLogRowData> = entries
        .into_iter()
        .filter(|entry| match state.log_filter {
            LogFilter::All => true,
            LogFilter::Wifi => entry.transport == Transport::Wifi,
            LogFilter::Ble => entry.transport == Transport::Ble,
        })
        .map(|entry| {
            let stats = format!(
                "{} · {} · {}",
                LogStore::format_bytes(entry.bytes),
                entry
                    .duration_sec
                    .map(LogStore::format_clock)
                    .unwrap_or_else(|| "—".into()),
                entry
                    .kbps
                    .map(|kbps| format!("{kbps:.1} KB/s"))
                    .unwrap_or_else(|| "—".into())
            );
            TransferLogRowData {
                id: entry.id.clone().into(),
                title: entry.title.into(),
                transport: match entry.transport {
                    Transport::Wifi => "wifi",
                    Transport::Ble => "ble",
                }
                .into(),
                ok: entry.ok,
                time_label: format_unix_clock(entry.timestamp_unix).into(),
                stats_line: stats.into(),
                speed_percent: entry.percent as f32,
                detail: entry.detail.into(),
                expanded: state.expanded_logs.contains(&entry.id),
            }
        })
        .collect();
    let wifi_avg = avg_label(wifi.avg_kbps);
    let ble_avg = avg_label(ble.avg_kbps);
    invoke_ui(ui, move |ui| {
        ui.set_log_rows(ModelRc::new(VecModel::from(rows)));
        ui.set_wifi_avg_label(wifi_avg.into());
        ui.set_ble_avg_label(ble_avg.into());
    });
}

fn refresh_device_preview(state: &mut WorkerState, ui: &Weak<MainWindow>) {
    if state.source_rgb.is_none() {
        if let Some(path) = state.visual_path.clone() {
            if let Ok(probe) = probe_media(&path, &state.decoder) {
                if probe.kind != MediaKind::Audio {
                    let preview_path = state.cache_dir.join("device_preview.jpg");
                    if extract_preview_jpeg(&path, &preview_path, &state.decoder).is_ok() {
                        state.source_rgb = load_rgb(&preview_path);
                    }
                }
            }
        }
    }
    let Some(rgb) = state.source_rgb.as_ref() else {
        invoke_ui(ui, |ui| ui.set_has_device_preview(false));
        return;
    };
    let fitted = fit_rgb_image(
        rgb,
        state.screen_w.max(1),
        state.screen_h.max(1),
        state.fit_mode,
        state.pan.to_pan_x(),
    );
    if let Some(buffer) = rgb_to_buffer(&fitted) {
        invoke_ui(ui, move |ui| {
            ui.set_device_preview(Image::from_rgb8(buffer));
            ui.set_has_device_preview(true);
        });
    }
}

fn load_rgb(path: &Path) -> Option<RgbImage> {
    image::open(path).ok().map(|img| img.to_rgb8())
}

fn rgb_to_buffer(img: &RgbImage) -> Option<SharedPixelBuffer<slint::Rgb8Pixel>> {
    if img.width() == 0 || img.height() == 0 {
        return None;
    }
    let mut buffer = SharedPixelBuffer::<slint::Rgb8Pixel>::new(img.width(), img.height());
    let dest = buffer.make_mut_bytes();
    if dest.len() != img.as_raw().len() {
        return None;
    }
    dest.copy_from_slice(img.as_raw());
    Some(buffer)
}

fn invoke_ui(ui: &Weak<MainWindow>, f: impl FnOnce(MainWindow) + Send + 'static) {
    let weak = ui.clone();
    let slot = Arc::new(Mutex::new(Some(f)));
    let try_invoke = {
        let weak = weak.clone();
        let slot = slot.clone();
        move || {
            let weak = weak.clone();
            let slot = slot.clone();
            slint::invoke_from_event_loop(move || {
                if let Some(ui) = weak.upgrade() {
                    if let Ok(mut guard) = slot.lock() {
                        if let Some(apply) = guard.take() {
                            apply(ui);
                        }
                    }
                }
            })
        }
    };
    if try_invoke().is_err() {
        thread::spawn(move || {
            for _ in 0..100 {
                thread::sleep(Duration::from_millis(20));
                if try_invoke().is_ok() {
                    break;
                }
            }
        });
    }
}

fn set_error(ui: &Weak<MainWindow>, message: String) {
    invoke_ui(ui, move |ui| ui.set_error_text(message.into()));
}

fn send_mode_from_int(mode: i32) -> SendMode {
    match mode {
        1 => SendMode::Video,
        2 => SendMode::Sound,
        3 => SendMode::Mix,
        _ => SendMode::Av,
    }
}

fn parse_transport(value: &str) -> Transport {
    if value.eq_ignore_ascii_case("ble") || value.eq_ignore_ascii_case("bluetooth") {
        Transport::Ble
    } else {
        Transport::Wifi
    }
}

fn library_matches(item: &LibraryItem, filter: LibraryFilter) -> bool {
    match filter {
        LibraryFilter::All => true,
        LibraryFilter::Video => matches!(item.kind, LibraryKind::Video | LibraryKind::VideoSound),
        LibraryFilter::Image => item.kind == LibraryKind::Image,
        LibraryFilter::Sound => item.kind == LibraryKind::Sound,
    }
}

fn library_kind_key(kind: LibraryKind) -> &'static str {
    match kind {
        LibraryKind::VideoSound => "video_sound",
        LibraryKind::Video => "video",
        LibraryKind::Image => "image",
        LibraryKind::Sound => "sound",
    }
}

fn library_kind_label(kind: LibraryKind) -> &'static str {
    match kind {
        LibraryKind::VideoSound => "Video + Sound",
        LibraryKind::Video => "Video",
        LibraryKind::Image => "Image",
        LibraryKind::Sound => "Sound",
    }
}

fn file_name(path: &Path) -> String {
    path.file_name()
        .and_then(|name| name.to_str())
        .unwrap_or("picked")
        .to_string()
}

fn clean_host(host: &str) -> String {
    let cleaned = host
        .trim()
        .trim_start_matches("http://")
        .trim_start_matches("https://")
        .trim_end_matches('/')
        .to_string();
    if cleaned.is_empty() {
        "evapulse.local".into()
    } else {
        cleaned
    }
}

fn avg_label(avg: Option<f64>) -> String {
    match avg {
        Some(kbps) => format!("{kbps:.0} KB/s"),
        None => "—".into(),
    }
}

fn format_unix_clock(timestamp_unix: u64) -> String {
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(timestamp_unix);
    let secs = timestamp_unix.min(now);
    let tod = secs % 86_400;
    let h = tod / 3600;
    let m = (tod % 3600) / 60;
    format!("{h:02}:{m:02}")
}
