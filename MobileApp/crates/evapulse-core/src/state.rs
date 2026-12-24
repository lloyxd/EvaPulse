//! App state models, library grouping, and playback helpers for EvaPulse.

use std::path::PathBuf;

use serde::{Deserialize, Serialize};

use crate::logs::Transport;
use crate::media::{FitMode, QualityPreset};

/// Bottom-tab destinations in the companion UI.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum PageId {
    Home,
    Send,
    Library,
    Logs,
}

/// Send-wizard media combination.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum SendMode {
    Av,
    Video,
    Sound,
    Mix,
}

/// Horizontal crop pan for Fill Screen framing.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum PanChoice {
    Left,
    Center,
    Right,
}

impl PanChoice {
    /// Maps pan choice to the `-1.0 ..= 1.0` crop offset used by media framing.
    pub fn to_pan_x(self) -> f32 {
        match self {
            Self::Left => -1.0,
            Self::Center => 0.0,
            Self::Right => 1.0,
        }
    }
}

/// Grouped library row kinds, matching CompanionApp `_group_files`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum LibraryKind {
    VideoSound,
    Video,
    Image,
    Sound,
}

/// Library list filter chips.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum LibraryFilter {
    All,
    Video,
    Image,
    Sound,
}

/// Transfer-log radio filter chips.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum LogFilter {
    All,
    Wifi,
    Ble,
}

/// Home-screen playback trigger.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum PlaybackAction {
    Both,
    Screen,
    Speaker,
    Play,
}

/// What the TFT and speaker are currently doing.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PlayingState {
    pub screen_title: Option<String>,
    pub screen_kind: Option<String>,
    pub screen_file: Option<String>,
    pub speaker_title: Option<String>,
    pub speaker_status: String,
    pub speaker_file: Option<String>,
    pub synced: bool,
    pub volume: u8,
    pub paused: bool,
    pub muted: bool,
}

impl Default for PlayingState {
    fn default() -> Self {
        Self {
            screen_title: None,
            screen_kind: None,
            screen_file: None,
            speaker_title: None,
            speaker_status: "Muted".into(),
            speaker_file: None,
            synced: true,
            volume: 62,
            paused: false,
            muted: false,
        }
    }
}

/// One radio's connection pill state.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct RadioStatus {
    pub connected: bool,
    pub label: String,
    pub avg_kbps: Option<f64>,
}

/// Snapshot of EvaPulse reachability, storage, and playback.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DeviceStatus {
    pub connected: bool,
    pub transport: Option<Transport>,
    pub host: String,
    pub screen_w: u16,
    pub screen_h: u16,
    pub fs_total: u64,
    pub fs_used: u64,
    pub fs_free: u64,
    pub playing: PlayingState,
    pub wifi: RadioStatus,
    pub ble: RadioStatus,
}

/// One file stored in ESP32 LittleFS `/media`.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DeviceFile {
    pub name: String,
    pub size: u64,
    pub sha256: Option<String>,
}

/// Library row after pairing `<stem>.evav` with `<stem>.mp3`.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct LibraryItem {
    pub id: String,
    pub title: String,
    pub kind: LibraryKind,
    pub screen_file: Option<String>,
    pub speaker_file: Option<String>,
    pub size: u64,
    pub on_screen: bool,
    pub on_speaker: bool,
}

/// Local staging job created from picked source files.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct StagedJob {
    pub job_id: String,
    pub mode: SendMode,
    pub title: String,
    pub has_visual: bool,
    pub visual_kind: Option<String>,
    pub has_audio: bool,
    pub duration_sec: f64,
    pub source_width: Option<u32>,
    pub source_height: Option<u32>,
    pub visual_path: Option<PathBuf>,
    pub audio_path: Option<PathBuf>,
    pub preview_path: Option<PathBuf>,
}

