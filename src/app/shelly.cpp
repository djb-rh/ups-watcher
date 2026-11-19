#include "shelly.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

ShellyPlugs shelly;

static constexpr uint32_t POLL_MS = 2000;
static constexpr uint16_t TIMEOUT_MS = 2000;

namespace {
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};

// GET http://host/path; returns the HTTP status (or a negative HTTPClient
// error) and the body.
int http_get(const String& host, const String& path, String& body) {
  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(TIMEOUT_MS);
  http.setTimeout(TIMEOUT_MS);
  http.setReuse(false);
  if (!http.begin(client, "http://" + host + path)) return -1;
  int code = http.GET();
  if (code > 0) body = http.getString();
  http.end();
  return code;
}
}  // namespace

void ShellyPlugs::begin() {
  mu_ = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(task_fn, "shelly", 8192, this, 1, &task_, 1);
}

void ShellyPlugs::set_host(int idx, const String& host) {
  if (idx < 0 || idx >= N) return;
  String h = host;
  h.trim();
  if (h.startsWith("http://")) h = h.substring(7);
  while (h.endsWith("/")) h.remove(h.length() - 1);
  Lock l(mu_);
  if (h == host_[idx]) return;
  host_[idx] = h;
  host_gen_[idx]++;
  st_[idx] = ShellyStatus();
  st_[idx].configured = !h.isEmpty();
  cmd_[idx] = Cmd();
}

String ShellyPlugs::host(int idx) {
  Lock l(mu_);
  return idx >= 0 && idx < N ? host_[idx] : String();
}

ShellyStatus ShellyPlugs::status(int idx) {
  Lock l(mu_);
  ShellyStatus s = idx >= 0 && idx < N ? st_[idx] : ShellyStatus();
  if (idx >= 0 && idx < N) s.cmd_pending = cmd_[idx].valid;
  return s;
}

void ShellyPlugs::command(int idx, bool on, uint32_t failsafe_s) {
  if (idx < 0 || idx >= N) return;
  {
    Lock l(mu_);
    cmd_[idx].valid = true;
    cmd_[idx].on = on;
    cmd_[idx].failsafe_s = failsafe_s;
    cmd_[idx].tries = 0;
  }
  if (task_) xTaskNotifyGive(task_);  // act now, not at the next poll
}

void ShellyPlugs::task_fn(void* self) { static_cast<ShellyPlugs*>(self)->run(); }

void ShellyPlugs::run() {
  uint32_t last_poll[N] = {0, 0};
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
    if (!WiFi.isConnected()) continue;
    for (int i = 0; i < N; ++i) {
      String h;
      uint32_t g;
      Cmd c;
      {
        Lock l(mu_);
        h = host_[i];
        g = host_gen_[i];
        c = cmd_[i];
      }
      if (h.isEmpty()) continue;
      bool did = false;
      if (c.valid) {
        bool ok = send(i, h, c.on, c.failsafe_s);
        Lock l(mu_);
        if (g == host_gen_[i] && cmd_[i].valid && cmd_[i].on == c.on && cmd_[i].failsafe_s == c.failsafe_s) {
          if (ok) cmd_[i].valid = false;
          else cmd_[i].tries++;
        }
        did = true;
      }
      if (did || millis() - last_poll[i] >= POLL_MS) {
        last_poll[i] = millis();
        poll(i, h);
      }
    }
  }
}

bool ShellyPlugs::detect(int idx, const String& host) {
  String body;
  int code = http_get(host, "/shelly", body);
  if (code != 200) {
    Lock l(mu_);
    if (code < 0) snprintf(st_[idx].err, sizeof st_[idx].err, "no answer from %s", host.c_str());
    else snprintf(st_[idx].err, sizeof st_[idx].err, "HTTP %d from /shelly", code);
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    Lock l(mu_);
    snprintf(st_[idx].err, sizeof st_[idx].err, "%s is not a Shelly (bad /shelly)", host.c_str());
    return false;
  }
  int gen = doc["gen"] | 1;
  bool auth = gen >= 2 ? (doc["auth_en"] | false) : (doc["auth"] | false);
  const char* model = gen >= 2 ? (doc["model"] | "?") : (doc["type"] | "?");
  Lock l(mu_);
  st_[idx].gen = gen;
  snprintf(st_[idx].model, sizeof st_[idx].model, "%s", model);
  if (auth) {
    snprintf(st_[idx].err, sizeof st_[idx].err, "the plug has a password set; turn auth off");
    st_[idx].gen = 0;
    return false;
  }
  return true;
}

bool ShellyPlugs::poll(int idx, const String& host) {
  int gen;
  {
    Lock l(mu_);
    gen = st_[idx].gen;
  }
  if (!gen) {
    if (!detect(idx, host)) {
      Lock l(mu_);
      st_[idx].reachable = false;
      st_[idx].fails++;
      return false;
    }
    Lock l(mu_);
    gen = st_[idx].gen;
  }
  String body;
  int code = http_get(host, gen >= 2 ? "/rpc/Switch.GetStatus?id=0" : "/status", body);
  JsonDocument doc;
  bool ok = code == 200 && !deserializeJson(doc, body);
  Lock l(mu_);
  ShellyStatus& s = st_[idx];
  if (!ok) {
    s.reachable = false;
    s.fails++;
    if (code < 0) snprintf(s.err, sizeof s.err, "no answer");
    else snprintf(s.err, sizeof s.err, "HTTP %d", code);
    if (s.fails >= 5) s.gen = 0;  // re-detect: the plug may have been swapped
    return false;
  }
  if (gen >= 2) {
    s.on = doc["output"] | false;
    s.watts = doc["apower"] | 0.0f;
    s.volts = doc["voltage"].is<float>() ? doc["voltage"].as<float>() : NAN;
  } else {
    s.on = doc["relays"][0]["ison"] | false;
    s.watts = doc["meters"][0]["power"] | 0.0f;
    s.volts = NAN;
  }
  s.reachable = true;
  s.fails = 0;
  s.err[0] = 0;
  s.seen_ms = millis();
  return true;
}

bool ShellyPlugs::send(int idx, const String& host, bool on, uint32_t failsafe_s) {
  int gen;
  {
    Lock l(mu_);
    gen = st_[idx].gen;
  }
  if (!gen && !detect(idx, host)) return false;
  {
    Lock l(mu_);
    gen = st_[idx].gen;
  }
  String path;
  if (gen >= 2) {
    path = String("/rpc/Switch.Set?id=0&on=") + (on ? "true" : "false");
    if (failsafe_s) path += "&toggle_after=" + String(failsafe_s);
  } else {
    path = String("/relay/0?turn=") + (on ? "on" : "off");
    if (failsafe_s) path += "&timer=" + String(failsafe_s);
  }
  String body;
  int code = http_get(host, path, body);
  Lock l(mu_);
  if (code != 200) {
    snprintf(st_[idx].err, sizeof st_[idx].err, code < 0 ? "switch %s: no answer" : "switch %s: HTTP error", on ? "on" : "off");
    return false;
  }
  st_[idx].on = on;
  return true;
}
