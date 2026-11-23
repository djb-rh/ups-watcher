// Bench sequencer against a simulated UPS + two plugs: pio test -e native
#include <unity.h>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include "bench.h"

using namespace bench;

void setUp() {}
void tearDown() {}

// A crude UPS on a bench: the input plug feeds it, the output plug sits
// between it and a 60 W load and dies with the UPS output.
struct World : IO {
  // knobs
  bool transfers = true;          // goes on battery when wall power goes
  bool output_returns = true;     // output comes back after a dead-flat shutdown
  bool drops_at_once = false;     // battery can't take the load at all
  float drain_per_s = 0.1f;       // % per second on battery
  int usb_delay_s = 4, out_delay_s = 3, plug_boot_s = 8;
  float load_w = 60;
  std::string serial = "4B1950P14868", name;
  bool ident_ready = true;
  float est_mult = 1;             // the UPS's runtime estimate / the truth

  // state
  uint32_t t = 0;                 // seconds
  bool in_on = true, out_relay = true;
  float charge = 100;
  bool dead = false, output_alive = true;
  int power_back_at = -1;
  int out_alive_since = -100;
  uint32_t last_failsafe = 0;

  std::vector<std::string> events;
  std::vector<Sample> samples;
  bool done = false;
  Result res;
  int set_in_on = 0, set_in_off = 0;
  // realistic plug: commands land late and the flip-back timer really fires
  int cmd_lag_s = 0;
  bool cmd_pending = false, cmd_on = true;
  uint32_t cmd_at = 0, cmd_failsafe = 0, flip_at = 0;
  int cuts = 0;                   // times wall power actually went off
  void apply(bool on, uint32_t failsafe_s) {
    if (in_on && !on) cuts++;
    in_on = on;
    flip_at = failsafe_s ? t + failsafe_s : 0;
  }

  void set_plug(PlugId id, bool on, uint32_t failsafe_s) override {
    if (id == PLUG_IN) { on ? set_in_on++ : set_in_off++; if (!on) last_failsafe = failsafe_s;
      if (cmd_lag_s) { cmd_pending = true; cmd_on = on; cmd_failsafe = failsafe_s; cmd_at = t + cmd_lag_s; }
      else apply(on, failsafe_s); }
    else out_relay = on;
  }
  void sample(const Sample& s) override { samples.push_back(s); }
  void event(const char* m) override { events.push_back(m); }
  int n_finished = 0;
  void finished(const Result& r) override { done = true; res = r; n_finished++; }

  void step() {
    t++;
    if (cmd_pending && t >= cmd_at) { cmd_pending = false; apply(cmd_on, cmd_failsafe); }
    if (flip_at && t >= flip_at) { bool to = !in_on; flip_at = 0; if (!to) cuts++; in_on = to; }
    if (in_on) {
      if (dead) {
        if (power_back_at < 0) power_back_at = t;
        if (output_returns && (int)t - power_back_at >= out_delay_s && !output_alive) { output_alive = true; out_alive_since = t; }
        if ((int)t - power_back_at >= usb_delay_s) dead = false;  // logic board back
      }
      if (!dead && charge < 100) charge += 0.05f;
    } else {
      power_back_at = -1;
      if (!transfers) return;
      if (drops_at_once && !dead) { dead = true; output_alive = false; charge = 0; }
      if (!dead) {
        charge -= drain_per_s;
        if (charge <= 0) { charge = 0; dead = true; output_alive = false; }
      }
    }
  }