/// Framing, trim, and quality choices applied before transfer.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PrepareOptions {
    pub fit_mode: FitMode,
    pub pan: PanChoice,
    pub trim_start: f64,
    pub trim_end: Option<f64>,
    pub include_sound: bool,
    pub quality_preset: QualityPreset,
}

impl Default for PrepareOptions {
    fn default() -> Self {
        Self {
            fit_mode: FitMode::Crop,
            pan: PanChoice::Center,
            trim_start: 0.0,
            trim_end: None,
            include_sound: true,
            quality_preset: QualityPreset::Auto,
        }
    }
}

/// Converted `.jpg` / `.evav` / `.mp3` ready to upload.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PreparedMedia {
    pub screen_name: Option<String>,
    pub screen_path: Option<PathBuf>,
    pub screen_label: Option<String>,
    pub speaker_name: Option<String>,
    pub speaker_path: Option<PathBuf>,
    pub speaker_label: Option<String>,
    pub total_bytes: u64,
    pub fits_device: bool,
}

/// Live transfer progress event for the Send wizard.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct TransferProgress {
    pub percent: f32,
    pub status: String,
    pub message: String,
    pub kbps: f64,
    pub done: bool,
    pub ok: bool,
    pub error: Option<String>,
}

/// Partial playback update from the Home screen.
#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct PlaybackPatch {
    pub synced: Option<bool>,
    pub volume: Option<u8>,
    pub paused: Option<bool>,
    pub muted: Option<bool>,
    pub action: Option<PlaybackAction>,
    pub screen_file: Option<Option<String>>,
    pub speaker_file: Option<Option<String>>,
}

/// Human-readable title from a stored filename, matching `main.py::_pretty_title`.
pub fn pretty_title(name: &str) -> String {
    let stem = file_stem(name).replace('_', " ").replace('-', " ");
    let titled = stem
        .split_whitespace()
        .map(capitalize_word)
        .collect::<Vec<_>>()
        .join(" ");
    if titled.is_empty() {
        stem
    } else {
        titled
    }
}

/// `.jpg` / `.jpeg` → `"image"`, `.evav` → `"video"`.
pub fn screen_kind_for_name(name: &str) -> Option<String> {
    let lower = name.to_ascii_lowercase();
    if lower.ends_with(".jpg") || lower.ends_with(".jpeg") {
        Some("image".into())
    } else if lower.ends_with(".evav") {
        Some("video".into())
    } else {
        None
    }
}

/// Speaker status line matching `main.py::_speaker_status`.
pub fn compute_speaker_status(playing: &PlayingState) -> String {
    if playing.muted {
        return "Muted".into();
    }
    if playing.paused {
        return "Paused".into();
    }
    if playing.synced && playing.screen_file.is_some() && playing.speaker_file.is_some() {
        return "Playing with video".into();
    }
    if let Some(speaker) = playing.speaker_file.as_deref() {
        let title = pretty_title(speaker);
        if title.is_empty() {
            "Playing".into()
        } else {
            title
        }
    } else {
        "Muted".into()
    }
}

