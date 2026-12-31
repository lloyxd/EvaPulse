/*
  EvaPulse TotoroBuddy — MPU-6050 / GY-521 I2C driver.
  Compiles on ESP32 Arduino (Wire) and on host C++17 when ARDUINO is undefined.
*/
#pragma once

#include "../app_types.h"
#include "../board_pins.h"

#include <stdint.h>
#include <math.h>

#ifdef ARDUINO
#include <Arduino.h>
#include <Wire.h>
#endif

namespace totoro {

class Mpu6050Driver {
public:
  static constexpr uint8_t kRegSmplrtDiv = 0x19;
  static constexpr uint8_t kRegConfig = 0x1A;
  static constexpr uint8_t kRegGyroConfig = 0x1B;
  static constexpr uint8_t kRegAccelConfig = 0x1C;
  static constexpr uint8_t kRegAccelXoutH = 0x3B;
  static constexpr uint8_t kRegSignalPathReset = 0x68;
  static constexpr uint8_t kRegPwrMgmt1 = 0x6B;
  static constexpr uint8_t kRegPwrMgmt2 = 0x6C;
  static constexpr uint8_t kRegWhoAmI = 0x75;

  static constexpr float kAccelLsbPerG = 4096.0f;  // ±8g
  static constexpr float kGyroLsbPerDps = 32.8f;   // ±1000 dps
  static constexpr uint8_t kRecoverAfterFails = 8;

  Mpu6050Driver() { resetState(); }

  bool begin(int sda = MPU_SDA_PIN, int scl = MPU_SCL_PIN, uint32_t i2cHz = MPU_I2C_HZ) {
    sda_ = sda;
    scl_ = scl;
    i2cHz_ = i2cHz;
    online_ = false;
    addr_ = 0;
    whoAmI_ = 0;
    consecutiveFails_ = 0;

#ifdef ARDUINO
    Wire.begin(sda_, scl_, i2cHz_);
    Wire.setTimeOut(15);

    const uint8_t candidates[2] = {MPU_ADDR_PRIMARY, MPU_ADDR_ALT};
    for (uint8_t i = 0; i < 2; ++i) {
      const uint8_t candidate = candidates[i];
      uint8_t who = 0;
      if (!probeAddress(candidate, who)) {
        continue;
      }
      if (!isAcceptedWhoAmI(who)) {
        Serial.printf("[MPU] addr=0x%02X WHO_AM_I=0x%02X rejected\n", candidate, who);
        continue;
      }
      addr_ = candidate;
      whoAmI_ = who;
      Serial.printf("[MPU] detected addr=0x%02X WHO_AM_I=0x%02X\n", addr_, whoAmI_);
      if (!configureChip()) {
        Serial.printf("[MPU] configure failed at addr=0x%02X\n", addr_);
        addr_ = 0;
        whoAmI_ = 0;
        continue;
      }
      online_ = true;
      return true;
    }

    Serial.println("[MPU] no MPU-6050 / GY-521 found on 0x68 or 0x69");
    return false;
#else
    (void)sda_;
    (void)scl_;
    (void)i2cHz_;
    return false;
#endif
  }

  // Detect bus-stuck or latched-register 14-byte IMU bursts (pure C++ for unit testing).
  static bool isCorruptedBurst14(const uint8_t buf[14]) {
    if (!buf) return true;
    bool allZero = true;
    bool allOnes = true;
    for (uint8_t i = 0; i < 14; ++i) {
      if (buf[i] != 0x00) allZero = false;
      if (buf[i] != 0xFF) allOnes = false;
    }
    if (allZero || allOnes) return true;
    const int16_t rawAy = be16(buf[2], buf[3]);
    const int16_t rawAz = be16(buf[4], buf[5]);
    const int16_t rawTemp = be16(buf[6], buf[7]);
    if (rawAy == rawAz && rawAz == rawTemp && rawTemp != 0) {
      return true;
    }
    return false;
  }

  static bool isCalibrationMagValid(float magG) {
    return isfinite(magG) && magG >= 0.50f && magG <= 1.60f;
  }

