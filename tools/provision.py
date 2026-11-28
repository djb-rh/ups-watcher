#!/usr/bin/env python3
"""Set up a UPS Watcher over its USB cable: Wi-Fi, hostname, NUT UPS name.

  tools/provision.py --port /dev/cu.usbserial-XXXX --ssid Compound \\
      --hostname e-shop-ups.donniebarnes.com [--ups-name ups]

The Wi-Fi password is asked for at a hidden prompt and goes only to the
device. --info just prints what the unit reports. Needs pyserial (it comes
with PlatformIO: ~/.platformio/penv/bin/python tools/provision.py ...).
"""
import argparse, getpass, json, sys, time
import serial

def open_port(port):
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, 115200, 0.2
    s.dtr = s.rts = False          # don't pulse EN: keep the running firmware running
    s.open()
    time.sleep(0.3)
    s.reset_input_buffer()
    return s

def ask(s, cmd, want, timeout=6.0):
    s.write((cmd + "\n").encode())
    end = time.time() + timeout
    while time.time() < end:
        line = s.readline().decode(errors="replace").strip()
        if line.startswith(want) or line.startswith("UPSW-ERR"):
            return line
    return None

def info(s):
    r = ask(s, "UPSW-INFO", "UPSW-INFO ")
    if not r or not r.startswith("UPSW-INFO "):
        sys.exit("no answer: is this a UPS Watcher with USB setup support (0.2 or later), and is nothing else using the port?")
    return json.loads(r[len("UPSW-INFO "):])

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True)
    ap.add_argument("--ssid")
    ap.add_argument("--hostname")
    ap.add_argument("--ups-name")
    ap.add_argument("--info", action="store_true")
    a = ap.parse_args()
    s = open_port(a.port)
    before = info(s)
    print("unit:", json.dumps(before))
    if a.info:
        return
    cfg = {}
    if a.ssid:
        cfg["wifi_ssid"] = a.ssid
        cfg["wifi_pass"] = getpass.getpass(f"Wi-Fi password for {a.ssid}: ")
    if a.hostname: cfg["hostname"] = a.hostname
    if a.ups_name: cfg["ups_name"] = a.ups_name
    if not cfg:
        sys.exit("nothing to set (give --ssid, --hostname or --ups-name)")
    r = ask(s, "UPSW-SET " + json.dumps(cfg), "UPSW-OK")
    cfg.pop("wifi_pass", None)
    if not r or not r.startswith("UPSW-OK"):
        sys.exit(f"not saved: {r}")
    print("saved:", r[8:], "- rebooting, waiting for Wi-Fi...")
    s.close()
    time.sleep(4)
    s = open_port(a.port)
    for _ in range(30):
        try:
            u = info(s)
        except SystemExit:
            u = {}
        if u.get("connected"):
            print(f"joined {u['ssid']} as {u['hostname']}, IP {u['ip']}, MAC {u['mac']}")
            return
        time.sleep(2)
    sys.exit("saved, but it has not joined Wi-Fi within a minute: check the password (run again) or the screen")

if __name__ == "__main__":
    main()
