/*
  EvaPulse RoboEyesBuddy — fast 320x240 strip renderer for RoboEyes.
  Ping-pong 320x16 Big-Endian RGB565 buffers, FNV-1a dirty-strip skip,
  integer scanline eyes, mood lids, motifs, and optional 5x7 HUD.
  Zero heap. Host-portable except presentFrame() which needs Arduino.
*/
#pragma once

#include "../eyes_types.h"
#include "../board_pins.h"
#include "../eyes/robo_eyes_engine.h"
#include "../display_driver.h"

#include <stdint.h>
#include <stddef.h>

namespace roboeyes {

static constexpr int kStripH = 16;
static constexpr int kStripCount = SCREEN_H / kStripH;
static constexpr int kStripPixels = SCREEN_W * kStripH;

class EyesRenderer {
 public:
  EyesRenderer() { reset_(); }

  void setDirtySkipping(bool on) { dirtySkip_ = on; }
  void invalidateAll() {
    for (int i = 0; i < kStripCount; ++i) {
      prevHash_[i] = 0xFFFFFFFFu;
    }
  }
  int skippedStripsLastFrame() const { return skippedLast_; }

  void setHudEnabled(bool on) { hudOn_ = on; }
  void setFps(float fps) { fps_ = fps; }
  void setStatusText(const char *text) { status_ = text; }
  void setTilt(float tx, float ty) {
    tiltX_ = tx;
    tiltY_ = ty;
  }

  void renderStrip(uint16_t *dstBE, int stripIndex, const EyeFrameState &st) {
    if (dstBE == nullptr || stripIndex < 0 || stripIndex >= kStripCount) {
      return;
    }
    const int y0 = stripIndex * kStripH;
    fillBlack_(dstBE);
    drawEye_(dstBE, y0, st, st.left, true);
    if (st.cyclops < 0.92f) {
      drawEye_(dstBE, y0, st, st.right, false);
    }
    if (st.blush) {
      drawBlush_(dstBE, y0, st);
    }
    if (st.loveFx) {
      drawHearts_(dstBE, y0, st);
    }
    if (st.sweatOn) {
      drawSweat_(dstBE, y0, st);
    }
    if (st.sleepyZzz) {
      drawZzz_(dstBE, y0, st);
    }
    if (hudOn_) {
      drawHud_(dstBE, y0, st);
    }
  }

  void renderFullFrame(uint16_t *frameBE, const EyeFrameState &st) {
    if (frameBE == nullptr) {
      return;
    }
    for (int s = 0; s < kStripCount; ++s) {
      renderStrip(frameBE + s * kStripPixels, s, st);
    }
  }

#ifdef ARDUINO
  void presentFrame(DisplayDriver &display, const EyeFrameState &st) {
    skippedLast_ = 0;
    ping_ ^= 1;
    uint16_t *buf = buf_[ping_];
    display.startFrame();
    for (int s = 0; s < kStripCount; ++s) {
      renderStrip(buf, s, st);
      const uint32_t h = hashStrip_(buf);
      const bool dirty = !dirtySkip_ || h != prevHash_[s];
      if (dirty) {
        display.pushStrip(static_cast<int16_t>(s * kStripH), kStripH, buf);
        prevHash_[s] = h;
      } else {
        ++skippedLast_;
      }
    }
    display.endFrame();
  }
#endif

 private:
  struct ThemeRgb {
    uint8_t r, g, b;
  };

  void reset_() {
    dirtySkip_ = true;
    hudOn_ = false;
    skippedLast_ = 0;
    ping_ = 0;
    fps_ = 0.0f;
    status_ = nullptr;
    tiltX_ = 0.0f;
    tiltY_ = 0.0f;
    invalidateAll();
  }

  static int iabs_(int v) { return v < 0 ? -v : v; }

  static int isqrt_(int n) {
    if (n <= 0) {
      return 0;
    }
    int x = n;
    int y = (x + 1) / 2;
    while (y < x) {
      x = y;
      y = (x + n / x) / 2;
    }
    return x;
  }

  static int clampi_(int v, int lo, int hi) {
    if (v < lo) {
      return lo;
    }
    if (v > hi) {
      return hi;
    }
    return v;
  }

