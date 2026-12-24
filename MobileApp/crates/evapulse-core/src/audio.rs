//! Pure-Rust MPEG-1/2 Layer III (`.mp3`) scanner, tag stripper, and frame trimmer.
//!
//! Designed to run instantly on Exynos 850 without a native LAME dependency.
//! ID3v2, ID3v1, and Xing/Info VBR header frames are stripped; trims snap to
//! MP3 frame boundaries.

/// Errors produced while inspecting or trimming an MP3 bitstream.
#[derive(Debug, thiserror::Error)]
pub enum AudioError {
    #[error("MP3 data is empty")]
    Empty,
    #[error("No MPEG Layer III frames found")]
    NoFrames,
    #[error("MP3 frame at offset {offset} is truncated")]
    TruncatedFrame { offset: usize },
    #[error("trim_end must be greater than trim_start")]
    InvalidTrim,
    #[error("Trim window contains no MP3 frames")]
    EmptyTrim,
    #[error("max_bytes is too small to hold a single MP3 frame")]
    MaxBytesTooSmall,
}

/// Metadata gathered from a scan of MPEG Layer III frames.
#[derive(Debug, Clone, PartialEq)]
pub struct Mp3Info {
    pub duration_sec: f64,
    pub sample_rate_hz: u32,
    pub bitrate_kbps: u32,
    pub frame_count: usize,
    pub channels: u8,
}

#[derive(Debug, Clone, Copy)]
struct FrameHeader {
    version_mpeg1: bool,
    has_crc: bool,
    bitrate_kbps: u32,
    sample_rate_hz: u32,
    channels: u8,
    frame_len: usize,
    samples: u32,
}

#[derive(Debug, Clone, Copy)]
struct FrameRef {
    offset: usize,
    len: usize,
    header: FrameHeader,
    is_xing: bool,
}

const MPEG1_L3_BITRATES: [u32; 16] = [
    0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0,
];
const MPEG2_L3_BITRATES: [u32; 16] = [
    0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0,
];
const MPEG1_SAMPLE_RATES: [u32; 4] = [44100, 48000, 32000, 0];
const MPEG2_SAMPLE_RATES: [u32; 4] = [22050, 24000, 16000, 0];
const MPEG25_SAMPLE_RATES: [u32; 4] = [11025, 12000, 8000, 0];

fn synchsafe_u32(bytes: &[u8]) -> u32 {
    ((u32::from(bytes[0]) & 0x7F) << 21)
        | ((u32::from(bytes[1]) & 0x7F) << 14)
        | ((u32::from(bytes[2]) & 0x7F) << 7)
        | (u32::from(bytes[3]) & 0x7F)
}

fn id3v2_len(data: &[u8]) -> usize {
    if data.len() < 10 || &data[0..3] != b"ID3" {
        return 0;
    }
    let mut size = 10 + synchsafe_u32(&data[6..10]) as usize;
    if data[5] & 0x10 != 0 {
        size = size.saturating_add(10);
    }
    size.min(data.len())
}

fn id3v1_start(data: &[u8]) -> usize {
    if data.len() >= 128 && &data[data.len() - 128..data.len() - 125] == b"TAG" {
        data.len() - 128
    } else {
        data.len()
    }
}

/// Strip ID3v2 prefix and ID3v1 suffix, returning the remaining MPEG payload slice.
pub fn strip_id3_tags(data: &[u8]) -> &[u8] {
    if data.is_empty() {
        return data;
    }
    let start = id3v2_len(data);
    let end = id3v1_start(data).max(start);
    if start >= end {
        &data[start.min(data.len())..start.min(data.len())]
    } else {
        &data[start..end]
    }
}

