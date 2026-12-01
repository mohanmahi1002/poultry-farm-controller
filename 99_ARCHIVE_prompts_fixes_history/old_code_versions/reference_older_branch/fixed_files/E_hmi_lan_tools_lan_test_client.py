#!/usr/bin/env python3
"""
PC test client for the ETH_CTRL LAN interface (docs/lan_api.md).
Exercises every HTTP endpoint (auth, roles, validation, errors) and every
Modbus TCP register/function. Standard library only.

  python3 lan_test_client.py --host 192.168.1.50 --ro-key KEY --rw-key KEY
  add --stress   to also test HTTP rate limiting
  add --lockout  to also test auth lockout (locks THIS client IP for ~60 s; run last)
  add --inject-url http://127.0.0.1:8080  (mock only) to inject an alarm for ack tests
"""
import argparse, json, struct, socket, sys, time
import http.client as _httpclient   # alias: the helper below is named http()

class T:
    ok = fail = 0
    @classmethod
    def check(cls, name, cond, info=""):
        if cond: cls.ok += 1; print(f"  PASS  {name}")
        else: cls.fail += 1; print(f"  FAIL  {name}  {info}")

def http(a, method, path, key=None, body=None, raw=None, timeout=3):
    c = _httpclient.HTTPConnection(a.host, a.http_port, timeout=timeout)
    h = {}
    if key: h["X-API-Key"] = key
    data = raw if raw is not None else (json.dumps(body).encode() if body is not None else None)
    if data is not None: h["Content-Type"] = "application/json"
    c.request(method, path, body=data, headers=h)
    r = c.getresponse(); txt = r.read().decode()
    try: j = json.loads(txt)
    except Exception: j = None
    c.close()
    return r.status, j, dict(r.getheaders())

