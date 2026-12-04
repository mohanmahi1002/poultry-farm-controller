/**
 * code.gs -- Poultry house cloud layer (Google Apps Script web app, container-bound to the Sheet)
 *
 * Google is only the WINDOW: it stores data, relays requests and sends e-mail.
 * It never controls anything. Commands/settings are *requests* that the board agent
 * forwards to the local daemon, which accepts or refuses them on its own authority.
 *
 * Everything goes through POST (JSON body, key inside the body):
 *   - nothing secret in a URL, no URL-length problem (UrlFetch limit ~2 KB), no key in access logs.
 *   - Apps Script cannot read HTTP headers, so the key cannot go in a header.
 *
 * ROLES (four separate keys; only SHA-256 hashes are stored in Script Properties)
 *   viewer   : status, recent
 *   operator : viewer + command
 *   admin    : operator + setting (+ editor-run maintenance functions)
 *   device   : the board agent only: sync, telemetry, events, pull, applied
 *              (a stolen device key cannot queue commands; a viewer key cannot do anything)
 *
 * ACTIONS  {"key":"...","action":"...", ...}
 *   sync       device  one round trip: events + sensor samples + current state snapshot + health + applied-reports in,
 *                      acked_id + pending commands/settings out (what the agent uses: ~3 s per request)
 *   telemetry  device  {epoch, samples:[{id?,ts,...}]}              (1 sample/min; independent sample ID cursor)
 *   events     device  {epoch, events:[{id,ts,kind,...}]}           kind: alarm|power|feed|config|telemetry
 *   pull       device  -> {commands:[...], settings:[...]}
 *   applied    device  {applied:[{id,ok,applied_at,msg}]} -> {applied_ack:[ids]}
 *   command    operator/admin {cmd, args?, who?}  -> queues a command request
 *   setting    admin   {name, value, who?}        -> queues a settings request
 *   status     viewer+ -> online flag, last report, last sample + latest device_state snapshot + latest device_state snapshot
 *   recent     viewer+ {tab, n<=50}
 *
 * STORE-AND-FORWARD
 *   The agent uploads with the ORIGINAL timestamps and a monotonically increasing event id.
 *   The server de-duplicates by (epoch, id), so retries after a lost reply are harmless.
 *   Events older than LATE_AFTER_S are filed normally but e-mailed only as one "reported late" block.
 *
 * LIMITS RESPECTED
 *   - Script Properties: ~500 KB total / 9 KB per value. Only keys, counters and a capped mail queue
 *     live there (< 10 KB total). Data lives in Sheets.
 *   - Mail: consumer quota is 100 recipients/day. Rolling 24 h recipient budget (urgent 90, normal 60),
 *     grouping into digests, minimum gaps between mails, and MailApp.getRemainingDailyQuota() as a hard guard.
 *   - Triggers: 1 run/min (~0.2-0.5 s each) + 1 daily. Fits the consumer 90 min/day trigger budget.
 *   - Sheets: 10 M cells/workbook. Live tabs hold the current month only; older rows move to
 *     <tab>_YYYY-MM tabs. A warning mail is sent at 8 M cells (start a new workbook for the next year).
 *
 * SETUP: see cloud/README.md. In short: paste this file, run setup() once (prints the 4 keys to the
 * execution log ONCE -- copy them, then clear the log), run setRecipients('a@x.com,b@y.com'),
 * deploy as Web app (Execute as: Me, Access: Anyone), put the /exec URL + device key in
 * /etc/poultry/agent.conf on the board.
 */

var VERSION = '9.1.0';
var SETTINGS_MAX_BYTES = 40000;
var STATUS_CACHE_SECONDS = 10;
var CLOUD_TZ = 'Asia/Kolkata';

// ============================================================================
// CONFIG  (everything tunable is here)
// ============================================================================
var CONFIG = {
  OFFLINE_AFTER_MIN: 5,        // no report for this long => "board offline" (Script Property OFFLINE_AFTER_MIN overrides)
  OFFLINE_REMINDER_H: 6,       // one reminder while still offline (0 = none)
  COMMAND_TTL_S: 300,          // a command not delivered AND applied within this is dropped (never fires late)
  SETTING_TTL_S: 86400,        // settings requests are validated by the daemon, so they may wait longer
  MAX_PENDING: 20,             // max queued (undelivered/unapplied) requests per queue
  MAX_BODY: 400000,            // bytes
  MAX_EVENTS_PER_REQ: 300,
  MAX_DYN_COLS: 80,            // dynamic columns per event tab; extra keys go into one JSON "extra" cell
  MAX_TEXT: 200,               // cell text cap
  LATE_AFTER_S: 600,           // event older than this on arrival = "reported late"
  TS_MIN_S: 1577836800,        // 2020-01-01: earlier timestamps mean "board clock not set"
  HEALTH_EVERY_MIN: 15,        // board_health row at least this often (and at once when something changes)
  CELL_WARN: 8000000,
  MAIL: {
    SUBJECT: '[Poultry]',
    URGENT_GAP_MIN: 2,         // min gap between mails that contain a critical item
    NORMAL_GAP_MIN: 30,
    NORMAL_HOLD_MIN: 15,       // non-urgent items wait up to this long so they can be grouped
    URGENT_LIMIT: 90,          // recipients per rolling 24 h (Google: 100)
    NORMAL_LIMIT: 60,          // non-urgent mail stops here, leaving 30 for urgent/offline mail
    MAX_QUEUE: 30,
    WINDOW_H: 24
  }
};

// Tabs. "lead" columns are fixed, further columns are created on demand from the event's own keys
// (so the sheet follows whatever fields the daemon emits). "fixed" tabs have exactly these columns.
var TABS = {
  telemetry:      { lead: ['ts', 'received', 'id'], timeCol: 1, dates: [1, 2] },
  alarms:         { lead: ['ts', 'received', 'id'], timeCol: 1, dates: [1, 2] },
  power_events:   { lead: ['ts', 'received', 'id'], timeCol: 1, dates: [1, 2] },
  feed_events:    { lead: ['ts', 'received', 'id'], timeCol: 1, dates: [1, 2] },
  board_health:   { lead: ['received', 'board_ts', 'skew_s'], timeCol: 1, dates: [1, 2] },
  device_state:   { fixed: ['device_id', 'received', 'board_ts', 'state_json', 'ts_ist'], timeCol: 2, dates: [2, 3] },
  board_details:  { fixed: ['device_id','received','received_ist','details_json'], timeCol: 2, dates: [2] },
  gpio_pins:      { fixed: ['id','label','backend','number','address','bit','chip','dir','active_low','boot_state','allow_write','owner','seen_at','led'], timeCol: 13, dates: [13] },
  gpio_changes:   { fixed: ['request_id','changed_at','pin','desired','actual','state','by_role','report_at','error'], timeCol: 2, statusCol: 6, dates: [2,8] },
  settings_current: { fixed: ['version','applied_version','updated_at','updated_at_ist','updated_by','settings_json','pending_id'], timeCol: 3, dates: [3] },
  settings_requests: { fixed: ['id','queued_at','queued_at_ist','queued_by','source','version','base_version','settings_json','status','delivered_at','applied_at_board','applied_recv','result','expires_at'], timeCol: 2, statusCol: 9, dates: [2,10,11,12,14] },
  schedule_45d: { fixed: ['day','updated_at','updated_at_ist','data_json'], timeCol: 2, dates: [2] },
  commands:       { fixed: ['id', 'queued_at', 'queued_by', 'who', 'cmd', 'args', 'status', 'delivered_at',
                            'applied_at_board', 'applied_recv', 'result', 'expires_at', 'source', 'queued_at_ist'],
                    timeCol: 2, statusCol: 7, dates: [2, 8, 9, 10, 12] },
  config_changes: { fixed: ['id', 'requested_at', 'requested_by', 'who', 'key', 'value', 'status', 'delivered_at',
                            'applied_at_board', 'applied_recv', 'result', 'expires_at', 'source', 'requested_at_ist'],
                    timeCol: 2, statusCol: 7, dates: [2, 8, 9, 10, 12] }
};
var TAB_ORDER = ['telemetry', 'commands', 'alarms', 'power_events', 'feed_events', 'config_changes', 'board_health', 'settings_requests', 'gpio_changes']; // singleton device_state and board_details are never archived
var KIND_TAB = { telemetry: 'telemetry', alarm: 'alarms', power: 'power_events', feed: 'feed_events', config: 'config_changes' };
var TERMINAL = { applied: 1, rejected: 1, expired: 1, failed: 1, unknown: 1 };

// Role / action matrix
var ACL = {
  status:    ['viewer', 'operator', 'admin'],
  settings_get: ['viewer','operator','admin'],
  settings_put: ['admin'],
  schedule_get: ['viewer','operator','admin'],
  schedule_put: ['admin'],
  schedule_action: ['admin'],
  command_status: ['viewer','operator','admin'],
  alarms: ['viewer','operator','admin'],
  logs: ['viewer','operator','admin'],
  board: ['viewer','operator','admin'],
  gpio_status: ['viewer','operator','admin'],
  gpio_set: ['operator','admin'],
  gpio_poll: ['device'],
  gpio_report: ['device'],
  recent:    ['viewer', 'operator', 'admin'],
  command:   ['operator', 'admin'],
  setting:   ['admin'],
  sync:      ['device'],
  telemetry: ['device'],
  events:    ['device'],
  pull:      ['device'],
  applied:   ['device']
};
var READONLY_ACTIONS = { status: 1, recent: 1, gpio_status: 1 };

// Command allow-list. Names MUST match what the daemon's /api/command understands.
// 'role' = minimum role. args: name -> {t:'str'|'num', max|min|max}. The daemon still decides.
var COMMANDS = {
  set_fan_mode: { role: 'operator', args: { channel: {t:'channel'}, value: {t:'enum', values:['AUTO','MANUAL_ON','MANUAL_OFF']}, duration_s:{t:'num',min:1,max:14400}, hold:{t:'bool'} } },
  set_light_mode: { role: 'operator', args: { value:{t:'enum',values:['AUTO','ON','OFF']} } },
  set_fogger_mode: { role: 'operator', args: { value:{t:'enum',values:['AUTO','ON','OFF']} } },
  set_rooftop_mode: { role: 'operator', args: { value:{t:'enum',values:['AUTO','ON','OFF']} } },
  set_heater_mode: { role: 'operator', args: { value:{t:'enum',values:['AUTO','ON','OFF']} } },
  set_feeder: { role:'operator', args:{ channel:{t:'feeder'}, value:{t:'enum',values:['ON','OFF']} } },
  set_gp: { role:'operator', args:{ channel:{t:'gp'}, value:{t:'enum',values:['OFF','ON','MANUAL_ON','MANUAL_OFF','TIMER','SCHEDULE']} } },
  ack_alarm: { role:'operator', args:{ value:{t:'alarm'} } },
  mute_alarm: { role:'operator', args:{ value:{t:'num',min:0,max:1440} } },
  sync_clock: { role:'admin', args:{ value:{t:'num',min:1735689600,max:4102444799} } }
};
var ROLE_RANK = { viewer: 1, operator: 2, admin: 3 };

// ============================================================================
// Small helpers
// ============================================================================
function props_() { return PropertiesService.getScriptProperties(); }
function ss_() { return SpreadsheetApp.getActive(); }
function tz_() { return CLOUD_TZ; }
function fmt_(ms, f) { return Utilities.formatDate(new Date(ms), tz_(), f || 'yyyy-MM-dd HH:mm:ss'); }
function monthKey_(ms) { return Utilities.formatDate(new Date(ms), tz_(), 'yyyy-MM'); }

function getJson_(k, def) {
  var s = props_().getProperty(k);
  if (!s) return def;
  try { return JSON.parse(s); } catch (e) { return def; }
}
function setJson_(k, v) {
  var s = JSON.stringify(v);
  if (s.length > 8500) throw new Error('property too large: ' + k);   // 9 KB hard limit per value
  props_().setProperty(k, s);
}
function loadState_() {
  var st = getJson_('STATE', null) || {};
  var d = { epoch: '', last_id: -1, last_sample_id: -1, last_report_ms: 0, offline_since: 0, offline_reminded: 0,
            cmd_seq: 0, set_seq: 0, last_health_ms: 0, last_health_sig: '', last_scan_ms: 0,
            cells_warned: 0, last_sample: null, daemon_down: 0, daemon_down_mailed: 0 };
  for (var k in d) if (!(k in st)) st[k] = d[k];
  return st;
}
function saveState_(st) { setJson_('STATE', st); }
function offlineAfterMs_() {
  var v = Number(props_().getProperty('OFFLINE_AFTER_MIN'));
  return (isFinite(v) && v >= 2 ? v : CONFIG.OFFLINE_AFTER_MIN) * 60000;
}
function out_(obj) {
  return ContentService.createTextOutput(JSON.stringify(obj)).setMimeType(ContentService.MimeType.JSON);
}

// Anything that ends up in a cell: cap length, strip control chars, and stop spreadsheet formula injection.
function txt_(v, max) {
  var s = String(v === undefined || v === null ? '' : v).replace(/[\u0000-\u001f\u007f]/g, ' ');
  s = s.slice(0, max || CONFIG.MAX_TEXT);
  if (/^[=+\-@]/.test(s)) s = "'" + s;
  return s;
}
function isNum_(x) { return typeof x === 'number' && isFinite(x); }

function hashKey_(k) {
  var d = Utilities.computeDigest(Utilities.DigestAlgorithm.SHA_256, k, Utilities.Charset.UTF_8);
  return d.map(function (b) { return ('0' + (b & 0xff).toString(16)).slice(-2); }).join('');
}
function safeEq_(a, b) {
  if (a.length !== b.length) return false;
  var r = 0;
  for (var i = 0; i < a.length; i++) r |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return r === 0;
}
function authenticate_(key) {
  if (typeof key !== 'string' || key.length < 20 || key.length > 200) return null;
  var h = hashKey_(key), p = props_(), found = null;
  ['viewer', 'operator', 'admin', 'device'].forEach(function (r) {   // no early exit: constant work
    var s = p.getProperty('KEYHASH_' + r.toUpperCase());
    if (s && safeEq_(s, h)) found = r;
  });
  return found;
}

// ============================================================================
// Web app entry points
// ============================================================================
function doGet(e) {                    // bare URL stays healthcheck; ?ui=1 serves staged SCADA Dashboard.html
  if (e && e.parameter && String(e.parameter.ui) === '1' && typeof HtmlService !== 'undefined') {
    return HtmlService.createTemplateFromFile('Dashboard')
      .evaluate()
      .setTitle('Poultry Cloud HMI — Farm Controller')
      .setXFrameOptionsMode(HtmlService.XFrameOptionsMode.ALLOWALL);
  }
  return ContentService.createTextOutput('poultry cloud ' + VERSION + ' ok').setMimeType(ContentService.MimeType.TEXT);
}

function doPost(e) {
  var action = '';
  try {
    var raw = (e && e.postData && e.postData.contents) || '';
    if (raw.length > CONFIG.MAX_BODY) return out_({ ok: false, error: 'too_large' });
    var req;
    try { req = JSON.parse(raw); } catch (parseErr) { return out_({ ok: false, error: 'bad_request' }); }
    if (!req || typeof req !== 'object' || Array.isArray(req)) return out_({ ok: false, error: 'bad_request' });
    action = String(req.action || '');
    var role = authenticate_(req.key);
    delete req.key;
    if (!role) { Utilities.sleep(700); return out_(gpioClockReply_({ ok: false, error: 'auth' }, action)); }   // slows brute force
    if (!Object.prototype.hasOwnProperty.call(ACL, action)) return out_(gpioClockReply_({ ok: false, error: 'unknown_action' }, action));
    if (ACL[action].indexOf(role) < 0) return out_(gpioClockReply_({ ok: false, error: 'forbidden' }, action));
    if (READONLY_ACTIONS[action]) return out_(withRole_(gpioClockReply_(HANDLERS[action](req, role), action), role));
    var lock = LockService.getScriptLock();
    lock.waitLock(20000);
    var res;
    try { res = HANDLERS[action](req, role); } finally { lock.releaseLock(); }
    return out_(withRole_(gpioClockReply_(res, action), role));
  } catch (err) {
    console.error(String(err && err.stack || err));
    return out_(gpioClockReply_({ ok: false, error: 'server_error' }, action));
  }
}

var HANDLERS = {
  sync: hSync_, telemetry: hTelemetry_, events: hEvents_, pull: hPull_, applied: hApplied_,
  command: hCommand_, setting: hSetting_, status: hStatus_, recent: hRecent_,
  settings_get: hSettingsGet_, settings_put: hSettingsPut_, command_status: hCommandStatus_,
  schedule_get: hScheduleGet_, schedule_put: hSchedulePut_, schedule_action: hScheduleAction_,
  alarms: hAlarms_, logs: hLogs_, board: hBoard_,
  gpio_set: hGpioSet_, gpio_status: hGpioStatus_, gpio_poll: hGpioPoll_, gpio_report: hGpioReport_
};
function gpioClockReply_(r, action) {
  r = r && typeof r === 'object' ? r : {ok:false,error:'server_error'};
  if (['gpio_set','gpio_status','gpio_poll','gpio_report'].indexOf(action) >= 0) r.server_time = Math.floor(Date.now() / 1000);
  return r;
}
function withRole_(r, role) {
  r = r && typeof r === 'object' ? r : {ok:false,error:'server_error'};
  if (r.err && !r.error) { r.error = r.err; delete r.err; }
  if (r.ok === true) r.role = role;
  return r;
}

