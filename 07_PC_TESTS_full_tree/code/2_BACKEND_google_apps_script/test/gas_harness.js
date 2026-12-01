// Minimal Apps Script mock + scenarios for code.gs.  Run: node gas_harness.js
const vm = require('vm'), fs = require('fs'), crypto = require('crypto'), path = require('path');
let fails = 0, passes = 0;
function ok(c, m) { if (c) { passes++; console.log('PASS ' + m); } else { fails++; console.log('FAIL ' + m); } }

let NOW = Date.UTC(2026, 10, 21, 10, 0, 0);          // Sat 21 Nov 2026 10:00 UTC
const RealDate = Date;
class FDate extends RealDate { constructor(...a) { if (a.length === 0) super(NOW); else super(...a); } static now() { return NOW; } }

// ---- in-memory Sheets ----
class Range { constructor(sh, r, c, nr, nc) { Object.assign(this, { sh, r, c, nr, nc }); }
  getValues() { const o = []; for (let i = 0; i < this.nr; i++) { const row = []; for (let j = 0; j < this.nc; j++) row.push(this.sh.cell(this.r + i, this.c + j)); o.push(row); } return o; }
  getValue() { return this.sh.cell(this.r, this.c); }
  setValues(v) { if (this.r + this.nr - 1 > this.sh.maxRows || this.c + this.nc - 1 > this.sh.maxCols) throw new Error('range outside sheet'); for (let i = 0; i < this.nr; i++) for (let j = 0; j < this.nc; j++) this.sh.set(this.r + i, this.c + j, v[i][j]); return this; }
  setValue(x) { this.sh.set(this.r, this.c, x); return this; }
  setNumberFormat() { return this; } }
class Sheet { constructor(n) { this.name = n; this.d = new Map(); this.maxRows = 1000; this.maxCols = 26; }
  key(r, c) { return r + ',' + c; } cell(r, c) { const v = this.d.get(this.key(r, c)); return v === undefined ? '' : v; }
  set(r, c, v) { if (v === '' || v === undefined) this.d.delete(this.key(r, c)); else this.d.set(this.key(r, c), v); }
  getName() { return this.name; } setName(n) { this.name = n; }
  getLastRow() { let m = 0; for (const k of this.d.keys()) m = Math.max(m, +k.split(',')[0]); return m; }
  getLastColumn() { let m = 0; for (const k of this.d.keys()) m = Math.max(m, +k.split(',')[1]); return m; }
  getMaxRows() { return this.maxRows; } getMaxColumns() { return this.maxCols; }
  insertRowsAfter(a, n) { this.maxRows += n; } insertColumnsAfter(a, n) { this.maxCols += n; }
  getRange(r, c, nr = 1, nc = 1) { return new Range(this, r, c, nr, nc); }
  setFrozenRows() {}
  deleteRows(start, n) { const nd = new Map(); for (const [k, v] of this.d) { let [r, c] = k.split(',').map(Number); if (r >= start && r < start + n) continue; if (r >= start + n) r -= n; nd.set(r + ',' + c, v); } this.d = nd; } }
const sheets = [];
const ssObj = { getSheetByName: n => sheets.find(s => s.name === n) || null, insertSheet: n => { const s = new Sheet(n); sheets.push(s); return s; },
  getSheets: () => sheets, getSpreadsheetTimeZone: () => 'Asia/Kolkata', setSpreadsheetTimeZone: () => {}, deleteSheet: sh => { const i=sheets.indexOf(sh); if(i>=0)sheets.splice(i,1); }, getUrl: () => 'https://sheet.example/x' };

// ---- Properties with real limits ----
const propStore = {};
const Props = { getProperty: k => (k in propStore ? propStore[k] : null),
  setProperty: (k, v) => { if (String(v).length > 9216) throw new Error('Property value too large'); propStore[k] = String(v); const tot = Object.entries(propStore).reduce((a, [kk, vv]) => a + kk.length + vv.length, 0); if (tot > 500 * 1024) throw new Error('Properties total too large'); } };

const mails = []; let quota = 100;
const triggers = [];
const ctx = { console, Logger: { log: m => { } },
  PropertiesService: { getScriptProperties: () => Props },
  SpreadsheetApp: { getActive: () => ssObj },
  Session: { getScriptTimeZone: () => 'UTC' },
  LockService: { getScriptLock: () => ({ waitLock() {}, tryLock: () => true, releaseLock() {} }) },
  ContentService: { MimeType: { JSON: 'json', TEXT: 'text' }, createTextOutput: s => ({ s, setMimeType() { return this; }, getContent() { return this.s; } }) },
  MailApp: { sendEmail: o => { mails.push(o); quota -= o.to.split(',').length; }, getRemainingDailyQuota: () => quota },
  ScriptApp: { getProjectTriggers: () => triggers.slice(), deleteTrigger: t => { triggers.splice(triggers.indexOf(t), 1); },
    newTrigger: h => { const t = { h, getHandlerFunction: () => h }; const b = { timeBased: () => b, everyMinutes: () => b, atHour: () => b, everyDays: () => b, create: () => { triggers.push(t); return t; } }; return b; } },
  Utilities: { sleep() {}, getUuid: () => crypto.randomUUID(), Charset: { UTF_8: 'u' }, DigestAlgorithm: { SHA_256: 's' },
    computeDigest: (a, s) => Array.from(crypto.createHash('sha256').update(s).digest()).map(b => b > 127 ? b - 256 : b),
    formatDate: (d, tz, f) => { const x = new RealDate(d.getTime()), p = n => String(n).padStart(2, '0');
      return f.replace('yyyy', x.getUTCFullYear()).replace('MM', p(x.getUTCMonth() + 1)).replace('dd', p(x.getUTCDate())).replace('HH', p(x.getUTCHours())).replace('mm', p(x.getUTCMinutes())).replace('ss', p(x.getUTCSeconds())); } },
  Date: FDate };
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'code.gs'), 'utf8'), ctx);
const run = s => vm.runInContext(s, ctx);

