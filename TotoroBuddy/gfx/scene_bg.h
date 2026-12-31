/*
  EvaPulse TotoroBuddy — procedural Studio Ghibli meadow background.
  Scanline renderer: sky, sun/moon, stars, drifting clouds, rolling forest
  hills, wooden bus-stop signpost, and layered grass. Zero bitmap RAM.

  renderStrip() is integer-only: per-frame LUTs (sky gradient, hill ridges,
  grass sway, cloud/celestial bounds, star/firefly table) are rebuilt from
  the public mutators so the const scanline path never calls sinf/cosf/sqrtf.
*/
#pragma once

#include <stdint.h>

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
        cloudDrift_(0.0f) {
    rebuildLuts();
  }

  void setMood(WeatherMood mood) {
    if (mood >= WEATHER_COUNT) mood = WEATHER_SUNNY;
    if (mood == targetMood_) return;
    targetMood_ = mood;
    moodBlend_ = 0.0f;
    rebuildLuts();
  }

  WeatherMood mood() const { return targetMood_; }

  void setTiltX(float tiltX) {
    if (tiltX < -1.0f) tiltX = -1.0f;
    if (tiltX > 1.0f) tiltX = 1.0f;
    tiltX_ = tiltX;
    rebuildLuts();
  }

  float tiltX() const { return tiltX_; }

  void setTime(float t) {
    timeSec_ = t;
    rebuildLuts();
  }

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
    rebuildLuts();
  }

  void renderStrip(uint16_t *stripBuf, int16_t stripY, int16_t stripH,
                   int16_t stripW) const {
    if (!stripBuf || stripH <= 0 || stripW <= 0) return;

    const int16_t yEnd = (int16_t)(stripY + stripH);
    const int16_t w = (stripW < SCREEN_W) ? stripW : (int16_t)SCREEN_W;

    for (int16_t y = stripY; y < yEnd; ++y) {
      if (y < 0 || y >= SCREEN_H) continue;
      uint16_t *row = &stripBuf[(int)(y - stripY) * (int)stripW];

      if (y >= GROUND_Y) {
        for (int16_t x = 0; x < w; ++x) {
          row[x] = ((x + y) & 3) ? pal_.grass : pal_.grassDark;
        }
        continue;
      }

      const uint16_t sky = skyLut_[y];
      for (int16_t x = 0; x < w; ++x) {
        row[x] = sky;
      }

      if (y >= celY0_ && y <= celY1_) paintCelestial(row, w, y);
      if (sparkCount_ > 0 && y >= sparkY0_ && y <= sparkY1_) {
        paintSparks(row, w, y);
      }
      if (y >= cloudY0_ && y <= cloudY1_) paintClouds(row, w, y);
      if (y >= minHillY_) paintHills(row, w, y);
      if (y >= kBusY0 && y <= kBusY1) paintBusStop(row, w, y);
      if (y >= minGrassY_) paintGrass(row, w, y);
    }
  }