/// Pair `<stem>.evav` + `<stem>.mp3` into `LibraryKind::VideoSound`.
pub fn group_device_files(raw: &[DeviceFile], playing: &PlayingState) -> Vec<LibraryItem> {
    let mut by_name: Vec<&DeviceFile> = raw.iter().filter(|item| !item.name.is_empty()).collect();
    by_name.sort_by(|a, b| a.name.cmp(&b.name));

    let lookup = |name: &str| by_name.iter().copied().find(|item| item.name == name);

    let mut used = std::collections::BTreeSet::<String>::new();
    let mut grouped = Vec::new();

    for item in &by_name {
        if !item.name.to_ascii_lowercase().ends_with(".evav") {
            continue;
        }
        let stem = file_stem(&item.name);
        let mp3_name = format!("{stem}.mp3");
        let speaker_file = lookup(&mp3_name).map(|_| mp3_name.clone());
        let kind = if speaker_file.is_some() {
            LibraryKind::VideoSound
        } else {
            LibraryKind::Video
        };
        used.insert(item.name.clone());
        if let Some(speaker) = speaker_file.as_ref() {
            used.insert(speaker.clone());
        }
        let speaker_size = speaker_file
            .as_ref()
            .and_then(|name| lookup(name))
            .map(|file| file.size)
            .unwrap_or(0);
        grouped.push(LibraryItem {
            id: stem.to_string(),
            title: {
                let title = pretty_title(stem);
                if title.is_empty() {
                    stem.to_string()
                } else {
                    title
                }
            },
            kind,
            screen_file: Some(item.name.clone()),
            speaker_file: speaker_file.clone(),
            size: item.size + speaker_size,
            on_screen: playing.screen_file.as_deref() == Some(item.name.as_str()),
            on_speaker: speaker_file
                .as_ref()
                .is_some_and(|name| playing.speaker_file.as_deref() == Some(name.as_str())),
        });
    }

    for item in &by_name {
        if used.contains(&item.name) {
            continue;
        }
        let lower = item.name.to_ascii_lowercase();
        let (kind, screen_file, speaker_file) = if lower.ends_with(".jpg") || lower.ends_with(".jpeg")
        {
            (LibraryKind::Image, Some(item.name.clone()), None)
        } else if lower.ends_with(".mp3") {
            (LibraryKind::Sound, None, Some(item.name.clone()))
        } else if lower.ends_with(".evav") {
            (LibraryKind::Video, Some(item.name.clone()), None)
        } else {
            continue;
        };
        grouped.push(LibraryItem {
            id: item.name.clone(),
            title: {
                let title = pretty_title(&item.name);
                if title.is_empty() {
                    item.name.clone()
                } else {
                    title
                }
            },
            kind,
            screen_file: screen_file.clone(),
            speaker_file: speaker_file.clone(),
            size: item.size,
            on_screen: screen_file
                .as_ref()
                .is_some_and(|name| playing.screen_file.as_deref() == Some(name.as_str())),
            on_speaker: speaker_file
                .as_ref()
                .is_some_and(|name| playing.speaker_file.as_deref() == Some(name.as_str())),
        });
    }

    grouped
}

/// Fill derived playing titles/status from the current file names.
pub fn refresh_playing_labels(playing: &mut PlayingState) {
    playing.screen_title = playing
        .screen_file
        .as_deref()
        .map(pretty_title)
        .filter(|title| !title.is_empty());
    playing.screen_kind = playing
        .screen_file
        .as_deref()
        .and_then(screen_kind_for_name);
    playing.speaker_title = playing
        .speaker_file
        .as_deref()
        .map(pretty_title)
        .filter(|title| !title.is_empty());
    playing.speaker_status = compute_speaker_status(playing);
}

pub(crate) fn file_stem(name: &str) -> &str {
    let file_name = name.rsplit(['/', '\\']).next().unwrap_or(name);
    match file_name.rsplit_once('.') {
        Some((stem, _)) if !stem.is_empty() => stem,
        _ => file_name,
    }
}

