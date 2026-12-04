  // ============================================================================
  // CLOUD APPS SCRIPT + GOOGLE SHEETS + OFFLINE DEMO ADAPTER
  // Implements the exact HMI_ADAPTER contract without storing secrets in code.
  // ============================================================================
  const KEY_STORAGE = 'pk';
  const PROFILE_STORAGE = 'poultry_cloud_ui_profile';
  const DEMO_KEY = 'poultry_offline_demo';
  const CFG = window.CONFIG || {
    APPS_SCRIPT_URL: '',
    MOCK: false,
    POLL_MS: 15000,
    CMD_POLL_MS: 5000,
    GPIO_PENDING_POLL_MS: 2500,
    CMD_TIMEOUT_S: 180
  };

  let DEMO = CFG.MOCK === true || /[?&](mock|demo)=1/.test(window.location.search) ||
    (() => { try { return localStorage.getItem(DEMO_KEY) === '1'; } catch (_) { return false; } })();

  function demoRole() {
    const r = new URLSearchParams(window.location.search).get('role');
    return ['viewer', 'operator', 'admin'].includes(r) ? r : 'admin';
  }

  let ROLE = DEMO ? demoRole() : 'unknown';
  let cloudOnline = false;
  let boardOnline = false;
  let lastReportTs = null;
  let lastReportAgoS = null;
  let cloudVersion = null;
  let configMissing = false;
  let SET_META = {
    doc: null,
    version: 0,
    applied_version: 0,
    pending: false,
    pending_id: null,
    uninitialized: true
  };
  let CLOUD_LOGS_CACHE = { tab: 'telemetry', header: [], rows: [], next_offset: 0 };

  function _getKey() {
    try { return localStorage.getItem(KEY_STORAGE) || ''; } catch (_) { return ''; }
  }
  function _setKey(k) {
    try { localStorage.setItem(KEY_STORAGE, String(k || '').trim()); } catch (_) {}
  }

  function istFmt(dateObj) {
    const t = new Date(dateObj.getTime() + 19800000);
    const p2 = (x) => String(x).padStart(2, '0');
    return `${t.getUTCFullYear()}-${p2(t.getUTCMonth() + 1)}-${p2(t.getUTCDate())} ${p2(t.getUTCHours())}:${p2(t.getUTCMinutes())}:${p2(t.getUTCSeconds())}`;
  }

  function contractToFlatSettings(r) {
    const d = r && r.settings && typeof r.settings === 'object' ? r.settings : {};
    const keys = Object.keys(d);
    if (!keys.length) {
      return {
        uninitialized: true,
        version: Number(r?.version || 0),
        applied_version: Number(r?.applied_version || 0),
        pending: !!r?.pending,
        pending_id: r?.pending_id || null
      };
    }
    const c = d.cycle || {}, t = d.temp || {}, h = d.humidity || {}, pad = d.pad || {};
    const fog = d.fogger || {}, roof = d.rooftop || {};
    const heater = d.heater || {}, lights = d.lights || {}, lim = d.limits || {}, man = d.manual || {};
    const rhInf = t.rh_influence || {};
    const sDef = [
      { id: 'sensor1', name: 'RS485 1', slave_addr: 1, defInst: false },
      { id: 'sensor2', name: 'RS485 2', slave_addr: 2, defInst: false },
      { id: 'sensor3', name: 'RS485 3', slave_addr: 3, defInst: false },
      { id: 'sensor4', name: 'IIC1', slave_addr: 68, defInst: true }
    ];
    const sensorsIn = Array.isArray(d.sensors) ? d.sensors : [];
    const sensors = sDef.map((sd, i) => {
      const rs = sensorsIn.find((x) => x && x.id === sd.id) || sensorsIn[i] || {};
      const inst = typeof rs.installed === 'boolean' ? rs.installed : sd.defInst;
      return {
        id: sd.id,
        name: rs.name || sd.name,
        installed: inst,
        include_in_avg: inst ? (rs.include_in_avg !== false) : false,
        slave_addr: Number.isFinite(Number(rs.slave_addr)) ? Math.max(1, Math.min(247, Math.round(Number(rs.slave_addr)))) : sd.slave_addr
      };
    });
    const fDef = ['main_feeder', 'feed_line1', 'feed_line2', 'feed_line3', 'feed_line4', 'feed_line5'];
    const feedersIn = Array.isArray(d.feeders) ? d.feeders : [];
    const feeders = fDef.map((id, i) => {
      const rf = feedersIn.find((x) => x && x.id === id) || feedersIn[i] || {};
      return { id, installed: rf.installed !== false };
    });
    const gIds = ['gp1', 'gp2', 'gp3', 'gp4', 'gp5'];
    const gpIn = Array.isArray(d.gp) ? d.gp : [];
    const gp = gIds.map((id, i) => {
      const rg = gpIn.find((x) => x && x.id === id) || gpIn[i] || {};
      const gm = ['off', 'manual', 'timer', 'schedule'].includes(String(rg.mode || '').toLowerCase()) ? String(rg.mode).toLowerCase() : 'off';
      return {
        id,
        name: String(rg.name || `GP Out ${i + 1}`).slice(0, 31),
        note: String(rg.note || '').slice(0, 63),
        mode: gm,
        manual_on: !!rg.manual_on,
        timer_on_s: rg.timer_on_s != null && Number(rg.timer_on_s) >= 1 ? Number(rg.timer_on_s) : 60,
        timer_off_s: rg.timer_off_s != null && Number(rg.timer_off_s) >= 0 ? Number(rg.timer_off_s) : 60,
        timer_repeat: !!rg.timer_repeat,
        schedule: Array.isArray(rg.schedule) ? rg.schedule.slice(0, 4).map((w) => ({ on_min: Number(w?.on_min ?? 360), off_min: Number(w?.off_min ?? 420) })) : []
      };
    });
    const fansIn = Array.isArray(d.fans) ? d.fans : [];
    const fans = Array.from({ length: 16 }, (_, i) => {
      const f = fansIn.find((x) => Number(x.id) === i + 1) || fansIn[i];
      return f
        ? { id: i + 1, installed: !!f.installed, role: f.role === 'CYCLE' ? 'CYCLE' : 'TEMP', mode: ['AUTO', 'MANUAL_ON', 'MANUAL_OFF'].includes(f.mode) ? f.mode : 'AUTO', group: Number(f.group || 0), offset_c: Number(f.offset_c || 0) }
        : { id: i + 1, installed: false, role: 'TEMP', mode: 'AUTO', group: 0, offset_c: 0 };
    });
    const curve = Array.isArray(t.age_curve)
      ? t.age_curve.map((x) => ({ age_days: Number(x.day ?? x.age_days ?? 0), target_c: Number(x.target_c ?? 25) }))
      : [];
    const lightProg = Array.isArray(lights.program)
      ? lights.program.map((x) => ({
          from_day: Number(x.from_day || 0),
          on_min: Math.round(Number(x.on_h ?? (x.on_min != null ? x.on_min / 60 : 6)) * 60),
          off_min: Math.round(Number(x.off_h ?? (x.off_min != null ? x.off_min / 60 : 20)) * 60)
        }))
      : [];

    const onOffRaw = heater.on_offset_c !== undefined ? Number(heater.on_offset_c) : 5;
    const offOffRaw = heater.off_offset_c !== undefined ? Number(heater.off_offset_c) : 2;

    return {
      uninitialized: false,
      schema_version: 2,
      version: Number(r.version || 0),
      applied_version: Number(r.applied_version || 0),
      pending: !!r.pending,
      pending_id: r.pending_id || null,
      flock_start_date: d.flock_start_date || '',
      fan_count: Math.max(1, Math.min(16, fans.filter((x) => x.installed).length || 16)),
      fan_mode: 'temp',
      target_c: t.target_c != null ? Number(t.target_c) : 25.0,
      critical_c: lim.critical_temp_c != null ? Number(lim.critical_temp_c) : 38.0,
      critical_hyst_c: 2.0,
      temp_step_c: t.step_c != null ? Number(t.step_c) : 1.0,
      temp_hyst_c: t.hysteresis_c != null ? Number(t.hysteresis_c) : 0.5,
      temp_min_on_s: t.min_on_s != null ? Number(t.min_on_s) : 30,
      temp_min_off_s: t.min_off_s != null ? Number(t.min_off_s) : 30,
      temp_start_delay_s: t.start_delay_s != null ? Number(t.start_delay_s) : 10,
      temp_rotate: t.rotate !== undefined ? !!t.rotate : true,
      temp_rotate_s: 0,
      use_age_curve: curve.length > 0,
      curve,
      cycle_on_s: c.x_on_min != null ? Math.round(Number(c.x_on_min) * 60) : 60,
      cycle_off_s: c.y_off_min != null ? Math.round(Number(c.y_off_min) * 60) : 240,
      cycle_stagger_s: c.stagger_s != null ? Number(c.stagger_s) : 5,
      cycle_hot_above_c: c.hot_override_above_c != null ? Number(c.hot_override_above_c) : 3.0,
      cycle_hot_hyst_c: 1.0,
      cycle_hot_fans: 0,
      rh_enable: !!rhInf.on,
      rh_high_pct: rhInf.above_pct != null ? Number(rhInf.above_pct) : 70,
      rh_hyst_pct: 5,
      rh_target_shift_c: rhInf.shift_c != null ? Number(rhInf.shift_c) : 2,
      pad_enable: pad.temp_limit_c !== undefined || h.pad_rh_block !== undefined,
      pad_hot_enable: false,
      pad_hot_above_c: 3,
      pad_hot_hyst_c: 1,
      pad_abs_temp_enable: pad.temp_limit_c !== undefined,
      pad_temp_limit_c: pad.temp_limit_c != null ? Number(pad.temp_limit_c) : 32,
      pad_rh_block_enable: h.pad_rh_block !== undefined,
      pad_rh_block_pct: h.pad_rh_block != null ? Number(h.pad_rh_block) : 85,
      pad_dry_enable: h.rh_low_limit !== undefined,
      pad_dry_rh_on_pct: h.rh_low_limit != null ? Number(h.rh_low_limit) : 40,
      pad_dry_rh_off_pct: 50,
      pad_dry_min_temp_c: pad.min_temp_c != null ? Number(pad.min_temp_c) : 20,
      pad_min_fans: 1,
      pad_airflow_delay_s: pad.delay_min != null ? Math.round(Number(pad.delay_min) * 60) : 5,
      pad_pulse_on_s: pad.pulse_on_min != null ? Math.round(Number(pad.pulse_on_min) * 60) : 0,
      pad_pulse_off_s: pad.pulse_off_min != null ? Math.round(Number(pad.pulse_off_min) * 60) : 0,
      sump_debounce_s: 3,
      fogger_enable: !!fog.enable,
      fogger_on_above_c: fog.on_above_c != null ? Number(fog.on_above_c) : 4.0,
      fogger_hyst_c: fog.hyst_c != null ? Number(fog.hyst_c) : 1.0,
      fogger_rh_block_enable: fog.rh_block_enable !== undefined ? !!fog.rh_block_enable : true,
      fogger_rh_block_pct: fog.rh_block_pct != null ? Number(fog.rh_block_pct) : 80.0,
      fogger_pulse_on_s: fog.pulse_on_s != null ? Number(fog.pulse_on_s) : 20,
      fogger_pulse_off_s: fog.pulse_off_s != null ? Number(fog.pulse_off_s) : 120,
      rooftop_enable: !!roof.enable,
      rooftop_on_above_c: roof.on_above_c != null ? Number(roof.on_above_c) : 2.0,
      rooftop_hyst_c: roof.hyst_c != null ? Number(roof.hyst_c) : 1.0,
      rooftop_min_on_s: roof.min_on_s != null ? Number(roof.min_on_s) : 30,
      rooftop_min_off_s: roof.min_off_s != null ? Number(roof.min_off_s) : 30,
      heater_enable: heater.on_offset_c !== undefined || heater.off_offset_c !== undefined,
      heater_on_below_c: onOffRaw < 0 ? Math.abs(onOffRaw) : onOffRaw,
      heater_off_below_c: -offOffRaw,
      heater_min_on_s: 10,
      heater_min_off_s: 10,
      heater_max_on_s: 0,
      heater_max_fans: heater.max_fans_on != null ? Number(heater.max_fans_on) : 1,
      lights: [],
      light_prog: lightProg,
      ff_enable: true,
      ff_window_s: 600,
      ff_rise_c: 0.5,
      fb_on_s: 180,
      fb_off_s: 120,
      safe_min_c: lim.safe_min_c != null ? Number(lim.safe_min_c) : 5,
      safe_max_c: lim.safe_max_c != null ? Number(lim.safe_max_c) : 45,
      sensor_lost_s: lim.sensor_lost_s != null ? Number(lim.sensor_lost_s) : 60,
      sensor_recover_s: 10,
      sample_interval_s: 60,
      manual_default_s: man.default_expiry_min != null ? Math.round(Number(man.default_expiry_min) * 60) : 14400,
      manual_max_s: 14400,
      sensors,
      feeders,
      gp,
      fans
    };
  }

  function flatToContractSettings(s, prevDoc) {
    const base = prevDoc && typeof prevDoc === 'object' ? JSON.parse(JSON.stringify(prevDoc)) : {};
    const allowedTop = ['flock_start_date', 'cycle', 'temp', 'humidity', 'pad', 'fogger', 'rooftop', 'heater', 'lights', 'sensors', 'feeders', 'gp', 'limits', 'manual', 'fans'];
    const doc = {};
    allowedTop.forEach((k) => { if (base[k] !== undefined) doc[k] = base[k]; });
    delete doc.feed; // Strip legacy inactive feed schedule per firmware contract
    delete doc.power; // Input-only power detection: strip legacy generator ATS settings

    doc.flock_start_date = String(s.flock_start_date || '');
    doc.cycle = {
      x_on_min: Number((Number(s.cycle_on_s || 0) / 60).toFixed(2)),
      y_off_min: Number((Number(s.cycle_off_s || 0) / 60).toFixed(2)),
      stagger_s: Number(s.cycle_stagger_s || 0),
      hot_override_above_c: Number(s.cycle_hot_above_c || 0)
    };
    doc.temp = {
      target_c: Number(s.target_c),
      step_c: Number(s.temp_step_c),
      hysteresis_c: Number(s.temp_hyst_c),
      min_on_s: Number(s.temp_min_on_s),
      min_off_s: Number(s.temp_min_off_s),
      start_delay_s: Number(s.temp_start_delay_s),
      rotate: !!s.temp_rotate,
      rh_influence: {
        on: !!s.rh_enable,
        above_pct: Number(s.rh_high_pct),
        shift_c: Number(s.rh_target_shift_c)
      },
      age_curve: s.use_age_curve && Array.isArray(s.curve)
        ? s.curve.map((pt) => ({ day: Number(pt.age_days), target_c: Number(pt.target_c) }))
        : []
    };
    doc.humidity = {
      pad_rh_block: Number(s.pad_rh_block_pct ?? 85),
      rh_low_limit: Number(s.pad_dry_rh_on_pct ?? 40)
    };
    doc.pad = {
      delay_min: Number((Number(s.pad_airflow_delay_s || 0) / 60).toFixed(2)),
      min_temp_c: Number(s.pad_dry_min_temp_c ?? 20),
      pulse_on_min: Number((Number(s.pad_pulse_on_s || 0) / 60).toFixed(2)),
      pulse_off_min: Number((Number(s.pad_pulse_off_s || 0) / 60).toFixed(2)),
      temp_limit_c: Number(s.pad_temp_limit_c ?? 32)
    };
    doc.fogger = {
      enable: !!s.fogger_enable,
      on_above_c: Number(s.fogger_on_above_c ?? 4.0),
      hyst_c: Number(s.fogger_hyst_c ?? 1.0),
      rh_block_enable: s.fogger_rh_block_enable !== undefined ? !!s.fogger_rh_block_enable : true,
      rh_block_pct: Number(s.fogger_rh_block_pct ?? 80.0),
      pulse_on_s: Number(s.fogger_pulse_on_s ?? 20),
      pulse_off_s: Number(s.fogger_pulse_off_s ?? 120)
    };
    doc.rooftop = {
      enable: !!s.rooftop_enable,
      on_above_c: Number(s.rooftop_on_above_c ?? 2.0),
      hyst_c: Number(s.rooftop_hyst_c ?? 1.0),
      min_on_s: Number(s.rooftop_min_on_s ?? 30),
      min_off_s: Number(s.rooftop_min_off_s ?? 30)
    };
    doc.heater = {
      max_fans_on: Number(s.heater_max_fans ?? 1),
      on_offset_c: -Math.abs(Number(s.heater_on_below_c ?? 5)),
      off_offset_c: -Number(s.heater_off_below_c ?? 2)
    };
    doc.lights = {
      program: Array.isArray(s.light_prog)
        ? s.light_prog.map((x) => ({
            from_day: Number(x.from_day || 0),
            on_h: Number((Number(x.on_min || 0) / 60).toFixed(2)),
            off_h: Number((Number(x.off_min || 0) / 60).toFixed(2))
          }))
        : []
    };
    doc.limits = {
      critical_temp_c: Number(s.critical_c),
      sensor_lost_s: Number(s.sensor_lost_s),
      safe_min_c: Number(s.safe_min_c),
      safe_max_c: Number(s.safe_max_c)
    };
    doc.manual = {
      default_expiry_min: Number((Number(s.manual_default_s || 14400) / 60).toFixed(2))
    };
    const sDef = [
      { id: 'sensor1', name: 'RS485 1', slave_addr: 1, defInst: false },
      { id: 'sensor2', name: 'RS485 2', slave_addr: 2, defInst: false },
      { id: 'sensor3', name: 'RS485 3', slave_addr: 3, defInst: false },
      { id: 'sensor4', name: 'IIC1', slave_addr: 68, defInst: true }
    ];
    const srcSens = Array.isArray(s.sensors) ? s.sensors : [];
    doc.sensors = sDef.map((sd, i) => {
      const rs = srcSens.find((x) => x && x.id === sd.id) || srcSens[i] || {};
      const inst = typeof rs.installed === 'boolean' ? rs.installed : sd.defInst;
      return {
        id: sd.id,
        name: rs.name || sd.name,
        installed: inst,
        include_in_avg: inst ? (rs.include_in_avg !== false) : false,
        slave_addr: Number.isFinite(Number(rs.slave_addr)) ? Math.max(1, Math.min(247, Math.round(Number(rs.slave_addr)))) : sd.slave_addr
      };
    });
    const fDef = ['main_feeder', 'feed_line1', 'feed_line2', 'feed_line3', 'feed_line4', 'feed_line5'];
    const srcFeeders = Array.isArray(s.feeders) ? s.feeders : [];
    doc.feeders = fDef.map((id, i) => {
      const rf = srcFeeders.find((x) => x && x.id === id) || srcFeeders[i] || {};
      return { id, installed: rf.installed !== false };
    });
    const gDef = ['gp1', 'gp2', 'gp3', 'gp4', 'gp5'];
    const srcGp = Array.isArray(s.gp) ? s.gp : [];
    doc.gp = gDef.map((id, i) => {
      const rg = srcGp.find((x) => x && x.id === id) || srcGp[i] || {};
      const gm = ['off', 'manual', 'timer', 'schedule'].includes(String(rg.mode || '').toLowerCase()) ? String(rg.mode).toLowerCase() : 'off';
      return {
        id,
        name: String(rg.name || `GP Out ${i + 1}`).slice(0, 31),
        note: String(rg.note || '').slice(0, 63),
        mode: gm,
        manual_on: !!rg.manual_on,
        timer_on_s: rg.timer_on_s != null && Number(rg.timer_on_s) >= 1 ? Number(rg.timer_on_s) : 60,
        timer_off_s: rg.timer_off_s != null && Number(rg.timer_off_s) >= 0 ? Number(rg.timer_off_s) : 60,
        timer_repeat: !!rg.timer_repeat,
        schedule: Array.isArray(rg.schedule) ? rg.schedule.slice(0, 4).map((w) => ({ on_min: Number(w?.on_min ?? 360), off_min: Number(w?.off_min ?? 420) })) : []
      };
    });
    const srcFans = Array.isArray(s.fans) ? s.fans : [];
    doc.fans = Array.from({ length: 16 }, (_, i) => {
      const f = srcFans[i] || {};
      return {
        id: i + 1,
        installed: !!f.installed,
        role: f.role === 'CYCLE' ? 'CYCLE' : 'TEMP',
        mode: ['AUTO', 'MANUAL_ON', 'MANUAL_OFF'].includes(f.mode) ? f.mode : 'AUTO',
        group: Number(f.group || 0),
        offset_c: Number(f.offset_c || 0)
      };
    });
    return doc;
  }

  function normaliseCloudState(raw) {
    const s = Object.assign({}, raw || {});
    const sensor = Object.assign({}, s.sensor || {});
    if (sensor.temp === undefined && s.temp !== undefined) sensor.temp = s.temp;
    if (sensor.rh === undefined && s.rh !== undefined) sensor.rh = s.rh;
    if (sensor.valid === undefined) sensor.valid = sensor.temp != null;
    if (!Array.isArray(sensor.installed_sensors) && Array.isArray(sensor.sensors)) {
      sensor.installed_sensors = sensor.sensors.filter((x) => x && x.installed !== false).map((x) => x.id);
    }

    const powerIn = s.power;
    const pObj = (powerIn && typeof powerIn === 'object') ? powerIn : {};
    const ebAvail = typeof pObj.main_eb_available === 'boolean' ? pObj.main_eb_available : (pObj.source !== 'GEN' && pObj.source !== 'NONE');
    const genAvail = typeof pObj.generator_available === 'boolean' ? pObj.generator_available : (pObj.source === 'GEN' || pObj.source === 'BOTH');
    const pSrc = (ebAvail && genAvail) ? 'BOTH' : ebAvail ? 'EB' : genAvail ? 'GEN' : 'NONE';
    const powerObj = Object.assign({
      enabled: true,
      mode: 'input_detect_only',
      main_eb_available: ebAvail,
      generator_available: genAvail,
      source: pSrc,
      state: pSrc,
      last_change_ts: pObj.last_change_ts || pObj.last_transfer_ts || null,
      alert: !ebAvail
    }, pObj);

    const fDef = ['main_feeder', 'feed_line1', 'feed_line2', 'feed_line3', 'feed_line4', 'feed_line5'];
    const rawItems = Array.isArray(s.feeders?.items) ? s.feeders.items : [];
    const feederItems = fDef.map((id, idx) => {
      const it = rawItems.find((x) => x && x.id === id) || rawItems[idx] || {};
      const inst = it.installed !== undefined ? !!it.installed : true;
      return {
        id,
        name: it.name || (idx === 0 ? 'Main Feeder' : `Feeder Line ${idx}`),
        installed: inst,
        on: inst && !!it.on,
        gpio_bit: it.gpio_bit ?? (21 + idx)
      };
    });
    const gDef = ['gp1', 'gp2', 'gp3', 'gp4', 'gp5'];
    const rawGpItems = Array.isArray(s.gp?.items) ? s.gp.items : [];
    const gpItems = gDef.map((id, idx) => {
      const it = rawGpItems.find((x) => x && x.id === id) || rawGpItems[idx] || {};
      return {
        id,
        name: it.name || `GP Out ${idx + 1}`,
        note: it.note || '',
        mode: it.mode || 'off',
        on: !!it.on,
        reason: it.reason || 'off',
        manual_on: !!it.manual_on,
        timer_on_s: it.timer_on_s ?? 60,
        timer_off_s: it.timer_off_s ?? 60,
        timer_repeat: !!it.timer_repeat,
        schedule: Array.isArray(it.schedule) ? it.schedule : [],
        gpio_bit: it.gpio_bit ?? (idx < 3 ? 29 + idx : idx - 3)
      };
    });

    const fogIn = s.fogger;
    const fogObj = (fogIn && typeof fogIn === 'object') ? Object.assign({ on: false, mode: 'AUTO', reason: 'idle', rh_blocked: false }, fogIn) : { on: !!fogIn, mode: 'AUTO', reason: fogIn ? 'active' : 'idle', rh_blocked: false };
    const roofIn = s.rooftop_cooling || s.rooftop;
    const roofObj = (roofIn && typeof roofIn === 'object') ? Object.assign({ on: false, mode: 'AUTO', reason: 'idle' }, roofIn) : { on: !!roofIn, mode: 'AUTO', reason: roofIn ? 'active' : 'idle' };
    const heatIn = s.heater;
    const heatObj = (heatIn && typeof heatIn === 'object') ? Object.assign({ enabled: true, on: false, mode: 'AUTO', hw_ok: true, reason: heatIn.on ? 'heating' : 'standby' }, heatIn) : { enabled: true, on: !!heatIn, mode: 'AUTO', hw_ok: true, reason: heatIn ? 'heating' : 'standby' };
    const estopIn = s.estop;
    const estopObj = (estopIn && typeof estopIn === 'object') ? Object.assign({ monitored: false, ok: true, tripped: false }, estopIn) : { monitored: false, ok: true, tripped: false };

    const fans = Array.from({ length: 16 }, (_, i) => {
      const f = (Array.isArray(s.fans) ? s.fans.find((x) => Number(x.id) === i + 1) || s.fans[i] : null) || {};
      const installed = f.installed !== undefined ? !!f.installed : false;
      const on = f.commanded === true || f.actual === true || f.on === true;
      return {
        id: i + 1,
        installed,
        role: f.role === 'CYCLE' ? 'CYCLE' : 'TEMP',
        mode: f.mode || 'AUTO',
        desired: f.desired !== undefined ? !!f.desired : on,
        commanded: on,
        actual: f.actual !== undefined ? f.actual : on,
        next_change_s: f.next_change_s ?? null,
        manual_until: f.manual_until ?? null
      };
    });

    const tsSec = s.ts ? Number(s.ts) : Math.floor(Date.now() / 1000);
    return {
      ok: true,
      ts: tsSec,
      ts_ist: s.ts_ist || istFmt(new Date(tsSec * 1000)),
      io_backend: s.io_backend || (DEMO ? 'sim' : (s.sim ? 'sim' : 'cloud_sync')),
      operating_mode: s.operating_mode || (DEMO || s.io_backend === 'sim' || s.sim ? 'SIMULATION' : (s.online === false ? 'HARDWARE DISCONNECTED' : '')),
      operating_reason: s.operating_reason || (DEMO ? 'Offline Demo Mode (synthetic readings; no physical hardware)' : ''),
      cmd_source: s.cmd_source || s.command_source || 'CLOUD_SYNC',
      phase: s.phase || 'NORMAL',
      stage: s.stage ?? '—',
      target_c: s.target_c ?? s.target,
      eff_target_dC: s.eff_target_dC ?? (s.target_c != null ? Math.round(Number(s.target_c) * 10) : null),
      age_days: s.age_days ?? null,
      sensor,
      fans,
      pad: typeof s.pad === 'object' ? s.pad : { on: !!s.pad, reason: s.pad ? 'active' : 'idle' },
      fogger: fogObj,
      rooftop_cooling: roofObj,
      heater: heatObj,
      estop: estopObj,
      lights: typeof s.lights === 'object' ? s.lights : { on: !!s.light, mode: 'AUTO' },
      feeders: { enabled: s.feeders?.enabled !== false, manual_only: true, count: 6, items: feederItems },
      gp: { count: 5, items: gpItems },
      power: powerObj,
      alarms: Array.isArray(s.alarms) ? s.alarms : [],
      masks: Array.isArray(s.masks) ? s.masks : [],
      buzzer: s.buzzer || { on: false, muted: false },
      alarm_relay: !!s.alarm_relay,
      clock: Object.assign({ synced: false, source: 'unknown' }, s.clock || {}),
      net: s.net || s.network || {},
      board: s.board || {},
      healthy: s.online !== false && !s.alarms?.some((a) => a.level === 'CRITICAL'),
      trend: Array.isArray(s.trend) ? s.trend : null,
      cloud_online: true,
      board_online: s.online !== false,
      last_report_ts: s.last_report_ts || null,
      last_report_s_ago: s.last_report_s_ago ?? null,
      cloud_version: s.version || '9.0.0',
      role: s.role || ROLE
    };
  }

  // ---------- Isolated Offline Demo Engine (?mock=1 or Demo button only) ----------
  const M = {
    cmds: {},
    logs: [],
    applied: {},
    tick: 0,
    version: 1,
    mutedUntil: 0,
    lastChangeTs: Math.floor(Date.now() / 1000) - 3600,
    feeders: {
      main_feeder: false, feed_line1: false, feed_line2: false, feed_line3: false,
      feed_line4: false, feed_line5: false
    },
    light: 'AUTO',
    foggerMode: 'AUTO',
    rooftopMode: 'AUTO',
    heaterMode: 'AUTO',
    ebAvail: true,
    genAvail: false,
    acked: false,
    gpio: [
      { id: 'FOGGER_D20', label: 'Fogger Relay (D20 / Row 13)', backend: 'axi_gpio', dir: 'out', allow_write: false, owner: 'poultryd', desired: false, actual: false, state: 'CONFIRMED', last_change_ts: Math.floor(Date.now() / 1000), request_id: '', error: '' },
      { id: 'ROOFTOP_C20', label: 'Rooftop Cooling (C20 / Row 14)', backend: 'axi_gpio', dir: 'out', allow_write: false, owner: 'poultryd', desired: false, actual: false, state: 'CONFIRMED', last_change_ts: Math.floor(Date.now() / 1000), request_id: '', error: '' },
      { id: 'GP_OUT_1_B20', label: 'GP OUT 1 (B20 / Row 15)', backend: 'axi_gpio', dir: 'out', allow_write: false, owner: 'poultryd', desired: false, actual: false, state: 'CONFIRMED', last_change_ts: Math.floor(Date.now() / 1000), request_id: '', error: '' },
      { id: 'GP_OUT_4_B19', label: 'GP OUT 4 (B19 Ch2.0 / Row 18)', backend: 'axi_gpio', dir: 'out', allow_write: false, owner: 'poultryd', desired: false, actual: false, state: 'CONFIRMED', last_change_ts: Math.floor(Date.now() / 1000), request_id: '', error: '' },
      { id: 'DIN0_EB_F16', label: 'Main/EB Power Detect (din[0] F16)', backend: 'axi_gpio', dir: 'in', allow_write: false, owner: 'poultryd', desired: null, actual: true, state: 'CONFIRMED', last_change_ts: Math.floor(Date.now() / 1000), request_id: '', error: '' },
      { id: 'SHT30_I2C0', label: 'I2C0 SHT30 L16/L17 (/dev/i2c-0 @ 0x44)', backend: 'i2c', dir: 'in', allow_write: false, owner: 'poultryd', desired: null, actual: true, state: 'CONFIRMED', last_change_ts: Math.floor(Date.now() / 1000), request_id: '', error: '' },
      { id: 'SIM_LED', label: 'Demo LED (SIMULATED)', backend: 'sysfs', dir: 'out', allow_write: true, owner: 'user', desired: false, actual: false, state: 'CONFIRMED', last_change_ts: Math.floor(Date.now() / 1000), request_id: '', error: '' }
    ]
  };
  M.doc = {
    flock_start_date: new Date(Date.now() - 12 * 86400000).toISOString().slice(0, 10),
    cycle: { x_on_min: 1, y_off_min: 4, stagger_s: 5, hot_override_above_c: 3 },
    temp: {
      target_c: 27, step_c: 0.5, hysteresis_c: 0.3, min_on_s: 30, min_off_s: 30, start_delay_s: 10, rotate: true,
      rh_influence: { on: true, above_pct: 75, shift_c: 1.5 },
      age_curve: [{ day: 0, target_c: 33 }, { day: 7, target_c: 30 }, { day: 14, target_c: 27 }, { day: 28, target_c: 24 }]
    },
    humidity: { pad_rh_block: 85, rh_low_limit: 40 },
    pad: { delay_min: 1, min_temp_c: 20, pulse_on_min: 0, pulse_off_min: 0, temp_limit_c: 31 },
    fogger: { enable: true, on_above_c: 4.0, hyst_c: 1.0, rh_block_enable: true, rh_block_pct: 80.0, pulse_on_s: 20, pulse_off_s: 120 },
    rooftop: { enable: true, on_above_c: 2.0, hyst_c: 1.0, min_on_s: 30, min_off_s: 30 },
    heater: { max_fans_on: 2, on_offset_c: -4, off_offset_c: -1.5 },
    lights: { program: [{ from_day: 0, on_h: 6, off_h: 22 }] },
    sensors: [
      { id: 'sensor1', name: 'RS485 1', installed: false, include_in_avg: false, slave_addr: 1 },
      { id: 'sensor2', name: 'RS485 2', installed: false, include_in_avg: false, slave_addr: 2 },
      { id: 'sensor3', name: 'RS485 3', installed: false, include_in_avg: false, slave_addr: 3 },
      { id: 'sensor4', name: 'IIC1', installed: true, include_in_avg: true, slave_addr: 68 }
    ],
    feeders: [
      { id: 'main_feeder', installed: true },
      { id: 'feed_line1', installed: true }, { id: 'feed_line2', installed: true },
      { id: 'feed_line3', installed: true }, { id: 'feed_line4', installed: true },
      { id: 'feed_line5', installed: true }
    ],
    gp: [
      { id: 'gp1', name: 'GP Out 1', note: '', mode: 'off', manual_on: false, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] },
      { id: 'gp2', name: 'GP Out 2', note: '', mode: 'off', manual_on: false, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] },
      { id: 'gp3', name: 'GP Out 3', note: '', mode: 'off', manual_on: false, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] },
      { id: 'gp4', name: 'GP Out 4', note: '', mode: 'off', manual_on: false, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] },
      { id: 'gp5', name: 'GP Out 5', note: '', mode: 'off', manual_on: false, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] }
    ],
    limits: { critical_temp_c: 38, sensor_lost_s: 60, safe_min_c: 5, safe_max_c: 45 },
    manual: { default_expiry_min: 240 },
    fans: Array.from({ length: 16 }, (_, i) => ({
      id: i + 1, installed: i < 12, role: i < 8 ? 'TEMP' : 'CYCLE', mode: 'AUTO', group: Math.floor(i / 4), offset_c: i < 8 ? Number((i * 0.4).toFixed(1)) : 0
    }))
  };

  function runMockAction(action, d = {}) {
    const r = demoRole();
    const now = Date.now();
    const nowS = Math.floor(now / 1000);
    if (action === 'status') {
      M.tick++;
      const baseTemp = 28.2 + 1.8 * Math.sin(M.tick * 0.35);
      const baseRh = 62.0 + 6 * Math.cos(M.tick * 0.25);
      const offsets = [-0.2, 0.0, 0.2, 0.1];
      const sensCfg = Array.isArray(M.doc.sensors) ? M.doc.sensors : [];
      const sensorChannels = ['RS485 1', 'RS485 2', 'RS485 3', 'IIC1'].map((nm, idx) => {
        const defInst = idx === 3;
        const cfgS = sensCfg[idx] || { id: `sensor${idx + 1}`, name: nm, installed: defInst, include_in_avg: defInst, slave_addr: idx === 3 ? 68 : idx + 1 };
        const inst = cfgS.installed !== undefined ? !!cfgS.installed : defInst;
        const inc = inst && cfgS.include_in_avg !== false;
        const tVal = inst ? Number((baseTemp + offsets[idx]).toFixed(1)) : null;
        const hVal = inst ? Number((baseRh + offsets[idx] * 2).toFixed(1)) : null;
        return {
          id: cfgS.id || `sensor${idx + 1}`,
          name: cfgS.name || nm,
          installed: inst,
          include_in_avg: inc,
          slave_addr: cfgS.slave_addr || (idx === 3 ? 68 : idx + 1),
          valid: inst,
          fault: false,
          comm_status: inst ? 'OK' : 'NOT_INSTALLED',
          age_s: inst ? 2 : null,
          temp: tVal,
          rh: hVal
        };
      });
      const incValid = sensorChannels.filter((x) => x.installed && x.include_in_avg && x.valid);
      const temp = incValid.length ? Number((incValid.reduce((a, x) => a + x.temp, 0) / incValid.length).toFixed(1)) : null;
      const rh = incValid.length ? Number((incValid.reduce((a, x) => a + x.rh, 0) / incValid.length).toFixed(1)) : null;
      const tgt = M.doc.temp.target_c;
      const trend = Array.from({ length: 24 }, (_, i) => ({
        ts: nowS - (23 - i) * 60,
        temp: Number((27.5 + 1.8 * Math.sin((M.tick - (23 - i)) * 0.2)).toFixed(1)),
        rh: Number((62 + 5 * Math.cos((M.tick - (23 - i)) * 0.2)).toFixed(1))
      }));
      const fans = M.doc.fans.map((f) => {
        const on = f.installed && (f.mode === 'MANUAL_ON' || (f.mode === 'AUTO' && temp != null && temp >= tgt + f.offset_c));
        return { id: f.id, installed: f.installed, role: f.role, mode: f.mode, desired: on, commanded: on, actual: on, next_change_s: f.role === 'CYCLE' ? 45 : null };
      });
      const fogRhBlk = !!(M.doc.fogger?.rh_block_enable && rh != null && rh >= M.doc.fogger.rh_block_pct);
      const fogAutoOn = !!(M.doc.fogger?.enable && !fogRhBlk && temp != null && temp >= tgt + (M.doc.fogger.on_above_c ?? 4));
      const fogOn = M.foggerMode === 'MANUAL_ON' ? true : (M.foggerMode === 'MANUAL_OFF' ? false : fogAutoOn);
      const roofAutoOn = !!(M.doc.rooftop?.enable && temp != null && temp >= tgt + (M.doc.rooftop.on_above_c ?? 2));
      const roofOn = M.rooftopMode === 'MANUAL_ON' ? true : (M.rooftopMode === 'MANUAL_OFF' ? false : roofAutoOn);
      const heatAutoOn = temp != null && temp <= tgt - Math.abs(M.doc.heater?.on_offset_c ?? 4);
      const heatOn = M.heaterMode === 'MANUAL_ON' ? true : (M.heaterMode === 'MANUAL_OFF' ? false : heatAutoOn);
      const fCfg = Array.isArray(M.doc.feeders) ? M.doc.feeders : [];
      const fIds = ['main_feeder', 'feed_line1', 'feed_line2', 'feed_line3', 'feed_line4', 'feed_line5'];
      const feederItems = fIds.map((id, idx) => {
        const inst = (fCfg[idx]?.installed !== false);
        if (!inst) M.feeders[id] = false;
        return {
          id,
          name: idx === 0 ? 'Main Feeder' : `Feeder Line ${idx}`,
          installed: inst,
          on: inst && !!M.feeders[id],
          gpio_bit: 21 + idx
        };
      });
      const gCfg = Array.isArray(M.doc.gp) ? M.doc.gp : [];
      const gpItems = ['gp1', 'gp2', 'gp3', 'gp4', 'gp5'].map((id, idx) => {
        const g = gCfg[idx] || { id, name: `GP Out ${idx + 1}`, note: '', mode: 'off', manual_on: false, timer_on_s: 60, timer_off_s: 60, timer_repeat: false, schedule: [] };
        const on = g.mode === 'manual' && !!g.manual_on;
        return {
          id,
          name: g.name || `GP Out ${idx + 1}`,
          note: g.note || '',
          mode: g.mode || 'off',
          on,
          reason: on ? 'manual_on' : (g.mode === 'off' ? 'off' : g.mode),
          manual_on: !!g.manual_on,
          timer_on_s: g.timer_on_s || 60,
          timer_off_s: g.timer_off_s ?? 60,
          timer_repeat: !!g.timer_repeat,
          schedule: Array.isArray(g.schedule) ? g.schedule : [],
          gpio_bit: idx < 3 ? 29 + idx : idx - 3
        };
      });
      const alarms = !incValid.length
        ? [{ id: 'sensor_lost', level: 'CRITICAL', state: 'active', since: nowS - 15, acked: false, text: 'FALLBACK: No installed & included sensor valid' }]
        : (!M.acked && temp > tgt + 1.5 ? [{ id: 'high_temp', level: 'WARNING', state: 'active', since: nowS - 90, acked: false, text: `Demo temp ${temp}°C above ${tgt}°C` }] : []);
      const pSrc = (M.ebAvail && M.genAvail) ? 'BOTH' : M.ebAvail ? 'EB' : M.genAvail ? 'GEN' : 'NONE';
      return {
        ok: true, role: r, version: '9.1.0-demo', ts: nowS, last_report_ts: nowS, last_report_s_ago: 1, online: true,
        io_backend: 'sim', operating_mode: 'SIMULATION', operating_reason: 'Offline Demo Mode (simulated telemetry only; no MYIR board or physical outputs)', phase: incValid.length ? 'NORMAL' : 'FALLBACK', stage: fans.filter((x) => x.commanded).length, target_c: tgt, age_days: 12,
        sensor: {
          temp, rh, valid: incValid.length > 0, age_s: incValid.length ? 2 : null,
          installed_sensors: sensorChannels.filter((x) => x.installed).map((x) => x.id),
          included_sensors: incValid.map((x) => x.id),
          sensors: sensorChannels
        },
        fans,
        pad: { on: false, reason: 'idle' },
        fogger: { on: fogOn, mode: M.foggerMode === 'AUTO' ? 'AUTO' : 'MANUAL', rh_blocked: fogRhBlk, reason: fogRhBlk ? 'rh_blocked' : (fogOn ? 'active' : 'idle'), gpio_bit: 27 },
        rooftop_cooling: { on: roofOn, mode: M.rooftopMode === 'AUTO' ? 'AUTO' : 'MANUAL', reason: roofOn ? 'active' : 'idle', gpio_bit: 28 },
        heater: { enabled: true, on: heatOn, mode: M.heaterMode === 'AUTO' ? 'AUTO' : 'MANUAL', hw_ok: true, reason: M.heaterMode === 'AUTO' ? (heatOn ? 'heating' : 'standby') : (heatOn ? 'manual_on' : 'manual_off'), gpio_bit: 19 },
        estop: { monitored: true, ok: true, tripped: false },
        lights: { on: M.light === 'ON' || M.light === 'AUTO', mode: M.light },
        feeders: { enabled: true, manual_only: true, count: 6, items: feederItems },
        gp: { count: 5, items: gpItems },
        power: { enabled: true, mode: 'input_detect_only', main_eb_available: M.ebAvail, generator_available: M.genAvail, source: pSrc, state: pSrc, last_change_ts: M.lastChangeTs, alert: !M.ebAvail },
        alarms, masks: [], buzzer: { on: alarms.length > 0 && M.mutedUntil < nowS, muted: M.mutedUntil > nowS }, alarm_relay: alarms.length > 0,
        clock: { synced: true, source: 'DEMO_RTC' },
        net: { eth0: 'up', ip: 'demo-virtual-net', gw: '—', dhcp: true, internet: 'DEMO', cloud_ok: true },
        board: { device_id: 'MYIR-DEMO-01', daemon: 'sim-demo', agent: 'demo', uptime_s: 4200 + M.tick * 5, free_mem_kb: 412000 },
        trend
      };
    }
    if (action === 'settings_get') {
      return { ok: true, role: r, version: M.version, applied_version: M.version, pending: false, pending_id: null, settings: JSON.parse(JSON.stringify(M.doc)) };
    }
    if (action === 'settings_put') {
      const id = 'VD' + Date.now();
      M.cmds[id] = { id, settings: d.settings, doneAt: now + 350 };
      return { ok: true, role: r, id, version: M.version + 1, status: 'queued' };
    }
    if (action === 'command') {
      if (['gen_start', 'gen_stop', 'reset_power'].includes(d.cmd)) {
        return { ok: false, error: 'power_control_removed' };
      }
      if (d.cmd === 'set_feeder' && d.args?.value === 'ON') {
        const fc = (M.doc.feeders || []).find((x) => x.id === d.args?.channel);
        if (fc && fc.installed === false) return { ok: false, error: 'feeder_not_installed' };
      }
      const id = 'CD' + Date.now();
      M.cmds[id] = { id, cmd: d.cmd, args: d.args || {}, doneAt: now + 350 };
      return { ok: true, role: r, id, status: 'queued' };
    }
    if (action === 'command_status') {
      const c = M.cmds[d.id];
      if (!c) return { ok: false, error: 'not_found' };
      if (now < c.doneAt) return { ok: true, role: r, id: c.id, state: 'delivered' };
      if (!M.applied[c.id]) {
        M.applied[c.id] = true;
        if (c.settings) { M.doc = c.settings; M.version++; M.logs.unshift({ ts: nowS, code: 'SETTINGS', kind: 'config_changes', text: `Demo settings v${M.version} applied` }); }
        else {
          const p = c.args || {};
          if (c.cmd === 'set_fan_mode') { const f = M.doc.fans.find((x) => 'fan' + x.id === p.channel); if (f) f.mode = p.value; }
          if (c.cmd === 'set_feeder' && Object.prototype.hasOwnProperty.call(M.feeders, p.channel)) M.feeders[p.channel] = p.value === 'ON';
          if (c.cmd === 'set_gp') {
            const g = (M.doc.gp || []).find((x) => x.id === p.channel);
            if (g) {
              if (p.value === 'OFF') { g.mode = 'off'; g.manual_on = false; }
              else if (p.value === 'ON' || p.value === 'MANUAL_ON') { g.mode = 'manual'; g.manual_on = true; }
              else if (p.value === 'MANUAL_OFF') { g.mode = 'manual'; g.manual_on = false; }
              else if (p.value === 'TIMER') { g.mode = 'timer'; }
              else if (p.value === 'SCHEDULE') { g.mode = 'schedule'; }
            }
          }
          if (c.cmd === 'set_light_mode') M.light = p.value;
          if (c.cmd === 'set_fogger_mode') M.foggerMode = p.value === 'ON' ? 'MANUAL_ON' : (p.value === 'OFF' ? 'MANUAL_OFF' : 'AUTO');
          if (c.cmd === 'set_rooftop_mode') M.rooftopMode = p.value === 'ON' ? 'MANUAL_ON' : (p.value === 'OFF' ? 'MANUAL_OFF' : 'AUTO');
          if (c.cmd === 'set_heater_mode') M.heaterMode = (p.value === 'ON' || p.value === 'MANUAL_ON') ? 'MANUAL_ON' : ((p.value === 'OFF' || p.value === 'MANUAL_OFF') ? 'MANUAL_OFF' : 'AUTO');
          if (c.cmd === 'ack_alarm') M.acked = true;
          if (c.cmd === 'mute_alarm') M.mutedUntil = nowS + Number(p.value || 15) * 60;
          M.logs.unshift({ ts: nowS, code: c.cmd, kind: 'commands', text: `${c.cmd} ${JSON.stringify(p)}` });
        }
      }
      return { ok: true, role: r, id: c.id, state: 'applied', applied_at: nowS, result: 'applied' };
    }
    if (action === 'alarms') {
      return { ok: true, role: r, active: runMockAction('status').alarms, alarms: M.logs };
    }
    if (action === 'logs') {
      const tab = d.tab || 'telemetry';
      const rows = M.logs.length ? M.logs.map((x) => ({ ts: x.ts, code: x.code, text: x.text, status: 'applied' }))
        : [{ ts: nowS - 120, temp_in: 27.9, humidity: 61.5, stage: 2, info: `Demo row (${tab})` }];
      return { ok: true, role: r, tab, header: Object.keys(rows[0]), rows, next_offset: rows.length };
    }
    if (action === 'board') {
      const st = runMockAction('status');
      return { ok: true, role: r, board: st.board, gpio: ['SIM_LED (SIMULATED output)', 'SIM_INPUT (SIMULATED input)'], received: nowS };
    }
    if (action === 'gpio_status') {
      return { ok: true, role: r, board_online: true, last_report_ts: nowS, pins: JSON.parse(JSON.stringify(M.gpio)) };
    }
    if (action === 'gpio_set') {
      const p = M.gpio.find((x) => x.id === d.pin);
      if (!p) return { ok: false, error: 'unknown_pin' };
      if (!p.allow_write) return { ok: false, error: 'pin_read_only' };
      const val = String(d.value).toUpperCase() === 'HIGH' || d.value === true;
      p.desired = val; p.state = 'PENDING'; p.request_id = 'GD' + nowS; p.last_change_ts = nowS;
      setTimeout(() => { p.actual = val; p.state = 'CONFIRMED'; p.last_change_ts = Math.floor(Date.now() / 1000); }, 1200);
      return { ok: true, role: r, pin: p.id, desired: val, request_id: p.request_id, state: 'PENDING' };
    }
    if (action === 'schedule_get' || action === 'schedule_put' || action === 'schedule_action') {
      if (!M.sched) {
        const fans0 = () => Array.from({ length: 16 }, (_, i) => ({ id: i + 1, installed: i < 4, role: 'TEMP', mode: 'AUTO', group: 0, offset_c: 0 }));
        const days0 = Array.from({ length: 45 }, (_, idx) => {
          const dn = idx + 1;
          return {
            day: dn, label: `Day ${dn}`, production_phase: dn <= 14 ? 'brooding' : (dn <= 28 ? 'growing' : 'finisher'),
            target_c: dn <= 7 ? Number((33 - (dn - 1) * 0.4).toFixed(1)) : Number((30 - Math.min(28, dn - 7) * 0.35).toFixed(1)),
            critical_c: 38.0, critical_hyst_c: 2.0, temp_step_c: 1.0, temp_hyst_c: 0.5,
            temp_min_on_s: 30, temp_min_off_s: 30, temp_start_delay_s: 10, temp_rotate: true, temp_rotate_s: 0, use_age_curve: false,
            fan_count: 4, fan_mode: 'temp', cycle_on_s: 60, cycle_off_s: 240, cycle_stagger_s: 5, cycle_hot_above_c: 3.0, cycle_hot_hyst_c: 1.0, cycle_hot_fans: 0,
            fans: fans0(),
            rh_enable: false, rh_high_pct: 70.0, rh_hyst_pct: 5.0, rh_target_shift_c: 2.0,
            pad_rh_block_enable: false, pad_rh_block_pct: 85.0, pad_dry_enable: false, pad_dry_rh_on_pct: 40.0, pad_dry_rh_off_pct: 50.0,
            pad_enable: dn >= 15, pad_hot_enable: true, pad_hot_above_c: 3.0, pad_hot_hyst_c: 1.0, pad_abs_temp_enable: false, pad_temp_limit_c: 32.0,
            pad_min_fans: 1, pad_airflow_delay_s: 5, pad_dry_min_temp_c: 20.0, pad_pulse_on_s: 0, pad_pulse_off_s: 0, sump_debounce_s: 3,
            heater_enable: dn <= 14, heater_on_below_c: 5.0, heater_off_below_c: 2.0, heater_min_on_s: 10, heater_min_off_s: 10, heater_max_on_s: 0, heater_max_fans: 1,
            fogger_enable: dn >= 15, fogger_on_above_c: 4.0, fogger_hyst_c: 1.0, fogger_rh_block_enable: true, fogger_rh_block_pct: 80.0, fogger_pulse_on_s: 20, fogger_pulse_off_s: 120,
            rooftop_enable: dn >= 18, rooftop_on_above_c: 2.0, rooftop_hyst_c: 1.0, rooftop_min_on_s: 30, rooftop_min_off_s: 30,
            lights: [{ on_min: 360, off_min: 1080 }],
            ff_enable: true, ff_window_s: 600, ff_rise_c: 0.5, fb_on_s: 180, fb_off_s: 120,
            safe_min_c: 5.0, safe_max_c: 45.0, sensor_lost_s: 60, sensor_recover_s: 10, sample_interval_s: 60,
            manual_default_s: 14400, manual_max_s: 14400, alarm_banner: true, alarm_sound: true, alarm_auto_show: false
          };
        });
        M.sched = {
          version: 1, configured: true, mode: 'auto', status: 'RUNNING', auto_armed: false,
          placement_datetime: '', placement_epoch: nowS - 4 * 86400, manual_start_day: 1,
          start_epoch: nowS - 4 * 86400, anchor_day: 5, anchor_epoch: nowS - 1800,
          paused_at: 0, paused_accum_s: 0, current_day: 5, total_days: 45,
          last_applied_day: 5, last_applied_ts: nowS - 1800, last_saved_ts: nowS - 3600,
          events: [{ seq: 1, ts: nowS - 3600, day: 5, code: 'SCHED_STARTED_AUTO', actor: 'DEMO_ADMIN', text: 'Demo 45-Day Plan running at Day 5' }],
          days: days0
        };
      }
      const ms = M.sched;
      const parseDt = (s) => {
        if (!s) return 0;
        const m = /^(\d{4})-(\d{2})-(\d{2})[T ](\d{2}):(\d{2})$/.exec(String(s).trim());
        return m ? Math.floor(Date.UTC(+m[1], +m[2] - 1, +m[3], +m[4], +m[5]) / 1000) - 330 * 60 : null;
      };
      const fmtDt = (ep) => {
        if (!ep) return '';
        const x = new Date((ep + 330 * 60) * 1000);
        const p2 = (n) => (n < 10 ? '0' : '') + n;
        return `${x.getUTCFullYear()}-${p2(x.getUTCMonth() + 1)}-${p2(x.getUTCDate())}T${p2(x.getUTCHours())}:${p2(x.getUTCMinutes())}`;
      };
      const applyDayToDemoDoc = (dn) => {
        const dd = ms.days[dn - 1];
        if (!dd || !M.doc) return;
        M.doc.temp = Object.assign({}, M.doc.temp || {}, { target_c: dd.target_c, step_c: dd.temp_step_c, hysteresis_c: dd.temp_hyst_c });
        if (M.doc.limits) M.doc.limits.critical_temp_c = dd.critical_c;
        if (M.doc.fogger) M.doc.fogger.enable = !!dd.fogger_enable;
        if (M.doc.rooftop) M.doc.rooftop.enable = !!dd.rooftop_enable;
        if (M.doc.heater) M.doc.heater.enable = !!dd.heater_enable;
      };
      if ((action === 'schedule_put' || action === 'schedule_action') && r !== 'admin') {
        return { ok: false, error: 'forbidden' };
      }
      if (action === 'schedule_put') {
        if (d.base_version !== undefined && Number(d.base_version) !== ms.version) return { ok: false, error: 'version_conflict' };
        if (Array.isArray(d.days) && d.days.length === 45) ms.days = JSON.parse(JSON.stringify(d.days));
        if (d.mode) ms.mode = d.mode;
        if (d.placement_datetime !== undefined) {
          const ep = parseDt(d.placement_datetime);
          if (ep === null) return { ok: false, error: 'invalid_datetime' };
          ms.placement_datetime = d.placement_datetime; ms.placement_epoch = ep;
        }
        if (d.manual_start_day !== undefined) ms.manual_start_day = Number(d.manual_start_day) || 1;
        ms.configured = true; ms.version++; ms.last_saved_ts = nowS;
        ms.events.unshift({ seq: ms.events.length + 1, ts: nowS, day: ms.current_day || 0, code: 'SCHED_SAVED', actor: 'DEMO_ADMIN', text: 'Saved 45-Day Plan in Demo Admin' });
      } else if (action === 'schedule_action') {
        const op = d.op;
        if (op === 'start') {
          ms.mode = d.mode || ms.mode || 'auto';
          const ep = d.placement_datetime !== undefined ? parseDt(d.placement_datetime) : ms.placement_epoch;
          if (ms.mode === 'auto' && !(ep > 0)) return { ok: false, error: 'placement_required' };
          ms.placement_datetime = d.placement_datetime || ms.placement_datetime;
          ms.placement_epoch = ep || 0;
          ms.manual_start_day = Number(d.start_day || ms.manual_start_day || 1);
          if (ms.mode === 'auto' && nowS < ep) {
            ms.status = 'NOT_STARTED'; ms.auto_armed = true; ms.current_day = 0; ms.start_epoch = ep;
          } else {
            const dn = ms.mode === 'auto' ? Math.min(45, 1 + Math.floor((nowS - ep) / 86400)) : ms.manual_start_day;
            ms.status = 'RUNNING'; ms.auto_armed = false; ms.current_day = dn; ms.anchor_day = dn; ms.anchor_epoch = nowS; ms.start_epoch = nowS;
            ms.last_applied_day = dn; ms.last_applied_ts = nowS; applyDayToDemoDoc(dn);
          }
          ms.events.unshift({ seq: ms.events.length + 1, ts: nowS, day: ms.current_day, code: 'SCHED_STARTED', actor: 'DEMO_ADMIN', text: `Started schedule (${ms.mode}, Day ${ms.current_day})` });
        } else if (op === 'pause') {
          if (ms.status !== 'RUNNING') return { ok: false, error: 'not_running' };
          ms.status = 'PAUSED'; ms.paused_at = nowS;
          ms.events.unshift({ seq: ms.events.length + 1, ts: nowS, day: ms.current_day, code: 'SCHED_PAUSED', actor: 'DEMO_ADMIN', text: 'Paused schedule' });
        } else if (op === 'resume') {
          if (ms.status !== 'PAUSED') return { ok: false, error: 'not_paused' };
          ms.paused_at = 0; ms.status = 'RUNNING';
          ms.events.unshift({ seq: ms.events.length + 1, ts: nowS, day: ms.current_day, code: 'SCHED_RESUMED', actor: 'DEMO_ADMIN', text: 'Resumed schedule' });
        } else if (op === 'cancel') {
          ms.status = 'NOT_STARTED'; ms.auto_armed = false; ms.current_day = 0;
          ms.events.unshift({ seq: ms.events.length + 1, ts: nowS, day: 0, code: 'SCHED_CANCELLED', actor: 'DEMO_ADMIN', text: 'Cancelled schedule (template kept)' });
        } else if (op === 'set_day') {
          const td = Math.max(1, Math.min(45, Number(d.day || 1)));
          ms.status = 'RUNNING'; ms.auto_armed = false; ms.current_day = td; ms.anchor_day = td; ms.anchor_epoch = nowS;
          ms.last_applied_day = td; ms.last_applied_ts = nowS; applyDayToDemoDoc(td);
          ms.events.unshift({ seq: ms.events.length + 1, ts: nowS, day: td, code: 'SCHED_DAY_MANUAL_SET', actor: 'DEMO_ADMIN', text: `Switched to Day ${td}` });
        } else if (op === 'restore') {
          if (ms.current_day >= 1) applyDayToDemoDoc(ms.current_day);
          ms.events.unshift({ seq: ms.events.length + 1, ts: nowS, day: ms.current_day, code: 'SCHED_RESTORED', actor: 'DEMO_ADMIN', text: `Restored Day ${ms.current_day}` });
        }
        ms.version++;
      }
      const ad = ms.current_day >= 1 ? ms.days[ms.current_day - 1] : null;
      const ndNum = ms.current_day >= 1 && ms.current_day < 45 ? ms.current_day + 1 : (ms.current_day === 0 ? 1 : 0);
      const nd = ndNum ? ms.days[ndNum - 1] : null;
      const secNext = ms.auto_armed && ms.placement_epoch > nowS ? ms.placement_epoch - nowS : (ms.status === 'RUNNING' ? 84600 : null);
      return {
        ok: true, role: r, origin: 'cloud_demo', version: ms.version, configured: ms.configured, mode: ms.mode, status: ms.status,
        auto_armed: ms.auto_armed, placement_datetime: ms.placement_datetime || fmtDt(ms.placement_epoch), placement_epoch: ms.placement_epoch,
        manual_start_day: ms.manual_start_day, start_epoch: ms.start_epoch, start_datetime: fmtDt(ms.start_epoch),
        current_day: ms.current_day, total_days: 45, last_applied_day: ms.last_applied_day, last_applied_ts: ms.last_applied_ts,
        last_saved_ts: ms.last_saved_ts, board_now: nowS, tz_offset_min: 330, seconds_until_next_day: secNext,
        progress_pct: ms.current_day ? Number(((ms.current_day * 100) / 45).toFixed(1)) : 0,
        active_profile: ad ? { day: ad.day, label: ad.label, production_phase: ad.production_phase, target_c: ad.target_c, critical_c: ad.critical_c, fan_count: ad.fan_count, fan_mode: ad.fan_mode, pad_enable: ad.pad_enable, fogger_enable: ad.fogger_enable, rooftop_enable: ad.rooftop_enable, heater_enable: ad.heater_enable, rh_enable: ad.rh_enable, light_count: (ad.lights || []).length } : null,
        next_day_preview: nd ? { day: nd.day, label: nd.label, production_phase: nd.production_phase, target_c: nd.target_c, critical_c: nd.critical_c, fan_count: nd.fan_count, fan_mode: nd.fan_mode, cycle_on_s: nd.cycle_on_s, cycle_off_s: nd.cycle_off_s, rh_enable: nd.rh_enable, rh_high_pct: nd.rh_high_pct, pad_enable: nd.pad_enable, fogger_enable: nd.fogger_enable, rooftop_enable: nd.rooftop_enable, heater_enable: nd.heater_enable, light_count: (nd.lights || []).length } : null,
        overrides: { active: false, count: 0, items: [] },
        events: ms.events.slice(0, 25),
        days: JSON.parse(JSON.stringify(ms.days))
      };
    }
    return { ok: false, error: 'unknown_action' };
  }

  async function gasCall(action, data = {}) {
    if (DEMO) return runMockAction(action, data);
    if (!CFG.APPS_SCRIPT_URL) throw new Error('APPS_SCRIPT_URL not configured in config.js');
    const idempotentReads = new Set(['status', 'settings_get', 'schedule_get', 'command_status', 'alarms', 'logs', 'board', 'gpio_status', 'recent']);
    const maxAttempts = idempotentReads.has(action) ? 2 : 1;
    let lastErr = null;
    for (let attempt = 1; attempt <= maxAttempts; attempt++) {
      const ctrl = new AbortController();
      const timer = setTimeout(() => ctrl.abort(), 26000);
      try {
        const r = await fetch(CFG.APPS_SCRIPT_URL, {
          method: 'POST',
          headers: { 'Content-Type': 'text/plain;charset=utf-8' },
          body: JSON.stringify({ key: _getKey(), action, ...data }),
          signal: ctrl.signal
        });
        return await r.json();
      } catch (e) {
        lastErr = e;
        if (attempt < maxAttempts) {
          await new Promise((res) => setTimeout(res, 700));
        }
      } finally {
        clearTimeout(timer);
      }
    }
    throw lastErr || new Error('Apps Script request failed');
  }

  const CMD_CACHE = new Map();

  const ADAPTER = {
    caps: {
      env: 'cloud',
      envLabel: 'CLOUD · APPS SCRIPT',
      isCloud: true,
      pollMs: Number(CFG.POLL_MS) || 15000,
      cmdPollMs: Number(CFG.CMD_POLL_MS) || 5000,
      cmdPollMax: Math.max(6, Math.ceil((Number(CFG.CMD_TIMEOUT_S) || 180) / Math.max(1, (Number(CFG.CMD_POLL_MS) || 5000) / 1000))),
      supportsSchedule: true,
      supportsProfileBoard: false,
      supportsBackups: false,
      supportsImportReset: false,
      supportsQuickFanNames: false,
      supportsGpio: true,
      supportsSyncClock: true,
      supportsDemoToggle: true
    },
    getRole() { return DEMO ? demoRole() : ROLE; },
    isDemo() { return DEMO; },
    canControl() { return ['operator', 'admin'].includes(ADAPTER.getRole()); },
    canAdmin() { return ADAPTER.getRole() === 'admin'; },
    getKey: _getKey,
    setKey: _setKey,
    getMeta() {
      return {
        env: DEMO ? 'demo' : 'cloud',
        role: ADAPTER.getRole(),
        isDemo: DEMO,
        cloudOnline,
        boardOnline,
        lastReportTs,
        lastReportAgoS,
        cloudPending: !!SET_META.pending,
        pendingId: SET_META.pending_id,
        cloudVersion: SET_META.version,
        appliedVersion: SET_META.applied_version,
        uninitializedSettings: !!SET_META.uninitialized,
        configMissing,
        appsScriptUrl: CFG.APPS_SCRIPT_URL || '',
        cloudLogs: CLOUD_LOGS_CACHE
      };
    },
    getEnvBadge() {
      if (DEMO) return { text: 'OFFLINE DEMO', cls: 'badge demo' };
      return { text: 'CLOUD · APPS SCRIPT', cls: 'badge info' };
    },
    getFooterText() {
      if (DEMO) return 'Poultry SCADA · OFFLINE DEMO MODE (SIMULATED · No Cloud or Board Link)';
      return `Poultry SCADA · Cloud Apps Script ${cloudVersion || ''} · Boardsync Authority: MYIR Zynq-7000`;
    },
    getSidebarFoot() {
      return [
        DEMO ? 'Offline Demo (Simulated)' : 'Cloud · Google Apps Script',
        `Role: <code>${ADAPTER.getRole()}</code>`
      ];
    },
    getUiCopy() {
      return {
        defaultTunnel: 'Google Apps Script (Cloud API)',
        storagePath: 'Google Sheets + Board Sync',
        backupNote: '<div class="note-box" style="margin-top:6px"><b>NOT AVAILABLE IN CLOUD MODE:</b> Board filesystem backups, restore, import, and factory reset are restricted to the local MYIR controller HMI. Export JSON downloads the current cloud config snapshot.</div>',
        scheduleCloudHelp: 'Cloud Admin login can edit the Day 1–45 Farm Schedule, save templates, arm Placement Date or Manual mode, pause/resume, jump to a day, and restore settings (viewer & operator keys have read-only access).',
        authHelp: 'Enter your Apps Script viewer, operator, or admin key (stored only in this browser, never in code).',
        authPlaceholder: 'Paste viewer/operator/admin access key',
        daemonDownHtml: 'Cloud backend configuration issue.',
        connectingHtml: 'Cannot reach cloud backend.'
      };
    },
    setDemoMode(enable) {
      DEMO = !!enable;
      try { localStorage.setItem(DEMO_KEY, DEMO ? '1' : '0'); } catch (_) {}
      if (!DEMO && /[?&](mock|demo)=1/.test(window.location.search)) {
        const u = new URL(window.location.href);
        u.searchParams.delete('mock'); u.searchParams.delete('demo');
        try { window.history.replaceState(null, '', u.pathname + u.search + u.hash); } catch (_) {}
      }
      ROLE = DEMO ? demoRole() : 'unknown';
      cloudOnline = false;
      boardOnline = DEMO;
    },
    async request(path, opts = {}) {
      const method = (opts.method || 'GET').toUpperCase();
      const bodyObj = opts.body ? JSON.parse(opts.body) : {};
      try {
        if (path === '/health') {
          if (!DEMO && !CFG.APPS_SCRIPT_URL) {
            configMissing = true;
            return { ok: true, status: 200, data: { ok: true, daemon_up: false, config_missing: true } };
          }
          configMissing = false;
          if (!DEMO && navigator.onLine === false) throw new Error('Browser offline');
          return { ok: true, status: 200, data: { ok: true, service: DEMO ? 'CLOUD_DEMO' : 'CLOUD_APPS_SCRIPT', daemon_up: true, auth_required: true } };
        }

        if (path === '/api/state') {
          const r = await gasCall('status');
          if (!r || r.ok === false) {
            if (r && (r.error === 'auth' || r.error === 'unauthorized')) { ROLE = 'unknown'; cloudOnline = true; return { ok: false, status: 401, data: r }; }
            throw new Error((r && r.error) || 'Cloud status unavailable');
          }
          if (r.role) ROLE = r.role;
          cloudOnline = true;
          boardOnline = r.online !== false;
          lastReportTs = r.last_report_ts || null;
          lastReportAgoS = r.last_report_s_ago ?? null;
          cloudVersion = r.version || '9.0.0';
          return { ok: true, status: 200, data: normaliseCloudState(r) };
        }

        if (path === '/api/settings' && method === 'GET') {
          const r = await gasCall('settings_get');
          if (!r || r.ok === false) return { ok: false, status: r?.error === 'auth' ? 401 : 500, data: r };
          if (r.role) ROLE = r.role;
          const flat = contractToFlatSettings(r);
          SET_META = {
            doc: r.settings || {},
            version: Number(r.version || 0),
            applied_version: Number(r.applied_version || 0),
            pending: !!r.pending,
            pending_id: r.pending_id || null,
            uninitialized: !!flat.uninitialized
          };
          return { ok: true, status: 200, data: flat };
        }

        if (path === '/api/settings' && method === 'PUT') {
          if (!ADAPTER.canAdmin()) return { ok: false, status: 403, data: { ok: false, msg: 'Administrator key required to save settings in Cloud Mode.' } };
          if (SET_META.uninitialized) return { ok: false, status: 409, data: { ok: false, msg: 'Cloud settings are uninitialized. Sync from MYIR board first.' } };
          const doc = flatToContractSettings(bodyObj, SET_META.doc);
          const r = await gasCall('settings_put', { settings: doc, base_version: SET_META.version });
          if (!r || r.ok === false) {
            const code = r?.error === 'version_conflict' ? 409 : 422;
            return { ok: false, status: code, data: { ok: false, msg: r?.error || 'Settings rejected' } };
          }
          SET_META.pending = true;
          SET_META.pending_id = r.id;
          SET_META.version = Number(r.version || SET_META.version + 1);
          return { ok: true, status: 200, data: { ok: true, id: r.id, version: r.version, queued: true } };
        }

        if (path === '/api/profile') {
          if (method === 'GET') {
            let p = {};
            try { p = JSON.parse(localStorage.getItem(PROFILE_STORAGE) || '{}'); } catch (_) {}
            return { ok: true, status: 200, data: Object.assign({ version: 1 }, p) };
          }
          try { localStorage.setItem(PROFILE_STORAGE, JSON.stringify(bodyObj)); } catch (_) {}
          return { ok: true, status: 200, data: Object.assign({ ok: true, version: (bodyObj.base_version || 1) + 1 }, bodyObj) };
        }

        if (path.startsWith('/api/events')) {
          const u = new URL('http://local' + path);
          const reqTab = u.searchParams.get('tab') || 'commands';
          const offset = Number(u.searchParams.get('offset') || 0);
          const [alr, lgr] = await Promise.all([
            gasCall('alarms', { n: 60 }).catch(() => ({ ok: false })),
            gasCall('logs', { tab: reqTab, n: 100, offset }).catch(() => ({ ok: false }))
          ]);
          const list = [];
          if (alr && alr.ok && Array.isArray(alr.alarms)) {
            alr.alarms.forEach((a) => list.push({
              ts: a.ts || a.received,
              code: a.id || a.name || 'ALARM',
              kind: 'ALARM',
              text: `${a.level || ''} ${a.text || a.state || a.status || ''}`.trim()
            }));
          }
          if (lgr && lgr.ok && Array.isArray(lgr.rows)) {
            CLOUD_LOGS_CACHE = { tab: reqTab, header: lgr.header || [], rows: lgr.rows, next_offset: lgr.next_offset || lgr.rows.length };
            lgr.rows.forEach((row) => {
              const kind = reqTab.toUpperCase();
              const ts = row.ts || row.queued_at || row.requested_at || row.received;
              const code = row.cmd || row.key || row.id || row.code || kind;
              const text = row.text || row.result || row.args || (row.temp_in != null ? `Temp ${row.temp_in}°C · RH ${row.humidity ?? '—'}%` : JSON.stringify(row));
              list.push({ ts, code, kind, text: String(text).slice(0, 180) });
            });
          }
          list.sort((a, b) => Number(a.ts || 0) - Number(b.ts || 0));
          return { ok: true, status: 200, data: { ok: true, events: list, cloudTab: CLOUD_LOGS_CACHE } };
        }

        if (path === '/api/net') {
          const [br, gr] = await Promise.all([
            gasCall('board').catch(() => ({ ok: false })),
            gasCall('gpio_status').catch(() => ({ ok: false }))
          ]);
          const bd = (br && br.ok && br.board) || {};
          return {
            ok: true,
            status: 200,
            data: {
              ok: true,
              eth0: bd.ip ? 'up' : 'unknown',
              ip: bd.ip || 'Cloud Linked',
              gw: bd.gw || '—',
              usb_tunnel: 'NOT APPLICABLE IN CLOUD MODE',
              offline_mode: false,
              internet: true,
              cloud_ok: cloudOnline,
              board: bd,
              gpio_lines: (br && br.gpio) || [],
              gpio_pins: (gr && gr.ok && Array.isArray(gr.pins)) ? gr.pins : [],
              gpio_online: !!(gr && gr.board_online)
            }
          };
        }

        if (path === '/api/command' && method === 'POST') {
          if (!ADAPTER.canControl()) return { ok: false, status: 403, data: { ok: false, msg: 'Operator or Admin key required to issue commands.' } };
          const cmd = bodyObj.cmd;
          const args = {};
          if (bodyObj.channel !== undefined) args.channel = bodyObj.channel;
          if (bodyObj.value !== undefined) args.value = bodyObj.value;
          if (bodyObj.duration_s !== undefined) args.duration_s = bodyObj.duration_s;
          if (cmd === 'sync_clock' && args.value === undefined) args.value = Math.floor(Date.now() / 1000);
          const r = await gasCall('command', { cmd, args });
          if (!r || r.ok === false) return { ok: false, status: r?.error === 'forbidden' ? 403 : 422, data: { ok: false, msg: r?.error || 'Command rejected' } };
          CMD_CACHE.set(r.id, r);
          return { ok: true, status: 202, data: { ok: true, id: r.id, state: 'queued' } };
        }

        if (path.startsWith('/api/command/') && method === 'GET') {
          const id = decodeURIComponent(path.slice('/api/command/'.length));
          const r = await gasCall('command_status', { id });
          if (!r || r.ok === false) return { ok: false, status: 404, data: r };
          return { ok: true, status: 200, data: { ok: true, id, state: r.state, msg: r.result || r.error || '', source: DEMO ? 'DEMO' : 'ONLINE_WEB' } };
        }

        if (path === '/api/ack' && method === 'POST') {
          if (!ADAPTER.canControl()) return { ok: false, status: 403, data: { ok: false, msg: 'Operator key required to acknowledge or mute alarms.' } };
          let res;
          if (bodyObj.mute_min != null && Number(bodyObj.mute_min) > 0) {
            res = await gasCall('command', { cmd: 'mute_alarm', args: { value: Number(bodyObj.mute_min) } });
          } else {
            res = await gasCall('command', { cmd: 'ack_alarm', args: { value: String(bodyObj.id || 'all') } });
          }
          if (!res || res.ok === false) return { ok: false, status: 422, data: { ok: false, msg: res?.error || 'Failed' } };
          return { ok: true, status: 200, data: { ok: true, id: res.id, queued: true } };
        }

        if (path === '/api/gpio/set' && method === 'POST') {
          if (!ADAPTER.canControl()) return { ok: false, status: 403, data: { ok: false, msg: 'Operator key required for GPIO.' } };
          const r = await gasCall('gpio_set', { pin: bodyObj.pin, value: bodyObj.value });
          if (!r || r.ok === false) return { ok: false, status: 422, data: { ok: false, msg: r?.error || 'GPIO rejected' } };
          return { ok: true, status: 202, data: r };
        }

        if (path === '/api/config/export') {
          const bundle = { exported_at: new Date().toISOString(), source: 'cloud', settings: SET_META.doc || {}, role: ADAPTER.getRole() };
          return { ok: true, status: 200, data: bundle, text: JSON.stringify(bundle, null, 2) };
        }

        if (path === '/api/config/backups') {
          return { ok: true, status: 200, data: { ok: true, backups: [] } };
        }

        if (path === '/api/schedule' && method === 'GET') {
          const r = await gasCall('schedule_get');
          if (!r || r.ok === false) return { ok: false, status: r?.error === 'auth' ? 401 : (r?.error === 'forbidden' ? 403 : 500), data: r };
          if (r.role) ROLE = r.role;
          return { ok: true, status: 200, data: r };
        }

        if (path === '/api/schedule' && method === 'PUT') {
          if (!ADAPTER.canAdmin()) return { ok: false, status: 403, data: { ok: false, msg: 'Administrator key required to edit and save the 45-Day Schedule in Cloud Mode.' } };
          const r = await gasCall('schedule_put', bodyObj);
          if (!r || r.ok === false) {
            const st = r?.error === 'forbidden' ? 403 : (r?.error === 'version_conflict' || r?.error === 'confirm_required' ? 409 : 422);
            return { ok: false, status: st, data: { ok: false, msg: r?.error || 'Schedule save rejected' } };
          }
          return { ok: true, status: 200, data: r };
        }

        const schedActMatch = /^\/api\/schedule\/(start|pause|resume|cancel|set_day|restore)$/.exec(path);
        if (schedActMatch && method === 'POST') {
          if (!ADAPTER.canAdmin()) return { ok: false, status: 403, data: { ok: false, msg: 'Administrator key required to control the 45-Day Schedule in Cloud Mode.' } };
          const r = await gasCall('schedule_action', Object.assign({ op: schedActMatch[1] }, bodyObj));
          if (!r || r.ok === false) {
            const st = r?.error === 'forbidden' ? 403 : (r?.error === 'confirm_required' || r?.error === 'not_running' || r?.error === 'not_paused' || r?.error === 'no_active_day' ? 409 : 422);
            return { ok: false, status: st, data: { ok: false, msg: r?.error || 'Schedule action failed' } };
          }
          return { ok: true, status: 200, data: r };
        }

        if (path.startsWith('/api/schedule') || path.startsWith('/api/config/')) {
          return { ok: false, status: 501, data: { ok: false, not_available_in_cloud: true, msg: 'NOT AVAILABLE IN CLOUD MODE — Board-local feature (MYIR USB HMI required).' } };
        }

        return { ok: false, status: 404, data: { ok: false, msg: `Unsupported endpoint ${path}` } };
      } catch (e) {
        cloudOnline = false;
        throw e;
      }
    }
  };
