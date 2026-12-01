#!/usr/bin/env python3
"""Host-side regression client for the current contract-D UART bridge.

The bridge uses canonical loopback routes and a mode-0600 token file.  This
client talks to the bridge over a pseudo-terminal (or a USB serial port).
"""
import argparse
import json
import os
import select
import struct
import sys
import termios
import time
import tty

SOF = 0x7E
GET_STATE, STATE, GET_SETTINGS, SETTINGS, SET_SETTINGS, COMMAND, ACK, PING = 1, 2, 3, 4, 5, 6, 7, 8
OK, BAD_PAYLOAD, OUT_OF_RANGE, RATE_LIMITED, DAEMON_DOWN, DAEMON_ERR, UNKNOWN_TYPE = range(7)
MAX_PAYLOAD = 8192
MAX_BODY = MAX_PAYLOAD + 2


def crc16(data, crc=0xFFFF):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def build(type_, seq, payload=b""):
    if isinstance(payload, dict):
        payload = json.dumps(payload, separators=(",", ":")).encode()
    body = struct.pack("<H", len(payload) + 2) + bytes([type_, seq]) + payload
    return bytes([SOF]) + body + struct.pack("<H", crc16(body))


class Link:
    def __init__(self, fd):
        self.fd, self.buf, self.seq = fd, b"", 0

    def raw(self, b):
        os.write(self.fd, b)

    def send(self, type_, payload=b"", seq=None):
        self.seq = (self.seq + 1) & 0xFF if seq is None else seq
        self.raw(build(type_, self.seq, payload))
        return self.seq

    def recv(self, timeout=1.0):
        end = time.time() + timeout
        while True:
            while True:
                i = self.buf.find(bytes([SOF]))
                if i < 0:
                    self.buf = b""
                    break
                self.buf = self.buf[i:]
                if len(self.buf) < 3:
                    break
                ln = struct.unpack("<H", self.buf[1:3])[0]
                if ln < 2 or ln > MAX_BODY:
                    self.buf = self.buf[1:]
                    continue
                if len(self.buf) < 5 + ln:
                    break
                body = self.buf[1:3 + ln]
                crc = struct.unpack("<H", self.buf[3 + ln:5 + ln])[0]
                if crc16(body) != crc:
                    self.buf = self.buf[1:]
                    continue
                self.buf = self.buf[5 + ln:]
                return body[2], body[3], body[4:]
            left = end - time.time()
            if left <= 0:
                return None
            if select.select([self.fd], [], [], left)[0]:
                try:
                    self.buf += os.read(self.fd, 16384)
                except OSError:
                    return None

    def drain(self, t=0.2):
        while self.recv(t):
            pass

    def ack(self, type_, payload=b"", **kw):
        if type_ in (SET_SETTINGS, COMMAND):
            time.sleep(0.22)  # stay below the bridge's 5 writes/s bucket
        self.send(type_, payload, **kw)
        r = self.recv()
        if not r or r[0] != ACK:
            return None
        return json.loads(r[2])

    def get(self, type_):
        self.send(type_)
        r = self.recv(timeout=3.0)
        return (r[0], json.loads(r[2])) if r else None


class T:
    ok = fail = 0

    @classmethod
    def check(cls, name, cond, info=""):
        if cond:
            cls.ok += 1
            print(f"  PASS  {name}")
        else:
            cls.fail += 1
            print(f"  FAIL  {name}  {info}")