  Input snap() const {
    Input in;
    in.now_ms = t * 1000;
    in.epoch = 1700000000 + t;
    in.ups_connected = !dead;
    in.ups_data_ok = !dead;
    in.ident_ready = !dead && ident_ready;
    in.model = "Back-UPS RS 700G";
    in.serial = serial.c_str();
    in.name = name.c_str();
    bool online = in_on || !transfers;
    in.online = !dead && online;
    in.on_battery = !dead && !online;
    in.low_batt = in.on_battery && charge < 10;
    in.charge = dead ? -1 : charge;
    in.batt_v = dead ? -1 : 11.0f + 0.025f * charge + (online ? 0.6f : 0);
    in.runtime_s = dead ? -1 : charge / drain_per_s * est_mult;
    in.load_pct = load_w / 4.2f;
    in.in.configured = true; in.in.reachable = true; in.in.on = in_on;
    in.in.watts = in_on ? (dead ? 0 : load_w + 8) : 0;
    in.in.volts = 121;
    in.out.configured = true;
    in.out.reachable = output_alive && (int)t - out_alive_since >= plug_boot_s;
    in.out.on = out_relay;
    in.out.watts = in.out.reachable && out_relay ? load_w : 0;
    in.out.volts = in.out.reachable ? 120 : NAN;
    return in;
  }

  // Runs until finished or the time limit; returns the final phase.
  Phase run(Sequencer& sq, uint32_t limit_s) {
    for (uint32_t i = 0; i < limit_s && sq.active(); ++i) { step(); sq.tick(snap(), *this); }
    return sq.phase();
  }
};

static Config quick_cfg(Mode m) {
  Config c;
  c.mode = m;
  c.duration_s = 300;
  c.rest_s = 60;
  c.return_timeout_s = 120;
  c.recharge_log_s = 30;
  c.settle_s = 10;
  return c;
}

static bool has_event(const World& w, const char* needle) {
  for (auto& e : w.events) if (e.find(needle) != std::string::npos) return true;
  return false;
}

void test_to_death_pass() {
  World w;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TO_DEATH), w.snap(), w, why, sizeof why), why);
  sq.tick(w.snap(), w);
  TEST_ASSERT_EQUAL(Phase::DONE, w.run(sq, 3000));
  TEST_ASSERT_EQUAL(Verdict::PASS, w.res.verdict);
  TEST_ASSERT_TRUE(w.res.died);
  TEST_ASSERT_INT_WITHIN(15, 1000, w.res.ob_s);                     // 100 % at 0.1 %/s
  TEST_ASSERT_TRUE(w.res.lb_s > 850 && w.res.lb_s < 920);
  TEST_ASSERT_FLOAT_WITHIN(1.5f, 60.0f * 1000 / 3600, w.res.energy_wh);  // ~16.7 Wh
  TEST_ASSERT_FLOAT_WITHIN(2.0f, 60.0f, w.res.base_out_w);
  TEST_ASSERT_TRUE(w.res.usb_back_s >= 3 && w.res.usb_back_s <= 6);
  TEST_ASSERT_TRUE(w.res.out_back_s >= 10 && w.res.out_back_s <= 14);  // output delay + plug boot
  TEST_ASSERT_TRUE(w.res.sag_v > 0);
  TEST_ASSERT_TRUE(w.in_on);
  TEST_ASSERT_TRUE(w.last_failsafe >= quick_cfg(Mode::TO_DEATH).max_ob_s);
  TEST_ASSERT_TRUE(has_event(w, "LOW BATTERY"));
  TEST_ASSERT_NOT_NULL(strstr(w.res.reason, "came back"));
  TEST_ASSERT_TRUE(w.samples.size() > 200);
  TEST_ASSERT_EQUAL(1, w.n_finished);       // reported once, at the verdict
  TEST_ASSERT_FLOAT_WITHIN(2.0f, 60.0f, w.res.avg_w);
}

void test_to_death_output_stays_off() {
  World w;
  w.output_returns = false;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TO_DEATH), w.snap(), w, why, sizeof why), why);
  w.run(sq, 4000);
  TEST_ASSERT_EQUAL(Verdict::FAIL, w.res.verdict);
  TEST_ASSERT_NOT_NULL(strstr(w.res.reason, "output stayed off"));
  TEST_ASSERT_TRUE(w.res.usb_back_s >= 0);
  TEST_ASSERT_EQUAL(-1, w.res.out_back_s);
  TEST_ASSERT_TRUE(w.in_on);
}