  bool readSample(ImuRawSample &out) {
    out = ImuRawSample{};
    out.valid = false;
    out.timestamp_ms = nowMs();

    if (!online_ || addr_ == 0) {
      return false;
    }

#ifdef ARDUINO
    uint8_t buf[14];
    if (!readRegs(kRegAccelXoutH, buf, 14)) {
      ++errorCount_;
      ++consecutiveFails_;
      if (consecutiveFails_ >= kRecoverAfterFails) {
        softRecover();
      }
      return false;
    }

    if (isCorruptedBurst14(buf)) {
      ++errorCount_;
      ++consecutiveFails_;
      if (consecutiveFails_ >= kRecoverAfterFails) {
        softRecover();
      }
      return false;
    }

    consecutiveFails_ = 0;

    const int16_t rawAx = be16(buf[0], buf[1]);
    const int16_t rawAy = be16(buf[2], buf[3]);
    const int16_t rawAz = be16(buf[4], buf[5]);
    const int16_t rawTemp = be16(buf[6], buf[7]);
    const int16_t rawGx = be16(buf[8], buf[9]);
    const int16_t rawGy = be16(buf[10], buf[11]);
    const int16_t rawGz = be16(buf[12], buf[13]);

    float ax = static_cast<float>(rawAx) / kAccelLsbPerG;
    float ay = static_cast<float>(rawAy) / kAccelLsbPerG;
    float az = static_cast<float>(rawAz) / kAccelLsbPerG;
    float gx = static_cast<float>(rawGx) / kGyroLsbPerDps;
    float gy = static_cast<float>(rawGy) / kGyroLsbPerDps;
    float gz = static_cast<float>(rawGz) / kGyroLsbPerDps;

    applyAxisMap(ax, ay, az);
    applyAxisMap(gx, gy, gz);

    ax -= biasAx_;
    ay -= biasAy_;
    az -= biasAz_;
    gx -= biasGx_;
    gy -= biasGy_;
    gz -= biasGz_;

    out.ax_g = ax;
    out.ay_g = ay;
    out.az_g = az;
    out.gx_dps = gx;
    out.gy_dps = gy;
    out.gz_dps = gz;
    if (whoAmI_ == 0x70 || whoAmI_ == 0x71 || whoAmI_ == 0x72 || whoAmI_ == 0x73) {
      out.temp_c = static_cast<float>(rawTemp) / 333.87f + 21.0f;
    } else {
      out.temp_c = static_cast<float>(rawTemp) / 340.0f + 36.53f;
    }
    out.timestamp_ms = nowMs();
    out.valid = true;
    lastRaw_ = out;
    return true;
#else
    return false;
#endif
  }

  bool calibrate(uint16_t samples = 120) {
    if (!online_ || samples == 0) {
      return false;
    }

#ifdef ARDUINO
    const float savedBax = biasAx_;
    const float savedBay = biasAy_;
    const float savedBaz = biasAz_;
    const float savedBgx = biasGx_;
    const float savedBgy = biasGy_;
    const float savedBgz = biasGz_;
    biasAx_ = biasAy_ = biasAz_ = 0.0f;
    biasGx_ = biasGy_ = biasGz_ = 0.0f;

    double sumAx = 0.0;
    double sumAy = 0.0;
    double sumAz = 0.0;
    double sumGx = 0.0;
    double sumGy = 0.0;
    double sumGz = 0.0;
    uint16_t got = 0;

    for (uint16_t i = 0; i < samples; ++i) {
      ImuRawSample s;
      if (readSample(s) && s.valid) {
        sumAx += static_cast<double>(s.ax_g);
        sumAy += static_cast<double>(s.ay_g);
        sumAz += static_cast<double>(s.az_g);
        sumGx += static_cast<double>(s.gx_dps);
        sumGy += static_cast<double>(s.gy_dps);
        sumGz += static_cast<double>(s.gz_dps);
        ++got;
      }
      delay(5);
    }

    if (got < (samples / 2) || got == 0) {
      biasAx_ = savedBax;
      biasAy_ = savedBay;
      biasAz_ = savedBaz;
      biasGx_ = savedBgx;
      biasGy_ = savedBgy;
      biasGz_ = savedBgz;
      Serial.println("[MPU] calibrate failed: too few valid samples");
      return false;
    }

    const float inv = 1.0f / static_cast<float>(got);
    const float meanAx = static_cast<float>(sumAx) * inv;
    const float meanAy = static_cast<float>(sumAy) * inv;
    const float meanAz = static_cast<float>(sumAz) * inv;
    biasGx_ = static_cast<float>(sumGx) * inv;
    biasGy_ = static_cast<float>(sumGy) * inv;
    biasGz_ = static_cast<float>(sumGz) * inv;

    // Any-angle accel bias: keep the measured gravity direction, restore 1 g magnitude.
    // Reject corrupted calibration magnitudes outside [0.5g, 1.6g] cleanly.
    const float mag = sqrtf(meanAx * meanAx + meanAy * meanAy + meanAz * meanAz);
    if (isCalibrationMagValid(mag)) {
      const float scale = 1.0f - (1.0f / mag);
      biasAx_ = meanAx * scale;
      biasAy_ = meanAy * scale;
      biasAz_ = meanAz * scale;
    } else {
      biasAx_ = 0.0f;
      biasAy_ = 0.0f;
      biasAz_ = 0.0f;
    }

    Serial.printf("[MPU] calibrated n=%u gyroBias=(%.2f,%.2f,%.2f) accelBias=(%.3f,%.3f,%.3f) |g|=%.3f\n",
                  static_cast<unsigned>(got),
                  static_cast<double>(biasGx_), static_cast<double>(biasGy_), static_cast<double>(biasGz_),
                  static_cast<double>(biasAx_), static_cast<double>(biasAy_), static_cast<double>(biasAz_),
                  static_cast<double>(mag));
    return true;
#else
    (void)samples;
    return false;
#endif
  }

