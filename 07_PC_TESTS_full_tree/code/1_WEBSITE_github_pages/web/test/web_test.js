// Headless checks of web/app.js (jsdom), including an END-TO-END run against the REAL code.gs
// (loaded in the Apps Script mock of 2_BACKEND_google_apps_script/test/gas_env.js) with a fake board agent.
// Run from code/1_WEBSITE_github_pages/: npm install jsdom@24.1.3 && node web/test/web_test.js
const { JSDOM } = require('jsdom'), fs = require('fs'), path = require('path');
const { createGas } = require('../../../2_BACKEND_google_apps_script/test/gas_env.js');
const WEB = process.argv[2] || path.join(__dirname, '..');
const html = fs.readFileSync(path.join(WEB, 'index.html'), 'utf8').replace(/<script[^>]*><\/script>/g, '');
const appSrc = fs.readFileSync(path.join(WEB, 'app.js'), 'utf8');
let pass = 0, fail = 0;
const ok = (c, m) => { c ? pass++ : fail++; console.log((c ? 'PASS ' : 'FAIL ') + m); };
const wait = ms => new Promise(r => setTimeout(r, ms));
async function until(fn, ms = 8000) { const t = Date.now(); while (Date.now() - t < ms) { if (fn()) return true; await wait(25); } return !!fn(); }

function page(config, fetchImpl, opts = {}) {
  const dom = new JSDOM(html, { url: 'https://example.test/index.html' + (opts.search || ''), runScripts: 'outside-only', pretendToBeVisual: true });
  const w = dom.window, errors = [], alerts = [], confirms = [];
  w.addEventListener('error', e => errors.push(String(e.message || e.error)));
  w.addEventListener('unhandledrejection', e => errors.push('unhandled: ' + (e.reason && e.reason.stack || e.reason)));
  w.prompt = () => null; w.confirm = m => { confirms.push(m); return true; }; w.alert = m => alerts.push(m);
  w.matchMedia = () => ({ matches: false });
  if (opts.key !== null) w.localStorage.setItem('pk', opts.key || 'k'.repeat(40));
  if (fetchImpl) w.fetch = fetchImpl;
  w.eval('window.CONFIG=' + JSON.stringify(config));
  w.eval(appSrc);
  const d = w.document;
  return { w, d, errors, alerts, confirms, view: () => d.querySelector('#view'), text: () => d.querySelector('#view').textContent,
    bar: () => d.querySelector('#cmdbar').textContent, banner: () => d.querySelector('#banner').textContent,
    go: async (h, ms = 300) => { w.location.hash = h; await wait(ms); } };
}
const reply = obj => Promise.resolve({ json: () => Promise.resolve(JSON.parse(JSON.stringify(obj))) });
const LIVE = { APPS_SCRIPT_URL: 'https://script.example/exec', MOCK: false, POLL_MS: 60000, CMD_POLL_MS: 50, CMD_TIMEOUT_S: 10 };
const PAGES = ['dashboard', 'fans', 'setpoints', 'alarms', 'logs', 'board'];
// independent IST formatting (Intl, not the page's own code) for the time checks
const istRef = s => { const p = Object.fromEntries(new Intl.DateTimeFormat('en-GB', { timeZone: 'Asia/Kolkata', year: 'numeric', month: '2-digit', day: '2-digit', hour: '2-digit', minute: '2-digit', second: '2-digit', hourCycle: 'h23' }).formatToParts(new Date(s * 1000)).map(x => [x.type, x.value])); return `${p.day}-${p.month}-${p.year} ${p.hour}:${p.minute}:${p.second} IST`; };

