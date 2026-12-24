//! Sender-side media conversion: preview JPEGs, framed stills, `.evav`, and MP3.
//!
//! Framing, quality ladder, FPS step-down, and size-budget fitting match
//! `CompanionApp/backend/media_processor.py`. Baseline SOF0 4:2:0 JPEGs are
//! required by the ESP32 `JPEGDEC` decoder.

use crate::audio::{self, AudioError};
use crate::evav::{self, EvavError};
use image::codecs::gif::GifDecoder;
use image::imageops::{self, FilterType};
use image::{AnimationDecoder, DynamicImage, ImageDecoder, ImageReader, Rgb, RgbImage};
use jpeg_encoder::{ColorType, Encoder, SamplingFactor};
use serde::{Deserialize, Serialize};
use std::fs;
use std::io::BufReader;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

/// JPEG quality ladder used when fitting `.evav` output to the device budget.
pub const VIDEO_QUALITY_LADDER: &[u8] = &[75, 65, 55, 45, 35, 25, 18];
/// FPS values tried after the preset start rate when the size budget is tight.
pub const FPS_STEP_DOWN: &[u16] = &[14, 12, 10, 8, 6, 4];
const AUDIO_BITRATE_LADDER_KBPS: &[u32] = &[64, 48, 32];
const PREVIEW_MAX_DIM: u32 = 640;
const AUDIO_PREVIEW_SIZE: u32 = 320;
const AUDIO_PREVIEW_RGB: [u8; 3] = [23, 24, 33]; // #171821

const IMAGE_EXTENSIONS: &[&str] = &[
    ".jpg", ".jpeg", ".png", ".webp", ".bmp", ".gif", ".tif", ".tiff",
];
const AUDIO_EXTENSIONS: &[&str] = &[".mp3", ".m4a", ".wav", ".ogg", ".flac", ".aac", ".wma"];
const VIDEO_EXTENSIONS: &[&str] = &[".mp4", ".mov", ".avi", ".mkv", ".webm", ".m4v", ".gif"];

/// How a source frame is mapped onto the TFT.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
#[serde(rename_all = "lowercase")]
pub enum FitMode {
    #[default]
    Crop,
    Letterbox,
}

/// Encode-time quality / smoothness tradeoff.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
#[serde(rename_all = "lowercase")]
pub enum QualityPreset {
    #[default]
    Auto,
    Smoother,
    Sharper,
}

impl QualityPreset {
    fn start_fps(self) -> u16 {
        match self {
            Self::Auto => 10,
            Self::Smoother => 14,
            Self::Sharper => 6,
        }
    }
}

/// Coarse media classification used by the send wizard.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum MediaKind {
    Image,
    Video,
    Audio,
}

/// Probe result for a source file.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct MediaProbe {
    pub kind: MediaKind,
    pub width: u32,
    pub height: u32,
    pub duration_sec: f64,
    pub has_audio: bool,
}

/// Decoded RGB24 frame.
#[derive(Debug, Clone)]
pub struct VideoFrame {
    pub width: u32,
    pub height: u32,
    pub rgb24: Vec<u8>,
}

/// Result of [`process_image`].
#[derive(Debug, Clone)]
pub struct PreparedImage {
    pub filename: String,
    pub path: PathBuf,
    pub bytes: usize,
}

/// Result of [`process_video_to_evav`].
#[derive(Debug, Clone)]
pub struct PreparedVideo {
    pub filename: String,
    pub path: PathBuf,
    pub bytes: usize,
    pub fps: u16,
    pub frame_count: u32,
    pub quality: u8,
}

/// Result of [`process_audio_to_mp3`].
#[derive(Debug, Clone)]
pub struct PreparedAudio {
    pub filename: String,
    pub path: PathBuf,
    pub bytes: usize,
    pub bitrate_kbps: u32,
    pub sample_rate_hz: u32,
}