void test_timed_pass() {
  World w;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why), why);
  w.run(sq, 1000);
  TEST_ASSERT_EQUAL(Verdict::PASS, w.res.verdict);
  TEST_ASSERT_FALSE(w.res.died);
  TEST_ASSERT_INT_WITHIN(2, 300, w.res.ob_s);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 5.0f, w.res.energy_wh);  // 60 W x 5 min
  TEST_ASSERT_FLOAT_WITHIN(1.5f, 70.0f, w.res.end_charge);
  TEST_ASSERT_TRUE(w.res.est_runtime_s > 0);
  TEST_ASSERT_EQUAL(Health::OK, w.res.health);   // the estimate was honest
  TEST_ASSERT_TRUE(w.in_on);
  TEST_ASSERT_TRUE(w.last_failsafe >= 300 && w.last_failsafe < 600);
}

void test_timed_dies_early() {
  World w;
  w.drain_per_s = 1.0f;  // flat in 100 s
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why), why);
  w.run(sq, 1000);
  TEST_ASSERT_EQUAL(Verdict::FAIL, w.res.verdict);
  TEST_ASSERT_NOT_NULL(strstr(w.res.reason, "died after"));
  TEST_ASSERT_INT_WITHIN(5, 100, w.res.ob_s);
}

void test_no_transfer() {
  World w;
  w.transfers = false;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why), why);
  w.run(sq, 200);
  TEST_ASSERT_EQUAL(Verdict::FAIL, w.res.verdict);
  TEST_ASSERT_NOT_NULL(strstr(w.res.reason, "did not switch to battery"));
  TEST_ASSERT_TRUE(w.in_on);
}

void test_drops_at_once() {
  World w;
  w.drops_at_once = true;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TO_DEATH), w.snap(), w, why, sizeof why), why);
  w.run(sq, 1000);
  TEST_ASSERT_EQUAL(Verdict::FAIL, w.res.verdict);
  TEST_ASSERT_NOT_NULL(strstr(w.res.reason, "dropped the load"));
  TEST_ASSERT_TRUE(w.in_on);
}

void test_refusals_and_abort() {
  World w;
  w.charge = 50;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_FALSE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why));
  TEST_ASSERT_NOT_NULL(strstr(why, "below the 90%"));
  w.charge = 100;
  Input no_plug = w.snap();
  no_plug.in.configured = false;
  TEST_ASSERT_FALSE(sq.start(quick_cfg(Mode::TIMED), no_plug, w, why, sizeof why));

  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why), why);
  w.run(sq, 60);
  TEST_ASSERT_EQUAL(Phase::ON_BATT, sq.phase());
  TEST_ASSERT_FALSE(w.in_on);
  sq.abort("test");
  w.run(sq, 2);
  TEST_ASSERT_EQUAL(Phase::DONE, sq.phase());
  TEST_ASSERT_EQUAL(Verdict::ABORTED, w.res.verdict);
  TEST_ASSERT_TRUE(w.in_on);
  TEST_ASSERT_FALSE(sq.active());
}

// Abort while the "off" is still on its way to the plug: power must end up on.
void test_abort_before_cut_lands() {
  World w;
  w.cmd_lag_s = 4;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TO_DEATH), w.snap(), w, why, sizeof why), why);
  while (sq.phase() != Phase::CUT) { w.step(); sq.tick(w.snap(), w); }
  TEST_ASSERT_TRUE(w.in_on);      // still on: the command has not landed
  sq.abort("test");
  for (int i = 0; i < 30; ++i) { w.step(); sq.tick(w.snap(), w); }
  TEST_ASSERT_EQUAL(Verdict::ABORTED, w.res.verdict);
  TEST_ASSERT_TRUE(w.in_on);
}

