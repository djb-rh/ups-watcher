#include "bench_app.h"
#include <LittleFS.h>
#include <Preferences.h>
#include <time.h>
#include <cmath>
#include <vector>
#include "app.h"
#include "display.h"
#include "shelly.h"
#include "ups_hid_map.h"

const char* const BENCH_SAMPLES = "/bench_run.bin";
const char* const BENCH_RESULTS = "/bench_results.jsonl";
const char* const BENCH_META = "/bench_run.json";

static constexpr size_t MAX_SAMPLE_BYTES = 1024 * 1024;  // ~29000 samples, 40 h at 5 s
static constexpr int MAX_RESULTS = 20;
static const char* NS = "upswb";

static bench::Sequencer seq;

static void set_active_flag(bool on) {
  Preferences p;
  if (p.begin(NS, false)) { p.putBool("active", on); p.end(); }
}

// "owed": wall power may be off because of us. Set before a test can cut
// anything, cleared only once the input plug has been seen on afterwards, so
// a restart at any point in between still puts power back.
static bool owed = false;
static void set_owed(bool on) {
  owed = on;
  Preferences p;
  if (p.begin(NS, false)) { p.putBool("owed", on); p.end(); }
}

static void append_result(const char* json) {
  // Keep the newest MAX_RESULTS lines.
  std::vector<String> lines;
  File f = LittleFS.open(BENCH_RESULTS, "r");
  if (f) {
    while (f.available()) {
      String l = f.readStringUntil('\n');
      if (l.length() > 2) lines.push_back(l);
    }
    f.close();
  }
  lines.push_back(json);
  size_t first = lines.size() > (size_t)MAX_RESULTS ? lines.size() - MAX_RESULTS : 0;
  f = LittleFS.open(BENCH_RESULTS, "w");
  if (!f) return;
  for (size_t i = first; i < lines.size(); ++i) { f.print(lines[i]); f.print('\n'); }
  f.close();
}

class AppIO : public bench::IO {
 public:
  bool fresh = false;  // next sample starts a new file
  void set_plug(bench::PlugId id, bool on, uint32_t failsafe_s) override { shelly.command(id, on, failsafe_s); }
  void sample(const bench::Sample& s) override {
    File f = LittleFS.open(BENCH_SAMPLES, fresh ? "w" : "a");
    fresh = false;
    if (!f) return;
    if (f.size() < MAX_SAMPLE_BYTES) f.write((const uint8_t*)&s, sizeof s);
    f.close();
  }
  void event(const char* m) override { events.add("%s", m); }
  void finished(const bench::Result& r) override {
    char j[bench::RESULT_JSON_LEN];
    bench::result_json(r, j, sizeof j);
    append_result(j);
    set_active_flag(false);
    char l1[32];
    snprintf(l1, sizeof l1, "Bench test %s", bench::verdict_name(r.verdict));
    display.notice(l1, r.summary[0] ? r.summary : r.reason);
  }
};
static AppIO io;

static float getf(const char* name) {
  const char* v = upsHid.state().get(name);
  return v && *v ? (float)atof(v) : -1.0f;
}

static bench::Plug plug_snapshot(int i) {
  ShellyStatus s = shelly.status(i);
  bench::Plug p;
  p.configured = s.configured;
  // One missed poll is Wi-Fi noise; the sequencer's own timers handle longer gaps.
  p.reachable = s.configured && s.seen_ms && millis() - s.seen_ms < 5000;
  p.on = s.on;
  p.watts = s.watts;
  p.volts = s.volts;
  p.seen_ms = s.seen_ms;
  return p;
}

static bench::Input snapshot() {
  bench::Input in;
  in.now_ms = millis();
  time_t t = time(nullptr);
  in.epoch = t > 1600000000 ? (uint32_t)t : 0;
  in.ups_connected = upsHid.connected();
  in.ups_data_ok = upsHid.connected() && upsHid.data_ok();
  uint32_t f = upsHid.flags();
  if (in.ups_data_ok) {
    in.online = f & upsmap::S_ONLINE;
    in.on_battery = !in.online;
    in.low_batt = f & (upsmap::S_LOWBATT | upsmap::S_TIMELIMITEXP | upsmap::S_SHUTDOWNIMM);
    in.shutdown_imm = f & upsmap::S_SHUTDOWNIMM;
    in.charge = getf("battery.charge");
    in.batt_v = getf("battery.voltage");
    in.runtime_s = getf("battery.runtime");
    in.load_pct = getf("ups.load");
    in.in_v = getf("input.voltage");
  }
  in.in = plug_snapshot(0);
  in.out = plug_snapshot(1);
  return in;
}

