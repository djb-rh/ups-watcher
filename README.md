# UPS Watcher

A small, self-contained [NUT](https://networkupstools.org) server for APC UPSes,
running on an **M5Stack Core Basic** with the **M5Stack USB Module (MAX3421E)**.
Plug the UPS's USB data cable into the module, join the Watcher to Wi-Fi, and
anything that speaks the NUT protocol (Home Assistant's NUT integration, `upsc`,
`upsmon`, NUT-aware NAS boxes...) can read the UPS on port 3493. The Core's
screen shows the status at a glance and a web UI exposes everything else.

```
upsc ups@ups-watcher.local
battery.charge: 86
battery.runtime: 40764
input.voltage: 121.0
ups.load: 7
ups.model: Back-UPS RS 700G
ups.status: OL CHRG
...
```

## Install

The easiest way: open **https://djb-rh.github.io/ups-watcher/** in Chrome or
Edge, plug the Core Basic in over USB-C and click *Install*. Release images are
also under [Releases](https://github.com/djb-rh/ups-watcher/releases):
`ups-watcher-<ver>.bin` is the full image for offset 0, `-update.bin` the app
alone for the device's own *Update* page.

## Hardware

| Part | Notes |
|---|---|
| M5Stack Core Basic (v2.6/2.7, 16 MB flash) | ESP32, 320x240 LCD, 3 buttons, 110 mAh internal battery, IP5306 PMIC |
| M5Stack USB Module v1.2 (M020-V12) | MAX3421E USB host on the M-Bus SPI. **Set both DIP switches** (see below). The original module without switches is wired to G5/G35 and also works. |
| APC UPS with a USB data port | Tested with a Back-UPS RS 700G (VID 051D, PID 0002). Any APC/HID Power Device class UPS should enumerate; unknown models still get the standard usages. |
| Optional: M5Stack ENV III or ENV IV unit | Room temperature and humidity on Grove Port A (see below). |

### USB Module v1.2 DIP switches

Printed on the module PCB, next to the MAX3421 chip:

| Switch | CH1 | CH2 | CH3 | Use for the Core Basic |
|---|---|---|---|---|
| SS Select (chip select) | G13 | G5 | G0 | any; the firmware probes all three at boot |
| INT Select | G35 | G34 | – | **CH1 (G35)** by default; set *MAX3421E INT GPIO* to 34 in Settings if you use CH2 |

With both switches **off** the module is electrically absent and the Watcher
reports *USB Module not found*.

### Room sensor (optional)

Plug an **ENV III** (SHT30) or **ENV IV** (SHT40) unit into the red Grove
**Port A**. The Watcher finds it at start-up, or within about 5 seconds of
being plugged in later (no reboot needed), and forgets it about 15 seconds
after it is unplugged. The event log records both. While it answers:

- NUT serves `ambient.temperature` (degrees C) and `ambient.humidity` (%RH),
  the standard NUT names, so Home Assistant's NUT integration shows them as
  *Ambient temperature* and *Ambient humidity*. HA reads the list of
  variables only when the integration loads, so after adding a sensor to a
  Watcher that is already in HA, reload its NUT entry (Settings > Devices &
  services > Network UPS Tools > the entry's menu > Reload).
- The screen shows `Room 72.3 F / 22.4 C  45% RH` under the status line
  (when the Watcher is not on its own battery) and on the Watcher page; the
  web pages show it too.

Only the temperature/humidity chip is read; the pressure chip is ignored.
The Core runs warm (and so does a UPS), so keep the sensor at the end of its
cable rather than stuck to the case. Port A on the Core Basic is the internal
I2C bus (G21/G22), shared with the power chip; plugging in while running is
fine.

### Speaker whine

The Core Basic's speaker amplifier picks up supply ripple. A USB host that
services the MAX3421E every millisecond produces an audible 1 kHz whine; UPS
Watcher avoids it by not polling the UPS's interrupt endpoint and by masking
the MAX3421E frame interrupt whenever no transfer is in flight. Status is read
by polling feature reports every *poll interval* seconds (default 5) instead.

## First start

1. Flash (`pio run -e app -t upload`) or use a release `firmware.bin` via the web updater.
2. The screen shows **AP UPS-Watcher-XXXX**. Join that Wi-Fi network from a phone;
   the setup page opens (or browse to http://192.168.4.1).
3. Enter your Wi-Fi, optional NUT user/password, UPS name, and save. It reboots and
   joins your network as `ups-watcher.local`.

**Power:** the red side button is the ESP32 reset (one press reboots) and the
IP5306's key. Like a power bank, the IP5306 cannot switch off while anything is
plugged into the USB-C, so there is no way to power down while the UPS is
feeding it. Unplugged, the chip's own gesture is a **double-click** on the red
button. If that does nothing on your unit, use the firmware's power-off
instead: **hold B for 3 s**, or the **Power off** button on the Watcher web
page. That shortens the IP5306's light-load timer and puts the Core to sleep,
and the chip cuts the output about 10 s later. Once it is off, any press of the
red button (or plugging a cable in) starts it again, which is easy to mistake
for "it never turned off". Two other things make the screen go dark: the
backlight timeout (Settings, 300 s by default; any button wakes it), and the
110 mAh cell running out on battery, which takes only a few minutes with the
backlight and Wi-Fi on. The event log on the Watcher page records the cause
of every boot, so it tells these apart.

Buttons: **A** previous page, **B** backlight on/off, **C** next page. Pages:
overview, UPS details, event log, and the **Watcher** page (its own power
source and internal battery, Wi-Fi signal, IP, NUT clients, USB host, uptime,
clock, version). Holding **A + C** for 6 seconds forgets
the Wi-Fi settings and reopens the setup AP. Alarms (on battery, low battery,
UPS lost, Watcher on its own battery) wake the screen.

**Setting up over USB instead** (no phone needed): with the Core on a USB
cable,

```bash
~/.platformio/penv/bin/python tools/provision.py --port /dev/cu.usbserial-XXXX \
    --ssid YourWiFi --hostname e-shop-ups.example.com
```

asks for the Wi-Fi password at a hidden prompt, sends it only to the device,
waits for it to join and prints its IP and MAC. `--info` just reports the
unit. The hostname may be a plain name (`ups-watcher`, reached as
`ups-watcher.local`) or a full DNS name: then its first label is the DHCP and
mDNS name and the full name is what the screen header and web UI show (you
create the DNS record yourself). The screen header shows the name; the
Watcher page shows the IP.


## NUT clients

* **Home Assistant**: Settings → Integrations → *Network UPS Tools*, host
  `ups-watcher.local` (or the IP), port 3493, user/password if you set them.
* **`upsc`**: `upsc ups@ups-watcher.local`. The UPS name defaults to `ups`.
* **`upsmon`**: `MONITOR ups@ups-watcher.local 1 user pass secondary`.
  `LOGIN`, `PRIMARY`/`MASTER` are accepted; `FSD` is refused (the Watcher never
  tells the UPS to drop its load).

Supported: `LIST UPS/VAR/RW/CMD/ENUM/RANGE/CLIENT`, `GET VAR/TYPE/DESC/CMDDESC/
NUMLOGINS/UPSDESC`, `USERNAME`, `PASSWORD`, `LOGIN`, `LOGOUT`, `VER`, `NETVER`,
`PROTVER`, `HELP`, `INSTCMD` (beeper.*, test.battery.*), `SET VAR`
(battery.charge.low, battery.runtime.low, input.transfer.low/high,
input.sensitivity). `STARTTLS` answers `ERR FEATURE-NOT-CONFIGURED`.

`ups.status` follows usbhid-ups: `OL`, `OB`, `LB`, `CHRG`, `DISCHRG`, `RB`,
`OVER`, `TRIM`, `BOOST`, `OFF`, with `ALARM` prepended and `ups.alarm` set when
something is wrong.

### When the UPS or the power vanishes

* If the UPS disappears from USB (typically because it shut down), the Watcher
  keeps the last values, reports `ups.status` as `ALARM OFF` and sets
  `ups.alarm` to *Lost contact with UPS at HH:MM:SS*. In Settings you can choose
  NUT's default behaviour instead (`ERR DATA-STALE` on every read).
* The Core keeps running on its internal battery for a while after its own 5 V
  input dies (make sure the battery switch on the Core's base, if yours has
  one, is on; the Watcher page shows *0% - switch off?* when the IP5306 sees
  no cell to charge). That transition is logged (*WATCHER LOST 5V INPUT*), shown on
  screen, added to `ups.alarm`, and exported as `watcher.power` /
  `watcher.battery.charge` so a NUT client can tell "the UPS output died" from
  "the Watcher rebooted".
* **Wi-Fi joins the strongest access point for the SSID** (all-channel scan).
  Before 0.1.3 the Arduino default fast scan took the first AP answering on
  the lowest channel; with a weak AP there, a join after a reboot could take
  minutes or never happen.
* **The Core itself may reboot at the moment its 5 V input disappears.** The
  IP5306 power chip hands over from charger to boost converter when VIN goes
  away and its output sags for a few milliseconds; depending on the sag the
  ESP32 either browns out (logged as a brownout) or loses power entirely
  (logged as a cold start with the time of the last heartbeat). It then boots
  within seconds on the battery and keeps serving. Software cannot cure the
  sag; M5Unified already turns on "boost after VIN removed" and the Watcher
  adds "boost always on". If you need the Core to ride through, a 470 to
  1000 uF low-ESR capacitor across 5 V and GND on the M-Bus header does it.
  Either way the event log tells the story: *Boot: cold start, power was lost;
  last heartbeat ...* means the UPS output died (or someone pulled the cable),
  *Last run ended by esp_restart()* names a software restart.
* Events are kept in a ring buffer mirrored to flash, so the history survives a
  reboot: `/events` on the web UI, page 3 on the screen.

Extra variables beyond the NUT standard set: `watcher.power`,
`watcher.battery.charge`, `watcher.battery.status` (charging / full /
discharging), `watcher.uptime`, `watcher.ups.lastseen`,
`input.transfer.reason` (APC's last transfer cause).

## Bench testing a UPS

The **Bench** page runs a UPS on battery and judges it, using two Shelly
smart plugs on the same network (Gen1 or Gen2+, no password on their local
API):

* **Input plug**: wall outlet → UPS input. Switching it off is the power cut.
* **Output plug** (optional): UPS output → a test load (a lamp, a small
  heater on low). It measures the load in watts, and because it is powered by
  the UPS it drops off Wi-Fi when the UPS output dies and comes back when the
  output does. That is how the tester tells "the UPS came back" from "the
  UPS's USB came back but its outlets stayed dead".

**Power the Watcher from somewhere else**, not from the UPS under test, and
keep NUT clients away from it: they see a real power failure, and `upsmon`
will shut its host down at low battery.

Two kinds of test:

* **Timed**: run on battery for a set time, then restore wall power. A
  battery-health run: compare energy delivered (Wh), the voltage curve, the
  voltage drop at the transfer and the UPS's own runtime estimate between
  runs at the same load.
  The run also judges the battery: it FAILs as *BATTERY WEAK* if the charge
  fell at least 10 points and at least 3 times (a setting, 0 = off) faster
  than the UPS's own runtime estimate predicted. With almost no load the
  estimate ignores the inverter's own draw, so there the limit is 10 times.
  *OK* needs a run long enough that the UPS expected to use 10 points;
  anything shorter that shows no fast drop is "too short to judge". The
  charge is the UPS's own estimate, and these limits come from one real run
  and simulation, so treat a single WEAK as a reason to run it again.
* **Until it dies**: run until the UPS shuts down, keep wall power off for a
  set time, switch it back on, and check that the UPS reappears on USB *and*
  powers the load again within a timeout. A UPS that wakes up on USB but
  leaves its outlets off is a FAIL ("output stayed off").

Each run logs a sample every few seconds (charge, battery voltage, runtime
estimate, load, plug watts and volts) to flash; the page charts it live and
`/api/bench/log.csv` downloads it. The last 20 results are kept.

Every result records the UPS's model and serial number, and the Bench page lets
you name each serial (*Garage rack*); renaming one renames its past results. A
UPS that reports no usable serial (blank, very short, or one repeated
character) must be given a name before a test; that name lasts until it is
unplugged. If a UPS with a different serial turns up during a test the run ends
as an error. The serial identifies the UPS, not its battery. Plugging in a UPS
clears everything the previous one reported, so its values can't linger; NUT
clients get `DATA-STALE` until the first full read.

Safety: every cut, including the manual *Wall power off* button (10 minutes),
carries the plug's own flip-back timer (Shelly `toggle_after` / `timer`), set
past the longest the test can need. That timer lives in the plug's RAM: **it
is lost if the plug itself loses power**, so set the input plug to power up
*on* (Shelly's `initial_state`; a new Plug US Gen4 came set to *off*, which
leaves the UPS on battery after any blip in house power). Every way a test
can end sends "on", and the Watcher remembers across restarts that it owes
the plug an "on" until it has seen it on. If the plug comes back on by itself
during the rest period the tester does not cut it again. A test refuses to
start below a minimum charge (90% by default) and never stays on battery
longer than a set maximum (4 h by default).

Without an output plug only the USB connection is judged, so a UPS that wakes
up with its outlets off would **pass**.

The UPS's own self-tests are no substitute. The quick test lasts seconds; the
deep test (`test.battery.start.deep`) is marked experimental for Back-UPS RS
by NUT and has not been tried here. The Back-UPS RS 700G's HID descriptor has
no outlet collection, so no per-outlet switching was found over USB.

API: `GET /api/bench` (state, plugs, current result), `GET /api/bench/samples?from=N`
(CSV rows from N), `GET /api/bench/log.csv`, `GET /api/bench/results`;
`POST /api/bench/start` (`mode`=timed|to_death, `duration_min`, `rest_min`,
`return_min`, `max_h`, `recharge_min`, `sample_s`, `min_charge`,
`health_factor`),
`/api/bench/abort`, `/api/bench/clear`, `/api/bench/defaults`, `/api/bench/plug` (`id`=0 input|1 output, `on`=0|1),
`/api/bench/plugs` (`in`, `out` hosts), `/api/bench/name` (`serial`, empty
for a UPS without one, and `name`). The sequencer is `src/common/bench.cpp`
(plain C++, covered by `test/test_bench`), the plug client `src/app/shelly.cpp`.

## Home Assistant

Add each Watcher with Home Assistant's **Network UPS Tools** integration
(host = the Watcher's name, port 3493). `homeassistant/` has two generators
for what goes on top:

```bash
# phone alerts: on battery (after 15 s, so self-tests stay quiet), power back,
# low battery (critical), replace battery, overload, other alarms (e.g. lost
# contact with the UPS), the Watcher on its own battery and its power back,
# and a Watcher silent for 5 minutes
python3 homeassistant/make_automation.py mobile_app_your_phone e_shop_ups barnserver_ups
# -> POST /api/config/automation/config/ups_watcher_alerts

# dashboard: one section per UPS
python3 homeassistant/make_dashboard.py 'e_shop_ups=E-Shop UPS=e-shop-ups.example.com'
# -> websocket lovelace/config/save
```

The arguments are the NUT device's entity prefix (`sensor.<prefix>_status_data`).
Leave a bench tester out of both: its tests cut power on purpose.

**The Watcher's own power** reaches Home Assistant through the UPS's alarm
field: while the Core has no 5 V it appends `Watcher on internal battery (N%)`
to `ups.alarm` (and `ALARM` to `ups.status`), so the alarms sensor carries it.
The automation turns that into its own alert. The 110 mAh cell lasts only a
few minutes, so expect the "no data" alert soon after unless power comes back.
A Watcher that starts up with no 5 V logs `WATCHER STARTED ON ITS OWN BATTERY`
(a power loss while running logs `WATCHER LOST 5V INPUT`).

## Web UI

* `/` live status, all NUT variables, recent events, beeper / self-test buttons
* `/watcher` the device itself: 5 V input and internal battery (level, charging /
  full), Wi-Fi (SSID, signal, channel, addresses, MAC), NUT server and connected
  clients, USB host and UPS identity, chip / heap / flash / reset reason
* `/hid` the raw and parsed HID report descriptor and every polled report
* `/bench` the bench tester (see above)
* `/config` settings (Wi-Fi, NUT, display, time zone, simulator)
* `/update` firmware upload
* `/api/coredump` the ELF core dump a crash (or task watchdog) left in flash, if any; `DELETE` erases it. The boot event log names the task, PC and backtrace. Decode with `esp-coredump` and the matching `firmware.elf`.
* JSON: `/api/status`, `/api/hid`, `/api/config`, `/api/events`, `/api/bench`

Set a *Web UI password* in Settings to protect the configuration pages (user
`admin`). A **simulated UPS** can be enabled for testing NUT clients without a
real one (the simulator buttons on the settings page switch it between online,
on battery, low battery and lost).

## Building

PlatformIO with the pioarduino ESP32 platform (Arduino core 3.3.x):

```bash
pio run -e app -t upload          # the firmware
pio run -e probe -t upload        # hardware probe: dumps the HID descriptor and all reports
pio test -e native                # host-side tests for the parser, state and NUT protocol
tools/nutclient.py ups-watcher.local
tools/release.sh                  # dist/ images + site/ web installer
tools/publish_site.sh             # push site/ to the gh-pages branch
```

## How it works

* `hid_parser` parses the HID report descriptor into fields with collection
  paths, logical/physical ranges and units.
* `ups_hid_map` maps `UPS.PowerSummary.RemainingCapacity`-style paths to NUT
  variables the way NUT's `apc-hid.c` does, including status flags, APC vendor
  usages, string indexes, dates and unit exponents.
* `ups_hid` drives the TinyUSB host (M5Stack's MAX3421E port), fetches the
  descriptor itself (APC descriptors are bigger than the stack's 256-byte
  buffer), binds the map and polls the needed feature reports.
* `nut_protocol` is the upsd side of NUT protocol 1.3, independent of sockets
  and covered by the native tests; `nut_server` is the TCP front end.

### Vendored USB host library

`lib/M5-Max3421E-USBShield` is M5Stack's TinyUSB fork (MIT), copied from
upstream commit `29544f5` with fixes found while building TapeDeck (another
Core Basic + USB Module project). Each change is marked `TapeDeck patch` in
the source. Don't swap it back to the upstream git URL.

* **Lost INT edges** (`src/arduino/Adafruit_USBH_Host.cpp`): the wrapper masks
  the INT pin's GPIO interrupt around register access from other tasks, and
  INT is edge-triggered, so an edge in that window was lost and the host
  stalled, typically mid-enumeration after the device was re-plugged. The
  Watcher's frame-IRQ masking writes HIEN from `loop()`, so it was exposed.
  The interrupt task now waits on its semaphore with a 10 ms timeout and also
  runs the handler whenever the INT pin reads low.
* **Stale transfer state** (`hcd_max3421.c`, `reset_xfer_state()`): `busy_lock`,
  the SNDFIFO owner and endpoint states are cleared on every attach and detach,
  so a device that vanished mid-transfer can't block the next enumeration.
* **Bulk data toggle**: saved from HRSL after every NAKed or successful packet,
  not only at the end of a transfer (no effect on the UPS's control and
  interrupt transfers, kept so the copy matches TapeDeck's).
* **OUT NAK re-arm**: a NAKed OUT packet reloads the SNDFIFO before HXFR is
  relaunched, as the USB Host Shield 2.0 library does (MAX3421E erratum).

## License

MIT. The TinyUSB/M5Stack USB host library is MIT; M5Unified/M5GFX are MIT.