fn parse_header(data: &[u8], offset: usize) -> Option<FrameHeader> {
    if offset + 4 > data.len() {
        return None;
    }
    let b0 = data[offset];
    let b1 = data[offset + 1];
    let b2 = data[offset + 2];
    let b3 = data[offset + 3];
    if b0 != 0xFF || (b1 & 0xE0) != 0xE0 {
        return None;
    }

    let version_bits = (b1 >> 3) & 0x03;
    let layer_bits = (b1 >> 1) & 0x03;
    if version_bits == 0x01 || layer_bits != 0x01 {
        // Reserved MPEG version, or not Layer III.
        return None;
    }

    let bitrate_index = (b2 >> 4) & 0x0F;
    let sample_index = (b2 >> 2) & 0x03;
    if bitrate_index == 0 || bitrate_index == 0x0F || sample_index == 0x03 {
        return None;
    }

    let (version_mpeg1, bitrate_kbps, sample_rate_hz, samples, coeff) = match version_bits {
        0x03 => (
            true,
            MPEG1_L3_BITRATES[bitrate_index as usize],
            MPEG1_SAMPLE_RATES[sample_index as usize],
            1152,
            144u32,
        ),
        0x02 => (
            false,
            MPEG2_L3_BITRATES[bitrate_index as usize],
            MPEG2_SAMPLE_RATES[sample_index as usize],
            576,
            72u32,
        ),
        0x00 => (
            false,
            MPEG2_L3_BITRATES[bitrate_index as usize],
            MPEG25_SAMPLE_RATES[sample_index as usize],
            576,
            72u32,
        ),
        _ => return None,
    };
    if bitrate_kbps == 0 || sample_rate_hz == 0 {
        return None;
    }

    let padding = (b2 & 0x02) != 0;
    let frame_len = (coeff * bitrate_kbps * 1000 / sample_rate_hz + u32::from(padding)) as usize;
    if frame_len < 4 {
        return None;
    }
    let channel_mode = (b3 >> 6) & 0x03;
    Some(FrameHeader {
        version_mpeg1,
        has_crc: (b1 & 0x01) == 0,
        bitrate_kbps,
        sample_rate_hz,
        channels: if channel_mode == 0x03 { 1 } else { 2 },
        frame_len,
        samples,
    })
}

fn side_info_len(header: &FrameHeader) -> usize {
    match (header.version_mpeg1, header.channels) {
        (true, 1) => 17,
        (true, _) => 32,
        (false, 1) => 9,
        (false, _) => 17,
    }
}

fn is_xing_or_info(frame: &[u8], header: &FrameHeader) -> bool {
    let mut cursor = 4usize;
    if header.has_crc {
        cursor += 2;
    }
    cursor += side_info_len(header);
    if cursor + 4 > frame.len() {
        return false;
    }
    matches!(&frame[cursor..cursor + 4], b"Xing" | b"Info")
}

fn find_sync(data: &[u8], mut offset: usize) -> Option<usize> {
    while offset + 4 <= data.len() {
        if data[offset] == 0xFF && (data[offset + 1] & 0xE0) == 0xE0 {
            if parse_header(data, offset).is_some() {
                return Some(offset);
            }
        }
        offset += 1;
    }
    None
}

fn scan_frames(data: &[u8]) -> Result<Vec<FrameRef>, AudioError> {
    if data.is_empty() {
        return Err(AudioError::Empty);
    }
    let mut frames = Vec::new();
    let mut offset = find_sync(data, 0).ok_or(AudioError::NoFrames)?;
    while offset + 4 <= data.len() {
        let Some(header) = parse_header(data, offset) else {
            match find_sync(data, offset + 1) {
                Some(next) => {
                    offset = next;
                    continue;
                }
                None => break,
            }
        };
        if offset + header.frame_len > data.len() {
            if frames.is_empty() {
                return Err(AudioError::TruncatedFrame { offset });
            }
            break;
        }
        let frame = &data[offset..offset + header.frame_len];
        frames.push(FrameRef {
            offset,
            len: header.frame_len,
            header,
            is_xing: is_xing_or_info(frame, &header),
        });
        offset += header.frame_len;
        if offset + 4 <= data.len() && parse_header(data, offset).is_none() {
            match find_sync(data, offset) {
                Some(next) => offset = next,
                None => break,
            }
        }
    }
    if frames.is_empty() {
        Err(AudioError::NoFrames)
    } else {
        Ok(frames)
    }
}

fn audio_frames(frames: &[FrameRef]) -> impl Iterator<Item = &FrameRef> {
    frames.iter().filter(|frame| !frame.is_xing)
}

