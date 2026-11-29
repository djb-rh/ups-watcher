#include "web_ui.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <esp_system.h>
#include "env_unit.h"
#include "app.h"
#include "web_pages.h"
#include "bench_app.h"
#include <esp_core_dump.h>
#include <esp_partition.h>

WebUi webUi;
static WebServer server(80);
static DNSServer dns;
static bool dns_running = false;

static bool auth_ok() {
  if (settings.web_pass.isEmpty()) return true;
  if (server.authenticate("admin", settings.web_pass.c_str())) return true;
  server.requestAuthentication();
  return false;
}

static void send_progmem(const char* type, const char* body) {
  server.sendHeader("Cache-Control", "no-cache");
  server.send_P(200, type, body);
}

static void handle_status() {
  JsonDocument doc;
  JsonObject vars = doc["vars"].to<JsonObject>();
  ups::State& st = upsHid.state();
  for (int i = 0;; ++i) {
    const ups::Var* v = st.at(i);
    if (!v) break;
    vars[v->name] = v->value;
  }
  doc["stale"] = st.stale();
  JsonObject w = doc["watcher"].to<JsonObject>();
  w["version"] = UPSW_VERSION;
  w["hostname"] = app_host_label();
  w["fqdn"] = app_host_name();
  w["ups_name"] = settings.ups_name;
  w["ip"] = app_ip();
  w["rssi"] = app.sta_connected ? WiFi.RSSI() : 0;
  w["ap_mode"] = app.ap_mode;
  w["ap_ssid"] = app.ap_ssid;
  w["ext_power"] = app.ext_power;
  w["ext_power_known"] = app.ext_power_known;
  w["core_batt"] = app.core_batt;
  w["core_charging"] = app.core_charging;
  w["core_full"] = app.core_full;
  w["power_lost_at"] = app.power_lost_time > 1600000000 ? (long long)app.power_lost_time : 0;
  w["power_lost_s"] = app.power_lost_ms ? (millis() - app.power_lost_ms) / 1000 : 0;
  if (env_present()) {
    JsonObject e = w["env"].to<JsonObject>();
    e["model"] = env_model();
    e["temp_c"] = roundf(env_temp_c() * 10) / 10;
    e["rh"] = roundf(env_rh() * 10) / 10;
  }
  if (app.sta_connected) {
    w["ssid"] = WiFi.SSID();
    w["bssid"] = WiFi.BSSIDstr();
    w["channel"] = WiFi.channel();
    w["gateway"] = WiFi.gatewayIP().toString();
    w["netmask"] = WiFi.subnetMask().toString();
    w["dns"] = WiFi.dnsIP().toString();
  } else if (!app.ap_mode) w["ssid"] = settings.wifi_ssid;
  w["mac"] = app_mac();
  w["cs_pin"] = upsHid.cs_pin();
  w["int_pin"] = upsHid.int_pin();
  if (upsHid.connected()) {
    char b[12];
    snprintf(b, sizeof b, "%04x:%04x", upsHid.vid(), upsHid.pid()); w["usb_id"] = b;
    w["usb_product"] = upsHid.product();
    w["usb_mfr"] = upsHid.manufacturer();
    w["usb_serial"] = upsHid.serial();
    w["usb_desc_len"] = upsHid.desc_len();
    w["usb_reports"] = upsHid.report_count();
    w["usb_mounted_s"] = (millis() - upsHid.mounted_ms()) / 1000;
    w["data_ok"] = upsHid.data_ok();
  }
  w["ups_seen_s"] = upsHid.last_ok_ms() ? (long)((millis() - upsHid.last_ok_ms()) / 1000) : -1;
  w["ups_lost_at"] = app.ups_lost_time > 1600000000 ? (long long)app.ups_lost_time : 0;
  w["poll_s"] = settings.poll_s;
  w["nut_auth"] = !settings.nut_user.isEmpty();
  JsonArray cl = w["nut_addrs"].to<JsonArray>();
  for (auto& a : nutServer.client_addrs()) cl.add(a);
  w["clock_set"] = time(nullptr) > 1600000000;
  w["tz"] = settings.tz;
  w["ntp"] = settings.ntp;
  w["min_heap"] = ESP.getMinFreeHeap();
  w["max_block"] = ESP.getMaxAllocHeap();
  w["flash"] = ESP.getFlashChipSize();
  w["chip"] = String(ESP.getChipModel()) + " rev" + ESP.getChipRevision() + " " + ESP.getCpuFreqMHz() + " MHz";
  w["sdk"] = ESP.getSdkVersion();
  w["build"] = __DATE__ " " __TIME__;
  w["fs_used"] = LittleFS.usedBytes();
  w["fs_total"] = LittleFS.totalBytes();
  w["events_n"] = events.count();
  w["reset"] = app.boot_kind;
  char ctl[16];
  snprintf(ctl, sizeof ctl, "%02x %02x %02x", app.ip5306_ctl[0], app.ip5306_ctl[1], app.ip5306_ctl[2]);
  w["ip5306"] = ctl;
  w["usb_connected"] = upsHid.connected();
  w["sim"] = app.sim_active;
  if (bench_active()) w["bench"] = bench_status_phase();
  w["polls"] = upsHid.poll_count();
  w["inputs"] = upsHid.input_count();
  w["nut_clients"] = nutServer.client_count();
  w["nut_logins"] = nutServer.login_count();
  w["uptime"] = (millis() - app.boot_ms) / 1000;
  w["heap"] = ESP.getFreeHeap();
  w["time"] = app_now_str();
  JsonArray ev = doc["events"].to<JsonArray>();
  for (int i = 0; i < events.count() && i < 12; ++i) {
    const Event& e = events.newest(i);
    ev.add(EventLog::format_time(e) + "  " + e.msg);
  }
  String out;
  serializeJson(doc, out);
  server.sendHeader("Cache-Control", "no-cache");
  server.send(200, "application/json", out);
}

