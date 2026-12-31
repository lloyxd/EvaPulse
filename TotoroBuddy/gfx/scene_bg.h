/*
  EvaPulse TotoroBuddy — procedural Studio Ghibli meadow background.
  Scanline renderer: sky, sun/moon, stars, drifting clouds, rolling forest
  hills, wooden bus-stop signpost, and layered grass. Zero bitmap RAM.
*/
#pragma once

#include <stdint.h>
#include <math.h>

#include "../app_types.h"
#include "../board_pins.h"
#include "rle_sprite.h"

namespace totoro {

class SceneBackground {
public:
  static constexpr int16_t GROUND_Y = 218;
  static constexpr int16_t GRASS_TOP = 204;

  SceneBackground()
      : mood_(WEATHER_SUNNY),
        targetMood_(WEATHER_SUNNY),
        moodBlend_(1.0f),
        timeSec_(0.0f),
        tiltX_(0.0f),
        cloudDrift_(0.0f) {}

  void setMood(WeatherMood mood) {
    if (mood >= WEATHER_COUNT) mood = WEATHER_SUNNY;
    if (mood == targetMood_) return;
    targetMood_ = mood;
    moodBlend_ = 0.0f;
  }

  WeatherMood mood() const { return targetMood_; }

  void setTiltX(float tiltX) {
    if (tiltX < -1.0f) tiltX = -1.0f;
    if (tiltX > 1.0f) tiltX = 1.0f;
    tiltX_ = tiltX;
  }

  float tiltX() const { return tiltX_; }

  void setTime(float t) { timeSec_ = t; }

  void update(float dtSec) {
    if (dtSec < 0.0f) dtSec = 0.0f;
    timeSec_ += dtSec;
    cloudDrift_ += dtSec * cloudSpeed();
    if (moodBlend_ < 1.0f) {
      moodBlend_ += dtSec * 0.85f;
      if (moodBlend_ >= 1.0f) {
        moodBlend_ = 1.0f;
        mood_ = targetMood_;
      }
    }
  }

  void renderStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                   int16_t stripW) const {
    if (!stripBuf || stripH <= 0 || stripW <= 0) return;

    const Palette pal = blendedPalette();
    const int16_t yEnd = (int16_t)(stripY + stripH);
    const float hillShiftFar = tiltX_ * 10.0f;
    const float hillShiftNear = tiltX_ * 18.0f;
    const float cloudShift = tiltX_ * 14.0f + cloudDrift_;

    for (int16_t y = stripY; y < yEnd; ++y) {
      if (y < 0 || y >= SCREEN_H) continue;
      uint16_t *row = &stripBuf[(int)(y - stripY) * (int)stripW];

      for (int16_t x = 0; x < stripW; ++x) {
        row[x] = skyColor(pal, y);
      }

      drawCelestial(row, stripW, y, pal);
      if (pal.stars) drawStars(row, stripW, y);
      drawClouds(row, stripW, y, pal, cloudShift);
      drawHills(row, stripW, y, pal, hillShiftFar, hillShiftNear);
      drawBusStop(row, stripW, y, pal);
      drawGroundAndGrass(row, stripW, y, pal);
    }
  }

private:
  struct Palette {
    uint16_t skyTop;
    uint16_t skyBot;
    uint16_t hillFar;
    uint16_t hillNear;
    uint16_t grass;
    uint16_t grassDark;
    uint16_t cloud;
    uint16_t sun;
    uint16_t wood;
    uint16_t woodDark;
    bool stars;
    bool moon;
  };

  WeatherMood mood_;
  WeatherMood targetMood_;
  float moodBlend_;
  float timeSec_;
  float tiltX_;
  float cloudDrift_;

  float cloudSpeed() const {
    switch (targetMood_) {
      case WEATHER_BREEZY: return 18.0f;
      case WEATHER_RAINY:  return 10.0f;
      case WEATHER_TWILIGHT: return 6.0f;
      case WEATHER_STARRY_NIGHT: return 3.0f;
      default: return 8.0f;
    }
  }

