// Room temperature/humidity from a Sensirion SHT3x (M5Stack ENV III) or SHT4x
// (ENV IV) on the Grove port. Pure decoding here, covered by test_native; the
// bus side is src/app/env_unit.cpp.
#pragma once
#include <stdint.h>

namespace env {

enum class Kind : uint8_t { None, SHT3x, SHT4x };

constexpr uint8_t SHT_ADDR = 0x44;

// Sensirion CRC-8: polynomial 0x31, init 0xFF, over each 2-byte word.
uint8_t crc8(const uint8_t* data, int len);
// word[0..1] data, word[2] its CRC
bool word_ok(const uint8_t* word);

// raw = one measurement: T msb, T lsb, CRC, RH msb, RH lsb, CRC.
// False on a CRC error or an impossible value (a half-plugged cable reads
// 0xFF..., which fails the CRC).
bool decode(Kind kind, const uint8_t raw[6], float& temp_c, float& rh);

const char* kind_name(Kind kind);  // "SHT3x" / "SHT4x" / ""

}  // namespace env