  static ThemeRgb themeRgb_(EyeTheme t) {
    switch (t) {
      case THEME_EMERALD_BOT: return ThemeRgb{36, 220, 120};
      case THEME_AMBER_RETRO: return ThemeRgb{255, 176, 36};
      case THEME_SAKURA_PINK: return ThemeRgb{255, 112, 176};
      case THEME_PLASMA_VIOLET: return ThemeRgb{176, 84, 255};
      case THEME_ICE_WHITE: return ThemeRgb{226, 242, 255};
      default: return ThemeRgb{24, 220, 255};
    }
  }

  static uint16_t scaleRgb_(ThemeRgb c, int num, int den) {
    if (den <= 0) {
      den = 1;
    }
    int r = (static_cast<int>(c.r) * num) / den;
    int g = (static_cast<int>(c.g) * num) / den;
    int b = (static_cast<int>(c.b) * num) / den;
    r = clampi_(r, 0, 255);
    g = clampi_(g, 0, 255);
    b = clampi_(b, 0, 255);
    return rgb565BE(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b));
  }

  static void fillBlack_(uint16_t *dst) {
    for (int i = 0; i < kStripPixels; ++i) {
      dst[i] = 0;
    }
  }

  static void plot_(uint16_t *dst, int y0, int x, int y, uint16_t c) {
    if (x < 0 || x >= SCREEN_W || y < y0 || y >= y0 + kStripH || y >= SCREEN_H) {
      return;
    }
    dst[(y - y0) * SCREEN_W + x] = c;
  }

  static void hspan_(uint16_t *dst, int y0, int y, int x0, int x1, uint16_t c) {
    if (y < y0 || y >= y0 + kStripH || y < 0 || y >= SCREEN_H) {
      return;
    }
    if (x0 > x1) {
      const int t = x0;
      x0 = x1;
      x1 = t;
    }
    x0 = clampi_(x0, 0, SCREEN_W - 1);
    x1 = clampi_(x1, 0, SCREEN_W - 1);
    uint16_t *row = dst + (y - y0) * SCREEN_W;
    for (int x = x0; x <= x1; ++x) {
      row[x] = c;
    }
  }

  static int cornerInset_(int localY, int h, int r) {
    if (r <= 0 || h <= 0) {
      return 0;
    }
    if (r * 2 > h) {
      r = h / 2;
    }
    int dy = 0;
    if (localY < r) {
      dy = r - localY;
    } else if (localY >= h - r) {
      dy = localY - (h - r) + 1;
    } else {
      return 0;
    }
    if (dy > r) {
      dy = r;
    }
    const int inner = r * r - dy * dy;
    const int dx = isqrt_(inner);
    int inset = r - dx;
    if (inset < 0) {
      inset = 0;
    }
    return inset;
  }

  static int cheapAngle256_(int x, int y) {
    const int ax = iabs_(x);
    const int ay = iabs_(y);
    const int sum = ax + ay;
    if (sum == 0) {
      return 0;
    }
    const int a = (ay * 64) / sum;
    if (x >= 0 && y >= 0) {
      return a;
    }
    if (x < 0 && y >= 0) {
      return 128 - a;
    }
    if (x < 0 && y < 0) {
      return 128 + a;
    }
    return (256 - a) & 255;
  }

