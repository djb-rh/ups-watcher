// Optional room sensor (M5Stack ENV III / ENV IV) on the Core's Grove Port A,
// which on the Core Basic is the internal I2C bus (G21/G22, shared with the
// IP5306). Found by itself at boot or when plugged in later, forgotten when it
// stops answering; published as NUT ambient.temperature / ambient.humidity.
#pragma once
#include <Arduino.h>

void env_task();          // call from loop(): never blocks for more than ~2 ms
bool env_present();       // a sensor is answering
float env_temp_c();       // NAN until the first good reading
float env_rh();
const char* env_model();  // e.g. "ENV III (SHT30)"
String env_summary();     // "72.3 F / 22.4 C  45% RH", "" when absent
