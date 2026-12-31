/*
  EvaPulse TotoroBuddy — packed RLE sprite decoder and strip blitter.
  Palettes and destination buffers store BIG-ENDIAN RGB565 so the ST7789
  fast path can stream pixels with zero extra swapping.

  Frame layout (Drone 1 export):
    blob + frame.data_offset
      row table: bbox_h little-endian uint16_t offsets, each relative to
      frame.data_offset (table sits at data_offset + row_table_off).
    Row opcodes:
      0x00            end of row
      0x01..0x7F      transparent skip of `op` pixels
      0x80..0xBF      solid run of (op-0x80)+1 pixels, next byte = colorIdx
      0xC0..0xFF      literal run of (op-0xC0)+1 pixels, then count colorIdx
                      bytes (0 = transparent, >0 = palette[colorIdx])
*/
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <cmath>

#include "../app_types.h"
#include "../board_pins.h"

namespace totoro {

inline uint16_t swap16(uint16_t v) {
  return (uint16_t)((v >> 8) | (v << 8));
}

inline uint16_t rgb565BE(uint8_t r, uint8_t g, uint8_t b) {
  uint16_t c = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  return (uint16_t)((c >> 8) | (c << 8));
}

// Fast RGB565 lerp in big-endian space. alpha8 = 0 keeps dst, 255 keeps src.
inline uint16_t blendBE(uint16_t dstBE, uint16_t srcBE, uint8_t alpha8) {
  if (alpha8 == 0) return dstBE;
  if (alpha8 == 255) return srcBE;

  const uint16_t d = swap16(dstBE);
  const uint16_t s = swap16(srcBE);
  const uint16_t dr = (uint16_t)((d >> 11) & 0x1F);
  const uint16_t dg = (uint16_t)((d >> 5) & 0x3F);
  const uint16_t db = (uint16_t)(d & 0x1F);
  const uint16_t sr = (uint16_t)((s >> 11) & 0x1F);
  const uint16_t sg = (uint16_t)((s >> 5) & 0x3F);
  const uint16_t sb = (uint16_t)(s & 0x1F);
  const uint16_t a = alpha8;
  const uint16_t ia = (uint16_t)(255u - a);
  const uint16_t r = (uint16_t)((dr * ia + sr * a + 127u) / 255u);
  const uint16_t g = (uint16_t)((dg * ia + sg * a + 127u) / 255u);
  const uint16_t b = (uint16_t)((db * ia + sb * a + 127u) / 255u);
  return swap16((uint16_t)((r << 11) | (g << 5) | b));
}

inline uint16_t darkenBE(uint16_t dstBE, uint8_t amount) {
  return blendBE(dstBE, rgb565BE(0, 0, 0), amount);
}

inline uint16_t readU16LE(const uint8_t *p) {
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

inline int16_t gfxRoundToI16(float v) {
  if (!std::isfinite(v)) return 0;
  if (v < -32000.0f) v = -32000.0f;
  if (v > 32000.0f) v = 32000.0f;
  return (int16_t)((v >= 0.0f) ? (v + 0.5f) : (v - 0.5f));
}

inline int16_t gfxClampI16(int16_t v, int16_t lo, int16_t hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

// Integer square root (floor). Used by the ellipse-shadow span walk.
inline int32_t gfxIsqrt32(int32_t v) {
  if (v <= 0) return 0;
  int32_t x = v;
  int32_t y = (x + 1) / 2;
  while (y < x) {
    x = y;
    y = (x + v / x) / 2;
  }
  return x;
}

inline void plotStripPixel(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                           int16_t stripW, int16_t x, int16_t y, uint16_t colorBE) {
  if (!stripBuf) return;
  if (x < 0 || x >= stripW) return;
  if (y < stripY || y >= (int16_t)(stripY + stripH)) return;
  if (y < 0 || y >= SCREEN_H) return;
  stripBuf[(int)(y - stripY) * (int)stripW + (int)x] = colorBE;
}

inline uint16_t *stripPixelPtr(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                               int16_t stripW, int16_t x, int16_t y) {
  if (!stripBuf) return nullptr;
  if (x < 0 || x >= stripW) return nullptr;
  if (y < stripY || y >= (int16_t)(stripY + stripH)) return nullptr;
  if (y < 0 || y >= SCREEN_H) return nullptr;
  return &stripBuf[(int)(y - stripY) * (int)stripW + (int)x];
}

// Decode one packed RLE row into destX mapping. srcX walks 0 .. bbox_w-1.
// blobEnd == nullptr keeps the historical unbounded walk (blobSize == 0).
inline void blitRleRowToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                              int16_t stripW, const uint8_t *row,
                              uint8_t bboxW, const uint16_t *paletteBE,
                              uint8_t paletteLen, int16_t destY,
                              int16_t originX, uint8_t bboxX, uint8_t frameW,
                              bool facingLeft, uint8_t alphaMode,
                              const uint8_t *blobEnd = nullptr) {
  if (!row || !stripBuf || !paletteBE || bboxW == 0) return;
  if (destY < stripY || destY >= (int16_t)(stripY + stripH)) return;
  if (destY < 0 || destY >= SCREEN_H) return;
  if (blobEnd && row >= blobEnd) return;

  uint16_t *rowOut = &stripBuf[(int)(destY - stripY) * (int)stripW];
  int srcX = 0;
  int guard = 0;
  const int guardMax = (int)bboxW * 4 + 8;

  while (srcX < (int)bboxW && guard++ < guardMax) {
    if (blobEnd && row >= blobEnd) break;
    const uint8_t op = *row++;
    if (op == 0x00) break;

    if (op <= 0x7F) {
      srcX += (int)op;
      continue;
    }

    if (op <= 0xBF) {
      const int count = (int)(op - 0x80) + 1;
      if (blobEnd && row >= blobEnd) break;
      const uint8_t colorIdx = *row++;
      if (colorIdx >= paletteLen) {
        srcX += count;
        continue;
      }
      if (colorIdx != 0 && colorIdx < paletteLen) {
        const uint16_t color = paletteBE[colorIdx];
        int n = count;
        if (srcX + n > (int)bboxW) n = (int)bboxW - srcX;

        // Opaque unclipped solid runs: tight pointer fill, no per-pixel tests.
        if (n > 0 && alphaMode == 0) {
          const int canon0 = (int)bboxX + srcX;
          const int dest0 = facingLeft
                                ? (int)originX + ((int)frameW - 1 - canon0)
                                : (int)originX + canon0;
          const int dest1 = facingLeft ? (dest0 - (n - 1)) : (dest0 + (n - 1));
          const int lo = dest0 < dest1 ? dest0 : dest1;
          const int hi = dest0 < dest1 ? dest1 : dest0;
          if (lo >= 0 && hi < (int)stripW) {
            uint16_t *dstPtr = rowOut + dest0;
            if (!facingLeft) {
              for (int i = 0; i < n; ++i) *dstPtr++ = color;
            } else {
              for (int i = 0; i < n; ++i) *dstPtr-- = color;
            }
            srcX += n;
            continue;
          }
        }

        for (int i = 0; i < count && srcX < (int)bboxW; ++i, ++srcX) {
          const int canonX = (int)bboxX + srcX;
          const int destX = facingLeft
                                ? (int)originX + ((int)frameW - 1 - canonX)
                                : (int)originX + canonX;
          if (destX < 0 || destX >= (int)stripW) continue;
          if (alphaMode == 1 && (((destX + destY) & 1) != 0)) continue;
          rowOut[destX] = color;
        }
      } else {
        srcX += count;
      }
      continue;
    }

    // 0xC0..0xFF literal run
    const int count = (int)(op - 0xC0) + 1;
    for (int i = 0; i < count && srcX < (int)bboxW; ++i, ++srcX) {
      if (blobEnd && row >= blobEnd) return;
      const uint8_t colorIdx = *row++;
      if (colorIdx >= paletteLen) continue;
      if (colorIdx == 0) continue;
      const int canonX = (int)bboxX + srcX;
      const int destX = facingLeft
                            ? (int)originX + ((int)frameW - 1 - canonX)
                            : (int)originX + canonX;
      if (destX < 0 || destX >= (int)stripW) continue;
      if (alphaMode == 1 && (((destX + destY) & 1) != 0)) continue;
      rowOut[destX] = paletteBE[colorIdx];
    }
  }
}

inline void blitRleSpriteToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                                 int16_t stripW, const uint8_t *blob,
                                 const PackedFrameDesc &frame,
                                 const PackedCharDesc &charDesc,
                                 const uint16_t *paletteBE, float footX,
                                 float footY, bool facingLeft, float squashY,
                                 float visualOffY, uint8_t alphaMode,
                                 uint32_t blobSize = 0) {
  if (!stripBuf || !blob || !paletteBE) return;
  if (stripH <= 0 || stripW <= 0) return;
  if (frame.bbox_w == 0 || frame.bbox_h == 0) return;
  if (charDesc.frame_w == 0 || charDesc.frame_h == 0) return;
  if (charDesc.palette_len == 0) return;

  const uint8_t *blobEnd = nullptr;
  if (blobSize > 0) {
    const uint32_t tableBytes = (uint32_t)frame.bbox_h * 2u;
    const uint32_t tableOff = frame.data_offset + (uint32_t)frame.row_table_off;
    if (tableOff < frame.data_offset) return;
    if (tableOff + tableBytes < tableOff) return;
    if (frame.data_offset + frame.row_table_off + tableBytes > blobSize) return;
    blobEnd = blob + blobSize;
  }

  if (squashY < 0.15f) squashY = 0.15f;
  if (squashY > 2.50f) squashY = 2.50f;

  const int16_t footXi = gfxRoundToI16(footX);
  const float footDrawY = footY + visualOffY;
  const int16_t originX = (int16_t)(footXi - (int16_t)(charDesc.frame_w / 2));

  // Screen Y of canonical row 0 / last row after squash around the foot.
  const float topF =
      footDrawY + (0.0f - (float)charDesc.foot_y) * squashY;
  const float botF =
      footDrawY + ((float)charDesc.frame_h - 1.0f - (float)charDesc.foot_y) * squashY;
  int16_t destTop = gfxRoundToI16(topF < botF ? topF : botF);
  int16_t destBot = gfxRoundToI16(topF < botF ? botF : topF);

  const int16_t stripBot = (int16_t)(stripY + stripH - 1);
  if (destBot < stripY || destTop > stripBot) return;
  if (destTop < stripY) destTop = stripY;
  if (destBot > stripBot) destBot = stripBot;
  if (destTop < 0) destTop = 0;
  if (destBot >= SCREEN_H) destBot = (int16_t)(SCREEN_H - 1);

  const uint8_t *frameBase = blob + frame.data_offset;
  const uint8_t *rowTable = frameBase + frame.row_table_off;
  const uint8_t paletteLen = charDesc.palette_len;
  const float invSquashY = 1.0f / squashY;

  for (int16_t destY = destTop; destY <= destBot; ++destY) {
    const float canonYF =
        (float)charDesc.foot_y + ((float)destY - footDrawY) * invSquashY;
    const int canonY = (int)gfxRoundToI16(canonYF);
    if (canonY < (int)frame.bbox_y) continue;
    const int srcRow = canonY - (int)frame.bbox_y;
    if (srcRow < 0 || srcRow >= (int)frame.bbox_h) continue;

    const uint16_t rowOff = readU16LE(rowTable + (size_t)srcRow * 2u);
    if (blobSize > 0) {
      if ((uint32_t)rowOff >= blobSize) continue;
      if (frame.data_offset + (uint32_t)rowOff < frame.data_offset) continue;
      if (frame.data_offset + (uint32_t)rowOff >= blobSize) continue;
    }
    const uint8_t *rowPtr = frameBase + rowOff;
    if (blobEnd && (rowPtr < blob || rowPtr >= blobEnd)) continue;
    blitRleRowToStrip(stripBuf, stripY, stripH, stripW, rowPtr, frame.bbox_w,
                      paletteBE, paletteLen, destY, originX, frame.bbox_x,
                      charDesc.frame_w, facingLeft, alphaMode, blobEnd);
  }
}

inline void blitActorToStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                             int16_t stripW, const uint8_t *blob,
                             const PackedFrameDesc &frame,
                             const PackedCharDesc &charDesc,
                             const uint16_t *paletteBE,
                             const ActorRenderState &actor,
                             uint32_t blobSize = 0) {
  blitRleSpriteToStrip(stripBuf, stripY, stripH, stripW, blob, frame, charDesc,
                       paletteBE, actor.x, actor.y, actor.facing_left,
                       actor.squash_y, actor.visual_off_y, actor.alpha_mode,
                       blobSize);
}