fn info_from_frames(frames: &[FrameRef]) -> Result<Mp3Info, AudioError> {
    let mut count = 0usize;
    let mut samples_total = 0u64;
    let mut bitrate_sum = 0u64;
    let mut sample_rate_hz = 0u32;
    let mut channels = 0u8;
    for frame in audio_frames(frames) {
        if count == 0 {
            sample_rate_hz = frame.header.sample_rate_hz;
            channels = frame.header.channels;
        }
        count += 1;
        samples_total += u64::from(frame.header.samples);
        bitrate_sum += u64::from(frame.header.bitrate_kbps);
    }
    if count == 0 {
        return Err(AudioError::NoFrames);
    }
    let duration_sec = if sample_rate_hz == 0 {
        0.0
    } else {
        samples_total as f64 / f64::from(sample_rate_hz)
    };
    Ok(Mp3Info {
        duration_sec,
        sample_rate_hz,
        bitrate_kbps: (bitrate_sum / count as u64) as u32,
        frame_count: count,
        channels,
    })
}

/// Inspect an MP3 buffer after skipping ID3 tags. Xing/Info frames are excluded from duration.
pub fn inspect_mp3(data: &[u8]) -> Result<Mp3Info, AudioError> {
    let payload = strip_id3_tags(data);
    if payload.is_empty() {
        return Err(AudioError::Empty);
    }
    let frames = scan_frames(payload)?;
    info_from_frames(&frames)
}

fn frame_start_sec(header: &FrameHeader, index_samples: u64) -> f64 {
    if header.sample_rate_hz == 0 {
        0.0
    } else {
        index_samples as f64 / f64::from(header.sample_rate_hz)
    }
}