// A plug that only obeys after the test gave up must not be left off.
void test_late_cut_after_error() {
  World w;
  w.cmd_lag_s = 40;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why), why);
  for (int i = 0; i < 200; ++i) { w.step(); sq.tick(w.snap(), w); }
  TEST_ASSERT_TRUE(w.done);
  TEST_ASSERT_TRUE(w.in_on);
}

// Timed run that dies near the end: the flip-back timer must outlast the rest
// period, or power returns early and gets cut a second time.
void test_failsafe_outlasts_rest() {
  World w;
  w.drain_per_s = 100.0f / 290;   // dies just before the 300 s are up
  Config c = quick_cfg(Mode::TIMED);
  c.rest_s = 600;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(c, w.snap(), w, why, sizeof why), why);
  w.run(sq, 3000);
  TEST_ASSERT_TRUE(w.done);
  TEST_ASSERT_EQUAL(1, w.cuts);
}

// Someone presses the plug's button while the UPS is dead: leave it on.
void test_manual_restore_respected() {
  World w;
  Config c = quick_cfg(Mode::TO_DEATH);
  c.rest_s = 300;
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(c, w.snap(), w, why, sizeof why), why);
  while (sq.phase() != Phase::RESTING) { w.step(); sq.tick(w.snap(), w); }
  for (int i = 0; i < 20; ++i) { w.step(); sq.tick(w.snap(), w); }
  w.in_on = true;
  for (int i = 0; i < 60; ++i) { w.step(); sq.tick(w.snap(), w); }
  TEST_ASSERT_EQUAL(1, w.cuts);
  TEST_ASSERT_TRUE(w.in_on);
}

void test_identity() {
  char s[32];
  clean_serial("4B1950P14868  ", s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("4B1950P14868", s);
  for (const char* bad : {"", "   ", "000000000000", "XXXX", "AB", (const char*)nullptr}) {
    clean_serial(bad, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("", s);
  }
  char why[96];
  // Tagged with what was connected at the start.
  World w;
  w.name = "Garage rack";
  Sequencer sq;
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why), why);
  w.run(sq, 1000);
  char j[RESULT_JSON_LEN];
  result_json(w.res, j, sizeof j);
  TEST_ASSERT_NOT_NULL(strstr(j, "\"ups_serial\":\"4B1950P14868\""));
  TEST_ASSERT_NOT_NULL(strstr(j, "\"ups_name\":\"Garage rack\""));
  // No serial: needs a name. Not read yet: wait.
  World n;
  n.serial = "";
  Sequencer sn;
  TEST_ASSERT_FALSE(sn.start(quick_cfg(Mode::TIMED), n.snap(), n, why, sizeof why));
  TEST_ASSERT_NOT_NULL(strstr(why, "give it a name"));
  n.name = "Unit 7";
  TEST_ASSERT_TRUE_MESSAGE(sn.start(quick_cfg(Mode::TIMED), n.snap(), n, why, sizeof why), why);
  World r;
  r.ident_ready = false;
  Sequencer sr;
  TEST_ASSERT_FALSE(sr.start(quick_cfg(Mode::TIMED), r.snap(), r, why, sizeof why));
}

void test_swapped_ups() {
  World w;
  Config c = quick_cfg(Mode::TO_DEATH);
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(c, w.snap(), w, why, sizeof why), why);
  while (sq.phase() != Phase::RESTING) { w.step(); sq.tick(w.snap(), w); }
  w.serial = "3B0000X11111";   // comes back as another unit
  w.run(sq, 1000);
  TEST_ASSERT_EQUAL(Verdict::ERROR, w.res.verdict);
  TEST_ASSERT_NOT_NULL(strstr(w.res.reason, "different UPS"));
  TEST_ASSERT_EQUAL_STRING("4B1950P14868", w.res.ups_serial);
  TEST_ASSERT_TRUE(w.in_on);
}