  void drawEye_(uint16_t *dst, int y0, const EyeFrameState &st, const EyeGeom &e, bool leftEye) {
    const int w = static_cast<int>(e.w + 0.5f);
    const int h = static_cast<int>(e.h + 0.5f);
    if (w < 2 || h < 2) {
      return;
    }
    int r = static_cast<int>(e.r + 0.5f);
    if (r < 1) {
      r = 1;
    }
    const int cx = static_cast<int>(e.cx + 0.5f);
    const int cy = static_cast<int>(e.cy + 0.5f);
    const int left = cx - w / 2;
    const int top = cy - h / 2;
    const int glowPad = 5 + static_cast<int>(st.glow * 2.0f);
    const ThemeRgb rgb = themeRgb_(st.theme);
    const uint16_t eyeCol = scaleRgb_(rgb, 255, 255);
    const uint16_t rimCol = scaleRgb_(rgb, 168, 255);
    const uint16_t glowCol = scaleRgb_(rgb, static_cast<int>(70.0f * st.glow), 255);
    const uint16_t glowCol2 = scaleRgb_(rgb, static_cast<int>(32.0f * st.glow), 255);
    const uint16_t glintCol = rgb565BE(255, 255, 255);
    const uint16_t glintSoft = scaleRgb_(rgb, 255, 180);

    const int yStart = clampi_(top - glowPad, y0, y0 + kStripH);
    const int yEnd = clampi_(top + h + glowPad, y0, y0 + kStripH);

    for (int y = yStart; y < yEnd; ++y) {
      const int local = y - top;
      const int gLocal = y - (top - glowPad);
      const int gH = h + glowPad * 2;
      const int gR = r + glowPad;
      const int gInset = cornerInset_(gLocal, gH, gR);
      const int gx0 = left - glowPad + gInset;
      const int gx1 = left + w + glowPad - 1 - gInset;
      hspan_(dst, y0, y, gx0, gx1, glowCol2);

      const int gInset2 = cornerInset_(y - (top - 3), h + 6, r + 3);
      hspan_(dst, y0, y, left - 3 + gInset2, left + w + 2 - gInset2, glowCol);

      if (local < 0 || local >= h) {
        continue;
      }
      const int inset = cornerInset_(local, h, r);
      int x0 = left + inset;
      int x1 = left + w - 1 - inset;
      if (x0 > x1) {
        continue;
      }

      applyLids_(x0, x1, y, top, h, left, w, e, leftEye);
      if (x0 > x1) {
        continue;
      }
      hspan_(dst, y0, y, x0, x1, eyeCol);
      plot_(dst, y0, x0, y, rimCol);
      plot_(dst, y0, x1, y, rimCol);
      if (local == 0 || local == h - 1) {
        hspan_(dst, y0, y, x0, x1, rimCol);
      }

      if (st.dizzy) {
        cutSpiral_(dst, y0, y, x0, x1, cx, cy, w, h, st.dizzyAngle, leftEye);
      }
    }

    drawGlint_(dst, y0, left, top, w, h, glintCol, glintSoft);
  }

  static void applyLids_(int &x0, int &x1, int y, int top, int h, int left, int w,
                         const EyeGeom &e, bool leftEye) {
    const int local = y - top;
    if (e.tiredLid > 0.02f) {
      const int lidH = static_cast<int>(e.tiredLid * static_cast<float>(h) * 0.52f + 0.5f);
      if (local < lidH) {
        x0 = 1;
        x1 = 0;
        return;
      }
    }
    if (e.angryLid > 0.02f) {
      const int lidH = static_cast<int>(e.angryLid * static_cast<float>(h) * 0.58f + 0.5f);
      const int span = w > 1 ? w - 1 : 1;
      int nx0 = x1 + 1;
      int nx1 = x0 - 1;
      for (int x = x0; x <= x1; ++x) {
        const int t = leftEye ? (x - left) : (left + w - 1 - x);
        const int cover = (lidH * clampi_(t, 0, span)) / span;
        if (local >= cover) {
          if (x < nx0) {
            nx0 = x;
          }
          if (x > nx1) {
            nx1 = x;
          }
        }
      }
      x0 = nx0;
      x1 = nx1;
      if (x0 > x1) {
        return;
      }
    }
    if (e.happyLid > 0.02f) {
      const int lidH = static_cast<int>(e.happyLid * static_cast<float>(h) * 0.50f + 0.5f);
      const int mid = left + w / 2;
      const int half = w / 2 > 1 ? w / 2 : 1;
      int nx0 = x1 + 1;
      int nx1 = x0 - 1;
      for (int x = x0; x <= x1; ++x) {
        const int dx = x - mid;
        const int bump = (lidH * dx * dx) / (half * half);
        const int cutFrom = h - lidH + bump;
        if (local < cutFrom) {
          if (x < nx0) {
            nx0 = x;
          }
          if (x > nx1) {
            nx1 = x;
          }
        }
      }
      x0 = nx0;
      x1 = nx1;
    }
  }