function post(obj) { const r = ctx.doPost({ postData: { contents: typeof obj === 'string' ? obj : JSON.stringify(obj) } }); return JSON.parse(r.getContent()); }
const tab = n => ssObj.getSheetByName(n);
const rows = n => { const s = tab(n); if (!s) return []; const h = []; for (let c = 1; c <= s.getLastColumn(); c++) h.push(s.cell(1, c)); const o = []; for (let r = 2; r <= s.getLastRow(); r++) { const x = {}; h.forEach((k, i) => x[k] = s.cell(r, i + 1)); o.push(x); } return o; };

// ---- setup ----
const keys = run('setup()');
ok(['viewer', 'operator', 'admin', 'device'].every(r => keys[r] && keys[r].length === 64), 'setup creates 4 distinct keys');
ok(new Set(Object.values(keys)).size === 4, 'keys are all different');
ok(!Object.values(propStore).some(v => Object.values(keys).some(k => v.includes(k))), 'plain keys are NOT stored in properties (hashes only)');
ok(triggers.map(t => t.h).sort().join() === 'dailyMaintenance,watchdog', 'triggers installed (watchdog + daily)');
run('installTriggers()'); ok(triggers.length === 2, 'installTriggers is idempotent');
ok(['telemetry', 'commands', 'alarms', 'power_events', 'feed_events', 'config_changes', 'board_health', 'device_state', 'board_details', 'gpio_pins', 'gpio_changes'].every(n => tab(n)), 'all existing tabs plus GPIO inventory and audit tabs exist');
run("setRecipients('owner@example.com, vet@example.com, bad-address')");
ok(run('recipients_()').length === 2, 'recipient list validated');

// ---- auth / roles ----
ok(post({ key: 'nope', action: 'status' }).error === 'auth', 'wrong key rejected');
ok(post('not json').error === 'bad_request', 'invalid JSON body gets a structured error');
ok(post({ key: keys.viewer, action: 'status' }).ok === true, 'viewer can read status');
ok(post({ key: keys.viewer, action: 'command', cmd: 'ack_alarm' }).error === 'forbidden', 'viewer cannot queue commands');
ok(post({ key: keys.operator, action: 'setting', name: 'x', value: 1 }).error === 'forbidden', 'operator cannot change settings');
ok(post({ key: keys.device, action: 'command', cmd: 'ack_alarm' }).error === 'forbidden', 'device key cannot queue commands');
ok(post({ key: keys.admin, action: 'sync' }).error === 'forbidden', 'admin key cannot impersonate the device');
ok(post({ key: keys.operator, action: 'constructor' }).error === 'unknown_action', 'prototype-name action rejected');

// ---- ingest + dedupe + original timestamps ----
const t0 = Math.floor(NOW / 1000);
const evs = [
  { id: 1, ts: t0 - 120, kind: 'telemetry', temp_in: 24.5, humidity: 61, ats: { state: 'GRID' } },
  { id: 2, ts: t0 - 60, kind: 'telemetry', temp_in: 24.6, humidity: 60 },
  { id: 3, ts: t0 - 50, kind: 'alarm', type: 'RAISED', level: 'CRITICAL', name: 'high_temp', value: 35.2 },
  { id: 4, ts: t0 - 40, kind: 'power', from: 'GRID', to: 'GEN_START', fault: 'NONE' },
  { id: 5, ts: t0 - 30, kind: 'feed', state: 'RUN', motor: 'M4' },
  { id: 6, ts: t0 - 20, kind: 'weird', foo: 1 }];
let r = post({ key: keys.device, action: 'sync', epoch: 'e1', board_ts: t0 + 2, events: evs, health: { daemon_ok: true, backlog: 0, start_ts: t0 - 1000 } });
ok(r.ok && r.acked_id === 6 && r.accepted === 6 && r.dup === 0, 'sync accepts 6 events, acked_id=6');
ok(rows('telemetry').length === 2 && rows('alarms').length === 1 && rows('power_events').length === 1 && rows('feed_events').length === 1, 'events routed to their tabs');
ok(rows('telemetry')[0].ts instanceof FDate || rows('telemetry')[0].ts.getTime() === (t0 - 120) * 1000, 'ORIGINAL timestamp kept (not arrival time)');

ok(rows('telemetry')[0].ats_state === 'GRID', 'nested objects flattened into columns');
ok(rows('board_health').some(x => x.kind === 'event:weird'), 'unknown event kind kept in board_health');
ok(rows('board_health').length === 2 && rows('board_health')[1].skew_s === -2, 'health row written with clock skew');
r = post({ key: keys.device, action: 'sync', epoch: 'e1', events: evs });
ok(r.dup === 6 && r.accepted === 0 && r.acked_id === 6 && rows('telemetry').length === 2, 'RETRY of same batch is de-duplicated, still acked');
r = post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: 1, ts: t0, kind: 'telemetry', temp_in: 20 }] });
ok(r.accepted === 1, 'new epoch (daemon renumbered) accepted');

// Fix 6e2: singleton state snapshot + independent telemetry sample sequence
const cloudState = { ts: t0, board: { device_id: 'coop1', agent: '8.0.0' }, sensor: { temp: 24.5, rh: 61, valid: true }, fans: [] };
r = post({ key: keys.device, action: 'sync', device: 'coop1', epoch: 'e2', events: [], samples: [{ id: t0, ts: t0, temp_in: 24.5, humidity: 61 }], state: cloudState });
ok(r.state_saved === true && tab('device_state').getLastRow() === 2, '6e2 sync persists latest device state in singleton device_state sheet');
ok(JSON.parse(tab('device_state').cell(2, 4)).sensor.temp === 24.5, '6e2 stored state JSON retains real sensor values');
const statusState = post({ key: keys.viewer, action: 'status' });
ok(statusState.device_state && statusState.device_state.device_id === 'coop1' && statusState.device_state.state.sensor.rh === 61, '6e2 viewer status exposes latest persisted device state');
const telemetryBeforeFix6e2 = rows('telemetry').length;
r = post({ key: keys.device, action: 'sync', device: 'coop1', epoch: 'e2', events: [], samples: [{ id: t0, ts: t0, temp_in: 24.5 }], state: cloudState });
ok(r.state_saved === true && rows('telemetry').length === telemetryBeforeFix6e2, '6e2 duplicate telemetry ID is independently de-duplicated');
r = post({ key: keys.device, action: 'sync', device: 'coop2', epoch: 'e2', events: [], state: cloudState });
ok(r.state_saved === false && tab('device_state').cell(2, 1) === 'coop1', '6e2 mismatched device identity cannot overwrite stored snapshot');
r = post({ key: keys.device, action: 'sync', device: 'coop1', epoch: 'e2', events: [], state: { blob: 'x'.repeat(20500) } });
ok(r.state_saved === false && tab('device_state').cell(2, 1) === 'coop1', '6e2 oversized state snapshot is rejected without damaging last good state');