// ============================================================================
// Sheets plumbing
// ============================================================================
var SHEET_CACHE_ = {};
function getSheet_(name, def) {
  if (SHEET_CACHE_[name]) return SHEET_CACHE_[name];
  var ss = ss_(), sh = ss.getSheetByName(name);
  if (!sh) {
    sh = ss.insertSheet(name);
    var header = def.fixed || def.lead;
    sh.getRange(1, 1, 1, header.length).setValues([header]);
    sh.setFrozenRows(1);
    (def.dates || []).forEach(function (c) { sh.getRange(2, c, sh.getMaxRows() - 1, 1).setNumberFormat('dd-mm-yyyy hh:mm:ss AM/PM'); });
  } else if (def.fixed) {
    // Safe additive schema migration: append missing columns, never reorder or delete old data.
    var existing = headerOf_(sh), missing = def.fixed.filter(function (h) { return existing.indexOf(h) < 0; });
    if (missing.length) {
      var at = sh.getLastColumn() + 1;
      if (at + missing.length - 1 > sh.getMaxColumns()) sh.insertColumnsAfter(sh.getMaxColumns(), at + missing.length - 1 - sh.getMaxColumns());
      sh.getRange(1, at, 1, missing.length).setValues([missing]);
    }
  }
  SHEET_CACHE_[name] = sh;
  return sh;
}
function liveSheet_(base) { return getSheet_(base, TABS[base]); }
function tabNameFor_(base, tsMs) {     // late rows go to their own month's archive tab
  var m = monthKey_(tsMs);
  return m >= monthKey_(Date.now()) ? base : base + '_' + m;
}

function headerOf_(sh) {
  var lc = sh.getLastColumn();
  return lc < 1 ? [] : sh.getRange(1, 1, 1, lc).getValues()[0].map(String);
}
// Make sure the dynamic columns exist; returns the header. Keys beyond the cap go to 'extra'.
function ensureColumns_(sh, def, keys) {
  var header = headerOf_(sh);
  if (def.fixed) return header;
  var add = [];
  keys.forEach(function (k) {
    if (header.indexOf(k) < 0 && add.indexOf(k) < 0) add.push(k);
  });
  if (!add.length) return header;
  var room = (sh.getName() === 'telemetry' || /^telemetry_/.test(sh.getName()) ? 80 : CONFIG.MAX_DYN_COLS) + def.lead.length - header.length;
  var take = add.slice(0, Math.max(0, room));
  var overflow = add.length > take.length;
  if (overflow && header.indexOf('extra') < 0 && take.length === room && room > 0) take[take.length - 1] = 'extra';
  else if (overflow && header.indexOf('extra') < 0 && room <= 0) take = ['extra'];
  if (take.length) {
    var start = header.length + 1;
    if (start + take.length - 1 > sh.getMaxColumns()) sh.insertColumnsAfter(sh.getMaxColumns(), start + take.length - 1 - sh.getMaxColumns());
    sh.getRange(1, start, 1, take.length).setValues([take]);
    header = header.concat(take);
  }
  return header;
}
function writeRows_(sh, rows, ncols) {
  if (!rows.length) return;
  var start = sh.getLastRow() + 1, end = start + rows.length - 1;
  if (end > sh.getMaxRows()) sh.insertRowsAfter(sh.getMaxRows(), end - sh.getMaxRows() + 500);
  sh.getRange(start, 1, rows.length, ncols).setValues(rows);
}
function appendObjs_(sh, def, objs) {
  if (!objs.length) return;
  var keys = [];
  objs.forEach(function (o) { Object.keys(o).forEach(function (k) { keys.push(k); }); });
  var header = ensureColumns_(sh, def, keys);
  var hasExtra = header.indexOf('extra') >= 0;
  var rows = objs.map(function (o) {
    var extra = null;
    var row = header.map(function (h) { return Object.prototype.hasOwnProperty.call(o, h) ? o[h] : ''; });
    if (hasExtra) {
      Object.keys(o).forEach(function (k) { if (header.indexOf(k) < 0) { extra = extra || {}; extra[k] = o[k]; } });
      if (extra) row[header.indexOf('extra')] = txt_(JSON.stringify(extra), 400);
    }
    return row;
  });
  writeRows_(sh, rows, header.length);
}

// event -> flat object of scalars
function flatten_(o, prefix, out, depth) {
  Object.keys(o).forEach(function (k) {
    var v = o[k], key = prefix ? prefix + '_' + k : k;
    if (!/^[A-Za-z0-9_]{1,40}$/.test(k)) return;
    if (v === null || v === undefined) return;
    if (typeof v === 'number') { if (isFinite(v)) out[key] = v; }
    else if (typeof v === 'boolean') out[key] = v;
    else if (typeof v === 'string') out[key] = txt_(v);
    else if (Array.isArray(v)) out[key] = txt_(JSON.stringify(v));
    else if (typeof v === 'object' && depth < 1) flatten_(v, key, out, depth + 1);
    else if (typeof v === 'object') out[key] = txt_(JSON.stringify(v));
  });
  return out;
}

// ============================================================================
// Ingest (telemetry + events), de-duplicated by (epoch,id)
// ============================================================================
function tsMsOf_(ev, nowMs) {
  var t = Number(ev.ts);
  if (isFinite(t) && t >= CONFIG.TS_MIN_S && t * 1000 <= nowMs + 86400000) return { ms: t * 1000, est: false };
  return { ms: nowMs, est: true };       // board had no valid clock: stamp with arrival time, mark it
}

function ingest_(req, st, forceKind) {
  var list = forceKind === 'telemetry' ? req.samples : req.events;
  if (!Array.isArray(list)) list = [];
  list = list.slice(0, CONFIG.MAX_EVENTS_PER_REQ).filter(function (x) { return x && typeof x === 'object' && !Array.isArray(x); });
  var now = Date.now();
  var epoch = txt_(req.epoch === undefined ? '' : req.epoch, 40);
  if (st.epoch !== epoch) { st.epoch = epoch; st.last_id = -1; st.last_sample_id = -1; }    // daemon restarted its numbering: accept all
  var idField = forceKind === 'telemetry' ? 'last_sample_id' : 'last_id';
  list.sort(function (a, b) { return (isNum_(a.id) ? a.id : 0) - (isNum_(b.id) ? b.id : 0); });

  var ackedId = -1, accepted = 0, dup = 0, groups = {}, mail = [];
  list.forEach(function (ev) {
    var hasId = isNum_(ev.id);
    if (hasId) ackedId = Math.max(ackedId, ev.id);
    if (hasId && ev.id <= st[idField]) { dup++; return; }
    if (hasId) st[idField] = ev.id;
    accepted++;
    var kind = forceKind || String(ev.kind || '');
    var base = KIND_TAB[kind];
    var t = tsMsOf_(ev, now);
    var obj = { ts: new Date(t.ms), ts_ist: fmt_(t.ms, 'dd-MM-yyyy hh:mm:ss a'), received: new Date(now), id: hasId ? ev.id : '' };
    var rest = {};
    Object.keys(ev).forEach(function (k) { if (k !== 'id' && k !== 'ts' && k !== 'kind') rest[k] = ev[k]; });
    var flat = flatten_(rest, '', {}, 0);
    if (kind === 'telemetry') expandFanTelemetry_(ev, flat);
    if (t.est) flat.ts_est = true;
    var tab;
    if (base === 'config_changes') {          // board-originated config change (local HMI etc.)
      obj = configRowFromBoard_(ev, flat, t.ms, now, st);
      tab = tabNameFor_('config_changes', t.ms);
    } else if (base) {
      for (var k in flat) obj[k] = flat[k];
      tab = tabNameFor_(base, t.ms);
      base = base;
    } else {                                   // unknown kind: keep it, never drop silently
      base = 'board_health';
      obj = { received: new Date(now), board_ts: new Date(t.ms), skew_s: '', kind: 'event:' + txt_(kind, 20) };
      for (var k2 in flat) obj[k2] = flat[k2];
      tab = 'board_health';
    }
    (groups[tab] = groups[tab] || { base: base, rows: [] }).rows.push(obj);
    if (kind === 'telemetry' && (!st.last_sample || t.ms >= st.last_sample.ms)) {
      var s = JSON.stringify({ ms: t.ms, v: flat });
      if (s.length < 1800) st.last_sample = { ms: t.ms, v: flat };
    }
    var lvl = classify_(kind, ev);
    if (lvl) mail.push({ ms: t.ms, lvl: (now - t.ms) / 1000 > CONFIG.LATE_AFTER_S ? 'L' : lvl, txt: describe_(kind, ev) });
  });
  Object.keys(groups).forEach(function (tab) {
    var g = groups[tab], def = TABS[g.base];
    appendObjs_(getSheet_(tab, def), def, g.rows);
  });
  if (mail.length) queueMail_(mail);
  return { accepted: accepted, dup: dup, acked_id: ackedId >= 0 ? ackedId : st[idField] };
}

function configRowFromBoard_(ev, flat, tsMs, now, st) {
  st.set_seq = st.set_seq || 0;
  return {
    id: 'B' + (isNum_(ev.id) ? ev.id : ''), requested_at: new Date(tsMs), requested_by: 'board', who: '',
    key: txt_(ev.key || flat.key || ev.name || '', 60), value: txt_(ev.value === undefined ? (flat.value === undefined ? '' : flat.value) : ev.value, 60),
    status: 'applied', delivered_at: '', applied_at_board: new Date(tsMs), applied_recv: new Date(now),
    result: txt_(ev.msg || ev.result || (ev.old !== undefined ? 'old=' + ev.old : ''), 100), expires_at: '', source: txt_(ev.source || 'board',24), requested_at_ist:fmt_(now,'dd-MM-yyyy hh:mm:ss a')
  };
}

// ============================================================================
// Health + online tracking
// ============================================================================
function touch_(st, now) { st.last_report_ms = now; }

function recordHealth_(req, st, now) {
  var h = (req.health && typeof req.health === 'object') ? req.health : {};
  var bts = Number(req.board_ts);
  var haveTs = isFinite(bts) && bts >= CONFIG.TS_MIN_S;
  var sig = [h.daemon_ok, (h.backlog || 0) > 0 ? 1 : 0, (h.fail_streak || 0) > 0 ? 1 : 0, h.lost || 0, h.start_ts || 0].join(',');
  var due = now - st.last_health_ms >= CONFIG.HEALTH_EVERY_MIN * 60000;
  if (!due && sig === st.last_health_sig) return;
  var obj = { received: new Date(now), board_ts: haveTs ? new Date(bts * 1000) : '', skew_s: haveTs ? Math.round(now / 1000 - bts) : '' };
  var flat = flatten_(h, '', {}, 0);
  for (var k in flat) obj[k] = flat[k];
  appendObjs_(liveSheet_('board_health'), TABS.board_health, [obj]);
  st.last_health_ms = now;
  st.last_health_sig = sig.slice(0, 60);
}