/// Errors produced while probing or converting media.
#[derive(Debug, thiserror::Error)]
pub enum MediaError {
    #[error("ffmpeg/decoder is not available")]
    DecoderUnavailable,
    #[error("Media file not found: {0}")]
    NotFound(String),
    #[error("Unsupported media file: {0}")]
    Unsupported(String),
    #[error("Source image has invalid dimensions")]
    InvalidDimensions,
    #[error("RGB buffer length {got} does not match {width}x{height}")]
    InvalidRgbBuffer { got: usize, width: u16, height: u16 },
    #[error("trim_end must be greater than trim_start")]
    InvalidTrim,
    #[error("No video frames decoded")]
    NoFrames,
    #[error("Unable to fit EVAV output within {max_kb} KB (got {got_bytes} bytes)")]
    SizeBudget { max_kb: usize, got_bytes: usize },
    #[error("JPEG encode failed: {0}")]
    Jpeg(String),
    #[error("Image error: {0}")]
    Image(String),
    #[error("Decode failed: {0}")]
    Decode(String),
    #[error(transparent)]
    Io(#[from] std::io::Error),
    #[error(transparent)]
    Evav(#[from] EvavError),
    #[error(transparent)]
    Audio(#[from] AudioError),
}

/// Pluggable platform video/audio decoder.
pub trait VideoDecoder: Send + Sync {
    fn probe_video(&self, path: &Path) -> Result<MediaProbe, MediaError>;
    fn extract_preview_rgb(&self, path: &Path, max_dim: u32) -> Result<VideoFrame, MediaError>;
    fn decode_frames(
        &self,
        path: &Path,
        width: u16,
        height: u16,
        fps: u16,
        fit_mode: FitMode,
        pan_x: f32,
        trim_start: f64,
        trim_end: Option<f64>,
    ) -> Result<Vec<VideoFrame>, MediaError>;
    fn extract_mp3_audio(
        &self,
        path: &Path,
        out_path: &Path,
        trim_start: f64,
        trim_end: Option<f64>,
        bitrate_kbps: u32,
        sample_rate_hz: u32,
    ) -> Result<(), MediaError>;
}

/// Desktop decoder that shells out to `ffmpeg` on `PATH`.
pub struct FfmpegVideoDecoder;

impl FfmpegVideoDecoder {
    fn ffmpeg_bin() -> Result<PathBuf, MediaError> {
        match Command::new("ffmpeg")
            .arg("-version")
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .status()
        {
            Ok(status) if status.success() => Ok(PathBuf::from("ffmpeg")),
            Ok(_) => Ok(PathBuf::from("ffmpeg")),
            Err(err) if err.kind() == std::io::ErrorKind::NotFound => {
                Err(MediaError::DecoderUnavailable)
            }
            Err(_) => Err(MediaError::DecoderUnavailable),
        }
    }

    fn run_ffmpeg(args: &[&str]) -> Result<std::process::Output, MediaError> {
        let bin = Self::ffmpeg_bin()?;
        Command::new(bin)
            .arg("-hide_banner")
            .args(args)
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .output()
            .map_err(|err| {
                if err.kind() == std::io::ErrorKind::NotFound {
                    MediaError::DecoderUnavailable
                } else {
                    MediaError::Io(err)
                }
            })
    }

    fn probe_text(path: &Path) -> Result<String, MediaError> {
        let output = Self::run_ffmpeg(&["-i", &path.to_string_lossy()])?;
        let mut text = String::from_utf8_lossy(&output.stderr).into_owned();
        text.push_str(&String::from_utf8_lossy(&output.stdout));
        Ok(text)
    }
}

impl VideoDecoder for FfmpegVideoDecoder {
    fn probe_video(&self, path: &Path) -> Result<MediaProbe, MediaError> {
        if !path.is_file() {
            return Err(MediaError::NotFound(path.display().to_string()));
        }
        let text = Self::probe_text(path)?;
        let duration_sec = parse_duration(&text);
        let has_audio = text.contains("Audio:");
        let (width, height) = parse_video_size(&text).unwrap_or((0, 0));
        let ext = extension_lower(path);
        let kind = if width > 0 || VIDEO_EXTENSIONS.contains(&ext.as_str()) {
            MediaKind::Video
        } else if has_audio || AUDIO_EXTENSIONS.contains(&ext.as_str()) {
            MediaKind::Audio
        } else {
            return Err(MediaError::Unsupported(path.display().to_string()));
        };
        Ok(MediaProbe {
            kind,
            width,
            height,
            duration_sec,
            has_audio: has_audio || kind == MediaKind::Audio,
        })
    }

    fn extract_preview_rgb(&self, path: &Path, max_dim: u32) -> Result<VideoFrame, MediaError> {
        let probe = self.probe_video(path)?;
        let seek = if probe.duration_sec > 1.05 { 1.0 } else { 0.0 };
        let try_extract = |ss: f64| -> Result<VideoFrame, MediaError> {
            let ss_arg = format!("{ss:.3}");
            let output = Self::run_ffmpeg(&[
                "-loglevel",
                "error",
                "-ss",
                &ss_arg,
                "-i",
                &path.to_string_lossy(),
                "-frames:v",
                "1",
                "-f",
                "image2pipe",
                "-vcodec",
                "mjpeg",
                "pipe:1",
            ])?;
            if !output.status.success() || output.stdout.is_empty() {
                return Err(MediaError::Decode(
                    String::from_utf8_lossy(&output.stderr).trim().to_string(),
                ));
            }
            let img = image::load_from_memory(&output.stdout)
                .map_err(|e| MediaError::Image(e.to_string()))?
                .to_rgb8();
            let thumb = thumbnail_rgb(img, max_dim.max(1));
            Ok(VideoFrame {
                width: thumb.width(),
                height: thumb.height(),
                rgb24: thumb.into_raw(),
            })
        };
        try_extract(seek).or_else(|_| try_extract(0.0))
    }

    fn decode_frames(
        &self,
        path: &Path,
        width: u16,
        height: u16,
        fps: u16,
        fit_mode: FitMode,
        pan_x: f32,
        trim_start: f64,
        trim_end: Option<f64>,
    ) -> Result<Vec<VideoFrame>, MediaError> {
        if width == 0 || height == 0 || fps == 0 {
            return Err(MediaError::InvalidDimensions);
        }
        let start = trim_start.max(0.0);
        if let Some(end) = trim_end {
            if end <= start {
                return Err(MediaError::InvalidTrim);
            }
        }

        let mut args: Vec<String> = vec!["-loglevel".into(), "error".into()];
        if start > 0.0 {
            args.push("-ss".into());
            args.push(format!("{start}"));
        }
        args.push("-i".into());
        args.push(path.to_string_lossy().into_owned());
        if let Some(end) = trim_end {
            args.push("-t".into());
            args.push(format!("{}", end - start));
        }
        args.extend([
            "-an".into(),
            "-vf".into(),
            video_filter(width, height, fps, fit_mode, pan_x),
            "-pix_fmt".into(),
            "rgb24".into(),
            "-f".into(),
            "rawvideo".into(),
            "pipe:1".into(),
        ]);
        let arg_refs: Vec<&str> = args.iter().map(String::as_str).collect();
        let output = Self::run_ffmpeg(&arg_refs)?;
        if !output.status.success() {
            return Err(MediaError::Decode(
                String::from_utf8_lossy(&output.stderr).trim().to_string(),
            ));
        }
        frames_from_rgb24(&output.stdout, width, height)
    }

    fn extract_mp3_audio(
        &self,
        path: &Path,
        out_path: &Path,
        trim_start: f64,
        trim_end: Option<f64>,
        bitrate_kbps: u32,
        sample_rate_hz: u32,
    ) -> Result<(), MediaError> {
        let start = trim_start.max(0.0);
        if let Some(end) = trim_end {
            if end <= start {
                return Err(MediaError::InvalidTrim);
            }
        }
        if let Some(parent) = out_path.parent() {
            fs::create_dir_all(parent)?;
        }
        let mut args: Vec<String> = vec!["-y".into(), "-loglevel".into(), "error".into()];
        if start > 0.0 {
            args.push("-ss".into());
            args.push(format!("{start}"));
        }
        args.push("-i".into());
        args.push(path.to_string_lossy().into_owned());
        if let Some(end) = trim_end {
            args.push("-t".into());
            args.push(format!("{}", end - start));
        }
        args.extend([
            "-vn".into(),
            "-ac".into(),
            "1".into(),
            "-ar".into(),
            sample_rate_hz.to_string(),
            "-c:a".into(),
            "libmp3lame".into(),
            "-b:a".into(),
            format!("{bitrate_kbps}k"),
            "-write_xing".into(),
            "0".into(),
            "-id3v2_version".into(),
            "0".into(),
            out_path.to_string_lossy().into_owned(),
        ]);
        let arg_refs: Vec<&str> = args.iter().map(String::as_str).collect();
        let output = Self::run_ffmpeg(&arg_refs)?;
        if !output.status.success() || !out_path.is_file() {
            return Err(MediaError::Decode(
                String::from_utf8_lossy(&output.stderr).trim().to_string(),
            ));
        }
        Ok(())
    }
}

/// Return a filesystem-safe stem suitable for ESP32 LittleFS names.
pub fn sanitize_stem(filename: &str, max_len: usize) -> String {
    let stem = Path::new(filename)
        .file_stem()
        .and_then(|s| s.to_str())
        .unwrap_or(filename);
    let mut cleaned = String::with_capacity(stem.len());
    let mut last_underscore = false;
    for c in stem.chars() {
        if c.is_ascii_alphanumeric() || c == '_' || c == '-' {
            cleaned.push(c);
            last_underscore = c == '_';
        } else if !last_underscore {
            cleaned.push('_');
            last_underscore = true;
        }
    }
    let cleaned = cleaned.trim_matches('_');
    let mut collapsed = String::with_capacity(cleaned.len());
    let mut prev_us = false;
    for c in cleaned.chars() {
        if c == '_' {
            if !prev_us {
                collapsed.push('_');
            }
            prev_us = true;
        } else {
            collapsed.push(c);
            prev_us = false;
        }
    }
    let limit = max_len.max(1);
    let truncated: String = collapsed.chars().take(limit).collect();
    if truncated.is_empty() {
        "media".to_string()
    } else {
        truncated
    }
}

/// Clamp pan into `-1.0..=1.0`. Non-finite values become `0.0`.
pub fn clamp_pan(pan_x: f32) -> f32 {
    if !pan_x.is_finite() {
        0.0
    } else {
        pan_x.clamp(-1.0, 1.0)
    }
}

/// Fit an RGB image onto `width` x `height` using crop+pan or letterbox.
pub fn fit_rgb_image(
    img: &RgbImage,
    width: u32,
    height: u32,
    fit_mode: FitMode,
    pan_x: f32,
) -> RgbImage {
    let src_w = img.width();
    let src_h = img.height();
    if src_w == 0 || src_h == 0 || width == 0 || height == 0 {
        return RgbImage::from_pixel(width.max(1), height.max(1), Rgb([0, 0, 0]));
    }

    match fit_mode {
        FitMode::Letterbox => {
            let scale = (width as f32 / src_w as f32).min(height as f32 / src_h as f32);
            let new_w = ((src_w as f32 * scale).round() as u32).max(1);
            let new_h = ((src_h as f32 * scale).round() as u32).max(1);
            let resized = imageops::resize(img, new_w, new_h, FilterType::Lanczos3);
            let mut canvas = RgbImage::from_pixel(width, height, Rgb([0, 0, 0]));
            let x = ((width.saturating_sub(new_w)) / 2) as i64;
            let y = ((height.saturating_sub(new_h)) / 2) as i64;
            imageops::overlay(&mut canvas, &resized, x, y);
            canvas
        }
        FitMode::Crop => {
            let scale = (width as f32 / src_w as f32).max(height as f32 / src_h as f32);
            let new_w = ((src_w as f32 * scale).round() as u32).max(width);
            let new_h = ((src_h as f32 * scale).round() as u32).max(height);
            let resized = imageops::resize(img, new_w, new_h, FilterType::Lanczos3);
            let extra_x = new_w.saturating_sub(width);
            let extra_y = new_h.saturating_sub(height);
            let pan = clamp_pan(pan_x);
            let mut left = ((extra_x as f32 / 2.0) * (1.0 + pan)).round() as i32;
            left = left.clamp(0, extra_x as i32);
            let top = extra_y / 2;
            imageops::crop_imm(&resized, left as u32, top, width, height).to_image()
        }
    }
}

/// Encode a baseline SOF0 4:2:0 JPEG (never progressive SOF2).
pub fn encode_baseline_jpeg(
    width: u16,
    height: u16,
    rgb24: &[u8],
    quality: u8,
) -> Result<Vec<u8>, MediaError> {
    if width == 0 || height == 0 {
        return Err(MediaError::InvalidDimensions);
    }
    let expected = width as usize * height as usize * 3;
    if rgb24.len() < expected {
        return Err(MediaError::InvalidRgbBuffer {
            got: rgb24.len(),
            width,
            height,
        });
    }
    let quality = quality.clamp(1, 100);
    let mut out = Vec::new();
    let mut encoder = Encoder::new(&mut out, quality);
    encoder.set_sampling_factor(SamplingFactor::R_4_2_0);
    encoder.set_progressive(false);
    encoder
        .encode(&rgb24[..expected], width, height, ColorType::Rgb)
        .map_err(|e| MediaError::Jpeg(e.to_string()))?;
    Ok(out)
}

/// Probe still images and MP3 natively; videos and other audio go through `decoder`.
pub fn probe_media(path: &Path, decoder: &dyn VideoDecoder) -> Result<MediaProbe, MediaError> {
    if !path.is_file() {
        return Err(MediaError::NotFound(path.display().to_string()));
    }
    let ext = extension_lower(path);
    if IMAGE_EXTENSIONS.contains(&ext.as_str()) && ext != ".gif" {
        let img = open_rgb_image(path)?;
        return Ok(MediaProbe {
            kind: MediaKind::Image,
            width: img.width(),
            height: img.height(),
            duration_sec: 0.0,
            has_audio: false,
        });
    }
    if ext == ".mp3" {
        let data = fs::read(path)?;
        let info = audio::inspect_mp3(&data)?;
        return Ok(MediaProbe {
            kind: MediaKind::Audio,
            width: 0,
            height: 0,
            duration_sec: info.duration_sec,
            has_audio: true,
        });
    }
    if ext == ".gif" {
        return probe_gif(path);
    }
    decoder.probe_video(path)
}

/// Write a JPEG preview of the source for the framing UI.
pub fn extract_preview_jpeg(
    path: &Path,
    out_path: &Path,
    decoder: &dyn VideoDecoder,
) -> Result<PathBuf, MediaError> {
    if let Some(parent) = out_path.parent() {
        fs::create_dir_all(parent)?;
    }
    let info = probe_media(path, decoder)?;
    match info.kind {
        MediaKind::Image => {
            let img = open_rgb_image(path)?;
            let thumb = thumbnail_rgb(img, PREVIEW_MAX_DIM);
            write_jpeg_file(out_path, &thumb, 88)?;
        }
        MediaKind::Video => {
            let frame = if extension_lower(path) == ".gif" {
                preview_gif_rgb(path, PREVIEW_MAX_DIM)?
            } else {
                decoder.extract_preview_rgb(path, PREVIEW_MAX_DIM)?
            };
            let img = rgb_from_frame(&frame)?;
            let thumb = thumbnail_rgb(img, PREVIEW_MAX_DIM);
            write_jpeg_file(out_path, &thumb, 88)?;
        }
        MediaKind::Audio => {
            let canvas =
                RgbImage::from_pixel(AUDIO_PREVIEW_SIZE, AUDIO_PREVIEW_SIZE, Rgb(AUDIO_PREVIEW_RGB));
            write_jpeg_file(out_path, &canvas, 80)?;
        }
    }
    Ok(out_path.to_path_buf())
}

/// Convert a still image to a baseline 4:2:0 JPEG sized for the TFT.
pub fn process_image(
    path: &Path,
    out_dir: &Path,
    width: u16,
    height: u16,
    fit_mode: FitMode,
    pan_x: f32,
    quality: u8,
) -> Result<PreparedImage, MediaError> {
    if width == 0 || height == 0 {
        return Err(MediaError::InvalidDimensions);
    }
    let img = open_rgb_image(path)?;
    let framed = fit_rgb_image(&img, u32::from(width), u32::from(height), fit_mode, pan_x);
    fs::create_dir_all(out_dir)?;
    let filename = format!("{}.jpg", sanitize_stem(&path.to_string_lossy(), 32));
    let dest = out_dir.join(&filename);
    let jpeg = encode_baseline_jpeg(width, height, framed.as_raw(), quality)?;
    fs::write(&dest, &jpeg)?;
    Ok(PreparedImage {
        filename,
        path: dest,
        bytes: jpeg.len(),
    })
}

/// Convert a video (or animated GIF) into a size-capped `.evav` container.
pub fn process_video_to_evav(
    path: &Path,
    out_dir: &Path,
    decoder: &dyn VideoDecoder,
    width: u16,
    height: u16,
    fit_mode: FitMode,
    pan_x: f32,
    trim_start: f64,
    trim_end: Option<f64>,
    preset: QualityPreset,
    max_kb: usize,
) -> Result<PreparedVideo, MediaError> {
    if width == 0 || height == 0 {
        return Err(MediaError::InvalidDimensions);
    }
    if let Some(end) = trim_end {
        if end <= trim_start.max(0.0) {
            return Err(MediaError::InvalidTrim);
        }
    }
    let start_fps = preset.start_fps();
    let max_bytes = max_kb.max(1) * 1024;
    let mut chosen_packed: Vec<u8> = Vec::new();
    let mut chosen_fps = start_fps;
    let mut chosen_q = *VIDEO_QUALITY_LADDER.last().unwrap_or(&18);
    let mut chosen_count = 0u32;

    for fps in fps_candidates(start_fps) {
        let frames = decode_source_frames(
            path, decoder, width, height, fps, fit_mode, pan_x, trim_start, trim_end,
        )?;
        for &quality in VIDEO_QUALITY_LADDER {
            let payloads = encode_video_frames(&frames, quality)?;
            let packed = evav::pack_evav(&payloads, width, height, fps)?;
            chosen_count = payloads.len() as u32;
            chosen_packed = packed;
            chosen_fps = fps;
            chosen_q = quality;
            if chosen_packed.len() <= max_bytes {
                return write_evav(path, out_dir, &chosen_packed, chosen_fps, chosen_count, chosen_q);
            }
        }

        let mut payloads = encode_video_frames(&frames, *VIDEO_QUALITY_LADDER.last().unwrap_or(&18))?;
        while payloads.len() > 1 {
            payloads.pop();
            let packed = evav::pack_evav(&payloads, width, height, fps)?;
            chosen_packed = packed;
            chosen_fps = fps;
            chosen_q = *VIDEO_QUALITY_LADDER.last().unwrap_or(&18);
            chosen_count = payloads.len() as u32;
            if chosen_packed.len() <= max_bytes {
                return write_evav(path, out_dir, &chosen_packed, chosen_fps, chosen_count, chosen_q);
            }
        }
    }

    if chosen_packed.is_empty() {
        return Err(MediaError::NoFrames);
    }
    if chosen_packed.len() > max_bytes {
        return Err(MediaError::SizeBudget {
            max_kb,
            got_bytes: chosen_packed.len(),
        });
    }
    write_evav(
        path,
        out_dir,
        &chosen_packed,
        chosen_fps,
        chosen_count,
        chosen_q,
    )
}

/// Convert audio to a stripped MP3. `.mp3` inputs stay in pure Rust.
pub fn process_audio_to_mp3(
    path: &Path,
    out_dir: &Path,
    decoder: &dyn VideoDecoder,
    trim_start: f64,
    trim_end: Option<f64>,
    max_kb: usize,
) -> Result<PreparedAudio, MediaError> {
    if let Some(end) = trim_end {
        if end <= trim_start.max(0.0) {
            return Err(MediaError::InvalidTrim);
        }
    }
    let max_bytes = max_kb.max(1) * 1024;
    fs::create_dir_all(out_dir)?;
    let filename = format!("{}.mp3", sanitize_stem(&path.to_string_lossy(), 32));
    let dest = out_dir.join(&filename);

    if extension_lower(path) == ".mp3" {
        let data = fs::read(path)?;
        let (trimmed, info) = audio::trim_and_strip_mp3(&data, trim_start, trim_end, max_bytes)?;
        fs::write(&dest, &trimmed)?;
        return Ok(PreparedAudio {
            filename,
            path: dest,
            bytes: trimmed.len(),
            bitrate_kbps: info.bitrate_kbps,
            sample_rate_hz: info.sample_rate_hz,
        });
    }

    let tmp = dest.with_extension("tmp.mp3");
    let mut last_error = None;
    let mut chosen: Option<(Vec<u8>, audio::Mp3Info)> = None;
    for &kbps in AUDIO_BITRATE_LADDER_KBPS {
        let sample_hz = if kbps <= 32 { 22050 } else { 44100 };
        match decoder.extract_mp3_audio(path, &tmp, trim_start, trim_end, kbps, sample_hz) {
            Ok(()) => {
                let data = fs::read(&tmp)?;
                match audio::trim_and_strip_mp3(&data, 0.0, None, max_bytes) {
                    Ok((stripped, info)) => {
                        let fits = stripped.len() <= max_bytes;
                        chosen = Some((stripped, info));
                        if fits {
                            break;
                        }
                    }
                    Err(err) => last_error = Some(MediaError::Audio(err)),
                }
            }
            Err(err) => {
                last_error = Some(err);
                break;
            }
        }
    }
    let _ = fs::remove_file(&tmp);
    let Some((bytes, info)) = chosen else {
        return Err(last_error.unwrap_or(MediaError::Decode(
            "ffmpeg audio encode failed".into(),
        )));
    };
    fs::write(&dest, &bytes)?;
    Ok(PreparedAudio {
        filename,
        path: dest,
        bytes: bytes.len(),
        bitrate_kbps: info.bitrate_kbps,
        sample_rate_hz: info.sample_rate_hz,
    })
}

fn fps_candidates(start_fps: u16) -> Vec<u16> {
    let mut values = vec![start_fps];
    for &fps in FPS_STEP_DOWN {
        if fps < start_fps && !values.contains(&fps) {
            values.push(fps);
        }
    }
    values
}

fn encode_video_frames(frames: &[VideoFrame], quality: u8) -> Result<Vec<Vec<u8>>, MediaError> {
    let mut payloads = Vec::with_capacity(frames.len());
    for frame in frames {
        let width = u16::try_from(frame.width).map_err(|_| MediaError::InvalidDimensions)?;
        let height = u16::try_from(frame.height).map_err(|_| MediaError::InvalidDimensions)?;
        payloads.push(encode_baseline_jpeg(width, height, &frame.rgb24, quality)?);
    }
    if payloads.is_empty() {
        return Err(MediaError::NoFrames);
    }
    Ok(payloads)
}

fn write_evav(
    source: &Path,
    out_dir: &Path,
    packed: &[u8],
    fps: u16,
    frame_count: u32,
    quality: u8,
) -> Result<PreparedVideo, MediaError> {
    fs::create_dir_all(out_dir)?;
    let filename = format!("{}.evav", sanitize_stem(&source.to_string_lossy(), 32));
    let dest = out_dir.join(&filename);
    fs::write(&dest, packed)?;
    Ok(PreparedVideo {
        filename,
        path: dest,
        bytes: packed.len(),
        fps,
        frame_count,
        quality,
    })
}

fn decode_source_frames(
    path: &Path,
    decoder: &dyn VideoDecoder,
    width: u16,
    height: u16,
    fps: u16,
    fit_mode: FitMode,
    pan_x: f32,
    trim_start: f64,
    trim_end: Option<f64>,
) -> Result<Vec<VideoFrame>, MediaError> {
    if extension_lower(path) == ".gif" {
        decode_gif_frames(path, width, height, fps, fit_mode, pan_x, trim_start, trim_end)
    } else {
        decoder.decode_frames(
            path, width, height, fps, fit_mode, pan_x, trim_start, trim_end,
        )
    }
}

fn decode_gif_frames(
    path: &Path,
    width: u16,
    height: u16,
    fps: u16,
    fit_mode: FitMode,
    pan_x: f32,
    trim_start: f64,
    trim_end: Option<f64>,
) -> Result<Vec<VideoFrame>, MediaError> {
    let file = fs::File::open(path)?;
    let decoder = GifDecoder::new(BufReader::new(file)).map_err(|e| MediaError::Image(e.to_string()))?;
    let mut timeline: Vec<(f64, RgbImage)> = Vec::new();
    let mut t = 0.0f64;
    for frame in decoder.into_frames() {
        let frame = frame.map_err(|e| MediaError::Image(e.to_string()))?;
        let (numer, denom) = frame.delay().numer_denom_ms();
        let delay_ms = if denom == 0 {
            100.0
        } else {
            f64::from(numer) / f64::from(denom)
        };
        let delay = if delay_ms <= 0.0 { 0.1 } else { delay_ms / 1000.0 };
        timeline.push((t, DynamicImage::ImageRgba8(frame.into_buffer()).to_rgb8()));
        t += delay;
    }
    if timeline.is_empty() {
        return Err(MediaError::NoFrames);
    }
    let duration = t.max(0.01);
    let start = trim_start.max(0.0);
    let end = trim_end.unwrap_or(duration).min(duration);
    if end <= start {
        return Err(MediaError::InvalidTrim);
    }
    let fps = fps.max(1) as f64;
    let mut out = Vec::new();
    let mut cursor = start;
    let mut gif_idx = 0usize;
    while cursor < end - 1e-9 {
        while gif_idx + 1 < timeline.len() && timeline[gif_idx + 1].0 <= cursor {
            gif_idx += 1;
        }
        let fitted = fit_rgb_image(
            &timeline[gif_idx].1,
            u32::from(width),
            u32::from(height),
            fit_mode,
            pan_x,
        );
        out.push(VideoFrame {
            width: u32::from(width),
            height: u32::from(height),
            rgb24: fitted.into_raw(),
        });
        cursor += 1.0 / fps;
    }
    if out.is_empty() {
        return Err(MediaError::NoFrames);
    }
    Ok(out)
}

fn probe_gif(path: &Path) -> Result<MediaProbe, MediaError> {
    let file = fs::File::open(path)?;
    let decoder = GifDecoder::new(BufReader::new(file)).map_err(|e| MediaError::Image(e.to_string()))?;
    let (width, height) = decoder.dimensions();
    let mut duration = 0.0;
    for frame in decoder.into_frames() {
        let frame = frame.map_err(|e| MediaError::Image(e.to_string()))?;
        let (numer, denom) = frame.delay().numer_denom_ms();
        let delay_ms = if denom == 0 {
            100.0
        } else {
            f64::from(numer) / f64::from(denom)
        };
        duration += if delay_ms <= 0.0 { 0.1 } else { delay_ms / 1000.0 };
    }
    Ok(MediaProbe {
        kind: MediaKind::Video,
        width,
        height,
        duration_sec: duration,
        has_audio: false,
    })
}

fn preview_gif_rgb(path: &Path, max_dim: u32) -> Result<VideoFrame, MediaError> {
    let img = open_rgb_image(path)?;
    let thumb = thumbnail_rgb(img, max_dim.max(1));
    Ok(VideoFrame {
        width: thumb.width(),
        height: thumb.height(),
        rgb24: thumb.into_raw(),
    })
}

fn open_rgb_image(path: &Path) -> Result<RgbImage, MediaError> {
    let reader = ImageReader::open(path)
        .map_err(MediaError::Io)?
        .with_guessed_format()
        .map_err(MediaError::Io)?;
    match reader.into_decoder() {
        Ok(mut decoder) => {
            let orientation = decoder
                .orientation()
                .unwrap_or(image::metadata::Orientation::NoTransforms);
            let mut dyn_img = DynamicImage::from_decoder(decoder)
                .map_err(|e| MediaError::Image(e.to_string()))?;
            dyn_img.apply_orientation(orientation);
            Ok(dyn_img.into_rgb8())
        }
        Err(_) => image::open(path)
            .map(|img| img.into_rgb8())
            .map_err(|e| MediaError::Image(e.to_string())),
    }
}

fn thumbnail_rgb(img: RgbImage, max_dim: u32) -> RgbImage {
    if img.width() <= max_dim && img.height() <= max_dim {
        img
    } else {
        DynamicImage::ImageRgb8(img)
            .thumbnail(max_dim, max_dim)
            .into_rgb8()
    }
}

fn write_jpeg_file(path: &Path, img: &RgbImage, quality: u8) -> Result<(), MediaError> {
    let width = u16::try_from(img.width()).map_err(|_| MediaError::InvalidDimensions)?;
    let height = u16::try_from(img.height()).map_err(|_| MediaError::InvalidDimensions)?;
    let jpeg = encode_baseline_jpeg(width, height, img.as_raw(), quality)?;
    fs::write(path, jpeg)?;
    Ok(())
}

fn rgb_from_frame(frame: &VideoFrame) -> Result<RgbImage, MediaError> {
    RgbImage::from_raw(frame.width, frame.height, frame.rgb24.clone()).ok_or(MediaError::InvalidRgbBuffer {
        got: frame.rgb24.len(),
        width: frame.width.min(u32::from(u16::MAX)) as u16,
        height: frame.height.min(u32::from(u16::MAX)) as u16,
    })
}

fn frames_from_rgb24(raw: &[u8], width: u16, height: u16) -> Result<Vec<VideoFrame>, MediaError> {
    let frame_bytes = width as usize * height as usize * 3;
    if frame_bytes == 0 {
        return Err(MediaError::InvalidDimensions);
    }
    let nframes = raw.len() / frame_bytes;
    if nframes == 0 {
        return Err(MediaError::NoFrames);
    }
    let mut frames = Vec::with_capacity(nframes);
    for i in 0..nframes {
        let start = i * frame_bytes;
        frames.push(VideoFrame {
            width: u32::from(width),
            height: u32::from(height),
            rgb24: raw[start..start + frame_bytes].to_vec(),
        });
    }
    Ok(frames)
}

fn video_filter(width: u16, height: u16, fps: u16, fit_mode: FitMode, pan_x: f32) -> String {
    let geom = match fit_mode {
        FitMode::Letterbox => format!(
            "scale={width}:{height}:force_original_aspect_ratio=decrease,pad={width}:{height}:(ow-iw)/2:(oh-ih)/2:black"
        ),
        FitMode::Crop => {
            let pan = clamp_pan(pan_x);
            format!(
                "scale={width}:{height}:force_original_aspect_ratio=increase,crop={width}:{height}:(in_w-out_w)*{:.6}:(in_h-out_h)/2",
                (pan + 1.0) / 2.0
            )
        }
    };
    format!("fps={fps},{geom}")
}

fn extension_lower(path: &Path) -> String {
    path.extension()
        .and_then(|e| e.to_str())
        .map(|e| format!(".{}", e.to_ascii_lowercase()))
        .unwrap_or_default()
}

fn parse_duration(text: &str) -> f64 {
    let Some(idx) = text.find("Duration:") else {
        return 0.0;
    };
    let rest = text[idx + "Duration:".len()..].trim_start();
    let token = rest.split(',').next().unwrap_or("").trim();
    let mut parts = token.split(':');
    let hours: f64 = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0.0);
    let minutes: f64 = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0.0);
    let seconds: f64 = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0.0);
    hours * 3600.0 + minutes * 60.0 + seconds
}

