//! Android [`VideoDecoder`] backed by hardware `MediaMetadataRetriever`.

use std::fs;
use std::path::Path;

use evapulse_core::media::{
    fit_rgb_image, FitMode, MediaError, MediaKind, MediaProbe, VideoDecoder, VideoFrame,
};
use image::RgbImage;
use jni::objects::JValue;
use jni::sys::{jdouble, jint};

use crate::jni_bridge;

/// Hardware decoder that keeps only one scaled frame in RAM at a time.
pub struct AndroidMediaDecoder;

impl AndroidMediaDecoder {
    pub fn new() -> Self {
        Self
    }
}

impl Default for AndroidMediaDecoder {
    fn default() -> Self {
        Self::new()
    }
}

fn media_err(message: impl Into<String>) -> MediaError {
    MediaError::Decode(message.into())
}

fn parse_probe_json(raw: &str) -> Result<MediaProbe, MediaError> {
    let kind = json_string(raw, "kind").unwrap_or_else(|| "video".into());
    let width = json_u32(raw, "width").unwrap_or(0);
    let height = json_u32(raw, "height").unwrap_or(0);
    let duration_sec = json_f64(raw, "duration_sec").unwrap_or(0.0);
    let has_audio = json_bool(raw, "has_audio").unwrap_or(false);
    let kind = match kind.as_str() {
        "audio" => MediaKind::Audio,
        "image" => MediaKind::Image,
        _ => MediaKind::Video,
    };
    Ok(MediaProbe {
        kind,
        width,
        height,
        duration_sec,
        has_audio,
    })
}

fn json_string(raw: &str, key: &str) -> Option<String> {
    let needle = format!("\"{key}\":");
    let rest = raw.split(&needle).nth(1)?.trim_start();
    if let Some(stripped) = rest.strip_prefix('"') {
        let end = stripped.find('"')?;
        Some(stripped[..end].to_string())
    } else {
        None
    }
}

fn json_u32(raw: &str, key: &str) -> Option<u32> {
    json_number(raw, key).map(|v| v as u32)
}

fn json_f64(raw: &str, key: &str) -> Option<f64> {
    json_number(raw, key)
}

fn json_bool(raw: &str, key: &str) -> Option<bool> {
    let needle = format!("\"{key}\":");
    let rest = raw.split(&needle).nth(1)?.trim_start();
    if rest.starts_with("true") {
        Some(true)
    } else if rest.starts_with("false") {
        Some(false)
    } else {
        None
    }
}

fn json_number(raw: &str, key: &str) -> Option<f64> {
    let needle = format!("\"{key}\":");
    let rest = raw.split(&needle).nth(1)?.trim_start();
    let token: String = rest
        .chars()
        .take_while(|c| c.is_ascii_digit() || *c == '.' || *c == '-' || *c == 'e' || *c == 'E')
        .collect();
    token.parse().ok()
}

fn unpack_rgb(packed: &[u8]) -> Result<VideoFrame, MediaError> {
    if packed.len() < 8 {
        return Err(media_err("Android decoder returned an empty frame"));
    }
    let width = u32::from_le_bytes(packed[0..4].try_into().unwrap());
    let height = u32::from_le_bytes(packed[4..8].try_into().unwrap());
    let expected = 8 + (width as usize) * (height as usize) * 3;
    if packed.len() < expected || width == 0 || height == 0 {
        return Err(media_err("Android decoder returned a truncated RGB frame"));
    }
    Ok(VideoFrame {
        width,
        height,
        rgb24: packed[8..expected].to_vec(),
    })
}

fn frame_to_image(frame: &VideoFrame) -> Result<RgbImage, MediaError> {
    RgbImage::from_raw(frame.width, frame.height, frame.rgb24.clone())
        .ok_or_else(|| media_err("RGB frame dimensions do not match the pixel buffer"))
}

fn image_to_frame(img: RgbImage) -> VideoFrame {
    VideoFrame {
        width: img.width(),
        height: img.height(),
        rgb24: img.into_raw(),
    }
}

fn call_probe(path: &Path) -> Result<MediaProbe, MediaError> {
    let path_str = path.to_string_lossy();
    jni_bridge::with_activity(|env, activity| {
        let jpath = jni_bridge::new_string(env, &path_str)?;
        let value = env
            .call_method(
                activity,
                "probeVideo",
                "(Ljava/lang/String;)Ljava/lang/String;",
                &[JValue::Object(&jpath)],
            )
            .map_err(|err| format!("probeVideo failed: {err}"))?
            .l()
            .map_err(|err| format!("probeVideo did not return a string: {err}"))?;
        if value.is_null() {
            return Err("probeVideo returned null".into());
        }
        env.get_string(&value.into())
            .map(String::from)
            .map_err(|err| format!("probeVideo string failed: {err}"))
    })
    .map_err(media_err)
    .and_then(|raw| parse_probe_json(&raw))
}

