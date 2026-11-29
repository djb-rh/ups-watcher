#include "env_sensor.h"

namespace env {

uint8_t crc8(const uint8_t* data, int len) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}

bool word_ok(const uint8_t* word) { return crc8(word, 2) == word[2]; }

bool decode(Kind kind, const uint8_t raw[6], float& temp_c, float& rh) {
  if (kind == Kind::None || !word_ok(raw) || !word_ok(raw + 3)) return false;
  float t = (float)((raw[0] << 8) | raw[1]) / 65535.0f;
  float h = (float)((raw[3] << 8) | raw[4]) / 65535.0f;
  float tc = -45.0f + 175.0f * t;
  // SHT4x humidity spans -6..119 %RH before clamping (datasheet 4.6)
  float hh = kind == Kind::SHT4x ? -6.0f + 125.0f * h : 100.0f * h;
  if (hh < 0) hh = 0;
  if (hh > 100) hh = 100;
  if (tc < -40.0f || tc > 125.0f) return false;
  temp_c = tc;
  rh = hh;
  return true;
}

const char* kind_name(Kind kind) {
  switch (kind) {
    case Kind::SHT3x: return "SHT3x";
    case Kind::SHT4x: return "SHT4x";
    default: return "";
  }
}

}  // namespace env