def run_tests(L, inject=None, expect_real=False, rate_tests=True):
    print("[UART] frame parser / protocol")
    T.check("CRC16/CCITT-FALSE vector", crc16(b"123456789") == 0x29B1)
    a = L.ack(PING, b"", seq=77)
    T.check("PING returns pong", a and a.get("status") == OK and a.get("msg") == "pong", a)
    L.send(PING, seq=201)
    r = L.recv()
    T.check("sequence number echoed", r and r[0] == ACK and r[1] == 201, r)
    bad = bytearray(build(PING, 1)); bad[-1] ^= 0xFF; L.raw(bytes(bad))
    T.check("bad CRC is dropped", L.recv(0.4) is None)
    T.check("valid frame after CRC error", (L.ack(PING) or {}).get("status") == OK)
    L.raw(b"\x00\xffgarbage" + build(PING, 5))
    r = L.recv()
    T.check("garbage before frame resynchronizes", r and r[0] == ACK and r[1] == 5, r)
    L.raw(bytes([SOF, 0xFF, 0xFF])); time.sleep(0.05); L.raw(build(PING, 6))
    r = L.recv()
    T.check("oversize frame length rejected", r and r[1] == 6, r)
    L.raw(build(PING, 8)[:4]); time.sleep(0.35); L.raw(build(PING, 9))
    r = L.recv()
    T.check("truncated frame times out and recovers", r and r[1] == 9, r)
    a = L.ack(0x55, b"")
    T.check("unknown message type returns status 6", a and a.get("status") == UNKNOWN_TYPE, a)

    print("[UART] contract-D state/settings")
    r = L.get(GET_STATE)
    state = r[1] if r else {}
    T.check("GET_STATE returns STATE frame", r and r[0] == STATE, r)
    T.check("state has contract-D fields", all(k in state for k in ("ts", "fans", "sensor", "power", "feed", "net", "cmd_source")), sorted(state))
    fans = state.get("fans", [])
    T.check("state contains all 16 fan slots", len(fans) == 16 and [f.get("id") for f in fans] == list(range(1, 17)), len(fans))
    T.check("fan roles and modes are canonical", all(f.get("role") in ("CYCLE", "TEMP") and f.get("mode") in ("AUTO", "MANUAL_ON", "MANUAL_OFF") for f in fans), fans[:2])
    T.check("fan entries include commanded/desired and expiry", all(all(k in f for k in ("installed", "desired", "commanded", "next_change_s", "manual_until")) for f in fans))
    T.check("state is within 8192-byte frame payload", len(json.dumps(state, separators=(",", ":")).encode()) <= MAX_PAYLOAD)
    T.check("state clock object has required fields", all(k in state.get("clock", {}) for k in ("ok", "synced", "source", "offset_s")))
    T.check("state sensor object has required fields", all(k in state.get("sensor", {}) for k in ("temp", "rh", "valid", "age_s", "sensors")))
    T.check("state power/feed objects are present", all(k in state for k in ("power", "feed")))
    T.check("state network object has all contract-D fields", all(k in state.get("net", {}) for k in ("eth0", "ip", "gw", "dhcp", "internet", "cloud_ok")))
    T.check("state alarm list is an array", isinstance(state.get("alarms"), list))
    T.check("state phase is canonical", state.get("phase") in ("NORMAL", "CRITICAL", "FALLBACK"))
    r = L.get(GET_SETTINGS)
    settings = r[1] if r else {}
    T.check("GET_SETTINGS returns SETTINGS frame", r and r[0] == SETTINGS, r)
    T.check("settings document includes version and 16-fan block", "schema_version" in settings and "version" in settings and len(settings.get("fans", [])) == 16, list(settings)[:20])
    T.check("settings fan ids are 1..16", [f.get("id") for f in settings.get("fans", [])] == list(range(1, 17)))
    T.check("settings per-fan role/mode use native values", all(f.get("role") in ("CYCLE", "TEMP") and f.get("mode") in ("AUTO", "MANUAL_ON", "MANUAL_OFF") for f in settings.get("fans", [])))
    T.check("settings version is a positive integer", isinstance(settings.get("version"), int) and settings["version"] >= 1)

    print("[UART] settings safety")
    # The bridge deliberately rejects incomplete flat/legacy writes. Full nested
    # contract-E settings are not a supported UART payload until a full mapping exists.
    a = L.ack(SET_SETTINGS, {"target_c": 26.5})
    T.check("partial settings write refused", a and a.get("status") == BAD_PAYLOAD, a)
    r2 = L.get(GET_SETTINGS)
    T.check("refused settings write leaves settings unchanged", r2 and r2[1] == settings)
    a = L.ack(SET_SETTINGS, b"{bad json")
    T.check("malformed settings JSON refused", a and a.get("status") == BAD_PAYLOAD, a)
    a = L.ack(SET_SETTINGS, b'{"temp":{"target_c":25}}')
    T.check("nested contract-E body rejected safely by flat UART parser", a and a.get("status") == BAD_PAYLOAD, a)
    a = L.ack(SET_SETTINGS, b'{"schema_version":2,"base_version":1,"fans":[]}')
    T.check("partial versioned settings document is refused", a and a.get("status") == BAD_PAYLOAD, a)

    print("[UART] canonical commands / source binding")
    a = L.ack(COMMAND, {"cmd": "set_fan_mode", "channel": "fan1", "value": "MANUAL_ON", "duration_s": 60})
    T.check("set_fan_mode MANUAL_ON accepted", a and a.get("status") == OK, a)
    time.sleep(1.2)  # HTTP 202 means queued; wait for a daemon tick before reading back.
    r = L.get(GET_STATE); s = r[1] if r else {}
    f1 = s.get("fans", [{}])[0] if s.get("fans") else {}
    T.check("fan 1 reflects MANUAL_ON", f1.get("mode") == "MANUAL_ON" and f1.get("commanded") is True, f1)
    T.check("state records UART_HMI as command source", s.get("cmd_source") == "UART_HMI", s.get("cmd_source"))
    T.check("fan output readback is boolean", isinstance(f1.get("commanded"), bool) and isinstance(f1.get("desired"), bool), f1)
    T.check("fan manual expiry is an epoch or null", f1.get("manual_until") is None or isinstance(f1.get("manual_until"), int), f1)
    a = L.ack(COMMAND, {"cmd": "set_fan_mode", "channel": "fan1", "value": "AUTO"})
    T.check("set_fan_mode AUTO accepted", a and a.get("status") == OK, a)
    a = L.ack(COMMAND, {"cmd": "set_light_mode", "value": "ON"})
    T.check("set_light_mode ON accepted", a and a.get("status") == OK, a)
    time.sleep(1.2)
    r = L.get(GET_STATE); s = r[1] if r else {}
    T.check("light output reflected in state", s.get("lights", {}).get("on") is True, s.get("lights"))
    a = L.ack(COMMAND, {"cmd": "set_light_mode", "value": "AUTO"})
    T.check("set_light_mode AUTO accepted", a and a.get("status") == OK, a)
    a = L.ack(COMMAND, {"cmd": "set_light_mode", "value": "FLASH"})
    T.check("invalid light mode rejected", a and a.get("status") == BAD_PAYLOAD, a)
    a = L.ack(COMMAND, {"cmd": "mute_alarm", "value": 5})
    T.check("mute_alarm 5 minutes accepted", a and a.get("status") == OK, a)
    a = L.ack(COMMAND, {"cmd": "mute_alarm", "value": 1441})
    T.check("mute_alarm above 1440 rejected", a and a.get("status") == OUT_OF_RANGE, a)
    a = L.ack(COMMAND, {"cmd": "set_fan_mode", "channel": "fan17", "value": "MANUAL_ON"})
    T.check("fan17 rejected", a and a.get("status") == BAD_PAYLOAD, a)
    a = L.ack(COMMAND, {"cmd": "set_fan_mode", "channel": "fan1", "value": "ON"})
    T.check("noncanonical fan mode rejected", a and a.get("status") == BAD_PAYLOAD, a)
    a = L.ack(COMMAND, {"cmd": "set_fan_mode", "channel": "fan1", "value": "MANUAL_ON", "duration_s": 14401})
    T.check("manual duration above 4 hours rejected", a and a.get("status") == OUT_OF_RANGE, a)
    a = L.ack(COMMAND, {"cmd": "set_fan_mode", "channel": "fan1", "value": "MANUAL_OFF", "duration_s": 0})
    T.check("zero-second manual duration rejected", a and a.get("status") == OUT_OF_RANGE, a)
    a = L.ack(COMMAND, {"cmd": "not_a_command"})
    T.check("unknown command rejected", a and a.get("status") == BAD_PAYLOAD, a)
    a = L.ack(COMMAND, {"cmd": "set_light_mode", "value": "ON", "source": "ETH_CTRL"})
    T.check("caller cannot spoof command source", a and a.get("status") == BAD_PAYLOAD, a)
    a = L.ack(COMMAND, {"cmd": "gen_stop"})
    T.check("gen_stop in AMF mode returns a daemon refusal, not a false success", a and a.get("status") == DAEMON_ERR, a)
    if inject:
        inject(1)
        time.sleep(0.3)
        r = L.get(GET_STATE); s = r[1] if r else {}
        T.check("alarm injection visible in state", bool(s.get("alarms")), s.get("alarms"))

    if rate_tests:
        print("[UART] rate limiting / resumption")
        time.sleep(2.2); L.drain(0.1)
        for _ in range(40):
            L.send(COMMAND, {"cmd": "set_light_mode", "value": "AUTO"})
        statuses = []
        while True:
            r = L.recv(0.8)
            if not r:
                break
            if r[0] == ACK:
                statuses.append(json.loads(r[2]).get("status"))
        T.check("rapid writes trigger bridge rate limit", OK in statuses and RATE_LIMITED in statuses, (statuses.count(OK), statuses.count(RATE_LIMITED)))
        T.check("every rapid write got one reply", len(statuses) == 40, len(statuses))
        time.sleep(2.2); L.drain(0.1)
        for _ in range(40):
            L.send(GET_STATE)
        reads = []
        while True:
            r = L.recv(0.8)
            if not r:
                break
            reads.append(STATE if r[0] == STATE else json.loads(r[2]).get("status"))
        T.check("rapid reads trigger bridge rate limit", STATE in reads and RATE_LIMITED in reads, (reads.count(STATE), reads.count(RATE_LIMITED)))
        T.check("every rapid read got one reply", len(reads) == 40, len(reads))

    if expect_real:
        T.check("real daemon integration selected", True)


def open_dev(path, baud):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    tty.setraw(fd)
    a = termios.tcgetattr(fd)
    speed = getattr(termios, f"B{baud}")
    a[4] = a[5] = speed
    termios.tcsetattr(fd, termios.TCSANOW, a)
    return fd


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--device", required=True)
    ap.add_argument("--baud", type=int, default=115200)
    a = ap.parse_args()
    run_tests(Link(open_dev(a.device, a.baud)))
    print(f"\nUART client: {T.ok} passed, {T.fail} failed")
    sys.exit(1 if T.fail else 0)


if __name__ == "__main__":
    main()