private:
  static constexpr int16_t kBusX0 = 272;
  static constexpr int16_t kBusX1 = 298;
  static constexpr int16_t kBusY0 = 148;
  static constexpr int16_t kBusY1 = 220;
  static constexpr int kCloudCount = 4;
  static constexpr int kBlobCount = 3;
  static constexpr int kSparkMax = 18;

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

  struct Blob {
    int16_t cx;
    int16_t cy;
    int16_t rx;
    int16_t ry;
    int32_t rx2;
    int32_t ry2;
    int32_t rx2ry2;
  };

  struct Cloud {
    int16_t y0;
    int16_t y1;
    Blob blobs[kBlobCount];
  };

  struct Spark {
    int16_t x;
    int16_t y;
    uint16_t color;
    uint8_t glow;
  };

  WeatherMood mood_;
  WeatherMood targetMood_;
  float moodBlend_;
  float timeSec_;
  float tiltX_;
  float cloudDrift_;

  Palette pal_{};
  uint16_t skyLut_[SCREEN_H]{};
  int16_t hillFarY_[SCREEN_W]{};
  int16_t hillNearY_[SCREEN_W]{};
  int16_t grassBladeY_[SCREEN_W]{};
  int16_t minHillY_ = 0;
  int16_t minGrassY_ = GRASS_TOP;
  Cloud clouds_[kCloudCount]{};
  int16_t cloudY0_ = 0;
  int16_t cloudY1_ = 0;
  int16_t celCx_ = 52;
  int16_t celCy_ = 36;
  int16_t celR_ = 16;
  int16_t celY0_ = 20;
  int16_t celY1_ = 52;
  int16_t biteCx_ = 0;
  int16_t biteR_ = 0;
  bool moon_ = false;
  Spark sparks_[kSparkMax]{};
  int sparkCount_ = 0;
  int16_t sparkY0_ = 0;
  int16_t sparkY1_ = 0;

  static const int8_t kSin256[256];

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

  static uint32_t hash2(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
  }

  static int8_t sinQ8(int32_t angQ8) {
    return kSin256[(uint32_t)(angQ8 >> 8) & 255u];
  }

  static int16_t wrapCloudX(int16_t cx) {
    const int16_t period = (int16_t)(SCREEN_W + 80);
    while (cx > (int16_t)(SCREEN_W + 40)) cx = (int16_t)(cx - period);
    while (cx < -40) cx = (int16_t)(cx + period);
    return cx;
  }

  static void initBlob(Blob &b, int16_t cx, int16_t cy, int16_t rx, int16_t ry) {
    b.cx = cx;
    b.cy = cy;
    b.rx = rx;
    b.ry = ry;
    b.rx2 = (int32_t)rx * (int32_t)rx;
    b.ry2 = (int32_t)ry * (int32_t)ry;
    b.rx2ry2 = b.rx2 * b.ry2;
  }

  static int16_t hillRidgeY(int16_t x, int16_t shift, int16_t base, int16_t amp,
                            int32_t freqQ8, int32_t freq2Q8, int32_t phaseQ8,
                            int32_t phase2Q8) {
    const int32_t xf = (int32_t)x + (int32_t)shift;
    const int s1 = (int)sinQ8(xf * freqQ8 + phaseQ8);
    const int s2 = (int)sinQ8(xf * freq2Q8 + phase2Q8);
    const int s = (s1 * 166 + s2 * 89) >> 8;
    const int factor = 70 + (s * 57) / 127;
    return (int16_t)(base - (amp * factor) / 127);
  }

  void rebuildLuts() {
    pal_ = blendedPalette();

    for (int16_t y = 0; y < SCREEN_H; ++y) {
      if (y <= 0) {
        skyLut_[y] = pal_.skyTop;
      } else if (y >= GROUND_Y) {
        skyLut_[y] = pal_.skyBot;
      } else {
        const uint8_t t = (uint8_t)((int)y * 255 / GROUND_Y);
        skyLut_[y] = blendBE(pal_.skyTop, pal_.skyBot, t);
      }
    }

    const int16_t farShift = gfxRoundToI16(tiltX_ * 10.0f);
    const int16_t nearShift = gfxRoundToI16(tiltX_ * 18.0f);
    minHillY_ = SCREEN_H;
    for (int16_t x = 0; x < SCREEN_W; ++x) {
      // Q8 turns: 0.018 rad/px -> 188, 0.024 -> 250; 2.17 harmonic likewise.
      hillFarY_[x] = hillRidgeY(x, farShift, 148, 22, 188, 407, 4172, 5424);
      hillNearY_[x] = hillRidgeY(x, nearShift, 176, 26, 250, 543, 17731, 23053);
      if (hillFarY_[x] < minHillY_) minHillY_ = hillFarY_[x];
      if (hillNearY_[x] < minHillY_) minHillY_ = hillNearY_[x];
    }

    const int32_t swayPhase = (int32_t)(timeSec_ * 12.0f) * 4;
    minGrassY_ = GROUND_Y;
    for (int16_t x = 0; x < SCREEN_W; ++x) {
      const uint32_t h = hash2(x, 17);
      const int16_t bladeH = (int16_t)(6 + (int)(h % 10u));
      const int sway = (int)sinQ8((swayPhase + (int32_t)x * 96) << 8) >> 6;
      int16_t top = (int16_t)(GROUND_Y - bladeH + sway);
      if (top < (int16_t)(GRASS_TOP - 2)) top = (int16_t)(GRASS_TOP - 2);
      if (top >= GROUND_Y) top = (int16_t)(GROUND_Y - 1);
      grassBladeY_[x] = top;
      if (top < minGrassY_) minGrassY_ = top;
    }

    rebuildClouds();
    rebuildCelestial();
    rebuildSparks();
  }

  void rebuildClouds() {
    struct Spec {
      int16_t x;
      int16_t y;
      int16_t rx;
      int16_t ry;
    };
    static const Spec kSpec[kCloudCount] = {
        {40, 34, 28, 10},
        {130, 22, 34, 12},
        {220, 40, 26, 9},
        {300, 28, 22, 8},
    };

    const int16_t shift =
        gfxRoundToI16(tiltX_ * 14.0f + cloudDrift_);
    cloudY0_ = SCREEN_H;
    cloudY1_ = 0;
    for (int i = 0; i < kCloudCount; ++i) {
      const int16_t icx = wrapCloudX((int16_t)(kSpec[i].x + shift));
      const int16_t cy = kSpec[i].y;
      const int16_t rx = kSpec[i].rx;
      const int16_t ry = kSpec[i].ry;
      Cloud &c = clouds_[i];
      initBlob(c.blobs[0], icx, cy, rx, ry);
      initBlob(c.blobs[1], (int16_t)(icx - rx / 2), (int16_t)(cy + 2),
               (int16_t)(rx / 2), (int16_t)(ry - 1));
      initBlob(c.blobs[2], (int16_t)(icx + rx / 2), (int16_t)(cy + 1),
               (int16_t)(rx / 2 + 2), (int16_t)(ry - 1));
      int16_t y0 = cy;
      int16_t y1 = cy;
      for (int b = 0; b < kBlobCount; ++b) {
        const int16_t by0 = (int16_t)(c.blobs[b].cy - c.blobs[b].ry);
        const int16_t by1 = (int16_t)(c.blobs[b].cy + c.blobs[b].ry);
        if (by0 < y0) y0 = by0;
        if (by1 > y1) y1 = by1;
      }
      c.y0 = y0;
      c.y1 = y1;
      if (y0 < cloudY0_) cloudY0_ = y0;
      if (y1 > cloudY1_) cloudY1_ = y1;
    }
  }

  void rebuildCelestial() {
    moon_ = pal_.moon;
    celCx_ = moon_ ? 268 : 52;
    celCy_ = moon_ ? 38 : 36;
    celR_ = moon_ ? 12 : 16;
    celY0_ = (int16_t)(celCy_ - celR_);
    celY1_ = (int16_t)(celCy_ + celR_);
    biteCx_ = (int16_t)(celCx_ + 5);
    biteR_ = 10;
  }

  void rebuildSparks() {
    static const int16_t kStarXY[12][2] = {
        {18, 12},  {44, 28},  {70, 8},   {96, 36}, {122, 18}, {148, 42},
        {176, 14}, {204, 32}, {232, 10}, {258, 26}, {286, 16}, {310, 40},
    };
    static const int16_t kFlyXY[6][2] = {
        {36, 168}, {88, 182}, {140, 174}, {198, 190}, {246, 178}, {300, 186},
    };

    sparkCount_ = 0;
    sparkY0_ = SCREEN_H;
    sparkY1_ = 0;
    const int tw = (int)(timeSec_ * 32.0f);

    const bool nightStars = pal_.stars;
    const bool duskFlies =
        pal_.stars || targetMood_ == WEATHER_TWILIGHT ||
        mood_ == WEATHER_TWILIGHT || targetMood_ == WEATHER_STARRY_NIGHT;

    if (nightStars) {
      for (int i = 0; i < 12 && sparkCount_ < kSparkMax; ++i) {
        const int phase = (tw + i * 7) & 31;
        const uint8_t bri = (uint8_t)(168 + ((phase < 16) ? phase : (31 - phase)) * 5);
        Spark &s = sparks_[sparkCount_++];
        s.x = kStarXY[i][0];
        s.y = kStarXY[i][1];
        s.color = rgb565BE(bri, bri, (uint8_t)(bri > 20 ? bri - 20 : 0));
        s.glow = 0;
        if (s.y < sparkY0_) sparkY0_ = s.y;
        if (s.y > sparkY1_) sparkY1_ = s.y;
      }
    }

    if (duskFlies) {
      for (int i = 0; i < 6 && sparkCount_ < kSparkMax; ++i) {
        const int phase = (tw + i * 11) & 31;
        const uint8_t bri = (uint8_t)(140 + ((phase < 16) ? phase : (31 - phase)) * 6);
        Spark &s = sparks_[sparkCount_++];
        s.x = kFlyXY[i][0];
        s.y = kFlyXY[i][1];
        s.color = rgb565BE(bri, (uint8_t)(bri - 30), 48);
        s.glow = 1;
        if (s.y < sparkY0_) sparkY0_ = s.y;
        if ((int16_t)(s.y + 1) > sparkY1_) sparkY1_ = (int16_t)(s.y + 1);
      }
    }

    if (sparkCount_ == 0) {
      sparkY0_ = 1;
      sparkY1_ = 0;
    }
  }

  static bool inBlob(const Blob &b, int16_t x, int16_t y) {
    const int32_t dx = (int32_t)x - (int32_t)b.cx;
    const int32_t dy = (int32_t)y - (int32_t)b.cy;
    return (dx * dx) * b.ry2 + (dy * dy) * b.rx2 <= b.rx2ry2;
  }

  void paintCelestial(uint16_t *row, int16_t w, int16_t y) const {
    const int16_t dy = (int16_t)(y - celCy_);
    const int32_t r2 = (int32_t)celR_ * (int32_t)celR_;
    int16_t x0 = (int16_t)(celCx_ - celR_);
    int16_t x1 = (int16_t)(celCx_ + celR_);
    if (x0 < 0) x0 = 0;
    if (x1 >= w) x1 = (int16_t)(w - 1);
    for (int16_t x = x0; x <= x1; ++x) {
      const int32_t dx = (int32_t)x - (int32_t)celCx_;
      if (dx * dx + (int32_t)dy * (int32_t)dy <= r2) row[x] = pal_.sun;
    }
    if (!moon_) return;
    const int16_t mdy = dy;
    const int32_t mr2 = (int32_t)biteR_ * (int32_t)biteR_;
    if (mdy < -biteR_ || mdy > biteR_) return;
    int16_t mx0 = (int16_t)(biteCx_ - biteR_);
    int16_t mx1 = (int16_t)(biteCx_ + biteR_);
    if (mx0 < 0) mx0 = 0;
    if (mx1 >= w) mx1 = (int16_t)(w - 1);
    const uint16_t sky = skyLut_[y];
    for (int16_t x = mx0; x <= mx1; ++x) {
      const int32_t dx = (int32_t)x - (int32_t)biteCx_;
      if (dx * dx + (int32_t)mdy * (int32_t)mdy <= mr2) row[x] = sky;
    }
  }

  void paintSparks(uint16_t *row, int16_t w, int16_t y) const {
    for (int i = 0; i < sparkCount_; ++i) {
      const Spark &s = sparks_[i];
      if (s.glow) {
        if (y < s.y - 1 || y > s.y + 1) continue;
        for (int16_t oy = -1; oy <= 1; ++oy) {
          if ((int16_t)(s.y + oy) != y) continue;
          for (int16_t ox = -1; ox <= 1; ++ox) {
            const int16_t x = (int16_t)(s.x + ox);
            if (x < 0 || x >= w) continue;
            if (ox == 0 && oy == 0) {
              row[x] = s.color;
            } else if (ox == 0 || oy == 0) {
              row[x] = blendBE(row[x], s.color, 96);
            }
          }
        }
      } else if (s.y == y && s.x >= 0 && s.x < w) {
        row[s.x] = s.color;
      }
    }
  }

  void paintClouds(uint16_t *row, int16_t w, int16_t y) const {
    for (int i = 0; i < kCloudCount; ++i) {
      const Cloud &c = clouds_[i];
      if (y < c.y0 || y > c.y1) continue;
      for (int b = 0; b < kBlobCount; ++b) {
        const Blob &blob = c.blobs[b];
        if (blob.rx <= 0 || blob.ry <= 0) continue;
        if (y < blob.cy - blob.ry || y > blob.cy + blob.ry) continue;
        int16_t x0 = (int16_t)(blob.cx - blob.rx);
        int16_t x1 = (int16_t)(blob.cx + blob.rx);
        if (x0 < 0) x0 = 0;
        if (x1 >= w) x1 = (int16_t)(w - 1);
        for (int16_t x = x0; x <= x1; ++x) {
          if (inBlob(blob, x, y)) row[x] = pal_.cloud;
        }
      }
    }
  }

  void paintHills(uint16_t *row, int16_t w, int16_t y) const {
    for (int16_t x = 0; x < w; ++x) {
      if (y >= hillFarY_[x]) row[x] = pal_.hillFar;
      if (y >= hillNearY_[x]) row[x] = pal_.hillNear;
    }
  }

  void paintBusStop(uint16_t *row, int16_t w, int16_t y) const {
    const int16_t x0 = (kBusX0 < 0) ? 0 : kBusX0;
    int16_t x1 = kBusX1;
    if (x1 >= w) x1 = (int16_t)(w - 1);
    if (x0 > x1) return;

    // Round sign plate near the top of the post.
    const int16_t plateCx = 284;
    const int16_t plateCy = 160;
    const int16_t plateRx = 11;
    const int16_t plateRy = 8;
    if (y >= (int16_t)(plateCy - plateRy) && y <= (int16_t)(plateCy + plateRy)) {
      const int32_t rx2 = (int32_t)plateRx * plateRx;
      const int32_t ry2 = (int32_t)plateRy * plateRy;
      const int32_t lim = rx2 * ry2;
      const int32_t dy = (int32_t)y - plateCy;
      for (int16_t x = x0; x <= x1; ++x) {
        const int32_t dx = (int32_t)x - plateCx;
        if ((dx * dx) * ry2 + (dy * dy) * rx2 <= lim) {
          const bool rim =
              (dx * dx) * ry2 + (dy * dy) * rx2 >= (lim * 3) / 4;
          row[x] = rim ? pal_.woodDark : pal_.wood;
        }
      }
    }

    // Tiny peaked cap above the plate.
    if (y >= 150 && y <= 154) {
      const int16_t half = (int16_t)(3 + (154 - y));
      for (int16_t x = (int16_t)(plateCx - half); x <= (int16_t)(plateCx + half);
           ++x) {
        if (x >= x0 && x <= x1) row[x] = pal_.woodDark;
      }
    }

    // Post down into the grass line.
    if (y >= 168 && y <= GROUND_Y) {
      if (283 >= x0 && 283 <= x1) row[283] = pal_.woodDark;
      if (284 >= x0 && 284 <= x1) row[284] = pal_.wood;
      if (285 >= x0 && 285 <= x1) row[285] = pal_.woodDark;
    }
  }

  void paintGrass(uint16_t *row, int16_t w, int16_t y) const {
    for (int16_t x = 0; x < w; ++x) {
      if (y < grassBladeY_[x]) continue;
      const uint32_t h = hash2(x, 17);
      const int lean = (int)((h >> 5) & 3u) - 1;
      const int16_t srcX = (int16_t)(x - lean * (GROUND_Y - y) / 6);
      if (srcX < 0 || srcX >= w) continue;
      if ((hash2(srcX, 17) & 3u) == 0u) continue;
      row[x] = (h & 1u) ? pal_.grass : pal_.grassDark;
    }
  }
};

