#!/usr/bin/env python3
"""Integration test: real agent binary + real agent + wget/curl, against a mock daemon and a mock Apps-Script endpoint.
   Run:  python3 agent_it.py   (needs gcc, make, wget, curl, python3; builds the agent itself)"""
import json, os, stat, subprocess, sys, tempfile, threading, time, shutil, socket
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import urlparse, parse_qs

HERE = os.path.dirname(os.path.abspath(__file__))
AGENT = os.path.join(HERE, "agent", "poultry-agent")
subprocess.run(['make', '-s', '-C', os.path.join(HERE, 'agent')], check=True, capture_output=True)      # always test the CURRENT agent.c, never a stale binary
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
KEY = 'k' * 64
DTOK = 'daemon-token-for-tests'
passes = fails = 0
def ok(c, m):
    global passes, fails
    if c: passes += 1; print('PASS', m)
    else: fails += 1; print('FAIL', m)

class Daemon:
    def __init__(s):
        s.events = []; s.epoch = 'boot1'; s.commands = []; s.settings = []; s.refuse = set(); s.hits = 0; s.queries = []; s.auth = []; s.cstate = {}; s.stay = set(); s.expire = set(); s.polls = 0; s.dups = 0
        # Fix 6d: settings document of the mock daemon (contract E / real schema names), version counter, scripted failures
        s.state = json.load(open(os.path.join(HERE, 'fixtures', 'state_sim.json'))); s.state_raw = None; s.state_mode = 'ok'; s.state_hits = 0   # Fix 6e: a REAL daemon /api/state captured from poultryd --sim
        s.sdoc = {'schema_version': 2, 'fan_mode': 'temp', 'fan_count': 4, 'target_c': 25.0, 'critical_c': 38.0, 'temp_step_c': 1.0,
                  'cycle_on_s': 60, 'pad_enable': False, 'curve': [], 'lights': [], 'fans': [{'id': 1, 'installed': True, 'role': 'TEMP'}]}
        s.sver = 0; s.puts = []; s.sget = 0; s.stale = 0; s.bad = {}; s.clamp = {'cycle_on_s': 60 * 60 * 24 * 7}; s.drop_put = False; s.drop_get = False; s.posts_settings = 0
    def add(s, kind, ts, **kw):
        i = (s.events[-1]['id'] + 1) if s.events else 1
        s.events.append(dict(id=i, ts=ts, kind=kind, **kw)); return i