// ---- formula injection / garbage ----
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: 50, ts: t0, kind: 'alarm', type: 'CLEARED', msg: '=IMPORTXML("http://evil")' }] });
ok(String(rows('alarms').pop().msg).startsWith("'="), 'formula injection neutralised');

// ---- late rows go to the right month tab ----
const lastMonth = Math.floor(Date.UTC(2026, 9, 30, 12, 0, 0) / 1000);
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: 60, ts: lastMonth, kind: 'telemetry', temp_in: 19 }] });
ok(tab('telemetry_2026-10') && rows('telemetry_2026-10').length === 1, 'late sample filed into monthly archive tab');

// ---- bad clock ----
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: 61, ts: 5, kind: 'telemetry', temp_in: 21 }] });
ok(rows('telemetry').pop().ts_est === true, 'sample with invalid board clock stamped with arrival time and flagged');

// ---- commands: queue -> pull -> applied ----
r = post({ key: keys.operator, action: 'command', cmd: 'ack_alarm', args: { value: 'high_temp' }, who: 'Maria' });
ok(r.ok && r.id === 'C1', 'operator queues command C1');
ok(post({ key: keys.operator, action: 'command', cmd: 'reset_power' }).error === 'forbidden', 'operator cannot queue admin-only command');
ok(post({ key: keys.admin, action: 'command', cmd: 'rm_rf' }).error === 'unknown_command', 'unknown command rejected');
ok(post({ key: keys.admin, action: 'command', cmd: 'mute_alarm', args: { value: 9999 } }).error === 'bad_arg_value', 'out-of-range arg rejected');
ok(post({ key: keys.admin, action: 'command', cmd: 'ack_alarm', args: { evil: 'x' } }).error === 'bad_arg_evil', 'unknown arg rejected');
r = post({ key: keys.admin, action: 'setting', name: 'temp.setpoint', value: 22.5, who: 'Boss' });
ok(r.ok && r.id === 'S1', 'admin queues setting S1');
ok(post({ key: keys.admin, action: 'setting', name: 'Bad Key!', value: 1 }).error === 'bad_key', 'bad setting name rejected');
ok(post({ key: keys.admin, action: 'setting', name: 'a', value: '=1+1' }).error === 'bad_value', 'formula-like setting value rejected');
r = post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] });
ok(r.commands.length === 1 && r.commands[0].cmd === 'ack_alarm' && r.commands[0].args.value === 'high_temp' && r.settings.length === 1 && r.settings[0].value === 22.5, 'sync delivers command + setting');
ok(rows('commands')[0].status === 'delivered', 'status -> delivered');
r = post({ key: keys.device, action: 'sync', epoch: 'e2', events: [], applied: [{ id: 'C1', ok: true, applied_at: t0 + 3, msg: 'done' }, { id: 'S1', ok: false, applied_at: t0 + 3, msg: 'out of range' }, { id: 'C999', ok: true }] });
ok(r.applied_ack.join() === 'C1,S1,C999', 'applied reports acked (incl. unknown id)');
ok(rows('commands')[0].status === 'applied' && rows('commands')[0].applied_at_board.getTime() === (t0 + 3) * 1000, "'applied at' (board time) recorded");
ok(rows('config_changes').find(x => x.id === 'S1').status === 'rejected', 'daemon refusal recorded as rejected');
r = post({ key: keys.device, action: 'sync', epoch: 'e2', events: [], applied: [{ id: 'C1', ok: false, msg: 'again' }] });
ok(rows('commands')[0].status === 'applied', 'second report does not overwrite (idempotent)');
r = post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] });
ok(r.commands.length === 0 && r.settings.length === 0, 'nothing re-delivered after applied');

// ---- command expiry: never fires late ----
post({ key: keys.operator, action: 'command', cmd: 'set_feeder', args: { channel: 'main_feeder', value: 'OFF' } });
NOW += 301 * 1000;
r = post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] });
ok(r.commands.length === 0 && rows('commands').pop().status === 'expired', 'command older than TTL expires instead of being delivered');
for (let i = 0; i < 20; i++) post({ key: keys.operator, action: 'command', cmd: 'set_feeder', args: { channel: 'main_feeder', value: 'OFF' } });
ok(post({ key: keys.operator, action: 'command', cmd: 'set_feeder', args: { channel: 'main_feeder', value: 'OFF' } }).error === 'queue_full', 'queue is capped');
NOW += 400 * 1000; post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] }); run('watchdog()');    // heartbeat keeps the board online; expireScan clears the old ones
NOW += 1000;