fn parse_video_size(text: &str) -> Option<(u32, u32)> {
    for line in text.lines() {
        if !line.contains("Video:") {
            continue;
        }
        let bytes = line.as_bytes();
        let mut i = 0;
        while i < bytes.len() {
            if bytes[i].is_ascii_digit() {
                let start = i;
                while i < bytes.len() && bytes[i].is_ascii_digit() {
                    i += 1;
                }
                if i < bytes.len() && bytes[i] == b'x' {
                    let w: u32 = line[start..i].parse().ok()?;
                    i += 1;
                    let h_start = i;
                    while i < bytes.len() && bytes[i].is_ascii_digit() {
                        i += 1;
                    }
                    if i > h_start {
                        if let Ok(h) = line[h_start..i].parse::<u32>() {
                            if w >= 16 && h >= 16 {
                                return Some((w, h));
                            }
                        }
                    }
                }
            } else {
                i += 1;
            }
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::evav::{extract_evav_frames, inspect_evav, validate_evav};

    fn jpeg_sof_markers(data: &[u8]) -> Vec<u8> {
        let mut markers = Vec::new();
        let mut i = 0;
        while i + 1 < data.len() {
            if data[i] != 0xFF {
                i += 1;
                continue;
            }
            let marker = data[i + 1];
            if marker == 0x00 || marker == 0xFF {
                i += 1;
                continue;
            }
            if marker == 0xD8 || marker == 0xD9 || marker == 0x01 || (0xD0..=0xD7).contains(&marker)
            {
                i += 2;
                continue;
            }
            if (0xC0..=0xCF).contains(&marker) && marker != 0xC4 && marker != 0xC8 && marker != 0xCC
            {
                markers.push(marker);
            }
            if i + 3 >= data.len() {
                break;
            }
            let length = u16::from_be_bytes([data[i + 2], data[i + 3]]) as usize;
            i += 2 + length;
        }
        markers
    }

    fn assert_baseline_sof0(data: &[u8]) {
        assert!(data.starts_with(&[0xFF, 0xD8]), "JPEG SOI missing");
        assert!(
            !data.windows(2).any(|w| w == [0xFF, 0xC2]),
            "progressive SOF2 must not appear"
        );
        let sof = jpeg_sof_markers(data);
        assert!(sof.contains(&0xC0), "expected baseline SOF0 0xFFC0");
        assert!(!sof.contains(&0xC2), "progressive SOF2 is not allowed");
    }

    fn wide_bands(width: u32, height: u32) -> RgbImage {
        let mut img = RgbImage::new(width, height);
        for y in 0..height {
            for x in 0..width {
                let pixel = if x < width / 3 {
                    Rgb([220, 30, 30])
                } else if x < (2 * width) / 3 {
                    Rgb([30, 200, 40])
                } else {
                    Rgb([30, 50, 220])
                };
                img.put_pixel(x, y, pixel);
            }
        }
        img
    }

    fn is_near_black(p: Rgb<u8>) -> bool {
        p[0] <= 18 && p[1] <= 18 && p[2] <= 18
    }

    struct MockDecoder {
        frames: usize,
        noisy: bool,
    }

    impl VideoDecoder for MockDecoder {
        fn probe_video(&self, _path: &Path) -> Result<MediaProbe, MediaError> {
            Ok(MediaProbe {
                kind: MediaKind::Video,
                width: 320,
                height: 120,
                duration_sec: 1.0,
                has_audio: false,
            })
        }

        fn extract_preview_rgb(&self, _path: &Path, max_dim: u32) -> Result<VideoFrame, MediaError> {
            let img = wide_bands(max_dim.min(320), max_dim.min(120).max(1));
            Ok(VideoFrame {
                width: img.width(),
                height: img.height(),
                rgb24: img.into_raw(),
            })
        }

        fn decode_frames(
            &self,
            _path: &Path,
            width: u16,
            height: u16,
            fps: u16,
            fit_mode: FitMode,
            pan_x: f32,
            _trim_start: f64,
            _trim_end: Option<f64>,
        ) -> Result<Vec<VideoFrame>, MediaError> {
            let src = wide_bands(320, 120);
            let fitted = fit_rgb_image(&src, u32::from(width), u32::from(height), fit_mode, pan_x);
            let count = self.frames.max(fps as usize);
            let mut out = Vec::with_capacity(count);
            for i in 0..count {
                let mut rgb = fitted.as_raw().clone();
                if self.noisy {
                    for (j, b) in rgb.iter_mut().enumerate() {
                        *b = b.wrapping_add(((i * 17 + j * 13) % 251) as u8);
                    }
                }
                out.push(VideoFrame {
                    width: u32::from(width),
                    height: u32::from(height),
                    rgb24: rgb,
                });
            }
            Ok(out)
        }

        fn extract_mp3_audio(
            &self,
            _path: &Path,
            _out_path: &Path,
            _trim_start: f64,
            _trim_end: Option<f64>,
            _bitrate_kbps: u32,
            _sample_rate_hz: u32,
        ) -> Result<(), MediaError> {
            Err(MediaError::DecoderUnavailable)
        }
    }

    #[test]
    fn encode_baseline_jpeg_is_sof0_not_sof2() {
        let img = wide_bands(32, 32);
        let jpeg = encode_baseline_jpeg(32, 32, img.as_raw(), 75).unwrap();
        assert_baseline_sof0(&jpeg);
        let decoded = image::load_from_memory(&jpeg).unwrap();
        assert_eq!(decoded.width(), 32);
        assert_eq!(decoded.height(), 32);
    }

    #[test]
    fn crop_pan_and_letterbox_geometry() {
        let src = wide_bands(320, 120);
        let left = fit_rgb_image(&src, 128, 128, FitMode::Crop, -1.0);
        let center = fit_rgb_image(&src, 128, 128, FitMode::Crop, 0.0);
        let right = fit_rgb_image(&src, 128, 128, FitMode::Crop, 1.0);
        let boxed = fit_rgb_image(&src, 128, 128, FitMode::Letterbox, 0.0);

        for img in [&left, &center, &right] {
            for (x, y) in [(0, 0), (127, 0), (0, 127), (127, 127), (64, 64)] {
                assert!(!is_near_black(*img.get_pixel(x, y)));
            }
        }
        let left_px = left.get_pixel(8, 64);
        let center_px = center.get_pixel(64, 64);
        let right_px = right.get_pixel(120, 64);
        assert!(left_px[0] > left_px[2], "pan_x=-1 should keep the red band");
        assert!(
            center_px[1] > center_px[0],
            "pan_x=0 should keep the green band"
        );
        assert!(
            right_px[2] > right_px[0],
            "pan_x=1 should keep the blue band"
        );

        for y in [0, 8, 20, 107, 119, 127] {
            for x in [0, 64, 127] {
                assert!(
                    is_near_black(*boxed.get_pixel(x, y)),
                    "letterbox should keep black bars at ({x},{y})"
                );
            }
        }
        assert!(!is_near_black(*boxed.get_pixel(64, 64)));
        assert!(!is_near_black(*center.get_pixel(64, 4)));
        assert!(is_near_black(*boxed.get_pixel(64, 4)));
    }

    #[test]
    fn process_image_writes_baseline_jpeg() {
        let dir = tempfile::tempdir().unwrap();
        let src = dir.path().join("wide.png");
        wide_bands(320, 120).save(&src).unwrap();
        let prepared = process_image(&src, dir.path(), 128, 128, FitMode::Crop, 0.0, 80).unwrap();
        let data = fs::read(&prepared.path).unwrap();
        assert_eq!(prepared.bytes, data.len());
        assert!(prepared.filename.ends_with(".jpg"));
        assert_baseline_sof0(&data);
    }

    #[test]
    fn evav_size_budget_with_mock_decoder() {
        let dir = tempfile::tempdir().unwrap();
        let src = dir.path().join("clip.mp4");
        fs::write(&src, b"mock").unwrap();
        let decoder = MockDecoder {
            frames: 12,
            noisy: true,
        };
        let prepared = process_video_to_evav(
            &src,
            dir.path(),
            &decoder,
            128,
            128,
            FitMode::Crop,
            0.0,
            0.0,
            None,
            QualityPreset::Auto,
            40,
        )
        .unwrap();
        let packed = fs::read(&prepared.path).unwrap();
        assert!(validate_evav(&packed));
        assert!(packed.len() <= 40 * 1024);
        assert_eq!(prepared.bytes, packed.len());
        let info = inspect_evav(&packed).unwrap();
        assert_eq!(info.width, 128);
        assert_eq!(info.height, 128);
        assert_eq!(info.frame_count, prepared.frame_count);
        let frames = extract_evav_frames(&packed).unwrap();
        assert_baseline_sof0(&frames[0]);
        assert!(prepared.quality <= 75);
        assert!(VIDEO_QUALITY_LADDER.contains(&prepared.quality));
    }

    #[test]
    fn sanitize_stem_and_clamp_pan() {
        assert_eq!(sanitize_stem("My Clip!!.mp4", 32), "My_Clip");
        assert_eq!(sanitize_stem("___", 32), "media");
        assert_eq!(clamp_pan(2.5), 1.0);
        assert_eq!(clamp_pan(-4.0), -1.0);
        assert_eq!(clamp_pan(f32::NAN), 0.0);
        assert_eq!(FitMode::default(), FitMode::Crop);
        assert_eq!(QualityPreset::default(), QualityPreset::Auto);
    }

    #[test]
    fn probe_and_preview_still_image_and_audio_tile() {
        let dir = tempfile::tempdir().unwrap();
        let png = dir.path().join("still.png");
        wide_bands(64, 48).save(&png).unwrap();
        let decoder = MockDecoder {
            frames: 1,
            noisy: false,
        };
        let probe = probe_media(&png, &decoder).unwrap();
        assert_eq!(probe.kind, MediaKind::Image);
        assert_eq!(probe.width, 64);
        assert_eq!(probe.height, 48);

        let preview = dir.path().join("preview.jpg");
        extract_preview_jpeg(&png, &preview, &decoder).unwrap();
        assert_baseline_sof0(&fs::read(&preview).unwrap());

        // Audio preview does not need a real MP3 when kind is forced through a missing decoder
        // path; write a tiny invalid file and expect probe to fail rather than panic.
        let bogus = dir.path().join("tone.mp3");
        fs::write(&bogus, b"xxxx").unwrap();
        assert!(probe_media(&bogus, &decoder).is_err());
    }

    #[test]
    fn animated_gif_encodes_to_evav_without_ffmpeg() {
        use image::codecs::gif::GifEncoder;
        use image::{Delay, Frame, Rgba, RgbaImage};

        let dir = tempfile::tempdir().unwrap();
        let gif_path = dir.path().join("anim.gif");
        {
            let file = fs::File::create(&gif_path).unwrap();
            let mut encoder = GifEncoder::new(file);
            for color in [[220u8, 30, 30, 255], [30, 50, 220, 255]] {
                let mut buf = RgbaImage::from_pixel(64, 32, Rgba(color));
                for y in 0..32 {
                    for x in 0..64 {
                        buf.put_pixel(x, y, Rgba(color));
                    }
                }
                encoder
                    .encode_frame(Frame::from_parts(
                        buf,
                        0,
                        0,
                        Delay::from_numer_denom_ms(100, 1),
                    ))
                    .unwrap();
            }
        }

        let decoder = MockDecoder {
            frames: 1,
            noisy: false,
        };
        let probe = probe_media(&gif_path, &decoder).unwrap();
        assert_eq!(probe.kind, MediaKind::Video);
        assert_eq!(probe.width, 64);
        assert_eq!(probe.height, 32);

        let prepared = process_video_to_evav(
            &gif_path,
            dir.path(),
            &decoder,
            32,
            32,
            FitMode::Letterbox,
            0.0,
            0.0,
            None,
            QualityPreset::Sharper,
            80,
        )
        .unwrap();
        let packed = fs::read(&prepared.path).unwrap();
        assert!(validate_evav(&packed));
        assert!(packed.len() <= 80 * 1024);
        let frames = extract_evav_frames(&packed).unwrap();
        assert!(!frames.is_empty());
        assert_baseline_sof0(&frames[0]);
    }
}