// ------------------------------------------------------------------ fake board: the daemon model + what the agent does
function makeBoard(over = {}) {
  const doc = { schema_version: 2, version: 3, revision: 3, fan_count: 4, fan_mode: 'temp', target_c: 25, use_age_curve: false, critical_c: 38, critical_hyst_c: 2,
    cycle_on_s: 60, cycle_off_s: 240, temp_step_c: 1, temp_hyst_c: 0.5, heater_enable: false, heater_on_below_c: 5, heater_off_below_c: 2, pad_enable: false,
    manual_default_s: 1800, manual_max_s: 14400, mystery_flag: true,
    curve: [{ age_days: 0, target_c: 32 }, { age_days: 14, target_c: 27 }], lights: [{ on_min: 360, off_min: 1320 }], light_prog: [],
    fans: [1, 2, 3, 4].map(i => ({ id: i, installed: true, role: i < 4 ? 'TEMP' : 'CYCLE', mode: 'AUTO', group: 0, offset_c: 0 })) };
  const B = { doc, log: [], refuse: {}, epoch: 'e1', seq: 0, tsOverride: null, extraState: {}, feederState: {main_feeder:false,feed_line1:false,feed_line2:false,feed_line3:false,feed_line4:false} };
  B.state = () => Object.assign({ ts: B.tsOverride || Math.floor(Date.now() / 1000), phase: 'NORMAL', stage: 1, target_c: doc.target_c, settings_version: doc.version,
    sensor: { temp: 26.4, rh: 61, valid: true, age_s: 2, sensors: [{ name: 'S1', temp: 26.4, rh: 61, valid: true }] }, clock: { ok: true, synced: true, source: 'rtc', offset_s: 0 },
    fans: Array.from({ length: 16 }, (_, i) => ({ id: i + 1, installed: i < 4, role: i < 3 ? 'TEMP' : 'CYCLE', mode: 'AUTO', desired: i === 0, commanded: i === 0, next_change_s: i === 3 ? 125 : null, manual_until: null })),
    pad: { on: false, reason: 'disabled' }, heater: { on: false }, lights: { on: true, mode: 'AUTO' }, buzzer: { on: true, muted_until: null }, alarm_relay: true,
    power: { enabled: true, source: 'EB', state: 'GRID', last_transfer_ts: null },
    feeders: { enabled: true, items: ['main_feeder','feed_line1','feed_line2','feed_line3','feed_line4'].map((id,i)=>({id,name:['Main feeder','Feeder line 1','Feeder line 2','Feeder line 3','Feeder line 4'][i],on:!!B.feederState[id]})) },
    alarms: [{ id: 'sump_low', level: 'WARNING', state: 'active', since: Math.floor(Date.now() / 1000) - 60, acked: false, text: 'pad sump water low' }],
    net: { eth0: 'UP', ip: '192.168.1.50', gw: '192.168.1.1', dhcp: true, internet: null, cloud_ok: true }, cmd_source: 'auto',
    board: { device_id: 'SHED-7', firmware: null, daemon: '0.1.0', agent: '0.6.0', uptime_s: 99, free_mem_kb: 300000, boot_count: 3 } }, B.extraState);
  B.apply = (kind, o) => {           // what the daemon would do; returns {ok, msg}
    if (kind === 'cmd') { B.log.push(o.cmd + ' ' + JSON.stringify(o.args)); if(o.cmd==='set_feeder'&&Object.prototype.hasOwnProperty.call(B.feederState,o.args.channel))B.feederState[o.args.channel]=o.args.value==='ON'; return B.refuse[o.cmd] ? { ok: false, msg: B.refuse[o.cmd] } : { ok: true, msg: '' }; }
    B.log.push('set ' + o.name + '=' + JSON.stringify(o.value));
    const p = o.name.split('.');
    if (p[0] === 'fans') doc.fans.find(f => f.id === +p[1])[p[2]] = o.value; else doc[o.name] = o.value;
    doc.version++; doc.revision = doc.version;
    return { ok: true, msg: o.name === 'target_c' && o.value > 45 ? 'applied; clamped: target_c' : 'applied' };
  };
  Object.assign(B, over);
  return B;
}
function startAgent(G, keys, B) {
  let pending = [], stop = false;
  const tick = () => {
    if (stop) return;
    G.setNow(Date.now());
    const r = G.post({ key: keys.device, action: 'sync', epoch: B.epoch, board_ts: Math.floor(Date.now() / 1000), events: [], applied: pending,
      health: { daemon_ok: true }, state: B.state(), settings_doc: B.doc });
    pending = [];
    (r.commands || []).forEach(c => { const x = B.apply('cmd', c); pending.push({ id: c.id, ok: x.ok, applied_at: Math.floor(Date.now() / 1000), msg: x.msg }); });
    (r.settings || []).forEach(s => { const x = B.apply('set', s); pending.push({ id: s.id, ok: x.ok, applied_at: Math.floor(Date.now() / 1000), msg: x.msg }); });
  };
  tick();
  const h = setInterval(tick, 60);
  return { stop: () => { stop = true; clearInterval(h); }, tick };
}
function gasFetch(G) { return (u, o) => { G.setNow(Date.now()); return reply(G.post(JSON.parse(o.body))); }; }

