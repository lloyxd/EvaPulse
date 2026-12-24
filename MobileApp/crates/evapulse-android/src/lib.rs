//! Android native cdylib for the EvaPulse companion.
//!
//! On device this crate exports [`android_main`], initializes Slint, and wires
//! BLE / media / SAF / mDNS through JNI. Host `cargo check` builds a stub so
//! the workspace still type-checks on Windows.

#![allow(clippy::needless_return)]

#[cfg(target_os = "android")]
mod android_ble;
#[cfg(target_os = "android")]
mod android_media;
#[cfg(target_os = "android")]
mod jni_bridge;

#[cfg(target_os = "android")]
mod android_runtime {
    use std::collections::HashSet;
    use std::path::{Path, PathBuf};
    use std::sync::mpsc::{self, Receiver, Sender};
    use std::thread;
    use std::time::{Duration, SystemTime, UNIX_EPOCH};

    use evapulse_core::controller::AppController;
    use evapulse_core::logs::{LogStore, Transport};
    use evapulse_core::media::{extract_preview_jpeg, probe_media, FitMode, QualityPreset};
    use evapulse_core::state::{
        LibraryFilter, LibraryItem, LibraryKind, LogFilter, PanChoice, PlaybackAction, PlaybackPatch,
        PrepareOptions, SendMode, TransferProgress,
    };
    use evapulse_ui::{LibraryRowData, MainWindow, TransferLogRowData};
    use slint::{ComponentHandle, Image, ModelRc, Rgb8Pixel, SharedPixelBuffer, VecModel, Weak};

    use crate::android_ble::AndroidBleTransport;
    use crate::android_media::AndroidMediaDecoder;
    use crate::jni_bridge;

    #[derive(Clone)]
    enum UiCommand {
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
        PickVisual,
        PickAudio,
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
        Shutdown,
    }

    struct WorkerState {
        controller: AppController,
        cache_dir: PathBuf,
        visual_path: Option<PathBuf>,
        audio_path: Option<PathBuf>,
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
    }

    /// Slint Android entry point. NativeActivity loads `libevapulse_android.so`.
    #[no_mangle]
    pub fn android_main(app: slint::android::AndroidApp) {
        jni_bridge::init(app.clone());
        slint::android::init(app).expect("failed to initialize the Slint Android backend");

        let files_dir = jni_bridge::get_files_dir();
        let cache_dir = jni_bridge::get_cache_dir();
        let _ = std::fs::create_dir_all(&files_dir);
        let _ = std::fs::create_dir_all(&cache_dir);

        let ui = MainWindow::new().expect("failed to create EvaPulse MainWindow");
        apply_insets(&ui);

        let (tx, rx) = mpsc::channel::<UiCommand>();
        bind_callbacks(&ui, tx.clone());

        let ui_weak = ui.as_weak();
        thread::Builder::new()
            .name("evapulse-worker".into())
            .spawn(move || worker_loop(rx, ui_weak, files_dir, cache_dir))
            .expect("failed to spawn EvaPulse worker thread");

        let _ = tx.send(UiCommand::Probe);
        ui.run().expect("Slint event loop failed");
        let _ = tx.send(UiCommand::Shutdown);
    }

    fn apply_insets(ui: &MainWindow) {
        let (top, bottom) = jni_bridge::get_system_insets_dp();
        ui.set_top_inset(top);
        ui.set_bottom_inset(bottom);
    }

