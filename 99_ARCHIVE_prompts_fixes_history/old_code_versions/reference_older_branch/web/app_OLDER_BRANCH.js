// Poultry controller dashboard (GitHub Pages). Talks ONLY to the Apps Script backend (code.gs v9, contract docs/02 F).
// Times from the backend are epoch SECONDS. Every value from the backend is escaped before it reaches the page.
(() => {
'use strict';
const C = window.CONFIG || {};
const $ = (s, e = document) => e.querySelector(s), $$ = (s, e = document) => [...e.querySelectorAll(s)];
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const isNum = v => typeof v === 'number' && isFinite(v);
const num = (v, d = 1) => isNum(v) ? v.toFixed(d) : '—';
const p2 = n => String(n).padStart(2, '0'), sleep = ms => new Promise(r => setTimeout(r, ms));
const qs = new URLSearchParams(location.search);
const MOCK = !!C.MOCK || !C.APPS_SCRIPT_URL || qs.get('mock') === '1';
const POLL_MS = C.POLL_MS || 15000, CMD_POLL_MS = C.CMD_POLL_MS || 5000, CMD_TIMEOUT_S = C.CMD_TIMEOUT_S || 240;
const RANK = { viewer: 1, operator: 2, admin: 3 };
const TERMINAL = ['applied', 'rejected', 'expired', 'failed', 'unknown'];
let ROLE = null, busy = false, SNAP = null, SET = null, offline = false, authFail = false, LOG = null;
const can = r => (RANK[ROLE] || 0) >= RANK[r];

// ---------- time (IST, UTC+05:30) ----------
function ist(d) {
  const t = new Date(d.getTime() + 19800000), Y = t.getUTCFullYear(), M = p2(t.getUTCMonth() + 1), D = p2(t.getUTCDate()),
    T = `${p2(t.getUTCHours())}:${p2(t.getUTCMinutes())}:${p2(t.getUTCSeconds())}`;
  return { h: `${D}-${M}-${Y} ${T} IST`, iso: `${Y}-${M}-${D}T${T}+05:30` };
}
const fmt = ts => isNum(ts) && ts > 0 ? ist(new Date(ts * 1000)).h : '—';
const hhmm = ts => isNum(ts) && ts > 0 ? ist(new Date(ts * 1000)).h.slice(11, 16) : '—';
const mmss = s => `${p2(Math.floor(s / 60))}:${p2(Math.floor(s % 60))}`;
const ago = s => !isNum(s) ? '—' : s < 90 ? `${Math.round(s)} s ago` : s < 5400 ? `${Math.round(s / 60)} min ago` : `${(s / 3600).toFixed(1)} h ago`;
const dhms = s => `${Math.floor(s / 86400)} d ${p2(Math.floor(s % 86400 / 3600))}:${p2(Math.floor(s % 3600 / 60))}`;
setInterval(() => { const t = ist(new Date()); $('#clk').textContent = t.h; $('#clkiso').textContent = t.iso; }, 1000);

// ---------- API (POST text/plain: no CORS preflight; key in the body, never in a URL) ----------
const KEY = () => { try { return localStorage.getItem('pk') || ''; } catch (e) { return ''; } };
async function call(action, data = {}) {
  if (MOCK) return mock(action, data);
  const r = await fetch(C.APPS_SCRIPT_URL, { method: 'POST', headers: { 'Content-Type': 'text/plain;charset=utf-8' }, body: JSON.stringify({ key: KEY(), action, ...data }) });
  return r.json();
}
async function api(a, d) {
  try {
    const r = await call(a, d) || { ok: false, error: 'bad_reply' };
    offline = false;
    if (r.ok && RANK[r.role]) ROLE = r.role;
    if (r.ok === false && r.error === 'auth') { ROLE = null; authFail = true; }
    return r;
  } catch (e) { offline = true; return { ok: false, error: 'network', msg: 'no connection to the cloud' }; }
  finally { banner(); }
}
function askKey() {
  const k = prompt('Enter your access key (viewer / operator / admin):', KEY());
  if (k !== null) { try { localStorage.setItem('pk', k.trim()); } catch (e) { } ROLE = null; authFail = false; refresh(true); }
}
$('#keybtn').onclick = askKey;
$('#theme').onclick = () => { const r = document.documentElement, d = r.dataset.theme === 'dark' || (!r.dataset.theme && matchMedia('(prefers-color-scheme:dark)').matches); r.dataset.theme = d ? 'light' : 'dark'; };

// ---------- banners / lock / activity ----------
function banner() {
  const m = [];
  if (MOCK) m.push(['mock', 'MOCK DATA: simulated values, not your shed. Set APPS_SCRIPT_URL in config.js for live data.']);
  if (offline || !navigator.onLine) m.push(['warn', '⚠ No connection to the cloud: showing the last data received']);
  else if (authFail) m.push(['bad', '⚠ Access key not accepted: press 🔑 and enter your key']);
  else if (SNAP && SNAP.online === false) m.push(['bad', `⚠ Board OFFLINE: last report ${fmt(SNAP.last_report_ts)}. A command waits up to 5 min, then expires.`]);
  else if (SNAP && SNAP.daemon_ok === false) m.push(['bad', '⚠ The board is online but its control program does not answer']);
  const b = $('#banner');
  b.hidden = !m.length;
  b.innerHTML = m.map(([c, t]) => `<div class="${c}">${esc(t)}</div>`).join('');
}
function lock() { $$('[data-ctl]').forEach(e => { e.disabled = busy || !can(e.dataset.ctl || 'operator'); }); }
let ACT = []; try { ACT = JSON.parse(sessionStorage.getItem('act') || '[]'); if (!Array.isArray(ACT)) ACT = []; } catch (e) { ACT = []; }
function log(m) {
  ACT.unshift(`${ist(new Date()).h}  ${m}`); ACT = ACT.slice(0, 50);
  try { sessionStorage.setItem('act', JSON.stringify(ACT)); } catch (e) { }
  const e = $('#act'); if (e) e.innerHTML = ACT.map(esc).join('<br>');
}
function stage(t, c = '') { const b = $('#cmdbar'); b.hidden = !t; b.className = c; b.textContent = t; }

// Wait until every id is finished (applied / rejected / expired / ...). Returns {res:{id:status}} or {timeout:true}.
async function waitFor(ids, label, t0) {
  const res = {};
  for (;;) {
    if ((Date.now() - t0) / 1000 > CMD_TIMEOUT_S) return { timeout: true, res };
    await sleep(CMD_POLL_MS);
    let delivered = false;
    for (const id of ids) {
      if (res[id]) continue;
      const s = await api('command_status', { id });
      if (s.ok && TERMINAL.includes(s.state)) res[id] = s;
      else if (s.ok === false && s.error === 'not_found') res[id] = { state: 'unknown', msg: 'request not found' };
      else if (s.ok && s.state === 'delivered') delivered = true;
    }
    if (ids.every(i => res[i])) return { res };
    stage(`${delivered ? 'The board has it' : 'Waiting for the board'}: ${label}…` + (ids.length > 1 ? ` (${Object.keys(res).length}/${ids.length} done)` : ''));
  }
}
const why = s => s.state + (s.msg ? ': ' + s.msg : '');
async function run(cmd, args, confirmMsg, label, need = 'operator') {
  if (busy || !can(need)) return;
  if (confirmMsg && !confirm(confirmMsg)) return;
  busy = true; lock(); const t0 = Date.now();
  stage(`Sending: ${label}…`); log(`${label}: sending`);
  try {
    const r = await api('command', { cmd, args: args || {} });
    if (!r.ok) throw new Error(r.msg || r.error || 'refused');
    stage(`Sent: ${label}. Waiting for the board…`); log(`${label}: queued as ${r.id}`);
    const w = await waitFor([r.id], label, t0);
    if (w.timeout) { stage(`Still pending on the board: ${label} (${r.id}). See Logs → commands.`, 'warn'); log(`${label}: no answer yet after ${CMD_TIMEOUT_S} s (${r.id})`); }
    else {
      const s = w.res[r.id], n = Math.round((Date.now() - t0) / 1000);
      if (s.state !== 'applied') throw new Error(why(s));
      stage(`Done in ${n} s: ${label}`, 'ok'); log(`${label}: done in ${n} s (applied ${fmt(s.applied_at)})`);
    }
  } catch (e) { stage(`Failed: ${label} — ${e.message}`, 'bad'); log(`${label}: FAILED ${e.message}`); }
  finally { busy = false; lock(); setTimeout(() => { if (!busy) stage(''); }, 10000); refresh(true); }
}

// ---------- router / refresh ----------
const V = {}; let cur = '';
function route() {
  cur = (location.hash || '#dashboard').slice(1); if (!V[cur]) cur = 'dashboard';
  $$('#nav a').forEach(a => a.classList.toggle('on', a.hash === '#' + cur)); refresh(true);
}
addEventListener('hashchange', route);
let inFlight = null, again = false;
async function refresh(force) {
  if (inFlight) { again = again || !!force; return inFlight; }
  inFlight = (async () => {
    authFail = false;
    const s = await api('status'); if (s.ok) SNAP = s;
    if ((cur === 'fans' || cur === 'setpoints') && (force || !SET)) { const r = await api('settings_get'); SET = r.ok ? r : null; }
    if (cur === 'dashboard' || force) await V[cur]();
    lock(); banner();
  })();
  try { await inFlight; } finally { inFlight = null; }
  if (authFail && !MOCK) askKey();
  if (again) { again = false; return refresh(true); }
}
const editing = () => { const a = document.activeElement; return a && $('#view').contains(a) && /INPUT|SELECT/.test(a.tagName); };
setInterval(() => { if (!busy && cur === 'dashboard' && !document.hidden && !editing()) refresh(); }, POLL_MS);
addEventListener('focus', () => { if (!busy) refresh(); });
const view = h => { const v = $('#view'); v.oninput = v.onclick = null; v.innerHTML = h; };
const errCard = (t, r) => `<div class="alert">⚠ ${esc(t)}${r && (r.msg || r.error) ? ': ' + esc(r.msg || r.error) : ''}</div>`;
const roleNote = need => can(need) ? '' : `<small class="mut">Read-only: this needs the ${esc(need)} key (yours: ${esc(ROLE || 'none')}).</small>`;

// ---------- Dashboard ----------
function gauge(v, min, max, u, tg, lab) {
  const f = isNum(v) ? Math.max(0, Math.min(1, (v - min) / (max - min))) : 0, L = 157.08;
  return `<div class="card"><h3>${esc(lab)}</h3><svg viewBox="0 0 120 72" width="100%"><path d="M10 60A50 50 0 0 1 110 60" fill="none" stroke="var(--bd)" stroke-width="10" stroke-linecap="round"/>
 <path d="M10 60A50 50 0 0 1 110 60" fill="none" stroke="var(--ac)" stroke-width="10" stroke-linecap="round" stroke-dasharray="${f * L} ${L}"/>
 <text x="60" y="52" text-anchor="middle" style="font-size:20px;font-weight:700;fill:var(--fg)">${num(v)}${u}</text><text x="10" y="70">${min}</text><text x="110" y="70" text-anchor="end">${max}</text></svg>
 <div class="mut" style="text-align:center">${isNum(tg) ? 'target ' + num(tg) + u : ''}</div></div>`;
}
function trend(tr) {
  tr = (Array.isArray(tr) ? tr : []).filter(p => p && (isNum(p.temp) || isNum(p.rh)));
  if (tr.length < 2) return '<div class="mut">Not enough trend data yet</div>';
  const W = 600, H = 140, n = tr.length;
  const line = (k, a, b) => tr.map((p, i) => isNum(p[k]) ? `${(i / (n - 1) * W).toFixed(1)},${(H - Math.max(0, Math.min(1, (p[k] - a) / (b - a))) * H).toFixed(1)}` : '').filter(Boolean).join(' ');
  return `<svg viewBox="0 0 ${W} ${H + 14}" width="100%"><polyline fill="none" stroke="var(--bad)" stroke-width="2" points="${line('temp', 15, 40)}"/>
 <polyline fill="none" stroke="var(--ac)" stroke-width="2" points="${line('rh', 20, 100)}"/><text x="4" y="${H + 12}">${n} points from ${esc(hhmm(tr[0].ts))} to ${esc(hhmm(tr[n - 1].ts))} · <tspan style="fill:var(--bad)">temp 15–40 °C</tspan> · <tspan style="fill:var(--ac)">RH 20–100 %</tspan></text></svg>`;
}
const tile = (h, v, c = '') => `<div class="card"><h3>${esc(h)}</h3><div class="big ${c}">${v}</div></div>`;
const onoff = (b, c = 'ok') => b === true ? [`ON`, c] : b === false ? ['off', ''] : ['—', ''];
const DUR = [[900, '15 min'], [1800, '30 min'], [3600, '1 h'], [7200, '2 h'], [14400, '4 h']];
const durSel = id => `<select data-ctl id="${id}" title="How long">${DUR.map(([s, t]) => `<option value="${s}" ${s === 1800 ? 'selected' : ''}>${t}</option>`).join('')}</select>`;
function controls(fans) {
  const ids = fans.length ? fans.filter(f => f.installed).map(f => f.id) : Array.from({ length: 16 }, (_, i) => i + 1);
  return `<div class="card" style="margin-top:10px"><h3>Controls</h3>${roleNote('operator')}
 <div class="row"><b class="rl">Feed</b><button data-ctl id="bfs">🌾 Start feed</button><button data-ctl id="bfx">Stop feed</button><button data-ctl id="bfr">Reset feed alarm</button></div>
 <div class="row"><b class="rl">Lights</b><select data-ctl id="lsel"><option>AUTO</option><option>ON</option><option>OFF</option></select>${durSel('ldur')}<button data-ctl id="blt">Set lights</button></div>
 <div class="row"><b class="rl">One fan</b><select data-ctl id="fsel">${ids.map(i => `<option value="${esc(i)}">F${esc(p2(i))}</option>`).join('')}</select>
  <select data-ctl id="fmode"><option value="MANUAL_ON">ON</option><option value="MANUAL_OFF">OFF</option><option value="AUTO">AUTO (release)</option></select>${durSel('fdur')}<button data-ctl id="bfan">Set fan</button></div>
 <div class="row"><b class="rl">Alarms</b><button data-ctl id="back">Acknowledge all</button><button data-ctl id="bmute">Mute buzzer 1 h</button></div>
 <div class="row"><b class="rl">Generator</b><button data-ctl class="dng" id="bgen">Generator TEST RUN (10 min)</button><button data-ctl="admin" class="dng" id="bpw">Reset power fault</button>
  <small class="mut">The test run stops by itself. Stopping from here is not available yet.</small></div>
 <div class="row"><b class="rl">Clock</b><button data-ctl id="bclk">Set the board clock from the cloud</button></div>
 <p class="mut">Every command is a request: the board checks its safety rules and may refuse it.</p></div>`;
}
function bindControls() {
  const dur = id => +$('#' + id).value;
  $('#bfs').onclick = () => run('feed_start', {}, 'Start a feed cycle now?\nThe board still checks every safety block.', 'Start feed');
  $('#bfx').onclick = () => run('feed_stop', {}, 'Stop feeding now?\nAutomatic feeding pauses for the board\'s manual time.', 'Stop feed');
  $('#bfr').onclick = () => run('reset_feed', {}, 'Clear the feed alarm?', 'Reset feed alarm');
  $('#blt').onclick = () => { const v = $('#lsel').value, a = { value: v }; if (v !== 'AUTO') a.duration_s = dur('ldur'); run('set_light_mode', a, null, `Lights ${v}`); };
  $('#bfan').onclick = () => {
    const id = +$('#fsel').value, m = $('#fmode').value, a = { channel: 'fan' + id, value: m };
    if (m !== 'AUTO') a.duration_s = dur('fdur');
    const t = $('#fdur').selectedOptions[0].textContent;
    run('set_fan_mode', a, m === 'MANUAL_OFF' ? `Switch fan F${p2(id)} OFF for ${t}?\nThe birds need air: the board's safety rules still apply.` : null, `Fan F${p2(id)} ${m === 'AUTO' ? 'AUTO' : m.slice(7) + ' for ' + t}`);
  };
  $('#back').onclick = () => run('ack_alarm', { value: 'all' }, null, 'Acknowledge all alarms');
  $('#bmute').onclick = () => run('mute_alarm', { value: 60 }, null, 'Mute buzzer 1 h');
  $('#bgen').onclick = () => run('gen_start', { duration_s: 600 }, 'START the generator for a 10-minute TEST RUN?\nNo power transfer happens. Make sure fuel and the area are safe.', 'Generator test run');
  $('#bpw').onclick = () => run('reset_power', {}, 'Reset the power (ATS) fault?\nCheck the contactors physically first.', 'Reset power fault', 'admin');
  $('#bclk').onclick = () => run('sync_clock', {}, null, 'Set board clock');
}
const activity = () => `<div class="card" style="margin-top:10px"><h3>Activity (this browser tab)</h3><div class="log" id="act">${ACT.map(esc).join('<br>')}</div></div>`;
function fanTile(f) {
  const on = f.commanded === true, diff = f.installed && f.desired !== f.commanded;
  const extra = !f.installed ? '' : isNum(f.manual_until) ? `<small>until ${esc(hhmm(f.manual_until))}</small>` : isNum(f.next_change_s) ? `<small>${esc(mmss(f.next_change_s))}</small>` : '';
  return `<div class="fan ${on ? 'on' : ''} ${f.installed ? '' : 'na'}" title="${diff ? 'controller wants ' + (f.desired ? 'ON' : 'OFF') + ', a hold or safety rule decides' : ''}">
  <b>F${esc(p2(f.id))}</b>${esc(f.role)}<br>${esc(String(f.mode || '').replace('MANUAL_', 'M-'))}<br>${!f.installed ? 'n/i' : on ? 'ON' : 'off'}${diff ? ' <span class="warn">*</span>' : ''}<br>${extra}</div>`;
}
V.dashboard = async () => {
  const s = SNAP || {}, S = s.state;
  if (!S || typeof S !== 'object') {
    view(`<div class="alert">⚠ ${SNAP ? 'The board has not sent its live state to the cloud yet. Values appear after its next report.' : 'No data from the cloud yet.'}</div>
     ${SNAP ? `<p class="mut">Board ${SNAP.online ? 'online' : 'offline'} · last report ${fmt(SNAP.last_report_ts)}</p>` : ''}${controls([])}${activity()}`);
    bindControls(); return;
  }
  const sen = S.sensor || {}, cl = S.clock || {}, pw = S.power || {}, fd = S.feed || {}, n = S.net || {}, bz = S.buzzer || {};
  const al = Array.isArray(S.alarms) ? S.alarms : [], fans = Array.isArray(S.fans) ? S.fans : [];
  const ph = String(S.phase || ''), age = isNum(s.server_now) && isNum(s.state_received_ts) ? s.server_now - s.state_received_ts : null;
  const nsen = Array.isArray(sen.sensors) ? sen.sensors.length : null;
  const pwTxt = pw.enabled === false ? 'not installed' : `${pw.source === 'GEN' ? '⚡ Generator' : pw.source === 'EB' ? 'Grid (EB)' : esc(pw.source || '—')}<br><small class="mut">${esc(pw.state || '')}</small>`;
  const pwC = pw.state === 'FAULT' || pw.state === 'GEN_LOCKOUT' ? 'bad' : pw.source === 'GEN' ? 'warn' : pw.source === 'EB' ? 'ok' : '';
  const [padT, padC] = onoff(S.pad && S.pad.on), [htT, htC] = onoff(S.heater && S.heater.on, 'warn'), [ltT] = onoff(S.lights && S.lights.on);
  const crit = al.filter(a => a && a.level === 'CRITICAL' && a.state === 'active').length;
  view(`<div class="grid">${gauge(sen.temp, 15, 40, '°C', S.target_c, 'Temperature')}${gauge(sen.rh, 20, 100, '%', null, 'Humidity')}
  ${tile('Phase', esc(ph || '—'), ph === 'NORMAL' ? 'ok' : ph ? 'bad' : '')}${tile('Stage', esc(S.stage ?? '—'))}
  ${tile('Power', pwTxt, pwC)}
  ${tile('Sensor', sen.valid ? `OK <small class="mut">${esc(num(sen.age_s, 0))} s old${nsen !== null ? ' · ' + esc(nsen) + ' sensor(s)' : ''}</small>` : 'NOT VALID', sen.valid ? 'ok' : 'bad')}
  ${tile('Clock', cl.synced ? `OK (${esc(cl.source)})` : 'NOT SYNCED', cl.synced ? 'ok' : 'bad')}
  ${tile('Last command from', esc(S.cmd_source || '—'))}
  ${tile('Data age', esc(ago(age)), isNum(age) && age > 300 ? 'bad' : '')}</div>
 <div class="card" style="margin-top:10px"><h3>Trend</h3>${trend(s.trend)}</div>
 <div class="card" style="margin-top:10px"><h3>Fans (${fans.filter(f => f.installed).length} installed)</h3><div class="fans">${fans.map(fanTile).join('')}</div>
  <small class="mut">* = a hold or safety rule overrides what the controller wants. Time = until the next cycle change, or end of a manual hold.</small></div>
 <div class="grid" style="margin-top:10px">${tile('Pad', `${padT}<br><small class="mut">${esc(S.pad && S.pad.reason || '')}</small>`, padC)}${tile('Heater', htT, htC)}
  ${tile('Lights', `${ltT}<br><small class="mut">${esc(S.lights && S.lights.mode || '')}</small>`)}
  ${tile('Buzzer', `${bz.on ? 'SOUNDING' : 'quiet'}${isNum(bz.muted_until) ? `<br><small class="mut">muted until ${esc(hhmm(bz.muted_until))}</small>` : ''}`, bz.on ? 'bad' : '')}
  ${tile('Alarm relay', S.alarm_relay === true ? 'ON' : S.alarm_relay === false ? 'off' : '—', S.alarm_relay ? 'bad' : '')}
  ${tile('Feed', fd.enabled === false ? 'not installed' : `${esc(fd.state || '—')}<br><small class="mut">last start ${esc(hhmm(fd.last_start_ts))}${fd.last_stop_reason ? ' · stop: ' + esc(fd.last_stop_reason) : ''}${isNum(fd.next_ts) ? ' · retry ' + esc(hhmm(fd.next_ts)) : ''}</small>`, fd.state === 'ALARM' ? 'bad' : '')}
  ${tile('Alarms', `<a href="#alarms">${al.length ? esc(al.length) + ' listed' + (crit ? ', ' + esc(crit) + ' critical' : '') : 'none'}</a>`, al.length ? 'bad' : 'ok')}
  ${tile('Network', `eth0 ${esc(n.eth0 ?? '—')} · ${esc(n.ip ?? '—')}<br><small class="mut">gw ${esc(n.gw ?? '—')} · DHCP ${n.dhcp === true ? 'yes' : n.dhcp === false ? 'no' : '—'} · internet ${n.internet === true ? 'OK' : n.internet === false ? 'DOWN' : '—'} · cloud ${n.cloud_ok === true ? 'OK' : n.cloud_ok === false ? 'DOWN' : '—'}</small>`, n.cloud_ok === false || n.eth0 === 'DOWN' ? 'bad' : '')}</div>
 ${controls(fans)}${activity()}
 <p class="mut">Board time ${esc(fmt(S.ts))} · received by the cloud ${esc(fmt(s.state_received_ts))}</p>`);
  bindControls();
};

// ---------- settings helpers (the board's own settings document, storage/settings_schema.md) ----------
const NEVER = ['version', 'revision', 'schema_version', 'base_version', 'updated_at', 'updated_by'];
let USED = new Set();
function fld(D, k, label, unit = '') {
  if (!D || !(k in D)) return '';
  USED.add(k);
  const v = D[k], u = unit ? ` <small class="mut">${esc(unit)}</small>` : '';
  if (typeof v === 'boolean') return `<label class="f"><span>${esc(label)}</span><input data-ctl="admin" data-k="${esc(k)}" type="checkbox" ${v ? 'checked' : ''}></label>`;
  if (isNum(v)) { const st = /°C|%/.test(unit) ? '0.1' : '1'; return `<label class="f"><span>${esc(label)}${u}</span><input data-ctl="admin" data-k="${esc(k)}" type="number" step="${st}" value="${esc(v)}"></label>`; }
  if (typeof v === 'string') return `<label class="f"><span>${esc(label)}${u}</span><input data-ctl="admin" data-k="${esc(k)}" type="text" maxlength="40" value="${esc(v)}"></label>`;
  return '';
}
function settingsMissing() {
  if (!SET) return errCard('Settings could not be loaded from the cloud (no connection, or the backend is not updated)');
  if (!SET.settings || typeof SET.settings !== 'object') return '<div class="alert">⚠ The board has not sent its settings to the cloud yet, so they could not be loaded. They appear here after the board reports them.</div>';
  return '';
}
function pendingNote() {
  const p = SET && Array.isArray(SET.pending) ? SET.pending : [];
  const head = `<p class="mut">Board settings version ${esc(SET.version ?? '—')} · received ${esc(fmt(SET.received_ts))}</p>`;
  if (!p.length) return head;
  return head + `<div class="alert">⏳ Waiting for the board: ${p.map(x => `${esc(x.name)} = ${esc(x.value)} (${esc(x.state)})`).join(', ')}. Saving is possible again when these are done.</div>`;
}
function collect(D) {
  const o = JSON.parse(JSON.stringify(D));
  for (const e of $$('[data-k]')) {
    const k = e.dataset.k;
    if (e.type === 'checkbox') o[k] = e.checked;
    else if (e.type === 'number') { const n = parseFloat(e.value); if (!isFinite(n)) throw new Error(`${k}: enter a number`); o[k] = n; }
    else o[k] = e.value;
  }
  return o;
}
async function saveSettings(o, label) {
  if (busy || !can('admin')) return;
  busy = true; lock(); const t0 = Date.now(); stage(`Saving: ${label}…`);
  try {
    const r = await api('settings_put', { settings: o, base_version: SET.version });
    if (!r.ok) {
      if (r.error === 'no_change') { stage('Nothing was changed.', ''); return; }
      if (r.error === 'version_conflict') throw new Error('the settings changed meanwhile. The page was reloaded: please make your change again');
      throw new Error(r.msg || r.error);
    }
    const names = {}; r.ids.forEach((id, i) => { names[id] = `${r.changes[i].name} = ${r.changes[i].value}`; });
    log(`${label}: ${r.ids.length} change(s) sent: ${Object.values(names).join(', ')}`);
    stage(`Sent ${r.ids.length} change(s). Waiting for the board…`);
    const w = await waitFor(r.ids, label, t0);
    if (w.timeout) { stage(`Still pending on the board: ${label}. See Logs → config_changes.`, 'warn'); log(`${label}: no answer yet after ${CMD_TIMEOUT_S} s`); return; }
    const bad = r.ids.filter(i => w.res[i].state !== 'applied');
    const clamped = r.ids.filter(i => /clamped/.test(w.res[i].msg || ''));
    if (bad.length) throw new Error(bad.map(i => `${names[i]}: ${why(w.res[i])}`).join('; '));
    stage(`Saved on the board: ${label}${clamped.length ? ' (some values were limited by the board: ' + clamped.map(i => w.res[i].msg).join('; ') + ')' : ''}`, clamped.length ? 'warn' : 'ok');
    log(`${label}: applied on the board`);
  } catch (e) { stage(`Failed: ${label} — ${e.message}`, 'bad'); log(`${label}: FAILED ${e.message}`); }
  finally { busy = false; SET = null; lock(); setTimeout(() => { if (!busy) stage(''); }, 15000); refresh(true); }
}
const sel = (cls, opts, v) => `<select data-ctl="admin" class="${cls}">${(opts.includes(v) ? opts : [v, ...opts]).map(o => `<option ${o === v ? 'selected' : ''}>${esc(o)}</option>`).join('')}</select>`;
const card = (t, body) => body.trim() ? `<div class="card"><h3>${esc(t)}</h3>${body}</div>` : '';

// ---------- Fan settings ----------
V.fans = async () => {
  const miss = settingsMissing(); if (miss) { view(miss); return; }
  USED = new Set(); const D = SET.settings, F = Array.isArray(D.fans) ? D.fans : [];
  const S = SNAP && SNAP.state, live = id => S && Array.isArray(S.fans) ? S.fans.find(f => f && f.id === id) : null;
  view(`${pendingNote()}<div id="fwarn"></div><div class="card sc"><h3>Fans (${esc(F.length)} driven by the board)</h3><table>
 <tr><th>Fan</th><th>Installed</th><th>Role</th><th>Mode</th><th>Stage group</th><th>Offset °C <small class="mut">(not used yet)</small></th><th>Now</th></tr>
 ${F.map((f, i) => { const l = live(f.id); return `<tr data-i="${i}"><td>F${esc(p2(f.id))}</td><td><input data-ctl="admin" type="checkbox" class="ins" ${f.installed ? 'checked' : ''}></td>
  <td>${sel('role', ['TEMP', 'CYCLE'], String(f.role ?? '').toUpperCase())}</td><td>${sel('mode', ['AUTO', 'MANUAL_ON', 'MANUAL_OFF'], String(f.mode ?? '').toUpperCase())}</td>
  <td><input data-ctl="admin" class="grp" type="number" min="0" max="8" step="1" value="${esc(f.group)}"></td>
  <td><input data-ctl="admin" class="off" type="number" min="-5" max="5" step="0.1" value="${esc(f.offset_c)}"></td>
  <td>${l ? (l.commanded ? 'ON' : 'off') + (isNum(l.next_change_s) ? ' · ' + esc(mmss(l.next_change_s)) : '') : '—'}</td></tr>`; }).join('')}</table>
 <p class="mut">A MANUAL mode set here has no time limit and is NOT kept after a board restart. For a timed manual run use the Dashboard.</p></div>
 <div class="grid g2" style="margin-top:10px">
 ${card('Cycle fans (X on / Y off)', fld(D, 'cycle_on_s', 'ON time (X)', 's') + fld(D, 'cycle_off_s', 'OFF time (Y)', 's') + fld(D, 'cycle_stagger_s', 'Stagger between fans', 's')
   + fld(D, 'cycle_hot_above_c', 'Hot override: above target by', '°C') + fld(D, 'cycle_hot_hyst_c', 'Hot override hysteresis', '°C') + fld(D, 'cycle_hot_fans', 'Hot override: fans forced ON', 'count'))}
 ${card('Temperature staging (TEMP fans)', fld(D, 'temp_step_c', 'Step per stage', '°C') + fld(D, 'temp_hyst_c', 'Hysteresis', '°C') + fld(D, 'temp_min_on_s', 'Minimum ON', 's')
   + fld(D, 'temp_min_off_s', 'Minimum OFF', 's') + fld(D, 'temp_start_delay_s', 'Start delay', 's') + fld(D, 'temp_rotate', 'Rotate the lead fan') + fld(D, 'temp_rotate_s', 'Rotate every (0 = board rule)', 's'))}
 ${card('Fan count and manual limits', fld(D, 'fan_count', 'Fans driven by the board', 'count') + fld(D, 'manual_default_s', 'Manual hold default', 's') + fld(D, 'manual_max_s', 'Manual hold maximum', 's'))}</div>
 <div class="row"><button data-ctl="admin" class="pri" id="save">Save fan settings</button>${roleNote('admin')}</div>`);
  const warn = () => {
    const rs = $$('tr[data-i]'), inst = rs.filter(r => $('.ins', r).checked), temp = inst.filter(r => $('.role', r).value === 'TEMP');
    $('#fwarn').innerHTML = !inst.length ? '<div class="alert">⚠ No fan is installed: the board will refuse this.</div>'
      : !temp.length ? '<div class="alert">⚠ No installed fan has role TEMP: temperature control will not start any fan.</div>' : '';
  };
  $('#view').oninput = warn; warn();
  $('#save').onclick = () => {
    let o; try { o = collect(D); } catch (e) { alert(e.message); return; }
    o.fans = $$('tr[data-i]').map(r => { const f = F[+r.dataset.i]; return { ...f, installed: $('.ins', r).checked, role: $('.role', r).value, mode: $('.mode', r).value, group: parseFloat($('.grp', r).value), offset_c: parseFloat($('.off', r).value) }; });
    if (o.fans.some(f => !isFinite(f.group) || !isFinite(f.offset_c))) return alert('Stage group and offset must be numbers.');
    if (!o.fans.some(f => f.installed)) return alert('At least one fan must be installed.');
    if (!o.fans.some(f => f.installed && f.role === 'TEMP') && !confirm('No installed TEMP fan: temperature control will not start any fan. Save anyway?')) return;
    saveSettings(o, 'Save fan settings');
  };
};

// ---------- Setpoints ----------
const roTable = (rows, cols, heads) => Array.isArray(rows) && rows.length ? `<table><tr>${heads.map(h => `<th>${esc(h)}</th>`).join('')}</tr>${rows.map(r => `<tr>${cols.map(c => `<td>${esc(typeof c === 'function' ? c(r) : r[c])}</td>`).join('')}</tr>`).join('')}</table>` : '<div class="mut">none</div>';
const hm = m => isNum(m) ? `${p2(Math.floor(m / 60))}:${p2(m % 60)}` : '—';
V.setpoints = async () => {
  const miss = settingsMissing(); if (miss) { view(miss); return; }
  USED = new Set(['fans', 'curve', 'lights', 'light_prog']); const D = SET.settings;
  const cards = [
    card('Temperature', fld(D, 'target_c', 'Target', '°C') + fld(D, 'use_age_curve', 'Use the age curve (below) instead') + fld(D, 'critical_c', 'Critical heat alarm at', '°C') + fld(D, 'critical_hyst_c', 'Critical hysteresis', '°C')),
    card('Humidity', fld(D, 'rh_enable', 'Humidity changes the target') + fld(D, 'rh_high_pct', 'RH high above', '%') + fld(D, 'rh_hyst_pct', 'RH hysteresis', '%') + fld(D, 'rh_target_shift_c', 'Target lowered by', '°C')),
    card('Pad cooling', fld(D, 'pad_enable', 'Pad allowed') + fld(D, 'pad_hot_above_c', 'ON above target by', '°C') + fld(D, 'pad_hot_hyst_c', 'Hysteresis', '°C')
      + fld(D, 'pad_dry_enable', 'DRY mode (pad for humidity)') + fld(D, 'pad_dry_rh_on_pct', 'DRY: ON below RH', '%') + fld(D, 'pad_dry_rh_off_pct', 'DRY: OFF above RH', '%') + fld(D, 'pad_dry_min_temp_c', 'DRY: not below temperature', '°C')
      + fld(D, 'pad_min_fans', 'Fans that must run', 'count') + fld(D, 'pad_airflow_delay_s', 'Airflow delay', 's') + fld(D, 'pad_pulse_on_s', 'Pulse ON (0 = steady)', 's') + fld(D, 'pad_pulse_off_s', 'Pulse OFF', 's') + fld(D, 'sump_debounce_s', 'Sump float debounce', 's')),
    card('Heater', fld(D, 'heater_enable', 'Heater allowed') + fld(D, 'heater_on_below_c', 'ON below target by', '°C') + fld(D, 'heater_off_below_c', 'OFF when below target by only', '°C')
      + fld(D, 'heater_min_on_s', 'Minimum ON', 's') + fld(D, 'heater_min_off_s', 'Minimum OFF', 's') + fld(D, 'heater_max_on_s', 'Maximum ON (0 = no limit)', 's') + fld(D, 'heater_max_fans', 'Max fans while heating', 'count')),
    card('Sensor lost / fallback', fld(D, 'sensor_lost_s', 'Sensor lost after', 's') + fld(D, 'sensor_recover_s', 'Sensor back after', 's') + fld(D, 'fb_on_s', 'Fallback fans ON', 's') + fld(D, 'fb_off_s', 'Fallback fans OFF', 's')
      + fld(D, 'ff_enable', 'Fan-failure check') + fld(D, 'ff_window_s', 'Fan-failure window', 's') + fld(D, 'ff_rise_c', 'Fan-failure temperature rise', '°C')),
    card('Records', fld(D, 'sample_interval_s', 'Sample every', 's') + fld(D, 'retention_days', 'Keep records', 'days'))];
  const other = Object.keys(D).filter(k => !USED.has(k) && !NEVER.includes(k) && ['number', 'boolean', 'string'].includes(typeof D[k]));
  const otherCard = card('Other settings', other.map(k => fld(D, k, k)).join(''));
  view(`${pendingNote()}<div class="grid g2">${cards.join('')}${otherCard}
 <div class="card"><h3>Age curve (day → °C)</h3>${roTable(D.curve, ['age_days', 'target_c'], ['Flock day', 'Target °C'])}</div>
 <div class="card"><h3>Light program by flock day</h3>${roTable(D.light_prog, ['from_day', r => hm(r.on_min), r => hm(r.off_min)], ['From day', 'ON at', 'OFF at'])}
  <h3 style="margin-top:8px">Simple light windows</h3>${roTable(D.lights, [r => hm(r.on_min), r => hm(r.off_min)], ['ON at', 'OFF at'])}</div></div>
 <p class="mut">The age curve and the light tables can only be changed on the board for now.</p>
 <div class="row"><button data-ctl="admin" class="pri" id="save">Save setpoints</button>${roleNote('admin')}</div>`);
  $('#save').onclick = () => {
    let o; try { o = collect(D); } catch (e) { alert(e.message); return; }
    if (isNum(o.critical_c) && isNum(o.target_c) && o.critical_c <= o.target_c) return alert('The critical heat alarm must be above the target.');
    if (isNum(o.heater_off_below_c) && isNum(o.heater_on_below_c) && o.heater_off_below_c >= o.heater_on_below_c) return alert('Heater: the OFF value must be smaller than the ON value.');
    if (o.pad_dry_enable && isNum(o.pad_dry_rh_off_pct) && isNum(o.pad_dry_rh_on_pct) && o.pad_dry_rh_off_pct <= o.pad_dry_rh_on_pct) return alert('DRY mode: OFF RH must be above ON RH.');
    saveSettings(o, 'Save setpoints');
  };
};

// ---------- Alarms ----------
V.alarms = async () => {
  const r = await api('alarms');
  if (!r.ok) { view(errCard('Alarms could not be loaded', r)); return; }
  const A = Array.isArray(r.active) ? r.active : [], b = r.buzzer;
  const rowsA = A.map(a => `<tr><td><span class="pill ${a.level === 'CRITICAL' ? 'bad' : 'warn'}">${esc(a.level)}</span></td><td>${esc(a.text || a.id)}<br><small class="mut">${esc(a.id)}</small></td>
   <td>${esc(fmt(a.since))}</td><td>${esc(a.state)}</td><td>${a.acked ? '<span class="mut">acknowledged</span>' : `<button data-ctl data-ack="${esc(a.id)}">Acknowledge</button>`}</td></tr>`).join('');
  view(`<div class="card sc"><h3>Alarms on the board now ${r.state_received_ts ? `<small class="mut">(report ${esc(fmt(r.state_received_ts))})</small>` : ''}</h3>
 ${!r.active_known ? '<div class="mut">The board has not sent its alarm list yet.</div>' : A.length ? `<table><tr><th>Level</th><th>Alarm</th><th>Since</th><th>State</th><th></th></tr>${rowsA}</table>` : '<div class="ok">No active alarms</div>'}
 <div class="row"><button data-ctl id="ackall">Acknowledge all</button><span class="mut">Buzzer: ${b ? (b.on ? '<b class="bad">SOUNDING</b>' : 'quiet') + (isNum(b.muted_until) ? ' · muted until ' + esc(fmt(b.muted_until)) : '') : '—'}</span></div>
 <div class="row"><b class="rl">Mute buzzer</b>${[[15, '15 min'], [60, '1 h'], [240, '4 h'], [0, 'until the next new alarm']].map(([m, t]) => `<button data-ctl data-mute="${m}">${t}</button>`).join('')}</div>
 ${roleNote('operator')}<p class="mut">Acknowledge and mute only silence the buzzer. The alarm relay and the alarm itself stay until the board clears them.</p></div>
 <div class="card sc" style="margin-top:10px"><h3>Alarm history (newest first)</h3>${logTable(r.header, (r.rows || []).slice().reverse())}</div>`);
  $('#ackall').onclick = () => run('ack_alarm', { value: 'all' }, null, 'Acknowledge all alarms');
  $('#view').onclick = e => {
    const t = e.target.closest('button'); if (!t) return;
    if (t.dataset.ack) run('ack_alarm', { value: t.dataset.ack }, null, 'Acknowledge ' + t.dataset.ack);
    if (t.dataset.mute !== undefined) run('mute_alarm', { value: +t.dataset.mute }, null, 'Mute buzzer ' + t.textContent);
  };
};

// ---------- Logs ----------
const LOGTABS = ['telemetry', 'commands', 'alarms', 'power_events', 'feed_events', 'config_changes', 'board_health'];
const TIME_COLS = /^(ts|received|board_ts|queued_at|delivered_at|applied_at_board|applied_recv|expires_at|requested_at)$/;
const cell = (c, v) => TIME_COLS.test(c) && isNum(v) ? fmt(v) : v;
function logTable(h, rows) {
  if (!Array.isArray(h) || !h.length || !rows.length) return '<div class="mut">No rows</div>';
  return `<table><tr>${h.map(c => `<th>${esc(c)}</th>`).join('')}</tr>${rows.map(r => `<tr>${h.map((c, i) => `<td>${esc(cell(c, r[i]))}</td>`).join('')}</tr>`).join('')}</table>`;
}
function csv(h, rows) {
  const q = v => { let s = String(v ?? ''); if (typeof v === 'string' && /^[=+\-@]/.test(s)) s = "'" + s; return /[",\r\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s; };
  return [h, ...rows.map(r => h.map((c, i) => TIME_COLS.test(c) && isNum(r[i]) ? ist(new Date(r[i] * 1000)).iso : r[i]))].map(r => r.map(q).join(',')).join('\r\n');
}
V.logs = async more => {
  let t = null; try { t = sessionStorage.getItem('lt'); } catch (e) { }
  if (!LOGTABS.includes(t)) t = LOGTABS[0];
  if (more === true && LOG && LOG.tab === t) {
    const r = await api('logs', { tab: t, n: 50, skip: LOG.rows.length });
    if (r.ok) LOG.rows = LOG.rows.concat(r.rows.slice().reverse());
  } else {
    const r = await api('logs', { tab: t, n: 50 });
    LOG = { tab: t, header: r.header || [], rows: (r.rows || []).slice().reverse(), total: r.total || 0, err: r.ok ? null : r };
  }
  view(`<div class="row">${LOGTABS.map(x => `<button class="${x === t ? 'pri' : ''}" data-t="${x}">${x}</button>`).join('')}</div>
 ${LOG.err ? errCard('Log could not be loaded', LOG.err) : ''}<div class="row"><span class="mut">Showing ${esc(LOG.rows.length)} of ${esc(LOG.total)} rows this month (newest first)</span>
 ${LOG.rows.length < LOG.total ? '<button id="more">Load older rows</button>' : ''}${LOG.rows.length ? '<button id="csv">Download CSV</button>' : ''}</div>
 <div class="card sc">${logTable(LOG.header, LOG.rows)}</div>`);
  $$('[data-t]').forEach(b => b.onclick = () => { try { sessionStorage.setItem('lt', b.dataset.t); } catch (e) { } V.logs(); });
  if ($('#more')) $('#more').onclick = () => V.logs(true);
  if ($('#csv')) $('#csv').onclick = () => {
    const a = document.createElement('a'), u = URL.createObjectURL(new Blob([csv(LOG.header, LOG.rows)], { type: 'text/csv' }));
    a.href = u; a.download = `${t}.csv`; document.body.appendChild(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(u), 5000);
  };
};

// ---------- Board details ----------
V.board = async () => {
  const r = await api('board');
  if (!r.ok) { view(errCard('Board details could not be loaded', r)); return; }
  const val = (k, v) => v === null || v === undefined ? '—' : /(_ts|_until)$/.test(k) && isNum(v) ? fmt(v) : k === 'uptime_s' && isNum(v) ? dhms(v) : typeof v === 'object' ? JSON.stringify(v) : v;
  const kv = (title, o) => `<div class="card sc"><h3>${esc(title)}</h3>${o && typeof o === 'object' ? `<table>${Object.entries(o).map(([k, v]) => `<tr><th>${esc(k)}</th><td>${esc(val(k, v))}</td></tr>`).join('')}</table>` : '<div class="mut">Not reported yet</div>'}</div>`;
  view(`<div class="grid g2">${kv('Board', r.board)}${kv('Network', r.net)}${kv('Clock', r.clock)}${kv('Power', r.power)}
  ${kv('This page', { your_role: ROLE, data: MOCK ? 'MOCK (simulated)' : 'live via Apps Script', backend_version: r.cloud_version, settings_version: r.settings_version, last_report_ts: r.last_report_ts, state_received_ts: r.state_received_ts })}</div>
 <p class="mut">The GPIO line table is not available yet: the board does not send it.</p>`);
};

// ---------- Mock backend (same reply shapes as code.gs v9; used with ?mock=1 or when no URL is set) ----------
const M = { cmds: {}, rows: [], light: null, acked: {}, muted: 0, gen: 0, hold: {}, seq: 0, set: null };
const MR = ['viewer', 'operator', 'admin'].includes(qs.get('role')) ? qs.get('role') : 'admin';
function mockDoc() {
  return { schema_version: 2, version: 12, revision: 12, fan_count: 16, fan_mode: 'temp', target_c: 27, use_age_curve: true, critical_c: 35, critical_hyst_c: 2,
    cycle_on_s: 300, cycle_off_s: 600, cycle_stagger_s: 5, cycle_hot_above_c: 3, cycle_hot_hyst_c: 1, cycle_hot_fans: 2, temp_step_c: 0.5, temp_hyst_c: 0.3,
    temp_min_on_s: 30, temp_min_off_s: 30, temp_start_delay_s: 10, temp_rotate: true, temp_rotate_s: 0, rh_enable: false, rh_high_pct: 75, rh_hyst_pct: 5, rh_target_shift_c: 2,
    sensor_lost_s: 60, sensor_recover_s: 10, fb_on_s: 180, fb_off_s: 120, ff_enable: true, ff_window_s: 600, ff_rise_c: 0.5, pad_enable: true, pad_hot_above_c: 3, pad_hot_hyst_c: 1,
    pad_dry_enable: false, pad_dry_rh_on_pct: 40, pad_dry_rh_off_pct: 50, pad_dry_min_temp_c: 20, pad_min_fans: 4, pad_airflow_delay_s: 5, pad_pulse_on_s: 0, pad_pulse_off_s: 0,
    sump_debounce_s: 3, heater_enable: true, heater_on_below_c: 3, heater_off_below_c: 1, heater_min_on_s: 10, heater_min_off_s: 10, heater_max_on_s: 0, heater_max_fans: 1,
    sample_interval_s: 60, manual_default_s: 1800, manual_max_s: 14400, retention_days: 30,
    curve: [[0, 33], [7, 30], [14, 27], [21, 25], [28, 23], [35, 22]].map(([a, t]) => ({ age_days: a, target_c: t })), lights: [],
    light_prog: [{ from_day: 0, on_min: 0, off_min: 1380 }, { from_day: 7, on_min: 360, off_min: 1320 }],
    fans: Array.from({ length: 16 }, (_, i) => ({ id: i + 1, installed: i < 14, role: i < 8 ? 'TEMP' : 'CYCLE', mode: 'AUTO', group: i < 8 ? 1 + Math.floor(i / 3) : 0, offset_c: 0 })) };
}
M.set = mockDoc();
const nowS = () => Math.floor(Date.now() / 1000);
function mockState() {
  const t = Date.now(), D = M.set, T = x => 27.5 + 2.5 * Math.sin(x / 6e5) + 0.4 * Math.sin(x / 37e3), temp = +T(t).toFixed(1), rh = +(62 + 8 * Math.cos(t / 9e5)).toFixed(1);
  const per = D.cycle_on_s + D.cycle_off_s, pos = nowS() % per, cyc = pos < D.cycle_on_s, left = cyc ? D.cycle_on_s - pos : per - pos;
  let ti = 0;
  const fans = D.fans.map(f => {
    const want = f.installed && (f.role === 'CYCLE' ? cyc : temp > D.target_c + (ti++) * D.temp_step_c), h = M.hold[f.id] && M.hold[f.id].until > nowS() ? M.hold[f.id] : null;
    const cmd = h ? h.mode === 'MANUAL_ON' : f.mode === 'MANUAL_ON' ? true : f.mode === 'MANUAL_OFF' ? false : want;
    return { id: f.id, installed: f.installed, role: f.role, mode: h ? h.mode : f.mode, desired: want, commanded: f.installed && cmd,
      next_change_s: f.installed && f.role === 'CYCLE' && !h && f.mode === 'AUTO' ? left : null, manual_until: h ? h.until : null };
  });
  const al = [{ id: 'sump_low', level: 'WARNING', state: 'active', since: nowS() - 600, acked: !!M.acked.sump_low, text: 'pad sump water low (demo)' }];
  const hh = ist(new Date()).iso.slice(11, 16);
  return { ts: nowS(), ts_ist: null, phase: 'NORMAL', stage: fans.filter(f => f.role === 'TEMP' && f.commanded).length, target_c: D.target_c, settings_version: D.version,
    clock: { ok: true, synced: true, source: 'rtc', offset_s: 0 }, sensor: { temp, rh, valid: true, age_s: 3, sensors: [{ name: 'S1', temp, rh, valid: true }] }, fans,
    pad: { on: temp > D.target_c + D.pad_hot_above_c, reason: temp > D.target_c + D.pad_hot_above_c ? 'hot' : 'no_demand' }, heater: { on: false },
    lights: { on: M.light && M.light.until > nowS() ? M.light.mode === 'ON' : hh >= '06:00' && hh < '22:00', mode: M.light && M.light.until > nowS() ? 'MANUAL' : 'AUTO' },
    buzzer: { on: !M.acked.sump_low && M.muted < nowS(), muted_until: M.muted > nowS() ? M.muted : null }, alarm_relay: true,
    power: { enabled: true, source: 'EB', state: 'GRID', last_transfer_ts: nowS() - 86400 * 3, gen_test_left_s: Math.max(0, M.gen - nowS()) },
    feed: { enabled: true, state: 'IDLE', last_start_ts: nowS() - 5 * 3600, last_stop_reason: 'hopper_high', next_ts: null }, alarms: al,
    net: { eth0: 'UP', ip: '192.168.1.50', gw: '192.168.1.1', dhcp: true, internet: true, cloud_ok: true }, cmd_source: 'cloud',
    board: { device_id: 'POULTRY-001', firmware: '1.0.0-mock', daemon: '0.1.0', agent: '0.6.0', uptime_s: 123456, free_mem_kb: 312000, boot_count: 4 } };
}
const MT = []; for (let i = 59; i >= 0; i--) MT.push({ ts: nowS() - i * 60, temp: +(27.5 + 2.5 * Math.sin((Date.now() - i * 6e4) / 6e5)).toFixed(1), rh: +(62 + 8 * Math.cos((Date.now() - i * 6e4) / 9e5)).toFixed(1) });
function mockApply(c) {
  if (c.done) return; c.done = true; const a = c.args || {};
  if (c.kind === 'set') {
    const [k, id, f] = c.name.split('.');
    if (k === 'fans') M.set.fans.find(x => x.id === +id)[f] = c.value; else M.set[c.name] = c.value;
    M.set.version++; M.set.revision = M.set.version; return;
  }
  if (c.cmd === 'set_fan_mode') { const id = +a.channel.slice(3); if (a.value === 'AUTO') delete M.hold[id]; else M.hold[id] = { mode: a.value, until: nowS() + (a.duration_s || 1800) }; }
  if (c.cmd === 'set_light_mode') M.light = a.value === 'AUTO' ? null : { mode: a.value, until: nowS() + (a.duration_s || 1800) };
  if (c.cmd === 'ack_alarm') M.acked.sump_low = true;
  if (c.cmd === 'mute_alarm') M.muted = nowS() + (a.value || 60) * 60;
  if (c.cmd === 'gen_start') M.gen = nowS() + (a.duration_s || 600);
}
function mockQueue(o) { const id = (o.kind === 'set' ? 'S' : 'C') + (++M.seq); M.cmds[id] = { ...o, id, t0: Date.now() }; M.rows.push([nowS(), id, o.cmd || o.name, JSON.stringify(o.args ?? o.value), 'queued']); return id; }
async function mock(a, d) {
  await sleep(150 + Math.random() * 250);
  const R = o => ({ ok: true, role: MR, ...o });
  if (a === 'status') return R({ version: 'mock', server_now: nowS(), online: true, last_report_ts: nowS() - 20, last_report_s_ago: 20, daemon_ok: true, state: mockState(), state_received_ts: nowS() - 20, trend: MT });
  if (a === 'settings_get') return R({ settings: JSON.parse(JSON.stringify(M.set)), version: M.set.version, received_ts: nowS() - 20, pending: Object.values(M.cmds).filter(c => c.kind === 'set' && !c.done).map(c => ({ id: c.id, name: c.name, value: c.value, state: 'queued' })) });
  if (a === 'settings_put') {
    if (MR !== 'admin') return { ok: false, error: 'forbidden', msg: 'needs admin' };
    if (d.base_version !== M.set.version) return { ok: false, error: 'version_conflict', msg: 'changed meanwhile' };
    const ch = [], w = d.settings || {};
    for (const k of Object.keys(w)) {
      if (NEVER.includes(k)) continue;
      if (k === 'fans') { for (const f of w.fans) { const b = M.set.fans.find(x => x.id === f.id); for (const fl of ['installed', 'role', 'mode', 'group', 'offset_c']) if (b && f[fl] !== b[fl]) ch.push({ name: `fans.${f.id}.${fl}`, value: f[fl] }); } }
      else if (typeof M.set[k] === 'object') { if (JSON.stringify(M.set[k]) !== JSON.stringify(w[k])) return { ok: false, error: 'not_supported', msg: k + ' cannot be changed from the website yet' }; }
      else if (M.set[k] !== w[k]) ch.push({ name: k, value: w[k] });
    }
    if (!ch.length) return { ok: false, error: 'no_change', msg: 'nothing was changed' };
    const ids = ch.map(c => mockQueue({ kind: 'set', name: c.name, value: c.value }));
    return R({ id: ids[0], ids, changes: ch, status: 'queued' });
  }
  if (a === 'command') { if (!can('operator')) return { ok: false, error: 'forbidden' }; return R({ id: mockQueue({ kind: 'cmd', cmd: d.cmd, args: d.args }), status: 'queued' }); }
  if (a === 'command_status') {
    const c = M.cmds[d.id]; if (!c) return { ok: false, error: 'not_found', msg: 'no such request' };
    const e = (Date.now() - c.t0) / 1e3; if (e < 1) return R({ id: c.id, state: 'queued' }); if (e < 2) return R({ id: c.id, state: 'delivered' });
    if (c.cmd === 'reset_power') return R({ id: c.id, state: 'rejected', applied_at: nowS(), msg: 'nothing to reset: ATS is in GRID' });
    mockApply(c); return R({ id: c.id, state: 'applied', applied_at: nowS(), msg: '' });
  }
  if (a === 'alarms') { const s = mockState(); return R({ active: s.alarms, active_known: true, buzzer: s.buzzer, state_received_ts: nowS() - 20, header: ['ts', 'received', 'id', 'code', 'level', 'text'], rows: [[nowS() - 86400, nowS() - 86390, 41, 'ALARM_ON', 2, 'grid_fail'], [nowS() - 85000, nowS() - 84990, 44, 'ALARM_OFF', 0, 'grid_fail'], [nowS() - 600, nowS() - 590, 90, 'ALARM_ON', 1, 'sump_low']] }); }
  if (a === 'logs') {
    if (d.tab === 'commands' || d.tab === 'config_changes') { const all = M.rows.slice(), sk = d.skip || 0; return R({ header: ['queued_at', 'id', 'cmd', 'args', 'status'], rows: all.slice(Math.max(0, all.length - sk - (d.n || 50)), all.length - sk), total: all.length }); }
    const total = 120, sk = d.skip || 0, n = Math.min(d.n || 50, Math.max(0, total - sk)), rows = [];
    for (let i = n - 1; i >= 0; i--) { const k = sk + i; rows.push([nowS() - k * 60, nowS() - k * 60 + 5, 1000 - k, +(27 + Math.sin(k)).toFixed(1), Math.round(60 + 5 * Math.cos(k))]); }
    return R({ header: ['ts', 'received', 'id', 'temp', 'rh'], rows, total });
  }
  if (a === 'board') { const s = mockState(); return R({ board: s.board, net: s.net, clock: s.clock, power: s.power, settings_version: M.set.version, state_received_ts: nowS() - 20, last_report_ts: nowS() - 20, cloud_version: 'mock' }); }
  return { ok: false, error: 'unknown_action', msg: 'unknown action' };
}

if (MOCK) log('MOCK mode: simulated data, no backend');
banner();
if (!MOCK && !KEY()) setTimeout(askKey, 300);
route();
})();
