#!/usr/bin/env python3
"""Fix 6b integration test: the REAL agent binary against the REAL daemon (poultryd --sim) and a tiny fake of code.gs.
   Run from anywhere:  python3 agent_real_it.py   (needs: gcc, make, curl, wget, python3; builds poultryd and the agent itself)
   Every line prints PASS or FAIL; exit code 1 if any FAIL."""
import json, os, shutil, subprocess, sys, tempfile, threading, time, urllib.request, socket
from http.server import BaseHTTPRequestHandler, HTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD_ROOT = os.path.abspath(os.path.join(HERE, '..'))
DAEMON = os.path.join(BOARD_ROOT, 'daemon')
AGENT_DIR = os.path.join(HERE, "agent")
def lan_ip():
    sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
    try:
        sock.connect(('198.51.100.1',80)); ip=sock.getsockname()[0]
        if not (ip.startswith('10.') or ip.startswith('192.168.') or (ip.startswith('172.') and 16 <= int(ip.split('.')[1]) <= 31)):
            raise RuntimeError('test host did not get an RFC1918 IPv4 address')
        return ip
    finally: sock.close()
LAN_IP = lan_ip()
def free_port():
    with socket.socket() as sock:
        sock.bind((LAN_IP, 0)); return sock.getsockname()[1]
DPORT, CPORT = free_port(), free_port()
while CPORT == DPORT: CPORT = free_port()
KEY, DTOK = 'k' * 64, 'cloud-token-0123456789'
passes = fails = 0
def ok(c, m):
    global passes, fails
    if c: passes += 1; print('PASS', m)
    else: fails += 1; print('FAIL', m)

TMP = tempfile.mkdtemp(prefix='agent_real_')
def build():
    subprocess.run(['make', '-s', '-C', AGENT_DIR], check=True, capture_output=True)
    subprocess.run(['make', '-s', '-f', 'main/main.mk', 'sim'], cwd=DAEMON, check=True, capture_output=True)
build()
AGENT = os.path.join(AGENT_DIR, 'poultry-agent'); POULTRYD = os.path.join(DAEMON, 'poultryd')