inline const int8_t SceneBackground::kSin256[256] = {
    0,    3,    6,    9,    12,   16,   19,   22,   25,   28,   31,   34,
    37,   40,   43,   46,   49,   51,   54,   57,   60,   63,   65,   68,
    71,   73,   76,   78,   81,   83,   85,   88,   90,   92,   94,   96,
    98,   100,  102,  104,  106,  107,  109,  111,  112,  113,  115,  116,
    117,  118,  120,  121,  122,  122,  123,  124,  125,  125,  126,  126,
    126,  127,  127,  127,  127,  127,  127,  127,  126,  126,  126,  125,
    125,  124,  123,  122,  122,  121,  120,  118,  117,  116,  115,  113,
    112,  111,  109,  107,  106,  104,  102,  100,  98,   96,   94,   92,
    90,   88,   85,   83,   81,   78,   76,   73,   71,   68,   65,   63,
    60,   57,   54,   51,   49,   46,   43,   40,   37,   34,   31,   28,
    25,   22,   19,   16,   12,   9,    6,    3,    0,    -3,   -6,   -9,
    -12,  -16,  -19,  -22,  -25,  -28,  -31,  -34,  -37,  -40,  -43,  -46,
    -49,  -51,  -54,  -57,  -60,  -63,  -65,  -68,  -71,  -73,  -76,  -78,
    -81,  -83,  -85,  -88,  -90,  -92,  -94,  -96,  -98,  -100, -102, -104,
    -106, -107, -109, -111, -112, -113, -115, -116, -117, -118, -120, -121,
    -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122,
    -122, -121, -120, -118, -117, -116, -115, -113, -112, -111, -109, -107,
    -106, -104, -102, -100, -98,  -96,  -94,  -92,  -90,  -88,  -85,  -83,
    -81,  -78,  -76,  -73,  -71,  -68,  -65,  -63,  -60,  -57,  -54,  -51,
    -49,  -46,  -43,  -40,  -37,  -34,  -31,  -28,  -25,  -22,  -19,  -16,
    -12,  -9,   -6,   -3};

}  // namespace totoro
