#include "bench.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace bench {

const char* phase_name(Phase p) {
  switch (p) {
    case Phase::IDLE: return "idle";
    case Phase::PREP: return "preparing";
    case Phase::CUT: return "cutting power";
    case Phase::ON_BATT: return "on battery";
    case Phase::RESTING: return "dead, waiting";
    case Phase::RESTORE: return "power restored";
    case Phase::RECHARGE: return "recharging";
    case Phase::DONE: return "done";
  }
  return "?";
}

const char* verdict_name(Verdict v) {
  switch (v) {
    case Verdict::NONE: return "";
    case Verdict::PASS: return "PASS";
    case Verdict::FAIL: return "FAIL";
    case Verdict::ABORTED: return "ABORTED";
    case Verdict::ERROR: return "ERROR";
  }
  return "?";
}

const char* health_name(Health h) {
  switch (h) {
    case Health::NOT_JUDGED: return "";
    case Health::UNCLEAR: return "unclear";
    case Health::OK: return "ok";
    case Health::WEAK: return "weak";
  }
  return "?";
}

static constexpr uint32_t PREP_TIMEOUT_S = 60;
static constexpr uint32_t CUT_TIMEOUT_S = 30;
static constexpr uint32_t RESEND_MS = 5000;
static constexpr uint32_t TIMED_RETURN_S = 120;  // timed run, UPS alive: OL must come back within this
static constexpr uint32_t SAG_AT_S = 15, EST_AT_S = 20;

static bool known(float v) { return std::isfinite(v) && v >= 0; }

void clean_serial(const char* in, char* out, size_t len) {
  size_t o = 0;
  for (const char* p = in ? in : ""; *p && o + 1 < len; ++p)
    if ((unsigned char)*p > 0x20 && (unsigned char)*p < 0x7f && *p != '"' && *p != '\\') out[o++] = *p;
  out[o] = 0;
  bool same = true;
  for (size_t i = 1; i < o; ++i) if (out[i] != out[0]) same = false;
  if (o < 4 || same) out[0] = 0;
}

// Below this many points of charge lost, gauge steps and the surface charge
// coming off a float-charged battery look like a fast drop.
static constexpr float HEALTH_MIN_DROP = 10.0f;
// The run says something good only if the UPS expected to use this much.
static constexpr float HEALTH_MIN_PREDICTED = 10.0f;
// With next to no load the UPS's estimate ignores the inverter's own draw (13 h
// on a Back-UPS RS 700G), so a healthy battery drops several times faster too.
static constexpr float HEALTH_LOW_LOAD_FACTOR = 10.0f;
static constexpr float LOW_LOAD_W = 20.0f, LOW_LOAD_PCT = 5.0f;

void judge_health(const Config& cfg, Result& r) {
  r.health = Health::NOT_JUDGED;
  r.charge_drop = r.predicted_drop = -1;
  if (!known(r.base_charge) || !known(r.end_charge)) return;
  r.charge_drop = r.base_charge > r.end_charge ? r.base_charge - r.end_charge : 0;
  // The lower of the two estimates gives the battery the benefit of the doubt.
  float est = r.base_runtime_s;
  if (known(r.est_runtime_s) && r.est_runtime_s > 0 && (est <= 0 || r.est_runtime_s < est)) est = r.est_runtime_s;
  if (!(known(est) && est > 0)) return;
  r.predicted_drop = r.base_charge * r.ob_s / est;
  if (r.predicted_drop > r.base_charge) r.predicted_drop = r.base_charge;
  if (!(cfg.health_factor > 0)) return;
  bool low_load = known(r.base_out_w) ? r.base_out_w < LOW_LOAD_W : known(r.base_load_pct) && r.base_load_pct < LOW_LOAD_PCT;
  // A load on an outlet the plug doesn't measure still counts as load.
  if (low_load && known(r.base_load_pct) && r.base_load_pct >= LOW_LOAD_PCT) low_load = false;
  float factor = cfg.health_factor;
  if (low_load && factor < HEALTH_LOW_LOAD_FACTOR) factor = HEALTH_LOW_LOAD_FACTOR;
  float pred = r.predicted_drop < 1 ? 1 : r.predicted_drop;  // the gauge moves in whole points
  if (r.charge_drop >= HEALTH_MIN_DROP && r.charge_drop >= factor * pred) r.health = Health::WEAK;
  else if (r.predicted_drop >= HEALTH_MIN_PREDICTED) r.health = Health::OK;
  else r.health = Health::UNCLEAR;
}