# ---- fake cloud (code.gs sync shape) ----
class Cloud: reqs = []; echo = {}; n = 0; pending = []; applied = {}
class CH(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'
    def log_message(s, *a): pass
    def do_POST(s):
        raw = s.rfile.read(int(s.headers.get('Content-Length', 0))); req = json.loads(raw); Cloud.reqs.append(req)
        acked = max([e['id'] for e in req['events']] or [-1])
        acks = []
        for a in req.get('applied', []): Cloud.applied[a['id']] = a; acks.append(a['id'])
        Cloud.n += 1; Cloud.echo[Cloud.n] = {'ok': True, 'acked_id': acked, 'applied_ack': acks, 'commands': [c for c in Cloud.pending if c['id'][0] == 'C' and c['id'] not in Cloud.applied], 'settings': [c for c in Cloud.pending if c['id'][0] in ('S','V') and c['id'] not in Cloud.applied]}
        s.send_response(302); s.send_header('Location', 'http://%s:%d/echo/%d' % (LAN_IP, CPORT, Cloud.n)); s.send_header('Content-Length', '0'); s.end_headers()
    def do_GET(s):
        b = json.dumps(Cloud.echo[int(s.path.rsplit('/', 1)[1])]).encode()
        s.send_response(200); s.send_header('Content-Length', str(len(b))); s.end_headers(); s.wfile.write(b)
threading.Thread(target=HTTPServer((LAN_IP, CPORT), CH).serve_forever, daemon=True).start()

# ---- real daemon in sim ----
sim = os.path.abspath(os.path.join(DAEMON, 'main', 'sim')); dd = os.path.join(TMP, 'data'); os.makedirs(dd)
cfg = os.path.join(TMP, 'daemon.json')
json.dump({'data_dir': dd, 'http': {'bind': '127.0.0.1', 'port': DPORT, 'token_cloud': DTOK},
           'io': {'map': sim + '/io_map.json'}, 'sim': {'script': sim + '/vsensor_ramp.json'},
           'sensors': {'control': 'sim1', 'max_age_s': 30}, 'tz_offset_min': 330}, open(cfg, 'w'))
dp = subprocess.Popen([POULTRYD, '--sim', '--foreground', '--config', cfg], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
def dget(path, tok=DTOK):
    r = urllib.request.Request('http://127.0.0.1:%d%s' % (DPORT, path), headers={'X-Auth-Token': tok})
    return json.load(urllib.request.urlopen(r, timeout=5))
for _ in range(60):
    try: dget('/api/health'); break
    except Exception: time.sleep(0.2)
def dput(body):
    r = urllib.request.Request('http://127.0.0.1:%d/api/settings' % DPORT, data=json.dumps(body).encode(), method='PUT', headers={'X-Auth-Token': DTOK})
    return json.load(urllib.request.urlopen(r, timeout=5))

CONF, STATE = os.path.join(TMP, 'agent.conf'), os.path.join(TMP, 'agent.state')
def write_conf(tok=DTOK, port=DPORT):
    open(CONF, 'w').write('cloud_url=https://script.google.com/macros/s/HOST_TEST/exec\nlan_test_url=http://%s:%d/exec\nallow_insecure_lan=1\nhttp_client=curl\ndevice_key=%s\ndevice_id=coop1\ndaemon_port=%d\ndaemon_token=%s\nstate_file=%s\ntmp_dir=%s/run\nsync_interval_s=10\nhttp_timeout_s=8\n' % (LAN_IP, CPORT, KEY, port, tok, STATE, TMP))
    os.chmod(CONF, 0o600)
def agent(n=1):
    for _ in range(n): r = subprocess.run([AGENT, '-c', CONF, '-1'], capture_output=True, text=True, timeout=60)
    return r
# ---- Fix 6d: a tiny proxy between agent and daemon. With bump=True the FIRST PUT /api/settings is preceded by a real
#      settings change made behind the agent's back, so the REAL daemon answers a real 409 stale_version. ----
import socket
PPORT = free_port()
while PPORT in (DPORT, CPORT): PPORT = free_port()
class Proxy:
    bump = False; puts = 0; gets = 0
def proxy_conn(c):
    try:
        data = b''
        while b'\r\n\r\n' not in data: data += c.recv(65536)
        head, _, body = data.partition(b'\r\n\r\n')
        cl = [int(l.split(b':')[1]) for l in head.split(b'\r\n') if l.lower().startswith(b'content-length')]
        while cl and len(body) < cl[0]: body += c.recv(65536)
        line = head.split(b'\r\n')[0]
        if line.startswith(b'PUT /api/settings'):
            Proxy.puts += 1
            if Proxy.bump:
                Proxy.bump = False; dput({'base_version': dget('/api/settings')['version'], 'manual_default_s': 1700})
        if line.startswith(b'GET /api/settings'): Proxy.gets += 1
        u = socket.create_connection(('127.0.0.1', DPORT)); u.sendall(head + b'\r\n\r\n' + body)
        out = b''
        while True:
            x = u.recv(65536)
            if not x: break
            out += x
        u.close(); c.sendall(out)
    except Exception: pass
    finally: c.close()
def proxy_serve():
    ls = socket.socket(); ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); ls.bind(('127.0.0.1', PPORT)); ls.listen(8)
    while True:
        c, _ = ls.accept(); threading.Thread(target=proxy_conn, args=(c,), daemon=True).start()
threading.Thread(target=proxy_serve, daemon=True).start()
def setting(i, name, value, port=DPORT):
    write_conf(port=port); Cloud.pending.append({'id': 'S%d' % i, 'name': name, 'value': value, 'by': 'admin'}); agent(2)
    return Cloud.applied.get('S%d' % i, {})

try:
    time.sleep(1.5)
    st = dput({'base_version': dget('/api/settings')['version'], 'target_c': 26.5})       # makes a `config` event
    ok(st.get('ok') is True, 'real daemon accepted a settings PUT (makes events)')
    ev = dget('/api/events?since=0&max=200')
    ok(ev['ok'] and len(ev['events']) >= 1 and all('seq' in e for e in ev['events']), 'real daemon /api/events gives seq (%d events)' % len(ev['events']))
    write_conf(); r = agent(2)
    ok(r.returncode == 0, 'agent cycle against the real daemon succeeds (rc=%d) %s' % (r.returncode, r.stderr.strip()[-120:]))
    sent = [e for q in Cloud.reqs for e in q['events']]
    ok(len(sent) == len(ev['events']), 'every daemon event reached the cloud (%d of %d)' % (len(sent), len(ev['events'])))
    ok([e['id'] for e in sent] == [e['seq'] for e in ev['events']], 'cloud ids == daemon seq numbers')
    ok(all('seq' not in e for e in sent), 'no seq member left in the uploaded events')
    ok(Cloud.reqs[-1]['health']['daemon_ok'] is True, 'health.daemon_ok true with the right token')
    snap = Cloud.reqs[-1].get('state', {})
    ok(snap.get('board', {}).get('device_id') == 'coop1' and snap.get('board', {}).get('agent') == '9.0.0' and isinstance(snap.get('fans'), list) and len(snap['fans']) == 16, '6e2 real daemon state snapshot reaches cloud with device identity and all 16 fan slots')
    settings_snapshot = Cloud.reqs[-1].get('daemon_settings', {})
    ok(settings_snapshot.get('version') == dget('/api/settings')['version'] and len(settings_snapshot.get('fans', [])) == int(settings_snapshot.get('fan_count', 0)),
       'P1 agent uploads current daemon settings read-back (version + fan_count) to cloud sync')
    sample_uploads = [sample for request in Cloud.reqs for sample in request.get('samples', [])]
    ok(bool(sample_uploads) and 'temp_in' in sample_uploads[0] and 'humidity' in sample_uploads[0], '6e2 real sensor telemetry sample reaches cloud sync (first sample may be in an earlier sync)')
    ok(Cloud.reqs[-1]['epoch'] == str(ev['epoch']), 'epoch passed on (%s)' % Cloud.reqs[-1]['epoch'])
    cur = [l for l in open(STATE) if l.startswith('cursor=')][0].strip()
    ok(cur == 'cursor=%d' % ev['last_seq'], 'cursor = last_seq (%s)' % cur)
    n0 = sum(len(q['events']) for q in Cloud.reqs); agent(); ok(sum(len(q['events']) for q in Cloud.reqs) == n0, 'second cycle: nothing uploaded twice')
    dput({'base_version': dget('/api/settings')['version'], 'target_c': 27.0})
    agent(); ok(sum(len(q['events']) for q in Cloud.reqs) > n0, 'a new daemon event is uploaded in the next cycle')
    write_conf('wrong-token-xxxxxxxxxxxx'); n1 = len(Cloud.reqs); agent()
    ok(Cloud.reqs[-1]['health']['daemon_ok'] is False and len(Cloud.reqs) == n1 + 1, 'wrong daemon token (401): heartbeat still sent, daemon_ok=false')
    # ---- Fix 6c: commands through the REAL daemon ----
    write_conf()
    Cloud.pending.append({'id': 'C1', 'cmd': 'set_fan_mode', 'args': {'channel': 'fan2', 'value': 'MANUAL_OFF', 'duration_s': 300}, 'by': 'operator'})
    agent(2)
    ok(Cloud.applied.get('C1', {}).get('ok') is True and Cloud.applied['C1']['applied_at'] > 1.5e9, 'set_fan_mode applied by the real engine, applied_at reported (%s)' % Cloud.applied.get('C1'))
    ok(dget('/api/state')['fans'][1]['mode'] == 'MANUAL_OFF', 'real state: fan 2 is MANUAL_OFF')
    ok(dget('/api/command/C1')['state'] == 'applied', 'daemon agrees: C1 applied')
    Cloud.pending.append({'id': 'C2', 'cmd': 'ack_alarm', 'args': {'alarm': 'all'}, 'by': 'operator'})
    Cloud.pending.append({'id': 'C3', 'cmd': 'set_fan_mode', 'args': {'channel': 'fan99', 'value': 'MANUAL_ON'}, 'by': 'operator'})
    Cloud.pending.append({'id': 'C4', 'cmd': 'mute_alarm', 'args': {'minutes': 5}, 'by': 'operator'})
    agent(2)
    ok(Cloud.applied.get('C2', {}).get('ok') is True, 'ack_alarm all applied')
    ok(Cloud.applied.get('C3', {}).get('ok') is False and Cloud.applied['C3']['msg'], 'refused command (fan99) reported ok=false with the daemon message (%s)' % Cloud.applied.get('C3', {}).get('msg'))
    ok(Cloud.applied.get('C4', {}).get('ok') is True, 'mute_alarm (args.minutes -> value) applied')
    # duplicate: the agent lost its memory, the cloud offers C1 again -> daemon says duplicate, NOT executed again
    at1 = dget('/api/command/C1')['applied_at']; os.remove(STATE); Cloud.applied.pop('C1')
    agent(2)
    ok(Cloud.applied.get('C1', {}).get('ok') is True and dget('/api/command/C1')['applied_at'] == at1, 'same id again (agent state lost): daemon answers duplicate, applied_at unchanged')
    # kill -9 right after the POST: never executed twice
    Cloud.pending.append({'id': 'C9', 'cmd': 'set_fan_mode', 'args': {'channel': 'fan3', 'value': 'MANUAL_ON', 'duration_s': 300}, 'by': 'operator'})
    env = dict(os.environ)
    for attempt in range(2):
        pk = subprocess.Popen([AGENT, '-c', CONF, '-1'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(300):
            try:
                dget('/api/command/C9'); break
            except Exception: time.sleep(0.01)
        pk.kill(); pk.wait()
        break
    time.sleep(1.5)                      # the engine ticks once a second: it executes C9 while the agent is dead
    at9 = dget('/api/command/C9')['applied_at']
    agent(2)
    r9 = Cloud.applied.get('C9', {})
    ok(r9.get('ok') is True or r9.get('state') == 'unknown', 'after kill -9: C9 reported applied or unknown, never lost (%s)' % r9)
    # Two legal outcomes (decided by where the kill landed): the agent had saved "waiting" -> it polls and reports the daemon's applied_at;
    # it had not -> it reports `unknown` (applied_at 0). In BOTH cases the daemon ran C9 exactly once and its applied_at never changes.
    ok(dget('/api/command/C9')['applied_at'] == at9 and (r9.get('applied_at') == at9 if r9.get('ok') is True else r9.get('state') == 'unknown'), 'C9 has one applied_at at the daemon; the cloud got the same one, or `unknown` (the "no second POST" proof is in agent_it.py: 1 POST, 0 duplicates) (%s)' % r9)
    ok(dget('/api/state')['fans'][2]['mode'] == 'MANUAL_ON', 'real state: fan 3 is MANUAL_ON (executed once)')
    # ---- Fix 6d: settings through the REAL daemon ----
    write_conf(); v0 = dget('/api/settings')['version']
    a = setting(1, 'target_c', 26.0)
    cur = dget('/api/settings')
    ok(a.get('ok') is True and a['applied_at'] > 1.5e9 and cur['target_c'] == 26.0 and cur['version'] == v0 + 1, 'valid setting applied by the real daemon: target_c 26.0, version %d -> %d (%s)' % (v0, cur['version'], a.get('msg')))
    ok(cur['critical_c'] == 38.0 and cur['temp_step_c'] == 1.0, 'only that key changed (partial PUT merged, others kept)')
    ev = dget('/api/events?since=0&max=200')['events']
    ok(any(e.get('kind') == 'config' for e in ev[-3:]), 'the real daemon logged a config event for it')
    a = setting(2, 'cycle_on_s', 99999999); cur = dget('/api/settings')
    ok(a.get('ok') is True and 'clamped' in a['msg'] and 'cycle_on_s' in a['msg'] and cur['cycle_on_s'] == 604800, 'out-of-range value: real daemon clamps to 604800 and the cloud is told (%s)' % a.get('msg'))
    v1 = dget('/api/settings')['version']
    a = setting(3, 'target_c', 40.0); cur = dget('/api/settings')
    ok(a.get('ok') is False and 'critical_c' in a['msg'] and cur['target_c'] == 26.0 and cur['version'] == v1, 'invalid (target 40 above critical 38): real 422, reported with the daemon text, nothing changed (%s)' % a.get('msg'))
    a = setting(4, 'temp.target_c', 24.5); cur = dget('/api/settings')
    ok(a.get('ok') is True and cur['target_c'] == 24.5, 'contract name temp.target_c reaches target_c on the real daemon')
    a = setting(5, 'fans.3.role', 'CYCLE')
    ok(a.get('ok') is True and dget('/api/settings')['fans'][2]['role'] == 'CYCLE', 'fans.3.role: real daemon stores CYCLE for fan 3')

    # P1: full contract-E document goes cloud -> real agent -> real daemon adapter.
    # Use only fields with explicit unit-safe daemon-v2 mappings; unsupported fields
    # must be rejected atomically and must not partially change settings.
    def full_settings(i, doc, base_version):
        Cloud.pending.append({'id': 'V%d' % i, 'version': base_version + 1,
                              'base_version': base_version, 'settings': doc, 'by': 'admin'})
        write_conf(); agent(2)
        return Cloud.applied.get('V%d' % i, {})
    base_full = dget('/api/settings')['version']
    full_doc = {
        'cycle': {'x_on_min': 2, 'y_off_min': 3, 'stagger_s': 4},
        'temp': {'target_c': 25.5, 'step_c': 1.5, 'hysteresis_c': 0.6,
                 'age_curve': [{'day': 0, 'target_c': 31.0}, {'day': 14, 'target_c': 27.0}]},
        'flock_start_date': '2026-11-01',
        'humidity': {'rh_low_limit': 45, 'pad_rh_block': 80},
        'lights': {'program': [{'from_day': 0, 'on_h': 6, 'off_h': 20}]},
        'pad': {'temp_limit_c': 30.0, 'delay_min': 2, 'min_temp_c': 18.0, 'pulse_on_min': 3, 'pulse_off_min': 4},
        'heater': {'on_offset_c': -2.0, 'off_offset_c': 0.0, 'max_fans_on': 5},
        'feed': {'schedule': [{'time': '07:00', 'secs': 60}, {'time': '18:30', 'secs': 90}]},
        'power': {'engine_stop_mode': 'amf'},
        'limits': {'critical_temp_c': 39.0, 'safe_min_c': 5.0, 'safe_max_c': 45.0, 'sensor_lost_s': 75},
        'fans': [{'id': i, 'installed': True, 'role': 'CYCLE' if (i == 3 or i >= 9) else 'TEMP',
                  'mode': 'AUTO', 'group': (i - 1) // 4, 'offset_c': 0.0} for i in range(1, 17)]
    }
    a = full_settings(20, full_doc, base_full); full_now = dget('/api/settings')
    ok(a.get('ok') is True and full_now['version'] == base_full + 1 and a.get('applied_version') == full_now['version'],
       'P1 full versioned contract-E document is accepted atomically and reports applied_version')
    ok(full_now['target_c'] == 25.5 and full_now['cycle_on_s'] == 120 and full_now['cycle_off_s'] == 180,
       'P1 contract mapping preserves temperature and converts cycle minutes to seconds')
    ok(full_now['use_age_curve'] is True and len(full_now['curve']) == 2 and full_now['curve'][1]['age_days'] == 14,
       'P1 age curve maps to native curve schema')
    ok(len(full_now['fans']) == 16 and full_now['fans'][8]['role'] == 'CYCLE' and len(full_now['light_prog']) == 1,
       'P1 full 16-fan block and flock-day light program reach native settings')
    ok(full_now['flock_start_date'] == '2026-11-01', 'P1 flock_start_date persists for age-based temperature and light programs')
    ok(full_now['pad_abs_temp_enable'] is True and full_now['pad_temp_limit_c'] == 30.0 and
       full_now['pad_rh_block_enable'] is True and full_now['pad_rh_block_pct'] == 80.0 and
       full_now['pad_dry_enable'] is True and full_now['pad_dry_rh_on_pct'] == 45.0,
       'P1 pad absolute temperature, humidity low limit and RH inhibit reach native settings')
    ok(full_now['heater_enable'] is True and full_now['heater_on_below_c'] == 2.0 and
       full_now['heater_off_below_c'] == 0.0, 'P1 heater on/off offsets convert and persist')
    ok(full_now['safe_min_c'] == 5.0 and full_now['safe_max_c'] == 45.0 and
       full_now['engine_stop_mode'] == 'amf', 'P1 safe temperature bounds and AMF generator policy persist')
    ok(full_now['feed_schedule'] == [{'time': '07:00', 'secs': 60}, {'time': '18:30', 'secs': 90}],
       'legacy feed_schedule is retained for settings compatibility only; it does not drive the manual feeder outputs')
    ok(full_now['pad_airflow_delay_s'] == 120 and full_now['pad_dry_min_temp_c'] == 18.0 and
       full_now['pad_pulse_on_s'] == 180 and full_now['pad_pulse_off_s'] == 240,
       'P1 supported pad fields convert minutes to seconds and persist')
    ok(full_now['heater_max_fans'] == 5 and full_now['critical_c'] == 39.0 and full_now['sensor_lost_s'] == 75,
       'P1 supported heater and limits fields persist to native settings')
    uploaded_after_apply = Cloud.reqs[-1].get('daemon_settings', {})
    ok(uploaded_after_apply.get('version') == full_now['version'] and uploaded_after_apply.get('target_c') == full_now['target_c'],
       'P1 next agent sync uploads the settings version/value actually applied by the daemon')
    v_before_bad = full_now['version']; target_before_bad = full_now['target_c']
    bad_doc = {'temp': {'target_c': 29.0, 'stage_groups': [{'id': 1}]}}
    b = full_settings(21, bad_doc, v_before_bad); after_bad = dget('/api/settings')
    ok(b.get('ok') is False and 'stage_groups' in b.get('msg', '') and after_bad['version'] == v_before_bad and after_bad['target_c'] == target_before_bad,
       'P1 unsupported contract field is rejected with no partial apply')
    stale_doc = {'temp': {'target_c': 27.0}}
    c = full_settings(22, stale_doc, max(0, v_before_bad - 1)); after_stale = dget('/api/settings')
    ok(c.get('ok') is False and 'conflict' in c.get('msg', '') and after_stale['version'] == v_before_bad,
       'P1 stale base_version returns conflict without changing the daemon')
    unsupported_power = full_settings(24, {'power': {'engine_stop_mode': 'board'}}, v_before_bad)
    unsupported_feed = full_settings(25, {'feed': {'schedule': [{'time': '07:00', 'secs': 60, 'unknown': 1}]}}, v_before_bad)
    unchanged = dget('/api/settings')
    ok(unsupported_power.get('ok') is False and 'GEN_STOP' in unsupported_power.get('msg', '') and
       unsupported_feed.get('ok') is False and 'feed.schedule[].unknown' in unsupported_feed.get('msg', '') and
       unchanged['version'] == v_before_bad,
       'P1 unsafe board generator-stop mode and malformed legacy schedule fields are rejected atomically')
    clamp_doc = {'cycle': {'x_on_min': 200000}}
    clamp_result = full_settings(23, clamp_doc, v_before_bad)
    clamp_now = dget('/api/settings')
    clamp_paths = clamp_result.get('clamped', [])
    ok(clamp_result.get('ok') is True and clamp_now.get('cycle_on_s') == 604800,
       'P1 out-of-range contract-E minutes are clamped by daemon to the native maximum')
    ok(clamp_result.get('applied_version') == clamp_now.get('version') and 'cycle_on_s' in clamp_paths,
       'P1 applied_version and clamped[] survive real agent -> cloud result upload (%s)' % clamp_result)
    for _ in range(40):                  # /api/state shows the new role after the next engine tick (1 s); the settings document is immediate
        stt = dget('/api/state')['fans']
        if stt[2]['role'] == 'CYCLE': break
        time.sleep(0.1)
    ok(stt[2]['role'] == 'CYCLE' and stt[0]['role'] == 'TEMP', 'real state (after the next tick): fan 3 is CYCLE, fan 1 still TEMP (merge by id)')
    v2 = dget('/api/settings')['version']
    a = setting(6, 'fans.3.role', 'BOGUS')
    ok(a.get('ok') is False and dget('/api/settings')['version'] == v2 and dget('/api/settings')['fans'][2]['role'] == 'CYCLE', 'bad role: real daemon refuses (422), nothing changed (%s)' % a.get('msg'))
    a = setting(7, 'nosuch_key', 1); b = setting(8, 'version', 99); c2 = setting(9, 'pad_enable', 'yes')
    ok(all(x.get('ok') is False for x in (a, b, c2)) and dget('/api/settings')['version'] == v2, 'unknown key / counter / wrong type refused by the agent, daemon version unchanged')
    # real 409: a change made behind the agent's back between its GET and its PUT
    v3 = dget('/api/settings')['version']; g0 = Proxy.gets; p0 = Proxy.puts; Proxy.bump = True
    a = setting(10, 'temp_step_c', 1.5, port=PPORT); cur = dget('/api/settings')
    ok(a.get('ok') is True and cur['temp_step_c'] == 1.5 and cur['manual_default_s'] == 1700, 'REAL 409: the other change (manual_default_s 1700) AND the agent change (temp_step_c 1.5) are both in the daemon')
    ok(Proxy.puts - p0 == 2 and Proxy.gets - g0 == 4 and cur['version'] == v3 + 2, 'agent made 4 settings GET (2 read-backs + 2 scalar/retry reads) + 2 PUT, version %d -> %d' % (v3, cur['version']))
    write_conf()
    # same id offered again after the agent lost its state: the setting is simply applied again (a PUT of the same value is harmless), but a known id is not
    v4 = dget('/api/settings')['version']; agent(2); ok(dget('/api/settings')['version'] == v4, 'cloud keeps offering applied settings: the daemon version does not move (not sent twice)')

    # ---- Fix 6e1: `agent -S` against the REAL daemon: contract-D state with net{} and board.agent filled by the agent ----
    write_conf(); open(CONF, 'a').write('net_iface=lo\n')            # "lo": a real kernel address (127.0.0.1) on any Linux; a build machine has no eth0
    r = subprocess.run([AGENT, '-c', CONF, '-S'], capture_output=True, text=True, timeout=30)
    try: sj = json.loads(r.stdout)
    except Exception: sj = {}
    dj = dget('/api/state')
    ok(r.returncode == 0 and sj != {}, '6e1 agent -S against the real daemon: exit 0, one JSON document')
    CD = ['ts', 'ts_ist', 'clock', 'sensor', 'target_c', 'stage', 'phase', 'fans', 'pad', 'heater', 'lights', 'buzzer', 'alarm_relay', 'power', 'feeders', 'alarms', 'net', 'cmd_source', 'settings_version', 'board']
    ok(all(k in sj for k in CD) and len(sj['fans']) == 16, '6e1 every contract-D key is there (%d keys), 16 fans' % len(CD))
    ok(set(sj) == set(dj) and len(r.stdout) <= 20 * 1024, '6e1 same key set as the daemon state, %d bytes (limit 20480)' % len(r.stdout))
    def sysf(n):
        try: return open('/sys/class/net/lo/' + n).read().strip()
        except Exception: return None
    op, car = sysf('operstate'), sysf('carrier')
    want = 'UP' if op == 'up' else 'DOWN' if op in ('down', 'lowerlayerdown') else ({'1': 'UP', '0': 'DOWN'}.get(car) if op == 'unknown' else None)
    ok(sj['net']['ip'] == '127.0.0.1' and sj['net']['eth0'] == want and set(sj['net']) == {'eth0', 'ip', 'gw', 'dhcp', 'internet', 'cloud_ok'},
       '6e1 net{} from this machine: ip 127.0.0.1 from the kernel, eth0 %r from /sys (operstate %r, carrier %r)' % (want, op, car))
    ok(sj['net']['cloud_ok'] is None and sj['net']['internet'] is None, '6e1 cloud_ok and internet are null (no sync yet, no probe configured)')
    ok(sj['board']['agent'] and sj['board']['device_id'] == 'coop1' and sj['board']['daemon'] == dj['board']['daemon'] and sj['board']['boot_count'] == dj['board']['boot_count'], '6e1 board.agent + board.device_id filled; board.daemon / boot_count are the daemon values')
    ok(sj['fans'] == dj['fans'] and sj['settings_version'] == dj['settings_version'] and sj['power'] == dj['power'], '6e1 fans[], settings_version, power pass through untouched')
    write_conf()
finally:
    try: os.killpg(dp.pid, 15)
    except Exception: pass
    dp.wait(timeout=10); shutil.rmtree(TMP, ignore_errors=True)
print('\n%d passed, %d failed' % (passes, fails)); sys.exit(1 if fails else 0)
