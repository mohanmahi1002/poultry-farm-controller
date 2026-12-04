import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const codeGsPath = path.join(__dirname, 'code.gs');
const dashboardPath = path.join(__dirname, 'Dashboard.html');
const codeText = fs.readFileSync(codeGsPath, 'utf8');

const sheets = {};
function makeSheet(name, headers) {
  const rows = headers ? [headers] : [];
  return {
    name,
    rows,
    getLastRow() { return rows.length; },
    getMaxRows() { return Math.max(rows.length, 200); },
    insertRowsAfter() {},
    getLastColumn() { return rows[0] ? rows[0].length : 0; },
    getRange(r, c, nr = 1, nc = 1) {
      return {
        getValues() {
          const out = [];
          for (let i = 0; i < nr; i++) {
            const rr = rows[r - 1 + i] || [];
            const line = [];
            for (let j = 0; j < nc; j++) line.push(rr[c - 1 + j] === undefined ? '' : rr[c - 1 + j]);
            out.push(line);
          }
          return out;
        },
        setValues(vals) {
          for (let i = 0; i < vals.length; i++) {
            if (!rows[r - 1 + i]) rows[r - 1 + i] = [];
            for (let j = 0; j < vals[i].length; j++) rows[r - 1 + i][c - 1 + j] = vals[i][j];
          }
        },
        setValue(v) {
          if (!rows[r - 1]) rows[r - 1] = [];
          rows[r - 1][c - 1] = v;
        },
        setFrozenRows() {}
      };
    }
  };
}

const propsStore = { state_v8: JSON.stringify({ cmd_seq: 10, set_seq: 1 }) };
const ctx = {
  console,
  Date,
  Math,
  JSON,
  Object,
  Array,
  String,
  Number,
  Boolean,
  RegExp,
  isFinite,
  parseInt,
  parseFloat,
  PropertiesService: {
    getScriptProperties() {
      return {
        getProperty(k) { return propsStore[k] ?? null; },
        setProperty(k, v) { propsStore[k] = String(v); },
        deleteProperty(k) { delete propsStore[k]; }
      };
    }
  },
  SpreadsheetApp: {
    getActive() {
      return {
        getSheetByName(n) { return sheets[n] || null; },
        insertSheet(n) { sheets[n] = makeSheet(n, []); return sheets[n]; }
      };
    }
  },
  Utilities: {
    formatDate(d) { return new Date(d).toISOString(); },
    computeDigest() { return [1, 2, 3, 4]; }
  },
  ContentService: {
    MimeType: { TEXT: 'text/plain', JSON: 'application/json' },
    createTextOutput(txt) {
      return {
        text: txt,
        setMimeType(mt) { this.mimeType = mt; return this; }
      };
    }
  },
  HtmlService: {
    XFrameOptionsMode: { ALLOWALL: 'ALLOWALL' },
    createTemplateFromFile(name) {
      return {
        name,
        evaluate() {
          return {
            title: '',
            setTitle(t) { this.title = t; return this; },
            setXFrameOptionsMode(m) { this.xframe = m; return this; }
          };
        }
      };
    }
  }
};

vm.createContext(ctx);
vm.runInContext(codeText, ctx, { filename: 'code.gs' });

Object.keys(ctx.TABS).forEach((k) => {
  const name = 'live_' + k;
  const def = ctx.TABS[k];
  const hdrs = Array.isArray(def) ? def.slice() : (Array.isArray(def && def.fixed) ? def.fixed.slice() : ['id']);
  sheets[name] = makeSheet(name, hdrs);
});
ctx.liveSheet_ = (k) => sheets['live_' + k];

let passed = 0;
function check(name, fn) { fn(); console.log('PASS ' + name); passed++; }

check('doGet bare healthcheck preserves plain text version response', () => {
  const res = ctx.doGet();
  assert.equal(res.text, 'poultry cloud 9.1.0 ok');
});

check('doGet(?ui=1) evaluates staged Dashboard.html template', () => {
  const res = ctx.doGet({ parameter: { ui: '1' } });
  assert.equal(res.title, 'Poultry Cloud HMI — Farm Controller');
  assert.equal(res.xframe, 'ALLOWALL');
  assert.ok(fs.existsSync(dashboardPath), 'Dashboard.html must exist');
  const html = fs.readFileSync(dashboardPath, 'utf8');
  assert.ok(html.includes('ScriptApp.getService().getUrl()'), 'Dashboard.html binds dynamic service URL');
  assert.ok(html.includes('Feeding System (6)'), 'Dashboard.html includes Feeding System (6)');
  assert.ok(html.includes('General Purpose (5)'), 'Dashboard.html includes General Purpose (5)');
});