static void fmt_dur(char* b, size_t n, uint32_t s) {
  if (s >= 3600) snprintf(b, n, "%luh %02lum", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
  else if (s >= 60) snprintf(b, n, "%lum %02lus", (unsigned long)(s / 60), (unsigned long)(s % 60));
  else snprintf(b, n, "%lus", (unsigned long)s);
}

void Sequencer::evf(IO& io, const char* fmt, ...) {
  char b[100];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  io.event(b);
}

uint32_t Sequencer::failsafe_s() const {
  // Both modes can end in a rest period (a timed run may die early).
  if (cfg_.mode == Mode::TIMED) return cfg_.duration_s + cfg_.rest_s + CUT_TIMEOUT_S + 120;
  return cfg_.max_ob_s + cfg_.rest_s + CUT_TIMEOUT_S + 120;
}

bool Sequencer::out_powered(const Input& in) const {
  if (!in.out.configured || !in.out.reachable) return false;
  return !std::isfinite(in.out.volts) || in.out.volts >= cfg_.out_volts_min;
}

void Sequencer::enter(Phase p, uint32_t now_ms) {
  phase_ = p;
  phase_ms_ = now_ms;
  last_cmd_ms_ = now_ms;
}

bool Sequencer::start(const Config& cfg, const Input& in, IO& io, char* why, size_t why_len) {
  const char* err = nullptr;
  if (active()) err = "a test is already running";
  else if (!in.in.configured) err = "no input plug configured";
  else if (!in.in.reachable) err = "the input plug is not answering";
  else if (in.out.configured && !in.out.reachable) err = "the output plug is not answering";
  else if (!in.ups_connected || !in.ups_data_ok) err = "no UPS on USB";
  else if (!in.online) err = "the UPS is not on line power";
  else if (!in.ident_ready) err = "still reading the UPS's serial number, try again in a few seconds";
  else if (!in.serial[0] && !in.name[0]) err = "this UPS reports no serial number; give it a name first";
  else if (cfg.mode == Mode::TIMED && cfg.duration_s < 10) err = "the test time is too short";
  if (err) { snprintf(why, why_len, "%s", err); return false; }
  if (known(in.charge) && in.charge < cfg.min_start_charge) {
    snprintf(why, why_len, "battery at %.0f%%, below the %d%% minimum to start; let it charge", in.charge, cfg.min_start_charge);
    return false;
  }

  cfg_ = cfg;
  cfg_.have_output_plug = in.out.configured;
  if (cfg_.sample_s < 1) cfg_.sample_s = 1;
  res_ = Result();
  res_.mode = cfg_.mode;
  res_.start_epoch = in.epoch;
  snprintf(res_.ups_model, sizeof res_.ups_model, "%s", in.model);
  snprintf(res_.ups_serial, sizeof res_.ups_serial, "%s", in.serial);
  snprintf(res_.ups_name, sizeof res_.ups_name, "%s", in.name);
  res_.duration_s = cfg_.mode == Mode::TIMED ? cfg_.duration_s : 0;
  t0_ms_ = in.now_ms;
  last_sample_ms_ = 0;
  n_samples_ = 0;
  ob_ms_ = restore_ms_ = death_ms_ = usb_lost_ms_ = out_lost_ms_ = 0;
  acc_out_w_ = acc_in_w_ = 0;
  acc_n_ = 0;
  last_e_ms_ = 0;
  last_e_w_ = -1;
  sag_done_ = verdict_known_ = reported_ = abort_now_ = false;
  in_on_ms_ = 0;
  enter(Phase::PREP, in.now_ms);
  if (!in.in.on) io.set_plug(PLUG_IN, true, 0);
  if (in.out.configured && !in.out.on) io.set_plug(PLUG_OUT, true, 0);
  char d[24];
  fmt_dur(d, sizeof d, cfg_.duration_s);
  if (cfg_.mode == Mode::TIMED) evf(io, "Bench test started: %s on battery", d);
  else evf(io, "Bench test started: run until the UPS dies");
  log(in, io);
  return true;
}

void Sequencer::log(const Input& in, IO& io) {
  Sample s{};
  s.t_s = (in.now_ms - t0_ms_) / 1000;
  s.phase = (uint8_t)phase_;
  s.usb = in.ups_connected;
  s.st = (in.online ? 1 : 0) | (in.on_battery ? 2 : 0) | (in.low_batt ? 4 : 0) | (out_powered(in) ? 8 : 0) |
         (in.in.on && in.in.reachable ? 16 : 0);
  s.charge = in.ups_connected ? in.charge : -1;
  s.batt_v = in.ups_connected ? in.batt_v : -1;
  s.runtime_s = in.ups_connected ? in.runtime_s : -1;
  s.load_pct = in.ups_connected ? in.load_pct : -1;
  s.in_w = in.in.reachable ? in.in.watts : -1;
  s.out_w = in.out.reachable ? in.out.watts : -1;
  s.out_v = in.out.reachable && std::isfinite(in.out.volts) ? in.out.volts : -1;
  io.sample(s);
  n_samples_++;
  last_sample_ms_ = in.now_ms;
}

void Sequencer::finish(Verdict v, const char* reason, IO& io, const Input& in, const char* summary) {
  res_.verdict = v;
  if (summary) snprintf(res_.summary, sizeof res_.summary, "%s", summary);
  if (reason && reason != res_.reason) snprintf(res_.reason, sizeof res_.reason, "%s", reason);
  set_avg();
  // Whatever happened, wall power goes back on. Always send it, even if the
  // plug last reported "on": an "off" may still be queued or on its way, and
  // only a newer command replaces it.
  io.set_plug(PLUG_IN, true, 0);
  log(in, io);
  enter(Phase::DONE, in.now_ms);
  if (!res_.summary[0]) snprintf(res_.summary, sizeof res_.summary, "%.47s", res_.reason);
  if (verdict_known_) evf(io, "Bench test finished, recharge log done");
  else evf(io, "Bench test %s: %s", verdict_name(v), res_.summary);
  if (!reported_) { reported_ = true; io.finished(res_); }
}

void Sequencer::set_avg() {
  if (res_.ob_s > 0 && res_.energy_wh > 0) res_.avg_w = res_.energy_wh * 3600.0f / res_.ob_s;
}

// Takes effect on the next tick, which has a fresh snapshot to finish with.
void Sequencer::abort(const char* why) {
  if (!active()) return;
  abort_now_ = true;
  snprintf(abort_why_, sizeof abort_why_, "%s", why ? why : "aborted");
}

void Sequencer::tick(const Input& in, IO& io) {
  if (!active()) return;
  uint32_t now = in.now_ms;
  uint32_t pe = (now - phase_ms_) / 1000;
  bool resend = now - last_cmd_ms_ >= RESEND_MS;
  char b[120], d1[24], d2[24];

  if (abort_now_) {
    abort_now_ = false;
    if (ob_ms_ && !res_.ob_s && (phase_ == Phase::ON_BATT || phase_ == Phase::CUT)) res_.ob_s = (now - ob_ms_) / 1000;
    if (phase_ == Phase::RECHARGE) finish(res_.verdict, res_.reason, io, in);
    else finish(Verdict::ABORTED, abort_why_, io, in, abort_why_);
    return;
  }

  // Somebody plugged in another UPS: nothing from here on is about this one.
  if (in.ups_connected && in.ident_ready && in.serial[0] && res_.ups_serial[0] && strcmp(in.serial, res_.ups_serial) != 0) {
    if (phase_ == Phase::RECHARGE) finish(res_.verdict, res_.reason, io, in);
    else {
      snprintf(b, sizeof b, "a different UPS (%s) was plugged in during the test", in.serial);
      finish(Verdict::ERROR, b, io, in, "a different UPS was plugged in");
    }
    return;
  }

  // Track how long the UPS has been off USB and the output plug unpowered.
  if (in.ups_connected) usb_lost_ms_ = 0;
  else if (!usb_lost_ms_) usb_lost_ms_ = now ? now : 1;
  if (out_powered(in) || !cfg_.have_output_plug) out_lost_ms_ = 0;
  else if (!out_lost_ms_) out_lost_ms_ = now ? now : 1;
  uint32_t usb_lost_s = usb_lost_ms_ ? (now - usb_lost_ms_) / 1000 : 0;
  uint32_t out_lost_s = out_lost_ms_ ? (now - out_lost_ms_) / 1000 : 0;

  bool due = now - last_sample_ms_ >= cfg_.sample_s * 1000;

  switch (phase_) {
    case Phase::PREP: {
      if (resend) {
        last_cmd_ms_ = now;
        if (!in.in.on) io.set_plug(PLUG_IN, true, 0);
        if (cfg_.have_output_plug && !in.out.on) io.set_plug(PLUG_OUT, true, 0);
      }
      if (!in.online || !in.ups_connected) { finish(Verdict::ERROR, "the UPS left line power during setup", io, in, "UPS left line power during setup"); return; }
      bool ready = in.in.reachable && in.in.on && (!cfg_.have_output_plug || (in.out.reachable && in.out.on));
      if (!ready) {
        if (pe > PREP_TIMEOUT_S) { finish(Verdict::ERROR, "the plugs did not switch on during setup", io, in, "plugs did not switch on"); return; }
        // the settle window starts once both plugs are on
        acc_n_ = 0; acc_out_w_ = acc_in_w_ = 0;
        phase_ms_ = now;
        break;
      }
      if (due) {
        if (cfg_.have_output_plug) acc_out_w_ += in.out.watts;
        acc_in_w_ += in.in.watts;
        acc_n_++;
      }
      if (pe >= cfg_.settle_s && acc_n_ > 0) {
        res_.base_out_w = cfg_.have_output_plug ? (float)(acc_out_w_ / acc_n_) : -1;
        res_.base_in_w = (float)(acc_in_w_ / acc_n_);
        res_.base_charge = in.charge;
        res_.base_batt_v = in.batt_v;
        res_.base_runtime_s = in.runtime_s;
        res_.base_load_pct = in.load_pct;
        io.set_plug(PLUG_IN, false, failsafe_s());
        enter(Phase::CUT, now);
        if (cfg_.have_output_plug) evf(io, "Bench: cutting wall power, load %.0f W, battery %.0f%%", res_.base_out_w, in.charge);
        else evf(io, "Bench: cutting wall power, UPS load %.0f%%, battery %.0f%%", in.load_pct, in.charge);
      }
      break;
    }

    case Phase::CUT: {
      if (in.on_battery && in.ups_connected) {
        res_.transfer_s = pe;
        ob_ms_ = now;
        enter(Phase::ON_BATT, now);
        evf(io, "Bench: UPS on battery after %lus", (unsigned long)res_.transfer_s);
        break;
      }
      // Output gone without ever reporting OB: the battery couldn't take the load.
      bool dropped = cfg_.have_output_plug ? out_lost_s >= cfg_.out_lost_s : usb_lost_s >= cfg_.out_lost_s;
      if (dropped) {
        res_.died = true;
        res_.ob_s = 0;
        snprintf(res_.death_by, sizeof res_.death_by, "output dropped at the transfer");
        death_ms_ = now;
        enter(Phase::RESTING, now);
        evf(io, "Bench: UPS output DROPPED the moment wall power was cut");
        break;
      }
      if (resend && in.in.reachable && in.in.on) { last_cmd_ms_ = now; io.set_plug(PLUG_IN, false, failsafe_s()); }
      if (pe > CUT_TIMEOUT_S) {
        if (in.in.reachable && in.in.on) finish(Verdict::ERROR, "the input plug did not switch off", io, in, "input plug did not switch off");
        else finish(Verdict::FAIL, "the UPS did not switch to battery within 30 s of losing wall power", io, in, "DID NOT SWITCH TO BATTERY");
        return;
      }
      break;
    }

    case Phase::ON_BATT: {
      uint32_t ob = (now - ob_ms_) / 1000;
      if (in.ups_connected && in.ups_data_ok) {
        if (known(in.charge)) res_.end_charge = in.charge;
        if (known(in.batt_v)) {
          res_.end_batt_v = in.batt_v;
          if (res_.min_batt_v < 0 || in.batt_v < res_.min_batt_v) res_.min_batt_v = in.batt_v;
        }
        if (!sag_done_ && ob >= SAG_AT_S && known(in.batt_v) && known(res_.base_batt_v)) {
          res_.sag_v = res_.base_batt_v - in.batt_v;
          sag_done_ = true;
        }
        if (res_.est_runtime_s < 0 && ob >= EST_AT_S && known(in.runtime_s)) res_.est_runtime_s = in.runtime_s;
        if (in.low_batt && res_.lb_s < 0) {
          res_.lb_s = ob;
          fmt_dur(d1, sizeof d1, ob);
          evf(io, "Bench: LOW BATTERY after %s on battery (%.1f V)", d1, in.batt_v);
        }
      }
      // energy delivered to the load
      if (cfg_.have_output_plug && out_powered(in)) {
        if (last_e_ms_ && last_e_w_ >= 0) res_.energy_wh += (last_e_w_ + in.out.watts) / 2 * ((now - last_e_ms_) / 3600000.0f);
        last_e_ms_ = now;
        last_e_w_ = in.out.watts;
      } else {
        last_e_ms_ = 0;
      }
      // Back on line power by itself: someone plugged it in, or the plug's
      // failsafe timer ran out.
      if (in.online && in.ups_connected && !in.on_battery) {
        res_.ob_s = ob;
        finish(Verdict::ERROR, "the UPS went back on line power by itself during the test", io, in, "back on line power by itself");
        return;
      }
      // Died?
      bool died = false;
      if (cfg_.have_output_plug) {
        died = out_lost_s >= cfg_.out_lost_s && (usb_lost_ms_ || res_.lb_s >= 0 || out_lost_s >= 30);
        if (died) snprintf(res_.death_by, sizeof res_.death_by, usb_lost_ms_ ? "output off, UPS gone from USB" : "output off");
      } else {
        died = usb_lost_s >= cfg_.out_lost_s;
        if (died) snprintf(res_.death_by, sizeof res_.death_by, "UPS gone from USB");
      }
      if (died) {
        res_.died = true;
        uint32_t lost_at = cfg_.have_output_plug ? out_lost_ms_ : usb_lost_ms_;  // the moment it went, not when we were sure
        res_.ob_s = lost_at > ob_ms_ ? (lost_at - ob_ms_) / 1000 : ob;
        death_ms_ = now;
        enter(Phase::RESTING, now);
        fmt_dur(d1, sizeof d1, res_.ob_s);
        if (cfg_.have_output_plug) evf(io, "Bench: UPS output died after %s on battery, %.1f Wh delivered", d1, res_.energy_wh);
        else evf(io, "Bench: UPS died after %s on battery", d1);
        if (cfg_.rest_s) { fmt_dur(d2, sizeof d2, cfg_.rest_s); evf(io, "Bench: wall power stays off for %s", d2); }
        break;
      }
      bool timeup = cfg_.mode == Mode::TIMED && ob >= cfg_.duration_s;
      bool maxed = ob >= cfg_.max_ob_s;
      if (timeup || maxed) {
        res_.ob_s = ob;
        io.set_plug(PLUG_IN, true, 0);
        restore_ms_ = now;
        enter(Phase::RESTORE, now);
        fmt_dur(d1, sizeof d1, ob);
        evf(io, "Bench: %s, restoring wall power after %s on battery", maxed && !timeup ? "max time on battery reached" : "time up", d1);
        if (maxed && !timeup) snprintf(res_.reason, sizeof res_.reason, "stopped at the %s maximum without dying", d1);
      }
      break;
    }

    case Phase::RESTING: {
      // Wall power came back by itself: someone pressed the plug's button, or
      // its timer ran out. Never cut it again; judge the recovery from here.
      if (in.in.reachable && in.in.on) { if (!in_on_ms_) in_on_ms_ = now ? now : 1; }
      else in_on_ms_ = 0;
      if (in_on_ms_ && now - in_on_ms_ >= 4000 && pe < cfg_.rest_s) {
        restore_ms_ = now;
        enter(Phase::RESTORE, now);
        evf(io, "Bench: wall power came back early, not cutting it again");
        break;
      }
      if (pe >= cfg_.rest_s) {
        io.set_plug(PLUG_IN, true, 0);
        restore_ms_ = now;
        enter(Phase::RESTORE, now);
        evf(io, "Bench: restoring wall power");
      }
      break;
    }

    case Phase::RESTORE: {
      if (resend && !(in.in.reachable && in.in.on)) { last_cmd_ms_ = now; io.set_plug(PLUG_IN, true, 0); }
      // A load plug that comes back with its relay off gets switched on again.
      if (resend && cfg_.have_output_plug && in.out.reachable && !in.out.on) { last_cmd_ms_ = now; io.set_plug(PLUG_OUT, true, 0); }
      if (in.ups_connected && in.ident_ready && res_.usb_back_s < 0) {
        res_.usb_back_s = pe;
        if (res_.died) evf(io, "Bench: UPS back on USB %lus after power returned", (unsigned long)pe);
      }
      if (in.ups_connected && in.online && res_.online_back_s < 0) res_.online_back_s = pe;
      if (cfg_.have_output_plug && out_powered(in) && res_.out_back_s < 0) {
        res_.out_back_s = pe;
        if (res_.died) evf(io, "Bench: UPS output back %lus after power returned", (unsigned long)pe);
      }
      Verdict v = Verdict::NONE;
      fmt_dur(d1, sizeof d1, res_.ob_s);
      if (!res_.died) {
        // Ran the full time (or hit the max): it only needs to go back on line.
        if (res_.online_back_s >= 0) {
          v = Verdict::PASS;
          snprintf(res_.summary, sizeof res_.summary, "ran the full time, back on line");
          if (!res_.reason[0]) {
            if (cfg_.have_output_plug)
              snprintf(b, sizeof b, "carried %.0f W for %s, %.1f Wh; charge %.0f%% -> %.0f%%, battery %.1f V at the end",
                       res_.base_out_w, d1, res_.energy_wh, res_.base_charge, res_.end_charge, res_.end_batt_v);
            else
              snprintf(b, sizeof b, "ran %s on battery; charge %.0f%% -> %.0f%%, battery %.1f V at the end", d1,
                       res_.base_charge, res_.end_charge, res_.end_batt_v);
            snprintf(res_.reason, sizeof res_.reason, "%s", b);
          }
          if (cfg_.mode == Mode::TIMED) {
            judge_health(cfg_, res_);
            size_t n = strlen(res_.reason);
            char pd[16];
            snprintf(pd, sizeof pd, res_.predicted_drop < 1 ? "under 1" : "%.0f", res_.predicted_drop);
            if (res_.health == Health::WEAK) {
              v = Verdict::FAIL;
              snprintf(res_.summary, sizeof res_.summary, "BATTERY WEAK: charge fell %.0f, expected %s", res_.charge_drop, pd);
              snprintf(res_.reason + n, sizeof res_.reason - n, "; BATTERY WEAK: lost %.0f points of charge, the UPS's estimate predicted %s",
                       res_.charge_drop, pd);
            } else if (res_.health == Health::OK) {
              snprintf(res_.reason + n, sizeof res_.reason - n, "; charge fell in line with the UPS's estimate");
            } else if (res_.health == Health::UNCLEAR) {
              snprintf(res_.reason + n, sizeof res_.reason - n, "; too short a run to judge the battery");
            }
          }
        } else if (pe >= TIMED_RETURN_S) {
          v = Verdict::FAIL;
          snprintf(res_.summary, sizeof res_.summary, "did not return to line power");
          snprintf(res_.reason, sizeof res_.reason, "wall power is back but the UPS did not return to line power");
        }
      } else {
        bool usb = res_.usb_back_s >= 0, out = res_.out_back_s >= 0;
        bool all = usb && (!cfg_.have_output_plug || out);
        // A timed test that died, or a UPS that dropped the load at once, is
        // a fail however well it recovers.
        bool bad_run = cfg_.mode == Mode::TIMED || res_.ob_s == 0;
        char ran[64];
        if (res_.ob_s == 0) snprintf(ran, sizeof ran, "dropped the load the moment power was cut");
        else if (cfg_.mode == Mode::TIMED) { fmt_dur(d2, sizeof d2, cfg_.duration_s); snprintf(ran, sizeof ran, "died after %s of %s", d1, d2); }
        else if (cfg_.have_output_plug) snprintf(ran, sizeof ran, "ran %s, %.1f Wh at %.0f W", d1, res_.energy_wh, res_.base_out_w);
        else snprintf(ran, sizeof ran, "ran %s", d1);
        fmt_dur(d2, sizeof d2, cfg_.return_timeout_s);
        const char* how = res_.ob_s == 0 ? "dropped the load" : cfg_.mode == Mode::TIMED ? "died early" : "ran down";
        if (all) {
          v = bad_run ? Verdict::FAIL : Verdict::PASS;
          snprintf(res_.summary, sizeof res_.summary, "%s, came back", how);
          if (cfg_.have_output_plug)
            snprintf(res_.reason, sizeof res_.reason, "%s; came back: output after %lds, USB after %lds", ran,
                     (long)res_.out_back_s, (long)res_.usb_back_s);
          else
            snprintf(res_.reason, sizeof res_.reason, "%s; back on USB after %lds (no output plug, output not checked)", ran,
                     (long)res_.usb_back_s);
        } else if (pe >= cfg_.return_timeout_s) {
          if (out && !usb) {
            v = bad_run ? Verdict::FAIL : Verdict::PASS;
            snprintf(res_.summary, sizeof res_.summary, "%s, output back, USB not", how);
            snprintf(res_.reason, sizeof res_.reason, "%s; output came back after %lds but the UPS never reappeared on USB", ran,
                     (long)res_.out_back_s);
          } else if (usb) {
            v = Verdict::FAIL;
            snprintf(res_.summary, sizeof res_.summary, "%s, OUTPUT STAYED OFF", how);
            snprintf(res_.reason, sizeof res_.reason, "%s; DID NOT COME BACK: on USB, but its output stayed off for %s", ran, d2);
          } else {
            v = Verdict::FAIL;
            snprintf(res_.summary, sizeof res_.summary, "%s, NEVER CAME BACK", how);
            snprintf(res_.reason, sizeof res_.reason, "%s; DID NOT COME BACK at all within %s of wall power returning", ran, d2);
          }
        }
      }
      if (v != Verdict::NONE) {
        res_.verdict = v;
        verdict_known_ = true;
        evf(io, "Bench verdict %s: %s", verdict_name(v), res_.summary);
        if (cfg_.recharge_log_s) {
          // Report now: a restart during the recharge log must not lose it.
          set_avg();
          reported_ = true;
          io.finished(res_);
          enter(Phase::RECHARGE, now);
        }
        else { finish(v, res_.reason, io, in); return; }
      }
      break;
    }

    case Phase::RECHARGE: {
      if (pe >= cfg_.recharge_log_s) { finish(res_.verdict, res_.reason, io, in); return; }
      break;
    }

    default: break;
  }
  if (due && active()) log(in, io);
}

static void jnum(char*& p, char* end, const char* key, double v, int dec, bool last = false) {
  if (p >= end) return;
  if (!std::isfinite(v) || v < 0) p += snprintf(p, end - p, "\"%s\":null%s", key, last ? "" : ",");
  else p += snprintf(p, end - p, "\"%s\":%.*f%s", key, dec, v, last ? "" : ",");
  if (p > end) p = end;
}

static void jstr(char*& p, char* end, const char* key, const char* s) {
  if (p >= end) return;
  p += snprintf(p, end - p, "\"%s\":\"", key);
  for (; *s && p < end - 2; ++s) {
    if (*s == '"' || *s == '\\') *p++ = '\\';
    if ((unsigned char)*s >= 0x20) *p++ = *s;
  }
  if (p < end - 2) { *p++ = '"'; *p++ = ','; }
  *p = 0;
}

size_t result_json(const Result& r, char* out, size_t len) {
  char* p = out;
  char* end = out + len - 1;
  p += snprintf(p, end - p, "{");
  jstr(p, end, "verdict", verdict_name(r.verdict));
  jstr(p, end, "reason", r.reason);
  jstr(p, end, "summary", r.summary);
  jstr(p, end, "mode", r.mode == Mode::TIMED ? "timed" : "to_death");
  jnum(p, end, "start", r.start_epoch ? (double)r.start_epoch : -1, 0);
  jnum(p, end, "duration_s", r.mode == Mode::TIMED ? (double)r.duration_s : -1, 0);
  jnum(p, end, "base_charge", r.base_charge, 0);
  jnum(p, end, "base_batt_v", r.base_batt_v, 1);
  jnum(p, end, "base_runtime_s", r.base_runtime_s, 0);
  jnum(p, end, "base_out_w", r.base_out_w, 1);
  jnum(p, end, "base_in_w", r.base_in_w, 1);
  jnum(p, end, "transfer_s", r.transfer_s, 0);
  jnum(p, end, "ob_s", r.ob_s, 0);
  jnum(p, end, "lb_s", r.lb_s, 0);
  jnum(p, end, "est_runtime_s", r.est_runtime_s, 0);
  jnum(p, end, "sag_v", r.sag_v, 2);
  jnum(p, end, "min_batt_v", r.min_batt_v, 1);
  jnum(p, end, "end_charge", r.end_charge, 0);
  jnum(p, end, "end_batt_v", r.end_batt_v, 1);
  jnum(p, end, "energy_wh", r.energy_wh > 0 ? r.energy_wh : -1, 1);
  jstr(p, end, "ups_model", r.ups_model);
  jstr(p, end, "ups_serial", r.ups_serial);
  jstr(p, end, "ups_name", r.ups_name);
  jnum(p, end, "base_load_pct", r.base_load_pct, 0);
  jstr(p, end, "health", health_name(r.health));
  jnum(p, end, "charge_drop", r.charge_drop, 0);
  jnum(p, end, "predicted_drop", r.predicted_drop, 1);
  jnum(p, end, "avg_w", r.avg_w > 0 ? r.avg_w : -1, 1);
  if (p < end) p += snprintf(p, end - p, "\"died\":%s,", r.died ? "true" : "false");
  if (p > end) p = end;
  jstr(p, end, "death_by", r.death_by);
  jnum(p, end, "usb_back_s", r.usb_back_s, 0);
  jnum(p, end, "out_back_s", r.out_back_s, 0);
  jnum(p, end, "online_back_s", r.online_back_s, 0, true);
  if (p < end) p += snprintf(p, end - p, "}");
  if (p > end) p = end;
  *p = 0;
  return p - out;
}

const char* sample_csv_header() {
  return "t_s,phase,usb,ol,ob,lb,out_powered,in_on,charge,batt_v,runtime_s,load_pct,in_w,out_w,out_v";
}

static int csvf(char* p, size_t n, float v, int dec) {
  if (!std::isfinite(v) || v < 0) return snprintf(p, n, ",");
  return snprintf(p, n, ",%.*f", dec, v);
}

size_t sample_csv(const Sample& s, char* out, size_t len) {
  int n = snprintf(out, len, "%lu,%s,%d,%d,%d,%d,%d,%d", (unsigned long)s.t_s, phase_name((Phase)s.phase), s.usb,
                   s.st & 1 ? 1 : 0, s.st & 2 ? 1 : 0, s.st & 4 ? 1 : 0, s.st & 8 ? 1 : 0, s.st & 16 ? 1 : 0);
  auto add = [&](float v, int dec) { if (n >= 0 && (size_t)n < len) n += csvf(out + n, len - n, v, dec); };
  add(s.charge, 0); add(s.batt_v, 1); add(s.runtime_s, 0); add(s.load_pct, 0);
  add(s.in_w, 1); add(s.out_w, 1); add(s.out_v, 1);
  return n < 0 ? 0 : ((size_t)n < len ? (size_t)n : len - 1);
}

}  // namespace bench
