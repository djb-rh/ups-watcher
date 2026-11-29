#include "env_unit.h"
#include <M5Unified.h>
#include <math.h>
#include "app.h"
#include "env_sensor.h"

// Probed every PROBE_MS while absent, so a sensor plugged in later turns up
// within a few seconds. Plugging into a live Grove port is fine for I2C; the
// first transfers may fail while the contacts settle, and the IP5306 reader
// ignores single bad samples for the same reason.
static constexpr uint32_t PROBE_MS = 5000, READ_MS = 5000, RETRY_MS = 1000, MEAS_WAIT_MS = 20;
static constexpr uint32_t BUS_HZ = 100000;  // Grove cables are long for 400 kHz
static constexpr int MAX_FAILS = 3;

static env::Kind kind = env::Kind::None;
static char model[32] = "";
static enum { ABSENT, IDLE, WAITING } phase = ABSENT;
static uint32_t t_next = 0, t_cmd = 0;
static int fails = 0;
static float temp_c = NAN, rh = NAN;

static bool sht_write(const uint8_t* d, size_t n) {
  auto& bus = M5.In_I2C;
  if (!bus.start(env::SHT_ADDR, false, BUS_HZ)) return false;
  bool ok = bus.write(d, n);
  return bus.stop() && ok;
}

static bool sht_read(uint8_t* d, size_t n) {
  auto& bus = M5.In_I2C;
  if (!bus.start(env::SHT_ADDR, true, BUS_HZ)) return false;
  bool ok = bus.read(d, n, true);
  return bus.stop() && ok;
}

static env::Kind identify() {
  uint8_t b[6];
  // SHT3x: read status register (0xF32D) = one word + CRC
  const uint8_t status[2] = {0xF3, 0x2D};
  if (sht_write(status, 2)) {
    delay(1);
    if (sht_read(b, 3) && env::word_ok(b)) return env::Kind::SHT3x;
  }
  // SHT4x: read serial number (0x89) = two words + CRCs (0xF3 is not one of
  // its commands, so the probe above leaves it alone)
  const uint8_t serial = 0x89;
  if (sht_write(&serial, 1)) {
    delay(2);
    if (sht_read(b, 6) && env::word_ok(b) && env::word_ok(b + 3)) return env::Kind::SHT4x;
  }
  return env::Kind::None;
}

static void forget(uint32_t now, const char* why) {
  events.add("Room sensor %s %s", model, why);
  kind = env::Kind::None; model[0] = 0; phase = ABSENT; t_next = now + PROBE_MS;
  temp_c = rh = NAN; fails = 0;
}

static void failed(uint32_t now) {
  if (++fails >= MAX_FAILS) { forget(now, "stopped answering (unplugged?)"); return; }
  phase = IDLE; t_next = now + RETRY_MS;
}

void env_task() {
  uint32_t now = millis();
  switch (phase) {
    case ABSENT: {
      if ((int32_t)(now - t_next) < 0) return;
      t_next = now + PROBE_MS;
      kind = identify();
      if (kind == env::Kind::None) return;
      // The pressure chip next to it tells the M5 units apart (label only)
      if (kind == env::Kind::SHT3x) snprintf(model, sizeof model, M5.In_I2C.scanID(0x70, BUS_HZ) ? "ENV III (SHT30)" : "SHT3x");
      else snprintf(model, sizeof model, M5.In_I2C.scanID(0x76, BUS_HZ) ? "ENV IV (SHT40)" : "SHT4x");
      events.add("Room sensor found on Port A: %s", model);
      phase = IDLE; t_next = now; fails = 0;
      return;
    }
    case IDLE: {
      if ((int32_t)(now - t_next) < 0) return;
      // single shot: SHT3x high repeatability without clock stretching
      // (0x2400, 15 ms), SHT4x high precision (0xFD, 8.3 ms)
      static const uint8_t m3[2] = {0x24, 0x00}, m4[1] = {0xFD};
      bool ok = kind == env::Kind::SHT3x ? sht_write(m3, 2) : sht_write(m4, 1);
      if (!ok) { failed(now); return; }
      t_cmd = now; phase = WAITING;
      return;
    }
    case WAITING: {
      if (now - t_cmd < MEAS_WAIT_MS) return;
      uint8_t raw[6];
      float t, h;
      if (!sht_read(raw, 6) || !env::decode(kind, raw, t, h)) { failed(now); return; }
      temp_c = t; rh = h; fails = 0;
      phase = IDLE; t_next = now + READ_MS;
      return;
    }
  }
}

bool env_present() { return kind != env::Kind::None && !isnan(temp_c); }
float env_temp_c() { return temp_c; }
float env_rh() { return rh; }
const char* env_model() { return model; }

String env_summary() {
  if (!env_present()) return "";
  char b[48];
  snprintf(b, sizeof b, "%.1f F / %.1f C  %.0f%% RH", temp_c * 9.0f / 5.0f + 32.0f, temp_c, rh);
  return b;
}
