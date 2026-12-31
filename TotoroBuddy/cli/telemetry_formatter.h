/*
  EvaPulse TotoroBuddy — zero-heap Serial telemetry formatters.
  Pure C++17, snprintf-based. Host dashboard and verify_hardware.py parse
  the same INFO / IMU / JSON lines.
*/
#pragma once

#include "../app_types.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace totoro {

struct InfoTelemetry {
  float fps;
  uint32_t drawMs;
  uint32_t freeHeap;
  uint16_t displayW;
  uint16_t displayH;
  uint8_t rot;
  uint8_t inv;
  float spiMhz;
  uint16_t frames;
  uint32_t bytes;
  bool imuOnline;
  uint8_t imuAddr;
  uint8_t imuWho;
  int volPercent;
  bool muted;
  TrioScene scene;
  uint32_t skippedStrips;
  uint8_t bigState;
  uint8_t chuState;
  uint8_t chibiState;
};

struct ImuTelemetry {
  bool online;
  uint8_t addr;
  uint8_t who;
  uint32_t err;
  float ax;
  float ay;
  float az;
  float mag;
  float gx;
  float gy;
  float gz;
  float pitch;
  float roll;
  float tiltX;
  float tiltY;
  float energy;
  float tempC;
  bool upsideDown;
  MotionGesture gesture;
};

namespace telemetry_detail {

inline int clampSnprintf(char *buf, size_t cap, int n) {
  if (!buf || cap == 0) return n;
  if (n < 0) {
    buf[0] = '\0';
    return n;
  }
  if ((size_t)n >= cap) buf[cap - 1] = '\0';
  return n;
}

inline const char *safeName(const char *s) {
  return (s && s[0] != '\0') ? s : "UNKNOWN";
}

}  // namespace telemetry_detail

// Clean INFO line consumed by verify_hardware.py:
//   fps=  freeHeap=  display=320x240  frames=521  spi=  imu=  vol=  scene=  skippedStrips=
inline int formatInfoLine(char *buf, size_t cap, const InfoTelemetry &info) {
  if (!buf || cap == 0) return -1;
  const int n = snprintf(
      buf, cap,
      "INFO fps=%.1f drawMs=%lu freeHeap=%lu display=%ux%u rot=%u inv=%u spi=%.1fMHz "
      "frames=%u bytes=%lu imu=%s addr=0x%02X who=0x%02X vol=%d%% mute=%d scene=%s "
      "skippedStrips=%lu big=%u chu=%u chibi=%u",
      (double)info.fps,
      (unsigned long)info.drawMs,
      (unsigned long)info.freeHeap,
      (unsigned)info.displayW,
      (unsigned)info.displayH,
      (unsigned)info.rot,
      (unsigned)info.inv,
      (double)info.spiMhz,
      (unsigned)info.frames,
      (unsigned long)info.bytes,
      info.imuOnline ? "ONLINE" : "OFFLINE",
      (unsigned)info.imuAddr,
      (unsigned)info.imuWho,
      info.volPercent,
      info.muted ? 1 : 0,
      telemetry_detail::safeName(sceneName(info.scene)),
      (unsigned long)info.skippedStrips,
      (unsigned)info.bigState,
      (unsigned)info.chuState,
      (unsigned)info.chibiState);
  return telemetry_detail::clampSnprintf(buf, cap, n);
}

inline int formatInfoLine(char *buf, size_t cap, float fps, uint32_t freeHeap,
                          uint16_t displayW, uint16_t displayH, uint16_t frames,
                          float spiMhz, bool imuOnline, int volPercent,
                          TrioScene scene, uint32_t skippedStrips) {
  InfoTelemetry info{};
  info.fps = fps;
  info.freeHeap = freeHeap;
  info.displayW = displayW;
  info.displayH = displayH;
  info.frames = frames;
  info.spiMhz = spiMhz;
  info.imuOnline = imuOnline;
  info.volPercent = volPercent;
  info.scene = scene;
  info.skippedStrips = skippedStrips;
  return formatInfoLine(buf, cap, info);
}

