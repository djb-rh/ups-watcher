#!/usr/bin/env python3
"""Prints the Lovelace config for the UPS dashboard. Usage:
  make_dashboard.py prefix=Title=host [prefix=Title=host ...]
e.g. e_shop_ups="E-Shop UPS"=e-shop-ups.donniebarnes.com  (prefix = NUT entity prefix)."""
import json, sys

def section(prefix, title, host):
    s = lambda k: f"sensor.{prefix}_{k}"
    return {"type": "grid", "cards": [
        {"type": "heading", "heading": title, "heading_style": "title", "icon": "mdi:battery-charging-high"},
        {"type": "tile", "entity": s("status"), "name": "Status", "grid_options": {"columns": 12}},
        {"type": "gauge", "entity": s("battery_charge"), "name": "Battery", "min": 0, "max": 100,
         "severity": {"green": 60, "yellow": 25, "red": 0}},
        {"type": "gauge", "entity": s("load"), "name": "Load", "min": 0, "max": 100,
         "severity": {"green": 0, "yellow": 70, "red": 90}},
        {"type": "entities", "state_color": True, "entities": [
            {"entity": s("battery_runtime"), "name": "Runtime on battery"},
            {"entity": s("input_voltage"), "name": "Input voltage"},
            {"entity": s("battery_voltage"), "name": "Battery voltage"},
            {"entity": s("alarms"), "name": "Alarms"},
            {"entity": s("voltage_transfer_reason"), "name": "Last transfer"},
            {"entity": s("self_test_result"), "name": "Self-test"},
            {"entity": s("status_data"), "name": "NUT status"},
        ]},
        {"type": "history-graph", "title": "Last 24 hours", "hours_to_show": 24,
         "entities": [{"entity": s("battery_charge"), "name": "Battery %"}, {"entity": s("load"), "name": "Load %"}]},
        {"type": "history-graph", "title": "Input voltage", "hours_to_show": 24, "entities": [{"entity": s("input_voltage"), "name": "Input"}]},
        {"type": "markdown", "content": f"[Open the UPS Watcher](http://{host}/) · NUT `ups@{host}`"},
    ]}

ups = [a.split("=", 2) for a in sys.argv[1:]]
config = {"title": "UPS", "views": [{
    "title": "UPS", "path": "ups", "type": "sections", "max_columns": 3,
    "sections": [section(p, t, h) for p, t, h in ups],
}]}
print(json.dumps(config, ensure_ascii=False))
