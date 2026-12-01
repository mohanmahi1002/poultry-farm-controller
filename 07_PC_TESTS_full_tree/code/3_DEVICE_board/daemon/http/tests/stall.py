#!/usr/bin/env python3
"""Open N half-finished HTTP requests and hold them. Prints one line per
connection: closed_after=<s> or still_open. Usage: stall.py PORT N HOLD_S"""
import select, socket, sys, time
port, n, hold = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3])
socks = []
for _ in range(n):
    s = socket.create_connection(("127.0.0.1", port))
    s.sendall(b"GET /api/status HTTP/1.1\r\nHost: x\r\nX-Slow: ")
    socks.append((s, time.time()))
res = {}
end = time.time() + hold
while time.time() < end and len(res) < n:
    r, _, _ = select.select([s for s, _ in socks], [], [], 0.2)
    for s in r:
        try:
            d = s.recv(1024)
        except OSError:
            d = b""
        if d == b"":
            res[s] = time.time()
for s, t0 in socks:
    print("closed_after=%.1f" % (res[s] - t0) if s in res else "still_open", flush=True)
