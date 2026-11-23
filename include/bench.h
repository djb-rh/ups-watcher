// Bench test sequencer: drives two smart plugs (one feeding the UPS input, one
// between the UPS output and a test load) to run a UPS on battery for a set
// time or until it dies, then restores wall power and checks the UPS comes
// back. Plain C++17 with no Arduino dependencies so it runs in the native
// tests; the firmware glue (bench_app.cpp) feeds it a snapshot every loop and
// carries out what it asks for through BenchIO.
#pragma once
#include <cstdint>
#include <cstddef>

namespace bench {

enum class Mode : uint8_t { TIMED = 0, TO_DEATH = 1 };

enum class Phase : uint8_t {
  IDLE = 0,
  PREP,       // output plug on, input plug on, wait for a settled baseline
  CUT,        // input plug switched off, waiting for the UPS to go on battery
  ON_BATT,    // running on battery
  RESTING,    // UPS died (to-death mode); wall power stays off for rest_s
  RESTORE,    // input plug back on, waiting for the UPS / its output to return
  RECHARGE,   // verdict known, still logging while the battery recharges
  DONE,
};
const char* phase_name(Phase p);

enum class Verdict : uint8_t { NONE = 0, PASS, FAIL, ABORTED, ERROR };
const char* verdict_name(Verdict v);

// What a timed run says about the battery. UNCLEAR: nothing alarming, but the
// run was too short (or the estimate unusable) to call the battery good.
enum class Health : uint8_t { NOT_JUDGED = 0, UNCLEAR, OK, WEAK };
const char* health_name(Health h);

struct Config {
  Mode mode = Mode::TIMED;
  uint32_t duration_s = 600;         // TIMED: time on battery
  uint32_t rest_s = 300;             // TO_DEATH: wall power stays off this long after the UPS dies
  uint32_t return_timeout_s = 900;   // after restoring power, give up waiting after this long
  uint32_t max_ob_s = 4 * 3600;      // never leave the UPS on battery longer than this
  uint32_t recharge_log_s = 600;     // keep logging this long after the verdict
  uint32_t sample_s = 5;             // log interval
  uint32_t settle_s = 15;            // PREP: baseline averaging time
  int min_start_charge = 90;         // refuse to start below this battery.charge
  float health_factor = 3.0f;        // TIMED: charge falling this many times faster than the UPS predicted = FAIL; 0 = off
  float out_volts_min = 90.0f;       // output plug voltage below this = UPS output dead
  uint32_t out_lost_s = 6;           // output plug gone this long = output dead
  bool have_output_plug = true;
};

// One plug as the glue last saw it. NaN for readings the plug doesn't have.
struct Plug {
  bool configured = false;
  bool reachable = false;
  bool on = false;
  float watts = 0;
  float volts = 0;       // NaN if the plug can't measure voltage
  uint32_t seen_ms = 0;  // when it last answered
};

struct Input {
  uint32_t now_ms = 0;
  uint32_t epoch = 0;      // wall clock, 0 if not set
  bool ups_connected = false;
  bool ups_data_ok = false;
  bool online = false;     // ups.status OL
  bool on_battery = false; // ups.status OB
  bool low_batt = false;   // LB
  bool shutdown_imm = false;
  float charge = -1, batt_v = -1, runtime_s = -1, load_pct = -1, in_v = -1;  // -1 = unknown
  Plug in, out;
  // Which UPS this is. serial is already cleaned; "" = it doesn't report one.
  bool ident_ready = true;
  const char* model = "";
  const char* serial = "";
  const char* name = "";
};

// Copies a serial without padding. Leaves out empty when it can't identify a
// unit: too short, or one character repeated ("000000000000").
void clean_serial(const char* in, char* out, size_t len);

struct Sample {
  uint32_t t_s;        // seconds since the test started
  uint8_t phase;
  uint8_t usb;         // UPS on USB
  uint8_t st;          // bit0 OL, bit1 OB, bit2 LB, bit3 out plug reachable, bit4 in plug on
  uint8_t pad;
  float charge, batt_v, runtime_s, load_pct;
  float in_w, out_w, out_v;
};

struct Result {
  Verdict verdict = Verdict::NONE;
  char reason[220] = "";
  char summary[48] = "";            // short form for the event log
  Mode mode = Mode::TIMED;
  uint32_t start_epoch = 0;
  uint32_t duration_s = 0;          // configured (TIMED)
  // baseline on line power
  float base_charge = -1, base_batt_v = -1, base_out_w = -1, base_in_w = -1, base_runtime_s = -1;
  // on battery
  uint32_t transfer_s = 0;          // cut -> UPS reported OB
  uint32_t ob_s = 0;                // time on battery (until death or restore)
  int32_t lb_s = -1;                // on battery -> LB flag, -1 never
  float est_runtime_s = -1;         // UPS's runtime estimate shortly after the transfer
  float sag_v = -1;                 // battery volts on line minus volts 15 s into the discharge
  float min_batt_v = -1, end_charge = -1, end_batt_v = -1;
  float energy_wh = 0, avg_w = 0;
  float base_load_pct = -1;         // ups.load before the cut
  Health health = Health::NOT_JUDGED;
  char ups_model[40] = "", ups_serial[32] = "", ups_name[40] = "";
  float charge_drop = -1;           // points of battery.charge lost on battery
  float predicted_drop = -1;        // points the UPS's own runtime estimate predicted
  bool died = false;
  char death_by[48] = "";
  // coming back
  int32_t usb_back_s = -1;          // restore -> UPS back on USB
  int32_t out_back_s = -1;          // restore -> output plug powered again
  int32_t online_back_s = -1;       // restore -> ups.status OL
};

enum PlugId : uint8_t { PLUG_IN = 0, PLUG_OUT = 1 };

class IO {
 public:
  virtual ~IO() = default;
  // failsafe_s > 0: the plug must switch itself back after that many seconds
  // (Shelly toggle_after / timer), so a dead Watcher can't strand the UPS.
  virtual void set_plug(PlugId id, bool on, uint32_t failsafe_s) = 0;
  virtual void sample(const Sample& s) = 0;
  virtual void event(const char* msg) = 0;
  virtual void finished(const Result& r) = 0;
};

class Sequencer {
 public:
  // Returns false (with why) if a test can't start now.
  bool start(const Config& cfg, const Input& in, IO& io, char* why, size_t why_len);
  void abort(const char* why);  // takes effect on the next tick
  void reset() { if (!active()) { phase_ = Phase::IDLE; res_ = Result(); } }
  void tick(const Input& in, IO& io);