    fn bind_callbacks(ui: &MainWindow, tx: Sender<UiCommand>) {
        let send = |cmd: UiCommand| {
            let tx = tx.clone();
            move || {
                let _ = tx.send(cmd.clone());
            }
        };

        ui.on_tab_changed({
            let tx = tx.clone();
            move |tab| {
                let _ = tx.send(UiCommand::TabChanged(tab));
            }
        });
        ui.on_toggle_host(send(UiCommand::ToggleHost));
        ui.on_save_host({
            let tx = tx.clone();
            move |host| {
                let _ = tx.send(UiCommand::SaveHost(host.to_string()));
            }
        });
        ui.on_send_media(send(UiCommand::SendMedia));
        ui.on_change_screen(send(UiCommand::TabChanged(2)));
        ui.on_change_sound(send(UiCommand::TabChanged(2)));
        ui.on_volume_changed({
            let tx = tx.clone();
            move |volume| {
                let _ = tx.send(UiCommand::VolumeChanged(volume));
            }
        });
        ui.on_toggle_pause(send(UiCommand::TogglePause));
        ui.on_toggle_mute(send(UiCommand::ToggleMute));
        ui.on_set_synced({
            let tx = tx.clone();
            move |synced| {
                let _ = tx.send(UiCommand::SetSynced(synced));
            }
        });
        ui.on_set_send_mode({
            let tx = tx.clone();
            move |mode| {
                let _ = tx.send(UiCommand::SetSendMode(mode));
            }
        });
        ui.on_pick_visual(send(UiCommand::PickVisual));
        ui.on_pick_audio(send(UiCommand::PickAudio));
        ui.on_choose_continue(send(UiCommand::ChooseContinue));
        ui.on_set_fit_mode({
            let tx = tx.clone();
            move |mode| {
                let _ = tx.send(UiCommand::SetFitMode(mode));
            }
        });
        ui.on_set_pan({
            let tx = tx.clone();
            move |pan| {
                let _ = tx.send(UiCommand::SetPan(pan));
            }
        });
        ui.on_set_trim_on({
            let tx = tx.clone();
            move |on| {
                let _ = tx.send(UiCommand::SetTrimOn(on));
            }
        });
        ui.on_trim_start_changed({
            let tx = tx.clone();
            move |value| {
                let _ = tx.send(UiCommand::TrimStart(value));
            }
        });
        ui.on_trim_end_changed({
            let tx = tx.clone();
            move |value| {
                let _ = tx.send(UiCommand::TrimEnd(value));
            }
        });
        ui.on_toggle_include_sound(send(UiCommand::ToggleIncludeSound));
        ui.on_set_quality({
            let tx = tx.clone();
            move |quality| {
                let _ = tx.send(UiCommand::SetQuality(quality));
            }
        });
        ui.on_prepare_continue(send(UiCommand::PrepareContinue));
        ui.on_send_back(send(UiCommand::SendBack));
        ui.on_set_send_transport({
            let tx = tx.clone();
            move |transport| {
                let _ = tx.send(UiCommand::SetSendTransport(transport.to_string()));
            }
        });
        ui.on_start_send(send(UiCommand::StartSend));
        ui.on_go_home(send(UiCommand::GoHome));
        ui.on_set_library_filter({
            let tx = tx.clone();
            move |filter| {
                let _ = tx.send(UiCommand::SetLibraryFilter(filter));
            }
        });
        ui.on_play_both({
            let tx = tx.clone();
            move |id| {
                let _ = tx.send(UiCommand::PlayBoth(id.to_string()));
            }
        });
        ui.on_play_screen({
            let tx = tx.clone();
            move |id| {
                let _ = tx.send(UiCommand::PlayScreen(id.to_string()));
            }
        });
        ui.on_play_speaker({
            let tx = tx.clone();
            move |id| {
                let _ = tx.send(UiCommand::PlaySpeaker(id.to_string()));
            }
        });
        ui.on_delete_item({
            let tx = tx.clone();
            move |id| {
                let _ = tx.send(UiCommand::DeleteItem(id.to_string()));
            }
        });
        ui.on_set_library_transport({
            let tx = tx.clone();
            move |transport| {
                let _ = tx.send(UiCommand::SetLibraryTransport(transport.to_string()));
            }
        });
        ui.on_toggle_wifi_setup(send(UiCommand::ToggleWifiSetup));
        ui.on_save_wifi({
            let tx = tx.clone();
            move |ssid, password| {
                let _ = tx.send(UiCommand::SaveWifi(ssid.to_string(), password.to_string()));
            }
        });
        ui.on_request_clear_all(send(UiCommand::RequestClearAll));
        ui.on_confirm_clear_all(send(UiCommand::ConfirmClearAll));
        ui.on_cancel_clear_all(send(UiCommand::CancelClearAll));
        ui.on_set_log_filter({
            let tx = tx.clone();
            move |filter| {
                let _ = tx.send(UiCommand::SetLogFilter(filter));
            }
        });
        ui.on_clear_logs(send(UiCommand::ClearLogs));
        ui.on_toggle_log({
            let tx = tx.clone();
            move |id| {
                let _ = tx.send(UiCommand::ToggleLog(id.to_string()));
            }
        });
    }

