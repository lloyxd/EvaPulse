/*
  EvaPulse TotoroBuddy — persisted motion / UI configuration with CRC32.
  Arduino builds store a blob in NVS via Preferences namespace "totorobuddy".
  Host C++17 builds keep an in-memory mock with the same load/save/clear API.
*/
#pragma once

#include "../board_pins.h"
#include "axis_orientations.h"
#include "motion_profiles.h"

#include <stddef.h>
#include <stdint.h>

#ifdef ARDUINO
#include <Preferences.h>
#endif

namespace totoro {

inline constexpr uint32_t kConfigMagic = 0x544F5442u;  // 'TOTB'
inline constexpr uint16_t kConfigVersion = 1;
#ifdef ARDUINO
inline constexpr const char *kConfigNvsNamespace = "totorobuddy";
inline constexpr const char *kConfigNvsKey = "cfg";
#endif

struct PersistedConfig {
  uint32_t magic;
  uint16_t version;
  int16_t volPct;
  uint8_t sensPreset;
  uint8_t mountPreset;
  uint8_t hudEnabled;
  uint8_t spiMhz;
  uint8_t rotation;
  uint8_t invert;
  float gxBias;
  float gyBias;
  float gzBias;
  uint32_t crc32;
};

inline uint32_t crc32Update(uint32_t crc, const void *data, size_t len) {
  const uint8_t *bytes = static_cast<const uint8_t *>(data);
  for (size_t i = 0; i < len; ++i) {
    crc ^= static_cast<uint32_t>(bytes[i]);
    for (uint8_t bit = 0; bit < 8; ++bit) {
      const uint32_t mask = static_cast<uint32_t>(-(static_cast<int32_t>(crc & 1u)));
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return crc;
}

inline uint32_t computeConfigCrc(const PersistedConfig &cfg) {
  uint32_t crc = 0xFFFFFFFFu;
  crc = crc32Update(crc, &cfg.magic, sizeof(cfg.magic));
  crc = crc32Update(crc, &cfg.version, sizeof(cfg.version));
  crc = crc32Update(crc, &cfg.volPct, sizeof(cfg.volPct));
  crc = crc32Update(crc, &cfg.sensPreset, sizeof(cfg.sensPreset));
  crc = crc32Update(crc, &cfg.mountPreset, sizeof(cfg.mountPreset));
  crc = crc32Update(crc, &cfg.hudEnabled, sizeof(cfg.hudEnabled));
  crc = crc32Update(crc, &cfg.spiMhz, sizeof(cfg.spiMhz));
  crc = crc32Update(crc, &cfg.rotation, sizeof(cfg.rotation));
  crc = crc32Update(crc, &cfg.invert, sizeof(cfg.invert));
  crc = crc32Update(crc, &cfg.gxBias, sizeof(cfg.gxBias));
  crc = crc32Update(crc, &cfg.gyBias, sizeof(cfg.gyBias));
  crc = crc32Update(crc, &cfg.gzBias, sizeof(cfg.gzBias));
  return crc ^ 0xFFFFFFFFu;
}

inline bool validateConfig(const PersistedConfig &cfg) {
  if (cfg.magic != kConfigMagic) {
    return false;
  }
  if (cfg.version != kConfigVersion) {
    return false;
  }
  if (cfg.crc32 != computeConfigCrc(cfg)) {
    return false;
  }
  if (cfg.volPct < 0 || cfg.volPct > 100) {
    return false;
  }
  if (cfg.sensPreset >= static_cast<uint8_t>(SENS_COUNT)) {
    return false;
  }
  if (cfg.mountPreset >= static_cast<uint8_t>(MOUNT_COUNT)) {
    return false;
  }
  if (cfg.hudEnabled > 1) {
    return false;
  }
  if (cfg.spiMhz != 8 && cfg.spiMhz != 16 && cfg.spiMhz != 27 && cfg.spiMhz != 40) {
    return false;
  }
  if (cfg.rotation > 3) {
    return false;
  }
  if (cfg.invert > 1) {
    return false;
  }
  return true;
}

inline PersistedConfig defaultConfig() {
  PersistedConfig cfg{};
  cfg.magic = kConfigMagic;
  cfg.version = kConfigVersion;
  cfg.volPct = static_cast<int16_t>(AUDIO_INIT_VOL);
  cfg.sensPreset = static_cast<uint8_t>(SENS_NORMAL);
  cfg.mountPreset = static_cast<uint8_t>(MOUNT_FLAT);
  cfg.hudEnabled = 0;
  cfg.spiMhz = static_cast<uint8_t>(TFT_SPI_HZ / 1000000UL);
  cfg.rotation = static_cast<uint8_t>(TFT_INIT_ROT);
  cfg.invert = TFT_INIT_INV ? static_cast<uint8_t>(1) : static_cast<uint8_t>(0);
  cfg.gxBias = 0.0f;
  cfg.gyBias = 0.0f;
  cfg.gzBias = 0.0f;
  cfg.crc32 = computeConfigCrc(cfg);
  return cfg;
}

inline PersistedConfig sealedConfig(PersistedConfig cfg) {
  cfg.magic = kConfigMagic;
  cfg.version = kConfigVersion;
  cfg.crc32 = computeConfigCrc(cfg);
  return cfg;
}

class CalibrationStore {
public:
  CalibrationStore()
#ifndef ARDUINO
      : hostHas_(false)
#endif
  {
#ifndef ARDUINO
    hostCfg_ = defaultConfig();
#endif
  }

  bool load(PersistedConfig &out) {
#ifdef ARDUINO
    Preferences prefs;
    if (!prefs.begin(kConfigNvsNamespace, true)) {
      out = defaultConfig();
      return false;
    }
    const size_t n = prefs.getBytesLength(kConfigNvsKey);
    if (n != sizeof(PersistedConfig)) {
      prefs.end();
      out = defaultConfig();
      return false;
    }
    PersistedConfig loaded{};
    const size_t got = prefs.getBytes(kConfigNvsKey, &loaded, sizeof(loaded));
    prefs.end();
    if (got != sizeof(loaded) || !validateConfig(loaded)) {
      out = defaultConfig();
      return false;
    }
    out = loaded;
    return true;
#else
    if (!hostHas_ || !validateConfig(hostCfg_)) {
      out = defaultConfig();
      return false;
    }
    out = hostCfg_;
    return true;
#endif
  }

  bool save(const PersistedConfig &cfg) {
    const PersistedConfig sealed = sealedConfig(cfg);
    if (!validateConfig(sealed)) {
      return false;
    }
#ifdef ARDUINO
    Preferences prefs;
    if (!prefs.begin(kConfigNvsNamespace, false)) {
      return false;
    }
    const size_t wrote = prefs.putBytes(kConfigNvsKey, &sealed, sizeof(sealed));
    prefs.end();
    return wrote == sizeof(sealed);
#else
    hostCfg_ = sealed;
    hostHas_ = true;
    return true;
#endif
  }

  bool clear() {
#ifdef ARDUINO
    Preferences prefs;
    if (!prefs.begin(kConfigNvsNamespace, false)) {
      return false;
    }
    const bool ok = prefs.clear();
    prefs.end();
    return ok;
#else
    hostCfg_ = defaultConfig();
    hostHas_ = false;
    return true;
#endif
  }

private:
#ifndef ARDUINO
  PersistedConfig hostCfg_;
  bool hostHas_;
#endif
};

}  // namespace totoro