static void handle_hid() {
  JsonDocument doc;
  doc["connected"] = upsHid.connected();
  char b[8];
  snprintf(b, sizeof b, "%04x", upsHid.vid()); doc["vid"] = b;
  snprintf(b, sizeof b, "%04x", upsHid.pid()); doc["pid"] = b;
  doc["mfr"] = upsHid.manufacturer();
  doc["product"] = upsHid.product();
  doc["serial"] = upsHid.serial();
  doc["cs"] = upsHid.cs_pin();
  doc["int"] = upsHid.int_pin();
  doc["desc_len"] = upsHid.desc_len();
  JsonArray reps = doc["reports"].to<JsonArray>();
  for (int i = 0; i < upsHid.report_count(); ++i) {
    const UpsHid::RawReport& r = upsHid.report(i);
    JsonObject o = reps.add<JsonObject>();
    o["id"] = r.id; o["len"] = r.len; o["ok"] = r.ok; o["fails"] = r.fails;
    o["age"] = r.ok ? (millis() - r.ms) / 1000 : 0;
    String raw;
    for (int k = 0; k < r.len; ++k) { char h[4]; snprintf(h, sizeof h, "%02X ", r.data[k]); raw += h; }
    o["raw"] = raw;
  }
  JsonArray fields = doc["fields"].to<JsonArray>();
  const hid::Descriptor& d = upsHid.descriptor();
  char path[160];
  for (int i = 0; i < d.size() && upsHid.have_descriptor(); ++i) {
    const hid::Field& f = d[i];
    JsonObject o = fields.add<JsonObject>();
    d.format_path(f, path, sizeof path);
    o["rid"] = f.report_id; o["t"] = String("IOF"[f.type]); o["off"] = f.bit_offset; o["bits"] = f.bit_size;
    o["lmin"] = f.log_min; o["lmax"] = f.log_max;
    snprintf(path + 150, 10, "%s", "");
    char u[12]; snprintf(u, sizeof u, "%08lX", (unsigned long)f.unit); o["unit"] = u; o["exp"] = f.unit_exp;
    o["path"] = path;
  }
  String raw;
  const uint8_t* db = upsHid.desc_bytes();
  for (int i = 0; i < upsHid.desc_len(); ++i) { char h[4]; snprintf(h, sizeof h, "%02X%s", db[i], (i & 15) == 15 ? "\n" : " "); raw += h; }
  doc["raw"] = raw;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handle_config_get() {
  if (!auth_ok()) return;
  JsonDocument doc;
  doc["wifi_ssid"] = settings.wifi_ssid;
  doc["hostname"] = settings.hostname;
  doc["ups_name"] = settings.ups_name;
  doc["ups_desc"] = settings.ups_desc;
  doc["nut_user"] = settings.nut_user;
  doc["poll_s"] = settings.poll_s;
  doc["disconnect_stale"] = settings.disconnect_stale ? 1 : 0;
  doc["disp_timeout_s"] = settings.disp_timeout_s;
  doc["brightness"] = settings.brightness;
  doc["tz"] = settings.tz;
  doc["ntp"] = settings.ntp;
  doc["sim"] = settings.sim ? 1 : 0;
  doc["usb_cs"] = settings.usb_cs;
  doc["usb_int"] = settings.usb_int;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handle_config_post() {
  if (!auth_ok()) return;
  bool reboot = false;
  auto s = [&](const char* k) { return server.hasArg(k) ? server.arg(k) : String(); };
  String ssid = s("wifi_ssid"), pass = s("wifi_pass"), host = s("hostname");
  host.trim();
  if (host.isEmpty()) host = "ups-watcher";
  if (ssid != settings.wifi_ssid || !pass.isEmpty() || host != settings.hostname) reboot = true;
  settings.wifi_ssid = ssid;
  if (!pass.isEmpty()) settings.wifi_pass = pass;
  settings.hostname = host;
  String un = s("ups_name"); un.trim(); if (un.isEmpty()) un = "ups";
  settings.ups_name = un;
  settings.ups_desc = s("ups_desc");
  settings.nut_user = s("nut_user");
  if (!s("nut_pass").isEmpty()) settings.nut_pass = s("nut_pass");
  if (settings.nut_user.isEmpty()) settings.nut_pass = "";
  int poll = s("poll_s").toInt(); settings.poll_s = poll < 2 ? 2 : poll > 60 ? 60 : poll;
  settings.disconnect_stale = s("disconnect_stale") == "1";
  settings.disp_timeout_s = s("disp_timeout_s").toInt();
  int br = s("brightness").toInt(); settings.brightness = br < 1 ? 1 : br > 255 ? 255 : br;
  if (!s("tz").isEmpty()) settings.tz = s("tz");
  if (!s("ntp").isEmpty()) settings.ntp = s("ntp");
  if (server.hasArg("web_pass") && !s("web_pass").isEmpty()) settings.web_pass = s("web_pass");
  settings.sim = s("sim") == "1";
  int cs = s("usb_cs").toInt(), in = s("usb_int").toInt();
  if (cs != settings.usb_cs || in != settings.usb_int) reboot = true;
  settings.usb_cs = cs; settings.usb_int = in;
  settings.save();
  events.add("Settings saved from web UI%s", reboot ? ", rebooting" : "");
  upsHid.set_poll_interval(settings.poll_s * 1000UL);
  server.sendHeader("Location", reboot ? "/" : "/config");
  server.send(303, "text/plain", reboot ? "Saved, rebooting" : "Saved");
  if (reboot) app_request_reboot(800);
}

static void handle_scan() {
  int n = WiFi.scanNetworks(false, false);
  JsonDocument doc;
  JsonArray a = doc.to<JsonArray>();
  for (int i = 0; i < n && i < 30; ++i) {
    JsonObject o = a.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handle_update_done() {
  bool ok = !Update.hasError();
  server.sendHeader("Connection", "close");
  server.send(200, "text/plain", ok ? "Update OK, rebooting" : "Update FAILED");
  events.add("Firmware update %s", ok ? "applied, rebooting" : "failed");
  if (ok) app_request_reboot(800);
}

static void handle_update_upload() {
  if (!settings.web_pass.isEmpty() && !server.authenticate("admin", settings.web_pass.c_str())) return;
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    Serial.printf("[ota] start %s\r\n", up.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_END) {
    if (Update.end(true)) Serial.printf("[ota] done, %u bytes\r\n", up.totalSize);
    else Update.printError(Serial);
  }
}

// ------------------------------------------------------------- bench tester

static void handle_bench() {
  JsonDocument doc;
  bench_status_json(doc.to<JsonObject>());
  String out;
  serializeJson(doc, out);
  server.sendHeader("Cache-Control", "no-cache");
  server.send(200, "application/json", out);
}

// Samples as CSV, streamed in chunks (a long run is a few hundred KB).
static void stream_samples(uint32_t from, bool download) {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.sendHeader("Cache-Control", "no-cache");
  if (download) server.sendHeader("Content-Disposition", "attachment; filename=\"ups-bench-" + bench_run_label() + ".csv\"");
  server.send(200, "text/csv", "");
  String buf;
  buf.reserve(1600);
  if (download) { buf = bench::sample_csv_header(); buf += '\n'; }
  File f = LittleFS.open(BENCH_SAMPLES, "r");
  if (f) {
    f.seek(from * sizeof(bench::Sample));
    bench::Sample smp;
    char line[160];
    while (f.read((uint8_t*)&smp, sizeof smp) == sizeof smp) {
      bench::sample_csv(smp, line, sizeof line);
      buf += line;
      buf += '\n';
      if (buf.length() > 1400) { server.sendContent(buf); buf = ""; }
    }
    f.close();
  }
  if (buf.length()) server.sendContent(buf);
  server.sendContent("");
}

static void handle_bench_results() {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.sendHeader("Cache-Control", "no-cache");
  server.send(200, "application/json", "");
  String buf = "[";
  File f = LittleFS.open(BENCH_RESULTS, "r");
  bool first = true;
  if (f) {
    while (f.available()) {
      String l = f.readStringUntil('\n');
      l.trim();
      if (l.length() < 2) continue;
      if (!first) buf += ',';
      first = false;
      buf += l;
      if (buf.length() > 1400) { server.sendContent(buf); buf = ""; }
    }
    f.close();
  }
  buf += ']';
  server.sendContent(buf);
  server.sendContent("");
}

static void handle_bench_start() {
  if (!auth_ok()) return;
  bench::Config c = bench_saved_config();
  auto num = [&](const char* k, double dflt) { return server.hasArg(k) && server.arg(k).length() ? server.arg(k).toFloat() : dflt; };
  c.mode = server.arg("mode") == "to_death" ? bench::Mode::TO_DEATH : bench::Mode::TIMED;
  c.duration_s = (uint32_t)(num("duration_min", c.duration_s / 60.0) * 60);
  c.rest_s = (uint32_t)(num("rest_min", c.rest_s / 60.0) * 60);
  c.return_timeout_s = (uint32_t)(num("return_min", c.return_timeout_s / 60.0) * 60);
  c.max_ob_s = (uint32_t)(num("max_h", c.max_ob_s / 3600.0) * 3600);
  c.recharge_log_s = (uint32_t)(num("recharge_min", c.recharge_log_s / 60.0) * 60);
  c.sample_s = (uint32_t)num("sample_s", c.sample_s);
  c.min_start_charge = (int)num("min_charge", c.min_start_charge);
  if (c.sample_s < 2) c.sample_s = 2;
  if (c.sample_s > 60) c.sample_s = 60;
  if (c.return_timeout_s < 60) c.return_timeout_s = 60;
  if (c.max_ob_s < 60) c.max_ob_s = 60;
  if (c.max_ob_s > 48 * 3600) c.max_ob_s = 48 * 3600;
  if (c.mode == bench::Mode::TIMED && c.duration_s > c.max_ob_s) c.max_ob_s = c.duration_s;
  if (c.min_start_charge < 0) c.min_start_charge = 0;
  if (c.min_start_charge > 100) c.min_start_charge = 100;
  c.health_factor = num("health_factor", c.health_factor);
  if (!(c.health_factor >= 0)) c.health_factor = 0;
  if (c.health_factor > 100) c.health_factor = 100;
  String why;
  if (bench_start(c, why)) server.send(200, "text/plain", "started");
  else server.send(409, "text/plain", "Not started: " + why);
}

static bool captive_redirect() {
  if (!webUi.captive()) return false;
  String host = server.hostHeader();
  String ip = WiFi.softAPIP().toString();
  if (host == ip || host == app_host_name() || host == app_host_label() + ".local") return false;
  server.sendHeader("Location", "http://" + ip + "/config", true);
  server.send(302, "text/plain", "");
  return true;
}

void WebUi::begin() {
  server.on("/style.css", HTTP_GET, []() { send_progmem("text/css", PAGE_CSS); });
  server.on("/", HTTP_GET, []() { if (captive_redirect()) return; send_progmem("text/html", PAGE_INDEX); });
  server.on("/config", HTTP_GET, []() { if (!auth_ok()) return; send_progmem("text/html", PAGE_CONFIG); });
  server.on("/update", HTTP_GET, []() { if (!auth_ok()) return; send_progmem("text/html", PAGE_UPDATE); });
  server.on("/hid", HTTP_GET, []() { send_progmem("text/html", PAGE_HID); });
  server.on("/watcher", HTTP_GET, []() { send_progmem("text/html", PAGE_WATCHER); });
  server.on("/api/status", HTTP_GET, handle_status);
  server.on("/api/hid", HTTP_GET, handle_hid);
  server.on("/api/events", HTTP_GET, []() {
    JsonDocument doc;
    JsonArray a = doc.to<JsonArray>();
    for (int i = 0; i < events.count(); ++i) {
      const Event& e = events.newest(i);
      a.add(EventLog::format_time(e) + "  " + e.msg);
    }
    String out;
    serializeJson(doc, out);
    server.sendHeader("Cache-Control", "no-cache");
    server.send(200, "application/json", out);
  });
  server.on("/api/config", HTTP_GET, handle_config_get);
  server.on("/api/config", HTTP_POST, handle_config_post);
  server.on("/api/scan", HTTP_GET, handle_scan);
  server.on("/api/instcmd", HTTP_POST, []() {
    if (!auth_ok()) return;
    String c = server.arg("cmd");
    bool ok = upsHid.state().has_cmd(c.c_str()) && upsHid.instcmd(c.c_str());
    server.send(ok ? 200 : 500, "text/plain", ok ? "OK" : "failed");
  });
  server.on("/api/sim", HTTP_POST, []() {
    if (!auth_ok()) return;
    app_sim_set(server.arg("mode").c_str());
    server.send(200, "text/plain", "OK");
  });
  server.on("/api/reboot", HTTP_POST, []() {
    if (!auth_ok()) return;
    server.send(200, "text/plain", "rebooting");
    events.add("Reboot requested from web UI");
    app_request_reboot(500);
  });
  server.on("/api/poweroff", HTTP_POST, []() {
    if (!auth_ok()) return;
    if (app_request_power_off("web UI")) server.send(200, "text/plain", "Powering off; the screen goes dark in about 10 s");
    else server.send(409, "text/plain", "5 V input present; the IP5306 cannot cut power while USB-C is plugged in. Unplug first.");
  });
  server.on("/api/factory", HTTP_POST, []() {
    if (!auth_ok()) return;
    server.send(200, "text/plain", "erasing");
    app_factory_reset();
  });
  server.on("/bench", HTTP_GET, []() { send_progmem("text/html", PAGE_BENCH); });
  server.on("/api/coredump", HTTP_GET, []() {
    size_t addr = 0, size = 0;
    if (esp_core_dump_image_check() != ESP_OK || esp_core_dump_image_get(&addr, &size) != ESP_OK || !size) {
      server.send(404, "text/plain", "no core dump stored");
      return;
    }
    const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
    if (!part || addr < part->address) { server.send(500, "text/plain", "coredump partition not found"); return; }
    server.setContentLength(size);
    server.sendHeader("Content-Disposition", "attachment; filename=\"coredump.elf\"");
    server.send(200, "application/octet-stream", "");
    static uint8_t buf[1024];
    for (size_t off = 0; off < size; off += sizeof buf) {
      size_t n = size - off < sizeof buf ? size - off : sizeof buf;
      if (esp_partition_read(part, addr - part->address + off, buf, n) != ESP_OK) break;
      server.sendContent((const char*)buf, n);
    }
  });
  server.on("/api/coredump", HTTP_DELETE, []() {
    if (!auth_ok()) return;
    esp_core_dump_image_erase();
    events.add("Crash dump erased from the web UI");
    server.send(200, "text/plain", "erased");
  });
  server.on("/api/bench", HTTP_GET, handle_bench);
  server.on("/api/bench/samples", HTTP_GET, []() { stream_samples(server.arg("from").toInt(), false); });
  server.on("/api/bench/log.csv", HTTP_GET, []() { stream_samples(0, true); });
  server.on("/api/bench/results", HTTP_GET, handle_bench_results);
  server.on("/api/bench/start", HTTP_POST, handle_bench_start);
  server.on("/api/bench/abort", HTTP_POST, []() {
    if (!auth_ok()) return;
    bench_abort("aborted from the web UI");
    server.send(200, "text/plain", "aborting");
  });
  server.on("/api/bench/name", HTTP_POST, []() {
    if (!auth_ok()) return;
    String why;
    if (bench_set_name(server.arg("serial"), server.arg("name"), why)) server.send(200, "text/plain", "saved");
    else server.send(409, "text/plain", why);
  });
  server.on("/api/bench/defaults", HTTP_POST, []() {
    if (!auth_ok()) return;
    if (bench_active()) { server.send(409, "text/plain", "a bench test is running"); return; }
    bench_default_config();
    bench_reset();  // a finished run otherwise keeps showing its own settings
    server.send(200, "text/plain", "defaults restored");
  });
  server.on("/api/bench/clear", HTTP_POST, []() {
    if (!auth_ok()) return;
    if (bench_active()) { server.send(409, "text/plain", "a bench test is running"); return; }
    LittleFS.remove(BENCH_RESULTS);
    LittleFS.remove(BENCH_SAMPLES);
    LittleFS.remove(BENCH_META);
    bench_reset();
    events.add("Bench results cleared from the web UI");
    server.send(200, "text/plain", "cleared");
  });
  server.on("/api/bench/plug", HTTP_POST, []() {
    if (!auth_ok()) return;
    String why;
    if (bench_set_plug(server.arg("id").toInt() ? 1 : 0, server.arg("on").toInt() != 0, why)) server.send(200, "text/plain", "OK");
    else server.send(409, "text/plain", why);
  });
  server.on("/api/bench/plugs", HTTP_POST, []() {
    if (!auth_ok()) return;
    if (bench_active()) { server.send(409, "text/plain", "a bench test is running"); return; }
    settings.bench_in = server.arg("in"); settings.bench_in.trim();
    settings.bench_out = server.arg("out"); settings.bench_out.trim();
    settings.save();
    bench_apply_hosts();
    events.add("Bench plugs set: input %s, output %s", settings.bench_in.length() ? settings.bench_in.c_str() : "none",
               settings.bench_out.length() ? settings.bench_out.c_str() : "none");
    server.send(200, "text/plain", "saved");
  });
  server.on("/update", HTTP_POST, handle_update_done, handle_update_upload);
  // Captive-portal probes
  const char* probes[] = {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                          "/ncsi.txt", "/connecttest.txt", "/fwlink", "/success.txt", "/canonical.html"};
  for (auto p : probes) server.on(p, HTTP_GET, []() { if (!captive_redirect()) server.send(200, "text/plain", "ok"); });
  server.onNotFound([]() { if (!captive_redirect()) server.send(404, "text/plain", "not found"); });
  server.begin();
  Serial.println("[web] listening on 80");
}

void WebUi::set_captive(bool on) {
  captive_ = on;
  if (on && !dns_running) { dns.setErrorReplyCode(DNSReplyCode::NoError); dns.start(53, "*", WiFi.softAPIP()); dns_running = true; }
  if (!on && dns_running) { dns.stop(); dns_running = false; }
}

void WebUi::task() {
  if (dns_running) dns.processNextRequest();
  server.handleClient();
}