void bench_apply_hosts() {
  shelly.set_host(0, settings.bench_in);
  shelly.set_host(1, settings.bench_out);
}

void bench_begin() {
  shelly.begin();
  bench_apply_hosts();
  Preferences p;
  bool was_active = false;
  if (p.begin(NS, true)) { was_active = p.getBool("active", false); owed = p.getBool("owed", false); p.end(); }
  if ((was_active || owed) && !settings.bench_in.isEmpty()) {
    owed = true;
    shelly.command(0, true, 0);
  }
  if (was_active) {
    // The Watcher restarted in the middle of a test. Put wall power back now
    // (the plug's own failsafe timer would do it eventually) and record it.
    events.add("Bench test interrupted by a Watcher restart; switching wall power back on");
    bench::Result r;
    r.verdict = bench::Verdict::ERROR;
    snprintf(r.reason, sizeof r.reason, "interrupted: the Watcher restarted during the test (%s); switching wall power back on",
             app.boot_kind.c_str());
    snprintf(r.summary, sizeof r.summary, "interrupted by a Watcher restart");
    File f = LittleFS.open(BENCH_META, "r");
    if (f) {
      JsonDocument d;
      if (!deserializeJson(d, f)) {
        r.start_epoch = d["start"] | 0;
        r.mode = (d["mode"] | 0) ? bench::Mode::TO_DEATH : bench::Mode::TIMED;
      }
      f.close();
    }
    char j[bench::RESULT_JSON_LEN];
    bench::result_json(r, j, sizeof j);
    append_result(j);
    set_active_flag(false);
  }
}

void bench_task() {
  seq.tick(snapshot(), io);
  if (owed && !seq.active()) {
    ShellyStatus s = shelly.status(0);
    if (!s.configured || (s.reachable && s.on && !s.cmd_pending && millis() - s.seen_ms < 5000)) set_owed(false);
  }
}

bool bench_active() { return seq.active(); }
const char* bench_status_phase() { return bench::phase_name(seq.phase()); }

bench::Config bench_saved_config() {
  bench::Config c;
  Preferences p;
  if (p.begin(NS, true)) {
    c.mode = p.getUChar("mode", 0) ? bench::Mode::TO_DEATH : bench::Mode::TIMED;
    c.duration_s = p.getUInt("dur", c.duration_s);
    c.rest_s = p.getUInt("rest", c.rest_s);
    c.return_timeout_s = p.getUInt("ret", c.return_timeout_s);
    c.max_ob_s = p.getUInt("max", c.max_ob_s);
    c.recharge_log_s = p.getUInt("rech", c.recharge_log_s);
    c.sample_s = p.getUInt("samp", c.sample_s);
    c.min_start_charge = p.getUChar("minchg", c.min_start_charge);
    c.health_factor = p.getFloat("hfac", c.health_factor);
    p.end();
  }
  return c;
}

static void save_config(const bench::Config& c) {
  Preferences p;
  if (!p.begin(NS, false)) return;
  p.putUChar("mode", (uint8_t)c.mode);
  p.putUInt("dur", c.duration_s);
  p.putUInt("rest", c.rest_s);
  p.putUInt("ret", c.return_timeout_s);
  p.putUInt("max", c.max_ob_s);
  p.putUInt("rech", c.recharge_log_s);
  p.putUInt("samp", c.sample_s);
  p.putUChar("minchg", c.min_start_charge);
  p.putFloat("hfac", c.health_factor);
  p.end();
}

bool bench_start(const bench::Config& cfg, String& why) {
  bench::Input in = snapshot();
  // Validate before touching the files of the previous run.
  if (seq.active()) { why = "a test is already running"; return false; }
  char w[120] = "";
  set_owed(true);  // cleared by bench_task if the start is refused
  io.fresh = true;  // the previous run's samples stay until this one really starts
  if (!seq.start(cfg, in, io, w, sizeof w)) { io.fresh = false; why = w; return false; }
  save_config(cfg);
  set_active_flag(true);
  File f = LittleFS.open(BENCH_META, "w");
  if (f) {
    f.printf("{\"start\":%lu,\"mode\":%d,\"duration_s\":%lu,\"rest_s\":%lu,\"sample_s\":%lu,\"in\":\"%s\",\"out\":\"%s\",\"model\":\"%s\",\"serial\":\"%s\"}",
             (unsigned long)in.epoch, (int)cfg.mode, (unsigned long)cfg.duration_s, (unsigned long)cfg.rest_s,
             (unsigned long)seq.config().sample_s, settings.bench_in.c_str(), settings.bench_out.c_str(),
             upsHid.state().get("ups.model") ? upsHid.state().get("ups.model") : "",
             upsHid.state().get("ups.serial") ? upsHid.state().get("ups.serial") : "");
    f.close();
  }
  display.notice("Bench test running", "progress on the Bench web page", 8000);
  return true;
}