fn call_preview(path: &Path, max_dim: u32) -> Result<VideoFrame, MediaError> {
    let path_str = path.to_string_lossy();
    jni_bridge::with_activity(|env, activity| {
        let jpath = jni_bridge::new_string(env, &path_str)?;
        let value = env
            .call_method(
                activity,
                "extractPreviewRgb",
                "(Ljava/lang/String;I)[B",
                &[JValue::Object(&jpath), JValue::Int(max_dim as jint)],
            )
            .map_err(|err| format!("extractPreviewRgb failed: {err}"))?
            .l()
            .map_err(|err| format!("extractPreviewRgb did not return bytes: {err}"))?;
        if value.is_null() {
            return Err("extractPreviewRgb returned null".into());
        }
        let array = jni::objects::JByteArray::from(value);
        env.convert_byte_array(&array)
            .map_err(|err| format!("extractPreviewRgb copy failed: {err}"))
    })
    .map_err(media_err)
    .and_then(|packed| unpack_rgb(&packed))
}

fn call_frame(path: &Path, time_us: i64, max_dim: u32) -> Result<VideoFrame, MediaError> {
    let path_str = path.to_string_lossy();
    jni_bridge::with_activity(|env, activity| {
        let jpath = jni_bridge::new_string(env, &path_str)?;
        let value = env
            .call_method(
                activity,
                "decodeFrameRgb",
                "(Ljava/lang/String;JI)[B",
                &[
                    JValue::Object(&jpath),
                    JValue::Long(time_us),
                    JValue::Int(max_dim as jint),
                ],
            )
            .map_err(|err| format!("decodeFrameRgb failed: {err}"))?
            .l()
            .map_err(|err| format!("decodeFrameRgb did not return bytes: {err}"))?;
        if value.is_null() {
            return Err("decodeFrameRgb returned null".into());
        }
        let array = jni::objects::JByteArray::from(value);
        env.convert_byte_array(&array)
            .map_err(|err| format!("decodeFrameRgb copy failed: {err}"))
    })
    .map_err(media_err)
    .and_then(|packed| unpack_rgb(&packed))
}

impl VideoDecoder for AndroidMediaDecoder {
    fn probe_video(&self, path: &Path) -> Result<MediaProbe, MediaError> {
        call_probe(path)
    }

    fn extract_preview_rgb(&self, path: &Path, max_dim: u32) -> Result<VideoFrame, MediaError> {
        call_preview(path, max_dim.max(16))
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
        let probe = self.probe_video(path)?;
        let duration = probe.duration_sec.max(0.0);
        let start = trim_start.max(0.0);
        let end = trim_end.unwrap_or(duration).min(duration).max(start);
        let fps = fps.max(1) as f64;
        let span = (end - start).max(1.0 / fps);
        let count = ((span * fps).round() as usize).max(1);
        let max_dim = u32::from(width.max(height)).saturating_mul(3).max(192);
        let mut frames = Vec::with_capacity(count);
        for index in 0..count {
            let t = start + (index as f64) / fps;
            let time_us = (t * 1_000_000.0) as i64;
            let raw = call_frame(path, time_us, max_dim)?;
            let img = frame_to_image(&raw)?;
            let fitted = fit_rgb_image(&img, u32::from(width), u32::from(height), fit_mode, pan_x);
            frames.push(image_to_frame(fitted));
        }
        Ok(frames)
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
        if path
            .extension()
            .and_then(|ext| ext.to_str())
            .map(|ext| ext.eq_ignore_ascii_case("mp3"))
            .unwrap_or(false)
        {
            fs::copy(path, out_path).map_err(MediaError::from)?;
            return Ok(());
        }
        let src = path.to_string_lossy().into_owned();
        let dst = out_path.to_string_lossy().into_owned();
        let end = trim_end.unwrap_or(-1.0);
        jni_bridge::with_activity(|env, activity| {
            let jsrc = jni_bridge::new_string(env, &src)?;
            let jdst = jni_bridge::new_string(env, &dst)?;
            env.call_method(
                activity,
                "extractMp3Audio",
                "(Ljava/lang/String;Ljava/lang/String;DDII)V",
                &[
                    JValue::Object(&jsrc),
                    JValue::Object(&jdst),
                    JValue::Double(trim_start as jdouble),
                    JValue::Double(end as jdouble),
                    JValue::Int(bitrate_kbps as jint),
                    JValue::Int(sample_rate_hz as jint),
                ],
            )
            .map_err(|err| format!("extractMp3Audio failed: {err}"))?;
            Ok(())
        })
        .map_err(media_err)
    }
}