  // Signed source axes: +1=X, -1=-X, +2=Y, -2=-Y, +3=Z, -3=-Z.
  void setAxisMap(int8_t xFrom, int8_t yFrom, int8_t zFrom) {
    mapSrc_[0] = axisIndex(xFrom);
    mapSrc_[1] = axisIndex(yFrom);
    mapSrc_[2] = axisIndex(zFrom);
    mapSign_[0] = axisSign(xFrom);
    mapSign_[1] = axisSign(yFrom);
    mapSign_[2] = axisSign(zFrom);
  }

  void setAxisMap(bool swapXY, bool invertX, bool invertY, bool invertZ) {
    remapAxes(swapXY, invertX, invertY, invertZ);
  }

  void remapAxes(bool swapXY, bool invertX, bool invertY, bool invertZ = false) {
    if (swapXY) {
      setAxisMap(invertX ? static_cast<int8_t>(-2) : static_cast<int8_t>(2),
                 invertY ? static_cast<int8_t>(-1) : static_cast<int8_t>(1),
                 invertZ ? static_cast<int8_t>(-3) : static_cast<int8_t>(3));
    } else {
      setAxisMap(invertX ? static_cast<int8_t>(-1) : static_cast<int8_t>(1),
                 invertY ? static_cast<int8_t>(-2) : static_cast<int8_t>(2),
                 invertZ ? static_cast<int8_t>(-3) : static_cast<int8_t>(3));
    }
  }

  bool isOnline() const { return online_; }
  uint8_t i2cAddress() const { return addr_; }
  uint8_t whoAmI() const { return whoAmI_; }
  uint32_t errorCount() const { return errorCount_; }
  const ImuRawSample &lastRaw() const { return lastRaw_; }

  void gyroBias(float &gx, float &gy, float &gz) const {
    gx = biasGx_;
    gy = biasGy_;
    gz = biasGz_;
  }

  void accelBias(float &ax, float &ay, float &az) const {
    ax = biasAx_;
    ay = biasAy_;
    az = biasAz_;
  }

private:
  static int16_t be16(uint8_t hi, uint8_t lo) {
    return static_cast<int16_t>((static_cast<uint16_t>(hi) << 8) | static_cast<uint16_t>(lo));
  }

  static bool isAcceptedWhoAmI(uint8_t who) {
    switch (who) {
      case 0x68:
      case 0x69:
      case 0x70:
      case 0x71:
      case 0x72:
      case 0x73:
      case 0x98:
        return true;
      default:
        return false;
    }
  }

  static uint8_t axisIndex(int8_t encoded) {
    const int8_t mag = encoded < 0 ? static_cast<int8_t>(-encoded) : encoded;
    if (mag == 2) return 1;
    if (mag == 3) return 2;
    return 0;
  }

  static int8_t axisSign(int8_t encoded) {
    return encoded < 0 ? static_cast<int8_t>(-1) : static_cast<int8_t>(1);
  }

  void resetState() {
    sda_ = MPU_SDA_PIN;
    scl_ = MPU_SCL_PIN;
    i2cHz_ = MPU_I2C_HZ;
    addr_ = 0;
    whoAmI_ = 0;
    online_ = false;
    errorCount_ = 0;
    consecutiveFails_ = 0;
    biasAx_ = biasAy_ = biasAz_ = 0.0f;
    biasGx_ = biasGy_ = biasGz_ = 0.0f;
    mapSrc_[0] = 0;
    mapSrc_[1] = 1;
    mapSrc_[2] = 2;
    mapSign_[0] = 1;
    mapSign_[1] = 1;
    mapSign_[2] = 1;
    lastRaw_ = ImuRawSample{};
  }