  static Palette paletteFor(WeatherMood m) {
    Palette p{};
    p.stars = false;
    p.moon = false;
    switch (m) {
      case WEATHER_BREEZY:
        p.skyTop = rgb565BE(92, 168, 214);
        p.skyBot = rgb565BE(176, 214, 168);
        p.hillFar = rgb565BE(78, 122, 86);
        p.hillNear = rgb565BE(62, 132, 64);
        p.grass = rgb565BE(86, 156, 62);
        p.grassDark = rgb565BE(48, 108, 42);
        p.cloud = rgb565BE(236, 242, 246);
        p.sun = rgb565BE(255, 228, 120);
        p.wood = rgb565BE(122, 82, 46);
        p.woodDark = rgb565BE(78, 50, 28);
        break;
      case WEATHER_RAINY:
        p.skyTop = rgb565BE(78, 96, 118);
        p.skyBot = rgb565BE(120, 136, 128);
        p.hillFar = rgb565BE(52, 78, 64);
        p.hillNear = rgb565BE(44, 86, 52);
        p.grass = rgb565BE(58, 108, 52);
        p.grassDark = rgb565BE(34, 74, 36);
        p.cloud = rgb565BE(168, 176, 184);
        p.sun = rgb565BE(196, 196, 188);
        p.wood = rgb565BE(96, 70, 46);
        p.woodDark = rgb565BE(62, 44, 30);
        break;
      case WEATHER_TWILIGHT:
        p.skyTop = rgb565BE(62, 48, 96);
        p.skyBot = rgb565BE(214, 112, 78);
        p.hillFar = rgb565BE(48, 52, 72);
        p.hillNear = rgb565BE(42, 70, 52);
        p.grass = rgb565BE(52, 92, 48);
        p.grassDark = rgb565BE(30, 58, 32);
        p.cloud = rgb565BE(232, 168, 140);
        p.sun = rgb565BE(255, 146, 72);
        p.wood = rgb565BE(92, 58, 36);
        p.woodDark = rgb565BE(54, 34, 22);
        break;
      case WEATHER_STARRY_NIGHT:
        p.skyTop = rgb565BE(8, 12, 36);
        p.skyBot = rgb565BE(22, 36, 64);
        p.hillFar = rgb565BE(16, 28, 32);
        p.hillNear = rgb565BE(18, 40, 28);
        p.grass = rgb565BE(24, 52, 30);
        p.grassDark = rgb565BE(12, 32, 18);
        p.cloud = rgb565BE(48, 58, 82);
        p.sun = rgb565BE(232, 228, 196);
        p.wood = rgb565BE(54, 40, 28);
        p.woodDark = rgb565BE(32, 22, 16);
        p.stars = true;
        p.moon = true;
        break;
      case WEATHER_SUNNY:
      default:
        p.skyTop = rgb565BE(86, 168, 226);
        p.skyBot = rgb565BE(186, 220, 168);
        p.hillFar = rgb565BE(86, 132, 78);
        p.hillNear = rgb565BE(64, 140, 62);
        p.grass = rgb565BE(92, 164, 64);
        p.grassDark = rgb565BE(50, 112, 40);
        p.cloud = rgb565BE(246, 248, 250);
        p.sun = rgb565BE(255, 220, 86);
        p.wood = rgb565BE(132, 88, 48);
        p.woodDark = rgb565BE(84, 54, 28);
        break;
    }
    return p;
  }

  Palette blendedPalette() const {
    const Palette a = paletteFor(mood_);
    const Palette b = paletteFor(targetMood_);
    if (moodBlend_ >= 0.999f) return b;
    const uint8_t t = (uint8_t)(moodBlend_ * 255.0f);
    Palette o = b;
    o.skyTop = blendBE(a.skyTop, b.skyTop, t);
    o.skyBot = blendBE(a.skyBot, b.skyBot, t);
    o.hillFar = blendBE(a.hillFar, b.hillFar, t);
    o.hillNear = blendBE(a.hillNear, b.hillNear, t);
    o.grass = blendBE(a.grass, b.grass, t);
    o.grassDark = blendBE(a.grassDark, b.grassDark, t);
    o.cloud = blendBE(a.cloud, b.cloud, t);
    o.sun = blendBE(a.sun, b.sun, t);
    o.wood = blendBE(a.wood, b.wood, t);
    o.woodDark = blendBE(a.woodDark, b.woodDark, t);
    o.stars = a.stars || b.stars;
    o.moon = (moodBlend_ > 0.5f) ? b.moon : a.moon;
    return o;
  }