static Result run_of(float c0, float c1, float est, uint32_t ob, float w, float pct) {
  Result r;
  r.base_charge = c0; r.end_charge = c1; r.base_runtime_s = est; r.est_runtime_s = est;
  r.ob_s = ob; r.base_out_w = w; r.base_load_pct = pct;
  return r;
}
static Health judged(Result r, float factor = 3) {
  Config c;
  c.health_factor = factor;
  judge_health(c, r);
  return r.health;
}

void test_health_rules() {
  // The first real run: Back-UPS RS 700G, 2019 battery, 1 min, no load.
  TEST_ASSERT_EQUAL(Health::WEAK, judged(run_of(98, 69, 46452, 60, 0, 0)));
  // Healthy battery, no load, an hour: the inverter makes it fall ~3x faster
  // than a 13 h estimate. Not weak, and nothing to boast about.
  TEST_ASSERT_EQUAL(Health::UNCLEAR, judged(run_of(100, 75, 46452, 3600, 0, 0)));
  // Same minute with a battery that barely moved.
  TEST_ASSERT_EQUAL(Health::UNCLEAR, judged(run_of(100, 97, 46452, 60, 0, 0)));
  // 100 W, 10 of an estimated 40 min.
  TEST_ASSERT_EQUAL(Health::OK, judged(run_of(100, 74, 2400, 600, 100, 24)));
  TEST_ASSERT_EQUAL(Health::OK, judged(run_of(100, 40, 2400, 600, 100, 24)));   // 2.4x: tolerated
  TEST_ASSERT_EQUAL(Health::WEAK, judged(run_of(100, 24, 2400, 600, 100, 24))); // 3x
  // The limits: stricter, off, no estimate, no charge.
  TEST_ASSERT_EQUAL(Health::WEAK, judged(run_of(100, 40, 2400, 600, 100, 24), 2));
  TEST_ASSERT_EQUAL(Health::NOT_JUDGED, judged(run_of(100, 24, 2400, 600, 100, 24), 0));
  TEST_ASSERT_EQUAL(Health::NOT_JUDGED, judged(run_of(100, 24, -1, 600, 100, 24)));
  TEST_ASSERT_EQUAL(Health::NOT_JUDGED, judged(run_of(100, -1, 2400, 600, 100, 24)));
  // Load on an outlet the plug doesn't measure: not a no-load run.
  TEST_ASSERT_EQUAL(Health::WEAK, judged(run_of(100, 50, 6000, 600, 0, 24)));
  // The estimate collapsing just after the transfer favours the battery.
  Result r = run_of(100, 74, 46452, 600, 100, 24);
  r.est_runtime_s = 2400;
  TEST_ASSERT_EQUAL(Health::OK, judged(r));
  r.est_runtime_s = -1;
  TEST_ASSERT_EQUAL(Health::WEAK, judged(r));
}

void test_weak_battery_fails_timed_run() {
  World w;
  w.est_mult = 10;   // the UPS promises ten times what the battery has
  Sequencer sq;
  char why[96];
  TEST_ASSERT_TRUE_MESSAGE(sq.start(quick_cfg(Mode::TIMED), w.snap(), w, why, sizeof why), why);
  w.run(sq, 1000);
  TEST_ASSERT_EQUAL(Verdict::FAIL, w.res.verdict);
  TEST_ASSERT_EQUAL(Health::WEAK, w.res.health);
  TEST_ASSERT_FALSE(w.res.died);
  TEST_ASSERT_TRUE(w.in_on);
  TEST_ASSERT_NOT_NULL(strstr(w.res.reason, "BATTERY WEAK: lost 30 points"));
  TEST_ASSERT_TRUE(has_event(w, "Bench verdict FAIL: BATTERY WEAK"));
  // Off: same battery, only "lasted and came back" is judged.
  World w2;
  w2.est_mult = 10;
  Config c = quick_cfg(Mode::TIMED);
  c.health_factor = 0;
  Sequencer sq2;
  TEST_ASSERT_TRUE_MESSAGE(sq2.start(c, w2.snap(), w2, why, sizeof why), why);
  w2.run(sq2, 1000);
  TEST_ASSERT_EQUAL(Verdict::PASS, w2.res.verdict);
}