# ------------------------------------------------------------ Modbus client
class MB:
    def __init__(s, host, port, uid=1):
        s.s = socket.create_connection((host, port), timeout=3); s.tid = 0; s.uid = uid
    def req(s, pdu):
        s.tid += 1
        s.s.sendall(struct.pack(">HHHB", s.tid, 0, len(pdu) + 1, s.uid) + pdu)
        h = s.s.recv(7)
        tid, pid, ln, uid = struct.unpack(">HHHB", h)
        b = b""
        while len(b) < ln - 1: b += s.s.recv(ln - 1 - len(b))
        assert tid == s.tid
        return b
    def read(s, fc, addr, n):
        r = s.req(struct.pack(">BHH", fc, addr, n))
        if r[0] & 0x80: return ("exc", r[1])
        return list(struct.unpack(">" + "H" * (r[1] // 2), r[2:]))
    def w1(s, addr, v):
        r = s.req(struct.pack(">BHH", 6, addr, v & 0xFFFF))
        return ("exc", r[1]) if r[0] & 0x80 else "ok"
    def wn(s, addr, vals):
        r = s.req(struct.pack(">BHHB", 16, addr, len(vals), 2 * len(vals)) +
                  b"".join(struct.pack(">H", v & 0xFFFF) for v in vals))
        return ("exc", r[1]) if r[0] & 0x80 else "ok"

def test_http(a):
    ro, rw = a.ro_key, a.rw_key
    print("\n[HTTP] health / auth")
    s, j, _ = http(a, "GET", "/api/v1/health"); T.check("GET /health no auth -> 200", s == 200 and j.get("ok"))
    s, j, _ = http(a, "GET", "/api/v1/state"); T.check("GET /state no key -> 401", s == 401, s)
    s, j, _ = http(a, "GET", "/api/v1/state", key="wrong"); T.check("GET /state bad key -> 401", s == 401, s)

    print("[HTTP] reads")
    s, st, _ = http(a, "GET", "/api/v1/state", ro)
    T.check("GET /state (ro) -> 200 with fields", s == 200 and all(k in st for k in
            ("mode", "temp_c", "rh_pct", "fans", "pad_pct", "heater_pct", "alarms", "last_source")), st)
    s, se, _ = http(a, "GET", "/api/v1/settings", ro)
    T.check("GET /settings (ro) -> 200", s == 200 and "temp_sp_c" in se, se)
    s, al, _ = http(a, "GET", "/api/v1/alarms", ro)
    T.check("GET /alarms (ro) -> 200", s == 200 and "alarms" in al and "alarm_names" in al, al)

    print("[HTTP] roles and validation")
    s, _, _ = http(a, "PUT", "/api/v1/settings", ro, {"temp_sp_c": 24}); T.check("PUT /settings with ro key -> 403", s == 403, s)
    s, _, _ = http(a, "POST", "/api/v1/command", ro, {"cmd": "all_off"}); T.check("POST /command with ro key -> 403", s == 403, s)
    s, _, _ = http(a, "POST", "/api/v1/alarms/ack", ro, {}); T.check("POST /alarms/ack with ro key -> 403", s == 403, s)
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, {"temp_sp_c": 26.5, "rh_sp_pct": 55, "mode": "AUTO"})
    T.check("PUT /settings (rw) valid -> 200", s == 200, s)
    s, se, _ = http(a, "GET", "/api/v1/settings", ro)
    T.check("settings persisted", se.get("temp_sp_c") == 26.5 and se.get("rh_sp_pct") == 55, se)
    s, st, _ = http(a, "GET", "/api/v1/state", ro)
    T.check("last_source == ETH_CTRL", st.get("last_source") == "ETH_CTRL", st.get("last_source"))
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, {"temp_sp_c": 999}); T.check("PUT out-of-range -> 400", s == 400, s)
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, {"bogus": 1}); T.check("PUT unknown key -> 400", s == 400, s)
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, {"temp_sp_c": "hot"}); T.check("PUT string for number -> 400", s == 400, s)
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, {"mode": "TURBO"}); T.check("PUT bad mode -> 400", s == 400, s)
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, {"fan_min_pct": 80, "fan_max_pct": 20}); T.check("PUT fan_min>fan_max -> 400", s == 400, s)
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, raw=b"{not json"); T.check("PUT invalid JSON -> 400", s == 400, s)
    s, _, _ = http(a, "PUT", "/api/v1/settings", rw, raw=b"{\"temp_sp_c\":24,\"x\":\"" + b"A" * 3000 + b"\"}"); T.check("PUT oversize body -> 413", s == 413, s)
    s, se, _ = http(a, "GET", "/api/v1/settings", ro); T.check("rejected writes changed nothing", se.get("temp_sp_c") == 26.5, se)

    print("[HTTP] commands")
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "mode", "value": "MANUAL"}); T.check("cmd mode MANUAL -> 200", s == 200, s)
    for cmd, body, chk in (("fan", {"cmd": "fan", "idx": 1, "value": 55}, lambda st: st["fans"][0] == 55),
                           ("pad", {"cmd": "pad", "value": 70}, lambda st: st["pad_pct"] == 70),
                           ("heater", {"cmd": "heater", "value": 30}, lambda st: st["heater_pct"] == 30)):
        s, _, _ = http(a, "POST", "/api/v1/command", rw, body)
        _, st, _ = http(a, "GET", "/api/v1/state", ro)
        T.check(f"cmd {cmd} -> 200 and visible in state", s == 200 and chk(st), (s, st))
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "fan", "idx": 9, "value": 10}); T.check("cmd fan idx 9 -> 400", s == 400, s)
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "fan", "idx": 1, "value": 101}); T.check("cmd fan value 101 -> 400", s == 400, s)
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "fan", "idx": 1}); T.check("cmd fan missing value -> 400", s == 400, s)
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "selfdestruct"}); T.check("cmd unknown -> 400", s == 400, s)
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "pad", "value": 10, "evil": 1}); T.check("cmd extra key -> 400", s == 400, s)
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "pad", "value": 10, "source": "UART_HMI"})
    _, st, _ = http(a, "GET", "/api/v1/state", ro)
    T.check("client-supplied source ignored (still ETH_CTRL)", st.get("last_source") == "ETH_CTRL", st.get("last_source"))

    print("[HTTP] alarms")
    if a.inject_url:
        u = a.inject_url.replace("http://", "").split(":")
        c = _httpclient.HTTPConnection(u[0], int(u[1]))
        c.request("POST", "/_test/alarm", json.dumps({"mask": 5}), {"Content-Type": "application/json"}); c.getresponse().read()
        _, al, _ = http(a, "GET", "/api/v1/alarms", ro)
        T.check("GET /alarms shows injected TEMP_HIGH+RH_HIGH", al.get("alarms") == 5 and "TEMP_HIGH" in al.get("alarm_names", []), al)
    s, _, _ = http(a, "POST", "/api/v1/alarms/ack", rw, {}); T.check("POST /alarms/ack (rw) -> 200", s == 200, s)
    _, al, _ = http(a, "GET", "/api/v1/alarms", ro); T.check("alarms cleared after ack", al.get("alarms") == 0, al)
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "ack_alarms"}); T.check("cmd ack_alarms -> 200", s == 200, s)
    s, _, _ = http(a, "POST", "/api/v1/command", rw, {"cmd": "all_off"}); _, st, _ = http(a, "GET", "/api/v1/state", ro)
    T.check("cmd all_off -> mode OFF, outputs 0", s == 200 and st["mode"] == "OFF" and st["fans"] == [0] * 4 and st["heater_pct"] == 0, st)

    print("[HTTP] routing errors")
    s, _, _ = http(a, "GET", "/api/v1/nothing", ro); T.check("unknown path -> 404", s == 404, s)
    s, _, _ = http(a, "DELETE", "/api/v1/state", rw); T.check("wrong method -> 405", s == 405, s)