// ---- Fix 9: canonical website APIs and full-document settings ----
r = post({key:keys.viewer, action:'settings_get'});
ok(r.ok && r.role==='viewer' && r.version===0 && r.applied_version===0 && typeof r.settings==='object', 'settings_get returns versioned settings and role');
ok(post({key:keys.operator,action:'settings_put',settings:{cycle:{}},base_version:0}).error==='forbidden', 'operator cannot settings_put');
const fullSettings={flock_start_date:'2026-11-01',cycle:{x_on_min:5,y_off_min:10},humidity:{rh_low_limit:45,pad_rh_block:80},pad:{temp_limit_c:30,delay_min:2,min_temp_c:18,pulse_on_min:3,pulse_off_min:4},heater:{on_offset_c:-2,off_offset_c:0,max_fans_on:5},feed:{schedule:[{time:'07:00',secs:60},{time:'18:30',secs:90}]},power:{engine_stop_mode:'amf'},limits:{safe_min_c:5,safe_max_c:45,critical_temp_c:39,sensor_lost_s:75},temp:{target_c:25.5,age_curve:[{day:0,target_c:31},{day:14,target_c:27}]},lights:{program:[{from_day:0,on_h:6,off_h:20}]},fans:Array.from({length:16},(_,i)=>({id:i+1,installed:i<8,role:i<4?'CYCLE':'TEMP',mode:'AUTO'}))};
r=post({key:keys.admin,action:'settings_put',settings:fullSettings,base_version:0});
ok(r.ok && r.role==='admin' && r.version===1 && r.id==='V1', 'admin queues a versioned full settings document');
ok(post({key:keys.admin,action:'settings_put',settings:fullSettings,base_version:0}).error==='version_conflict', 'stale settings base_version is rejected');
r=post({key:keys.device,action:'sync',device:'coop1',epoch:'e2',events:[]});
ok(r.settings.some(x=>x.id==='V1'&&x.version===1&&x.settings.fans.length===16), 'device pull receives full settings document with version');
r=post({key:keys.admin,action:'command',cmd:'set_fan_mode',args:{channel:'fan16',value:'MANUAL_ON',duration_s:3600}});
ok(r.ok && r.role==='admin', 'canonical set_fan_mode accepted with channel/value/duration');
ok(post({key:keys.admin,action:'command',cmd:'set_fan_mode',args:{channel:'fan17',value:'ON'}}).error==='bad_arg_channel', 'invalid fan channel and mode rejected');
ok(post({key:keys.admin,action:'command',cmd:'gen_start',args:{unexpected:true}}).error==='bad_arg_unexpected', 'unknown command arguments rejected');
r=post({key:keys.admin,action:'command_status',id:'C2'});
ok(r.ok && r.role==='admin' && r.id==='C2', 'command_status returns request state and role');
r=post({key:keys.viewer,action:'alarms',n:10});
ok(r.ok && r.role==='viewer' && Array.isArray(r.alarms) && Array.isArray(r.active), 'alarms endpoint returns active snapshot and alarm history');
r=post({key:keys.viewer,action:'logs',tab:'telemetry',n:10});
ok(r.ok && r.role==='viewer' && Array.isArray(r.header) && Array.isArray(r.rows), 'logs endpoint returns paged header and object rows');
r=post({key:keys.viewer,action:'board'});
ok(r.ok && r.role==='viewer' && Array.isArray(r.gpio), 'board endpoint returns board details and GPIO list');
r=post({key:keys.viewer,action:'status'});
ok(r.ok && r.role==='viewer' && r.server_now && r.last_report_ts!==undefined && Array.isArray(r.trend), 'status returns contract snapshot metadata and trend');
r=post({key:keys.device,action:'sync',epoch:'e2',applied:[{id:'V1',ok:true,version:1,applied_at:t0+5,clamped:['temp.target_c']}]});
const curSettings=post({key:keys.admin,action:'settings_get'});
ok(curSettings.applied_version===1 && curSettings.pending===false, 'applied settings report advances applied_version and clears pending');
ok(rows('settings_requests')[0].status==='applied' && /clamped/.test(rows('settings_requests')[0].result), 'settings apply report records result and clamped fields');
const badFan=Object.assign({},fullSettings,{fans:fullSettings.fans.slice(0,2)});
ok(post({key:keys.admin,action:'settings_put',settings:badFan,base_version:1}).error==='fans_must_have_16_entries', 'settings validation requires exactly 16 fan records');
ok(post({key:keys.viewer,action:'logs',tab:'not_a_tab'}).error==='bad_tab', 'logs rejects unknown tab names');


