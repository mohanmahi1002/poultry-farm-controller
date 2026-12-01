#!/usr/bin/env python3
"""Loopback integration tests for ETH_CTRL auth, limits, and daemon token binding."""
import os, socket, subprocess, tempfile, threading, time, json, pathlib, signal

ROOT = pathlib.Path(__file__).resolve().parents[1]
BIN = ROOT / "eth_ctrl"
RO = "ro-test-key-" + "r" * 40
RW = "rw-test-key-" + "w" * 40
DT = "daemon-eth-token-" + "d" * 40


def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p


def recv_all(s):
    data = b""
    while True:
        b = s.recv(4096)
        if not b: break
        data += b
    return data


def request(port, method, path, key=None, body=None, source_ip="127.0.0.1"):
    b = body if isinstance(body, bytes) else (body or "").encode()
    lines = [f"{method} {path} HTTP/1.1", "Host: 127.0.0.1", "Connection: close", f"Content-Length: {len(b)}"]
    if key is not None: lines.append(f"X-API-Key: {key}")
    raw = ("\r\n".join(lines) + "\r\n\r\n").encode() + b
    with socket.socket() as s:
        s.settimeout(2); s.bind((source_ip, 0)); s.connect(("127.0.0.1", port))
        s.sendall(raw); data = recv_all(s)
    head, _, payload = data.partition(b"\r\n\r\n")
    code = int(head.split(b" ", 2)[1])
    return code, payload


class FakeDaemon:
    def __init__(self, port):
        self.port = port; self.seen = []; self.stop = False
        self.sock = socket.socket(); self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", port)); self.sock.listen(10); self.sock.settimeout(.2)
        self.thread = threading.Thread(target=self.run, daemon=True); self.thread.start()
    def run(self):
        while not self.stop:
            try: c, _ = self.sock.accept()
            except socket.timeout: continue
            except OSError: break
            with c:
                c.settimeout(2); raw = b""
                while b"\r\n\r\n" not in raw: raw += c.recv(4096)
                head, _, body = raw.partition(b"\r\n\r\n")
                h = head.decode("latin1"); length = 0
                for line in h.split("\r\n"):
                    if line.lower().startswith("content-length:"): length = int(line.split(":",1)[1])
                while len(body) < length: body += c.recv(4096)
                self.seen.append((h, body[:length]))
                out = b'{"ok":true,"role":"operator","fixture":true}'
                c.sendall(b"HTTP/1.0 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + str(len(out)).encode() + b"\r\nConnection: close\r\n\r\n" + out)
    def close(self): self.stop = True; self.sock.close(); self.thread.join(timeout=1)


def main():
    if not BIN.exists(): raise SystemExit("build eth_ctrl first: make eth_ctrl")
    ep, dp = free_port(), free_port(); daemon = FakeDaemon(dp); passed = 0
    with tempfile.TemporaryDirectory() as td:
        cfg = pathlib.Path(td)/"eth_ctrl.conf"
        cfg.write_text(f"bind=127.0.0.1\nport={ep}\ndaemon_port={dp}\nro_key={RO}\nrw_key={RW}\ndaemon_token_eth={DT}\n")
        cfg.chmod(0o600)
        proc = subprocess.Popen([str(BIN), "-c", str(cfg)], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        try:
            deadline=time.time()+3
            while time.time()<deadline:
                if proc.poll() is not None: raise RuntimeError(proc.stderr.read().decode())
                try:
                    if request(ep,"GET","/health")[0] == 200: break
                except OSError: time.sleep(.05)
            else: raise RuntimeError("ETH_CTRL did not start")
            tests=[]
            code, body=request(ep,"GET","/health"); tests.append(("health",code==200 and len(body)==32 and json.loads(body)["service"]=="ETH_CTRL"))
            code,_=request(ep,"GET","/api/state"); tests.append(("missing key rejected",code==401))
            code,_=request(ep,"GET","/api/state",RO); tests.append(("readonly state proxy",code==200 and any("X-Auth-Token: "+DT in h for h,_ in daemon.seen)))
            code,_=request(ep,"GET","/api/settings",RO); tests.append(("readonly settings proxy",code==200))
            code,_=request(ep,"POST","/api/command",RO,'{"cmd":"set_fan_mode","args":{}}'); tests.append(("readonly write blocked",code==403))
            code,_=request(ep,"POST","/api/command",RW,'{"cmd":"set_fan_mode","args":{"fan_id":1}}'); tests.append(("write key proxies command",code==200 and any("POST /api/command" in h for h,_ in daemon.seen)))
            n=len(daemon.seen); code,_=request(ep,"POST","/api/command",RW,'{"source":"ONLINE_WEB","cmd":"reset_power"}'); tests.append(("caller cannot choose source",code==400 and len(daemon.seen)==n))
            code,_=request(ep,"PUT","/api/settings",RW,b"x"*2049); tests.append(("oversize body rejected",code==413))
            bad_ok=True
            for _ in range(5):
                code,_=request(ep,"GET","/api/state","wrong-key",source_ip="127.0.0.2"); bad_ok = bad_ok and code==401
            code,_=request(ep,"GET","/api/state",RO,source_ip="127.0.0.2"); tests.append(("five bad keys trigger lockout",bad_ok and code==429))
            for name,ok in tests:
                print(("PASS" if ok else "FAIL")+" "+name)
                if ok: passed+=1
            print(f"RESULT: {passed}/{len(tests)} passed")
            return 0 if passed==len(tests) else 1
        finally:
            proc.send_signal(signal.SIGTERM)
            try: proc.wait(timeout=2)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
            daemon.close()

if __name__=="__main__": raise SystemExit(main())