(async () => {
  // ================================================================ 1. mock mode
  {
    const p = page({ APPS_SCRIPT_URL: '', MOCK: false, POLL_MS: 60000, CMD_POLL_MS: 50, CMD_TIMEOUT_S: 30 });
    await wait(900);
    for (const r of PAGES) { await p.go('#' + r, 900); ok(p.view().innerHTML.length > 200, `mock: #${r} renders (${p.view().innerHTML.length} chars)`); }
    ok(/MOCK DATA/.test(p.banner()), 'mock: red MOCK DATA banner is shown (no URL configured)');
    await p.go('#dashboard', 900);
    ok(p.d.querySelectorAll('.fan').length === 16, 'mock: 16 fan tiles');
    ok(p.d.querySelectorAll('[data-feeder]').length===5, 'mock: dashboard shows five manual feeder controls');
    p.d.querySelector('[data-feeder=main_feeder]').click();
    ok(await until(() => /Done in/.test(p.bar()), 8000), 'mock: manual feeder command goes Sending -> Waiting -> Done');
    await p.go('#fans', 900);
    p.d.querySelector('tr[data-i="2"] .role').value = 'CYCLE';
    p.d.querySelector('#save').click();
    ok(await until(() => /Saved on the board/.test(p.bar()), 8000), 'mock: fan settings save reaches "Saved on the board"');
    ok(p.errors.length === 0, 'mock: no script errors' + (p.errors.length ? ' -> ' + p.errors.join(' | ') : ''));
    p.w.close();
  }
  {
    const p = page({ APPS_SCRIPT_URL: '', MOCK: true, POLL_MS: 60000, CMD_POLL_MS: 50, CMD_TIMEOUT_S: 30 }, null, { search: '?mock=1&role=viewer' });
    await wait(900);
    const ctl = [...p.d.querySelectorAll('[data-ctl]')];
    ok(ctl.length > 5 && ctl.every(e => e.disabled), `mock viewer: all ${ctl.length} controls disabled`);
    await p.go('#setpoints', 900);
    ok(p.d.querySelector('#save').disabled && /needs the admin key/.test(p.text()), 'mock viewer: Setpoints Save disabled, says admin key needed');
    p.w.close();
  }

  // ================================================================ 2. END-TO-END: website -> real code.gs -> fake agent/board
  const G = createGas({ now: Date.now() });
  const keys = G.run('setup()');
  const B = makeBoard();
  const agent = startAgent(G, keys, B);
  {
    const p = page(LIVE, gasFetch(G), { key: keys.viewer });
    await p.go('#dashboard', 500);
    ok(/26\.4°C/.test(p.text()) && /target 25\.0°C/.test(p.text()), 'e2e viewer: dashboard shows the board temperature and target');
    ok(p.d.querySelectorAll('.fan').length === 16 && p.d.querySelectorAll('.fan.na').length === 12 && p.d.querySelectorAll('.fan.on').length === 1, 'e2e viewer: 16 fans, 12 not installed greyed, 1 ON');
    ok(/02:05/.test(p.d.querySelectorAll('.fan')[3].textContent), 'e2e: CYCLE fan shows time to next change (02:05)');
    ok(/eth0 UP/.test(p.text()) && /192\.168\.1\.50/.test(p.text()) && /DHCP yes/.test(p.text()), 'e2e: network tile shows eth0, IP, DHCP');
    ok(/GRID/.test(p.text()) && /Grid \(EB\)/.test(p.text()), 'e2e: power tile shows grid');
    ok(p.d.querySelectorAll('[data-feeder]').length===5 && /Main feeder/.test(p.text()) && /Feeder line 4/.test(p.text()), 'e2e: dashboard displays all five manual feeder motors');
    ok([...p.d.querySelectorAll('[data-ctl]')].every(e => e.disabled) && /Read-only/.test(p.text()), 'e2e viewer: every control locked');
    await p.go('#fans', 500);
    ok(p.d.querySelectorAll('tr[data-i]').length === 4 && p.d.querySelector('#save').disabled, 'e2e viewer: fan settings visible (4 fans), Save locked');
    ok(p.errors.length === 0, 'e2e viewer: no script errors' + (p.errors.length ? ' -> ' + p.errors.join(' | ') : ''));
    p.w.close();
  }
  {
    const p = page(LIVE, gasFetch(G), { key: keys.operator });
    await p.go('#dashboard', 500);
    ok(p.d.querySelectorAll('[data-feeder]').length===5 && p.d.querySelector('#bpw').disabled, 'e2e operator: five feeder controls available, Reset power (admin) locked');
    B.log.length = 0;
    p.d.querySelector('[data-feeder=main_feeder]').click();
    ok(await until(() => B.log.some(l=>l==='set_feeder {\"channel\":\"main_feeder\",\"value\":\"ON\"}') && /Done in/.test(p.bar())), 'e2e operator: main feeder ON command reaches board');
    ok(B.feederState.main_feeder===true && p.confirms.some(m=>/Turn ON main_feeder/.test(m)), 'e2e: main feeder ON is confirmed and latched');
    await wait(150);
    p.d.querySelector('[data-feeder=feed_line2]').click();
    ok(await until(() => B.feederState.feed_line2===true && /Done in/.test(p.bar())), 'e2e operator: feeder line 2 ON independently');
    ok(B.feederState.main_feeder===true && B.feederState.feed_line2===true, 'e2e: each feeder retains its own independent state');
    await wait(150);
    p.d.querySelector('#fsel').value = '2'; p.d.querySelector('#fmode').value = 'MANUAL_OFF'; p.d.querySelector('#fdur').value = '900';
    p.d.querySelector('#bfan').click();
    ok(await until(() => /Done in/.test(p.bar()) && B.log.length > 1), 'e2e operator: Set fan -> Done');
    ok(B.log.includes('set_fan_mode {"channel":"fan2","value":"MANUAL_OFF","duration_s":900}'), 'e2e: board got set_fan_mode fan2 MANUAL_OFF 900 s');
    ok(p.confirms.some(m => /F02 OFF/.test(m)), 'e2e: switching a fan OFF asks for confirmation');
    await wait(150);
    p.d.querySelector('#lsel').value = 'ON'; p.d.querySelector('#blt').click();
    ok(await until(() => B.log.includes('set_light_mode {"value":"ON","duration_s":1800}')), 'e2e: lights ON 30 min reaches the board');
    await until(() => !/Waiting|Sent|Sending/.test(p.bar()));
    await wait(150);
    B.refuse.gen_start = 'ATS is busy (ON_GEN)';
    p.d.querySelector('#bgen').click();
    ok(await until(() => /Failed/.test(p.bar())) && /ATS is busy/.test(p.bar()), 'e2e: a refused generator test run shows Failed + the board reason');
    ok(p.confirms.some(m => /TEST RUN/.test(m)), 'e2e: generator test run asks for confirmation');
    await wait(150);
    p.d.querySelector('#bclk').click();
    ok(await until(() => B.log.some(l => /^sync_clock/.test(l))), 'e2e: sync_clock reaches the board');
    const v = +JSON.parse(B.log.find(l => /^sync_clock/.test(l)).slice(11)).value;
    ok(Math.abs(v - Date.now() / 1000) < 5, 'e2e: sync_clock carries the cloud time (' + v + ')');
    await until(() => !/Waiting|Sent|Sending/.test(p.bar()));
    await p.go('#alarms', 500);
    ok(/pad sump water low/.test(p.text()) && p.d.querySelector('[data-ack="sump_low"]'), 'e2e: alarms page lists the active alarm with an Acknowledge button');
    p.d.querySelector('[data-ack="sump_low"]').click();
    ok(await until(() => B.log.some(l => l === 'ack_alarm {"value":"sump_low"}')), 'e2e: per-alarm acknowledge reaches the board');
    await until(() => !/Waiting|Sent|Sending/.test(p.bar()));
    await p.go('#alarms', 500);
    p.d.querySelector('[data-mute="15"]').click();
    ok(await until(() => B.log.some(l => l === 'mute_alarm {"value":15}')), 'e2e: mute 15 min reaches the board');
    await until(() => !/Waiting|Sent|Sending/.test(p.bar()));
    await p.go('#setpoints', 500);
    ok(p.d.querySelector('#save').disabled, 'e2e operator: Setpoints Save locked (admin only)');
    await p.go('#logs', 500);
    p.d.querySelector('[data-t="commands"]').click(); await wait(400);
    ok(/set_feeder/.test(p.text()) && /ONLINE_WEB/.test(p.text()) && /applied/.test(p.text()), 'e2e: Logs -> commands shows manual feeder commands, source ONLINE_WEB, applied');
    ok(p.errors.length === 0, 'e2e operator: no script errors' + (p.errors.length ? ' -> ' + p.errors.join(' | ') : ''));
    p.w.close();
  }
  {
    const p = page(LIVE, gasFetch(G), { key: keys.admin });
    await p.go('#setpoints', 500);
    const tg = p.d.querySelector('[data-k="target_c"]');
    ok(tg && tg.value === '25' && !p.d.querySelector('#save').disabled, 'e2e admin: Setpoints shows target 25 from the board, Save enabled');
    ok(/Flock day/.test(p.text()) && /14/.test(p.text()) && /06:00/.test(p.text()), 'e2e: age curve and light windows shown (read-only)');
    ok(p.d.querySelector('[data-k="mystery_flag"]'), 'e2e: an unknown board setting appears under "Other settings"');
    B.log.length = 0; const v0 = B.doc.version;
    tg.value = '26.5'; p.d.querySelector('[data-k="heater_enable"]').checked = true;
    p.d.querySelector('#save').click();
    ok(await until(() => /Saved on the board/.test(p.bar())), 'e2e admin: Save setpoints -> "Saved on the board" (' + p.bar() + ')');
    ok(B.log.join() === 'set target_c=26.5,set heater_enable=true' && B.doc.version === v0 + 2, 'e2e: the board got exactly the 2 changed values (' + B.log.join() + ')');
    await until(() => !/Waiting|Sent|Sending/.test(p.bar()) && p.d.querySelector('[data-k="target_c"]'));
    await wait(300);
    ok(p.d.querySelector('[data-k="target_c"]').value === '26.5', 'e2e: after saving, the page shows the board\'s new value');
    p.d.querySelector('[data-k="critical_c"]').value = '20';
    p.d.querySelector('#save').click();
    ok(p.alerts.some(a => /critical heat alarm must be above/.test(a)), 'e2e: critical below target is refused in the page');
    await p.go('#fans', 500);
    B.log.length = 0;
    p.d.querySelector('tr[data-i="3"] .role').value = 'TEMP';
    p.d.querySelector('tr[data-i="0"] .ins').checked = false;
    p.d.querySelector('[data-k="cycle_on_s"]').value = '90';
    p.d.querySelector('#save').click();
    ok(await until(() => /Saved on the board/.test(p.bar())), 'e2e admin: Save fan settings -> saved');
    ok(B.log.sort().join() === 'set cycle_on_s=90,set fans.1.installed=false,set fans.4.role="TEMP"', 'e2e: board got fans.1.installed, fans.4.role, cycle_on_s (' + B.log.join() + ')');
    await until(() => !/Waiting|Sent|Sending/.test(p.bar()));
    await wait(300);
    // another admin changed the settings meanwhile -> version conflict, page reloads
    await p.go('#setpoints', 500);
    B.doc.target_c = 24; B.doc.version += 1; agent.tick();
    p.d.querySelector('[data-k="target_c"]').value = '27';
    p.d.querySelector('#save').click();
    ok(await until(() => /Failed/.test(p.bar())) && /changed meanwhile/.test(p.bar()), 'e2e: stale page -> "settings changed meanwhile" (' + p.bar() + ')');
    await wait(500);
    ok(p.d.querySelector('[data-k="target_c"]').value === '24', 'e2e: page reloaded with the other admin\'s value');
    await p.go('#board', 500);
    ok(/SHED-7/.test(p.text()) && /192\.168\.1\.1/.test(p.text()) && /admin/.test(p.text()), 'e2e: Board details shows device id, gateway, role');
    ok(p.errors.length === 0, 'e2e admin: no script errors' + (p.errors.length ? ' -> ' + p.errors.join(' | ') : ''));
    p.w.close();
  }
  {   // IST time display, checked against Intl (not the page's code)
    B.tsOverride = 1795000000; agent.tick();
    const p = page(LIVE, gasFetch(G), { key: keys.viewer });
    await p.go('#dashboard', 500);
    ok(p.text().includes('Board time ' + istRef(1795000000)), 'e2e: epoch 1795000000 shown as ' + istRef(1795000000));
    await wait(1100);
    const ck = p.d.querySelector('#clk').textContent, ci = p.d.querySelector('#clkiso').textContent;
    ok(/^\d\d-\d\d-\d{4} \d\d:\d\d:\d\d IST$/.test(ck) && /^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\+05:30$/.test(ci), `header clock: ${ck} / ${ci}`);
    B.tsOverride = null; p.w.close();
  }
  {   // wrong key
    const p = page(LIVE, gasFetch(G), { key: 'z'.repeat(40) });
    await wait(500);
    ok(/Access key not accepted/.test(p.banner()), 'e2e: wrong key -> "Access key not accepted" banner');
    ok([...p.d.querySelectorAll('[data-ctl]')].every(e => e.disabled), 'e2e: wrong key -> controls locked');
    p.w.close();
  }
  {   // hostile values from the board: nothing becomes markup, on every page
    const X = '"><img src=x id=pwn onerror=alert(1)>';
    B.extraState = { phase: X, stage: X, cmd_source: X, pad: { on: true, reason: X }, lights: { on: true, mode: X }, feeders: { enabled: true, items: [{id:X,name:X,on:true}] },
      net: { eth0: X, ip: X, gw: X }, clock: { synced: true, source: X }, power: { source: X, state: X },
      alarms: [{ id: X, level: X, state: X, since: 1, acked: false, text: X }], board: { [X]: X, device_id: X },
      fans: [{ id: X, installed: true, role: X, mode: X, desired: true, commanded: true }] };
    B.doc.fans[0].role = X; B.doc.fans[0].mode = X; B.doc.mystery_flag = X;
    agent.tick();
    const p = page(LIVE, gasFetch(G), { key: keys.admin });
    for (const r of PAGES) {
      await p.go('#' + r, 500);
      const n = p.d.querySelectorAll('#view img, #pwn').length;
      ok(n === 0 && p.view().innerHTML.length > 100, `e2e hostile: #${r} renders, injected elements: ${n}`);
    }
    ok(p.errors.length === 0, 'e2e hostile: no script errors' + (p.errors.length ? ' -> ' + p.errors.join(' | ') : ''));
    p.w.close();
    B.extraState = {};
  }
  agent.stop();

  // ================================================================ 3. board has not sent state / settings yet; backend unreachable
  {
    const G2 = createGas({ now: Date.now() }), k2 = G2.run('setup()');
    const p = page(LIVE, gasFetch(G2), { key: k2.admin });
    await p.go('#dashboard', 400);
    ok(/has not sent its live state/.test(p.text()) && !!p.d.querySelector('#retry'), 'no board state yet: dashboard says so and offers retry');
    await p.go('#fans', 400);
    ok(/has not sent its settings/.test(p.text()), 'no board settings yet: Fan settings says so');
    await p.go('#alarms', 400);
    ok(/has not sent its alarm list/.test(p.text()), 'no board state yet: Alarms says so');
    ok(p.errors.length === 0, 'no board data: no script errors' + (p.errors.length ? ' -> ' + p.errors.join(' | ') : ''));
    p.w.close();
  }
  {
    const p = page(LIVE, () => Promise.reject(new Error('net down')));
    await wait(400);
    ok(/No connection to the cloud/.test(p.banner()), 'network down: banner shown');
    await p.go('#fans', 300);
    ok(/could not be loaded/.test(p.text()), 'network down: Fan settings shows a message, no crash');
    ok(p.errors.length === 0, 'network down: no script errors' + (p.errors.length ? ' -> ' + p.errors.join(' | ') : ''));
    p.w.close();
  }
  {   // a command that never finishes: "still pending", not "Failed"
    const f = (u, o) => { const b = JSON.parse(o.body);
      if (b.action === 'command') return reply({ ok: true, role: 'operator', id: 'C1' });
      if (b.action === 'command_status') return reply({ ok: true, role: 'operator', state: 'delivered' });
      return reply({ ok: true, role: 'operator', online: true, state: null, trend: [] }); };
    const p = page({ ...LIVE, CMD_TIMEOUT_S: 0.4 }, f);
    await p.go('#dashboard', 300);
    p.d.querySelector('#bfr').click();
    ok(await until(() => /Still pending on the board/.test(p.bar()), 3000), 'timeout -> "Still pending on the board" (' + p.bar() + ')');
    p.w.close();
  }
  console.log(`\n${pass} passed, ${fail} failed`); process.exit(fail ? 1 : 0);
})();
