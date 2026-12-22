"""SDR -> Home Assistant bridge: decode the heater's frames from an rtl_tcp stream and publish
them over MQTT with HA discovery. Receive only.

    DIESEL_MQTT_USER=... DIESEL_MQTT_PASS=... PYTHONPATH=src:tools python3 -u tools/sdr_bridge.py \
        --sdr 192.168.1.159:1234 --mqtt 192.168.1.159:1883

Credentials come from the environment, never from this file.
"""
import argparse
import json
import os
import sys
import threading
import time

from diesel_combo_rf import live, messages
from mqtt_min import Publisher

BASE = "diesel_heater"
DEV = {"identifiers": ["diesel_combo_heater"], "name": "Diesel heater", "manufacturer": "GR-D8 / Chinese combo"}

SENSORS = [  # key, name, unit, device_class, icon
    ("fan_rpm", "Fan speed", "rpm", None, "mdi:fan"),
    ("temperature", "Temperature", "°C", "temperature", None),
    ("voltage", "Supply voltage", "V", "voltage", None),
    ("pa", "PA", None, None, "mdi:gauge"),
    ("remote_gear", "Remote gear", None, None, "mdi:numeric"),
]


def discovery(pub):
    for key, name, unit, dclass, icon in SENSORS:
        cfg = {"name": name, "unique_id": f"diesel_heater_{key}", "state_topic": f"{BASE}/{key}",
               "availability_topic": f"{BASE}/status", "device": DEV, "state_class": "measurement"}
        if unit:
            cfg["unit_of_measurement"] = unit
        if dclass:
            cfg["device_class"] = dclass
        if icon:
            cfg["icon"] = icon
        pub.publish(f"homeassistant/sensor/diesel_heater/{key}/config", json.dumps(cfg), retain=True)
    cfg = {"name": "Link", "unique_id": "diesel_heater_link", "state_topic": f"{BASE}/link",
           "payload_on": "ON", "payload_off": "OFF", "device_class": "connectivity", "device": DEV,
           "availability_topic": f"{BASE}/status"}
    pub.publish("homeassistant/binary_sensor/diesel_heater/link/config", json.dumps(cfg), retain=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdr", default="192.168.1.159:1234")
    ap.add_argument("--mqtt", default="192.168.1.159:1883")
    ap.add_argument("--gain", type=int, default=40, help="tenths of a dB")
    ap.add_argument("--link-timeout", type=float, default=10.0)
    a = ap.parse_args()
    sh, sp = a.sdr.split(":")
    mh, mp = a.mqtt.split(":")
    user, pw = os.environ.get("DIESEL_MQTT_USER"), os.environ.get("DIESEL_MQTT_PASS")
    while True:
        try:
            pub = Publisher(mh, int(mp), user, pw, will_topic=f"{BASE}/status")
            discovery(pub)
            pub.publish(f"{BASE}/status", "online", retain=True)
            last = {}
            state = {"t": time.time(), "link": None}

            def watchdog(pub=pub, state=state):
                while pub.alive:
                    time.sleep(2)
                    if state["link"] and time.time() - state["t"] > a.link_timeout:
                        state["link"] = False
                        try:
                            pub.publish(f"{BASE}/link", "OFF", retain=True)
                            print("bridge: link OFF (no frames)", flush=True)
                        except OSError:
                            return

            threading.Thread(target=watchdog, daemon=True).start()
            print("bridge: connected, waiting for frames", flush=True)
            for wall, f in live.frames(sh, int(sp), gain_tenths=a.gain):
                state["t"] = time.time()
                if state["link"] is not True:
                    state["link"] = True
                    pub.publish(f"{BASE}/link", "ON", retain=True)
                    print("bridge: link ON", flush=True)
                kind = messages.kind(f)
                out = {}
                if kind == "status":
                    s = messages.parse_status(f)
                    out = {"fan_rpm": s.fan_rpm, "temperature": s.temperature_c, "voltage": f"{s.voltage_v:.2f}",
                           "pa": s.pa}
                elif kind == "command":
                    code = messages.command_code(f)
                    if code:
                        out = {"remote_gear": code}
                for k, v in out.items():
                    if last.get(k) != v:
                        last[k] = v
                        pub.publish(f"{BASE}/{k}", str(v), retain=True)
        except (OSError, EOFError, ConnectionError) as e:
            print(f"bridge: {e!r}; retrying in 10 s", flush=True)
            try:
                pub.publish(f"{BASE}/link", "OFF", retain=True)
            except Exception:  # noqa: BLE001
                pass
            time.sleep(10)


if __name__ == "__main__":
    sys.exit(main())