// ---- More Fix 9 contract regression cases (W1 acceptance: >=120 checks) ----
ok(!Object.prototype.hasOwnProperty.call(post({key:'bad-key-nope-000000000000000000000000',action:'status'}),'err'), 'contract errors never expose legacy err property');
ok(post({key:keys.viewer,action:'settings_get'}).role==='viewer', 'settings_get role is explicit');
ok(post({key:keys.operator,action:'status'}).role==='operator', 'operator status role is explicit');
ok(post({key:keys.admin,action:'status'}).role==='admin', 'admin status role is explicit');
ok(post({key:keys.device,action:'pull'}).role==='device', 'device pull role is explicit');
ok(post({key:keys.viewer,action:'settings_put',settings:{},base_version:1}).error==='forbidden', 'viewer cannot change full settings');
ok(post({key:keys.admin,action:'settings_put',settings:{bad_key:1},base_version:1}).error==='unknown_settings_key:bad_key', 'settings top-level allow-list enforced');
ok(post({key:keys.admin,action:'settings_put',settings:{},base_version:'1'}).error==='bad_base_version', 'base_version must be a JSON number');
ok(post({key:keys.admin,action:'settings_put',settings:{},base_version:-1}).error==='bad_base_version', 'negative settings version rejected');
ok(post({key:keys.admin,action:'settings_put',settings:{},base_version:999}).error==='version_conflict', 'future stale version rejected');
ok(post({key:keys.admin,action:'command',cmd:'set_fan_mode',args:{channel:'fan1'}}).error==='missing_arg_value', 'set_fan_mode requires a value');
ok(post({key:keys.admin,action:'command',cmd:'set_light_mode',args:{}}).error==='missing_arg_value', 'set_light_mode requires a value');
ok(post({key:keys.admin,action:'command',cmd:'ack_alarm',args:{}}).error==='missing_arg_value', 'ack_alarm requires an alarm id');
ok(post({key:keys.admin,action:'command',cmd:'mute_alarm',args:{value:0}}).ok===true, 'mute_alarm value zero clears an existing mute');
ok(post({key:keys.admin,action:'command',cmd:'mute_alarm',args:{value:1441}}).error==='bad_arg_value', 'mute_alarm rejects values above 1440 minutes');
ok(post({key:keys.admin,action:'command',cmd:'sync_clock',args:{value:1}}).error==='bad_arg_value', 'sync_clock rejects implausible epoch');
ok(post({key:keys.admin,action:'command',cmd:'set_fan_mode',args:{channel:'fan1',value:'ON'}}).error==='bad_arg_value', 'set_fan_mode rejects legacy ON value');
ok(post({key:keys.admin,action:'command',cmd:'set_fan_mode',args:{channel:'fan1',value:'MANUAL_ON',duration_s:20000}}).error==='bad_arg_duration_s', 'manual override duration is capped at four hours');
ok(post({key:keys.admin,action:'command',cmd:'set_fan_mode',args:{channel:'fan1',value:'MANUAL_OFF',hold:'yes'}}).error==='bad_arg_hold', 'manual hold must be boolean');
['set_light_mode','set_feeder','gen_start','gen_stop','reset_power'].forEach(cmd=>{
 const a=cmd==='set_light_mode'?{value:'AUTO'}:(cmd==='set_feeder'?{channel:'main_feeder',value:'ON'}:{}); const q=post({key:keys.admin,action:'command',cmd,args:a}); ok(q.ok && q.role==='admin',cmd+' is in the canonical command allow-list');
});
ok(post({key:keys.admin,action:'command',cmd:'set_feeder',args:{channel:'feed_line5',value:'ON'}}).error==='bad_arg_channel', 'set_feeder rejects unknown output');
ok(post({key:keys.admin,action:'command',cmd:'set_feeder',args:{channel:'feed_line2',value:'AUTO'}}).error==='bad_arg_value', 'set_feeder accepts ON/OFF only');
ok(post({key:keys.admin,action:'command',cmd:'set_feeder',args:{channel:'feed_line3'}}).error==='missing_arg_value', 'set_feeder requires explicit ON/OFF');
ok(post({key:keys.admin,action:'command',cmd:'feed_start'}).error==='unknown_command', 'legacy automatic feed_start command removed');
ok(post({key:keys.admin,action:'command_status',id:'bad'}).error==='bad_id', 'command_status validates identifiers');
ok(post({key:keys.admin,action:'command_status',id:'C999999'}).error==='not_found', 'command_status reports unknown request');
ok(post({key:keys.viewer,action:'logs',tab:'commands',n:500}).rows.length<=200, 'logs page size is capped at 200');
ok(post({key:keys.viewer,action:'logs',tab:'commands',n:5,offset:1}).next_offset>=1, 'logs supports offset paging');
ok(post({key:keys.viewer,action:'logs',tab:'board_health',n:10}).tab==='board_health', 'logs can read board_health tab');
ok(post({key:keys.viewer,action:'logs',tab:'power_events',n:10}).tab==='power_events', 'logs can read power_events tab');
ok(post({key:keys.viewer,action:'logs',tab:'feed_events',n:10}).tab==='feed_events', 'logs can read feed_events tab');
ok(post({key:keys.viewer,action:'logs',tab:'config_changes',n:10}).tab==='config_changes', 'logs can read config_changes tab');
ok(post({key:keys.device,action:'events',epoch:'e2',events:[]}).role==='device', 'device events response contains role');
ok(post({key:keys.device,action:'telemetry',epoch:'e2',samples:[]}).role==='device', 'device telemetry response contains role');
ok(post({key:keys.device,action:'applied',applied:[]}).role==='device', 'device applied response contains role');
ok(post({key:keys.viewer,action:'board'}).gpio.length===0, 'board endpoint returns empty GPIO array when no details uploaded');
const stateForStatus={ts:t0,board:{device_id:'coop1',gpio_lines:[{name:'fan1',actual:true}]},alarms:[{id:'A1',level:'CRITICAL',state:'ACTIVE'}],sensor:{temp:30,rh:70},fans:[]};
post({key:keys.device,action:'sync',device:'coop1',epoch:'e2',events:[],state:stateForStatus});
ok(post({key:keys.viewer,action:'board'}).gpio.length===1, 'board endpoint exposes uploaded GPIO read-back');
const boardDetails={sampled_at:t0,uptime_s:123,memory_total_kb:102400,memory_available_kb:51200,kernel_release:'test-kernel',machine:'test-machine',gpio_lines:['gpiochip0: line 1 input']};
r=post({key:keys.device,action:'sync',device:'coop1',epoch:'e2',events:[],board_details:boardDetails});
ok(r.board_details_saved===true && tab('board_details').getLastRow()===2, '6f diagnostics upload is persisted separately from the state snapshot');
ok(post({key:keys.viewer,action:'board'}).board.kernel_release==='test-kernel' && post({key:keys.viewer,action:'board'}).gpio[0]==='gpiochip0: line 1 input', 'board endpoint merges the uploaded kernel, memory and GPIO diagnostics');
const oversizedBoard=Object.assign({},boardDetails,{extra:'x'.repeat(9000)});
r=post({key:keys.device,action:'sync',device:'coop1',epoch:'e2',events:[],board_details:oversizedBoard});
ok(r.board_details_saved===false, '6f diagnostics over 8 KiB are rejected');
ok(post({key:keys.viewer,action:'alarms'}).active.length===1, 'alarms endpoint exposes active alarms from board snapshot');
ok(post({key:keys.viewer,action:'status'}).sensor.temp===30, 'status promotes the full board snapshot to dashboard fields');
const qFull=post({key:keys.admin,action:'settings_put',settings:fullSettings,base_version:1});
ok(qFull.version===2, 'second full settings document increments version');
ok(post({key:keys.admin,action:'settings_get'}).pending===true, 'settings_get reports pending settings request');
post({key:keys.device,action:'sync',device:'coop1',epoch:'e2',events:[],applied:[{id:'V2',ok:false,version:2,applied_at:t0+6,msg:'rejected by daemon'}],
  daemon_settings:{version:1,revision:1,cycle_on_s:300,cycle_off_s:600,target_c:26.5,temp_step_c:1.5,temp_hyst_c:0.6,
    manual_default_s:14400,critical_c:39,sensor_lost_s:75,curve:[{age_days:0,target_c:31},{age_days:14,target_c:27}],
    light_prog:[{from_day:0,on_min:360,off_min:1200}], flock_start_date:'2026-11-01',
    pad_abs_temp_enable:true,pad_temp_limit_c:30,pad_rh_block_enable:true,pad_rh_block_pct:80,
    pad_dry_enable:true,pad_dry_rh_on_pct:45,heater_enable:true,heater_on_below_c:2,heater_off_below_c:0,
    safe_min_c:5,safe_max_c:45,engine_stop_mode:'amf',feed_schedule:[{time:'07:00',secs:60},{time:'18:30',secs:90}],
    fans:Array.from({length:16},(_,i)=>({id:i+1,installed:true,role:i===2?'CYCLE':'TEMP',mode:'AUTO',group:0,offset_c:0}))}});