  static uint16_t skyColor(const Palette &pal, int16_t y) {
    if (y <= 0) return pal.skyTop;
    if (y >= GROUND_Y) return pal.skyBot;
    const uint8_t t = (uint8_t)((int)y * 255 / GROUND_Y);
    return blendBE(pal.skyTop, pal.skyBot, t);
  }

  static uint32_t hash2(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
  }

  void drawCelestial(uint16_t *row, int16_t stripW, int16_t y,
                     const Palette &pal) const {
    const int16_t cx = pal.moon ? 268 : 52;
    const int16_t cy = pal.moon ? 38 : 36;
    const int16_t r = pal.moon ? 12 : 16;
    const int16_t dy = (int16_t)(y - cy);
    if (dy < -r || dy > r) return;
    const int16_t span = (int16_t)sqrtf((float)(r * r - dy * dy));
    int16_t x0 = (int16_t)(cx - span);
    int16_t x1 = (int16_t)(cx + span);
    if (x0 < 0) x0 = 0;
    if (x1 >= stripW) x1 = (int16_t)(stripW - 1);
    for (int16_t x = x0; x <= x1; ++x) {
      row[x] = pal.sun;
    }
    if (pal.moon) {
      // Crescent bite
      const int16_t mx = (int16_t)(cx + 5);
      const int16_t mdy = dy;
      const int16_t mr = 10;
      if (mdy >= -mr && mdy <= mr) {
        const int16_t mspan = (int16_t)sqrtf((float)(mr * mr - mdy * mdy));
        int16_t mx0 = (int16_t)(mx - mspan);
        int16_t mx1 = (int16_t)(mx + mspan);
        if (mx0 < 0) mx0 = 0;
        if (mx1 >= stripW) mx1 = (int16_t)(stripW - 1);
        const uint16_t sky = skyColor(pal, y);
        for (int16_t x = mx0; x <= mx1; ++x) row[x] = sky;
      }
    }
  }

  void drawStars(uint16_t *row, int16_t stripW, int16_t y) const {
    if (y > 120) return;
    for (int16_t x = 0; x < stripW; ++x) {
      const uint32_t h = hash2(x, y);
      if ((h & 1023u) != 0u) continue;
      const uint8_t twinkle =
          (uint8_t)(160 + (int)(95.0f * (0.5f + 0.5f * sinf(timeSec_ * 3.1f +
                                                            (float)(h & 31u)))));
      row[x] = rgb565BE(twinkle, twinkle, (uint8_t)(twinkle - 20));
    }
  }

  static bool inEllipse(int16_t x, int16_t y, int16_t cx, int16_t cy, int16_t rx,
                        int16_t ry) {
    if (rx <= 0 || ry <= 0) return false;
    const int32_t dx = (int32_t)x - cx;
    const int32_t dy = (int32_t)y - cy;
    return (dx * dx) * (int32_t)ry * ry + (dy * dy) * (int32_t)rx * rx <=
           (int32_t)rx * rx * (int32_t)ry * ry;
  }

  void drawClouds(uint16_t *row, int16_t stripW, int16_t y, const Palette &pal,
                  float shift) const {
    struct Cloud {
      float x;
      int16_t y;
      int16_t rx;
      int16_t ry;
    };
    const Cloud clouds[4] = {
        {40.0f, 34, 28, 10},
        {130.0f, 22, 34, 12},
        {220.0f, 40, 26, 9},
        {300.0f, 28, 22, 8},
    };
    for (int i = 0; i < 4; ++i) {
      float cx = clouds[i].x + shift;
      while (cx > (float)SCREEN_W + 40.0f) cx -= (float)SCREEN_W + 80.0f;
      while (cx < -40.0f) cx += (float)SCREEN_W + 80.0f;
      const int16_t icx = gfxRoundToI16(cx);
      if (y < clouds[i].y - clouds[i].ry - 2 || y > clouds[i].y + clouds[i].ry + 2)
        continue;
      for (int16_t x = 0; x < stripW; ++x) {
        if (inEllipse(x, y, icx, clouds[i].y, clouds[i].rx, clouds[i].ry) ||
            inEllipse(x, y, (int16_t)(icx - clouds[i].rx / 2),
                      (int16_t)(clouds[i].y + 2), (int16_t)(clouds[i].rx / 2),
                      (int16_t)(clouds[i].ry - 1)) ||
            inEllipse(x, y, (int16_t)(icx + clouds[i].rx / 2),
                      (int16_t)(clouds[i].y + 1), (int16_t)(clouds[i].rx / 2 + 2),
                      (int16_t)(clouds[i].ry - 1))) {
          row[x] = pal.cloud;
        }
      }
    }
  }