// Soft elliptical contact shadow under a character's feet.
inline void drawEllipseShadowToStrip(uint16_t *stripBuf, int16_t stripY,
                                     int16_t stripH, int16_t stripW, float footX,
                                     float footY, int16_t radiusX, int16_t radiusY,
                                     uint8_t darken) {
  if (!stripBuf || radiusX <= 0 || radiusY <= 0 || darken == 0) return;

  const int16_t cx = gfxRoundToI16(footX);
  const int16_t cy = gfxRoundToI16(footY);
  const int16_t ellY0 = (int16_t)(cy - radiusY);
  const int16_t ellY1 = (int16_t)(cy + radiusY);
  const int16_t stripBot = (int16_t)(stripY + stripH - 1);
  if (ellY1 < stripY || ellY0 > stripBot) return;

  int16_t y0 = ellY0;
  int16_t y1 = ellY1;
  if (y0 < stripY) y0 = stripY;
  if (y1 > stripBot) y1 = stripBot;

  const int32_t rx2 = (int32_t)radiusX * (int32_t)radiusX;
  const int32_t ry2 = (int32_t)radiusY * (int32_t)radiusY;
  const int32_t rx2ry2 = rx2 * ry2;

  for (int16_t y = y0; y <= y1; ++y) {
    if (y < ellY0 || y > ellY1) continue;
    if (y < 0 || y >= SCREEN_H) continue;
    if (y < stripY || y >= (int16_t)(stripY + stripH)) continue;

    const int32_t dy = (int32_t)y - (int32_t)cy;
    const int32_t dy2 = dy * dy;
    if (dy2 > ry2) continue;

    // Horizontal span from the same integer ellipse predicate as before.
    // dx^2 * ry^2 + dy^2 * rx^2 <= rx^2 * ry^2
    const int32_t remain = rx2ry2 - dy2 * rx2;
    if (remain < 0) continue;
    int16_t maxDx = (int16_t)gfxIsqrt32(remain / ry2);
    if (maxDx > radiusX) maxDx = radiusX;
    while (maxDx > 0) {
      const int32_t dx2 = (int32_t)maxDx * (int32_t)maxDx;
      if (dx2 * ry2 + dy2 * rx2 <= rx2ry2) break;
      --maxDx;
    }
    while (maxDx < radiusX) {
      const int16_t next = (int16_t)(maxDx + 1);
      const int32_t dx2 = (int32_t)next * (int32_t)next;
      if (dx2 * ry2 + dy2 * rx2 > rx2ry2) break;
      maxDx = next;
    }
    if (dy2 * rx2 > rx2ry2) continue;

    int16_t x0 = (int16_t)(cx - maxDx);
    int16_t x1 = (int16_t)(cx + maxDx);
    if (x1 < 0 || x0 >= stripW) continue;
    if (x0 < 0) x0 = 0;
    if (x1 >= stripW) x1 = (int16_t)(stripW - 1);

    for (int16_t x = x0; x <= x1; ++x) {
      const int32_t dx = (int32_t)x - (int32_t)cx;
      const int32_t dx2 = dx * dx;
      const int32_t metric = dx2 * ry2 + dy2 * rx2;
      if (metric > rx2ry2) continue;
      uint16_t *px = stripPixelPtr(stripBuf, stripY, stripH, stripW, x, y);
      if (!px) continue;
      // Soft edge: stronger darken near the center. Integer only.
      const uint8_t local =
          (uint8_t)((uint32_t)darken * (uint32_t)(rx2ry2 - metric) / (uint32_t)rx2ry2);
      *px = darkenBE(*px, local);
    }
  }
}

}  // namespace totoro