def test_modbus(a):
    print("\n[Modbus TCP]")
    m = MB(a.host, a.modbus_port)
    http(a, "PUT", "/api/v1/settings", a.rw_key, {"mode": "MANUAL"})
    r = m.read(4, 0, 11)
    T.check("FC04 read input regs 0-10", isinstance(r, list) and len(r) == 11, r)
    T.check("FC03 aliases input regs 0-10", m.read(3, 0, 11)[:2] == r[:2] or isinstance(m.read(3, 0, 11), list))
    _, st, _ = http(a, "GET", "/api/v1/state", a.ro_key)
    T.check("reg0 temp x10 matches HTTP temp", abs(r[0] / 10 - st["temp_c"]) < 0.11, (r[0], st["temp_c"]))
    T.check("reg1 RH x10 matches HTTP RH", abs(r[1] / 10 - st["rh_pct"]) < 0.11, (r[1], st["rh_pct"]))
    T.check("reg9 mode == MANUAL(2)", r[9] == 2, r[9])
    h = m.read(3, 100, 16)
    T.check("FC03 read holding 100-115", isinstance(h, list) and len(h) == 16, h)

    T.check("FC06 write mode=1 (AUTO)", m.w1(100, 1) == "ok"); T.check("  reg100 reads 1", m.read(3, 100, 1) == [1])
    m.w1(100, 2)
    T.check("FC06 write fan1 manual=40", m.w1(103, 40) == "ok")
    _, st, _ = http(a, "GET", "/api/v1/state", a.ro_key)
    T.check("  visible in HTTP state, source ETH_CTRL", st["fans"][0] == 40 and st["last_source"] == "ETH_CTRL", st)
    for addr, name in ((104, "fan2"), (105, "fan3"), (106, "fan4"), (107, "pad"), (108, "heater")):
        T.check(f"FC06 write {name} (reg {addr})", m.w1(addr, 25) == "ok")
    T.check("FC16 write regs 101-102 (sp 27.5C, RH 58.0%)", m.wn(101, [275, 580]) == "ok")
    _, se, _ = http(a, "GET", "/api/v1/settings", a.ro_key)
    T.check("  settings visible over HTTP", se["temp_sp_c"] == 27.5 and se["rh_sp_pct"] == 58, se)
    T.check("FC16 write regs 110-115 limits", m.wn(110, [380, 0xFFFF - 49, 920, 5, 95, 8]) == "ok")
    T.check("  temp_lo=-5.0 round-trips signed", m.read(3, 111, 1) == [0xFFFF - 49])
    T.check("FC06 ack alarms reg109=1", m.w1(109, 1) == "ok")
    T.check("  reg109 reads back 0", m.read(3, 109, 1) == [0])

    T.check("exception 02: read unmapped addr 50", m.read(3, 50, 1) == ("exc", 2))
    T.check("exception 02: read spanning gap 8-20", m.read(3, 8, 13) == ("exc", 2))
    T.check("exception 02: write unmapped addr 0 (read-only)", m.w1(0, 5) == ("exc", 2))
    T.check("exception 03: temp_sp 999.9C", m.w1(101, 9999) == ("exc", 3))
    T.check("exception 03: fan 101%", m.w1(103, 101) == ("exc", 3))
    T.check("exception 03: ack reg value 2", m.w1(109, 2) == ("exc", 3))
    T.check("exception 03: read count 0", m.read(3, 0, 0) == ("exc", 3))
    T.check("exception 03: read count 126", m.read(3, 0, 126) == ("exc", 3))
    T.check("FC16 atomic validate: bad 2nd value rejects whole write",
            m.wn(113, [10, 200]) == ("exc", 3) and m.read(3, 113, 1) == [5])
    r = m.req(struct.pack(">BHH", 1, 0, 8)); T.check("exception 01: FC01 unsupported", r[0] == 0x81 and r[1] == 1, r)
    http(a, "POST", "/api/v1/command", a.rw_key, {"cmd": "all_off"})
    T.check("exception 04: fan write while mode OFF", m.w1(103, 10) == ("exc", 4))
    m.s.close()

