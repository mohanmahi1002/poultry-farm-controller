#!/usr/bin/env python3
"""Small contract-D loopback daemon fixture for hmi_bridge tests only.

It implements the current canonical endpoints and deliberately binds the test
credential to UART_HMI. It is not a production daemon or hardware simulator.
"""
import argparse
import json
import os
import stat
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import RLock

LOCK = RLock()
TOKEN = ""
STATE = {}
SETTINGS = {}
SEQ = 0


def reset_state():
    global STATE, SETTINGS, SEQ
    now = int(time.time())
    STATE = {
        "ts": now, "ts_ist": time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(now + 19800)),
        "clock": {"ok": True, "synced": True, "source": "system", "offset_s": 0},
        "sensor": {"temp": 25.0, "rh": 60.0, "valid": True, "age_s": 0,
                   "sensors": [{"name": "sim1", "temp": 25.0, "rh": 60.0, "valid": True}]},
        "target_c": 25.0, "stage": 4, "phase": "NORMAL",
        "fans": [{"id": i, "installed": i <= 4, "role": "TEMP", "mode": "AUTO",
                  "desired": i <= 4, "commanded": i <= 4, "next_change_s": None,
                  "manual_until": None} for i in range(1, 17)],
        "pad": {"on": False, "reason": "disabled"}, "heater": {"on": False},
        "lights": {"on": False, "mode": "AUTO"},
        "buzzer": {"on": False, "muted": False, "muted_until": None}, "alarm_relay": False,
        "power": {"source": "EB", "state": "normal", "last_transfer_ts": None},
        "feed": {"state": "idle", "last_start_ts": None, "last_stop_reason": None, "next_ts": None},
        "alarms": [], "net": {"eth0": None, "ip": None, "gw": None, "dhcp": None, "internet": None, "cloud_ok": None},
        "cmd_source": "LOCAL_AUTO", "settings_version": 1,
        "board": {"device_id": "hmi-test", "firmware": "fixture", "daemon": "fixture", "agent": None,
                  "uptime_s": 0, "free_mem_kb": None, "boot_count": 1},
    }
    SETTINGS = {
        "schema_version": 2, "version": 1, "base_version": 1, "revision": 1, "fan_count": 16,
        "target_c": 25.0, "cycle_on_s": 60, "cycle_off_s": 240,
        "use_age_curve": False, "curve": [], "light_prog": [],
        "fans": [{"id": i, "installed": i <= 4, "role": "TEMP", "mode": "AUTO", "group": 0, "offset_c": 0.0}
                 for i in range(1, 17)],
    }
    SEQ = 0


def read_token(path):
    st = os.stat(path)
    if not stat.S_ISREG(st.st_mode) or stat.S_IMODE(st.st_mode) != 0o600:
        raise ValueError("token file must be a regular 0600 file")
    value = open(path, "r", encoding="ascii").read().strip()
    if len(value) < 32:
        raise ValueError("test token must be at least 32 characters")
    return value


