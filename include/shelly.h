// Two Shelly smart plugs over their local HTTP API, for the bench tester.
// Gen1 (/relay/0, /status) and Gen2+ (RPC Switch.*) are both handled; the
// generation is detected from /shelly. All network I/O runs in a task of its
// own so a slow or absent plug never stalls the USB host or the web server.
#pragma once
#include <Arduino.h>

struct ShellyStatus {
  bool configured = false;
  bool reachable = false;   // last poll answered
  bool on = false;
  float watts = 0;
  float volts = NAN;        // NaN: this plug can't measure voltage (Gen1)
  int gen = 0;              // 0 = not detected yet
  char model[24] = "";
  char err[64] = "";
  uint32_t seen_ms = 0;     // millis() of the last good poll
  uint32_t fails = 0;       // consecutive failed polls
  bool cmd_pending = false;
};

class ShellyPlugs {
 public:
  static constexpr int N = 2;
  void begin();
  void set_host(int idx, const String& host);
  String host(int idx);
  ShellyStatus status(int idx);
  // Queued; the latest command per plug wins and is retried until the plug
  // takes it. failsafe_s > 0 makes the plug flip back by itself afterwards.
  void command(int idx, bool on, uint32_t failsafe_s);

 private:
  static void task_fn(void*);
  void run();
  bool poll(int idx, const String& host);
  bool send(int idx, const String& host, bool on, uint32_t failsafe_s);
  bool detect(int idx, const String& host);

  struct Cmd { bool valid = false; bool on = false; uint32_t failsafe_s = 0; uint32_t tries = 0; };
  SemaphoreHandle_t mu_ = nullptr;
  String host_[N];
  uint32_t host_gen_[N] = {0, 0};
  ShellyStatus st_[N];
  Cmd cmd_[N];
  TaskHandle_t task_ = nullptr;
};

extern ShellyPlugs shelly;