D = Daemon()
class DH(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'
    def log_message(s, *a): pass
    def _send(s, obj, code=200):
        b = json.dumps(obj).encode(); s.send_response(code); s.send_header('Content-Type', 'application/json'); s.send_header('Content-Length', str(len(b))); s.end_headers(); s.wfile.write(b)
    def do_GET(s):
        u = urlparse(s.path); q = parse_qs(u.query)
        D.auth.append((s.headers.get('X-Auth-Token'), s.headers.get('Authorization')))
        if s.headers.get('X-Auth-Token') != DTOK: return s._send({'ok': False, 'error': 'unauthorized'}, 401)
        if u.path.startswith('/api/command/'):                     # contract C: poll a command
            D.polls += 1; cid = u.path.rsplit('/', 1)[1]; c = D.cstate.get(cid)
            if c is None: return s._send({'ok': False, 'error': 'unknown_id'}, 404)
            if cid in D.stay: return s._send({'ok': True, 'id': cid, 'state': 'queued', 'applied_at': None, 'msg': ''})
            if cid in D.expire: return s._send({'ok': True, 'id': cid, 'state': 'expired', 'applied_at': None, 'msg': ''})
            if c['cmd'] in D.refuse: return s._send({'ok': True, 'id': cid, 'state': 'rejected', 'applied_at': None, 'msg': 'refused: interlock active'})
            return s._send({'ok': True, 'id': cid, 'state': 'applied', 'applied_at': int(time.time()), 'msg': ''})
        if u.path == '/api/state':                                 # Fix 6e: contract D state
            D.state_hits += 1; m = D.state_mode
            if m == 'err500': return s._send({'ok': False, 'error': 'internal'}, 500)
            if m == 'drop': return
            raw = {'garbage': b'this is not json', 'array': b'[1,2,3]', 'big': json.dumps(dict(D.state, pad_blob='x' * 21000)).encode()}.get(m)
            if raw is None: raw = D.state_raw if D.state_raw is not None else json.dumps(D.state).encode()
            s.send_response(200); s.send_header('Content-Type', 'application/json'); s.send_header('Content-Length', str(len(raw))); s.end_headers(); s.wfile.write(raw); return
        if u.path == '/api/settings':                              # contract C/E: the settings document incl. version
            D.sget += 1
            if D.drop_get: return                                  # connection closed without an answer
            return s._send(dict(D.sdoc, version=D.sver, revision=D.sver))
        if u.path != '/api/events': return s._send({'ok': False}, 404)
        D.queries.append(u.query)
        if 'limit' in q or 'max' not in q: return s._send({'ok': False, 'error': 'bad_query'}, 400)      # contract C: `max`, not `limit`
        since = int(q.get('since', ['0'])[0]); lim = min(int(q['max'][0]), 200)
        ev = [dict({'seq': e['id']}, **{k: v for k, v in e.items() if k != 'id'}) for e in D.events if e['id'] > since][:lim]   # contract C: `seq`
        s._send({'ok': True, 'epoch': D.epoch, 'oldest_seq': D.events[0]['id'] if D.events else 0, 'last_seq': D.events[-1]['id'] if D.events else 0, 'events': ev})
    def do_POST(s):
        n = int(s.headers.get('Content-Length', 0)); body = json.loads(s.rfile.read(n))
        if s.headers.get('X-Auth-Token') != DTOK: return s._send({'ok': False, 'error': 'unauthorized'}, 401)
        if s.path == '/api/command':                                 # contract C: flat body, 202 queued
            if 'args' in body or 'by' in body or 'ttl_s' in body: return s._send({'ok': False, 'error': 'bad_field'}, 400)
            if body['id'] in D.cstate: D.dups += 1; return s._send({'ok': True, 'id': body['id'], 'state': 'queued', 'duplicate': True}, 202)
            D.cstate[body['id']] = body; D.commands.append(body)
            return s._send({'ok': True, 'id': body['id'], 'state': 'queued', 'source': 'ONLINE_WEB'}, 202)
        if s.path == '/api/settings': D.posts_settings += 1; return s._send({'ok': False, 'error': 'method_not_allowed'}, 405)
        s._send({'ok': False}, 404)
    def do_PUT(s):
        n = int(s.headers.get('Content-Length', 0)); body = json.loads(s.rfile.read(n))
        if s.headers.get('X-Auth-Token') != DTOK: return s._send({'ok': False, 'error': 'unauthorized'}, 401)
        if s.path != '/api/settings': return s._send({'ok': False}, 404)
        D.puts.append(body)
        if D.drop_put: return                                      # died after reading the body: the outcome is unknown
        if 'base_version' not in body: return s._send({'ok': False, 'error': 'base_version_required', 'msg': 'send base_version'}, 422)
        if D.stale > 0:                                            # somebody else changed the settings meanwhile
            D.stale -= 1; D.sver += 1
        if body['base_version'] != D.sver: return s._send({'ok': False, 'error': 'stale_version', 'msg': 'stale: sent %s, current %s' % (body['base_version'], D.sver), 'version': D.sver}, 409)
        keys = [k for k in body if k != 'base_version']
        for k in keys:
            if k in D.bad: return s._send({'ok': False, 'error': 'invalid_settings', 'msg': 'rejected: %s: %s' % (k, D.bad[k])}, 422)
        # A small mock of the daemon's contract-E adapter. Validate the whole
        # document before mutating anything, matching the real endpoint's atomicity.
        contract_mode = any(k in body for k in ('temp', 'cycle', 'lights', 'humidity', 'pad', 'heater', 'feed', 'power', 'limits', 'manual', 'flock_start_date', 'clock_policy'))
        if contract_mode:
            updates, unknown = {}, []
            allowed_root = {'temp', 'cycle', 'lights', 'fans'}
            for k in keys:
                if k not in allowed_root: unknown.append(k)
            temp = body.get('temp', {})
            cycle = body.get('cycle', {})
            lights = body.get('lights', {})
            if not isinstance(temp, dict) or not isinstance(cycle, dict) or not isinstance(lights, dict):
                return s._send({'ok': False, 'error': 'invalid_settings', 'msg': 'contract settings sections must be objects'}, 422)
            for k, native in (('target_c', 'target_c'), ('step_c', 'temp_step_c'), ('hysteresis_c', 'temp_hyst_c')):
                if k in temp: updates[native] = temp[k]
            for k, native in (('x_on_min', 'cycle_on_s'), ('y_off_min', 'cycle_off_s'), ('stagger_s', 'cycle_stagger_s')):
                if k in cycle: updates[native] = cycle[k] * 60 if k.endswith('_min') else cycle[k]
            supported_temp = {'target_c', 'step_c', 'hysteresis_c', 'age_curve'}
            for k in temp:
                if k not in supported_temp: unknown.append('temp.' + k)
            if 'age_curve' in temp:
                updates['use_age_curve'] = True
                updates['curve'] = [{'age_days': int(x['day']), 'target_c': x['target_c']} for x in temp['age_curve']]
            if 'program' in lights:
                updates['light_prog'] = [{'from_day': int(x['from_day']), 'on_min': x['on_h'] * 60, 'off_min': x['off_h'] * 60} for x in lights['program']]
            for k in lights:
                if k != 'program': unknown.append('lights.' + k)
            if 'fans' in body:
                if not isinstance(body['fans'], list) or len(body['fans']) != 16:
                    return s._send({'ok': False, 'error': 'invalid_settings', 'msg': 'fans must contain exactly 16 entries'}, 422)
                updates['fan_count'] = 16; updates['fans'] = body['fans']
            if unknown:
                return s._send({'ok': False, 'error': 'unknown_settings', 'unknown_keys': unknown,
                                'msg': 'unsupported contract field(s): ' + ', '.join(unknown)}, 422)
            # Contract-E target range and daemon limits are deliberately kept simple here;
            # detailed clamp behavior is covered by the real-daemon integration test.
            D.sdoc.update(updates)
            D.sver += 1
            return s._send({'ok': True, 'version': D.sver, 'applied_version': D.sver,
                            'applied_at': int(time.time()), 'clamped': []})
        clamped, unknown = [], []
        for k in keys:
            if k == 'fans':
                if isinstance(body[k], list): D.sdoc[k] = body[k]
                continue
            if k not in D.sdoc: unknown.append(k); continue
            v = body[k]
            if k in D.clamp and v > D.clamp[k]: v = D.clamp[k]; clamped.append(k)
            D.sdoc[k] = v
        if unknown:
            return s._send({'ok': False, 'error': 'unknown_settings', 'unknown_keys': unknown,
                            'msg': 'unknown setting(s): ' + ', '.join(unknown)}, 422)
        D.sver += 1
        s._send({'ok': True, 'version': D.sver, 'applied_at': int(time.time()), 'clamped': clamped})

class Cloud:
    def __init__(s): s.reqs = []; s.fail = False; s.pending = []; s.last_id = -1; s.last_sample_id = -1; s.epoch = None; s.rows = []; s.samples = []; s.state = None; s.echo = {}; s.n = 0; s.applied = {}
C = Cloud()
class CH(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'
    def log_message(s, *a): pass
    def do_POST(s):
        n = int(s.headers.get('Content-Length', 0)); raw = s.rfile.read(n)
        if s.path.startswith('/echo'):            # BusyBox-style: client re-POSTed the redirect
            s.send_response(405); s.end_headers(); return
        if C.fail: s.send_response(500); s.end_headers(); return
        req = json.loads(raw); C.reqs.append(req)
        if req.get('key') != KEY: out = {'ok': False, 'err': 'auth'}
        else:
            if req.get('epoch') != C.epoch: C.epoch = req.get('epoch'); C.last_id = -1; C.last_sample_id = -1
            acked = -1
            for e in req['events']:
                acked = max(acked, e['id'])
                if e['id'] > C.last_id: C.last_id = e['id']; C.rows.append(e)
            for sample in req.get('samples', []):
                sid = sample.get('id')
                if isinstance(sid, (int, float)) and sid > C.last_sample_id:
                    C.last_sample_id = sid; C.samples.append(sample)
            if isinstance(req.get('state'), dict): C.state = req['state']
            acks = []
            for a in req['applied']: C.applied[a['id']] = a; acks.append(a['id'])
            out = {'ok': True, 'acked_id': acked if acked >= 0 else C.last_id, 'applied_ack': acks,
                   'commands': [c for c in C.pending if c['id'][0] == 'C' and c['id'] not in C.applied],
                   'settings': [c for c in C.pending if c['id'][0] in ('S','V') and c['id'] not in C.applied]}
        C.n += 1; C.echo[C.n] = out
        s.send_response(302); s.send_header('Location', 'http://%s:%d/echo/%d' % (LAN_IP, CPORT, C.n)); s.send_header('Content-Length', '0'); s.end_headers()
    def do_GET(s):
        n = int(s.path.rsplit('/', 1)[1]); b = json.dumps(C.echo.get(n, {'ok': False})).encode()
        s.send_response(200); s.send_header('Content-Length', str(len(b))); s.end_headers(); s.wfile.write(b)

for port, h in ((DPORT, DH), (CPORT, CH)):
    srv = HTTPServer(('127.0.0.1' if h is DH else LAN_IP, port), h); threading.Thread(target=srv.serve_forever, daemon=True).start()

TMP = tempfile.mkdtemp(prefix='agent_it_')
CONF = os.path.join(TMP, 'agent.conf'); STATE = os.path.join(TMP, 'agent.state'); SHIMLOG = os.path.join(TMP, 'shim.log')
os.makedirs(os.path.join(TMP, 'bin'))
real_wget = shutil.which('wget')
with open(os.path.join(TMP, 'bin', 'wget'), 'w') as f:      # logs argv so we can prove the key is never on a command line
    f.write('#!/bin/sh\necho "$@" >> %s\nexec %s "$@"\n' % (SHIMLOG, real_wget))
os.chmod(os.path.join(TMP, 'bin', 'wget'), 0o755)
def write_conf(mode=0o600, extra=''):
    with open(CONF, 'w') as f:
        f.write('cloud_url=https://script.google.com/macros/s/HOST_TEST/exec\nlan_test_url=http://%s:%d/exec\nallow_insecure_lan=1\nhttp_client=wget\ndevice_key=%s\ndevice_id=coop1\ndaemon_port=%d\ndaemon_token=%s\nstate_file=%s\ntmp_dir=%s/run\nlocal_status_file=%s/agent.status\nsync_interval_s=10\nhttp_timeout_s=8\nbatch_max=100\n%s' % (LAN_IP, CPORT, KEY, DPORT, DTOK, STATE, TMP, TMP, extra))
    os.chmod(CONF, mode)
def agent(n=1):
    env = dict(os.environ, PATH=os.path.join(TMP, 'bin') + ':' + os.environ['PATH'])
    last = None
    for _ in range(n): last = subprocess.run([AGENT, '-c', CONF, '-1'], capture_output=True, text=True, env=env, timeout=60)
    return last
write_conf()
T0 = int(time.time()) - 3600
T0 -= T0 % 60          # align to a minute boundary so the 1-per-minute buckets are deterministic
D.state['ts'] = T0

# 1. permissions of the secret file
write_conf(0o644); r = agent()
ok(r.returncode != 0 and 'chmod 600' in r.stderr, 'agent refuses a world-readable agent.conf')
write_conf(0o600)

# 2. telemetry decimation + first sync
for k in range(6): D.add('telemetry', T0 + k * 10, temp_in=24 + k / 10)       # six samples inside one minute
D.add('alarm', T0 + 65, type='RAISED', level='CRITICAL', name='high_temp')
for k in range(3): D.add('telemetry', T0 + 70 + k * 20, temp_in=25)
r = agent(2)           # 1st cycle adopts the daemon epoch, 2nd uploads
ok(os.path.exists(STATE), 'state file written')
sent = [e for e in C.rows]
tel = [e for e in sent if e['kind'] == 'telemetry']
ok(len(sent) == 3 and len(tel) == 2, 'telemetry decimated to 1/min (6+3 samples -> 2), alarm kept (%d rows)' % len(sent))
ok(sent[0]['ts'] == T0, 'ORIGINAL timestamp preserved')
ok(C.reqs[-1]['health']['daemon_ok'] is True and C.reqs[-1]['device'] == 'coop1', 'health + device id in request')
ok(isinstance(C.reqs[-1].get('state'), dict) and C.reqs[-1]['state']['board']['device_id'] == 'coop1' and C.reqs[-1]['state']['board']['agent'] == '9.0.0', '6e2 complete enriched daemon state is included in every sync')
board_reqs=[q for q in C.reqs if isinstance(q.get('board_details'),dict)]
bd=board_reqs[0].get('board_details') if board_reqs else None
ok(isinstance(bd,dict) and bd.get('sampled_at') and bd.get('uptime_s') is not None and len(json.dumps(bd).encode())<=8192, '6f bounded board diagnostics (clock, uptime, memory, kernel, GPIO) included on the scheduled sync')
ok(C.samples and C.samples[0]['temp_in'] == 22.5 and C.samples[0]['humidity'] == 60.0, '6e2 real sensor values are uploaded as a telemetry sample')
cursor = [l for l in open(STATE) if l.startswith('cursor=')][0].strip()
ok(cursor == 'cursor=10', 'cursor advanced past decimated events (%s)' % cursor)

# 2b. Fix 6b: daemon protocol = contract C (header, query names, seq)
ok(len(D.auth) > 0 and all(a == (DTOK, None) for a in D.auth), 'daemon calls carry X-Auth-Token and NO Authorization header (%d calls)' % len(D.auth))
ok(all('max=' in q and 'limit' not in q for q in D.queries), 'events poll uses ?since=&max= (no limit)')
ok(all(e.get('id') is not None and 'seq' not in e for e in C.rows), 'events reach the cloud with id (= daemon seq), no seq member')
ok([e['id'] for e in C.rows][:3] == [1, 7, 8], 'cloud ids are the daemon seq numbers (1, 7, 8 after decimation: %s)' % [e['id'] for e in C.rows][:3])

# 3. key never on a command line
args = open(SHIMLOG).read()
ok(KEY not in args, 'secret key never appears in wget argv')
ok(not any(os.path.exists(os.path.join(TMP, 'run', n)) for n in ('poultry-agent.req',)), 'temp request file (holds the key) removed')

# 4. nothing new -> no duplicate upload of old events
before = len(C.rows); agent(); ok(len(C.rows) == before, 'no re-upload when nothing is new')
ok(len(C.samples) == 1, 'telemetry sample timestamp ID prevents duplicate sample uploads across retries')
D.state['ts'] = T0 + 20; agent(); ok(len(C.samples) == 1, '6e2 sensor sample is decimated inside the same configured minute bucket')
D.state['ts'] = T0 + 60; agent(); ok(len(C.samples) == 2 and C.samples[-1]['ts'] == T0 + 60, '6e2 next telemetry sample is uploaded when the 60-second bucket advances')
D.state_mode = 'err500'; D.add('config', T0 + 500, key='state_snapshot_failure_test', value=1); before_cfg = len([e for e in C.rows if e['kind'] == 'config']); r = agent()
ok(r.returncode == 0 and len([e for e in C.rows if e['kind'] == 'config']) == before_cfg + 1 and 'state' not in C.reqs[-1], '6e2 state endpoint failure does not block event store-and-forward')
D.state_mode = 'ok'

# 5. cloud offline: store-and-forward
C.fail = True
for k in range(5): D.add('power', T0 + 3000 + k, to='GEN_START' if k == 0 else 'ON_GEN')
r = agent()
ok(r.returncode == 3, 'cycle reports failure while cloud is down (rc=%d)' % r.returncode)
cur2 = [l for l in open(STATE) if l.startswith('cursor=')][0].strip()
ok(cur2 == 'cursor=11', 'cursor NOT advanced while offline')
C.fail = False
r = agent(); ok(len([e for e in C.rows if e['kind'] == 'power']) == 5, 'backlog uploaded after reconnect')
ok([e['ts'] for e in C.rows if e['kind'] == 'power'][0] == T0 + 3000, 'backlog keeps original timestamps')

# 6. large backlog -> several batches without waiting
for k in range(250): D.add('alarm', T0 + 4000 + k, type='CLEARED', name='n%d' % k)
n0 = len(C.reqs); agent(4)
ok(len([e for e in C.rows if e['kind'] == 'alarm']) == 251, 'all 250 backlog events delivered in batches of <=100 (%d reqs)' % (len(C.reqs) - n0))

# 7. commands: forwarded exactly once, 'applied at' reported
C.pending = [{'id': 'C1', 'cmd': 'ack_alarm', 'args': {'alarm': 'high_temp'}, 'by': 'operator', 'ttl_s': 200}]
agent(); agent()
ok(len(D.commands) == 1 and D.commands[0]['cmd'] == 'ack_alarm', 'command forwarded to daemon /api/command')
ok('C1' in C.applied and C.applied['C1']['ok'] is True and C.applied['C1']['applied_at'] > 1.5e9, "'applied at' reported back to cloud")
agent(2); ok(len(D.commands) == 1, 'cloud re-offering the same command is NOT forwarded twice')

# 8. refusal by the daemon is reported, not hidden
D.refuse.add('reset_power'); C.pending.append({'id': 'C2', 'cmd': 'reset_power', 'args': {}, 'by': 'admin', 'ttl_s': 100}); agent(2)
ok(C.applied['C2']['ok'] is False and 'interlock' in C.applied['C2']['msg'], 'daemon refusal reported with its message')

# 8b. Fix 6c: flat body, 202 + poll, other states
ok(D.commands[0] == {'id': 'C1', 'cmd': 'ack_alarm', 'value': 'high_temp'}, 'command flattened: args.alarm -> value, no args/by/ttl_s sent (%s)' % D.commands[0])
ok(D.polls > 0, 'agent polls GET /api/command/<id> for the result (%d polls)' % D.polls)
C.pending.append({'id': 'C4', 'cmd': 'set_fan_mode', 'args': {'channel': 'fan2', 'value': 'MANUAL_OFF', 'duration_s': 300}, 'by': 'operator', 'ttl_s': 200}); agent(2)
ok(D.cstate['C4'] == {'id': 'C4', 'cmd': 'set_fan_mode', 'channel': 'fan2', 'value': 'MANUAL_OFF', 'duration_s': 300}, 'set_fan_mode: channel, value, duration_s flattened')
C.pending.append({'id': 'C5', 'cmd': 'mute_alarm', 'args': {'minutes': 30}, 'by': 'operator'}); C.pending.append({'id': 'C6', 'cmd': 'set_feeder', 'args': {'channel':'main_feeder','value':'ON'}, 'by': 'operator'}); agent(2)
ok(D.cstate['C5'] == {'id': 'C5', 'cmd': 'mute_alarm', 'value': 30}, 'mute_alarm: args.minutes -> value')
ok(D.cstate['C6'] == {'id': 'C6', 'cmd': 'set_feeder', 'channel':'main_feeder', 'value':'ON'}, 'manual feeder channel/value flattened without automatic command translation')
ok(C.applied['C4']['ok'] is True and C.applied['C4']['applied_at'] > 1.5e9, 'applied_at comes from the poll result')
D.stay.add('C7'); C.pending.append({'id': 'C7', 'cmd': 'set_feeder', 'args': {'channel':'feed_line1','value':'OFF'}, 'by': 'operator'}); n0 = len([c for c in D.commands if c['id'] == 'C7'])
t0 = time.time(); agent(1); dt = time.time() - t0
ok('C7' not in C.applied, 'still-queued command is NOT reported as done')
D.stay.discard('C7'); agent(2)
ok(C.applied['C7']['ok'] is True and len([c for c in D.commands if c['id'] == 'C7']) == 1, 'queued command: result reported on a later sync, executed once')
D.expire.add('C8'); C.pending.append({'id': 'C8', 'cmd': 'set_feeder', 'args': {'channel':'feed_line1','value':'OFF'}, 'by': 'operator'}); agent(2)
ok(C.applied['C8']['ok'] is False and C.applied['C8'].get('state') == 'expired', 'expired at the daemon -> reported ok=false state=expired')
open(STATE, 'a').write('r=C90|2|0|0|0|\n'); C.pending.append({'id': 'C90', 'cmd': 'set_feeder', 'args': {'channel':'feed_line1','value':'OFF'}, 'by': 'operator'}); n_c = len(D.commands); agent(2)
ok(len(D.commands) == n_c and C.applied['C90'].get('state') == 'unknown', 'daemon forgot the id (404): reported unknown, NOT sent again')

# 8c. kill -9 while the agent waits for the result: after the restart the command is NOT sent again
D.stay.add('C95'); C.pending.append({'id': 'C95', 'cmd': 'set_feeder', 'args': {'channel':'feed_line1','value':'OFF'}, 'by': 'operator'})
env_k = dict(os.environ, PATH=os.path.join(TMP, 'bin') + ':' + os.environ['PATH'])
pk = subprocess.Popen([AGENT, '-c', CONF, '-1'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env_k)
for _ in range(100):
    if 'C95' in D.cstate and D.polls > 0: break
    time.sleep(0.1)
time.sleep(0.5); pk.kill(); pk.wait()
ok(len([c for c in D.commands if c['id'] == 'C95']) == 1 and 'C95' not in C.applied, 'agent killed (kill -9) while waiting: daemon has the command once, cloud has no result yet')
D.stay.discard('C95'); agent(2)
ok(len([c for c in D.commands if c['id'] == 'C95']) == 1 and D.dups == 0, 'after kill -9 + restart the command is NOT sent a second time')
ok(C.applied.get('C95', {}).get('ok') is True, 'after restart the agent finds the result by polling and reports it')

# 9. Fix 6d: settings = GET /api/settings (version), then PUT {"base_version":V, key:value}; never POST
def setting(i, name, value, n=2):
    C.pending.append({'id': 'S%d' % i, 'name': name, 'value': value, 'by': 'admin', 'ttl_s': 1000}); agent(n)
    return C.applied.get('S%d' % i, {})
v0 = D.sver; g0 = D.sget; p0 = len(D.puts)
a = setting(1, 'target_c', 22.5)
ok(D.sget == g0 + 3 and len(D.puts) == p0 + 1 and D.puts[-1] == {'base_version': v0, 'target_c': 22.5}, 'settings read-back + one scalar GET, then one PUT with matching base_version and only that key (%s)' % D.puts[-1])
ok(a.get('ok') is True and a['applied_at'] > 1.5e9 and D.sdoc['target_c'] == 22.5, "setting applied + 'applied at' reported, daemon value changed")
ok(D.posts_settings == 0, 'agent never uses POST /api/settings any more')
n_p = len(D.puts); agent(2); ok(len(D.puts) == n_p, 'cloud re-offering the same setting is NOT sent twice')

a = setting(2, 'temp.target_c', 23.0)
ok(D.puts[-1] == {'base_version': D.sver - 1, 'target_c': 23.0} and a.get('ok') is True, 'contract-E name temp.target_c -> flat key target_c (same unit)')
a = setting(3, 'fans.3.role', 'CYCLE')
ok(D.puts[-1]['fans'] == [{'id': 3, 'role': 'CYCLE'}] and len(D.puts[-1]) == 2 and a.get('ok') is True, 'fans.3.role -> {"fans":[{"id":3,"role":"CYCLE"}]} (merge by id)')
a = setting(4, 'fans.5.installed', True)
ok(D.puts[-1]['fans'] == [{'id': 5, 'installed': True}] and a.get('ok') is True, 'fans.5.installed true -> bool, not a string')
a = setting(5, 'cycle_on_s', 99999999)
ok(a.get('ok') is True and 'clamped' in a['msg'] and 'cycle_on_s' in a['msg'], 'clamped value: applied, and the cloud is told which key was clamped (%s)' % a.get('msg'))

# 9a. Versioned full contract-E document is forwarded atomically with the original base_version.
full_fans = [{'id': i, 'installed': True, 'role': 'CYCLE' if i > 8 else 'TEMP', 'mode': 'AUTO', 'group': (i - 1) // 4, 'offset_c': 0.0} for i in range(1, 17)]
full_doc = {'cycle': {'x_on_min': 2, 'y_off_min': 3},
            'temp': {'target_c': 26.5, 'age_curve': [{'day': 0, 'target_c': 31.0}, {'day': 14, 'target_c': 27.0}]},
            'lights': {'program': [{'from_day': 0, 'on_h': 6, 'off_h': 20}]}, 'fans': full_fans}
p1 = len(D.puts); C.pending.append({'id':'V2','version':D.sver + 1,'base_version':D.sver,'settings':full_doc,'by':'admin','ttl_s':1000}); agent(2)
ok(len(D.puts) == p1 + 1 and D.puts[-1].get('base_version') == D.sver - 1 and D.puts[-1].get('temp') == full_doc['temp'], 'versioned contract document forwarded in one PUT with original base_version')
ok(C.applied.get('V2', {}).get('ok') is True and D.sdoc['target_c'] == 26.5 and D.sdoc['cycle_on_s'] == 120 and D.sdoc['cycle_off_s'] == 180, 'mock contract adapter applied mapped temperature and cycle units')
ok(len(D.sdoc.get('fans', [])) == 16 and D.sdoc.get('use_age_curve') is True and len(D.sdoc.get('light_prog', [])) == 1, 'mock contract adapter applied all 16 fans, age curve and flock-day lights')
# Unknown/unsupported keys must reject the entire document and never partially apply.
prev_ver, prev_target = D.sver, D.sdoc['target_c']; p1 = len(D.puts)
C.pending.append({'id':'V3','version':D.sver + 1,'base_version':D.sver,'settings':{'temp':{'target_c':29.0,'stage_groups':[{'id':1}]}},'by':'admin','ttl_s':1000}); agent(2)
ok(len(D.puts) == p1 + 1 and C.applied.get('V3', {}).get('ok') is False and 'stage_groups' in C.applied['V3'].get('msg','') and D.sver == prev_ver and D.sdoc['target_c'] == prev_target, 'unsupported contract key rejected atomically (no partial apply)')
# A stale version from the queued request is sent unchanged and is not retried against a new version.
p1 = len(D.puts); C.pending.append({'id':'V4','version':D.sver + 1,'base_version':max(0,D.sver - 1),'settings':{'temp':{'target_c':27.0}},'by':'admin','ttl_s':1000}); agent(2)
ok(len(D.puts) == p1 + 1 and C.applied.get('V4', {}).get('ok') is False and 'conflict' in C.applied['V4'].get('msg','') and D.sver == prev_ver, 'stale full-document base_version rejected without overwrite or retry')

# 9b. 409: someone changed the settings between our GET and our PUT -> read again, retry ONCE
g1 = D.sget; p1 = len(D.puts); D.stale = 1
a = setting(6, 'temp_step_c', 1.5)
ok(a.get('ok') is True and D.sget == g1 + 4 and len(D.puts) == p1 + 2 and D.puts[-1]['base_version'] == D.sver - 1, '409 stale: one re-read + retry after sync read-backs, applied (4 total GET, 2 PUT)')
ok(D.sdoc['temp_step_c'] == 1.5, 'the retried value really is in the daemon')
g1 = D.sget; p1 = len(D.puts); D.stale = 5
a = setting(7, 'temp_step_c', 2.5)
ok(a.get('ok') is False and 'kept changing' in a['msg'] and len(D.puts) == p1 + 2 and D.sdoc['temp_step_c'] == 1.5, 'second 409: NOT applied, reported, exactly 2 PUTs (retry only once)')
D.stale = 0

# 9c. 422: the daemon refuses -> rejected with the daemon text, nothing retried
D.bad['target_c'] = 'must be below critical_c'; p1 = len(D.puts)
a = setting(8, 'target_c', 41.0)
ok(a.get('ok') is False and 'critical_c' in a['msg'] and len(D.puts) == p1 + 1, '422 invalid: rejected with the daemon message, one PUT, no retry (%s)' % a.get('msg'))
D.bad.clear()

# 9d. refused by the agent itself: the daemon never sees a PUT
p1 = len(D.puts)
r_unknown = setting(9, 'nosuch_key', 1); r_type = setting(10, 'pad_enable', 1); r_arr = setting(11, 'curve', 5); r_ver = setting(12, 'version', 99)
r_dot = setting(13, 'cycle.x_on_min', 5); r_fan = setting(14, 'fans.17.role', 'TEMP'); r_fld = setting(15, 'fans.2.id', 5); r_ftype = setting(16, 'fans.2.role', 3)
ok(all(x.get('ok') is False for x in (r_unknown, r_type, r_arr, r_ver, r_dot, r_fan, r_fld, r_ftype)) and len(D.puts) == p1, 'unknown key / wrong type / array / counter / unmapped dotted name / fan 17 / fan field id / fan role number: all refused by the agent, no PUT')
ok('unknown setting' in r_unknown['msg'] and 'type' in r_type['msg'] and 'not a single-value' in r_arr['msg'] and 'not a setting' in r_ver['msg'], 'each refusal says why (%s | %s)' % (r_unknown['msg'], r_type['msg']))
a = setting(17, 'target_c', 'warm')
ok(a.get('ok') is False and 'type' in a['msg'] and len(D.puts) == p1, 'a string for a number setting is refused')

# 9e. daemon dies / closes the connection during the PUT: outcome unknown, NOT retried; not reachable at GET: not sent
p1 = len(D.puts); D.drop_put = True
a = setting(18, 'temp_step_c', 3.0)
ok(a.get('ok') is False and a.get('state') == 'unknown' and len(D.puts) == p1 + 1, 'connection lost during the PUT: reported unknown, exactly one PUT (never replayed)')
D.drop_put = False; agent(2); ok(len(D.puts) == p1 + 1, 'and it is not sent again on later cycles')
p1 = len(D.puts); D.drop_get = True
a = setting(19, 'temp_step_c', 3.0)
ok(a.get('ok') is False and a.get('state') is None and 'not sent' in a['msg'] and len(D.puts) == p1, 'daemon not answering the GET: reported "not sent", no PUT')
D.drop_get = False

# 9f. crash between "mark" and "result" for a setting: unknown, never replayed
open(STATE, 'a').write('r=S77|0|0|0|0|\n'); C.pending.append({'id': 'S77', 'name': 'target_c', 'value': 20.0, 'by': 'admin', 'ttl_s': 100}); p1 = len(D.puts); agent(2)
ok(len(D.puts) == p1 and C.applied['S77'].get('state') == 'unknown', 'interrupted setting reported unknown and NOT replayed (at-most-once)')

# 10. hostile / malformed requests from the cloud are refused locally
n_h = len(D.commands)
C.pending.append({'id': 'C3', 'cmd': 'rm -rf /', 'args': {}, 'by': 'x'}); C.pending.append({'id': 'X9', 'cmd': 'set_feeder', 'args': {'channel':'main_feeder','value':'OFF'}}); agent(2)
ok(len(D.commands) == n_h and C.applied['C3']['ok'] is False and 'malformed' in C.applied['C3']['msg'], 'malformed command name refused by the agent, daemon never sees it')
ok(not any(c.get('id') == 'X9' for c in D.commands), 'bad request id ignored')

# 11. crash between "mark" and "result" -> unknown, never replayed
st = open(STATE).read() + 'r=C77|0|0|0|0|\n'; open(STATE, 'w').write(st)
C.pending.append({'id': 'C77', 'cmd': 'set_feeder', 'args': {'channel':'feed_line2','value':'OFF'}, 'by': 'operator', 'ttl_s': 100}); n_before = len(D.commands); agent(2)
ok(len(D.commands) == n_before and C.applied['C77']['ok'] is False and 'unknown' in json.dumps(C.applied['C77']), 'interrupted request reported as unknown and NOT replayed (at-most-once)')

# 12. daemon down: still heartbeats, cloud learns daemon_ok=false
D_saved = DPORT
write_conf(extra=''); open(CONF, 'a').write('daemon_port=1\n'); os.chmod(CONF, 0o600)
n0 = len(C.reqs); r = agent()
ok(len(C.reqs) == n0 + 1 and C.reqs[-1]['health']['daemon_ok'] is False, 'daemon unreachable: heartbeat still sent with daemon_ok=false')
write_conf()

# 13. daemon renumbered (new epoch): restart from 0, cloud accepts new epoch
D.events = []; D.epoch = 'boot2'; D.commands.clear()
D.add('alarm', T0 + 9000, type='RAISED', level='WARNING', name='after_reboot'); agent(3)
ok(any(e.get('name') == 'after_reboot' for e in C.rows), 'daemon epoch change handled (cursor reset, event delivered)')


# 13b. BusyBox-like wget: does NOT follow the 302 correctly (re-POSTs -> 405). The agent must read the
#      reply via the Location header with a plain GET.  Simulated with GNU wget --max-redirect=0 for POSTs.
write_conf()
os.makedirs(os.path.join(TMP, 'bin2'), exist_ok=True)
with open(os.path.join(TMP, 'bin2', 'wget'), 'w') as f:
    f.write('#!/bin/sh\ncase "$*" in *--post-file*) exec %s --max-redirect=0 "$@";; *) exec %s "$@";; esac\n' % (real_wget, real_wget))
os.chmod(os.path.join(TMP, 'bin2', 'wget'), 0o755)
D.add('alarm', T0 + 9100, type='CLEARED', name='via_fallback')
env2 = dict(os.environ, PATH=os.path.join(TMP, 'bin2') + ':' + os.environ['PATH'])
for _ in range(2): subprocess.run([AGENT, '-c', CONF, '-1'], capture_output=True, text=True, env=env2, timeout=60)
ok(any(e.get('name') == 'via_fallback' for e in C.rows), 'redirect fallback: reply fetched from Location with plain GET (non-following wget)')
C.pending = [{'id': 'C50', 'cmd': 'set_feeder', 'args': {'channel':'feed_line3','value':'ON'}, 'by': 'operator', 'ttl_s': 100}]
for ix in range(3):
    try:
        started=time.time(); rr=subprocess.run([AGENT, '-c', CONF, '-1'], capture_output=True, text=True, env=env2, timeout=15)
        print('DEBUG C50 cycle',ix,'rc',rr.returncode,'elapsed',round(time.time()-started,2),'stderr',rr.stderr[-600:],flush=True)
    except subprocess.TimeoutExpired as ex:
        print('DEBUG C50 timed out',ix,'stdout',ex.stdout,'stderr',ex.stderr,flush=True); raise
ok('C50' in C.applied and sum(1 for c in D.commands if c.get('id') == 'C50') == 1, 'command round trip also works through the fallback path, forwarded once')

# 13c. curl as the HTTPS client
write_conf(extra='http_client=curl\n')
D.add('alarm', T0 + 9200, type='CLEARED', name='via_curl'); agent(2)
ok(any(e.get('name') == 'via_curl' for e in C.rows), 'http_client=curl works with verified HTTPS policy; LAN test uses an explicitly enabled RFC1918 mock and follows 302 with GET')
write_conf()

# 13d. auto detection with only wget on PATH (no curl): choose wget and retain 302 fallback support.
write_conf(extra='http_client=auto\n')
D.add('alarm', T0 + 9300, type='CLEARED', name='via_auto_wget')
env_wget_only = dict(os.environ, PATH=os.path.join(TMP, 'bin'))
for _ in range(2): subprocess.run([AGENT, '-c', CONF, '-1'], capture_output=True, text=True, env=env_wget_only, timeout=60)
ok(any(e.get('name') == 'via_auto_wget' for e in C.rows), 'http_client=auto selects wget only for an explicitly enabled RFC1918 LAN test when curl is absent from PATH')
write_conf()

# 14. wrong key
C.fail = False
txt = open(CONF).read().replace(KEY, 'z' * 64)
open(CONF, 'w').write(txt); os.chmod(CONF, 0o600)
r = agent(); ok(r.returncode == 3 and 'refused the request: auth' in r.stderr, 'auth error from cloud is logged, key never printed')
ok('z' * 20 not in r.stderr, 'key not in log output')


# ======================================================================= Fix 6e1: net{} and board.agent filled by the agent
write_conf()
AGENT_VER = __import__('re').search(r'#define AGENT_VERSION\s+"([^"]+)"', open(os.path.join(HERE, 'agent', 'agent.c')).read()).group(1)
FX = os.path.join(TMP, 'netfx'); os.makedirs(FX)
def fx(path, text):
    p = os.path.join(FX, path); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'w').write(text)
ROUTE_HDR = 'Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n'
def route(*rows): fx('route', ROUTE_HDR + ''.join('%s\t%s\t%s\t%s\t0\t0\t%d\t%s\t0\t0\t0\n' % r for r in rows))
def netconf(extra=''):      # the agent reads its network facts from the fixture dir; interface "lo" so the address is the real 127.0.0.1
    write_conf(extra='net_iface=lo\nnet_sys_dir=%s/sys\nnet_route_file=%s/route\nnet_interfaces_file=%s/interfaces\nnet_proc_dir=%s/proc\n%s' % (FX, FX, FX, FX, extra))
def show(extra='', conf=True):
    if conf: netconf(extra)
    r = subprocess.run([AGENT, '-c', CONF, '-S'], capture_output=True, text=True, timeout=30)
    try: j = json.loads(r.stdout)
    except Exception: j = None
    return r, j
fx('sys/lo/operstate', 'up\n'); route(('lo', '00000000', '0101A8C0', '0003', 100, '00000000')); fx('interfaces', 'auto lo\niface lo inet dhcp\n'); os.makedirs(os.path.join(FX, 'proc'))
r, j = show()
ok(r.returncode == 0 and j is not None, '6e1 -S prints one JSON document (exit %d)' % r.returncode)
ok(j['net'] == {'eth0': 'UP', 'ip': '127.0.0.1', 'gw': '192.168.1.1', 'dhcp': True, 'internet': None, 'cloud_ok': None},
   '6e1 net{}: link UP, address read from the kernel, gateway from the route table, DHCP from the interfaces file, internet and cloud_ok null (got %s)' % j['net'])
ok(j['board']['agent'] == AGENT_VER and j['board']['device_id'] == 'coop1', '6e1 board.agent = agent version, board.device_id = agent.conf device_id')
def strip(d): d = json.loads(json.dumps(d)); d.pop('net', None); [d['board'].pop(k, None) for k in ('agent', 'device_id')]; return d
ok(strip(j) == strip(D.state) and j['board']['daemon'] == D.state['board']['daemon'] and j['board']['uptime_s'] == D.state['board']['uptime_s'],
   '6e1 every other key of the daemon state is passed through unchanged (incl. board.daemon, uptime_s, firmware null)')
ok(list(j) == list(D.state) and list(j['board']) == list(D.state['board']), '6e1 key order of the daemon state is kept')
ok(j['board']['firmware'] is None, '6e1 board.firmware stays null (the agent cannot read it)')
# link state
for txt, want, car in (('down\n', 'DOWN', None), ('lowerlayerdown\n', 'DOWN', None), ('dormant\n', None, None), ('unknown\n', 'UP', '1\n'), ('unknown\n', 'DOWN', '0\n'), ('unknown\n', None, None)):
    fx('sys/lo/operstate', txt)
    if car is not None: fx('sys/lo/carrier', car)
    elif os.path.exists(os.path.join(FX, 'sys/lo/carrier')): os.remove(os.path.join(FX, 'sys/lo/carrier'))
    r, j = show(); ok(j['net']['eth0'] == want, '6e1 operstate %r carrier %r -> eth0 %r (got %r)' % (txt.strip(), (car or '').strip(), want, j['net']['eth0']))
shutil.rmtree(os.path.join(FX, 'sys')); r, j = show()
ok(j['net']['eth0'] is None and j['net']['ip'] == '127.0.0.1', '6e1 no /sys entry: eth0 null, the other facts still read')
fx('sys/lo/operstate', 'up\n')
# gateway
route(('lo', '00000000', '0101A8C0', '0003', 100, '00000000'), ('lo', '00000000', '0200A8C0', '0003', 50, '00000000'))
r, j = show(); ok(j['net']['gw'] == '192.168.0.2', '6e1 two default routes: the lowest metric wins (192.168.0.2)')
route(('lo', '00000000', '0101A8C0', '0001', 100, '00000000'))
r, j = show(); ok(j['net']['gw'] is None, '6e1 a default route without the GATEWAY flag is not a gateway')
route(('eth9', '00000000', '0101A8C0', '0003', 10, '00000000'), ('lo', '0000A8C0', '00000000', '0001', 0, '00FFFFFF'))
r, j = show(); ok(j['net']['gw'] is None, '6e1 another interface default route and a non-default route are ignored')
os.remove(os.path.join(FX, 'route')); r, j = show(); ok(j['net']['gw'] is None and r.returncode == 0, '6e1 no route file: gw null')
route(('lo', '00000000', '0101A8C0', '0003', 100, '00000000'))
# dhcp
fx('interfaces', 'auto lo\niface lo inet static\n  address 10.0.0.5\n'); r, j = show(); ok(j['net']['dhcp'] is False, '6e1 interfaces file says static -> dhcp false')
fx('interfaces', 'iface lo inet manual\n'); r, j = show(); ok(j['net']['dhcp'] is None, '6e1 interfaces file says manual -> dhcp unknown (null)')
fx('interfaces', 'iface eth7 inet dhcp\n'); r, j = show(); ok(j['net']['dhcp'] is None, '6e1 a stanza for another interface is not ours -> null')
os.remove(os.path.join(FX, 'interfaces'))
fx('proc/812/cmdline', 'udhcpc\0-i\0lo\0-f\0'); fx('proc/900/cmdline', 'sh\0-c\0udhcpc lo\0'); fx('proc/self/cmdline', 'udhcpc\0-i\0lo\0')
r, j = show(); ok(j['net']['dhcp'] is True, '6e1 no interfaces file, a running udhcpc names the interface -> dhcp true')
shutil.rmtree(os.path.join(FX, 'proc/812')); fx('proc/813/cmdline', '/sbin/udhcpc\0-i\0eth7\0'); r, j = show()
ok(j['net']['dhcp'] is None, '6e1 a DHCP client for another interface, and a shell that only mentions udhcpc, do not count -> null')
shutil.rmtree(os.path.join(FX, 'proc')); os.makedirs(os.path.join(FX, 'proc')); r, j = show(); ok(j['net']['dhcp'] is None, '6e1 nothing found -> dhcp null (never guessed)')
# internet probe: a TCP connect to the configured IPv4:port
lst = __import__('socket').socket(); lst.bind(('127.0.0.1', 0)); lst.listen(5); lport = lst.getsockname()[1]
r, j = show('internet_probe=127.0.0.1:%d\n' % lport); ok(j['net']['internet'] is True, '6e1 internet_probe reachable -> true')
lst.close()
r, j = show('internet_probe=127.0.0.1:%d\n' % lport); ok(j['net']['internet'] is False, '6e1 internet_probe refused -> false')
for bad in ('internet_probe=not-an-address\n', 'internet_probe=127.0.0.1:0\n', 'internet_probe=127.0.0.1:99999\n', 'internet_probe=google.com:443\n'):
    r, j = show(bad); ok(j['net']['internet'] is None, '6e1 %s -> null (IPv4 literal only, no DNS, no guess)' % bad.strip())
r, j = show('net_iface=nonexist0\ninternet_probe=127.0.0.1:%d\n' % lport)
ok(j['net']['ip'] is None and j['net']['internet'] is False, '6e1 interface without an address + a probe target -> ip null, internet false (no address, no internet)')
for bad in ('../etc', 'a/b', '', 'x' * 16, '.', '..'):
    write_conf(extra='net_iface=%s\n' % bad); r = subprocess.run([AGENT, '-c', CONF, '-S'], capture_output=True, text=True, timeout=30)
    ok(r.returncode == 1 and 'bad net_iface' in r.stderr and r.stdout == '', '6e1 net_iface %r is refused at start (it becomes part of a file path)' % bad)
# daemon problems: no state is made up
for mode, why in (('err500', 'HTTP 500'), ('garbage', 'text that is not JSON'), ('array', 'a JSON array'), ('big', 'more than 20 KB'), ('drop', 'no answer')):
    D.state_mode = mode; r, j = show(); ok(r.returncode == 3 and r.stdout == '', '6e1 daemon state is %s -> exit 3, nothing printed (rc=%d)' % (why, r.returncode))
D.state_mode = 'ok'
r, j = show(extra='daemon_port=18099\n'); ok(r.returncode == 3 and r.stdout == '' and 'cannot read the daemon state' in r.stderr, '6e1 daemon not running -> exit 3, no state printed')
D.state_mode = 'ok'
# state shapes the agent has to survive
D.state_raw = b'{}'; r, j = show(); ok(j is not None and set(j) == {'net', 'board'} and j['board'] == {'device_id': 'coop1', 'agent': AGENT_VER}, '6e1 empty state {} -> net and board are added, still valid JSON')
D.state_raw = b'{ "ts" : 5 , "board" : { } }\n'; r, j = show(); ok(j is not None and j['ts'] == 5 and j['board'] == {'device_id': 'coop1', 'agent': AGENT_VER} and 'net' in j, '6e1 spaced JSON with an empty board object')
D.state_raw = b'{"ts":5,"board":null,"net":[1,2]}'; r, j = show(); ok(j is not None and j['board'] == {'device_id': 'coop1', 'agent': AGENT_VER} and isinstance(j['net'], dict), '6e1 board null / net not an object -> replaced by proper objects')
D.state_raw = json.dumps({'a': '} { "net": 1 "board" ', 'text': 'quote \" and \\ back', 'board': {'daemon': 'x', 'agent': None, 'uptime_s': 7}, 'z': [{'net': 'inner'}]}).encode()
r, j = show(); ok(j is not None and j['a'] == '} { "net": 1 "board" ' and j['z'] == [{'net': 'inner'}] and j['board'] == {'daemon': 'x', 'agent': AGENT_VER, 'uptime_s': 7, 'device_id': 'coop1'} and j['net']['ip'] == '127.0.0.1',
   '6e1 braces / key names inside strings and a nested "net" key do not confuse the merge')
D.state_raw = None
write_conf(extra='device_id=co"op\\1\n'); r, j = show(conf=False); ok(j is not None and j['board']['device_id'] == 'co"op\\1', '6e1 device_id with a quote and a backslash is escaped correctly')
D.state_raw = None; D.state_mode = 'ok'

# 7. production transport selection is deliberately fail-closed without verified HTTPS.
write_conf()
text = open(CONF).read()
text = text.replace('lan_test_url=http://%s:%d/exec\n' % (LAN_IP, CPORT), '')
text = text.replace('allow_insecure_lan=1\n', '')
text = text.replace('http_client=wget\n', 'http_client=auto\n')
open(CONF, 'w').write(text); os.chmod(CONF, 0o600)
no_curl_env = dict(os.environ, PATH=os.path.join(TMP, 'bin'))
r = subprocess.run([AGENT, '-c', CONF, '-S'], capture_output=True, text=True, env=no_curl_env, timeout=30)
ok(r.returncode == 0 and 'HTTPS client unavailable' in r.stderr and 'BusyBox wget' in r.stderr,
   'production https cloud_url refuses wget-only PATH when curl is absent; local status mode remains available (%s)' % r.stderr[-180:])
# Explicit wget is still rejected for Google HTTPS.
write_conf()
text = open(CONF).read().replace('lan_test_url=http://%s:%d/exec\n' % (LAN_IP, CPORT), '')
text = text.replace('allow_insecure_lan=1\n', '')
open(CONF, 'w').write(text); os.chmod(CONF, 0o600)
r = subprocess.run([AGENT, '-c', CONF, '-S'], capture_output=True, text=True, env=no_curl_env, timeout=30)
ok(r.returncode == 0 and 'wget is HTTP-test-only' in r.stderr,
   'explicit http_client=wget is refused for the real Google HTTPS endpoint')
# The unsafe LAN mode must reject public/non-RFC1918 and missing opt-in.
write_conf()
text = open(CONF).read().replace(LAN_IP, '8.8.8.8')
open(CONF, 'w').write(text); os.chmod(CONF, 0o600)
r = subprocess.run([AGENT, '-c', CONF, '-S'], capture_output=True, text=True, timeout=30)
ok(r.returncode != 0 and 'RFC1918' in r.stderr,
   'lan_test_url refuses public Internet IP even when allow_insecure_lan=1')
write_conf()
text = open(CONF).read().replace('allow_insecure_lan=1', 'allow_insecure_lan=0')
open(CONF, 'w').write(text); os.chmod(CONF, 0o600)
r = subprocess.run([AGENT, '-c', CONF, '-S'], capture_output=True, text=True, timeout=30)
ok(r.returncode != 0 and 'allow_insecure_lan=1' in r.stderr,
   'lan_test_url refuses plain HTTP when explicit allow flag is absent')

shutil.rmtree(TMP, ignore_errors=True)
print('\n%d passed, %d failed' % (passes, fails)); sys.exit(1 if fails else 0)