  static void cutSpiral_(uint16_t *dst, int y0, int y, int x0, int x1, int cx, int cy,
                         int w, int h, float angle, bool leftEye) {
    const int dir = leftEye ? 1 : -1;
    const int phase = static_cast<int>(angle * 40.743665f) * dir;
    const int rMax = (w < h ? w : h) / 2 - 4;
    const int rMax2 = rMax * rMax;
    uint16_t *row = dst + (y - y0) * SCREEN_W;
    for (int x = x0; x <= x1; ++x) {
      const int dx = x - cx;
      const int dy = y - cy;
      const int r2 = dx * dx + dy * dy;
      if (r2 > rMax2 || r2 < 10) {
        if (r2 < 10) {
          row[x] = 0;
        }
        continue;
      }
      const int ang = cheapAngle256_(dx, dy);
      const int rad = isqrt_(r2);
      const int arm = (ang + rad * 7 + phase) & 255;
      if (arm < 78) {
        row[x] = 0;
      }
    }
  }

  static void drawGlint_(uint16_t *dst, int y0, int left, int top, int w, int h,
                         uint16_t bright, uint16_t soft) {
    const int gx = left + w / 4;
    const int gy = top + h / 5;
    for (int dy = -2; dy <= 2; ++dy) {
      for (int dx = -3; dx <= 3; ++dx) {
        const int d2 = dx * dx + dy * dy * 2;
        if (d2 <= 6) {
          plot_(dst, y0, gx + dx, gy + dy, bright);
        } else if (d2 <= 12) {
          plot_(dst, y0, gx + dx, gy + dy, soft);
        }
      }
    }
  }

  static bool inHeart_(int x, int y, int cx, int cy, int s) {
    const int dx = x - cx;
    const int dy = y - cy;
    const int lobe = s / 2;
    const int l2 = lobe * lobe;
    const int lx = dx + s / 3;
    const int rx = dx - s / 3;
    const int ly = dy + s / 4;
    if (lx * lx + ly * ly <= l2) {
      return true;
    }
    if (rx * rx + ly * ly <= l2) {
      return true;
    }
    if (dy >= 0 && iabs_(dx) * 2 < (s - dy) * 2 && dy < s) {
      return iabs_(dx) <= (s - dy);
    }
    return false;
  }

  void drawHearts_(uint16_t *dst, int y0, const EyeFrameState &st) {
    const int pulse = 1 + (static_cast<int>(st.timeSec * 6.0f) & 1);
    const uint16_t col = rgb565BE(255, 72, 120);
    const uint16_t hot = rgb565BE(255, 160, 190);
    const int s = 9 + pulse;
    const int hx[2] = {static_cast<int>(st.left.cx) - 8, static_cast<int>(st.right.cx) + 8};
    const int hy[2] = {static_cast<int>(st.left.cy) - static_cast<int>(st.left.h) / 2 - 16,
                       static_cast<int>(st.right.cy) - static_cast<int>(st.right.h) / 2 - 16};
    for (int i = 0; i < 2; ++i) {
      for (int y = hy[i] - s; y <= hy[i] + s; ++y) {
        if (y < y0 || y >= y0 + kStripH) {
          continue;
        }
        for (int x = hx[i] - s; x <= hx[i] + s; ++x) {
          if (inHeart_(x, y, hx[i], hy[i], s)) {
            plot_(dst, y0, x, y, ((x + y) & 3) == 0 ? hot : col);
          }
        }
      }
    }
  }

  void drawBlush_(uint16_t *dst, int y0, const EyeFrameState &st) {
    const uint16_t col = rgb565BE(180, 48, 72);
    const uint16_t soft = rgb565BE(90, 20, 36);
    const int byL = static_cast<int>(st.left.cy + st.left.h * 0.42f);
    const int byR = static_cast<int>(st.right.cy + st.right.h * 0.42f);
    const int bxL = static_cast<int>(st.left.cx);
    const int bxR = static_cast<int>(st.right.cx);
    drawOval_(dst, y0, bxL, byL, 16, 7, col, soft);
    if (st.cyclops < 0.92f) {
      drawOval_(dst, y0, bxR, byR, 16, 7, col, soft);
    }
  }