/// Strip ID3v2/ID3v1 and Xing/Info, slice to `[trim_start_sec, trim_end_sec]`, and
/// truncate at a frame boundary when the result would exceed `max_bytes`.
pub fn trim_and_strip_mp3(
    data: &[u8],
    trim_start_sec: f64,
    trim_end_sec: Option<f64>,
    max_bytes: usize,
) -> Result<(Vec<u8>, Mp3Info), AudioError> {
    let payload = strip_id3_tags(data);
    if payload.is_empty() {
        return Err(AudioError::Empty);
    }
    let frames = scan_frames(payload)?;
    let start = trim_start_sec.max(0.0);
    if let Some(end) = trim_end_sec {
        if end <= start {
            return Err(AudioError::InvalidTrim);
        }
    }

    let mut selected: Vec<&FrameRef> = Vec::new();
    let mut samples_seen = 0u64;
    for frame in audio_frames(&frames) {
        let frame_start = frame_start_sec(&frame.header, samples_seen);
        let frame_end = frame_start_sec(
            &frame.header,
            samples_seen + u64::from(frame.header.samples),
        );
        samples_seen += u64::from(frame.header.samples);
        if frame_end <= start {
            continue;
        }
        if let Some(end) = trim_end_sec {
            if frame_start >= end {
                break;
            }
        }
        selected.push(frame);
    }
    if selected.is_empty() {
        return Err(AudioError::EmptyTrim);
    }

    let mut total = 0usize;
    let mut keep = 0usize;
    for frame in &selected {
        if total + frame.len > max_bytes {
            break;
        }
        total += frame.len;
        keep += 1;
    }
    if keep == 0 {
        return Err(AudioError::MaxBytesTooSmall);
    }
    selected.truncate(keep);

    let mut out = Vec::with_capacity(total);
    for frame in &selected {
        out.extend_from_slice(&payload[frame.offset..frame.offset + frame.len]);
    }

    let kept_refs: Vec<FrameRef> = selected.into_iter().copied().collect();
    let info = info_from_frames(&kept_refs)?;
    Ok((out, info))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// MPEG-1 Layer III, 64 kbps, 44100 Hz, mono, no padding. Frame length = 208.
    fn mpeg1_header_mono_64() -> [u8; 4] {
        [0xFF, 0xFB, 0x50, 0xC0]
    }

    fn make_frame(fill: u8) -> Vec<u8> {
        let mut frame = vec![fill; 208];
        frame[0..4].copy_from_slice(&mpeg1_header_mono_64());
        frame
    }

    fn make_xing_frame() -> Vec<u8> {
        let mut frame = make_frame(0);
        // MPEG1 mono side info is 17 bytes after the 4-byte header.
        frame[4 + 17..4 + 17 + 4].copy_from_slice(b"Xing");
        frame
    }

    fn id3v2_prefix(payload_len: usize) -> Vec<u8> {
        let mut tag = vec![0u8; 10 + payload_len];
        tag[0..3].copy_from_slice(b"ID3");
        tag[3] = 3;
        tag[4] = 0;
        tag[5] = 0;
        tag[6] = 0;
        tag[7] = 0;
        tag[8] = ((payload_len >> 7) & 0x7F) as u8;
        tag[9] = (payload_len & 0x7F) as u8;
        tag
    }

    fn id3v1_suffix() -> Vec<u8> {
        let mut tag = vec![0u8; 128];
        tag[0..3].copy_from_slice(b"TAG");
        tag
    }

    fn concat_mp3(frames: usize, with_xing: bool, with_id3: bool) -> Vec<u8> {
        let mut out = Vec::new();
        if with_id3 {
            out.extend_from_slice(&id3v2_prefix(16));
        }
        if with_xing {
            out.extend_from_slice(&make_xing_frame());
        }
        for i in 0..frames {
            out.extend_from_slice(&make_frame(0x11 + i as u8));
        }
        if with_id3 {
            out.extend_from_slice(&id3v1_suffix());
        }
        out
    }

    #[test]
    fn strip_id3_tags_removes_v2_and_v1() {
        let raw = concat_mp3(3, false, true);
        let stripped = strip_id3_tags(&raw);
        assert!(!stripped.starts_with(b"ID3"));
        assert_eq!(stripped.len(), 3 * 208);
        assert_eq!(&stripped[0..4], &mpeg1_header_mono_64());
        assert_ne!(&stripped[stripped.len() - 3..], b"TAG");
    }

    #[test]
    fn inspect_mp3_counts_audio_frames_and_skips_xing() {
        let raw = concat_mp3(10, true, true);
        let info = inspect_mp3(&raw).unwrap();
        assert_eq!(info.frame_count, 10);
        assert_eq!(info.sample_rate_hz, 44100);
        assert_eq!(info.bitrate_kbps, 64);
        assert_eq!(info.channels, 1);
        let expected = 10.0 * 1152.0 / 44100.0;
        assert!((info.duration_sec - expected).abs() < 1e-9);
    }

    #[test]
    fn trim_and_strip_slices_on_frame_boundaries() {
        let raw = concat_mp3(20, true, true);
        let frame_dur = 1152.0 / 44100.0;
        let (trimmed, info) = trim_and_strip_mp3(&raw, frame_dur * 2.0, Some(frame_dur * 6.0), 10_000)
            .unwrap();
        assert!(!trimmed.starts_with(b"ID3"));
        assert_eq!(info.frame_count, 4);
        assert_eq!(trimmed.len(), 4 * 208);
        assert!(inspect_mp3(&trimmed).unwrap().frame_count == 4);
        // Xing header must not survive the strip.
        assert!(!trimmed.windows(4).any(|w| w == b"Xing"));
    }

    #[test]
    fn trim_truncates_to_max_bytes_on_frame_boundary() {
        let raw = concat_mp3(10, false, false);
        let (trimmed, info) = trim_and_strip_mp3(&raw, 0.0, None, 208 * 3 + 10).unwrap();
        assert_eq!(info.frame_count, 3);
        assert_eq!(trimmed.len(), 208 * 3);
    }

    #[test]
    fn inspect_rejects_empty_and_non_mp3() {
        assert!(matches!(inspect_mp3(b""), Err(AudioError::Empty)));
        assert!(inspect_mp3(b"not an mp3").is_err());
    }

    #[test]
    fn trim_rejects_inverted_window() {
        let raw = concat_mp3(4, false, false);
        assert!(matches!(
            trim_and_strip_mp3(&raw, 1.0, Some(0.5), 10_000),
            Err(AudioError::InvalidTrim)
        ));
    }
}