fn capitalize_word(part: &str) -> String {
    let mut chars = part.chars();
    match chars.next() {
        Some(first) => {
            let mut out = first.to_uppercase().collect::<String>();
            out.push_str(&chars.as_str().to_lowercase());
            out
        }
        None => String::new(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn file(name: &str, size: u64) -> DeviceFile {
        DeviceFile {
            name: name.into(),
            size,
            sha256: None,
        }
    }

    #[test]
    fn pan_choice_maps_to_crop_offsets() {
        assert_eq!(PanChoice::Left.to_pan_x(), -1.0);
        assert_eq!(PanChoice::Center.to_pan_x(), 0.0);
        assert_eq!(PanChoice::Right.to_pan_x(), 1.0);
    }

    #[test]
    fn playing_state_defaults_match_mobile_home() {
        let playing = PlayingState::default();
        assert!(playing.synced);
        assert_eq!(playing.volume, 62);
        assert!(!playing.paused);
        assert!(!playing.muted);
        assert_eq!(playing.speaker_status, "Muted");
    }

    #[test]
    fn pretty_title_matches_companion_app() {
        assert_eq!(pretty_title("easy_diy-wall.evav"), "Easy Diy Wall");
        assert_eq!(pretty_title("CLIP.MP3"), "Clip");
        assert_eq!(pretty_title("already pretty"), "Already Pretty");
        assert_eq!(pretty_title(""), "");
    }

    #[test]
    fn screen_kind_detects_jpg_and_evav() {
        assert_eq!(screen_kind_for_name("face.JPG").as_deref(), Some("image"));
        assert_eq!(screen_kind_for_name("face.jpeg").as_deref(), Some("image"));
        assert_eq!(screen_kind_for_name("clip.evav").as_deref(), Some("video"));
        assert_eq!(screen_kind_for_name("song.mp3"), None);
    }

    #[test]
    fn speaker_status_matches_companion_priority() {
        let mut playing = PlayingState::default();
        playing.muted = true;
        playing.speaker_file = Some("song.mp3".into());
        assert_eq!(compute_speaker_status(&playing), "Muted");

        playing.muted = false;
        playing.paused = true;
        assert_eq!(compute_speaker_status(&playing), "Paused");

        playing.paused = false;
        playing.synced = true;
        playing.screen_file = Some("clip.evav".into());
        playing.speaker_file = Some("clip.mp3".into());
        assert_eq!(compute_speaker_status(&playing), "Playing with video");

        playing.synced = false;
        playing.screen_file = None;
        playing.speaker_file = Some("night_drive.mp3".into());
        assert_eq!(compute_speaker_status(&playing), "Night Drive");

        playing.speaker_file = None;
        assert_eq!(compute_speaker_status(&playing), "Muted");
    }

    #[test]
    fn group_device_files_pairs_evav_with_matching_mp3() {
        let raw = vec![
            file("clip.mp3", 40),
            file("clip.evav", 100),
            file("solo.evav", 80),
            file("photo.jpg", 20),
            file("tune.mp3", 30),
            file("notes.txt", 5),
        ];
        let mut playing = PlayingState::default();
        playing.screen_file = Some("clip.evav".into());
        playing.speaker_file = Some("clip.mp3".into());

        let grouped = group_device_files(&raw, &playing);
        assert_eq!(grouped.len(), 4);

        let clip = grouped.iter().find(|item| item.id == "clip").unwrap();
        assert_eq!(clip.kind, LibraryKind::VideoSound);
        assert_eq!(clip.screen_file.as_deref(), Some("clip.evav"));
        assert_eq!(clip.speaker_file.as_deref(), Some("clip.mp3"));
        assert_eq!(clip.size, 140);
        assert!(clip.on_screen);
        assert!(clip.on_speaker);
        assert_eq!(clip.title, "Clip");

        let solo = grouped.iter().find(|item| item.id == "solo").unwrap();
        assert_eq!(solo.kind, LibraryKind::Video);
        assert_eq!(solo.speaker_file, None);
        assert_eq!(solo.size, 80);

        let photo = grouped.iter().find(|item| item.id == "photo.jpg").unwrap();
        assert_eq!(photo.kind, LibraryKind::Image);
        assert_eq!(photo.screen_file.as_deref(), Some("photo.jpg"));

        let tune = grouped.iter().find(|item| item.id == "tune.mp3").unwrap();
        assert_eq!(tune.kind, LibraryKind::Sound);
        assert_eq!(tune.speaker_file.as_deref(), Some("tune.mp3"));
    }

    #[test]
    fn serde_library_kind_uses_video_sound() {
        let json = serde_json::to_string(&LibraryKind::VideoSound).unwrap();
        assert_eq!(json, "\"video_sound\"");
        let mode: SendMode = serde_json::from_str("\"av\"").unwrap();
        assert_eq!(mode, SendMode::Av);
    }
}
