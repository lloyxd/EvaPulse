//! EvaPulse MJPEG container (`.evav` v1) packer, inspector, validator, and extractor.
//!
//! Binary layout (little-endian), matching `CompanionApp/backend/evav_codec.py`
//! and `WirelessSync/evav_format.h`:
//!
//! ```text
//! 0..3    char[4]   magic "EVAV"
//! 4..5    uint16    version (1)
//! 6..7    uint16    width
//! 8..9    uint16    height
//! 10..11  uint16    fps
//! 12..15  uint32    frame_count
//! 16..    uint32[N+1] absolute file offsets (offsets[0] == 16 + (N+1)*4, offsets[N] == file size)
//! then    concatenated baseline JPEG payloads
//! ```

use serde::{Deserialize, Serialize};

/// Container magic bytes.
pub const EVAV_MAGIC: &[u8; 4] = b"EVAV";
/// Supported container version.
pub const EVAV_VERSION: u16 = 1;
/// Fixed header size in bytes, before the offset table.
pub const EVAV_HEADER_SIZE: usize = 16;

/// Parsed metadata for a structurally valid `.evav` buffer.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct EvavInfo {
    pub version: u16,
    pub width: u16,
    pub height: u16,
    pub fps: u16,
    pub frame_count: u32,
    pub total_bytes: usize,
    pub avg_frame_bytes: f64,
}

/// Errors produced while packing or validating an `.evav` container.
#[derive(Debug, thiserror::Error)]
pub enum EvavError {
    #[error("Cannot pack empty frame list into EVAV")]
    EmptyFrames,
    #[error("width, height, and fps must be positive")]
    NonPositiveDimensions,
    #[error("EVAV frames must be non-empty JPEG payloads")]
    EmptyFramePayload,
    #[error("EVAV payload exceeds 32-bit offset range")]
    OffsetOverflow,
    #[error("EVAV data shorter than 16-byte header")]
    TruncatedHeader,
    #[error("Invalid EVAV magic")]
    InvalidMagic,
    #[error("Unsupported EVAV version: {0}")]
    UnsupportedVersion(u16),
    #[error("EVAV has zero frames")]
    ZeroFrames,
    #[error("EVAV width, height, and fps must be positive")]
    ZeroDimensions,
    #[error("EVAV truncated inside frame offset table")]
    TruncatedOffsetTable,
    #[error("First frame offset {found} != table_end {expected}")]
    InvalidFirstOffset { found: u32, expected: u32 },
    #[error("Final frame offset {found} != file size {expected}")]
    InvalidFinalOffset { found: u32, expected: usize },
    #[error("Non-monotonic offset at frame {index}: {start} -> {end}")]
    NonMonotonicOffset { index: u32, start: u32, end: u32 },
    #[error("Frame {index} extends past end of EVAV data")]
    FrameOutOfBounds { index: u32 },
}

fn read_u16_le(data: &[u8], offset: usize) -> u16 {
    u16::from_le_bytes([data[offset], data[offset + 1]])
}

fn read_u32_le(data: &[u8], offset: usize) -> u32 {
    u32::from_le_bytes([
        data[offset],
        data[offset + 1],
        data[offset + 2],
        data[offset + 3],
    ])
}

fn write_u16_le(out: &mut [u8], offset: usize, value: u16) {
    out[offset..offset + 2].copy_from_slice(&value.to_le_bytes());
}

fn write_u32_le(out: &mut [u8], offset: usize, value: u32) {
    out[offset..offset + 4].copy_from_slice(&value.to_le_bytes());
}

fn table_end_for(count: u32) -> Result<usize, EvavError> {
    let entries = (count as usize)
        .checked_add(1)
        .ok_or(EvavError::OffsetOverflow)?;
    let table_bytes = entries.checked_mul(4).ok_or(EvavError::OffsetOverflow)?;
    EVAV_HEADER_SIZE
        .checked_add(table_bytes)
        .ok_or(EvavError::OffsetOverflow)
}

fn parse_offsets(data: &[u8], count: u32) -> Result<Vec<u32>, EvavError> {
    let table_end = table_end_for(count)?;
    if data.len() < table_end {
        return Err(EvavError::TruncatedOffsetTable);
    }
    let mut offsets = Vec::with_capacity(count as usize + 1);
    for i in 0..=count {
        offsets.push(read_u32_le(data, EVAV_HEADER_SIZE + (i as usize) * 4));
    }
    Ok(offsets)
}