    fn worker_loop(
        rx: Receiver<UiCommand>,
        ui: Weak<MainWindow>,
        files_dir: PathBuf,
        cache_dir: PathBuf,
    ) {
        let host = resolve_host("evapulse.local");
        let mut state = WorkerState {
            controller: AppController::new(
                files_dir,
                Some(host),
                Box::new(AndroidBleTransport::new()),
                Box::new(AndroidMediaDecoder::new()),
            ),
            cache_dir,
            visual_path: None,
            audio_path: None,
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
        };

        loop {
            match rx.recv_timeout(Duration::from_secs(4)) {
                Ok(UiCommand::Shutdown) => break,
                Ok(cmd) => handle_command(&mut state, &ui, cmd),
                Err(mpsc::RecvTimeoutError::Timeout) => handle_command(&mut state, &ui, UiCommand::Probe),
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
                if tab == 0 || tab == 2 || tab == 3 {
                    refresh_device(state, ui);
                }
            }
            UiCommand::SaveHost(host) => {
                let resolved = resolve_host(&host);
                state.controller.set_host(&resolved);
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
                    ..PlaybackPatch::default()
                });
                push_status(ui, &status);
            }
            UiCommand::TogglePause => {
                state.paused = !state.paused;
                let status = state.controller.apply_playback(PlaybackPatch {
                    paused: Some(state.paused),
                    ..PlaybackPatch::default()
                });
                push_status(ui, &status);
            }
            UiCommand::ToggleMute => {
                state.muted = !state.muted;
                let status = state.controller.apply_playback(PlaybackPatch {
                    muted: Some(state.muted),
                    ..PlaybackPatch::default()
                });
                push_status(ui, &status);
            }
            UiCommand::SetSynced(synced) => {
                state.synced = synced;
                let status = state.controller.apply_playback(PlaybackPatch {
                    synced: Some(synced),
                    ..PlaybackPatch::default()
                });
                push_status(ui, &status);
            }
            UiCommand::SetSendMode(mode) => {
                state.send_mode = send_mode_from_int(mode);
                let has_visual = !matches!(state.send_mode, SendMode::Sound);
                invoke_ui(ui, move |ui| {
                    ui.set_send_mode(mode);
                    ui.set_has_visual(has_visual);
                    ui.set_include_sound(!matches!(send_mode_from_int(mode), SendMode::Video));
                });
            }
            UiCommand::PickVisual => pick_visual(state, ui),
            UiCommand::PickAudio => pick_audio(state, ui),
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
            UiCommand::ToggleIncludeSound => state.include_sound = !state.include_sound,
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
                state.send_transport = if transport.eq_ignore_ascii_case("ble")
                    || transport.eq_ignore_ascii_case("bluetooth")
                {
                    Transport::Ble
                } else {
                    Transport::Wifi
                };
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
                let mode = if transport.eq_ignore_ascii_case("ble") {
                    Transport::Ble
                } else {
                    Transport::Wifi
                };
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
            UiCommand::Shutdown => {}
        }
    }

    fn pick_visual(state: &mut WorkerState, ui: &Weak<MainWindow>) {
        let filter = match state.send_mode {
            SendMode::Sound => "audio/*",
            SendMode::Mix => "image/*|video/*",
            _ => "video/*|image/*",
        };
        match jni_bridge::pick_file(filter) {
            Ok(Some(path)) => {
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
            Ok(None) => {}
            Err(err) => set_error(ui, err),
        }
    }

    fn pick_audio(state: &mut WorkerState, ui: &Weak<MainWindow>) {
        match jni_bridge::pick_file("audio/*") {
            Ok(Some(path)) => {
                state.audio_path = Some(path.clone());
                let name = file_name(&path);
                invoke_ui(ui, move |ui| ui.set_audio_file_name(name.into()));
            }
            Ok(None) => {}
            Err(err) => set_error(ui, err),
        }
    }

    fn choose_continue(state: &mut WorkerState, ui: &Weak<MainWindow>) {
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
                state.trim_end = job.duration_sec as f32 as f64;
                let preview = job.preview_path.clone();
                let aspect = match (job.source_width, job.source_height) {
                    (Some(w), Some(h)) if h > 0 => w as f32 / h as f32,
                    _ => 1.777,
                };
                let duration = job.duration_sec as f32;
                let has_visual = job.has_visual;
                invoke_ui(ui, move |ui| {
                    ui.set_busy(false);
                    ui.set_send_step(2);
                    ui.set_has_visual(has_visual);
                    ui.set_duration_sec(duration);
                    ui.set_trim_end(duration);
                    ui.set_source_aspect(aspect);
                    ui.set_send_title(job.title.into());
                });
                if let Some(path) = preview {
                    if let Some((width, height, rgb)) = load_rgb(&path) {
                        invoke_ui(ui, move |ui| {
                            if let Some(image) = rgb_bytes_to_slint(width, height, &rgb) {
                                ui.set_source_preview(image.clone());
                                ui.set_has_source_preview(true);
                                ui.set_send_thumb(image);
                                ui.set_has_send_thumb(true);
                            }
                        });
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
    }

    fn prepare_continue(state: &mut WorkerState, ui: &Weak<MainWindow>) {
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
            Err(err) => {
                invoke_ui(ui, |ui| ui.set_preparing(false));
                set_error(ui, err);
            }
        }
    }

    fn start_send(state: &mut WorkerState, ui: &Weak<MainWindow>) {
        invoke_ui(ui, |ui| {
            ui.set_transfer_busy(true);
            ui.set_transfer_sent(false);
            ui.set_transfer_percent(0.0);
            ui.set_error_text("".into());
        });
        let ui_progress = ui.clone();
        let result = state.controller.send_prepared(state.send_transport, &|progress: TransferProgress| {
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
    }

    fn play_item(state: &mut WorkerState, ui: &Weak<MainWindow>, id: &str, action: PlaybackAction) {
        let Some(item) = state.library_items.iter().find(|item| item.id == id).cloned() else {
            set_error(ui, "That library item is no longer available".into());
            return;
        };
        let patch = match action {
            PlaybackAction::Both | PlaybackAction::Play => PlaybackPatch {
                action: Some(PlaybackAction::Both),
                screen_file: Some(item.screen_file.clone()),
                speaker_file: Some(item.speaker_file.clone()),
                ..PlaybackPatch::default()
            },
            PlaybackAction::Screen => PlaybackPatch {
                action: Some(PlaybackAction::Screen),
                screen_file: Some(item.screen_file.clone()),
                ..PlaybackPatch::default()
            },
            PlaybackAction::Speaker => PlaybackPatch {
                action: Some(PlaybackAction::Speaker),
                speaker_file: Some(item.speaker_file.clone()),
                ..PlaybackPatch::default()
            },
        };
        let status = state.controller.apply_playback(patch);
        push_status(ui, &status);
        push_library(state, ui);
    }

    fn delete_item(state: &mut WorkerState, ui: &Weak<MainWindow>, id: &str) {
        let Some(item) = state.library_items.iter().find(|item| item.id == id).cloned() else {
            return;
        };
        if let Err(err) = state.controller.delete_library_item(&item) {
            set_error(ui, err.to_string());
        }
        refresh_device(state, ui);
    }

    fn refresh_device(state: &mut WorkerState, ui: &Weak<MainWindow>) {
        let status = state.controller.probe_status();
        state.paused = status.playing.paused;
        state.muted = status.playing.muted;
        state.synced = status.playing.synced;
        state.volume = status.playing.volume;
        push_status(ui, &status);
        state.library_items = state.controller.list_library();
        push_library(state, ui);
        push_logs(state, ui);
        let insets = jni_bridge::get_system_insets_dp();
        invoke_ui(ui, move |ui| {
            ui.set_top_inset(insets.0);
            ui.set_bottom_inset(insets.1);
        });
    }

    fn push_status(ui: &Weak<MainWindow>, status: &evapulse_core::state::DeviceStatus) {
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
        let speaker_status = status.playing.speaker_status.clone();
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
                        .map(|kbps| format!("{kbps:.0} KB/s"))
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

    fn refresh_device_preview(state: &WorkerState, ui: &Weak<MainWindow>) {
        let Some(path) = state.visual_path.as_ref() else {
            return;
        };
        let decoder = AndroidMediaDecoder::new();
        let Ok(probe) = probe_media(path, &decoder) else {
            return;
        };
        if probe.kind == evapulse_core::media::MediaKind::Audio {
            return;
        }
        let preview_path = state.cache_dir.join("device_preview.jpg");
        if extract_preview_jpeg(path, &preview_path, &decoder).is_err() {
            return;
        }
        let Ok(img) = image::open(&preview_path) else {
            return;
        };
        let rgb = img.to_rgb8();
        let fitted = evapulse_core::media::fit_rgb_image(
            &rgb,
            128,
            128,
            state.fit_mode,
            state.pan.to_pan_x(),
        );
        let width = fitted.width();
        let height = fitted.height();
        let rgb = fitted.into_raw();
        invoke_ui(ui, move |ui| {
            if let Some(image) = rgb_bytes_to_slint(width, height, &rgb) {
                ui.set_device_preview(image);
                ui.set_has_device_preview(true);
            }
        });
    }

    fn resolve_host(host: &str) -> String {
        let cleaned = host
            .trim()
            .trim_start_matches("http://")
            .trim_start_matches("https://")
            .trim_end_matches('/')
            .to_string();
        if cleaned.ends_with(".local") {
            if let Some(ip) = jni_bridge::resolve_mdns(&cleaned) {
                return ip;
            }
        }
        cleaned
    }

    fn load_rgb(path: &Path) -> Option<(u32, u32, Vec<u8>)> {
        let img = image::open(path).ok()?.to_rgb8();
        Some((img.width(), img.height(), img.into_raw()))
    }

    fn rgb_bytes_to_slint(width: u32, height: u32, rgb: &[u8]) -> Option<Image> {
        if width == 0 || height == 0 || rgb.len() < (width as usize) * (height as usize) * 3 {
            return None;
        }
        let buffer = SharedPixelBuffer::<Rgb8Pixel>::clone_from_slice(rgb, width, height);
        Some(Image::from_rgb8(buffer))
    }

    fn invoke_ui(ui: &Weak<MainWindow>, f: impl FnOnce(MainWindow) + Send + 'static) {
        let ui = ui.clone();
        let _ = slint::invoke_from_event_loop(move || {
            if let Some(ui) = ui.upgrade() {
                f(ui);
            }
        });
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

    fn library_matches(item: &LibraryItem, filter: LibraryFilter) -> bool {
        match filter {
            LibraryFilter::All => true,
            LibraryFilter::Video => matches!(item.kind, LibraryKind::Video | LibraryKind::VideoSound),
            LibraryFilter::Image => item.kind == LibraryKind::Image,
            LibraryFilter::Sound => matches!(item.kind, LibraryKind::Sound | LibraryKind::VideoSound),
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

    fn avg_label(avg: Option<f64>) -> String {
        match avg {
            Some(kbps) => format!("Avg {kbps:.0} KB/s"),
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
}

#[cfg(target_os = "android")]
pub use android_runtime::android_main;

/// Host stub so `cargo check --workspace` succeeds on non-Android targets.
#[cfg(not(target_os = "android"))]
pub fn host_platform_stub() {
    let _ = "evapulse-android host stub";
}