// Worst-case text must still be complete JSON.
void test_json_fits() {
  Result r;
  memset(r.reason, '"', sizeof r.reason - 1);
  memset(r.summary, '"', sizeof r.summary - 1);
  memset(r.ups_model, '"', sizeof r.ups_model - 1);
  memset(r.ups_serial, '"', sizeof r.ups_serial - 1);
  memset(r.ups_name, '"', sizeof r.ups_name - 1);
  memset(r.death_by, '"', sizeof r.death_by - 1);
  r.base_charge = r.base_batt_v = r.base_runtime_s = r.base_out_w = r.base_in_w = 123456.7f;
  r.est_runtime_s = r.sag_v = r.min_batt_v = r.end_charge = r.end_batt_v = r.energy_wh = r.avg_w = 123456.7f;
  r.charge_drop = r.predicted_drop = r.base_load_pct = 123456.7f;
  r.start_epoch = r.duration_s = r.transfer_s = r.ob_s = 4000000000u;
  r.lb_s = r.usb_back_s = r.out_back_s = r.online_back_s = 2000000000;
  r.health = Health::UNCLEAR;
  char j[RESULT_JSON_LEN];
  size_t n = result_json(r, j, sizeof j);
  TEST_ASSERT_TRUE(n < sizeof j - 8);
  TEST_ASSERT_NOT_NULL(strstr(j, "\"online_back_s\":2000000000}"));
}

void test_formatting() {
  Result r;
  r.verdict = Verdict::FAIL;
  snprintf(r.reason, sizeof r.reason, "a \"quoted\" reason");
  r.ob_s = 61; r.energy_wh = 2.5f; r.lb_s = -1;
  char j[RESULT_JSON_LEN];
  result_json(r, j, sizeof j);
  TEST_ASSERT_NOT_NULL(strstr(j, "\"verdict\":\"FAIL\""));
  TEST_ASSERT_NOT_NULL(strstr(j, "a \\\"quoted\\\" reason"));
  TEST_ASSERT_NOT_NULL(strstr(j, "\"lb_s\":null"));
  TEST_ASSERT_NOT_NULL(strstr(j, "\"energy_wh\":2.5"));
  TEST_ASSERT_EQUAL('}', j[strlen(j) - 1]);
  Sample s{};
  s.t_s = 12; s.phase = (uint8_t)Phase::ON_BATT; s.usb = 1; s.st = 2 | 8;
  s.charge = 88; s.batt_v = 12.4f; s.runtime_s = -1; s.load_pct = 14; s.in_w = 0; s.out_w = 60.2f; s.out_v = 119.5f;
  char c[160];
  sample_csv(s, c, sizeof c);
  TEST_ASSERT_EQUAL_STRING("12,on battery,1,0,1,0,1,0,88,12.4,,14,0.0,60.2,119.5", c);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_to_death_pass);
  RUN_TEST(test_to_death_output_stays_off);
  RUN_TEST(test_timed_pass);
  RUN_TEST(test_timed_dies_early);
  RUN_TEST(test_no_transfer);
  RUN_TEST(test_drops_at_once);
  RUN_TEST(test_refusals_and_abort);
  RUN_TEST(test_abort_before_cut_lands);
  RUN_TEST(test_late_cut_after_error);
  RUN_TEST(test_failsafe_outlasts_rest);
  RUN_TEST(test_manual_restore_respected);
  RUN_TEST(test_identity);
  RUN_TEST(test_swapped_ups);
  RUN_TEST(test_health_rules);
  RUN_TEST(test_weak_battery_fails_timed_run);
  RUN_TEST(test_json_fits);
  RUN_TEST(test_formatting);
  return UNITY_END();
}