void bench_abort(const char* why) { seq.abort(why); }
void bench_reset() { seq.reset(); }
void bench_default_config() {
  Preferences p;
  if (!p.begin(NS, false)) return;
  for (auto k : {"mode", "dur", "rest", "ret", "max", "rech", "samp", "minchg", "hfac"}) p.remove(k);
  p.end();
}

bool bench_set_plug(int idx, bool on, String& why) {
  if (seq.active()) { why = "a bench test is running"; return false; }
  ShellyStatus s = shelly.status(idx);
  if (!s.configured) { why = "that plug is not configured"; return false; }
  // A cut by hand gets a flip-back timer too.
  shelly.command(idx, on, idx == 0 && !on ? BENCH_MANUAL_CUT_S : 0);
  events.add("Bench: %s plug switched %s from the web UI", idx ? "output" : "input", on ? "on" : "off");
  return true;
}

static void plug_json(JsonObject o, int i) {
  ShellyStatus s = shelly.status(i);
  o["host"] = shelly.host(i);
  o["configured"] = s.configured;
  o["reachable"] = s.configured && s.seen_ms && millis() - s.seen_ms < 5000;
  o["on"] = s.on;
  o["watts"] = s.watts;
  if (std::isfinite(s.volts)) o["volts"] = s.volts;
  else o["volts"] = nullptr;
  o["gen"] = s.gen;
  o["model"] = s.model;
  o["err"] = s.err;
  o["age_s"] = s.seen_ms ? (long)((millis() - s.seen_ms) / 1000) : -1;
  o["pending"] = s.cmd_pending;
}

void bench_status_json(JsonObject o) {
  uint32_t now = millis();
  o["phase"] = bench::phase_name(seq.phase());
  o["phase_id"] = (int)seq.phase();
  o["active"] = seq.active();
  o["elapsed_s"] = seq.elapsed_s(now);
  o["phase_s"] = seq.active() ? seq.phase_elapsed_s(now) : 0;
  o["samples"] = seq.samples();
  File f = LittleFS.open(BENCH_SAMPLES, "r");
  o["stored_samples"] = f ? f.size() / sizeof(bench::Sample) : 0;
  if (f) f.close();
  o["failsafe_s"] = seq.failsafe_s();
  const bench::Config& c = seq.active() || seq.phase() == bench::Phase::DONE ? seq.config() : bench_saved_config();
  JsonObject jc = o["cfg"].to<JsonObject>();
  jc["mode"] = c.mode == bench::Mode::TIMED ? "timed" : "to_death";
  jc["duration_s"] = c.duration_s;
  jc["rest_s"] = c.rest_s;
  jc["return_timeout_s"] = c.return_timeout_s;
  jc["max_ob_s"] = c.max_ob_s;
  jc["recharge_log_s"] = c.recharge_log_s;
  jc["sample_s"] = c.sample_s;
  jc["min_start_charge"] = c.min_start_charge;
  jc["health_factor"] = c.health_factor;
  if (seq.phase() != bench::Phase::IDLE) {
    char j[bench::RESULT_JSON_LEN];
    bench::result_json(seq.result(), j, sizeof j);
    o["result"] = serialized(String(j));
  }
  ups::State& st = upsHid.state();
  JsonObject u = o["ups"].to<JsonObject>();
  u["connected"] = upsHid.connected();
  const char* keys[][2] = {{"status", "ups.status"}, {"charge", "battery.charge"}, {"batt_v", "battery.voltage"},
                           {"runtime_s", "battery.runtime"}, {"load_pct", "ups.load"}, {"input_v", "input.voltage"},
                           {"model", "ups.model"}, {"serial", "ups.serial"}};
  for (auto& k : keys) if (st.get(k[1])) u[k[0]] = st.get(k[1]);
  JsonArray pl = o["plugs"].to<JsonArray>();
  plug_json(pl.add<JsonObject>(), 0);
  plug_json(pl.add<JsonObject>(), 1);
}