check('COMMANDS supports 5 feeder lines + main_feeder, 5 GP outputs, fogger, rooftop and removes generator control', () => {
  assert.ok(ctx.COMMANDS.set_fogger_mode);
  assert.ok(ctx.COMMANDS.set_rooftop_mode);
  assert.ok(ctx.COMMANDS.set_gp);
  assert.equal(ctx.COMMANDS.gen_start, undefined);
  assert.equal(ctx.COMMANDS.gen_stop, undefined);
  assert.equal(ctx.COMMANDS.reset_power, undefined);

  const ok5 = ctx.hCommand_({ cmd: 'set_feeder', channel: 'feed_line5', value: 'ON' }, 'operator');
  assert.equal(ok5.ok, true);
  assert.equal(ok5.status, 'queued');

  const bad6 = ctx.hCommand_({ cmd: 'set_feeder', channel: 'feed_line6', value: 'ON' }, 'operator');
  assert.equal(bad6.ok, false);

  const gpOk = ctx.hCommand_({ cmd: 'set_gp', channel: 'gp1', value: 'ON' }, 'operator');
  assert.equal(gpOk.ok, true);
  assert.equal(gpOk.status, 'queued');

  const gpBad = ctx.hCommand_({ cmd: 'set_gp', channel: 'gp6', value: 'ON' }, 'operator');
  assert.equal(gpBad.ok, false);

  const fog = ctx.hCommand_({ cmd: 'set_fogger_mode', value: 'ON' }, 'operator');
  assert.equal(fog.ok, true);

  const roof = ctx.hCommand_({ cmd: 'set_rooftop_mode', value: 'AUTO' }, 'operator');
  assert.equal(roof.ok, true);

  const genRm = ctx.hCommand_({ cmd: 'gen_start' }, 'admin');
  assert.equal(genRm.ok, false);
  assert.equal(genRm.err, 'power_control_removed');
});

check('validateSettingsDoc_ accepts fogger, rooftop, 4 sensors (RS485 + SHT30), 6 feeders, 5 GP and rejects legacy/invalid entries', () => {
  const validDoc = {
    flock_start_date: '2026-12-01',
    fogger: { enable: true, on_above_c: 4, hyst_c: 1, rh_block_enable: true, rh_block_pct: 80, pulse_on_s: 20, pulse_off_s: 120 },
    rooftop: { enable: true, on_above_c: 2, hyst_c: 1, min_on_s: 30, min_off_s: 30 },
    sensors: [
      { id: 'sensor1', name: 'Entrance', installed: false, include_in_avg: false, slave_addr: 1 },
      { id: 'sensor2', name: 'Middle', installed: false, include_in_avg: false, slave_addr: 2 },
      { id: 'sensor3', name: 'Rear', installed: false, include_in_avg: false, slave_addr: 3 },
      { id: 'sensor4', name: 'Middle (I2C SHT30)', installed: true, include_in_avg: true, slave_addr: 68 }
    ],
    feeders: [
      { id: 'main_feeder', installed: true },
      { id: 'feed_line1', installed: true },
      { id: 'feed_line5', installed: false }
    ],
    gp: [
      { id: 'gp1', name: 'Auger Aux', note: 'East bay', mode: 'manual', manual_on: true, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] }
    ]
  };
  assert.equal(ctx.validateSettingsDoc_(validDoc), null);
  assert.ok(ctx.validateSettingsDoc_({ power: { engine_stop_mode: 'amf' } }).startsWith('unknown_settings_key'));
  assert.ok(ctx.validateSettingsDoc_({ feed: { schedule: [] } }).startsWith('unknown_settings_key'));
  assert.match(ctx.validateSettingsDoc_({
    sensors: [
      { id: 'sensor1', installed: true, include_in_avg: true, slave_addr: 2 },
      { id: 'sensor2', installed: true, include_in_avg: true, slave_addr: 2 }
    ]
  }), /duplicate_sensor_slave_addr/);
  assert.match(ctx.validateSettingsDoc_({
    feeders: [{ id: 'feed_line6', installed: true }]
  }), /invalid_feeder_1/);
  assert.match(ctx.validateSettingsDoc_({
    gp: [{ id: 'gp6', mode: 'off' }]
  }), /invalid_gp_1/);
});

check('nativeSettingsToContract_ converts daemon flat fogger/rooftop/4-sensors/6-feeders/5-gp cleanly', () => {
  const out = ctx.nativeSettingsToContract_({
    cycle_on_s: 60, cycle_off_s: 240, target_c: 28,
    fogger_enable: true, fogger_on_above_c: 4.5, fogger_rh_block_pct: 82,
    rooftop_enable: true, rooftop_on_above_c: 2.5,
    sensors: [
      { id: 'sensor1', installed: true, include_in_avg: false, slave_addr: 11 },
      { id: 'sensor4', name: 'Middle (I2C SHT30)', installed: true, include_in_avg: true, slave_addr: 68 }
    ],
    feeders: [{ id: 'main_feeder', installed: true }, { id: 'feed_line5', installed: false }],
    gp: [{ id: 'gp1', name: 'Aux Pump', note: 'Test', mode: 'timer', manual_on: false, timer_on_s: 30, timer_off_s: 90, timer_repeat: true, schedule: [] }]
  });
  assert.equal(out.fogger.enable, true);
  assert.equal(out.fogger.on_above_c, 4.5);
  assert.equal(out.rooftop.enable, true);
  assert.equal(out.rooftop.on_above_c, 2.5);
  assert.equal(out.sensors.length, 4);
  assert.equal(out.sensors[0].include_in_avg, false);
  assert.equal(out.sensors[0].slave_addr, 11);
  assert.equal(out.sensors[3].id, 'sensor4');
  assert.equal(out.sensors[3].slave_addr, 68);
  assert.equal(out.feeders.length, 6);
  assert.equal(out.feeders[5].id, 'feed_line5');
  assert.equal(out.feeders[5].installed, false);
  assert.equal(out.gp.length, 5);
  assert.equal(out.gp[0].name, 'Aux Pump');
  assert.equal(out.gp[0].mode, 'timer');
  assert.equal(out.power, undefined);
  assert.equal(out.feed, undefined);
});