  static void drawOval_(uint16_t *dst, int y0, int cx, int cy, int rx, int ry,
                        uint16_t inner, uint16_t outer) {
    if (rx < 1 || ry < 1) {
      return;
    }
    for (int y = cy - ry; y <= cy + ry; ++y) {
      if (y < y0 || y >= y0 + kStripH) {
        continue;
      }
      const int dy = y - cy;
      const int yy = (dy * dy * rx * rx) / (ry * ry);
      const int maxx2 = rx * rx;
      if (yy > maxx2) {
        continue;
      }
      const int dx = isqrt_(maxx2 - yy);
      hspan_(dst, y0, y, cx - dx, cx + dx, outer);
      if (dx > 2) {
        hspan_(dst, y0, y, cx - dx + 2, cx + dx - 2, inner);
      }
    }
  }

  static bool inDrop_(int x, int y, int cx, int cy, int w, int h) {
    const int dx = x - cx;
    const int rx = w / 2 > 1 ? w / 2 : 1;
    const int ry = h / 3 > 1 ? h / 3 : 1;
    const int bodyCy = cy + h / 6;
    const int ddx = dx;
    const int ddy = y - bodyCy;
    if ((ddx * ddx) * (ry * ry) + (ddy * ddy) * (rx * rx) <= (rx * rx) * (ry * ry) * 2) {
      if (y >= cy) {
        return true;
      }
    }
    if (y < bodyCy && y >= cy - h / 2) {
      const int taper = (bodyCy - y);
      const int half = rx - (taper * rx) / (h / 2 + 1);
      return iabs_(dx) <= (half < 0 ? 0 : half);
    }
    return false;
  }

  void drawSweat_(uint16_t *dst, int y0, const EyeFrameState &st) {
    const uint16_t col = rgb565BE(140, 220, 255);
    const uint16_t hi = rgb565BE(230, 250, 255);
    for (int i = 0; i < 3; ++i) {
      const SweatDrop &d = st.sweat[i];
      const int cx = static_cast<int>(d.x + 0.5f);
      const int cy = static_cast<int>(d.y + 0.5f);
      const int w = static_cast<int>(d.w + 0.5f);
      const int h = static_cast<int>(d.h + 0.5f);
      for (int y = cy - h; y <= cy + h; ++y) {
        if (y < y0 || y >= y0 + kStripH) {
          continue;
        }
        for (int x = cx - w; x <= cx + w; ++x) {
          if (inDrop_(x, y, cx, cy, w, h)) {
            plot_(dst, y0, x, y, (x == cx - 1 && y == cy) ? hi : col);
          }
        }
      }
    }
  }

  void drawZzz_(uint16_t *dst, int y0, const EyeFrameState &st) {
    const ThemeRgb rgb = themeRgb_(st.theme);
    const uint16_t col = scaleRgb_(rgb, 200, 255);
    const float p = st.zzzPhase;
    const int baseX = static_cast<int>(st.right.cx + st.right.w * 0.35f);
    const int baseY = static_cast<int>(st.right.cy - st.right.h * 0.55f);
    drawChar_(dst, y0, baseX, baseY - static_cast<int>(p * 18.0f), 'z', col, 1);
    drawChar_(dst, y0, baseX + 10, baseY - 12 - static_cast<int>(p * 18.0f), 'Z', col, 2);
    drawChar_(dst, y0, baseX + 24, baseY - 26 - static_cast<int>(p * 18.0f), 'Z', col, 2);
  }

  void drawHud_(uint16_t *dst, int y0, const EyeFrameState &st) {
    const uint16_t col = rgb565BE(180, 220, 230);
    char line[24];
    formatFps_(line, fps_);
    drawText_(dst, y0, 4, 4, line, col);
    if (status_ != nullptr) {
      drawText_(dst, y0, 4, 14, status_, col);
    } else {
      drawText_(dst, y0, 4, 14, moodName(st.mood), col);
    }
    formatTilt_(line, tiltX_, tiltY_);
    drawText_(dst, y0, 4, SCREEN_H - 12, line, col);
    drawText_(dst, y0, SCREEN_W - 52, 4, themeName(st.theme), col);
  }

