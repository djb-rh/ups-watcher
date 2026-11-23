// Firmware side of the bench tester: feeds bench::Sequencer from the USB
// HID state and the Shelly plugs, logs samples to LittleFS, keeps the result
// history and recovers wall power if the Watcher reboots mid-test.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "bench.h"

void bench_begin();
void bench_task();
void bench_apply_hosts();            // after settings.bench_in/out changed
bool bench_active();
const char* bench_status_phase();
bool bench_start(const bench::Config& cfg, String& why);
void bench_abort(const char* why);
void bench_reset();                  // forget the finished run (after clearing results)
bool bench_set_plug(int idx, bool on, String& why);
// serial "" = the connected UPS that reports none
bool bench_set_name(const String& serial, const String& name, String& why);
String bench_run_label();            // for the CSV file name
bench::Config bench_saved_config();
void bench_default_config();         // forget the saved test settings
static constexpr uint32_t BENCH_MANUAL_CUT_S = 600;  // a manual cut restores itself after this
void bench_status_json(JsonObject o);

// Files on LittleFS (read by the web UI)
extern const char* const BENCH_SAMPLES;   // bench::Sample records, one per sample_s
extern const char* const BENCH_RESULTS;   // one result JSON object per line, newest last
extern const char* const BENCH_META;      // JSON: the running/last test's config and start time