// Clean IMU line consumed by verify_hardware.py:
//   online=  addr=0x%02X  who=0x%02X  ax=  ay=  az=  |a|=  gx=  gy=  gz=  temp=  gesture=
inline int formatImuLine(char *buf, size_t cap, const ImuTelemetry &imu) {
  if (!buf || cap == 0) return -1;
  const int n = snprintf(
      buf, cap,
      "IMU online=%d addr=0x%02X who=0x%02X err=%lu "
      "ax=%.3f ay=%.3f az=%.3f |a|=%.3fg gx=%.1f gy=%.1f gz=%.1f "
      "pitch=%.1f roll=%.1f tilt=(%.2f,%.2f) energy=%.2f temp=%.1fC "
      "upside=%d gesture=%s",
      imu.online ? 1 : 0,
      (unsigned)imu.addr,
      (unsigned)imu.who,
      (unsigned long)imu.err,
      (double)imu.ax, (double)imu.ay, (double)imu.az,
      (double)imu.mag,
      (double)imu.gx, (double)imu.gy, (double)imu.gz,
      (double)imu.pitch, (double)imu.roll,
      (double)imu.tiltX, (double)imu.tiltY,
      (double)imu.energy,
      (double)imu.tempC,
      imu.upsideDown ? 1 : 0,
      telemetry_detail::safeName(gestureName(imu.gesture)));
  return telemetry_detail::clampSnprintf(buf, cap, n);
}

inline int formatImuLine(char *buf, size_t cap, bool online, uint8_t addr, uint8_t who,
                         float ax, float ay, float az, float mag, float gx, float gy,
                         float gz, float tempC, MotionGesture gesture) {
  ImuTelemetry imu{};
  imu.online = online;
  imu.addr = addr;
  imu.who = who;
  imu.ax = ax;
  imu.ay = ay;
  imu.az = az;
  imu.mag = mag;
  imu.gx = gx;
  imu.gy = gy;
  imu.gz = gz;
  imu.tempC = tempC;
  imu.gesture = gesture;
  return formatImuLine(buf, cap, imu);
}

// Compact single-line JSON for the host live motion dashboard.
inline int formatJsonTelemetry(char *buf, size_t cap, const InfoTelemetry &info,
                               const ImuTelemetry &imu) {
  if (!buf || cap == 0) return -1;
  const int n = snprintf(
      buf, cap,
      "{\"fps\":%.1f,\"drawMs\":%lu,\"heap\":%lu,\"w\":%u,\"h\":%u,\"rot\":%u,\"inv\":%u,"
      "\"spi\":%.1f,\"frames\":%u,\"bytes\":%lu,\"vol\":%d,\"mute\":%d,\"scene\":\"%s\","
      "\"skip\":%lu,\"imu\":%d,\"addr\":%u,\"who\":%u,\"err\":%lu,"
      "\"ax\":%.3f,\"ay\":%.3f,\"az\":%.3f,\"a\":%.3f,"
      "\"gx\":%.1f,\"gy\":%.1f,\"gz\":%.1f,"
      "\"pitch\":%.1f,\"roll\":%.1f,\"tx\":%.2f,\"ty\":%.2f,\"energy\":%.2f,"
      "\"temp\":%.1f,\"upside\":%d,\"gesture\":\"%s\"}",
      (double)info.fps,
      (unsigned long)info.drawMs,
      (unsigned long)info.freeHeap,
      (unsigned)info.displayW,
      (unsigned)info.displayH,
      (unsigned)info.rot,
      (unsigned)info.inv,
      (double)info.spiMhz,
      (unsigned)info.frames,
      (unsigned long)info.bytes,
      info.volPercent,
      info.muted ? 1 : 0,
      telemetry_detail::safeName(sceneName(info.scene)),
      (unsigned long)info.skippedStrips,
      imu.online ? 1 : 0,
      (unsigned)imu.addr,
      (unsigned)imu.who,
      (unsigned long)imu.err,
      (double)imu.ax, (double)imu.ay, (double)imu.az, (double)imu.mag,
      (double)imu.gx, (double)imu.gy, (double)imu.gz,
      (double)imu.pitch, (double)imu.roll,
      (double)imu.tiltX, (double)imu.tiltY,
      (double)imu.energy,
      (double)imu.tempC,
      imu.upsideDown ? 1 : 0,
      telemetry_detail::safeName(gestureName(imu.gesture)));
  return telemetry_detail::clampSnprintf(buf, cap, n);
}

}  // namespace totoro