  void applyAxisMap(float &x, float &y, float &z) const {
    const float in[3] = {x, y, z};
    x = static_cast<float>(mapSign_[0]) * in[mapSrc_[0]];
    y = static_cast<float>(mapSign_[1]) * in[mapSrc_[1]];
    z = static_cast<float>(mapSign_[2]) * in[mapSrc_[2]];
  }

  static uint32_t nowMs() {
#ifdef ARDUINO
    return millis();
#else
    return 0;
#endif
  }

#ifdef ARDUINO
  bool probeAddress(uint8_t candidate, uint8_t &whoOut) {
    whoOut = 0;
    Wire.beginTransmission(candidate);
    if (Wire.endTransmission() != 0) {
      return false;
    }
    const uint8_t saved = addr_;
    addr_ = candidate;
    const bool ok = readReg(kRegWhoAmI, whoOut);
    addr_ = saved;
    return ok;
  }

  bool writeReg(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(addr_);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
  }

  bool readReg(uint8_t reg, uint8_t &value) {
    return readRegs(reg, &value, 1);
  }

  bool readRegs(uint8_t reg, uint8_t *buf, uint8_t len) {
    Wire.beginTransmission(addr_);
    Wire.write(reg);
    // Clean STOP avoids ESP-IDF 5.x + MPU-6500 clone repeated-START stale-byte latching.
    if (Wire.endTransmission(true) != 0) {
      return false;
    }
    const uint8_t got = static_cast<uint8_t>(Wire.requestFrom(addr_, len));
    if (got != len) {
      while (Wire.available() > 0) {
        (void)Wire.read();
      }
      return false;
    }
    for (uint8_t i = 0; i < len; ++i) {
      buf[i] = static_cast<uint8_t>(Wire.read());
    }
    return true;
  }

  bool configureChip() {
    // Full hardware reset clears any latched MPU-6500/6050 state across ESP32 warm resets.
    (void)writeReg(kRegPwrMgmt1, 0x80);
    delay(100);
    (void)writeReg(kRegSignalPathReset, 0x07);
    delay(20);
    if (!writeReg(kRegPwrMgmt1, 0x01)) return false;     // wake, PLL X-gyro
    delay(30);
    if (!writeReg(kRegPwrMgmt2, 0x00)) return false;     // enable all 6 accel+gyro axes
    if (!writeReg(kRegSmplrtDiv, 9)) return false;       // 100 Hz (DLPF output)
    if (!writeReg(kRegConfig, 0x03)) return false;       // 44 Hz DLPF
    if (!writeReg(kRegGyroConfig, 0x10)) return false;   // ±1000 dps
    if (!writeReg(kRegAccelConfig, 0x10)) return false;  // ±8 g
    delay(15);
    uint8_t verifyAccel = 0;
    if (!readReg(kRegAccelConfig, verifyAccel) || (verifyAccel & 0x18) != 0x10) {
      return false;
    }
    return true;
  }

  void softRecover() {
    consecutiveFails_ = 0;

    // Clock a slave that is holding SDA low off the bus: 9 SCL pulses, then STOP.
    Wire.end();
    pinMode(sda_, INPUT_PULLUP);
    pinMode(scl_, OUTPUT);
    for (uint8_t i = 0; i < 9; ++i) {
      digitalWrite(scl_, HIGH);
      delayMicroseconds(5);
      digitalWrite(scl_, LOW);
      delayMicroseconds(5);
    }

    pinMode(sda_, OUTPUT);
    digitalWrite(sda_, LOW);
    delayMicroseconds(5);
    digitalWrite(scl_, HIGH);
    delayMicroseconds(5);
    digitalWrite(sda_, HIGH);
    delayMicroseconds(5);

    Wire.begin(sda_, scl_, i2cHz_);
    Wire.setTimeOut(15);
    delay(5);
    if (addr_ != 0 && configureChip()) {
      online_ = true;
    } else {
      online_ = false;
    }
  }
#endif

  int sda_;
  int scl_;
  uint32_t i2cHz_;
  uint8_t addr_;
  uint8_t whoAmI_;
  bool online_;
  uint32_t errorCount_;
  uint8_t consecutiveFails_;
  float biasAx_;
  float biasAy_;
  float biasAz_;
  float biasGx_;
  float biasGy_;
  float biasGz_;
  uint8_t mapSrc_[3];
  int8_t mapSign_[3];
  ImuRawSample lastRaw_;
};

}  // namespace totoro