fn validate_offsets(data: &[u8], count: u32, offsets: &[u32]) -> Result<(), EvavError> {
    let table_end = table_end_for(count)? as u32;
    if offsets[0] != table_end {
        return Err(EvavError::InvalidFirstOffset {
            found: offsets[0],
            expected: table_end,
        });
    }
    if offsets[count as usize] as usize != data.len() {
        return Err(EvavError::InvalidFinalOffset {
            found: offsets[count as usize],
            expected: data.len(),
        });
    }
    for i in 0..count {
        let start = offsets[i as usize];
        let end = offsets[i as usize + 1];
        if end <= start {
            return Err(EvavError::NonMonotonicOffset { index: i, start, end });
        }
        if (end as usize) > data.len() {
            return Err(EvavError::FrameOutOfBounds { index: i });
        }
    }
    Ok(())
}

/// Pack baseline JPEG frames into an `.evav` v1 container.
pub fn pack_evav(frames: &[Vec<u8>], width: u16, height: u16, fps: u16) -> Result<Vec<u8>, EvavError> {
    if frames.is_empty() {
        return Err(EvavError::EmptyFrames);
    }
    if width == 0 || height == 0 || fps == 0 {
        return Err(EvavError::NonPositiveDimensions);
    }

    let count = frames.len() as u32;
    let data_start = table_end_for(count)?;
    let mut payload_bytes = 0usize;
    for frame in frames {
        if frame.is_empty() {
            return Err(EvavError::EmptyFramePayload);
        }
        payload_bytes = payload_bytes
            .checked_add(frame.len())
            .ok_or(EvavError::OffsetOverflow)?;
    }
    let total = data_start
        .checked_add(payload_bytes)
        .ok_or(EvavError::OffsetOverflow)?;
    if total > u32::MAX as usize {
        return Err(EvavError::OffsetOverflow);
    }

    let mut out = vec![0u8; total];
    out[0..4].copy_from_slice(EVAV_MAGIC);
    write_u16_le(&mut out, 4, EVAV_VERSION);
    write_u16_le(&mut out, 6, width);
    write_u16_le(&mut out, 8, height);
    write_u16_le(&mut out, 10, fps);
    write_u32_le(&mut out, 12, count);

    let mut cursor = data_start;
    for (i, frame) in frames.iter().enumerate() {
        write_u32_le(&mut out, EVAV_HEADER_SIZE + i * 4, cursor as u32);
        out[cursor..cursor + frame.len()].copy_from_slice(frame);
        cursor += frame.len();
    }
    write_u32_le(
        &mut out,
        EVAV_HEADER_SIZE + frames.len() * 4,
        cursor as u32,
    );
    Ok(out)
}

/// Parse and validate an `.evav` buffer, returning metadata.
pub fn inspect_evav(data: &[u8]) -> Result<EvavInfo, EvavError> {
    if data.len() < EVAV_HEADER_SIZE {
        return Err(EvavError::TruncatedHeader);
    }
    if &data[0..4] != EVAV_MAGIC {
        return Err(EvavError::InvalidMagic);
    }

    let version = read_u16_le(data, 4);
    let width = read_u16_le(data, 6);
    let height = read_u16_le(data, 8);
    let fps = read_u16_le(data, 10);
    let count = read_u32_le(data, 12);

    if version != EVAV_VERSION {
        return Err(EvavError::UnsupportedVersion(version));
    }
    if count == 0 {
        return Err(EvavError::ZeroFrames);
    }
    if width == 0 || height == 0 || fps == 0 {
        return Err(EvavError::ZeroDimensions);
    }

    let offsets = parse_offsets(data, count)?;
    validate_offsets(data, count, &offsets)?;

    let payload_bytes = offsets[count as usize] - offsets[0];
    Ok(EvavInfo {
        version,
        width,
        height,
        fps,
        frame_count: count,
        total_bytes: data.len(),
        avg_frame_bytes: f64::from(payload_bytes) / f64::from(count),
    })
}

/// Return `true` if `data` is a structurally valid `.evav` container.
pub fn validate_evav(data: &[u8]) -> bool {
    inspect_evav(data).is_ok()
}