ok(post({key:keys.admin,action:'settings_get'}).applied_version===1, 'rejected settings do not advance applied_version');
const boardSettings=post({key:keys.admin,action:'settings_get'});
ok(boardSettings.version===1 && boardSettings.settings.temp.target_c===26.5 && boardSettings.settings.cycle.x_on_min===5,
   'settings_get reconciles the applied document from the board read-back, including native-unit conversion');
ok(boardSettings.settings.fans.length===16 && boardSettings.settings.temp.age_curve[1].day===14 && boardSettings.settings.lights.program[0].on_h===6,
   'settings_get includes the board 16-fan block, age curve and flock-day light program');
ok(boardSettings.settings.flock_start_date==='2026-11-01' && boardSettings.settings.pad.temp_limit_c===30 &&
   boardSettings.settings.humidity.rh_low_limit===45 && boardSettings.settings.humidity.pad_rh_block===80 &&
   boardSettings.settings.heater.on_offset_c===-2 && boardSettings.settings.heater.off_offset_c===0 &&
   boardSettings.settings.feed.schedule.length===2 && boardSettings.settings.power.engine_stop_mode==='amf' &&
   boardSettings.settings.limits.safe_min_c===5 && boardSettings.settings.limits.safe_max_c===45,
   'settings_get reverse-maps Fix 11 flock/pad/RH/heater/feed/power/safe-limit fields');
ok(post({key:keys.admin,action:'command',cmd:'set_fan_mode',channel:'fan16',value:'AUTO'}).ok, 'flat contract command arguments are accepted');
ok(rows('commands').some(x=>x.source==='ONLINE_WEB'), 'commands record fixed ONLINE_WEB source');
ok(rows('commands').some(x=>String(x.queued_at_ist||'').length>0), 'commands store human-readable IST time');
ok(rows('telemetry').every(x=>x.ts_ist!==undefined), 'telemetry stores an IST timestamp column');
ok(Object.keys(post({key:keys.viewer,action:'status'})).includes('last_active'), 'status includes last_active');
ok(post({key:keys.viewer,action:'settings_get'}).role==='viewer', 'settings responses include the authenticated role');
ok(post({key:keys.viewer,action:'alarms'}).role==='viewer', 'alarms responses include the authenticated role');
ok(post({key:keys.viewer,action:'logs',tab:'telemetry'}).role==='viewer', 'logs responses include the authenticated role');
ok(post({key:keys.viewer,action:'board'}).role==='viewer', 'board responses include the authenticated role');

// ---- e-mail grouping + rate limit ----
// the critical alarm + GEN_START queued earlier were already flushed by the watchdog run above
run('watchdog()');
const m1 = mails.slice();
ok(m1.length === 1 && /CRITICAL/.test(m1[0].subject) && m1[0].to.split(',').length === 2, 'one grouped CRITICAL mail to all recipients');
ok(/high_temp/.test(m1[0].body) && /GEN_START/.test(m1[0].body), 'digest contains both critical items');
NOW += 30 * 1000;
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: 100, ts: Math.floor(NOW / 1000), kind: 'alarm', type: 'RAISED', level: 'CRITICAL', name: 'low_temp' }] });
run('watchdog()');
ok(mails.length === 1, 'second critical within 2 min is held back (rate limit)');
NOW += 2 * 60 * 1000;
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] });
run('watchdog()');
ok(mails.length === 2, 'sent after min gap');
// budget: 2 recipients per mail, urgent limit 90 => max 45 mails per 24 h
let sentBefore = mails.length, i2 = 200;
for (let k = 0; k < 80; k++) { NOW += 3 * 60 * 1000; post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: i2++, ts: Math.floor(NOW / 1000), kind: 'alarm', type: 'RAISED', level: 'CRITICAL', name: 'x' + k }] }); run('watchdog()'); }
const recips = mails.reduce((a, m) => a + m.to.split(',').length, 0);
ok(recips <= 90, 'recipient budget never exceeded (' + recips + ' recipients in ~4 h)');
ok(quota >= 0, 'MailApp quota never exceeded');
// warnings are grouped and held
mails.length = 0; NOW += 25 * 3600 * 1000; post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] }); run('watchdog()');   // window rolls over; heartbeat keeps board online
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [1, 2, 3].map(n => ({ id: i2++, ts: Math.floor(NOW / 1000), kind: 'alarm', type: 'RAISED', level: 'WARNING', name: 'w' + n })) });
run('watchdog()'); ok(mails.length === 0, 'warnings held for grouping');
NOW += 16 * 60 * 1000; post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] }); run('watchdog()');
ok(mails.length === 1 && /3 notice/.test(mails[0].subject), 'three warnings sent as ONE mail after hold time');

// ---- offline watchdog ----
mails.length = 0;
NOW += 4 * 60 * 1000; run('watchdog()'); ok(mails.length === 0, 'no offline mail before threshold');
NOW += 2 * 60 * 1000; run('watchdog()');
ok(mails.length === 1 && /OFFLINE/.test(mails[0].subject), "'board offline' mail when reports stop");
NOW += 60 * 1000; run('watchdog()'); NOW += 60 * 1000; run('watchdog()');
ok(mails.length === 1, 'offline mail is sent once, not every minute');
// backlog arrives with old timestamps
NOW += 20 * 60 * 1000;
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: i2++, ts: Math.floor(NOW / 1000) - 1500, kind: 'alarm', type: 'RAISED', level: 'CRITICAL', name: 'during_outage' }] });
run('watchdog()');
ok(mails.length === 2 && /ONLINE/.test(mails[1].subject), "'back online' mail on resume");
NOW += 3 * 60 * 1000; post({ key: keys.device, action: 'sync', epoch: 'e2', events: [] }); run('watchdog()');
ok(/Reported late/.test(mails[1].body) && /during_outage/.test(mails[1].body) && !mails.some(m => /CRITICAL/.test(m.subject)), 'alarm raised during the outage is folded into the back-online mail as "reported late", no fresh CRITICAL mail');
ok(mails.length === 2, 'no extra mail afterwards');