  static void formatFps_(char *out, float fps) {
    int v = static_cast<int>(fps + 0.5f);
    if (v < 0) {
      v = 0;
    }
    if (v > 99) {
      v = 99;
    }
    out[0] = 'F';
    out[1] = 'P';
    out[2] = 'S';
    out[3] = ' ';
    out[4] = static_cast<char>('0' + (v / 10));
    out[5] = static_cast<char>('0' + (v % 10));
    out[6] = '\0';
  }

  static void formatTilt_(char *out, float tx, float ty) {
    int ix = static_cast<int>(tx * 10.0f);
    int iy = static_cast<int>(ty * 10.0f);
    if (ix > 99) {
      ix = 99;
    }
    if (ix < -99) {
      ix = -99;
    }
    if (iy > 99) {
      iy = 99;
    }
    if (iy < -99) {
      iy = -99;
    }
    out[0] = 'T';
    out[1] = ix < 0 ? '-' : '+';
    const int ax = ix < 0 ? -ix : ix;
    out[2] = static_cast<char>('0' + (ax / 10));
    out[3] = static_cast<char>('0' + (ax % 10));
    out[4] = ' ';
    out[5] = iy < 0 ? '-' : '+';
    const int ay = iy < 0 ? -iy : iy;
    out[6] = static_cast<char>('0' + (ay / 10));
    out[7] = static_cast<char>('0' + (ay % 10));
    out[8] = '\0';
  }

  static const uint8_t *glyph_(char ch) {
    static const uint8_t kFont[][5] = {
        {0x00, 0x00, 0x00, 0x00, 0x00},  // space
        {0x00, 0x00, 0x5F, 0x00, 0x00},  // !
        {0x00, 0x07, 0x00, 0x07, 0x00},  // "
        {0x14, 0x7F, 0x14, 0x7F, 0x14},  // #
        {0x24, 0x2A, 0x7F, 0x2A, 0x12},  // $
        {0x23, 0x13, 0x08, 0x64, 0x62},  // %
        {0x36, 0x49, 0x55, 0x22, 0x50},  // &
        {0x00, 0x05, 0x03, 0x00, 0x00},  // '
        {0x00, 0x1C, 0x22, 0x41, 0x00},  // (
        {0x00, 0x41, 0x22, 0x1C, 0x00},  // )
        {0x14, 0x08, 0x3E, 0x08, 0x14},  // *
        {0x08, 0x08, 0x3E, 0x08, 0x08},  // +
        {0x00, 0x50, 0x30, 0x00, 0x00},  // ,
        {0x08, 0x08, 0x08, 0x08, 0x08},  // -
        {0x00, 0x60, 0x60, 0x00, 0x00},  // .
        {0x20, 0x10, 0x08, 0x04, 0x02},  // /
        {0x3E, 0x51, 0x49, 0x45, 0x3E},  // 0
        {0x00, 0x42, 0x7F, 0x40, 0x00},  // 1
        {0x42, 0x61, 0x51, 0x49, 0x46},  // 2
        {0x21, 0x41, 0x45, 0x4B, 0x31},  // 3
        {0x18, 0x14, 0x12, 0x7F, 0x10},  // 4
        {0x27, 0x45, 0x45, 0x45, 0x39},  // 5
        {0x3C, 0x4A, 0x49, 0x49, 0x30},  // 6
        {0x01, 0x71, 0x09, 0x05, 0x03},  // 7
        {0x36, 0x49, 0x49, 0x49, 0x36},  // 8
        {0x06, 0x49, 0x49, 0x29, 0x1E},  // 9
        {0x00, 0x36, 0x36, 0x00, 0x00},  // :
        {0x00, 0x56, 0x36, 0x00, 0x00},  // ;
        {0x08, 0x14, 0x22, 0x41, 0x00},  // <
        {0x14, 0x14, 0x14, 0x14, 0x14},  // =
        {0x00, 0x41, 0x22, 0x14, 0x08},  // >
        {0x02, 0x01, 0x51, 0x09, 0x06},  // ?
        {0x32, 0x49, 0x79, 0x41, 0x3E},  // @
        {0x7E, 0x11, 0x11, 0x11, 0x7E},  // A
        {0x7F, 0x49, 0x49, 0x49, 0x36},  // B
        {0x3E, 0x41, 0x41, 0x41, 0x22},  // C
        {0x7F, 0x41, 0x41, 0x22, 0x1C},  // D
        {0x7F, 0x49, 0x49, 0x49, 0x41},  // E
        {0x7F, 0x09, 0x09, 0x09, 0x01},  // F
        {0x3E, 0x41, 0x49, 0x49, 0x7A},  // G
        {0x7F, 0x08, 0x08, 0x08, 0x7F},  // H
        {0x00, 0x41, 0x7F, 0x41, 0x00},  // I
        {0x20, 0x40, 0x41, 0x3F, 0x01},  // J
        {0x7F, 0x08, 0x14, 0x22, 0x41},  // K
        {0x7F, 0x40, 0x40, 0x40, 0x40},  // L
        {0x7F, 0x02, 0x0C, 0x02, 0x7F},  // M
        {0x7F, 0x04, 0x08, 0x10, 0x7F},  // N
        {0x3E, 0x41, 0x41, 0x41, 0x3E},  // O
        {0x7F, 0x09, 0x09, 0x09, 0x06},  // P
        {0x3E, 0x41, 0x51, 0x21, 0x5E},  // Q
        {0x7F, 0x09, 0x19, 0x29, 0x46},  // R
        {0x46, 0x49, 0x49, 0x49, 0x31},  // S
        {0x01, 0x01, 0x7F, 0x01, 0x01},  // T
        {0x3F, 0x40, 0x40, 0x40, 0x3F},  // U
        {0x1F, 0x20, 0x40, 0x20, 0x1F},  // V
        {0x3F, 0x40, 0x38, 0x40, 0x3F},  // W
        {0x63, 0x14, 0x08, 0x14, 0x63},  // X
        {0x07, 0x08, 0x70, 0x08, 0x07},  // Y
        {0x61, 0x51, 0x49, 0x45, 0x43},  // Z
    };
    if (ch >= 'a' && ch <= 'z') {
      ch = static_cast<char>(ch - 32);
    }
    if (ch < 32 || ch > 90) {
      return kFont[0];
    }
    return kFont[ch - 32];
  }