class Handler(BaseHTTPRequestHandler):
    server_version = "PoultryHMITestFixture/1"

    def log_message(self, *_):
        pass

    def send_json(self, code, obj):
        raw = json.dumps(obj, separators=(",", ":")).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def body(self):
        try:
            size = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            size = -1
        if size < 0 or size > 8192:
            raise ValueError("invalid or oversize request body")
        raw = self.rfile.read(size) if size else b"{}"
        return json.loads(raw.decode("utf-8"))

    def auth(self):
        return self.headers.get("X-Auth-Token", "") == TOKEN

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/api/health":
            return self.send_json(200, {"ok": True, "version": "fixture"})
        if path not in ("/api/state", "/api/settings"):
            return self.send_json(404, {"ok": False, "error": "not_found"})
        if not self.auth():
            return self.send_json(401, {"ok": False, "error": "unauthorized"})
        with LOCK:
            self.send_json(200, STATE if path == "/api/state" else SETTINGS)

    def do_PUT(self):
        if self.path.split("?", 1)[0] != "/api/settings":
            return self.send_json(404, {"ok": False, "error": "not_found"})
        if not self.auth():
            return self.send_json(401, {"ok": False, "error": "unauthorized"})
        return self.send_json(422, {"ok": False, "error": "invalid_settings", "msg": "fixture refuses settings writes"})

    def do_POST(self):
        path = self.path.split("?", 1)[0]
        if path == "/_test/alarm":
            d = self.body()
            with LOCK:
                STATE["alarms"] = [{"id": "test_alarm", "level": "WARNING", "state": "active",
                                    "since": int(time.time()), "acked": False, "text": "fixture alarm"}] if d.get("mask") else []
            return self.send_json(200, {"ok": True})
        if path != "/api/command":
            return self.send_json(404, {"ok": False, "error": "not_found"})
        if not self.auth():
            return self.send_json(401, {"ok": False, "error": "unauthorized"})
        try:
            d = self.body()
        except Exception:
            return self.send_json(400, {"ok": False, "error": "bad_json"})
        if not isinstance(d, dict) or "source" in d or not isinstance(d.get("cmd"), str):
            return self.send_json(400, {"ok": False, "error": "invalid_command"})
        cmd = d["cmd"]
        with LOCK:
            global SEQ
            SEQ += 1
            if cmd == "gen_stop":
                return self.send_json(409, {"ok": False, "error": "not_applicable_amf", "msg": "generator auto-start controller owns stop"})
            if cmd == "set_fan_mode":
                channel = d.get("channel", "")
                try:
                    idx = int(channel[3:])
                except (ValueError, TypeError):
                    return self.send_json(400, {"ok": False, "error": "invalid_command"})
                if not channel.startswith("fan") or not 1 <= idx <= 16 or d.get("value") not in ("AUTO", "MANUAL_ON", "MANUAL_OFF"):
                    return self.send_json(400, {"ok": False, "error": "invalid_command"})
                fan = STATE["fans"][idx - 1]
                fan["mode"] = d["value"]
                fan["desired"] = d["value"] == "MANUAL_ON" if d["value"] != "AUTO" else fan["installed"]
                fan["commanded"] = fan["desired"]
                fan["manual_until"] = int(time.time()) + int(d.get("duration_s", 14400)) if d["value"] != "AUTO" else None
            elif cmd == "set_light_mode":
                val = d.get("value")
                if val not in ("AUTO", "ON", "OFF"):
                    return self.send_json(400, {"ok": False, "error": "invalid_command"})
                STATE["lights"] = {"on": val == "ON", "mode": "AUTO" if val == "AUTO" else "MANUAL"}
            elif cmd == "mute_alarm":
                val = d.get("value")
                if not isinstance(val, (int, float)) or not 0 <= val <= 1440:
                    return self.send_json(400, {"ok": False, "error": "invalid_command"})
                STATE["buzzer"]["muted_until"] = int(time.time()) + int(val) * 60 if val else None
                STATE["buzzer"]["muted"] = bool(val)
            elif cmd == "ack_alarm":
                STATE["alarms"] = []
            elif cmd == "set_feeder":
                channel = d.get("channel")
                value = d.get("value")
                feeder_ids = ("main_feeder", "feed_line1", "feed_line2", "feed_line3", "feed_line4")
                if channel not in feeder_ids or value not in ("ON", "OFF"):
                    return self.send_json(400, {"ok": False, "error": "invalid_command"})
                STATE.setdefault("feeders", {"enabled": True, "items": [{"id": x, "name": n, "on": False} for x, n in zip(feeder_ids, ("Main feeder", "Feeder line 1", "Feeder line 2", "Feeder line 3", "Feeder line 4"))]})
                for item in STATE["feeders"]["items"]:
                    if item["id"] == channel:
                        item["on"] = value == "ON"
            elif cmd in ("gen_start", "reset_power", "sync_clock"):
                pass
            else:
                return self.send_json(400, {"ok": False, "error": "invalid_command"})
            STATE["cmd_source"] = "UART_HMI"
            sid = "HMI-%d" % SEQ
        return self.send_json(202, {"ok": True, "id": sid, "state": "queued", "source": "UART_HMI"})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--token-file", required=True)
    args = ap.parse_args()
    global TOKEN
    TOKEN = read_token(args.token_file)
    reset_state()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print("mock ready", flush=True)
    try:
        server.serve_forever(poll_interval=0.1)
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