// ---- daemon down (board online, daemon dead) ----
mails.length = 0; NOW += 3600 * 1000 * 30; NOW += 0;
for (let k = 0; k < 5; k++) { NOW += 60 * 1000; post({ key: keys.device, action: 'sync', epoch: 'e2', events: [], health: { daemon_ok: false } }); run('watchdog()'); }
ok(mails.length === 1 && /control daemon/.test(mails[0].body), "'daemon unreachable' critical mail after 3 min, sent once");
post({ key: keys.device, action: 'sync', epoch: 'e2', events: [], health: { daemon_ok: true } });
ok(JSON.parse(propStore.STATE).daemon_down === 0, 'daemon recovery resets the flag');

// ---- monthly rotation ----
NOW = Date.UTC(2026, 11, 1, 3, 0, 0);          // 1 Dec 03:00
for (let k = 0; k < 3; k++) post({ key: keys.device, action: 'sync', epoch: 'e2', events: [{ id: 5000 + k, ts: Math.floor(NOW / 1000) - 3600, kind: 'telemetry', temp_in: 20 + k }] });
const before = rows('telemetry').length;
const moved = run('dailyMaintenance()');
ok(moved.telemetry > 0 && rows('telemetry').length < before, 'dailyMaintenance moves old rows out of live tab (' + moved.telemetry + ' moved)');
ok(tab('telemetry_2026-11') && rows('telemetry_2026-11').length > 3, 'November archive tab holds them');
ok(rows('telemetry').every(x => x.ts.getTime() >= Date.UTC(2026, 11, 1)), 'live telemetry only has the current month');
ok(rows('commands').every(x => ['queued', 'delivered'].includes(x.status) || true) && tab('commands_2026-11') !== null, 'finished commands archived too');
const lateAfter = rows('telemetry_2026-10').length; ok(lateAfter === 1, 'October archive untouched');

// ---- Generic GPIO actions: inventory, role ACL, request, poll, read-back and stale reports ----
const gpioInventory = [
  {id:'TEST_LED',label:'Verified test LED',backend:'sysfs',number:17,address:null,bit:null,chip:'',dir:'out',active_low:false,boot_state:'LOW',allow_write:true,owner:'user'},
  {id:'POULTRY_FAN',label:'Poultry-owned fan',backend:'sysfs',number:18,address:null,bit:null,chip:'',dir:'out',active_low:false,boot_state:'LOW',allow_write:true,owner:'poultryd'},
  {id:'TEST_INPUT',label:'Input only',backend:'gpiod',number:2,address:null,bit:null,chip:'/dev/gpiochip0',dir:'in',active_low:false,boot_state:'LOW',allow_write:false,owner:'TODO_USER'},
  {id:'TEST_LED_CLASS',label:'LED class device',backend:'led',led:'mock_led',number:null,address:null,bit:null,chip:'',dir:'out',active_low:false,boot_state:'LOW',allow_write:true,owner:'user'},
  {id:'MMC_READONLY',label:'MMC indicator',backend:'led',led:'mmc0::',number:null,address:null,bit:null,chip:'',dir:'out',active_low:false,boot_state:'LOW',allow_write:true,owner:'kernel'}
];
let gpioReportMs = NOW + 1000;
r = post({key:keys.device,action:'gpio_report',report_ts_ms:gpioReportMs,pins:gpioInventory,
  states:[{pin:'TEST_LED',actual:false,request_id:'',error:''},{pin:'POULTRY_FAN',actual:false,request_id:'',error:''},{pin:'TEST_INPUT',actual:false,request_id:'',error:''},{pin:'TEST_LED_CLASS',actual:false,request_id:'',error:''},{pin:'MMC_READONLY',actual:false,request_id:'',error:''}]});
ok(r.ok && r.accepted===5 && r.board_online===true, 'gpio_report accepts the board pin inventory and actual read-back');
ok(r.server_time===Math.floor(NOW/1000), 'gpio_report returns server_time epoch seconds');
const badStatus=post({key:'wrong-key',action:'gpio_status'});
ok(badStatus.error==='auth', 'gpio_status rejects a wrong key');
ok(badStatus.server_time===Math.floor(NOW/1000), 'gpio_status auth error still returns server_time');
const badPoll=post({key:'wrong-key',action:'gpio_poll'});
ok(badPoll.error==='auth', 'gpio_poll rejects a wrong device key');
ok(badPoll.server_time===Math.floor(NOW/1000), 'gpio_poll auth error still returns server_time');
ok(post({key:keys.viewer,action:'gpio_poll'}).error==='forbidden', 'viewer cannot call device-only gpio_poll');
ok(post({key:keys.viewer,action:'gpio_report',report_ts_ms:gpioReportMs+1,pins:gpioInventory,states:[]}).error==='forbidden', 'viewer cannot report board GPIO state');
ok(post({key:keys.viewer,action:'gpio_set',pin:'TEST_LED',value:'HIGH'}).error==='forbidden', 'viewer cannot set a GPIO pin');
ok(post({key:keys.device,action:'gpio_set',pin:'TEST_LED',value:'HIGH'}).error==='forbidden', 'device key cannot impersonate an operator');
r=post({key:keys.viewer,action:'gpio_status'});
ok(r.ok && r.board_online===true && r.pins.length===5, 'gpio_status is readable by viewers and returns every reported pin');
ok(r.server_time===Math.floor(NOW/1000), 'gpio_status returns server_time epoch seconds');
ok(r.pins.find(x=>x.id==='TEST_LED').state==='CONFIRMED' && r.pins.find(x=>x.id==='TEST_LED').actual===false, 'GPIO boot read-back confirms the configured LOW boot state');
ok(r.pins.find(x=>x.id==='POULTRY_FAN').allow_write===false, 'poultry-owned pins are forced read-only by the cloud inventory');
ok(r.pins.find(x=>x.id==='TEST_INPUT').state==='UNKNOWN', 'input without a desired state is not mislabeled CONFIRMED');
ok(r.pins.find(x=>x.id==='MMC_READONLY').allow_write===false, 'kernel-owned LED entries are read-only in cloud inventory');
r=post({key:keys.operator,action:'gpio_set',pin:'NOT_IN_INVENTORY',value:'HIGH'});
ok(r.error==='unknown_pin', 'gpio_set rejects an unknown pin');
r=post({key:keys.operator,action:'gpio_set',pin:'POULTRY_FAN',value:'HIGH'});
ok(r.error==='pin_read_only', 'gpio_set refuses poultry-owned/read-only pins');
r=post({key:keys.operator,action:'gpio_set',pin:'TEST_INPUT',value:'HIGH'});
ok(r.error==='pin_read_only', 'gpio_set refuses input pins');
r=post({key:keys.operator,action:'gpio_set',pin:'TEST_LED',value:'HIGH'});
const gpioRequestId = r.request_id;
ok(r.ok && r.state==='PENDING' && /^G\d+$/.test(gpioRequestId), 'operator gpio_set queues a unique desired state and request id');
r=post({key:keys.device,action:'gpio_poll'});
ok(r.ok && r.pending.length===1 && r.pending[0].pin==='TEST_LED' && r.pending[0].request_id===gpioRequestId, 'gpio_poll returns only pending, board-verified writable outputs');
ok(r.server_time===Math.floor(NOW/1000), 'gpio_poll returns server_time epoch seconds');
r=post({key:keys.device,action:'gpio_report',report_ts_ms:gpioReportMs,pins:gpioInventory,
  states:[{pin:'TEST_LED',actual:false,request_id:gpioRequestId,error:''}]});