  static void drawChar_(uint16_t *dst, int y0, int x, int y, char ch, uint16_t col, int scale) {
    const uint8_t *g = glyph_(ch);
    if (scale < 1) {
      scale = 1;
    }
    for (int colx = 0; colx < 5; ++colx) {
      uint8_t bits = g[colx];
      for (int row = 0; row < 7; ++row) {
        if (bits & (1u << row)) {
          for (int sy = 0; sy < scale; ++sy) {
            for (int sx = 0; sx < scale; ++sx) {
              plot_(dst, y0, x + colx * scale + sx, y + row * scale + sy, col);
            }
          }
        }
      }
    }
  }

  static void drawText_(uint16_t *dst, int y0, int x, int y, const char *text, uint16_t col) {
    if (text == nullptr) {
      return;
    }
    int cx = x;
    for (int i = 0; text[i] != '\0' && i < 24; ++i) {
      drawChar_(dst, y0, cx, y, text[i], col, 1);
      cx += 6;
    }
  }

  static uint32_t hashStrip_(const uint16_t *buf) {
    uint32_t h = 2166136261u;
    int i = 0;
    for (; i + 7 < kStripPixels; i += 8) {
      h ^= buf[i];
      h *= 16777619u;
      h ^= buf[i + 1];
      h *= 16777619u;
      h ^= buf[i + 2];
      h *= 16777619u;
      h ^= buf[i + 3];
      h *= 16777619u;
      h ^= buf[i + 4];
      h *= 16777619u;
      h ^= buf[i + 5];
      h *= 16777619u;
      h ^= buf[i + 6];
      h *= 16777619u;
      h ^= buf[i + 7];
      h *= 16777619u;
    }
    for (; i < kStripPixels; ++i) {
      h ^= buf[i];
      h *= 16777619u;
    }
    return h;
  }

  uint16_t buf_[2][kStripPixels];
  uint32_t prevHash_[kStripCount];
  bool dirtySkip_;
  bool hudOn_;
  int skippedLast_;
  int ping_;
  float fps_;
  const char *status_;
  float tiltX_;
  float tiltY_;
};

}  // namespace roboeyes