/// Unpack and return each JPEG frame payload from an `.evav` buffer.
pub fn extract_evav_frames(data: &[u8]) -> Result<Vec<Vec<u8>>, EvavError> {
    let info = inspect_evav(data)?;
    let offsets = parse_offsets(data, info.frame_count)?;
    let mut frames = Vec::with_capacity(info.frame_count as usize);
    for i in 0..info.frame_count {
        let start = offsets[i as usize] as usize;
        let end = offsets[i as usize + 1] as usize;
        frames.push(data[start..end].to_vec());
    }
    Ok(frames)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn dummy_jpeg(tag: u8, len: usize) -> Vec<u8> {
        let mut frame = vec![0xFFu8, 0xD8, tag];
        frame.resize(len.max(4), tag);
        frame[0] = 0xFF;
        frame[1] = 0xD8;
        let last = frame.len() - 1;
        frame[last - 1] = 0xFF;
        frame[last] = 0xD9;
        frame
    }

    fn sample_frames() -> Vec<Vec<u8>> {
        vec![dummy_jpeg(1, 32), dummy_jpeg(2, 48), dummy_jpeg(3, 40)]
    }

    #[test]
    fn pack_writes_evav_v1_header() {
        let frames = sample_frames();
        let packed = pack_evav(&frames, 128, 128, 10).unwrap();
        assert_eq!(&packed[0..4], EVAV_MAGIC);
        assert_eq!(read_u16_le(&packed, 4), EVAV_VERSION);
        assert_eq!(read_u16_le(&packed, 6), 128);
        assert_eq!(read_u16_le(&packed, 8), 128);
        assert_eq!(read_u16_le(&packed, 10), 10);
        assert_eq!(read_u32_le(&packed, 12), 3);
        assert_eq!(EVAV_HEADER_SIZE, 16);
    }

    #[test]
    fn inspect_returns_metadata() {
        let packed = pack_evav(&sample_frames(), 128, 128, 10).unwrap();
        let info = inspect_evav(&packed).unwrap();
        assert_eq!(info.version, 1);
        assert_eq!(info.width, 128);
        assert_eq!(info.height, 128);
        assert_eq!(info.fps, 10);
        assert_eq!(info.frame_count, 3);
        assert_eq!(info.total_bytes, packed.len());
        assert!(info.avg_frame_bytes > 0.0);
    }

    #[test]
    fn extract_round_trips_jpeg_payloads() {
        let frames = sample_frames();
        let packed = pack_evav(&frames, 128, 128, 10).unwrap();
        assert!(validate_evav(&packed));
        let extracted = extract_evav_frames(&packed).unwrap();
        assert_eq!(extracted, frames);
    }

    #[test]
    fn offset_table_is_monotonic_and_covers_file() {
        let frames = sample_frames();
        let packed = pack_evav(&frames, 64, 64, 8).unwrap();
        let count = 3u32;
        let table_end = EVAV_HEADER_SIZE + (count as usize + 1) * 4;
        let offsets = parse_offsets(&packed, count).unwrap();
        assert_eq!(offsets[0] as usize, table_end);
        assert_eq!(offsets[count as usize] as usize, packed.len());
        for i in 0..count as usize {
            assert!(offsets[i] < offsets[i + 1]);
            assert_eq!(
                &packed[offsets[i] as usize..offsets[i + 1] as usize],
                frames[i].as_slice()
            );
        }
    }

    #[test]
    fn reject_invalid_magic() {
        let packed = pack_evav(&sample_frames(), 128, 128, 10).unwrap();
        let mut corrupted = packed.clone();
        corrupted[0..4].copy_from_slice(b"XXXX");
        assert!(!validate_evav(&corrupted));
        assert!(matches!(inspect_evav(&corrupted), Err(EvavError::InvalidMagic)));
        assert!(extract_evav_frames(&corrupted).is_err());
    }

    #[test]
    fn reject_truncated_and_empty_buffers() {
        let packed = pack_evav(&sample_frames(), 128, 128, 10).unwrap();
        assert!(!validate_evav(&packed[..packed.len() - 8]));
        assert!(!validate_evav(&packed[..10]));
        assert!(!validate_evav(b"EVAV"));
        assert!(!validate_evav(b""));
        assert!(inspect_evav(b"").is_err());
        assert!(extract_evav_frames(b"").is_err());
    }

    #[test]
    fn pack_rejects_empty_and_non_positive() {
        let frames = sample_frames();
        assert!(matches!(
            pack_evav(&[], 128, 128, 10),
            Err(EvavError::EmptyFrames)
        ));
        assert!(matches!(
            pack_evav(&[Vec::new()], 128, 128, 10),
            Err(EvavError::EmptyFramePayload)
        ));
        assert!(matches!(
            pack_evav(&frames, 0, 128, 10),
            Err(EvavError::NonPositiveDimensions)
        ));
        assert!(matches!(
            pack_evav(&frames, 128, 128, 0),
            Err(EvavError::NonPositiveDimensions)
        ));
    }

    #[test]
    fn reject_zero_frame_count_and_bad_version() {
        let mut header = vec![0u8; EVAV_HEADER_SIZE];
        header[0..4].copy_from_slice(EVAV_MAGIC);
        write_u16_le(&mut header, 4, EVAV_VERSION);
        write_u16_le(&mut header, 6, 128);
        write_u16_le(&mut header, 8, 128);
        write_u16_le(&mut header, 10, 10);
        write_u32_le(&mut header, 12, 0);
        assert!(!validate_evav(&header));
        assert!(matches!(inspect_evav(&header), Err(EvavError::ZeroFrames)));

        let packed = pack_evav(&sample_frames(), 128, 128, 10).unwrap();
        let mut bad_version = packed;
        write_u16_le(&mut bad_version, 4, 99);
        assert!(!validate_evav(&bad_version));
        assert!(matches!(
            inspect_evav(&bad_version),
            Err(EvavError::UnsupportedVersion(99))
        ));
    }
}