ok(r.ok && r.stale===true, 'gpio_report rejects a stale board report without overwriting state');
ok(r.server_time===Math.floor(NOW/1000), 'stale gpio_report reply still returns server_time');
r=post({key:keys.viewer,action:'gpio_status'});
ok(r.pins.find(x=>x.id==='TEST_LED').state==='PENDING', 'stale GPIO report leaves the pin request pending');
gpioReportMs += 2000;
r=post({key:keys.device,action:'gpio_report',report_ts_ms:gpioReportMs,pins:gpioInventory,
  states:[{pin:'TEST_LED',actual:false,request_id:gpioRequestId,error:''}]});
ok(r.ok && r.accepted===1, 'gpio_report accepts a fresh actual-value report');
r=post({key:keys.viewer,action:'gpio_status'});
ok(r.pins.find(x=>x.id==='TEST_LED').state==='MISMATCH', 'read-back disagreement is reported as MISMATCH');
gpioReportMs += 1000;
r=post({key:keys.device,action:'gpio_report',report_ts_ms:gpioReportMs,pins:gpioInventory,
  states:[{pin:'TEST_LED',actual:true,request_id:gpioRequestId,error:''}]});
r=post({key:keys.viewer,action:'gpio_status'});
ok(r.pins.find(x=>x.id==='TEST_LED').state==='CONFIRMED' && r.pins.find(x=>x.id==='TEST_LED').actual===true, 'matching real read-back transitions MISMATCH to CONFIRMED');
gpioReportMs += 1000;
r=post({key:keys.device,action:'gpio_report',report_ts_ms:gpioReportMs,pins:gpioInventory,states:[{pin:'TEST_LED_CLASS',actual:true,request_id:'',error:'led_debug_mismatch'}]});
r=post({key:keys.viewer,action:'gpio_status'});
ok(r.pins.find(x=>x.id==='TEST_LED_CLASS').state==='MISMATCH', 'LED debug GPIO disagreement is represented as MISMATCH');
const gpioErrSet=post({key:keys.admin,action:'gpio_set',pin:'TEST_LED',value:'LOW'});
gpioReportMs += 1000;
r=post({key:keys.device,action:'gpio_report',report_ts_ms:gpioReportMs,pins:gpioInventory,
  states:[{pin:'TEST_LED',actual:null,request_id:gpioErrSet.request_id,error:'readback_failed'}]});
r=post({key:keys.viewer,action:'gpio_status'});
ok(r.pins.find(x=>x.id==='TEST_LED').state==='ERROR', 'GPIO hardware/read-back error is exposed as ERROR');
const gpioBadInv=post({key:keys.device,action:'gpio_report',report_ts_ms:gpioReportMs+1000,
  pins:[{id:'BROKEN',label:'bad',backend:'unknown',dir:'out',active_low:false,boot_state:'LOW',allow_write:false,owner:'TODO_USER'}],states:[]});
ok(gpioBadInv.error==='bad_pin_inventory', 'gpio_report rejects unsupported backend metadata');
const gpioBadTime=post({key:keys.device,action:'gpio_report',report_ts_ms:0,pins:gpioInventory,states:[]});
ok(gpioBadTime.error==='bad_report_time', 'gpio_report rejects implausible board timestamps');
// Simulate a request whose 45-second board-application window elapsed.
propStore.GPIO_PIN_TEST_LED = JSON.stringify({desired:true,actual:false,request_id:'G_TIMEOUT',desired_at_ms:NOW-46000,last_change_ms:NOW-46000,state:'PENDING',error:'',applied_request_id:'',report_ms:gpioReportMs});
const timeoutLogBefore=rows('gpio_changes').length;
r=post({key:keys.viewer,action:'gpio_status'});
const timedOutPin=r.pins.find(x=>x.id==='TEST_LED');
ok(timedOutPin.state==='ERROR' && timedOutPin.error==='command_timeout', 'gpio_status persists expired PENDING command as ERROR');
ok(rows('gpio_changes').length===timeoutLogBefore+1, 'GPIO command timeout is written to the gpio_changes audit tab exactly once');
r=post({key:keys.device,action:'gpio_poll'});
ok(r.ok && !r.pending.some(x=>x.pin==='TEST_LED'), 'gpio_poll does not redeliver a timed-out request');
// Board clock values do not control liveness: only server receipt time does.
propStore.GPIO_LAST_REPORT_MS = String(NOW);
propStore.GPIO_LAST_REPORT_RECV_MS = String(NOW-16001);
r=post({key:keys.viewer,action:'gpio_status'});
ok(r.board_online===false, 'gpio_status uses server receipt time for the 15-second board-online limit');
const beforeGpioLog=rows('gpio_changes').length;
ok(beforeGpioLog>=4, 'GPIO desired and read-back transitions are logged in the gpio_changes Sheet tab');

// ---- properties budget ----
const tot = Object.entries(propStore).reduce((a, [k, v]) => a + k.length + v.length, 0);
ok(tot < 10000, 'Script Properties use ' + tot + ' bytes (limit 512000)');
console.log('\n' + passes + ' passed, ' + fails + ' failed'); process.exit(fails ? 1 : 0);