  Phase phase() const { return phase_; }
  bool active() const { return phase_ != Phase::IDLE && phase_ != Phase::DONE; }
  const Config& config() const { return cfg_; }
  const Result& result() const { return res_; }
  uint32_t elapsed_s(uint32_t now_ms) const { return active() || phase_ == Phase::DONE ? (now_ms - t0_ms_) / 1000 : 0; }
  uint32_t phase_elapsed_s(uint32_t now_ms) const { return (now_ms - phase_ms_) / 1000; }
  uint32_t samples() const { return n_samples_; }
  // Seconds the input plug must hold off before switching itself back on.
  uint32_t failsafe_s() const;

 private:
  void enter(Phase p, uint32_t now_ms);
  void finish(Verdict v, const char* reason, IO& io, const Input& in, const char* summary = nullptr);
  void log(const Input& in, IO& io);
  void evf(IO& io, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
  bool out_powered(const Input& in) const;
  void set_avg();

  Config cfg_;
  Result res_;
  Phase phase_ = Phase::IDLE;
  uint32_t t0_ms_ = 0, phase_ms_ = 0, last_sample_ms_ = 0, last_cmd_ms_ = 0;
  uint32_t ob_ms_ = 0, restore_ms_ = 0, death_ms_ = 0, usb_lost_ms_ = 0, out_lost_ms_ = 0;
  uint32_t n_samples_ = 0;
  // PREP baseline averaging
  double acc_out_w_ = 0, acc_in_w_ = 0;
  int acc_n_ = 0;
  // energy integration
  uint32_t last_e_ms_ = 0;
  float last_e_w_ = -1;
  bool sag_done_ = false, verdict_known_ = false;
  bool abort_now_ = false;
  bool reported_ = false;    // finished() already called
  uint32_t in_on_ms_ = 0;    // RESTING: when the input plug was first seen on
  char abort_why_[64] = "";
};

// Judges a timed run that lasted: compares the charge lost with what the UPS's
// own runtime estimate predicted. Fills charge_drop / predicted_drop / health.
void judge_health(const Config& cfg, Result& r);

// Buffer size result_json needs.
static constexpr size_t RESULT_JSON_LEN = 2048;
// Formats a result as one line of JSON (for the results file and the API).
size_t result_json(const Result& r, char* out, size_t len);
// CSV header and one row.
const char* sample_csv_header();
size_t sample_csv(const Sample& s, char* out, size_t len);

}  // namespace bench