check('classify_ handles input-only power events cleanly', () => {
  assert.equal(ctx.classify_('power', { type: 'POWER_BOTH_LOST', state: 'NONE' }), 'C');
  assert.equal(ctx.classify_('power', { type: 'POWER_MAIN_EB_LOST', state: 'GEN' }), 'C');
  assert.equal(ctx.classify_('power', { type: 'POWER_GEN_AVAILABLE', state: 'BOTH' }), 'W');
  assert.equal(ctx.classify_('power', { type: 'POWER_MAIN_EB_AVAILABLE', state: 'EB' }), 'W');
});

check('45-Day Farm Schedule enforces Admin ACL and executes save/start/pause/resume/set_day/restore/cancel', () => {
  assert.deepEqual(Array.from(ctx.ACL.schedule_get), ['viewer', 'operator', 'admin']);
  assert.deepEqual(Array.from(ctx.ACL.schedule_put), ['admin']);
  assert.deepEqual(Array.from(ctx.ACL.schedule_action), ['admin']);

  // Seed initial settings_current with 4 sensors, 6 feeders, 5 GP so schedule application preserves them
  ctx.saveDaemonSettings_({
    daemon_settings: {
      version: 5,
      target_c: 26,
      sensors: [
        { id: 'sensor1', name: 'RS485 1', installed: true, include_in_avg: true, slave_addr: 1 },
        { id: 'sensor2', name: 'RS485 2', installed: true, include_in_avg: true, slave_addr: 2 },
        { id: 'sensor3', name: 'RS485 3', installed: false, include_in_avg: false, slave_addr: 3 },
        { id: 'sensor4', name: 'IIC1', installed: true, include_in_avg: true, slave_addr: 68 }
      ],
      feeders: [
        { id: 'main_feeder', installed: true }, { id: 'feed_line1', installed: true },
        { id: 'feed_line2', installed: true }, { id: 'feed_line3', installed: true },
        { id: 'feed_line4', installed: false }, { id: 'feed_line5', installed: false }
      ],
      gp: [
        { id: 'gp1', name: 'Aux 1', note: '', mode: 'manual', manual_on: true, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] }
      ]
    }
  }, Date.now());

  const g0 = ctx.hScheduleGet_({});
  assert.equal(g0.ok, true);
  assert.equal(g0.days.length, 45);
  assert.equal(g0.status, 'NOT_STARTED');

  const modDays = JSON.parse(JSON.stringify(g0.days));
  modDays[0].target_c = 32.5;
  modDays[0].label = 'Warm Brood D1';
  modDays[4].target_c = 29.5;
  const sp = ctx.hSchedulePut_({ base_version: g0.version, confirm_overwrite: true, mode: 'manual', manual_start_day: 1, days: modDays }, 'admin');
  assert.equal(sp.ok, true);
  assert.equal(sp.configured, true);

  const st = ctx.hScheduleAction_({ op: 'start', mode: 'manual', start_day: 1, confirm: true }, 'admin');
  assert.equal(st.ok, true);
  assert.equal(st.status, 'RUNNING');
  assert.equal(st.current_day, 1);

  const curAfterStart = ctx.hSettingsGet_();
  assert.equal(curAfterStart.settings.temp.target_c, 32.5);
  assert.equal(curAfterStart.settings.sensors.length, 4);
  assert.equal(curAfterStart.settings.feeders.length, 6);
  assert.equal(curAfterStart.settings.gp.length, 5);
  assert.equal(curAfterStart.settings.gp[0].name, 'Aux 1');

  const sd = ctx.hScheduleAction_({ op: 'set_day', day: 5, confirm: true }, 'admin');
  assert.equal(sd.ok, true);
  assert.equal(sd.current_day, 5);
  assert.equal(ctx.hSettingsGet_().settings.temp.target_c, 29.5);

  const pa = ctx.hScheduleAction_({ op: 'pause' }, 'admin');
  assert.equal(pa.status, 'PAUSED');
  const re = ctx.hScheduleAction_({ op: 'resume' }, 'admin');
  assert.equal(re.status, 'RUNNING');
  const rs = ctx.hScheduleAction_({ op: 'restore' }, 'admin');
  assert.equal(rs.ok, true);
  const ca = ctx.hScheduleAction_({ op: 'cancel', confirm: true }, 'admin');
  assert.equal(ca.status, 'NOT_STARTED');
});

console.log(`GAS_RESULT: ${passed} passed`);