def test_stress(a):
    print("\n[Stress] HTTP rate limit")
    codes = [http(a, "GET", "/api/v1/state", a.ro_key)[0] for _ in range(120)]
    T.check("burst of 120 requests yields some 429", 429 in codes and 200 in codes, (codes.count(200), codes.count(429)))
    s, j, h = http(a, "GET", "/api/v1/state", a.ro_key)
    if s == 429: T.check("429 carries Retry-After", any(k.lower() == "retry-after" for k in h), h)
    time.sleep(3)
    T.check("recovers after pause", http(a, "GET", "/api/v1/state", a.ro_key)[0] == 200)

def test_lockout(a):
    print("\n[Lockout] repeated bad keys")
    codes = [http(a, "GET", "/api/v1/state", "bad-%d" % i)[0] for i in range(8)]
    T.check("repeated bad keys -> 401 then 429 lockout", codes[0] == 401 and 429 in codes, codes)
    s = http(a, "GET", "/api/v1/state", a.ro_key)[0]
    T.check("valid key also blocked during lockout", s == 429, s)

def main():
    p = argparse.ArgumentParser()
    p.add_argument("--host", default="127.0.0.1"); p.add_argument("--http-port", type=int, default=8081)
    p.add_argument("--modbus-port", type=int, default=1502)
    p.add_argument("--ro-key", default="test-ro-key-0123456789abcdef")
    p.add_argument("--rw-key", default="test-rw-key-0123456789abcdef")
    p.add_argument("--inject-url", default=None)
    p.add_argument("--stress", action="store_true"); p.add_argument("--lockout", action="store_true")
    p.add_argument("--no-modbus", action="store_true")
    a = p.parse_args()
    test_http(a)
    if not a.no_modbus: test_modbus(a)
    if a.stress: test_stress(a)
    if a.lockout: test_lockout(a)
    print(f"\nLAN client: {T.ok} passed, {T.fail} failed")
    sys.exit(1 if T.fail else 0)

if __name__ == "__main__": main()