  static int16_t hillHeight(int16_t x, float shift, int16_t base, int16_t amp,
                            float freq, float phase) {
    const float xf = (float)x + shift;
    const float s = sinf(xf * freq + phase) * 0.65f +
                    sinf(xf * freq * 2.17f + phase * 1.3f) * 0.35f;
    return (int16_t)(base - (int16_t)(amp * (0.55f + 0.45f * s)));
  }

  void drawHills(uint16_t *row, int16_t stripW, int16_t y, const Palette &pal,
                 float farShift, float nearShift) const {
    for (int16_t x = 0; x < stripW; ++x) {
      const int16_t farY = hillHeight(x, farShift, 148, 22, 0.018f, 0.4f);
      const int16_t nearY = hillHeight(x, nearShift, 176, 26, 0.024f, 1.7f);
      if (y >= farY && y < GROUND_Y) row[x] = pal.hillFar;
      if (y >= nearY && y < GROUND_Y) row[x] = pal.hillNear;
    }
  }

  void drawBusStop(uint16_t *row, int16_t stripW, int16_t y,
                   const Palette &pal) const {
    // Far-right wooden forest bus-stop signpost silhouette.
    const int16_t postX = 292;
    if (postX >= stripW) return;

    if (y >= 132 && y <= GROUND_Y) {
      if (postX < stripW) row[postX] = pal.woodDark;
      if (postX + 1 < stripW) row[postX + 1] = pal.wood;
      if (postX + 2 < stripW) row[postX + 2] = pal.woodDark;
    }
    // Sign board
    if (y >= 132 && y <= 150) {
      for (int16_t x = 278; x <= 308 && x < stripW; ++x) {
        if (x < 0) continue;
        row[x] = ((y == 132 || y == 150 || x == 278 || x == 308) ? pal.woodDark
                                                                 : pal.wood);
      }
    }
    // Tiny roof cap
    if (y >= 126 && y <= 132) {
      const int16_t half = (int16_t)(8 + (132 - y));
      for (int16_t x = (int16_t)(293 - half); x <= (int16_t)(293 + half); ++x) {
        if (x >= 0 && x < stripW) row[x] = pal.woodDark;
      }
    }
  }

  void drawGroundAndGrass(uint16_t *row, int16_t stripW, int16_t y,
                          const Palette &pal) const {
    if (y < GRASS_TOP) return;
    if (y >= GROUND_Y) {
      for (int16_t x = 0; x < stripW; ++x) {
        row[x] = ((x + y) & 3) ? pal.grass : pal.grassDark;
      }
    }
    // Layered blades rising from the ground line into y = 204..217.
    if (y < GROUND_Y) {
      for (int16_t x = 0; x < stripW; ++x) {
        const uint32_t h = hash2(x, 17);
        const int16_t bladeH = (int16_t)(6 + (int)(h % 10u));
        const int16_t bladeTop = (int16_t)(GROUND_Y - bladeH);
        if (y < bladeTop) continue;
        const int lean = (int)((h >> 5) & 3u) - 1;
        const int16_t srcX = (int16_t)(x - lean * (GROUND_Y - y) / 6);
        if (srcX < 0 || srcX >= stripW) continue;
        if ((hash2(srcX, 17) & 3u) == 0u) continue;
        row[x] = (h & 1u) ? pal.grass : pal.grassDark;
      }
    }
  }
};

}  // namespace totoro
