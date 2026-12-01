#!/usr/bin/env python3
"""Build and test hmi_bridge on a PTY, first with a contract fixture, then
against the real poultryd --sim engine. No physical UART or board is touched.
"""
import argparse
import http.client
import json
import os
import pty
import socket
import stat
import subprocess
import sys
import tempfile
import time
import tty
from pathlib import Path

HERE = Path(__file__).resolve().parent
HMI_DIR = HERE.parent / "hmi"
BOARD_DIR = HERE.parents[1]
DAEMON_DIR = BOARD_DIR / "daemon"
SIM_DIR = DAEMON_DIR / "main" / "sim"
sys.path.insert(0, str(HERE))
import hmi_test_client as H


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def make_token(path):
    token = "hmi-test-token-0123456789-abcdef"  # test only, never installed
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w", encoding="ascii") as f:
        f.write(token + "\n")
    os.chmod(path, 0o600)
    if stat.S_IMODE(os.stat(path).st_mode) != 0o600:
        raise RuntimeError("could not create mode-0600 token fixture")
    return token


def wait_http(port, proc, what, timeout=8):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if proc.poll() is not None:
            raise RuntimeError(f"{what} exited early ({proc.returncode})")
        try:
            c = http.client.HTTPConnection("127.0.0.1", port, timeout=0.5)
            c.request("GET", "/api/health")
            r = c.getresponse(); r.read(); c.close()
            if r.status == 200:
                return
        except OSError:
            pass
        time.sleep(0.1)
    raise RuntimeError(f"{what} did not start on port {port}")


def start_bridge(port, token_file):
    master, slave = pty.openpty()
    tty.setraw(master); tty.setraw(slave)
    env = dict(os.environ, HMI_ALLOW_ANY="1")
    proc = subprocess.Popen([str(HMI_DIR / "hmi_bridge"), "-d", os.ttyname(slave),
                             "-k", str(token_file), "-p", str(port), "-v"],
                            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.35)
    if proc.poll() is not None:
        os.close(master); os.close(slave)
        raise RuntimeError(f"hmi_bridge exited during startup ({proc.returncode})")
    return proc, master, slave, H.Link(master)


def stop_group(*items):
    for proc in items:
        if proc and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill(); proc.wait(timeout=5)


def inject_alarm(port, mask):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
    c.request("POST", "/_test/alarm", json.dumps({"mask": mask}), {"Content-Type": "application/json"})
    r = c.getresponse(); r.read(); c.close()
    if r.status != 200:
        raise RuntimeError(f"fixture alarm injection failed: HTTP {r.status}")


def run_mock(token_file):
    port = free_port()
    mock = subprocess.Popen([sys.executable, str(HERE / "mock_daemon.py"), "--port", str(port),
                             "--token-file", str(token_file)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        line = mock.stdout.readline().decode("utf-8", "replace").strip()
        if line != "mock ready":
            raise RuntimeError(f"mock daemon did not start: {line}; {mock.stderr.read().decode(errors='replace')}")
        bridge, master, slave, link = start_bridge(port, token_file)
        try:
            H.T.ok = H.T.fail = 0
            H.run_tests(link, lambda mask: inject_alarm(port, mask), expect_real=False, rate_tests=True)
            print(f"\nUART mock: {H.T.ok} passed, {H.T.fail} failed")
            return H.T.ok, H.T.fail
        finally:
            stop_group(bridge)
            os.close(master); os.close(slave)
    finally:
        stop_group(mock)


def run_real_sim(token_file):
    if not (SIM_DIR / "io_map.json").is_file() or not (SIM_DIR / "vsensor_ramp.json").is_file():
        raise RuntimeError("daemon simulation fixture files are missing")
    make_cmd = ["make", "-C", str(BOARD_DIR), "-f", "daemon/main/main.mk", "sim"]
    subprocess.run(make_cmd, check=True)
    daemon_bin = BOARD_DIR / "poultryd"
    if not daemon_bin.is_file():
        raise RuntimeError("make reported success but poultryd is missing")
    port = free_port()
    with tempfile.TemporaryDirectory(prefix="hmi-real-sim-") as td:
        data_dir = Path(td) / "data"
        config = {
            "data_dir": str(data_dir),
            "http": {"bind": "127.0.0.1", "port": port,
                     "token_cloud": "cloud-test-token-0123456789",
                     "token_hmi": Path(token_file).read_text(encoding="ascii").strip(),
                     "token_eth": "eth-test-token-0123456789"},
            "io": {"map": str(SIM_DIR / "io_map.json")},
            "sim": {"script": str(SIM_DIR / "vsensor_ramp.json")},
            "sensors": {"control": "sim1", "max_age_s": 30},
            "tz_offset_min": 330,
        }
        cfg = Path(td) / "daemon.json"
        cfg.write_text(json.dumps(config), encoding="utf-8")
        daemon = subprocess.Popen([str(daemon_bin), "--sim", "--foreground", "--config", str(cfg)],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        try:
            wait_http(port, daemon, "poultryd --sim")
            # Configure the fixture to expose all 16 fan channels before exercising the bridge.
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
            auth = {"X-Auth-Token": config["http"]["token_cloud"]}
            conn.request("GET", "/api/settings", headers=auth)
            get_response = conn.getresponse(); current = json.loads(get_response.read().decode()); conn.close()
            if get_response.status != 200:
                raise RuntimeError("could not read settings from real daemon simulation")
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
            payload = json.dumps({"base_version": current["version"], "fan_count": 16})
            conn.request("PUT", "/api/settings", payload, {**auth, "Content-Type": "application/json"})
            put_response = conn.getresponse(); put_body = put_response.read(); conn.close()
            if put_response.status != 200:
                raise RuntimeError("could not configure 16 simulated fans: HTTP %d %s" % (put_response.status, put_body[:200]))
            bridge, master, slave, link = start_bridge(port, token_file)
            try:
                H.T.ok = H.T.fail = 0
                H.run_tests(link, inject=None, expect_real=True, rate_tests=False)
                print(f"\nUART real-daemon simulation: {H.T.ok} passed, {H.T.fail} failed")
                return H.T.ok, H.T.fail
            finally:
                stop_group(bridge)
                os.close(master); os.close(slave)
        finally:
            stop_group(daemon)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--skip-real-sim", action="store_true", help="run only the contract fixture")
    args = ap.parse_args()
    HMI_DIR.mkdir(exist_ok=True)
    subprocess.run(["make", "-C", str(HMI_DIR), "clean", "all"], check=True)
    with tempfile.TemporaryDirectory(prefix="hmi-selftest-") as td:
        token_file = Path(td) / "token_hmi"
        make_token(token_file)
        mock_ok, mock_fail = run_mock(token_file)
        real_ok = real_fail = 0
        if not args.skip_real_sim:
            real_ok, real_fail = run_real_sim(token_file)
        print("\nSUMMARY: mock %d PASS / %d FAIL; real daemon sim %d PASS / %d FAIL" %
              (mock_ok, mock_fail, real_ok, real_fail))
        sys.exit(1 if mock_fail or real_fail else 0)


if __name__ == "__main__":
    main()