// ============================================================================
// Command / setting queues
// ============================================================================
function cleanWho_(w) { return w ? txt_(String(w).replace(/[^A-Za-z0-9 _.\-]/g, ''), 24).replace(/^'/, '') : ''; }

function countPending_(sh) {
  var last = sh.getLastRow(); if (last < 2) return 0;
  var n = Math.min(last - 1, 200), c = 0;
  var st = sh.getRange(last - n + 1, 7, n, 1).getValues();
  st.forEach(function (r) { if (r[0] === 'queued' || r[0] === 'delivered') c++; });
  return c;
}

function hCommand_(req, role) {
  var name = String(req.cmd || ''), spec = COMMANDS[name];
  if (['gen_start', 'gen_stop', 'reset_power'].indexOf(name) >= 0) return { ok: false, err: 'power_control_removed' };
  if (!spec || !Object.prototype.hasOwnProperty.call(COMMANDS, name)) return { ok: false, err: 'unknown_command' };
  if (ROLE_RANK[role] < ROLE_RANK[spec.role]) return { ok: false, err: 'forbidden' };
  var given = (req.args && typeof req.args === 'object' && !Array.isArray(req.args)) ? req.args : {};
  // Flat canonical args are accepted for backwards-compatible callers; nested args are canonical in the cloud API.
  if (req.channel !== undefined || req.value !== undefined || req.duration_s !== undefined || req.hold !== undefined) {
    given = Object.assign({}, given);
    ['channel','value','duration_s','hold'].forEach(function(k){ if(req[k] !== undefined) given[k] = req[k]; });
  }
  var args = {}, bad = null;
  Object.keys(given).forEach(function (k) {
    var a = spec.args[k], v = given[k];
    if (!a) { bad = bad || 'arg_' + k; return; }
    if (a.t === 'num') { if (!isNum_(v) || v < a.min || v > a.max) bad = bad || 'arg_' + k; else args[k] = v; }
    else if (a.t === 'bool') { if (typeof v !== 'boolean') bad = bad || 'arg_' + k; else args[k] = v; }
    else if (a.t === 'enum') { if (typeof v !== 'string' || a.values.indexOf(v) < 0) bad = bad || 'arg_' + k; else args[k] = v; }
    else if (a.t === 'channel') { if (typeof v !== 'string' || !/^fan(?:[1-9]|1[0-6])$/.test(v)) bad = bad || 'arg_' + k; else args[k] = v; }
    else if (a.t === 'feeder') { if (typeof v !== 'string' || !/^(main_feeder|feed_line[1-5])$/.test(v)) bad = bad || 'arg_' + k; else args[k] = v; }
    else if (a.t === 'gp') { if (typeof v !== 'string' || !/^gp[1-5]$/.test(v)) bad = bad || 'arg_' + k; else args[k] = v; }
    else if (a.t === 'alarm') { if (typeof v !== 'string' || !/^[A-Za-z0-9_.:-]{1,48}$/.test(v)) bad = bad || 'arg_' + k; else args[k] = v; }
  });
  if (bad) return { ok: false, err: 'bad_' + bad };
  var required = (name==='set_fan_mode'||name==='set_feeder'||name==='set_gp')?['channel','value'] : (name==='set_light_mode'||name==='set_fogger_mode'||name==='set_rooftop_mode'||name==='ack_alarm'||name==='mute_alarm'||name==='sync_clock'?['value']:[]);
  for (var ri=0;ri<required.length;ri++) if(given[required[ri]]===undefined) return {ok:false,err:'missing_arg_'+required[ri]};
  var sh = liveSheet_('commands');
  if (countPending_(sh) >= CONFIG.MAX_PENDING) return { ok: false, err: 'queue_full' };
  var st = loadState_(), now = Date.now();
  var id = 'C' + (++st.cmd_seq), exp = now + CONFIG.COMMAND_TTL_S * 1000;
  appendObjs_(sh, TABS.commands, [{ id: id, queued_at: new Date(now), queued_by: role, who: cleanWho_(req.who), cmd: name,
    args: JSON.stringify(args), status: 'queued', delivered_at: '', applied_at_board: '', applied_recv: '', result: '', expires_at: new Date(exp), source:'ONLINE_WEB', queued_at_ist:fmt_(now,'dd-MM-yyyy hh:mm:ss a') }]);
  saveState_(st);
  return { ok: true, id: id, status: 'queued', expires_in_s: CONFIG.COMMAND_TTL_S };
}

function hSetting_(req, role) {
  var key = String(req.name || '');
  var value = req.value;
  if (!/^[a-z0-9_.]{1,48}$/.test(key)) return { ok: false, err: 'bad_key' };
  var okVal = isNum_(value) || typeof value === 'boolean' ||
              (typeof value === 'string' && /^[A-Za-z0-9_.:][A-Za-z0-9_.: \-]{0,39}$|^$/.test(value));
  if (!okVal) return { ok: false, err: 'bad_value' };
  var sh = liveSheet_('config_changes');
  if (countPending_(sh) >= CONFIG.MAX_PENDING) return { ok: false, err: 'queue_full' };
  var st = loadState_(), now = Date.now();
  var id = 'S' + (++st.set_seq), exp = now + CONFIG.SETTING_TTL_S * 1000;
  appendObjs_(sh, TABS.config_changes, [{ id: id, requested_at: new Date(now), requested_by: role, who: cleanWho_(req.who), key: key, value: value,
    status: 'queued', delivered_at: '', applied_at_board: '', applied_recv: '', result: '', expires_at: new Date(exp), source: 'cloud' }]);
  saveState_(st);
  return { ok: true, id: id, status: 'queued', expires_in_s: CONFIG.SETTING_TTL_S };
}
// NOTE: for 'setting' the JSON field names are  name  (the setting) and  value.  ("key" is the auth key.)

function colIdx_(def, name) { return def.fixed.indexOf(name); }

// Returns the pending requests and marks them delivered. Expired ones are closed here, never delivered.
function pullPending_(now) {
  var out = { commands: [], settings: [] };
  [['commands', 'commands'], ['config_changes', 'settings']].forEach(function (p) {
    var def = TABS[p[0]], sh = liveSheet_(p[0]), last = sh.getLastRow();
    if (last < 2) return;
    var n = Math.min(last - 1, 150), first = last - n + 1, nc = def.fixed.length;
    var rows = sh.getRange(first, 1, n, nc).getValues();
    var iSt = colIdx_(def, 'status'), iExp = colIdx_(def, 'expires_at'), iDel = colIdx_(def, 'delivered_at');
    for (var i = 0; i < n; i++) {
      var r = rows[i], s = r[iSt];
      if (p[0] === 'config_changes' && String(r[0]).charAt(0) === 'V') continue; // V* full-doc settings are queued and delivered only via settings_requests
      if (s !== 'queued' && s !== 'delivered') continue;
      var exp = r[iExp] instanceof Date ? r[iExp].getTime() : 0;
      if (exp && now > exp) {
        sh.getRange(first + i, iSt + 1).setValue('expired');
        continue;
      }
      if (s === 'queued') {
        sh.getRange(first + i, iSt + 1).setValue('delivered');
        sh.getRange(first + i, iDel + 1).setValue(new Date(now));
      }
      if (p[1] === 'commands') {
        var a = {}; try { a = JSON.parse(r[colIdx_(def, 'args')] || '{}'); } catch (e) { a = {}; }
        out.commands.push({ id: String(r[0]), cmd: String(r[colIdx_(def, 'cmd')]), args: a, by: String(r[2]), ttl_s: Math.max(1, Math.round((exp - now) / 1000)) });
      } else {
        out.settings.push({ id: String(r[0]), name: String(r[colIdx_(def, 'key')]), value: r[colIdx_(def, 'value')], by: String(r[2]), ttl_s: Math.max(1, Math.round((exp - now) / 1000)) });
      }
    }
  });
  // Versioned full-document settings queue. This is the only queue used by settings_put.
  var vsh=liveSheet_('settings_requests'), vlast=vsh.getLastRow();
  if(vlast>=2){ var vn=Math.min(vlast-1,150), vf=vlast-vn+1, vr=vsh.getRange(vf,1,vn,TABS.settings_requests.fixed.length).getValues();
    for(var vi=0;vi<vn;vi++){var q=vr[vi], qs=String(q[8]||'');if(qs!=='queued'&&qs!=='delivered')continue;
      var qe=q[13] instanceof Date?q[13].getTime():0;if(qe&&now>qe){vsh.getRange(vf+vi,9).setValue('expired');continue;}
      if(qs==='queued'){vsh.getRange(vf+vi,9).setValue('delivered');vsh.getRange(vf+vi,10).setValue(new Date(now));}
      var doc={};try{doc=JSON.parse(String(q[7]||'{}'));}catch(e){doc={};}
      out.settings.push({id:String(q[0]),version:Number(q[5]),base_version:Number(q[6]),settings:doc,by:String(q[3]),ttl_s:Math.max(1,Math.round((qe-now)/1000))});
    }
  }
  return out;
}

// Board reports "applied at" for each request it forwarded to the daemon.
function applyReports_(list, now) {
  var acks = [];
  if (!Array.isArray(list)) return acks;
  var cache = {};
  list.slice(0, 50).forEach(function (r) {
    if (!r || typeof r.id !== 'string' || !/^[CSV][0-9]{1,9}$/.test(r.id)) return;
    var tab = r.id.charAt(0) === 'C' ? 'commands' : (r.id.charAt(0)==='V'?'settings_requests':'config_changes'), def = TABS[tab], sh = liveSheet_(tab);
    if (!cache[tab]) {
      var last = sh.getLastRow(), n = Math.max(0, Math.min(last - 1, 300));
      cache[tab] = { first: last - n + 1, ids: n ? sh.getRange(last - n + 1, 1, n, 1).getValues() : [] };
    }
    var c = cache[tab], row = -1;
    for (var i = c.ids.length - 1; i >= 0; i--) if (String(c.ids[i][0]) === r.id) { row = c.first + i; break; }
    acks.push(r.id);                                  // unknown/archived ids are acked too, so the agent stops resending
    if (row < 0) return;
    var iSt = colIdx_(def, 'status');
    if (iSt < 0) iSt = tab==='settings_requests'?8:6;
    if (TERMINAL[sh.getRange(row, iSt + 1).getValue()]) return;   // first report wins (idempotent)
    var status = r.state === 'unknown' ? 'unknown' : (r.ok ? 'applied' : 'rejected');
    var at = Number(r.applied_at);
    sh.getRange(row, iSt + 1).setValue(status);
    var apIdx=tab==='settings_requests'?10:colIdx_(def,'applied_at_board');
    var arIdx=tab==='settings_requests'?11:colIdx_(def,'applied_recv');
    var rsIdx=tab==='settings_requests'?12:colIdx_(def,'result');
    sh.getRange(row, apIdx + 1).setValue(isFinite(at) && at >= CONFIG.TS_MIN_S ? new Date(at * 1000) : '');
    sh.getRange(row, arIdx + 1).setValue(new Date(now));
    var ver=Number(r.version||r.applied_version||0);
    var resultText=txt_(r.msg || '', 100); if(Array.isArray(r.clamped)&&r.clamped.length) resultText+=' clamped='+txt_(JSON.stringify(r.clamped),200);
    sh.getRange(row, rsIdx + 1).setValue(resultText);
    if(tab==='settings_requests' && (status==='applied'||status==='rejected'||status==='expired'||status==='failed'||status==='unknown')){
      var cur=readSettingsCurrent_(), requested=Number(sh.getRange(row,6).getValue())||ver;
      var reported=Number(r.applied_version||r.version||0), css=settingsCurrentSheet_();
      if(status==='applied') css.getRange(2,2).setValue(Math.max(cur.applied_version,reported||requested));
      if(cur.pending_id===r.id) css.getRange(2,7).setValue('');
      var csh=liveSheet_('config_changes'), cdef=TABS.config_changes, clast=csh.getLastRow();
      if(clast>=2){
        var cn=Math.min(clast-1,300), cf=clast-cn+1, cids=csh.getRange(cf,1,cn,1).getValues();
        for(var ci=cids.length-1;ci>=0;ci--){
          if(String(cids[ci][0])===r.id){
            var crow=cf+ci;
            csh.getRange(crow,colIdx_(cdef,'status')+1).setValue(status);
            csh.getRange(crow,colIdx_(cdef,'applied_at_board')+1).setValue(isFinite(at)&&at>=CONFIG.TS_MIN_S?new Date(at*1000):'');
            csh.getRange(crow,colIdx_(cdef,'applied_recv')+1).setValue(new Date(now));
            csh.getRange(crow,colIdx_(cdef,'result')+1).setValue(resultText);
            break;
          }
        }
      }
    }
  });
  return acks;
}

function expireScan_(now) {                      // so an operator sees "expired" even if the board never came back
  ['commands', 'config_changes'].forEach(function (tab) {
    var def = TABS[tab], sh = liveSheet_(tab), last = sh.getLastRow();
    if (last < 2) return;
    var n = Math.min(last - 1, 150), first = last - n + 1;
    var rows = sh.getRange(first, 1, n, def.fixed.length).getValues();
    var iSt = colIdx_(def, 'status'), iExp = colIdx_(def, 'expires_at');
    for (var i = 0; i < n; i++) {
      var s = rows[i][iSt];
      if ((s === 'queued' || s === 'delivered') && rows[i][iExp] instanceof Date && now > rows[i][iExp].getTime())
        sh.getRange(first + i, iSt + 1).setValue('expired');
    }
  });
}

// ============================================================================
// Handlers
// ============================================================================
// The agent reports daemon_ok=false when it cannot reach the control daemon on the board. The board is
// then online but NOT controlling anything: that deserves a critical mail (once, after 3 minutes).
function watchDaemon_(req, st, now) {
  var h = req.health;
  if (h && h.daemon_ok === false) {
    if (!st.daemon_down) st.daemon_down = now;
    else if (!st.daemon_down_mailed && now - st.daemon_down >= 3 * 60000) {
      queueMail_([{ ms: now, lvl: 'C', txt: 'agent cannot reach the control daemon on the board (daemon stopped or hung?)' }]);
      st.daemon_down_mailed = 1;
    }
  } else if (h && h.daemon_ok === true) { st.daemon_down = 0; st.daemon_down_mailed = 0; }
}

function saveDeviceState_(req, now) {
  var state = req.state;
  if (!state || typeof state !== 'object' || Array.isArray(state)) return false;
  var json = JSON.stringify(state);
  if (!json || json.length > 20480) return false; // contract D: max 20 KiB; Sheets cell limit is 50 KiB
  var device = txt_(req.device || '', 48);
  if (!device) return false;
  if (state.board && state.board.device_id && String(state.board.device_id) !== device) return false;
  var ts = Number(state.ts);
  var boardTs = isFinite(ts) && ts >= CONFIG.TS_MIN_S ? new Date(ts * 1000) : '';
  var sh = liveSheet_('device_state');
  var row = [device, new Date(now), boardTs, json, fmt_(now,'dd-MM-yyyy hh:mm:ss a')];
  if (sh.getLastRow() >= 2) sh.getRange(2, 1, 1, row.length).setValues([row]);
  else sh.getRange(2, 1, 1, row.length).setValues([row]);
  return true;
}
function latestDeviceState_() {
  var sh = ss_().getSheetByName('device_state');
  if (!sh || sh.getLastRow() < 2) return null;
  var r = sh.getRange(2, 1, 1, 4).getValues()[0];
  if (!r[3]) return null;
  try { return { device_id: String(r[0]), received: r[1] instanceof Date ? Math.floor(r[1].getTime() / 1000) : null,
                 board_ts: r[2] instanceof Date ? Math.floor(r[2].getTime() / 1000) : null, state: JSON.parse(String(r[3])) }; }
  catch (e) { return null; }
}

function saveBoardDetails_(req, now) {
  var details=req.board_details;
  if (!details || typeof details!=='object' || Array.isArray(details)) return false;
  var json=JSON.stringify(details);
  if (!json || json.length>8192) return false;
  if (details.gpio_lines!==undefined && (!Array.isArray(details.gpio_lines) || details.gpio_lines.length>24)) return false;
  var device=txt_(req.device||'',48); if(!device) return false;
  var sh=liveSheet_('board_details');
  var row=[device,new Date(now),fmt_(now,'dd-MM-yyyy hh:mm:ss a'),json];
  sh.getRange(2,1,1,row.length).setValues([row]);
  return true;
}
function latestBoardDetails_() {
  var sh=ss_().getSheetByName('board_details'); if(!sh || sh.getLastRow()<2) return null;
  var r=sh.getRange(2,1,1,4).getValues()[0];
  try { return {device_id:String(r[0]),received:r[1] instanceof Date?Math.floor(r[1].getTime()/1000):null,details:JSON.parse(String(r[3]||'{}'))}; }
  catch(e){ return null; }
}

function hSync_(req) {
  var now = Date.now(), st = loadState_();
  touch_(st, now);
  var r1 = ingest_(req, st, null);
  if (Array.isArray(req.samples) && req.samples.length) {          // optional: agent may send samples separately
    var r2 = ingest_(req, st, 'telemetry');
    r1.accepted += r2.accepted; r1.dup += r2.dup; // event ack cursor and telemetry sample cursor are independent
  }
  recordHealth_(req, st, now);
  var stateSaved = saveDeviceState_(req, now);
  var boardDetailsSaved = saveBoardDetails_(req, now);
  watchDaemon_(req, st, now);
  var acks = applyReports_(req.applied, now);
  var daemonSettingsSaved = saveDaemonSettings_(req, now);
  schedTickCloud_(now);
  invalidateStatusCache_();
  var pend = pullPending_(now);
  saveState_(st); invalidateStatusCache_();
  return { ok: true, server_now: Math.floor(now / 1000), acked_id: r1.acked_id, accepted: r1.accepted, dup: r1.dup,
           state_saved: stateSaved, board_details_saved: boardDetailsSaved, daemon_settings_saved: daemonSettingsSaved,
           applied_ack: acks, commands: pend.commands, settings: pend.settings };
}
function hTelemetry_(req) {
  var now = Date.now(), st = loadState_(); touch_(st, now);
  var r = ingest_(req, st, 'telemetry'); saveState_(st); invalidateStatusCache_();
  return { ok: true, server_now: Math.floor(now / 1000), acked_id: r.acked_id, accepted: r.accepted, dup: r.dup };
}
function hEvents_(req) {
  var now = Date.now(), st = loadState_(); touch_(st, now);
  var r = ingest_(req, st, null); saveState_(st); invalidateStatusCache_();
  return { ok: true, server_now: Math.floor(now / 1000), acked_id: r.acked_id, accepted: r.accepted, dup: r.dup };
}
function hPull_() {
  var now = Date.now(), st = loadState_(); touch_(st, now);
  var p = pullPending_(now); saveState_(st);
  return { ok: true, server_now: Math.floor(now / 1000), commands: p.commands, settings: p.settings };
}
function hApplied_(req) {
  var now = Date.now(), st = loadState_(); touch_(st, now);
  var a = applyReports_(req.applied, now); saveState_(st);
  return { ok: true, applied_ack: a };
}
function invalidateStatusCache_(){ try { if(typeof CacheService!=='undefined') CacheService.getScriptCache().remove('POULTRY_STATUS_V1'); } catch(e) {} }
function hStatus_() {
  try { if(typeof CacheService!=='undefined'){ var cached=CacheService.getScriptCache().get('POULTRY_STATUS_V1'); if(cached) return JSON.parse(cached); } } catch(e) {}
  var st = loadState_(), now = Date.now(), snap=latestDeviceState_(), state=snap&&snap.state?snap.state:{};
  var result={}; Object.keys(state).forEach(function(k){result[k]=state[k];});
  result.ok=true; result.version=VERSION; result.server_now=Math.floor(now/1000);
  result.online=st.last_report_ms>0 && !st.offline_since && now-st.last_report_ms<=offlineAfterMs_();
  result.last_report_ts=st.last_report_ms?Math.floor(st.last_report_ms/1000):null;
  result.last_report_s_ago=st.last_report_ms?Math.round((now-st.last_report_ms)/1000):null;
  result.last_active=result.last_report_ts; result.offline_since=st.offline_since?Math.floor(st.offline_since/1000):null;
  result.last_sample=st.last_sample?{ts:Math.floor(st.last_sample.ms/1000),v:st.last_sample.v}:null;
  result.device_state=snap; result.trend=telemetryTrend_();
  try { if(typeof CacheService!=='undefined') CacheService.getScriptCache().put('POULTRY_STATUS_V1',JSON.stringify(result),STATUS_CACHE_SECONDS); } catch(e) {}
  return result;
}
function hRecent_(req) {
  var tab = String(req.tab || '');
  if (!Object.prototype.hasOwnProperty.call(TABS, tab)) return { ok: false, err: 'bad_tab' };
  var n = Math.max(1, Math.min(50, Number(req.n) || 10)), sh = liveSheet_(tab), last = sh.getLastRow();
  var header = headerOf_(sh), rows = [];
  if (last > 1) {
    var k = Math.min(n, last - 1);
    rows = sh.getRange(last - k + 1, 1, k, header.length).getValues().map(function (r) {
      return r.map(function (v) { return v instanceof Date ? Math.floor(v.getTime() / 1000) : v; });
    });
  }
  return { ok: true, header: header, rows: rows };
}


// ============================================================================
// Contract v1.0 website API: full-document settings, command status, alarms/logs/board.
// Settings are versioned here; the board remains the authority that validates and applies them.
function settingsCurrentSheet_() {
  var sh = liveSheet_('settings_current');
  if (sh.getLastRow() < 2) sh.getRange(2,1,1,TABS.settings_current.fixed.length).setValues([[0,0,'','','','{}','']]);
  return sh;
}
function readSettingsCurrent_() {
  var sh=settingsCurrentSheet_(), r=sh.getRange(2,1,1,TABS.settings_current.fixed.length).getValues()[0];
  var settings={}; try { settings=JSON.parse(String(r[5]||'{}')); } catch(e) { settings={}; }
  return {version:Number(r[0])||0,applied_version:Number(r[1])||0,updated_at:r[2] instanceof Date?Math.floor(r[2].getTime()/1000):null,
    updated_by:String(r[4]||''),settings:settings,pending_id:String(r[6]||'')};
}
function nativeSettingsToContract_(d) {
  // Reverse mapping for fields which currently have an exact forward mapping in
  // daemon/storage/settings.c. Unsupported contract-E fields are not fabricated.
  var out={}, num=function(v){var n=Number(v);return isFinite(n)?n:undefined;}, a;
  out.cycle={};
  a=num(d.cycle_on_s); if(a!==undefined)out.cycle.x_on_min=a/60;
  a=num(d.cycle_off_s); if(a!==undefined)out.cycle.y_off_min=a/60;
  a=num(d.cycle_stagger_s); if(a!==undefined)out.cycle.stagger_s=a;
  a=num(d.cycle_hot_above_c); if(a!==undefined)out.cycle.hot_override_above_c=a;
  out.temp={};
  ['target_c','temp_step_c','temp_hyst_c','temp_min_on_s','temp_min_off_s','temp_start_delay_s','temp_rotate'].forEach(function(k){
    var v=d[k]; if(v!==undefined)out.temp[({temp_step_c:'step_c',temp_hyst_c:'hysteresis_c',temp_min_on_s:'min_on_s',temp_min_off_s:'min_off_s',temp_start_delay_s:'start_delay_s',temp_rotate:'rotate'})[k]||k]=v;
  });
  if(d.rh_enable!==undefined||d.rh_high_pct!==undefined||d.rh_target_shift_c!==undefined){out.temp.rh_influence={};if(d.rh_enable!==undefined)out.temp.rh_influence.on=d.rh_enable;if(d.rh_high_pct!==undefined)out.temp.rh_influence.above_pct=d.rh_high_pct;if(d.rh_target_shift_c!==undefined)out.temp.rh_influence.shift_c=d.rh_target_shift_c;}
  if(d.use_age_curve && Array.isArray(d.curve))out.temp.age_curve=d.curve.map(function(p){return {day:Number(p.age_days),target_c:Number(p.target_c)};});
  out.pad={}; [['pad_airflow_delay_s','delay_min',60],['pad_dry_min_temp_c','min_temp_c',1],['pad_pulse_on_s','pulse_on_min',60],['pad_pulse_off_s','pulse_off_min',60]].forEach(function(t){var v=num(d[t[0]]);if(v!==undefined)out.pad[t[1]]=v/t[2];});
  if(d.pad_abs_temp_enable&&d.pad_temp_limit_c!==undefined)out.pad.temp_limit_c=Number(d.pad_temp_limit_c);
  if(d.pad_rh_block_enable&&d.pad_rh_block_pct!==undefined)out.humidity={pad_rh_block:Number(d.pad_rh_block_pct)};
  if(d.pad_dry_enable&&d.pad_dry_rh_on_pct!==undefined){out.humidity=out.humidity||{};out.humidity.rh_low_limit=Number(d.pad_dry_rh_on_pct);}
  out.heater={}; if(d.heater_max_fans!==undefined)out.heater.max_fans_on=d.heater_max_fans;
  if(d.heater_enable&&d.heater_on_below_c!==undefined)out.heater.on_offset_c=-Number(d.heater_on_below_c);
  if(d.heater_enable&&d.heater_off_below_c!==undefined)out.heater.off_offset_c=-Number(d.heater_off_below_c);
  out.lights={program:[]}; if(Array.isArray(d.light_prog))out.lights.program=d.light_prog.map(function(p){return {from_day:Number(p.from_day),on_h:Number(p.on_min)/60,off_h:Number(p.off_min)/60};});
  out.limits={}; if(d.critical_c!==undefined)out.limits.critical_temp_c=d.critical_c;if(d.sensor_lost_s!==undefined)out.limits.sensor_lost_s=d.sensor_lost_s;if(d.safe_min_c!==undefined)out.limits.safe_min_c=d.safe_min_c;if(d.safe_max_c!==undefined)out.limits.safe_max_c=d.safe_max_c;
  out.manual={}; if(d.manual_default_s!==undefined)out.manual.default_expiry_min=Number(d.manual_default_s)/60;
  if(d.flock_start_date!==undefined)out.flock_start_date=d.flock_start_date;
  if(d.fogger_enable!==undefined||d.fogger_on_above_c!==undefined||d.fogger_hyst_c!==undefined||d.fogger_rh_block_enable!==undefined||d.fogger_rh_block_pct!==undefined||d.fogger_pulse_on_s!==undefined||d.fogger_pulse_off_s!==undefined){
    out.fogger={
      enable:!!d.fogger_enable,
      on_above_c:d.fogger_on_above_c!==undefined?Number(d.fogger_on_above_c):4.0,
      hyst_c:d.fogger_hyst_c!==undefined?Number(d.fogger_hyst_c):1.0,
      rh_block_enable:d.fogger_rh_block_enable!==undefined?!!d.fogger_rh_block_enable:true,
      rh_block_pct:d.fogger_rh_block_pct!==undefined?Number(d.fogger_rh_block_pct):80.0,
      pulse_on_s:d.fogger_pulse_on_s!==undefined?Number(d.fogger_pulse_on_s):20,
      pulse_off_s:d.fogger_pulse_off_s!==undefined?Number(d.fogger_pulse_off_s):120
    };
  }
  if(d.rooftop_enable!==undefined||d.rooftop_on_above_c!==undefined||d.rooftop_hyst_c!==undefined||d.rooftop_min_on_s!==undefined||d.rooftop_min_off_s!==undefined){
    out.rooftop={
      enable:!!d.rooftop_enable,
      on_above_c:d.rooftop_on_above_c!==undefined?Number(d.rooftop_on_above_c):2.0,
      hyst_c:d.rooftop_hyst_c!==undefined?Number(d.rooftop_hyst_c):1.0,
      min_on_s:d.rooftop_min_on_s!==undefined?Number(d.rooftop_min_on_s):30,
      min_off_s:d.rooftop_min_off_s!==undefined?Number(d.rooftop_min_off_s):30
    };
  }
  if(Array.isArray(d.sensors)){
    var sDefs=[{id:'sensor1',name:'RS485 1',slave_addr:1,defInst:false},{id:'sensor2',name:'RS485 2',slave_addr:2,defInst:false},{id:'sensor3',name:'RS485 3',slave_addr:3,defInst:false},{id:'sensor4',name:'IIC1',slave_addr:68,defInst:true}];
    out.sensors=sDefs.map(function(sd,i){
      var s=null;
      for(var k=0;k<d.sensors.length;k++) if(d.sensors[k]&&d.sensors[k].id===sd.id){s=d.sensors[k];break;}
      if(!s) s=d.sensors[i]||{};
      var inst=(typeof s.installed==='boolean')?s.installed:sd.defInst;
      return {id:sd.id,name:s.name||sd.name,installed:inst,include_in_avg:inst&&(s.include_in_avg!==false),slave_addr:Number(s.slave_addr)||sd.slave_addr};
    });
  }
  if(Array.isArray(d.feeders)){
    var fIds=['main_feeder','feed_line1','feed_line2','feed_line3','feed_line4','feed_line5'];
    out.feeders=fIds.map(function(fid,i){
      var rf=null;
      for(var k=0;k<d.feeders.length;k++) if(d.feeders[k]&&d.feeders[k].id===fid){rf=d.feeders[k];break;}
      if(!rf) rf=d.feeders[i]||{};
      return {id:fid,installed:rf.installed!==false};
    });
  }
  if(Array.isArray(d.gp)){
    var gIds=['gp1','gp2','gp3','gp4','gp5'];
    out.gp=gIds.map(function(gid,i){
      var rg=null;
      for(var k=0;k<d.gp.length;k++) if(d.gp[k]&&d.gp[k].id===gid){rg=d.gp[k];break;}
      if(!rg) rg=d.gp[i]||{};
      var gm=String(rg.mode||'off').toLowerCase();
      if(['off','manual','timer','schedule'].indexOf(gm)<0) gm='off';
      var sched=Array.isArray(rg.schedule)?rg.schedule.slice(0,4).map(function(w){
        return {on_min:Number(w&&w.on_min)||0,off_min:Number(w&&w.off_min)||0};
      }):[];
      return {
        id:gid,
        name:String(rg.name||('GP Out '+(i+1))).slice(0,31),
        note:String(rg.note||'').slice(0,63),
        mode:gm,
        manual_on:!!rg.manual_on,
        timer_on_s:rg.timer_on_s!==undefined&&isFinite(Number(rg.timer_on_s))&&Number(rg.timer_on_s)>=1?Number(rg.timer_on_s):60,
        timer_off_s:rg.timer_off_s!==undefined&&isFinite(Number(rg.timer_off_s))&&Number(rg.timer_off_s)>=0?Number(rg.timer_off_s):60,
        timer_repeat:!!rg.timer_repeat,
        schedule:sched
      };
    });
  }
  if(Array.isArray(d.fans)){
    var fanMap={};
    d.fans.forEach(function(f){ if(f&&Number(f.id)>=1&&Number(f.id)<=16) fanMap[Number(f.id)]=f; });
    out.fans=[];
    for(var fi=1;fi<=16;fi++){
      var ef=fanMap[fi];
      out.fans.push(ef ? {id:fi,installed:!!ef.installed,role:ef.role||'TEMP',mode:ef.mode||'AUTO',group:Number(ef.group)||0,offset_c:Number(ef.offset_c)||0}
                       : {id:fi,installed:false,role:'TEMP',mode:'AUTO',group:0,offset_c:0});
    }
  }
  return out;
}
function saveDaemonSettings_(req, now) {
  var d=req.daemon_settings;
  if(!d || typeof d!=='object' || Array.isArray(d))return false;
  var raw=JSON.stringify(d); if(!raw || raw.length>20480)return false;
  var version=Number(d.version!==undefined?d.version:d.revision);
  if(!isFinite(version)||Math.floor(version)!==version||version<0)return false;
  var cur=readSettingsCurrent_();
  // Do not overwrite an in-flight website edit with the preceding board snapshot.
  if(cur.pending_id)return false;
  var doc=nativeSettingsToContract_(d), sh=settingsCurrentSheet_();
  sh.getRange(2,1,1,7).setValues([[version,version,new Date(now),fmt_(now,'dd-MM-yyyy hh:mm:ss a'),'board',JSON.stringify(doc),'']]);
  return true;
}
function hSettingsGet_() {
  var x=readSettingsCurrent_();
  return {ok:true,settings:x.settings,version:x.version,applied_version:x.applied_version,pending:!!x.pending_id,pending_id:x.pending_id||null};
}
function validateSettingsDoc_(doc) {
  if (!doc || typeof doc!=='object' || Array.isArray(doc)) return 'settings_must_be_object';
  var json=JSON.stringify(doc); if (!json || json.length>SETTINGS_MAX_BYTES) return 'settings_too_large';
  var allowed={flock_start_date:1,cycle:1,temp:1,humidity:1,pad:1,fogger:1,rooftop:1,heater:1,lights:1,sensors:1,feeders:1,gp:1,limits:1,manual:1,fans:1};
  var bad=null; Object.keys(doc).forEach(function(k){ if(!allowed[k]) bad='unknown_settings_key:'+k; }); if(bad) return bad;
  if (doc.fogger!==undefined && (!doc.fogger || typeof doc.fogger!=='object' || Array.isArray(doc.fogger))) return 'fogger_must_be_object';
  if (doc.rooftop!==undefined && (!doc.rooftop || typeof doc.rooftop!=='object' || Array.isArray(doc.rooftop))) return 'rooftop_must_be_object';
  if (doc.sensors!==undefined) {
    if (!Array.isArray(doc.sensors) || doc.sensors.length<1 || doc.sensors.length>4) return 'sensors_must_have_1_to_4_entries';
    var seenAddr={};
    doc.sensors.forEach(function(s,i){
      if(!s || typeof s!=='object' || !/^sensor[1-4]$/.test(String(s.id||'')) || typeof s.installed!=='boolean' || typeof s.include_in_avg!=='boolean') { bad='invalid_sensor_'+(i+1); return; }
      var sa=Number(s.slave_addr);
      if(!isFinite(sa) || Math.floor(sa)!==sa || sa<1 || sa>247) { bad='invalid_sensor_slave_addr_'+(i+1); return; }
      if(seenAddr[sa]) { bad='duplicate_sensor_slave_addr_'+(i+1); return; }
      seenAddr[sa]=1;
    });
    if(bad) return bad;
  }
  if (doc.feeders!==undefined) {
    if (!Array.isArray(doc.feeders) || doc.feeders.length<1 || doc.feeders.length>6) return 'feeders_must_have_1_to_6_entries';
    var seenFeeder={};
    doc.feeders.forEach(function(f,i){
      if(!f || typeof f!=='object' || !/^(main_feeder|feed_line[1-5])$/.test(String(f.id||'')) || typeof f.installed!=='boolean') { bad='invalid_feeder_'+(i+1); return; }
      if(seenFeeder[f.id]) { bad='duplicate_feeder_'+f.id; return; }
      seenFeeder[f.id]=1;
    });
    if(bad) return bad;
  }
  if (doc.gp!==undefined) {
    if (!Array.isArray(doc.gp) || doc.gp.length<1 || doc.gp.length>5) return 'gp_must_have_1_to_5_entries';
    var seenGp={};
    doc.gp.forEach(function(g,i){
      if(!g || typeof g!=='object' || !/^gp[1-5]$/.test(String(g.id||'')) || ['off','manual','timer','schedule'].indexOf(String(g.mode||''))<0) { bad='invalid_gp_'+(i+1); return; }
      if(seenGp[g.id]) { bad='duplicate_gp_'+g.id; return; }
      seenGp[g.id]=1;
    });
    if(bad) return bad;
  }
  if (doc.fans!==undefined) {
    if (!Array.isArray(doc.fans) || doc.fans.length!==16) return 'fans_must_have_16_entries';
    doc.fans.forEach(function(f,i){ if(!f || typeof f!=='object' || Number(f.id)!==i+1 || typeof f.installed!=='boolean' || ['CYCLE','TEMP'].indexOf(f.role)<0 || ['AUTO','MANUAL_ON','MANUAL_OFF'].indexOf(f.mode)<0) bad='invalid_fan_'+(i+1); });
  }
  if (doc.cycle!==undefined && (!doc.cycle || typeof doc.cycle!=='object' || Array.isArray(doc.cycle))) return 'cycle_must_be_object';
  if (doc.temp!==undefined && (!doc.temp || typeof doc.temp!=='object' || Array.isArray(doc.temp))) return 'temp_must_be_object';
  if (doc.limits!==undefined && (!doc.limits || typeof doc.limits!=='object' || Array.isArray(doc.limits))) return 'limits_must_be_object';
  return bad;
}
function hSettingsPut_(req, role) {
  var base=Number(req.base_version), doc=req.settings;
  if (typeof req.base_version !== 'number' || !isFinite(base) || Math.floor(base)!==base || base<0) return {ok:false,err:'bad_base_version'};
  var validation=validateSettingsDoc_(doc); if(validation) return {ok:false,err:validation};
  var cur=readSettingsCurrent_(); if(base!==cur.version) return {ok:false,err:'version_conflict',status:409,version:cur.version};
  var q=liveSheet_('settings_requests'); if(countPendingSettings_()>=CONFIG.MAX_PENDING) return {ok:false,err:'queue_full'};
  var st=loadState_(), now=Date.now(), next=cur.version+1, id='V'+next, exp=now+CONFIG.SETTING_TTL_S*1000;
  var row=[id,new Date(now),fmt_(now,'dd-MM-yyyy hh:mm:ss a'),role,'ONLINE_WEB',next,base,JSON.stringify(doc),'queued','','','','',new Date(exp)];
  q.getRange(q.getLastRow()+1,1,1,row.length).setValues([row]);
  var sh=settingsCurrentSheet_(); sh.getRange(2,1,1,7).setValues([[next,cur.applied_version,new Date(now),fmt_(now,'dd-MM-yyyy hh:mm:ss a'),role,JSON.stringify(doc),id]]);
  var ch=liveSheet_('config_changes'); appendObjs_(ch,TABS.config_changes,[{id:id,requested_at:new Date(now),requested_at_ist:fmt_(now,'dd-MM-yyyy hh:mm:ss a'),requested_by:role,who:'',key:'settings_document',value:'version '+next,status:'queued',delivered_at:'',applied_at_board:'',applied_recv:'',result:'',expires_at:new Date(exp),source:'ONLINE_WEB'}]);
  st.set_seq=st.set_seq||0; saveState_(st);
  return {ok:true,id:id,version:next,status:'queued'};
}
function countPendingSettings_(){var sh=liveSheet_('settings_requests'),last=sh.getLastRow();if(last<2)return 0;var rows=sh.getRange(2,9,last-1,1).getValues(),n=0;rows.forEach(function(r){if(r[0]==='queued'||r[0]==='delivered')n++;});return n;}
function findRequest_(id) {
  var tab = String(id||'').charAt(0)==='V'?'settings_requests':'commands';
  var def=TABS[tab], sh=liveSheet_(tab), last=sh.getLastRow(); if(last<2)return null;
  var n=Math.min(last-1,1000), first=last-n+1, vals=sh.getRange(first,1,n,def.fixed.length).getValues();
  for(var i=vals.length-1;i>=0;i--) if(String(vals[i][0])===String(id)) return {tab:tab,def:def,sh:sh,row:first+i,values:vals[i]};
  return null;
}
function hCommandStatus_(req){
  var id=String(req.id||''); if(!/^[CV][0-9]{1,9}$/.test(id))return {ok:false,err:'bad_id'};
  var x=findRequest_(id);if(!x)return {ok:false,err:'not_found'};
  var v=x.values, statusIndex=x.tab==='commands'?6:8, appliedIndex=x.tab==='commands'?8:10, resultIndex=x.tab==='commands'?10:12;
  var at=v[appliedIndex], appliedAt=at instanceof Date?Math.floor(at.getTime()/1000):null;
  return {ok:true,id:id,state:String(v[statusIndex]),applied_at:appliedAt,applied_at_board:appliedAt,result:String(v[resultIndex]||''),error:String(v[resultIndex]||'')};
}
function asObjectRows_(tab,n,offset){
  var def=TABS[tab], sh=liveSheet_(tab), last=sh.getLastRow(), header=headerOf_(sh), end=Math.max(1,last-offset), start=Math.max(2,end-n+1), rows=[];
  if(last>1 && end>=2){var vals=sh.getRange(start,1,end-start+1,header.length).getValues(); vals.forEach(function(r){var o={};header.forEach(function(k,i){var v=r[i];o[k]=v instanceof Date?Math.floor(v.getTime()/1000):v;});rows.push(o);});}
  return {header:header,rows:rows,total:Math.max(0,last-1),next_offset:offset+rows.length};
}
function hLogs_(req){
  var tab=String(req.tab||'telemetry'), allowed=['telemetry','commands','alarms','power_events','feed_events','config_changes','board_health'];
  if(allowed.indexOf(tab)<0)return {ok:false,err:'bad_tab'};
  var n=Math.max(1,Math.min(200,Number(req.n)||50)),offset=Math.max(0,Math.min(100000,Number(req.offset)||0));
  return Object.assign({ok:true,tab:tab},asObjectRows_(tab,n,offset));
}
function hAlarms_(req){
  var snap=latestDeviceState_(), active=[]; if(snap && snap.state && Array.isArray(snap.state.alarms)) active=snap.state.alarms;
  var logs=asObjectRows_('alarms',Math.max(1,Math.min(200,Number(req.n)||100)),0);
  return {ok:true,active:active,alarms:logs.rows,header:logs.header};
}
// ============================================================================
// Generic GPIO request/report path. The board inventory is authoritative:
// a browser cannot invent a pin and the device key is the only writer of
// inventory/actual read-back. Metadata lives in a Sheet (not one oversized
// Script Property); per-pin runtime state uses short, bounded properties.
// ============================================================================
var GPIO_MAX_PINS_ = 128;
var GPIO_PENDING_TIMEOUT_MS_ = 45000;
function gpioPinId_(id) { return typeof id === 'string' && /^[A-Za-z0-9_-]{1,40}$/.test(id) && !/^(__proto__|constructor|prototype)$/i.test(id); }
function gpioStateKey_(id) { return 'GPIO_PIN_' + id; }
function gpioLoadState_(id) { return getJson_(gpioStateKey_(id), {} ) || {}; }
function gpioSaveState_(id, state) { setJson_(gpioStateKey_(id), state); }
function gpioRows_() {
  var sh = liveSheet_('gpio_pins'), h = headerOf_(sh), last = sh.getLastRow(), out = [];
  if (last < 2) return out;
  var vals = sh.getRange(2, 1, last - 1, h.length).getValues();
  vals.forEach(function (row) {
    var o = {}; h.forEach(function (k, i) { o[k] = row[i]; });
    if (o.id) out.push(o);
  });
  return out;
}
function gpioReplaceInventory_(pins, seenMs) {
  if (!Array.isArray(pins) || pins.length > GPIO_MAX_PINS_) return {ok:false,error:'bad_pin_inventory'};
  var clean = [], seen = {};
  for (var i = 0; i < pins.length; i++) {
    var p = pins[i] || {}, id = p.id;
    if (!gpioPinId_(id) || seen[id]) return {ok:false,error:'bad_pin_inventory'};
    seen[id] = true;
    if (['sysfs','gpiod','axi_gpio','led'].indexOf(String(p.backend)) < 0 || ['in','out'].indexOf(String(p.dir)) < 0) return {ok:false,error:'bad_pin_inventory'};
    if (typeof p.active_low !== 'boolean' || typeof p.allow_write !== 'boolean' || ['LOW','HIGH'].indexOf(String(p.boot_state)) < 0) return {ok:false,error:'bad_pin_inventory'};
    var number = p.number === null || p.number === undefined || p.number === '' ? '' : Number(p.number);
    if (number !== '' && (!isFinite(number) || Math.floor(number) !== number || number < 0 || number > 65535)) return {ok:false,error:'bad_pin_inventory'};
    var bit = p.bit === null || p.bit === undefined || p.bit === '' ? '' : Number(p.bit);
    if (bit !== '' && (!isFinite(bit) || Math.floor(bit) !== bit || bit < 0 || bit > 31)) return {ok:false,error:'bad_pin_inventory'};
    var address = p.address === null || p.address === undefined ? '' : String(p.address).slice(0,32);
    var led = String(p.led || '').slice(0,64);
    if (String(p.backend) === 'axi_gpio' && (!address || bit === '')) return {ok:false,error:'bad_pin_inventory'};
    if (String(p.backend) === 'led' && (!/^[A-Za-z0-9_.:-]{1,64}$/.test(led) || led === '.' || led === '..')) return {ok:false,error:'bad_pin_inventory'};
    // Write permission is only accepted for a board-verified USER-owned output.
    var owner = String(p.owner || 'TODO_USER').slice(0,40);
    var allow = p.allow_write === true && p.dir === 'out' && owner.toLowerCase() === 'user';
    clean.push([id, txt_(p.label || id, 64), String(p.backend), number, address, bit,
      txt_(p.chip || '', 64), String(p.dir), p.active_low, String(p.boot_state), allow,
      txt_(owner,40), new Date(seenMs), led]);
  }
  var sh = liveSheet_('gpio_pins'), last = sh.getLastRow(), changed = false;
  if (last > 1) {
    var old = sh.getRange(2, 1, last - 1, TABS.gpio_pins.fixed.length).getValues();
    if (old.length !== clean.length) changed = true;
    else for (var oi=0;oi<old.length&&!changed;oi++) {
      for (var ci=0;ci<clean[oi].length-1;ci++) {
        if (String(old[oi][ci]) !== String(clean[oi][ci])) { changed=true; break; }
      }
    }
  } else if (clean.length) changed = true;
  // Inventory metadata changes rarely. Do not rewrite the Sheet on every 2 s device report.
  if (changed) {
    if (last > 1) sh.deleteRows(2, last - 1);
    if (clean.length) sh.getRange(2, 1, clean.length, TABS.gpio_pins.fixed.length).setValues(clean);
  }
  return {ok:true,count:clean.length,changed:changed};
}
function gpioLog_(requestId, pin, desired, actual, state, role, reportAt, error) {
  appendObjs_(liveSheet_('gpio_changes'), TABS.gpio_changes, [{
    request_id:txt_(requestId || '',32), changed_at:new Date(), pin:txt_(pin,40),
    desired:desired === null || desired === undefined ? '' : (desired ? 'HIGH':'LOW'),
    actual:actual === null || actual === undefined ? '' : (actual ? 'HIGH':'LOW'),
    state:txt_(state,16), by_role:txt_(role || '',16),
    report_at:reportAt ? new Date(reportAt) : '', error:txt_(error || '',160)
  }]);
}
function gpioMetaById_(id, pins) {
  pins = pins || gpioRows_();
  for (var i=0;i<pins.length;i++) if (String(pins[i].id) === id) return pins[i];
  return null;
}
function hGpioSet_(req, role) {
  var id = String(req.pin || ''), v = req.value;
  if (!gpioPinId_(id)) return {ok:false,err:'bad_pin'};
  if (v === true || v === 1 || String(v).toUpperCase() === 'HIGH' || String(v).toUpperCase() === 'ON') v = true;
  else if (v === false || v === 0 || String(v).toUpperCase() === 'LOW' || String(v).toUpperCase() === 'OFF') v = false;
  else return {ok:false,err:'bad_value'};
  var meta = gpioMetaById_(id);
  if (!meta) return {ok:false,err:'unknown_pin'};
  if (String(meta.dir) !== 'out' || meta.allow_write !== true) return {ok:false,err:'pin_read_only'};
  if (String(meta.owner).toLowerCase() !== 'user') return {ok:false,err:'pin_reserved'};
  var seq = Number(props_().getProperty('GPIO_SEQ') || 0) + 1;
  if (!isFinite(seq) || seq > 999999999) seq = 1;
  props_().setProperty('GPIO_SEQ', String(seq));
  var idReq = 'G' + seq, now = Date.now(), prev = gpioLoadState_(id);
  var next = {desired:v, actual:prev.actual === true || prev.actual === false ? prev.actual : null,
    request_id:idReq, desired_at_ms:now, last_change_ms:now, state:'PENDING', error:'',
    applied_request_id:prev.applied_request_id || '', report_ms:prev.report_ms || 0};
  gpioSaveState_(id, next);
  gpioLog_(idReq,id,v,next.actual,'PENDING',role,0,'');
  return {ok:true,pin:id,desired:v,request_id:idReq,requested_at:Math.floor(now/1000),state:'PENDING'};
}
function gpioBoardOnline_() {
  // Use server receipt time, not the board clock, for the 15 s liveness rule.
  // A clock correction/skew must not extend or prematurely end the online window.
  var ms = Number(props_().getProperty('GPIO_LAST_REPORT_RECV_MS') || 0);
  return ms > 0 && Date.now() - ms <= 15000;
}
function gpioExpirePending_(id, st, now) {
  if (!st || !st.request_id || st.state !== 'PENDING' || now - Number(st.desired_at_ms || now) <= GPIO_PENDING_TIMEOUT_MS_) return false;
  st.state = 'ERROR'; st.error = 'command_timeout'; st.last_change_ms = now;
  gpioSaveState_(id, st);
  gpioLog_(st.request_id, id, st.desired, st.actual, 'ERROR', 'system', 0, 'command_timeout');
  return true;
}
function gpioPublicState_(meta, now, online) {
  var id = String(meta.id), st = gpioLoadState_(id);
  gpioExpirePending_(id, st, now);
  var state = String(st.state || 'UNKNOWN');
  return {id:id,label:String(meta.label || id),backend:String(meta.backend),number:meta.number === '' ? null : meta.number,
    address:meta.address || null,bit:meta.bit === '' ? null : meta.bit,chip:meta.chip || null,led:meta.led || null,
    dir:String(meta.dir),active_low:meta.active_low === true,boot_state:String(meta.boot_state),
    allow_write:meta.allow_write === true && String(meta.owner).toLowerCase() === 'user',owner:String(meta.owner),
    desired:st.desired === true || st.desired === false ? st.desired : null,
    actual:st.actual === true || st.actual === false ? st.actual : null,
    state:state,last_change_ts:st.last_change_ms ? Math.floor(st.last_change_ms/1000) : null,
    request_id:st.request_id || '',requested_at:st.desired_at_ms ? Math.floor(st.desired_at_ms/1000) : null,
    report_ts:st.report_ms ? Math.floor(st.report_ms/1000) : null,error:String(st.error || ''),board_online:online};
}
function hGpioStatus_() {
  var now=Date.now(), online=gpioBoardOnline_();
  return {ok:true,board_online:online,last_report_ts:Math.floor(Number(props_().getProperty('GPIO_LAST_REPORT_MS')||0)/1000),server_time:Math.floor(now/1000),
    pins:gpioRows_().map(function(p){return gpioPublicState_(p,now,online);})};
}
function hGpioPoll_() {
  var now=Date.now(), online=gpioBoardOnline_(), pending=[];
  gpioRows_().forEach(function(meta){
    if (meta.dir !== 'out' || meta.allow_write !== true || String(meta.owner).toLowerCase() !== 'user') return;
    var id=String(meta.id), st=gpioLoadState_(id);
    gpioExpirePending_(id, st, now);
    if (!st.request_id || st.state !== 'PENDING') return;
    pending.push({pin:id,value:st.desired?'HIGH':'LOW',request_id:String(st.request_id),requested_at:Math.floor(st.desired_at_ms/1000)});
  });
  return {ok:true,board_online:online,pending:pending,server_time:Math.floor(now/1000),server_ts:Math.floor(now/1000)};
}
function hGpioReport_(req) {
  var now=Date.now(), reportMs=Number(req.report_ts_ms);
  if (!isFinite(reportMs) || Math.floor(reportMs)!==reportMs || reportMs < 1577836800000 || reportMs > now+60000) return {ok:false,err:'bad_report_time'};
  var last=Number(props_().getProperty('GPIO_LAST_REPORT_MS')||0);
  if (reportMs <= last) return {ok:true,stale:true,accepted:0,board_online:gpioBoardOnline_()};
  var inv=gpioReplaceInventory_(req.pins,reportMs);
  if (!inv.ok) return inv;
  var states=Array.isArray(req.states)?req.states:[];
  if (states.length>GPIO_MAX_PINS_) return {ok:false,err:'bad_gpio_states'};
  var inventory=gpioRows_(), accepted=0, seenStates={};
  states.forEach(function(x){
    if (!x || !gpioPinId_(String(x.pin||'')) || seenStates[String(x.pin)]) return;
    seenStates[String(x.pin)]=true;
    var meta=gpioMetaById_(String(x.pin),inventory); if(!meta)return;
    var actual=(x.actual===true||x.actual===false)?x.actual:null;
    var reqId=String(x.request_id||'').slice(0,32), err=txt_(x.error||'',160);
    var st=gpioLoadState_(String(x.pin)), oldActual=st.actual;
    if (actual!==null && actual!==oldActual) st.last_change_ms=reportMs;
    var priorState=st.state, priorError=String(st.error||''), priorApplied=String(st.applied_request_id||''), priorDesired=st.desired;
    st.actual=actual;
    if (actual!==null && actual!==oldActual) st.last_change_ms=reportMs;
    if (err) { st.error=err; if (!st.request_id || reqId===st.request_id) st.state=(err==='led_debug_mismatch'?'MISMATCH':'ERROR'); }
    else { st.error=''; if (st.request_id && reqId===st.request_id) {
      var nextState=(actual!==null && actual===st.desired)?'CONFIRMED':'MISMATCH';
      st.applied_request_id=reqId; st.error=''; st.state=nextState;
      if (priorState!==nextState) gpioLog_(st.request_id,x.pin,st.desired,actual,st.state,'device',reportMs,'');
    } else if (!st.request_id && actual!==null && meta.dir==='out' && meta.allow_write===true && String(meta.owner).toLowerCase()==='user') {
      st.desired=String(meta.boot_state)==='HIGH';
      st.state=actual===st.desired?'CONFIRMED':'UNKNOWN';
      if (st.state==='CONFIRMED') st.applied_request_id='BOOT';
    } else if (!st.request_id) st.state='UNKNOWN';
    }
    // report_ms is informational only; global board freshness is one bounded property.
    // Persist per-pin state only when an actual value or state transition changed.
    if (actual!==oldActual || priorState!==st.state || priorError!==String(st.error||'') || priorApplied!==String(st.applied_request_id||'') || priorDesired!==st.desired) {
      st.report_ms=reportMs; gpioSaveState_(String(x.pin),st);
    }
    accepted++;
  });
  props_().setProperty('GPIO_LAST_REPORT_MS',String(reportMs));
  props_().setProperty('GPIO_LAST_REPORT_RECV_MS',String(now));
  return {ok:true,accepted:accepted,stale:false,board_online:true,received_at:Math.floor(now/1000)};
}

function hBoard_(){
  var snap=latestDeviceState_(), state=snap&&snap.state? snap.state:{}, saved=latestBoardDetails_();
  var board={}; if(state.board&&typeof state.board==='object')Object.keys(state.board).forEach(function(k){board[k]=state.board[k];});
  if(saved&&saved.details&&(!saved.device_id || !snap || saved.device_id===snap.device_id))Object.keys(saved.details).forEach(function(k){board[k]=saved.details[k];});
  var gpio=Array.isArray(board.gpio_lines)?board.gpio_lines:(Array.isArray(state.gpio_lines)?state.gpio_lines:[]);
  return {ok:true,board:Object.keys(board).length?board:null,gpio:gpio,received:snap?snap.received:(saved?saved.received:null)};
}
function telemetryTrend_(){
  var x=asObjectRows_('telemetry',60,0); return x.rows.map(function(r){return {ts:r.ts,temp:r.temp_in,rh:r.humidity};}).filter(function(r){return r.ts!==undefined;});
}
function expandFanTelemetry_(ev, flat){
  var fans=Array.isArray(ev.fans)?ev.fans:(ev.state&&Array.isArray(ev.state.fans)?ev.state.fans:null);
  if(!fans)return;
  fans.slice(0,16).forEach(function(f,i){if(!f||typeof f!=='object')return;var p='f'+('0'+(i+1)).slice(-2)+'_';
    ['role','mode','desired','commanded','actual'].forEach(function(k){if(f[k]!==undefined)flat[p+k]=typeof f[k]==='string'?txt_(f[k],24):f[k];});});
}

// ============================================================================
// E-mail: classification, grouping, rate limit
// ============================================================================
// Edit this table to match the daemon's event vocabulary. Returns 'C' (critical/urgent), 'W' (normal) or null.
function classify_(kind, ev) {
  var type = String(ev.type || ev.event || '').toUpperCase();
  var lvl = String(ev.level === undefined ? '' : ev.level).toUpperCase();
  if (kind === 'alarm') {
    if (type !== 'RAISED') return null;
    return (lvl.indexOf('CRIT') === 0 || lvl === '1') ? 'C' : 'W';
  }
  if (kind === 'power') {
    var to = (type + ' ' + String(ev.to || ev.state || '')).toUpperCase();
    var fault = ev.fault !== undefined && String(ev.fault).toUpperCase() !== 'NONE' && String(ev.fault) !== '0';
    if (fault || /LOCKOUT|FAULT|BOTH_LOST|MAIN_EB_LOST/.test(to)) return 'C';
    if (/POWER_|ON_GEN|(^|_)GRID$|EB$|GEN_/.test(to)) return 'W';
    return null;
  }
  if (kind === 'feed') {
    var t = type + ' ' + String(ev.to || ev.state || '').toUpperCase();
    if (/ALARM|LATCH/.test(t)) return 'C';
    if (/FAIL|RETRY/.test(t)) return 'W';
    return null;
  }
  return null;
}
function describe_(kind, ev) {
  var parts = [];
  Object.keys(ev).forEach(function (k) {
    if (k === 'id' || k === 'ts' || k === 'kind') return;
    var v = ev[k];
    if (v === null || typeof v === 'object') return;
    parts.push(k + '=' + String(v).replace(/[\u0000-\u001f]/g, ' ').slice(0, 60));
  });
  return (kind + ': ' + parts.join(' ')).slice(0, 160);
}

function loadMail_() {
  var m = getJson_('MAIL', null) || {};
  if (!m.q) m.q = [];
  if (!m.sent) m.sent = [];            // [[ms, recipients], ...] rolling window
  if (!m.last_ms) m.last_ms = 0;
  if (!m.suppressed) m.suppressed = 0;
  return m;
}
function saveMail_(m) {
  while (m.q.length > CONFIG.MAIL.MAX_QUEUE) m.q.shift();
  var s = JSON.stringify(m);
  while (s.length > 8500 && m.q.length) { m.q.shift(); m.suppressed++; s = JSON.stringify(m); }
  props_().setProperty('MAIL', s);
}
function queueMail_(items) {            // called inside the script lock
  var m = loadMail_();
  items.forEach(function (it) { m.q.push({ ms: it.ms, l: it.lvl, t: it.txt.slice(0, 120), at: Date.now() }); });
  while (m.q.length > CONFIG.MAIL.MAX_QUEUE) { m.q.shift(); m.suppressed++; }
  saveMail_(m);
}
function recipients_() {
  var s = props_().getProperty('RECIPIENTS') || '';
  return s.split(',').map(function (x) { return x.trim(); }).filter(function (x) { return /^[^@\s]+@[^@\s]+\.[^@\s]+$/.test(x); });
}
function usedRecipients_(m, now) {
  m.sent = m.sent.filter(function (s) { return now - s[0] < CONFIG.MAIL.WINDOW_H * 3600000; });
  return m.sent.reduce(function (a, s) { return a + s[1]; }, 0);
}

// The single place that sends mail. urgent=true may use the whole budget, otherwise only NORMAL_LIMIT.
// Returns true if sent.
function sendMail_(m, subject, body, urgent, now) {
  var to = recipients_();
  if (!to.length) return false;
  var limit = urgent ? CONFIG.MAIL.URGENT_LIMIT : CONFIG.MAIL.NORMAL_LIMIT;
  if (usedRecipients_(m, now) + to.length > limit) return false;
  try {
    if (MailApp.getRemainingDailyQuota() < to.length) return false;
    var footer = '\n\n--\nSheet: ' + ss_().getUrl() + '\nThe board keeps controlling locally; this mail is information only.';
    MailApp.sendEmail({ to: to.join(','), subject: CONFIG.MAIL.SUBJECT + ' ' + subject, body: body + footer });
  } catch (e) { console.error('mail failed: ' + e); return false; }
  m.sent.push([now, to.length]);
  m.last_ms = now;
  return true;
}

function flushMail_(m, now) {
  if (!m.q.length) return;
  var urgent = m.q.some(function (x) { return x.l === 'C'; });
  var oldest = Math.min.apply(null, m.q.map(function (x) { return x.at; }));
  var gap = (urgent ? CONFIG.MAIL.URGENT_GAP_MIN : CONFIG.MAIL.NORMAL_GAP_MIN) * 60000;
  if (now - m.last_ms < gap) return;                                              // rate limit
  if (!urgent && now - oldest < CONFIG.MAIL.NORMAL_HOLD_MIN * 60000) return;      // keep grouping
  var live = m.q.filter(function (x) { return x.l !== 'L'; }), late = m.q.filter(function (x) { return x.l === 'L'; });
  var crit = live.filter(function (x) { return x.l === 'C'; }), warn = live.filter(function (x) { return x.l === 'W'; });
  var lines = [];
  function block(title, arr) {
    if (!arr.length) return;
    lines.push(title);
    arr.sort(function (a, b) { return a.ms - b.ms; }).forEach(function (x) { lines.push('  ' + fmt_(x.ms, 'MM-dd HH:mm:ss') + '  ' + x.t); });
    lines.push('');
  }
  block('CRITICAL (' + crit.length + ')', crit);
  block('Warnings / notices (' + warn.length + ')', warn);
  block('Reported late, after a connection gap (' + late.length + ')', late);
  if (m.suppressed) lines.push('(' + m.suppressed + ' further notifications were dropped by the rate limit)');
  var subj = crit.length ? 'CRITICAL: ' + crit.length + ' critical' + (warn.length ? ', ' + warn.length + ' other' : '')
                         : (live.length ? live.length + ' notice(s)' : late.length + ' late-reported event(s)');
  if (sendMail_(m, subj, lines.join('\n'), urgent, now)) { m.q = []; m.suppressed = 0; }
  else if (!urgent) { m.suppressed += m.q.length; m.q = []; }                     // over budget: drop and count
  else if (usedRecipients_(m, now) + recipients_().length > CONFIG.MAIL.URGENT_LIMIT) { m.suppressed += m.q.length; m.q = []; }
}

// ============================================================================
// Watchdog (time-driven, every minute): offline detection + mail flush
// ============================================================================
function watchdog() {
  var lock = LockService.getScriptLock();
  if (!lock.tryLock(10000)) return;
  try {
    var st = loadState_(), m = loadMail_(), now = Date.now();
    if (st.last_report_ms > 0) {
      var silent = now - st.last_report_ms;
      if (silent > offlineAfterMs_()) {
        if (!st.offline_since) {
          var body = 'No report from the board since ' + fmt_(st.last_report_ms) + ' (' + Math.round(silent / 60000) + ' min).\n\n' +
            'Possible causes: board powered off or crashed, WiFi/internet down, or the agent stopped.\n' +
            'If only the internet is down, the board keeps controlling locally and will upload the backlog ' +
            'with the original timestamps when the link returns.';
          if (sendMail_(m, 'BOARD OFFLINE', body, true, now)) { st.offline_since = st.last_report_ms; st.offline_reminded = now; }
          else if (!recipients_().length || usedRecipients_(m, now) + recipients_().length > CONFIG.MAIL.URGENT_LIMIT) st.offline_since = st.last_report_ms;   // do not retry forever
        } else if (CONFIG.OFFLINE_REMINDER_H > 0 && now - st.offline_reminded > CONFIG.OFFLINE_REMINDER_H * 3600000) {
          if (sendMail_(m, 'still OFFLINE', 'Still no report since ' + fmt_(st.offline_since) + ' (' + Math.round((now - st.offline_since) / 3600000) + ' h).', true, now))
            st.offline_reminded = now;
        }
      } else if (st.offline_since) {
        var down = Math.round((now - st.offline_since) / 60000);
        var lateItems = m.q.filter(function (x) { return x.l === 'L'; });
        var msg = 'Reports resumed after about ' + down + ' min (offline since ' + fmt_(st.offline_since) +
          '). Backlog is uploaded with original timestamps; everything is in the Sheet.';
        if (lateItems.length) {
          msg += '\n\nReported late, after the connection gap (' + lateItems.length + '):';
          lateItems.sort(function (a, b) { return a.ms - b.ms; }).forEach(function (x) { msg += '\n  ' + fmt_(x.ms, 'MM-dd HH:mm:ss') + '  ' + x.t; });
        }
        if (sendMail_(m, 'board back ONLINE', msg, false, now))
          m.q = m.q.filter(function (x) { return x.l !== 'L'; });    // folded into this mail: no second one
        st.offline_since = 0;
      }
    }
    flushMail_(m, now);
    saveMail_(m);
    if (now - st.last_scan_ms > 5 * 60000) { expireScan_(now); st.last_scan_ms = now; }
    saveState_(st);
  } finally { lock.releaseLock(); }
}

// ============================================================================
// Monthly archive (daily trigger). Live tabs keep the current month; older rows move to <tab>_YYYY-MM.
// State tabs (commands, config_changes) only move requests that are finished.
// ============================================================================
function copyByHeader_(srcHeader, data, destSheet, def) {
  var dh = ensureColumns_(destSheet, def, srcHeader);
  var map = srcHeader.map(function (h) { return dh.indexOf(h); });
  var rows = data.map(function (r) {
    var o = new Array(dh.length);
    for (var i = 0; i < o.length; i++) o[i] = '';
    for (var j = 0; j < r.length; j++) if (map[j] >= 0) o[map[j]] = r[j];
    return o;
  });
  writeRows_(destSheet, rows, dh.length);
}

function archiveOld_(base, deadline) {
  var def = TABS[base], sh = ss_().getSheetByName(base);
  if (!sh) return 0;
  var last = sh.getLastRow(); if (last < 2) return 0;
  var n = last - 1, ncols = sh.getLastColumn();
  var times = sh.getRange(2, def.timeCol, n, 1).getValues();
  var stat = def.statusCol ? sh.getRange(2, def.statusCol, n, 1).getValues() : null;
  var cur = monthKey_(Date.now()), runs = [];
  for (var i = 0; i < n; i++) {
    var v = times[i][0];
    if (!(v instanceof Date)) continue;
    var mk = monthKey_(v.getTime());
    if (mk >= cur) continue;
    if (stat && !TERMINAL[stat[i][0]]) continue;
    var row = i + 2, lastRun = runs[runs.length - 1];
    if (lastRun && lastRun.mk === mk && lastRun.start + lastRun.len === row) lastRun.len++;
    else runs.push({ mk: mk, start: row, len: 1 });
  }
  var header = headerOf_(sh), moved = 0;
  for (var r = runs.length - 1; r >= 0 && Date.now() < deadline; r--) {      // bottom-up so row numbers stay valid
    var run = runs[r];
    var data = sh.getRange(run.start, 1, run.len, ncols).getValues();
    copyByHeader_(header, data, getSheet_(base + '_' + run.mk, def), def);
    sh.deleteRows(run.start, run.len);
    moved += run.len;
  }
  return moved;
}

function totalCells_() {
  return ss_().getSheets().reduce(function (a, s) { return a + s.getMaxRows() * s.getMaxColumns(); }, 0);
}

function csvCell_(v){var s=v instanceof Date?fmt_(v.getTime(),'dd-MM-yyyy hh:mm:ss a'):String(v===null||v===undefined?'':v);return '"'+s.replace(/"/g,'""')+'"';}
function exportOldArchives_(deadline){
  if(typeof DriveApp==='undefined' || typeof SpreadsheetApp.create!=='function') return 0;
  var props=props_(), exported=getJson_('ARCHIVE_CSV_FILES',[]), done=0, files=ss_().getSheets();
  files.forEach(function(sh){if(Date.now()>deadline)return;var name=sh.getName(),m=name.match(/^(telemetry|commands|alarms|power_events|feed_events|config_changes|board_health|settings_requests)_(\d{4}-\d{2})$/);if(!m)return;
    var last=sh.getLastRow(),cols=sh.getLastColumn();if(last<2||!cols)return;
    var vals=sh.getRange(1,1,last,cols).getValues(),csv=vals.map(function(row){return row.map(csvCell_).join(',');}).join('\\r\\n');
    var file=DriveApp.createFile(name+'.csv',csv,MimeType.CSV);exported.push({name:name,file_id:file.getId(),created_at:Math.floor(Date.now()/1000)});
    ss_().deleteSheet(sh);done++;
  });
  if(done)setJson_('ARCHIVE_CSV_FILES',exported.slice(-500));
  return done;
}

function dailyMaintenance() {
  var lock = LockService.getScriptLock();
  if (!lock.tryLock(30000)) return;
  try {
    var deadline = Date.now() + 4.5 * 60000, moved = {};
    TAB_ORDER.forEach(function (t) { moved[t] = archiveOld_(t, deadline); });
    var exported=exportOldArchives_(deadline);
    var st = loadState_(), m = loadMail_(), now = Date.now(), cells = totalCells_();
    if (cells > CONFIG.CELL_WARN && now - st.cells_warned > 7 * 86400000) {
      if (sendMail_(m, 'Sheet is nearly full', 'The workbook uses about ' + cells + ' of 10,000,000 cells. Start a new workbook ' +
        '(copy the script) before it fills up; archive tabs can be exported or moved.', false, now)) st.cells_warned = now;
    }
    saveMail_(m); saveState_(st);
    moved._csv_exports=exported;
    return moved;
  } finally { lock.releaseLock(); }
}

// ============================================================================
// Editor-run admin functions (not reachable from the web)
// ============================================================================
function newKey_() { return (Utilities.getUuid() + Utilities.getUuid()).replace(/-/g, ''); }

function setup() {
  try { ss_().setSpreadsheetTimeZone(CLOUD_TZ); } catch (e) { console.error('timezone setup: '+e); }
  TAB_ORDER.forEach(function (t) { liveSheet_(t); });
  liveSheet_('device_state'); liveSheet_('board_details'); liveSheet_('gpio_pins'); liveSheet_('gpio_changes'); settingsCurrentSheet_(); liveSheet_('settings_requests'); liveSheet_('schedule_45d');
  var p = props_(), keys = {}, first = false;
  ['viewer', 'operator', 'admin', 'device'].forEach(function (r) {
    if (!p.getProperty('KEYHASH_' + r.toUpperCase())) {
      keys[r] = newKey_(); p.setProperty('KEYHASH_' + r.toUpperCase(), hashKey_(keys[r])); first = true;
    }
  });
  installTriggers();
  if (first) {
    Logger.log('KEYS (shown once, only hashes are stored). Copy them now, then clear the execution log:');
    Object.keys(keys).forEach(function (r) { Logger.log(r + ': ' + keys[r]); });
  } else Logger.log('Keys already exist. Use rotateKey("device") to replace one.');
  return keys;
}
function rotateKey(role) {
  if (['viewer', 'operator', 'admin', 'device'].indexOf(role) < 0) throw new Error('role?');
  var k = newKey_(); props_().setProperty('KEYHASH_' + role.toUpperCase(), hashKey_(k));
  Logger.log(role + ' key (shown once): ' + k);
  return k;
}
function setRecipients(csv) {
  props_().setProperty('RECIPIENTS', String(csv));
  Logger.log('recipients: ' + recipients_().join(', ') + '  (every mail costs this many of your 100/day)');
}
function installTriggers() {
  ScriptApp.getProjectTriggers().forEach(function (t) {
    var h = t.getHandlerFunction(); if (h === 'watchdog' || h === 'dailyMaintenance') ScriptApp.deleteTrigger(t);
  });
  ScriptApp.newTrigger('watchdog').timeBased().everyMinutes(1).create();
  ScriptApp.newTrigger('dailyMaintenance').timeBased().atHour(3).everyDays(1).create();
}
function testMail() {
  var m = loadMail_(), ok = sendMail_(m, 'test', 'Test mail from the poultry cloud script.', true, Date.now());
  saveMail_(m); Logger.log(ok ? 'sent' : 'NOT sent (no recipients, or budget used)');
}

// ============================================================================
// 45-Day Poultry Growth Schedule (Cloud Admin Managed + Settings Queue Sync)
// ============================================================================
var SCHED_DAYS_ = 45;
var SCHED_TZ_MIN_ = 330; // Asia/Kolkata +05:30

function schedParseDtLocal_(s) {
  if (s === undefined || s === null) return null;
  var str = String(s).trim();
  if (!str) return 0;
  var m = /^(\d{4})-(\d{2})-(\d{2})[T ](\d{2}):(\d{2})$/.exec(str);
  if (!m) return null;
  var y = +m[1], mo = +m[2], da = +m[3], hh = +m[4], mm = +m[5];
  if (y < 1970 || y > 2099 || mo < 1 || mo > 12 || da < 1 || da > 31 || hh > 23 || mm > 59) return null;
  var dt = new Date(Date.UTC(y, mo - 1, da, hh, mm));
  if (dt.getUTCFullYear() !== y || dt.getUTCMonth() !== mo - 1 || dt.getUTCDate() !== da) return null;
  return Math.floor(dt.getTime() / 1000) - SCHED_TZ_MIN_ * 60;
}

function schedFmtDtLocal_(epochSec) {
  if (!epochSec || epochSec <= 0) return '';
  var d = new Date((Number(epochSec) + SCHED_TZ_MIN_ * 60) * 1000);
  var p2 = function (n) { return (n < 10 ? '0' : '') + n; };
  return d.getUTCFullYear() + '-' + p2(d.getUTCMonth() + 1) + '-' + p2(d.getUTCDate()) + 'T' + p2(d.getUTCHours()) + ':' + p2(d.getUTCMinutes());
}

function schedDefaultDay_(dayNum) {
  var fans = [];
  for (var i = 0; i < 16; i++) {
    fans.push({ id: i + 1, installed: i < 4, role: 'TEMP', mode: 'AUTO', group: 0, offset_c: 0 });
  }
  return {
    day: dayNum,
    label: 'Day ' + dayNum,
    production_phase: dayNum <= 14 ? 'brooding' : (dayNum <= 28 ? 'growing' : 'finisher'),
    target_c: 25.0,
    critical_c: 38.0,
    critical_hyst_c: 2.0,
    temp_step_c: 1.0,
    temp_hyst_c: 0.5,
    temp_min_on_s: 30,
    temp_min_off_s: 30,
    temp_start_delay_s: 10,
    temp_rotate: true,
    temp_rotate_s: 0,
    use_age_curve: false,
    fan_count: 4,
    fan_mode: 'temp',
    cycle_on_s: 60,
    cycle_off_s: 240,
    cycle_stagger_s: 5,
    cycle_hot_above_c: 3.0,
    cycle_hot_hyst_c: 1.0,
    cycle_hot_fans: 0,
    fans: fans,
    rh_enable: false,
    rh_high_pct: 70.0,
    rh_hyst_pct: 5.0,
    rh_target_shift_c: 2.0,
    pad_rh_block_enable: false,
    pad_rh_block_pct: 85.0,
    pad_dry_enable: false,
    pad_dry_rh_on_pct: 40.0,
    pad_dry_rh_off_pct: 50.0,
    pad_enable: false,
    pad_hot_enable: true,
    pad_hot_above_c: 3.0,
    pad_hot_hyst_c: 1.0,
    pad_abs_temp_enable: false,
    pad_temp_limit_c: 32.0,
    pad_min_fans: 1,
    pad_airflow_delay_s: 5,
    pad_dry_min_temp_c: 20.0,
    pad_pulse_on_s: 0,
    pad_pulse_off_s: 0,
    sump_debounce_s: 3,
    heater_enable: false,
    heater_on_below_c: 5.0,
    heater_off_below_c: 2.0,
    heater_min_on_s: 10,
    heater_min_off_s: 10,
    heater_max_on_s: 0,
    heater_max_fans: 1,
    fogger_enable: false,
    fogger_on_above_c: 4.0,
    fogger_hyst_c: 1.0,
    fogger_rh_block_enable: true,
    fogger_rh_block_pct: 80.0,
    fogger_pulse_on_s: 20,
    fogger_pulse_off_s: 120,
    rooftop_enable: false,
    rooftop_on_above_c: 2.0,
    rooftop_hyst_c: 1.0,
    rooftop_min_on_s: 30,
    rooftop_min_off_s: 30,
    lights: [],
    ff_enable: true,
    ff_window_s: 600,
    ff_rise_c: 0.5,
    fb_on_s: 180,
    fb_off_s: 120,
    safe_min_c: 5.0,
    safe_max_c: 45.0,
    sensor_lost_s: 60,
    sensor_recover_s: 10,
    sample_interval_s: 60,
    manual_default_s: 14400,
    manual_max_s: 14400,
    alarm_banner: true,
    alarm_sound: true,
    alarm_auto_show: false
  };
}

function schedNormalizeDay_(raw, base, dayNum) {
  var d = JSON.parse(JSON.stringify(base || schedDefaultDay_(dayNum)));
  if (!raw || typeof raw !== 'object' || Array.isArray(raw)) return { err: 'invalid_day_' + dayNum };
  d.day = dayNum;
  if (raw.label !== undefined) d.label = String(raw.label || ('Day ' + dayNum)).replace(/[\u0000-\u001f\u007f]/g, ' ').slice(0, 47);
  if (raw.production_phase !== undefined) {
    var ph = String(raw.production_phase);
    if (['brooding','growing','finisher','layer','breeder'].indexOf(ph) < 0) return { err: 'invalid_phase_day_' + dayNum };
    d.production_phase = ph;
  }
  var numFields = [
    ['target_c', 10, 45], ['critical_c', 15, 60], ['critical_hyst_c', 0, 10], ['temp_step_c', 0.1, 10], ['temp_hyst_c', 0, 10],
    ['temp_min_on_s', 0, 3600], ['temp_min_off_s', 0, 3600], ['temp_start_delay_s', 0, 3600], ['temp_rotate_s', 0, 604800],
    ['fan_count', 1, 16], ['cycle_on_s', 1, 86400], ['cycle_off_s', 1, 86400], ['cycle_stagger_s', 0, 600],
    ['cycle_hot_above_c', 0, 30], ['cycle_hot_hyst_c', 0, 10], ['cycle_hot_fans', 0, 16],
    ['rh_high_pct', 0, 100], ['rh_hyst_pct', 0, 50], ['rh_target_shift_c', 0, 10],
    ['pad_rh_block_pct', 0, 100], ['pad_dry_rh_on_pct', 0, 100], ['pad_dry_rh_off_pct', 0, 100],
    ['pad_hot_above_c', 0, 30], ['pad_hot_hyst_c', 0, 10], ['pad_temp_limit_c', 0, 60],
    ['pad_min_fans', 0, 16], ['pad_airflow_delay_s', 0, 3600], ['pad_dry_min_temp_c', 0, 50],
    ['pad_pulse_on_s', 0, 86400], ['pad_pulse_off_s', 0, 86400], ['sump_debounce_s', 0, 300],
    ['heater_on_below_c', 0.5, 30], ['heater_off_below_c', 0, 29.5], ['heater_min_on_s', 0, 3600],
    ['heater_min_off_s', 0, 3600], ['heater_max_on_s', 0, 86400], ['heater_max_fans', 0, 16],
    ['fogger_on_above_c', 0, 30], ['fogger_hyst_c', 0, 10], ['fogger_rh_block_pct', 0, 100],
    ['fogger_pulse_on_s', 0, 86400], ['fogger_pulse_off_s', 0, 86400],
    ['rooftop_on_above_c', 0, 30], ['rooftop_hyst_c', 0, 10], ['rooftop_min_on_s', 0, 3600], ['rooftop_min_off_s', 0, 3600],
    ['ff_window_s', 10, 7200], ['ff_rise_c', 0.1, 20], ['fb_on_s', 1, 3600], ['fb_off_s', 1, 3600],
    ['safe_min_c', -10, 40], ['safe_max_c', 15, 70], ['sensor_lost_s', 5, 3600], ['sensor_recover_s', 1, 600],
    ['sample_interval_s', 5, 3600], ['manual_default_s', 60, 604800], ['manual_max_s', 60, 604800]
  ];
  for (var i = 0; i < numFields.length; i++) {
    var k = numFields[i][0], mn = numFields[i][1], mx = numFields[i][2];
    if (raw[k] !== undefined) {
      var v = Number(raw[k]);
      if (!isFinite(v) || v < mn || v > mx) return { err: 'out_of_range:' + k + ':day_' + dayNum };
      d[k] = v;
    }
  }
  ['temp_rotate','use_age_curve','rh_enable','pad_rh_block_enable','pad_dry_enable','pad_enable','pad_hot_enable',
   'pad_abs_temp_enable','heater_enable','fogger_enable','fogger_rh_block_enable','rooftop_enable','ff_enable',
   'alarm_banner','alarm_sound','alarm_auto_show'].forEach(function (bk) {
    if (raw[bk] !== undefined) d[bk] = !!raw[bk];
  });
  if (raw.fan_mode !== undefined) {
    var fm = String(raw.fan_mode);
    if (['temp','cycle','hybrid'].indexOf(fm) < 0) return { err: 'invalid_fan_mode_day_' + dayNum };
    d.fan_mode = fm;
  }
  if (raw.fans !== undefined) {
    if (!Array.isArray(raw.fans)) return { err: 'invalid_fans_day_' + dayNum };
    d.fans = [];
    for (var fi = 0; fi < 16; fi++) {
      var rf = raw.fans[fi] || { id: fi + 1, installed: fi < d.fan_count, role: 'TEMP', mode: 'AUTO', group: 0, offset_c: 0 };
      var fmode = String(rf.mode || 'AUTO');
      if (['AUTO','MANUAL_ON','MANUAL_OFF'].indexOf(fmode) < 0) fmode = 'AUTO';
      var frole = String(rf.role || 'TEMP') === 'CYCLE' ? 'CYCLE' : 'TEMP';
      d.fans.push({
        id: fi + 1,
        installed: !!rf.installed,
        role: frole,
        mode: fmode,
        group: Math.max(0, Math.min(4, Math.floor(Number(rf.group) || 0))),
        offset_c: Math.max(-5, Math.min(5, Number(rf.offset_c) || 0))
      });
    }
  }
  if (raw.lights !== undefined) {
    if (!Array.isArray(raw.lights)) return { err: 'invalid_lights_day_' + dayNum };
    d.lights = raw.lights.slice(0, 4).map(function (w) {
      return {
        on_min: Math.max(0, Math.min(1439, Math.floor(Number(w && w.on_min) || 0))),
        off_min: Math.max(0, Math.min(1439, Math.floor(Number(w && w.off_min) || 0)))
      };
    });
  }
  if (d.critical_c <= d.target_c) return { err: 'critical_must_exceed_target_day_' + dayNum };
  if (d.heater_off_below_c >= d.heater_on_below_c) return { err: 'heater_off_must_be_lt_on_day_' + dayNum };
  if (d.safe_max_c <= d.safe_min_c) return { err: 'safe_max_must_exceed_min_day_' + dayNum };
  return { day: d };
}

function schedDefaultMeta_() {
  return {
    version: 1,
    configured: false,
    mode: 'auto',
    status: 'NOT_STARTED',
    auto_armed: false,
    placement_datetime: '',
    placement_epoch: 0,
    manual_start_day: 1,
    start_epoch: 0,
    anchor_day: 1,
    anchor_epoch: 0,
    paused_at: 0,
    paused_accum_s: 0,
    active_day: 0,
    last_applied_day: 0,
    last_applied_ts: 0,
    last_saved_ts: 0,
    next_event_seq: 1,
    events: []
  };
}

function schedLoad_() {
  var sh = liveSheet_('schedule_45d');
  var meta = schedDefaultMeta_(), days = [];
  for (var i = 1; i <= SCHED_DAYS_; i++) days.push(schedDefaultDay_(i));
  if (!sh || sh.getLastRow() < 2) return { meta: meta, days: days };
  var n = Math.min(sh.getLastRow() - 1, 46);
  var vals = sh.getRange(2, 1, n, 4).getValues();
  for (var r = 0; r < vals.length; r++) {
    var dk = Number(vals[r][0]), js = String(vals[r][3] || '');
    if (!js) continue;
    try {
      var obj = JSON.parse(js);
      if (dk === 0 && obj && typeof obj === 'object') {
        for (var k in meta) if (k in obj) meta[k] = obj[k];
      } else if (dk >= 1 && dk <= SCHED_DAYS_ && obj && typeof obj === 'object') {
        obj.day = dk;
        days[dk - 1] = obj;
      }
    } catch (e) {}
  }
  return { meta: meta, days: days };
}

function schedSave_(meta, days, nowMs) {
  var sh = liveSheet_('schedule_45d');
  var dt = new Date(nowMs), ist = fmt_(nowMs, 'dd-MM-yyyy hh:mm:ss a');
  var rows = [[0, dt, ist, JSON.stringify(meta)]];
  for (var i = 0; i < SCHED_DAYS_; i++) {
    rows.push([i + 1, dt, ist, JSON.stringify(days[i])]);
  }
  sh.getRange(2, 1, rows.length, 4).setValues(rows);
}

function schedAddEvent_(meta, nowSec, dayNum, code, actor, text) {
  if (!Array.isArray(meta.events)) meta.events = [];
  meta.events.push({
    seq: meta.next_event_seq++,
    ts: nowSec,
    day: Number(dayNum || 0),
    code: String(code || 'SCHED'),
    actor: String(actor || 'CLOUD_ADMIN'),
    text: String(text || '').slice(0, 160)
  });
  if (meta.events.length > 40) meta.events = meta.events.slice(-40);
}

function schedComputeRuntime_(meta, nowSec) {
  var calcDay = 0, secNext = null, shouldComplete = false, shouldStartAuto = false;
  if (meta.auto_armed && meta.placement_epoch > 0) {
    if (nowSec < meta.placement_epoch) {
      calcDay = 0;
      secNext = Math.max(0, meta.placement_epoch - nowSec);
    } else {
      shouldStartAuto = true;
      calcDay = 1 + Math.floor((nowSec - meta.placement_epoch) / 86400);
      if (calcDay > SCHED_DAYS_) { calcDay = SCHED_DAYS_; shouldComplete = true; secNext = null; }
      else secNext = Math.max(0, meta.placement_epoch + calcDay * 86400 - nowSec);
    }
  } else if (meta.status === 'RUNNING' && meta.anchor_epoch > 0) {
    var effElapsed = Math.max(0, (nowSec - meta.anchor_epoch) - (meta.paused_accum_s || 0));
    var anchorDay = meta.anchor_day >= 1 ? meta.anchor_day : 1;
    calcDay = anchorDay + Math.floor(effElapsed / 86400);
    if (calcDay > SCHED_DAYS_) { calcDay = SCHED_DAYS_; shouldComplete = true; secNext = null; }
    else {
      var nextAt = meta.anchor_epoch + (meta.paused_accum_s || 0) + (calcDay - anchorDay + 1) * 86400;
      secNext = Math.max(0, nextAt - nowSec);
    }
  } else if (meta.status === 'PAUSED') {
    calcDay = meta.active_day || 0;
    secNext = null;
  }
  return { calc_day: calcDay, seconds_until_next_day: secNext, should_complete: shouldComplete, should_start_auto: shouldStartAuto };
}

function schedApplyDayToCloud_(d, role, nowMs) {
  if (!d) return false;
  var cur = readSettingsCurrent_();
  var doc = cur.settings && typeof cur.settings === 'object' ? JSON.parse(JSON.stringify(cur.settings)) : {};
  doc.temp = Object.assign({}, doc.temp || {}, {
    target_c: d.target_c,
    step_c: d.temp_step_c,
    hysteresis_c: d.temp_hyst_c,
    min_on_s: d.temp_min_on_s,
    min_off_s: d.temp_min_off_s,
    start_delay_s: d.temp_start_delay_s,
    rotate: !!d.temp_rotate,
    rh_influence: { on: !!d.rh_enable, above_pct: d.rh_high_pct, shift_c: d.rh_target_shift_c }
  });
  doc.cycle = {
    x_on_min: Math.max(1, Math.round(Number(d.cycle_on_s || 60) / 60)),
    y_off_min: Math.max(1, Math.round(Number(d.cycle_off_s || 240) / 60)),
    stagger_s: Number(d.cycle_stagger_s || 5),
    hot_override_above_c: Number(d.cycle_hot_above_c || 3)
  };
  doc.humidity = {
    pad_rh_block: d.pad_rh_block_enable ? Number(d.pad_rh_block_pct) : 100,
    rh_low_limit: d.pad_dry_enable ? Number(d.pad_dry_rh_on_pct) : 0
  };
  doc.pad = {
    temp_limit_c: d.pad_abs_temp_enable ? Number(d.pad_temp_limit_c) : 50,
    min_temp_c: Number(d.pad_dry_min_temp_c || 20),
    delay_min: Math.round(Number(d.pad_airflow_delay_s || 0) / 60),
    pulse_on_min: Math.round(Number(d.pad_pulse_on_s || 0) / 60),
    pulse_off_min: Math.round(Number(d.pad_pulse_off_s || 0) / 60)
  };
  doc.fogger = {
    enable: !!d.fogger_enable, on_above_c: d.fogger_on_above_c, hyst_c: d.fogger_hyst_c,
    rh_block_enable: !!d.fogger_rh_block_enable, rh_block_pct: d.fogger_rh_block_pct,
    pulse_on_s: d.fogger_pulse_on_s, pulse_off_s: d.fogger_pulse_off_s
  };
  doc.rooftop = {
    enable: !!d.rooftop_enable, on_above_c: d.rooftop_on_above_c, hyst_c: d.rooftop_hyst_c,
    min_on_s: d.rooftop_min_on_s, min_off_s: d.rooftop_min_off_s
  };
  doc.heater = {
    enable: !!d.heater_enable, on_offset_c: d.heater_on_below_c, off_offset_c: d.heater_off_below_c,
    min_on_s: d.heater_min_on_s, min_off_s: d.heater_min_off_s, max_on_s: d.heater_max_on_s
  };
  doc.lights = {
    program: (d.lights || []).slice(0, 4).map(function (w) {
      return { from_day: 0, on_h: Number((w.on_min / 60).toFixed(4)), off_h: Number((w.off_min / 60).toFixed(4)) };
    })
  };
  doc.limits = Object.assign({}, doc.limits || {}, {
    critical_temp_c: d.critical_c, safe_min_c: d.safe_min_c, safe_max_c: d.safe_max_c, sensor_lost_s: d.sensor_lost_s
  });
  doc.fans = (d.fans || []).slice(0, 16);
  var nextVer = Math.max(Number(cur.version || 0), 0) + 1;
  var reqId = 'V' + nextVer;
  var exp = nowMs + CONFIG.SETTING_TTL_S * 1000;
  var jsonDoc = JSON.stringify(doc);
  if (cur.version >= 1) {
    appendObjs_(liveSheet_('settings_requests'), TABS.settings_requests, [{
      id: reqId, queued_at: new Date(nowMs), queued_at_ist: fmt_(nowMs, 'dd-MM-yyyy hh:mm:ss a'),
      queued_by: role || 'admin', source: 'schedule_45d', version: nextVer, base_version: cur.version,
      settings_json: jsonDoc, status: 'queued', delivered_at: '', applied_at_board: '', applied_recv: '', result: '', expires_at: new Date(exp)
    }]);
    appendObjs_(liveSheet_('config_changes'), TABS.config_changes, [{
      id: reqId, requested_at: new Date(nowMs), requested_by: role || 'admin', who: 'schedule_45d:Day ' + d.day,
      key: 'schedule_45d_day_' + d.day, value: 'v' + nextVer, status: 'queued', delivered_at: '', applied_at_board: '',
      applied_recv: '', result: '', expires_at: new Date(exp), source: 'schedule_45d', requested_at_ist: fmt_(nowMs, 'dd-MM-yyyy hh:mm:ss a')
    }]);
  }
  settingsCurrentSheet_().getRange(2, 1, 1, 7).setValues([[
    nextVer, cur.applied_version || 0, new Date(nowMs), fmt_(nowMs, 'dd-MM-yyyy hh:mm:ss a'),
    'schedule_45d', jsonDoc, cur.version >= 1 ? reqId : ''
  ]]);
  invalidateStatusCache_();
  return true;
}

function schedTickCloud_(nowMs, cached) {
  var st = cached || schedLoad_();
  var meta = st.meta, days = st.days, nowSec = Math.floor(nowMs / 1000);
  var rt = schedComputeRuntime_(meta, nowSec), dirty = false;
  if (rt.should_start_auto) {
    meta.status = rt.should_complete ? 'COMPLETED' : 'RUNNING';
    meta.auto_armed = false;
    meta.start_epoch = meta.placement_epoch;
    meta.anchor_day = 1;
    meta.anchor_epoch = meta.placement_epoch;
    meta.paused_at = 0;
    meta.paused_accum_s = 0;
    meta.active_day = rt.calc_day;
    schedAddEvent_(meta, nowSec, rt.calc_day, 'SCHED_STARTED_AUTO', 'CLOUD_TIMER', 'Placement time reached — auto-started Day ' + rt.calc_day);
    schedApplyDayToCloud_(days[rt.calc_day - 1], 'admin', nowMs);
    meta.last_applied_day = rt.calc_day;
    meta.last_applied_ts = nowSec;
    if (rt.should_complete) schedAddEvent_(meta, nowSec, SCHED_DAYS_, 'SCHED_COMPLETED', 'CLOUD_TIMER', '45-day schedule completed');
    dirty = true;
  } else if (meta.status === 'RUNNING') {
    if (rt.should_complete) {
      if (meta.last_applied_day !== SCHED_DAYS_) {
        schedApplyDayToCloud_(days[SCHED_DAYS_ - 1], 'admin', nowMs);
        meta.last_applied_day = SCHED_DAYS_;
        meta.last_applied_ts = nowSec;
      }
      meta.status = 'COMPLETED';
      meta.active_day = SCHED_DAYS_;
      schedAddEvent_(meta, nowSec, SCHED_DAYS_, 'SCHED_COMPLETED', 'CLOUD_TIMER', '45-day schedule completed');
      dirty = true;
    } else if (rt.calc_day >= 1 && rt.calc_day <= SCHED_DAYS_ && (rt.calc_day !== meta.active_day || meta.last_applied_day !== rt.calc_day)) {
      if (rt.calc_day !== meta.active_day) {
        schedAddEvent_(meta, nowSec, rt.calc_day, 'SCHED_DAY_AUTO_ADVANCE', 'CLOUD_TIMER',
          'Auto-advanced to Day ' + rt.calc_day + ' (' + days[rt.calc_day - 1].production_phase + ', ' + days[rt.calc_day - 1].target_c + ' C)');
      }
      meta.active_day = rt.calc_day;
      schedApplyDayToCloud_(days[rt.calc_day - 1], 'admin', nowMs);
      meta.last_applied_day = rt.calc_day;
      meta.last_applied_ts = nowSec;
      dirty = true;
    }
  }
  if (dirty) schedSave_(meta, days, nowMs);
  return { meta: meta, days: days, rt: schedComputeRuntime_(meta, nowSec) };
}

function schedBuildReply_(st, includeDays, nowSec) {
  var meta = st.meta, days = st.days;
  var rt = schedComputeRuntime_(meta, nowSec);
  var ad = meta.active_day >= 1 && meta.active_day <= SCHED_DAYS_ ? days[meta.active_day - 1] : null;
  var ndNum = meta.active_day >= 1 && meta.active_day < SCHED_DAYS_ ? meta.active_day + 1 : (meta.active_day === 0 ? 1 : 0);
  var nd = ndNum ? days[ndNum - 1] : null;
  var pct = meta.status === 'COMPLETED' ? 100 : (meta.active_day >= 1 ? Number(((meta.active_day * 100) / SCHED_DAYS_).toFixed(1)) : 0);
  var cur = readSettingsCurrent_().settings || {};
  var ovrItems = [];
  if (ad && meta.status !== 'NOT_STARTED' && cur.temp && Number(cur.temp.target_c) !== Number(ad.target_c)) {
    ovrItems.push({ layer: 'settings', field: 'target_c', label: 'Target Temp', planned: ad.target_c + ' C', actual: cur.temp.target_c + ' C' });
  }
  var out = {
    ok: true,
    origin: 'cloud_sheet',
    version: Number(meta.version || 1),
    configured: !!meta.configured,
    mode: meta.mode || 'auto',
    status: meta.status || 'NOT_STARTED',
    auto_armed: !!meta.auto_armed,
    placement_datetime: meta.placement_datetime || '',
    placement_epoch: Number(meta.placement_epoch || 0),
    manual_start_day: Number(meta.manual_start_day || 1),
    start_epoch: Number(meta.start_epoch || 0),
    start_datetime: meta.start_epoch > 0 ? schedFmtDtLocal_(meta.start_epoch) : (meta.placement_datetime || ''),
    anchor_day: Number(meta.anchor_day || 1),
    anchor_epoch: Number(meta.anchor_epoch || 0),
    paused_at: Number(meta.paused_at || 0),
    paused_accum_s: Number(meta.paused_accum_s || 0),
    current_day: Number(meta.active_day || 0),
    total_days: SCHED_DAYS_,
    last_applied_day: Number(meta.last_applied_day || 0),
    last_applied_ts: Number(meta.last_applied_ts || 0),
    last_saved_ts: Number(meta.last_saved_ts || 0),
    board_now: nowSec,
    tz_offset_min: SCHED_TZ_MIN_,
    seconds_until_next_day: rt.seconds_until_next_day,
    progress_pct: pct,
    active_profile: ad ? {
      day: ad.day, label: ad.label, production_phase: ad.production_phase, target_c: ad.target_c,
      critical_c: ad.critical_c, fan_count: ad.fan_count, fan_mode: ad.fan_mode, pad_enable: ad.pad_enable,
      fogger_enable: ad.fogger_enable, rooftop_enable: ad.rooftop_enable, heater_enable: ad.heater_enable,
      rh_enable: ad.rh_enable, light_count: (ad.lights || []).length
    } : null,
    next_day_preview: nd ? {
      day: nd.day, label: nd.label, production_phase: nd.production_phase, target_c: nd.target_c,
      critical_c: nd.critical_c, fan_count: nd.fan_count, fan_mode: nd.fan_mode, cycle_on_s: nd.cycle_on_s,
      cycle_off_s: nd.cycle_off_s, rh_enable: nd.rh_enable, rh_high_pct: nd.rh_high_pct,
      pad_enable: nd.pad_enable, fogger_enable: nd.fogger_enable, rooftop_enable: nd.rooftop_enable,
      heater_enable: nd.heater_enable, light_count: (nd.lights || []).length
    } : null,
    overrides: { active: ovrItems.length > 0, count: ovrItems.length, items: ovrItems },
    events: (meta.events || []).slice().reverse()
  };
  if (includeDays) out.days = days;
  return out;
}

function hScheduleGet_(req) {
  var nowMs = Date.now(), nowSec = Math.floor(nowMs / 1000);
  var st = schedTickCloud_(nowMs);
  return schedBuildReply_(st, req && req.include_days !== false, nowSec);
}

function hSchedulePut_(req, role) {
  var nowMs = Date.now(), nowSec = Math.floor(nowMs / 1000);
  var st = schedLoad_(), meta = st.meta, days = st.days;
  if (req.base_version !== undefined && Number(req.base_version) !== Number(meta.version)) {
    return { ok: false, error: 'version_conflict', version: meta.version };
  }
  if (meta.configured && !req.confirm_overwrite) {
    return { ok: false, error: 'confirm_required' };
  }
  if (req.mode !== undefined) {
    if (req.mode !== 'auto' && req.mode !== 'manual') return { ok: false, error: 'invalid_mode' };
    meta.mode = req.mode;
  }
  if (req.placement_datetime !== undefined) {
    var pe = schedParseDtLocal_(req.placement_datetime);
    if (pe === null) return { ok: false, error: 'invalid_datetime' };
    meta.placement_datetime = String(req.placement_datetime || '').trim();
    meta.placement_epoch = pe;
  }
  if (req.manual_start_day !== undefined) {
    var msd = Math.floor(Number(req.manual_start_day));
    if (!isFinite(msd) || msd < 1 || msd > SCHED_DAYS_) return { ok: false, error: 'invalid_day' };
    meta.manual_start_day = msd;
  }
  if (!Array.isArray(req.days) || req.days.length !== SCHED_DAYS_) return { ok: false, error: 'days_must_be_45' };
  var nextDays = [];
  for (var i = 0; i < SCHED_DAYS_; i++) {
    var nr = schedNormalizeDay_(req.days[i], days[i], i + 1);
    if (nr.err) return { ok: false, error: nr.err };
    nextDays.push(nr.day);
  }
  days = nextDays;
  meta.configured = true;
  meta.version = Number(meta.version || 1) + 1;
  meta.last_saved_ts = nowSec;
  schedAddEvent_(meta, nowSec, meta.active_day || 0, 'SCHED_SAVED', 'CLOUD_ADMIN:' + role, 'Saved 45-Day Farm Schedule in Cloud Admin');
  schedSave_(meta, days, nowMs);
  return schedBuildReply_({ meta: meta, days: days }, false, nowSec);
}

function hScheduleAction_(req, role) {
  var op = String(req.op || '');
  var nowMs = Date.now(), nowSec = Math.floor(nowMs / 1000);
  var st = schedLoad_(), meta = st.meta, days = st.days;
  if (op === 'start') {
    if ((meta.status === 'RUNNING' || meta.status === 'PAUSED') && !req.confirm) return { ok: false, error: 'confirm_required' };
    var mode = req.mode || meta.mode || 'auto';
    if (mode !== 'auto' && mode !== 'manual') return { ok: false, error: 'invalid_mode' };
    var pDt = req.placement_datetime !== undefined ? String(req.placement_datetime || '').trim() : meta.placement_datetime;
    var pEp = req.placement_datetime !== undefined ? schedParseDtLocal_(pDt) : meta.placement_epoch;
    if (pEp === null) return { ok: false, error: 'invalid_datetime' };
    var sDay = req.start_day !== undefined ? Math.floor(Number(req.start_day)) : meta.manual_start_day;
    if (!isFinite(sDay) || sDay < 1 || sDay > SCHED_DAYS_) return { ok: false, error: 'invalid_day' };
    if (mode === 'auto' && !(pEp > 0)) return { ok: false, error: 'placement_required' };
    meta.mode = mode;
    meta.placement_datetime = pDt;
    meta.placement_epoch = pEp;
    meta.manual_start_day = sDay;
    meta.paused_at = 0;
    meta.paused_accum_s = 0;
    meta.configured = true;
    if (mode === 'auto') {
      if (nowSec < pEp) {
        meta.status = 'NOT_STARTED';
        meta.auto_armed = true;
        meta.active_day = 0;
        meta.start_epoch = pEp;
        meta.anchor_day = 1;
        meta.anchor_epoch = pEp;
        schedAddEvent_(meta, nowSec, 0, 'SCHED_ARMED_AUTO', 'CLOUD_ADMIN:' + role, 'Armed placement schedule (waiting for placement time)');
      } else {
        var cDay = 1 + Math.floor((nowSec - pEp) / 86400);
        meta.auto_armed = false;
        meta.start_epoch = pEp;
        meta.anchor_day = 1;
        meta.anchor_epoch = pEp;
        if (cDay > SCHED_DAYS_) { cDay = SCHED_DAYS_; meta.status = 'COMPLETED'; } else { meta.status = 'RUNNING'; }
        meta.active_day = cDay;
        schedApplyDayToCloud_(days[cDay - 1], role, nowMs);
        meta.last_applied_day = cDay;
        meta.last_applied_ts = nowSec;
        schedAddEvent_(meta, nowSec, cDay, 'SCHED_STARTED_AUTO', 'CLOUD_ADMIN:' + role, 'Started automatic placement schedule at Day ' + cDay);
      }
    } else {
      meta.auto_armed = false;
      meta.status = 'RUNNING';
      meta.start_epoch = nowSec;
      meta.anchor_day = sDay;
      meta.anchor_epoch = nowSec;
      meta.active_day = sDay;
      schedApplyDayToCloud_(days[sDay - 1], role, nowMs);
      meta.last_applied_day = sDay;
      meta.last_applied_ts = nowSec;
      schedAddEvent_(meta, nowSec, sDay, 'SCHED_STARTED_MANUAL', 'CLOUD_ADMIN:' + role, 'Manual schedule started at Day ' + sDay);
    }
  } else if (op === 'pause') {
    if (meta.status !== 'RUNNING') return { ok: false, error: 'not_running' };
    meta.status = 'PAUSED';
    meta.paused_at = nowSec;
    schedAddEvent_(meta, nowSec, meta.active_day, 'SCHED_PAUSED', 'CLOUD_ADMIN:' + role, 'Schedule paused (active day settings retained)');
  } else if (op === 'resume') {
    if (meta.status !== 'PAUSED') return { ok: false, error: 'not_paused' };
    if (meta.paused_at > 0 && nowSec > meta.paused_at) meta.paused_accum_s += (nowSec - meta.paused_at);
    meta.paused_at = 0;
    meta.status = 'RUNNING';
    schedAddEvent_(meta, nowSec, meta.active_day, 'SCHED_RESUMED', 'CLOUD_ADMIN:' + role, 'Schedule resumed by Cloud Admin');
  } else if (op === 'cancel') {
    if (!req.confirm) return { ok: false, error: 'confirm_required' };
    meta.status = 'NOT_STARTED';
    meta.auto_armed = false;
    meta.active_day = 0;
    meta.paused_at = 0;
    meta.paused_accum_s = 0;
    schedAddEvent_(meta, nowSec, 0, 'SCHED_CANCELLED', 'CLOUD_ADMIN:' + role, 'Schedule cancelled (45-day template preserved)');
  } else if (op === 'set_day') {
    var td = Math.floor(Number(req.day));
    if (!isFinite(td) || td < 1 || td > SCHED_DAYS_) return { ok: false, error: 'invalid_day' };
    if (!req.confirm) return { ok: false, error: 'confirm_required' };
    var prev = meta.active_day;
    if (meta.status !== 'RUNNING' && meta.status !== 'PAUSED') {
      meta.status = 'RUNNING';
      meta.start_epoch = nowSec;
    }
    meta.auto_armed = false;
    meta.anchor_day = td;
    meta.anchor_epoch = nowSec;
    meta.paused_accum_s = 0;
    if (meta.status === 'PAUSED') meta.paused_at = nowSec;
    meta.active_day = td;
    schedApplyDayToCloud_(days[td - 1], role, nowMs);
    meta.last_applied_day = td;
    meta.last_applied_ts = nowSec;
    schedAddEvent_(meta, nowSec, td, 'SCHED_DAY_MANUAL_SET', 'CLOUD_ADMIN:' + role, 'Manual day correction from Day ' + prev + ' to Day ' + td);
  } else if (op === 'restore') {
    var rDay = meta.active_day;
    if (rDay < 1 || rDay > SCHED_DAYS_) return { ok: false, error: 'no_active_day' };
    schedApplyDayToCloud_(days[rDay - 1], role, nowMs);
    meta.last_applied_day = rDay;
    meta.last_applied_ts = nowSec;
    schedAddEvent_(meta, nowSec, rDay, 'SCHED_RESTORED', 'CLOUD_ADMIN:' + role, 'Restored Day ' + rDay + ' planned settings');
  } else {
    return { ok: false, error: 'unknown_schedule_op' };
  }
  meta.version = Number(meta.version || 1) + 1;
  schedSave_(meta, days, nowMs);
  return schedBuildReply_(schedTickCloud_(nowMs, { meta: meta, days: days }), false, nowSec);
}
