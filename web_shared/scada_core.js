  // ============================================================================
  // SHARED SCADA CORE (rendered identically on Local USB HMI and Cloud Website)
  // Expects ADAPTER in enclosing scope. Contains zero transport secrets/URLs.
  // ============================================================================
  const $ = (s, e = document) => e.querySelector(s);
  const $$ = (s, e = document) => [...e.querySelectorAll(s)];
  const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
  }[c]));
  const clone = (o) => JSON.parse(JSON.stringify(o));

  const apiFetch = (path, opts) => ADAPTER.request(path, opts);
  const getKey = () => ADAPTER.getKey();
  const setKey = (k) => ADAPTER.setKey(k);

  const THEME_STORAGE = 'poultry_usb_hmi_theme';
  const TREND_MAX = 60;

  let activeTab = 'overview';
  let activeCat = 'all';
  let alarmHistFilter = 'all';
  let eventKindFilter = 'all';
  let eventSearch = '';
  let cloudLogTab = 'commands';
  let gpioPins = [];
  let gpioPending = false;
  let fanFilter = 'all';
  let fanGroupFilter = 'all';
  let openQuickCfgFan = null;
  const TAB_TITLES = {
    overview: 'Farm Overview',
    monitoring: 'Live Shed Status',
    fans: 'Fans (16)',
    feeders: 'Feeding System (6)',
    ventilation: 'Ventilation Timing',
    climate: 'Temperature & Humidity',
    cooling_heating: 'Cooling & Heating',
    water: 'Water Management',
    lighting: 'Lighting',
    gp: 'General Purpose Outputs (5)',
    power: 'Power Monitor',
    schedule: 'Farm Schedule (45d Plan)',
    alarms: 'Alarm Management',
    events: 'Event History',
    settings: 'More Settings',
    diagnostics: 'Board Diagnostics',
    relay: 'GPIO & Pin Matrix',
    help: 'Help / How to Use'
  };
  const MOBILE_STRIP_TABS = [
    ['overview', 'Overview'], ['climate', 'Temp/RH'], ['fans', 'Fans (16)'],
    ['ventilation', 'Air'], ['cooling_heating', 'Cool/Heat'], ['water', 'Water'],
    ['feeders', 'Feeders'], ['lighting', 'Lights'], ['gp', 'GP Out'], ['relay', 'GPIO'], ['power', 'Power'],
    ['schedule', '45d Plan'], ['alarms', 'Alarms'], ['settings', 'More Set'],
    ['help', 'Help']
  ];
  const FORM_TABS = ['settings', 'ventilation', 'climate', 'cooling_heating', 'water', 'feeders', 'lighting', 'gp', 'autopilot', 'program', 'farm'];
  const FEEDER_IDS = ['main_feeder', 'feed_line1', 'feed_line2', 'feed_line3', 'feed_line4', 'feed_line5'];
  const GP_IDS = ['gp1', 'gp2', 'gp3', 'gp4', 'gp5'];
  let moreSettingsOpen = false;
  let schedShowExtraDays = true;
  let schedTableFilter = 'all';
  let schedDiffPrevMode = false;
  let schedCmpOnlyDiffs = false;
  let schedMobCards = false;
  let state = null;
  let events = [];
  let backups = [];
  let trendPoints = [];
  let savedSettings = null;
  let draftSettings = null;
  let draftFanPool = defaultFanPool();
  let savedProfile = defaultProfile();
  let draftProfile = defaultProfile();
  let cfgLoaded = false;
  let savedSched = null;
  let draftSched = null;
  let schedLoaded = false;
  let schedDirty = false;
  let schedSaving = false;
  let schedSelectedDay = 1;
  let schedCmpA = 1;
  let schedCmpB = 2;
  let schedCopyFromDay = 1;
  let schedAutoCopyNext = true;
  let schedTouchedDays = new Set([1]);
  let schedValErrors = [];
  let schedLastSyncMs = 0;
  let schedNextSecAtSync = null;
  let lastSchedFetchMs = 0;
  let netInfo = null;
  let lastNetFetchMs = 0;
  let connected = false;
  let busy = false;
  let saving = false;
  let dirty = false;
  let valErrors = [];
  let valFieldErrors = {};
  let retryDelayMs = 2000;
  let consecutivePollFailures = 0;
  let pollTimer = null;
  let lastEventFetchMs = 0;
  let lastPollOkMs = 0;
  let lastErrKind = null; // 'auth' | 'daemon_down' | 'offline' | null
  let pendingOps = new Set();
  let lastAlarmIds = '';
  let importPreview = null;

  function defaultFanPool() {
    return Array.from({ length: 16 }, (_, i) => ({
      id: i + 1, installed: true, role: 'TEMP', mode: 'AUTO', group: 0, offset_c: 0
    }));
  }

  function defaultSensorsCfg() {
    return [
      { id: 'sensor1', name: 'RS485 1', type: 'rs485', installed: false, include_in_avg: true, slave_addr: 1 },
      { id: 'sensor2', name: 'RS485 2', type: 'rs485', installed: false, include_in_avg: true, slave_addr: 2 },
      { id: 'sensor3', name: 'RS485 3', type: 'rs485', installed: false, include_in_avg: true, slave_addr: 3 },
      { id: 'sensor4', name: 'IIC1', type: 'i2c_sht30', installed: true, include_in_avg: true, slave_addr: 68 }
    ];
  }

  function normSensorsCfg(sObj) {
    const def = defaultSensorsCfg();
    const raw = Array.isArray(sObj?.sensors) ? sObj.sensors : [];
    return def.map((d, idx) => {
      const r = raw.find((x) => x && x.id === d.id) || raw[idx] || {};
      const inst = typeof r.installed === 'boolean' ? r.installed : d.installed;
      return {
        id: d.id,
        name: r.name || d.name,
        type: d.type,
        installed: inst,
        include_in_avg: inst ? (r.include_in_avg !== false) : false,
        slave_addr: Number.isFinite(Number(r.slave_addr)) ? Math.max(1, Math.min(247, Math.round(Number(r.slave_addr)))) : d.slave_addr
      };
    });
  }

  function defaultGpCfg() {
    return GP_IDS.map((id, idx) => ({
      id,
      name: `GP Out ${idx + 1}`,
      note: '',
      mode: 'off',
      manual_on: false,
      timer_on_s: 60,
      timer_off_s: 60,
      timer_repeat: false,
      schedule: []
    }));
  }

  function normGpCfg(sObj) {
    const def = defaultGpCfg();
    const raw = Array.isArray(sObj?.gp) ? sObj.gp : [];
    return def.map((d, idx) => {
      const r = raw.find((x) => x && x.id === d.id) || raw[idx] || {};
      const m = ['off', 'manual', 'timer', 'schedule'].includes(String(r.mode || '').toLowerCase())
        ? String(r.mode).toLowerCase() : d.mode;
      const sched = Array.isArray(r.schedule) ? r.schedule.slice(0, 4).map((w) => ({
        on_min: Math.max(0, Math.min(1439, Math.round(Number(w?.on_min ?? 360)))),
        off_min: Math.max(0, Math.min(1439, Math.round(Number(w?.off_min ?? 420))))
      })) : [];
      return {
        id: d.id,
        name: String(r.name || d.name).slice(0, 31),
        note: String(r.note || '').slice(0, 63),
        mode: m,
        manual_on: !!r.manual_on,
        timer_on_s: Math.max(1, Math.min(604800, Math.round(Number(r.timer_on_s ?? d.timer_on_s) || 60))),
        timer_off_s: Math.max(0, Math.min(604800, Math.round(Number(r.timer_off_s ?? d.timer_off_s) || 0))),
        timer_repeat: !!r.timer_repeat,
        schedule: sched
      };
    });
  }

  function normFeedersCfg(sObj, pObj) {
    const rawS = Array.isArray(sObj?.feeders) ? sObj.feeders : [];
    const rawP = Array.isArray(pObj?.feeders) ? pObj.feeders : [];
    return FEEDER_IDS.map((id, idx) => {
      const rs = rawS.find((x) => x && x.id === id) || rawS[idx];
      const rp = rawP[idx];
      const inst = rs && typeof rs.installed === 'boolean' ? rs.installed : (rp ? rp.enabled !== false : true);
      return { id, installed: inst };
    });
  }

  function defaultProfile() {
    return {
      version: 1,
      farm_name: 'Local Poultry Farm',
      house_name: 'House 1',
      bird_count: 0,
      house_dimensions: '',
      production_phase: 'brooding',
      temp_unit: 'C',
      humidity_unit: '%RH',
      fan_names: Array.from({ length: 16 }, (_, i) => `Fan ${i + 1}`),
      feeders: FEEDER_IDS.map((_, idx) => ({
        id: idx,
        name: idx === 0 ? 'Main Feeder' : `Feeder Line ${idx}`,
        enabled: true,
        capacity_kg: 0,
        note: ''
      })),
      alarm_sound: true,
      alarm_banner: true,
      alarm_auto_show: false,
      sensor_labels: ['RS485 1', 'RS485 2', 'RS485 3', 'IIC1'],
      hmi_refresh_ms: 2000,
      notes: ''
    };
  }

  function applyTheme(t) {
    const mode = t === 'light' ? 'light' : 'dark';
    document.documentElement.dataset.theme = mode;
    try { localStorage.setItem(THEME_STORAGE, mode); } catch (_) {}
  }
  try {
    const savedTheme = localStorage.getItem(THEME_STORAGE);
    applyTheme(savedTheme === 'light' ? 'light' : 'dark');
  } catch (_) {
    applyTheme('dark');
  }
  $('#themeBtn').onclick = () => applyTheme(document.documentElement.dataset.theme === 'light' ? 'dark' : 'light');

  if ($('#demoBtn')) {
    $('#demoBtn').onclick = () => {
      if (!ADAPTER.caps.supportsDemoToggle) return;
      const next = !ADAPTER.isDemo();
      ADAPTER.setDemoMode(next);
      state = null;
      savedSettings = null;
      draftSettings = null;
      cfgLoaded = false;
      trendPoints = [];
      netInfo = null;
      lastErrKind = null;
      retryDelayMs = ADAPTER.caps.pollMs || 2000;
      showCmd(next ? 'Switched to Offline Demo Mode (SIMULATED preview data only)' : 'Switched to Cloud Mode (Google Apps Script)', 'ok');
      pollNow();
    };
  }

  function promptKey(msg) {
    if (ADAPTER.isDemo()) {
      window.alert('Offline Demo Mode is active using SIMULATED data. Switch to Cloud Mode to configure a live access key.');
      return;
    }
    const promptTxt = msg || (ADAPTER.caps.isCloud ? 'Enter Cloud Apps Script access key (viewer/operator/admin):' : 'Enter USB HMI access key:');
    const k = window.prompt(promptTxt, getKey());
    if (k !== null) {
      setKey(k.trim());
      lastErrKind = null;
      retryDelayMs = ADAPTER.caps.pollMs || 2000;
      cfgLoaded = false;
      pollNow();
    }
  }
  $('#keyBtn').onclick = () => promptKey();

  function isSim() { return ADAPTER.isDemo() || !!(state && (state.io_backend === 'sim' || state.operating_mode === 'SIMULATION')); }
  function simTag() { return isSim() ? '<span class="sim-tag">SIMULATION</span>' : ''; }

  function getOperatingModeInfo() {
    if (!connected || !state || (ADAPTER.caps.isCloud && !ADAPTER.isDemo() && state.board_online === false)) {
      const reason = ADAPTER.caps.isCloud && state && state.board_online === false
        ? `Board offline in cloud sync (last sync ${fmtTs(state.last_report_ts)})`
        : (lastErrKind === 'daemon_down'
            ? 'Local HMI server reachable, but controller daemon is not responding'
            : (lastErrKind === 'auth'
                ? 'Controller authentication required (enter local access key)'
                : 'Controller link offline — cannot read live board state'));
      return { mode: 'HARDWARE DISCONNECTED', badgeCls: 'badge bad', bannerCls: 'banner sim-banner mode-bad', showBanner: true, reason };
    }
    if (isSim()) {
      const reason = ADAPTER.isDemo()
        ? 'Offline Demo simulation active (synthetic telemetry; no MYIR board or relays)'
        : (state.operating_reason || 'Board daemon running in --sim mode (synthetic sensors & virtual IO; real hardware mode unavailable/disabled)');
      return { mode: 'SIMULATION', badgeCls: 'badge sim', bannerCls: 'banner sim-banner', showBanner: true, reason };
    }
    const sens = state.sensor || {};
    const alarms = Array.isArray(state.alarms) ? state.alarms : [];
    const safeMode = state.operating_mode === 'SAFE MODE' || !!(state.estop && state.estop.tripped) || !!state.failsafe_settings || state.healthy === false;
    if (safeMode) {
      const reason = state.operating_reason || (state.estop && state.estop.tripped ? 'Hardware E-Stop open — failsafe outputs forced' : 'Controller in fail-safe / degraded hardware state');
      return { mode: 'SAFE MODE', badgeCls: 'badge bad', bannerCls: 'banner sim-banner mode-bad', showBanner: true, reason };
    }
    const sensFault = state.operating_mode === 'SENSOR FAULT' || sens.valid === false || !!sens.selected_fault || alarms.some((a) => a.id === 'sensor_lost' || a.id === 'sensor_fault');
    if (sensFault) {
      const reason = state.operating_reason || (sens.valid === false ? 'All selected RS485 sensors faulted — fallback active' : 'Selected RS485 sensor fault detected');
      return { mode: 'SENSOR FAULT', badgeCls: 'badge warn', bannerCls: 'banner sim-banner', showBanner: true, reason };
    }
    const confirmedBackend = state.io_backend && !['sim', 'cloud_sync', 'unknown', 'TODO_USER', 'none'].includes(String(state.io_backend));
    const hwConfirmed = confirmedBackend && state.operating_mode === 'HARDWARE CONNECTED' && state.healthy !== false;
    if (!hwConfirmed) {
      const reason = state.operating_reason || 'Real FPGA / RS485 hardware not confirmed — do not treat readings as live hardware';
      return { mode: 'HARDWARE DISCONNECTED', badgeCls: 'badge bad', bannerCls: 'banner sim-banner mode-bad', showBanner: true, reason };
    }
    return {
      mode: 'HARDWARE CONNECTED',
      badgeCls: 'badge ok',
      bannerCls: 'banner sim-banner',
      showBanner: false,
      reason: state.operating_reason || 'Live FPGA AXI GPIO + RS485 Modbus hardware active'
    };
  }

  function activeUnit() {
    const p = (activeTab === 'settings' && draftProfile) ? draftProfile : savedProfile;
    return p && p.temp_unit === 'F' ? 'F' : 'C';
  }
  function cToDisp(c) {
    if (c == null || Number.isNaN(Number(c))) return null;
    const n = Number(c);
    return activeUnit() === 'F' ? Math.round((n * 9 / 5 + 32) * 10) / 10 : Math.round(n * 10) / 10;
  }
  function dispToC(v) {
    const n = Number(v);
    if (Number.isNaN(n)) return NaN;
    return activeUnit() === 'F' ? Math.round(((n - 32) * 5 / 9) * 10) / 10 : Math.round(n * 10) / 10;
  }
  function dToDisp(dc) {
    if (dc == null || Number.isNaN(Number(dc))) return null;
    const n = Number(dc);
    return activeUnit() === 'F' ? Math.round((n * 9 / 5) * 10) / 10 : Math.round(n * 10) / 10;
  }
  function dispToD(v) {
    const n = Number(v);
    if (Number.isNaN(n)) return NaN;
    return activeUnit() === 'F' ? Math.round((n * 5 / 9) * 10) / 10 : Math.round(n * 10) / 10;
  }
  function uLabel() { return activeUnit() === 'F' ? '°F' : '°C'; }
  function fmtTemp(c) {
    const v = cToDisp(c);
    return v == null ? '—' : `${v} ${uLabel()}`;
  }
  function fmtTs(epochSec) {
    if (!epochSec) return '—';
    const d = new Date(Number(epochSec) * 1000);
    return Number.isNaN(d.getTime()) ? '—' : d.toLocaleString();
  }
  function fmtDur(sec) {
    const s = Math.max(0, Math.floor(Number(sec) || 0));
    const h = Math.floor(s / 3600);
    const m = Math.floor((s % 3600) / 60);
    const r = s % 60;
    if (h > 0) return `${h}h ${String(m).padStart(2, '0')}m ${String(r).padStart(2, '0')}s`;
    if (m > 0) return `${m}m ${String(r).padStart(2, '0')}s`;
    return `${r}s`;
  }
  function minToHHMM(m) {
    const mm = Math.max(0, Math.min(1439, Number(m) || 0));
    const h = String(Math.floor(mm / 60)).padStart(2, '0');
    const mi = String(mm % 60).padStart(2, '0');
    return `${h}:${mi}`;
  }
  function hhmmToMin(s) {
    const m = /^(\d{2}):(\d{2})$/.exec(String(s || ''));
    if (!m) return NaN;
    const hh = Number(m[1]), mi = Number(m[2]);
    return (hh >= 0 && hh <= 23 && mi >= 0 && mi <= 59) ? (hh * 60 + mi) : NaN;
  }
  function computeAgeDays(dateStr) {
    if (!/^\d{4}-\d{2}-\d{2}$/.test(dateStr || '')) return null;
    const parts = dateStr.split('-').map(Number);
    const y = parts[0], mo = parts[1], da = parts[2];
    const start = Date.UTC(y, mo - 1, da);
    const chk = new Date(start);
    if (chk.getUTCFullYear() !== y || chk.getUTCMonth() !== mo - 1 || chk.getUTCDate() !== da) return null;
    const now = new Date();
    const today = Date.UTC(now.getFullYear(), now.getMonth(), now.getDate());
    return Math.max(0, Math.floor((today - start) / 86400000));
  }
  function dateFromAgeDays(days) {
    const d = new Date();
    d.setDate(d.getDate() - Math.max(0, Math.min(3650, Math.round(Number(days) || 0))));
    const y = d.getFullYear();
    const m = String(d.getMonth() + 1).padStart(2, '0');
    const dd = String(d.getDate()).padStart(2, '0');
    return `${y}-${m}-${dd}`;
  }
  function getLiveAgeDays() {
    if (state && state.age_days != null && Number(state.age_days) >= 0) return Number(state.age_days);
    return computeAgeDays(savedSettings?.flock_start_date);
  }

  function showCmd(msg, cls = '', stickyMs = 6000) {
    const b = $('#cmdBar');
    b.hidden = !msg;
    b.className = 'banner cmd-banner' + (cls ? ' ' + cls : '');
    b.textContent = msg;
    if (msg && stickyMs > 0) {
      setTimeout(() => { if (b.textContent === msg) b.hidden = true; }, stickyMs);
    }
  }

  function playAlertTone() {
    try {
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return;
      const ctx = new AC();
      const osc = ctx.createOscillator();
      const gain = ctx.createGain();
      osc.type = 'triangle';
      osc.frequency.value = 880;
      gain.gain.value = 0.06;
      osc.connect(gain);
      gain.connect(ctx.destination);
      osc.start();
      setTimeout(() => { osc.stop(); ctx.close(); }, 180);
    } catch (_) {}
  }

  // apiFetch delegates cleanly to ADAPTER.request(path, opts) defined by the active environment adapter.

  function normFanSlot(f, i) {
    return {
      id: i + 1,
      installed: f ? !!f.installed : true,
      role: f && f.role === 'CYCLE' ? 'CYCLE' : 'TEMP',
      mode: f && ['AUTO', 'MANUAL_ON', 'MANUAL_OFF'].includes(f.mode) ? f.mode : 'AUTO',
      group: f ? Math.max(0, Math.min(4, Number(f.group || 0))) : 0,
      offset_c: f ? Number(f.offset_c || 0) : 0
    };
  }

  function syncFanPoolFromSettings(s, pool) {
    const out = clone(pool || defaultFanPool());
    const cur = Array.isArray(s.fans) ? s.fans : [];
    for (let i = 0; i < cur.length && i < 16; i++) {
      out[i] = normFanSlot(cur[i], i);
    }
    return out;
  }

  function normFans(s, pool) {
    const cnt = Math.max(1, Math.min(16, Number(s.fan_count || (Array.isArray(s.fans) ? s.fans.length : 16) || 16)));
    const cur = Array.isArray(s.fans) ? s.fans : [];
    const src = pool && pool.length === 16 ? pool : defaultFanPool();
    const res = [];
    for (let i = 0; i < cnt; i++) {
      res.push(normFanSlot(cur[i] || src[i], i));
    }
    return res;
  }

  function updateDirtyFlag() {
    if (!savedSettings || !draftSettings) { dirty = false; }
    else {
      dirty = (JSON.stringify(savedSettings) !== JSON.stringify(draftSettings)) ||
              (JSON.stringify(savedProfile) !== JSON.stringify(draftProfile));
    }
    $('#settingsTabBtn').classList.toggle('dirty', dirty);
  }

  function computeCategoryDiffs() {
    const diffs = {};
    if (!savedSettings || !draftSettings || !savedProfile || !draftProfile) return diffs;
    const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);
    const countDiffs = (pairs) => pairs.reduce((n, [a, b]) => n + (eq(a, b) ? 0 : 1), 0);

    const s0 = savedSettings, s1 = draftSettings, p0 = savedProfile, p1 = draftProfile;
    const catChecks = {
      A: [
        [p0.farm_name, p1.farm_name], [p0.house_name, p1.house_name], [p0.bird_count, p1.bird_count],
        [p0.house_dimensions, p1.house_dimensions], [s0.flock_start_date, s1.flock_start_date],
        [p0.production_phase, p1.production_phase], [p0.temp_unit, p1.temp_unit], [p0.humidity_unit, p1.humidity_unit]
      ],
      B: [
        [s0.target_c, s1.target_c], [s0.critical_c, s1.critical_c], [s0.critical_hyst_c, s1.critical_hyst_c],
        [s0.temp_step_c, s1.temp_step_c], [s0.temp_hyst_c, s1.temp_hyst_c], [s0.temp_min_on_s, s1.temp_min_on_s],
        [s0.temp_min_off_s, s1.temp_min_off_s], [s0.temp_start_delay_s, s1.temp_start_delay_s],
        [s0.temp_rotate_s, s1.temp_rotate_s], [s0.temp_rotate, s1.temp_rotate], [s0.cycle_on_s, s1.cycle_on_s],
        [s0.cycle_off_s, s1.cycle_off_s], [s0.cycle_hot_above_c, s1.cycle_hot_above_c],
        [s0.cycle_hot_hyst_c, s1.cycle_hot_hyst_c], [s0.cycle_hot_fans, s1.cycle_hot_fans],
        [s0.use_age_curve, s1.use_age_curve], [s0.curve, s1.curve]
      ],
      C: [
        [s0.rh_enable, s1.rh_enable], [s0.rh_high_pct, s1.rh_high_pct], [s0.rh_hyst_pct, s1.rh_hyst_pct],
        [s0.rh_target_shift_c, s1.rh_target_shift_c], [s0.pad_rh_block_enable, s1.pad_rh_block_enable],
        [s0.pad_rh_block_pct, s1.pad_rh_block_pct], [s0.pad_dry_enable, s1.pad_dry_enable],
        [s0.pad_dry_rh_on_pct, s1.pad_dry_rh_on_pct], [s0.pad_dry_rh_off_pct, s1.pad_dry_rh_off_pct]
      ],
      D: [
        [s0.fan_count, s1.fan_count], [s0.fan_mode, s1.fan_mode], [s0.cycle_stagger_s, s1.cycle_stagger_s],
        [s0.fans, s1.fans], [p0.fan_names, p1.fan_names]
      ],
      E: [
        [s0.pad_enable, s1.pad_enable], [s0.pad_hot_enable, s1.pad_hot_enable], [s0.pad_hot_above_c, s1.pad_hot_above_c],
        [s0.pad_hot_hyst_c, s1.pad_hot_hyst_c], [s0.pad_abs_temp_enable, s1.pad_abs_temp_enable],
        [s0.pad_temp_limit_c, s1.pad_temp_limit_c], [s0.pad_min_fans, s1.pad_min_fans],
        [s0.pad_airflow_delay_s, s1.pad_airflow_delay_s], [s0.pad_dry_min_temp_c, s1.pad_dry_min_temp_c],
        [s0.pad_pulse_on_s, s1.pad_pulse_on_s], [s0.pad_pulse_off_s, s1.pad_pulse_off_s],
        [s0.sump_debounce_s, s1.sump_debounce_s],
        [s0.fogger_enable, s1.fogger_enable], [s0.fogger_on_above_c, s1.fogger_on_above_c],
        [s0.fogger_hyst_c, s1.fogger_hyst_c], [s0.fogger_rh_block_enable, s1.fogger_rh_block_enable],
        [s0.fogger_rh_block_pct, s1.fogger_rh_block_pct], [s0.fogger_pulse_on_s, s1.fogger_pulse_on_s],
        [s0.fogger_pulse_off_s, s1.fogger_pulse_off_s],
        [s0.rooftop_enable, s1.rooftop_enable], [s0.rooftop_on_above_c, s1.rooftop_on_above_c],
        [s0.rooftop_hyst_c, s1.rooftop_hyst_c], [s0.rooftop_min_on_s, s1.rooftop_min_on_s],
        [s0.rooftop_min_off_s, s1.rooftop_min_off_s]
      ],
      F: [
        [s0.heater_enable, s1.heater_enable], [s0.heater_on_below_c, s1.heater_on_below_c],
        [s0.heater_off_below_c, s1.heater_off_below_c], [s0.heater_min_on_s, s1.heater_min_on_s],
        [s0.heater_min_off_s, s1.heater_min_off_s], [s0.heater_max_on_s, s1.heater_max_on_s],
        [s0.heater_max_fans, s1.heater_max_fans]
      ],
      G: [[s0.lights, s1.lights], [s0.light_prog, s1.light_prog]],
      H: [[p0.feeders, p1.feeders], [s0.feeders, s1.feeders]],
      I: [
        [p0.alarm_banner, p1.alarm_banner], [p0.alarm_sound, p1.alarm_sound], [p0.alarm_auto_show, p1.alarm_auto_show],
        [s0.ff_enable, s1.ff_enable], [s0.ff_window_s, s1.ff_window_s], [s0.ff_rise_c, s1.ff_rise_c],
        [s0.fb_on_s, s1.fb_on_s], [s0.fb_off_s, s1.fb_off_s]
      ],
      J: [
        [s0.safe_min_c, s1.safe_min_c], [s0.safe_max_c, s1.safe_max_c], [s0.sensor_lost_s, s1.sensor_lost_s],
        [s0.sensor_recover_s, s1.sensor_recover_s], [s0.sample_interval_s, s1.sample_interval_s],
        [s0.sensors, s1.sensors], [p0.sensor_labels, p1.sensor_labels]
      ],
      K: [
        [s0.manual_default_s, s1.manual_default_s],
        [s0.manual_max_s, s1.manual_max_s], [s0.retention_days, s1.retention_days],
        [p0.hmi_refresh_ms, p1.hmi_refresh_ms], [p0.notes, p1.notes]
      ],
      GP: [[normGpCfg(s0), normGpCfg(s1)]]
    };

    Object.keys(catChecks).forEach((k) => {
      const c = countDiffs(catChecks[k]);
      if (c > 0) diffs[k] = c;
    });
    return diffs;
  }

  window.addEventListener('beforeunload', (e) => {
    if (dirty || schedDirty) {
      e.preventDefault();
      e.returnValue = '';
    }
  });

  function showConfirmModal(title, message, okLabel = 'Confirm', danger = false) {
    return new Promise((resolve) => {
      const modal = $('#confirmModal');
      const tEl = $('#confirmTitle');
      const bEl = $('#confirmBody');
      const okBtn = $('#confirmOkBtn');
      const canBtn = $('#confirmCancelBtn');
      if (!modal || !tEl || !bEl || !okBtn || !canBtn) {
        resolve(window.confirm(message));
        return;
      }
      tEl.textContent = title || 'Confirm Action';
      bEl.textContent = message || '';
      okBtn.textContent = okLabel;
      okBtn.className = danger ? 'dng' : 'pri';
      modal.hidden = false;
      const done = (val) => {
        modal.hidden = true;
        okBtn.onclick = null;
        canBtn.onclick = null;
        modal.onclick = null;
        resolve(val);
      };
      okBtn.onclick = () => done(true);
      canBtn.onclick = () => done(false);
      modal.onclick = (ev) => { if (ev.target === modal) done(false); };
    });
  }

  /* ---- Farmer-Friendly About (i) Knowledge Base & Touch Modal ---- */
  const ABOUT_META = {
    'p.farm_name': ['Farm Name', 'The name shown at the top of your controller.', 'Helps identify your poultry farm when reviewing logs or backups.', 'Set once when installing the controller.', 'No harm; only display text.', 'Cannot be left blank.', 'Text', 'Green Valley Poultry'],
    'p.house_name': ['Shed / House Name', 'The shed number or name for this controller.', 'Stops mix-ups if you have multiple sheds.', 'Set during shed setup or flock change.', 'No impact on hardware control.', 'Cannot be left blank.', 'Text', 'House 1'],
    'p.bird_count': ['Number of Birds', 'How many chicks or birds are inside this shed.', 'Helps keep track of flock size on Overview and records.', 'Update on placement day or after thinning/mortality.', 'Display record shows a higher count than actual.', 'Display record shows 0 or fewer birds.', 'Birds', '5,000 birds'],
    'p.house_dimensions': ['House Size (Dimensions)', 'Written size of your poultry shed.', 'Useful reference note when sizing fans or pads.', 'Only if shed dimensions were not entered.', 'No effect on automation.', 'No effect on automation.', 'Text', '120m x 14m x 3.2m'],
    's.flock_start_date': ['Flock Start Date', 'The date chicks were placed in the shed.', 'Lets the controller count bird age days automatically.', 'At the start of every new batch.', 'A future or later date makes counted bird age smaller.', 'An earlier date makes counted bird age higher than real age.', 'YYYY-MM-DD', '2026-12-01'],
    'p.production_phase': ['Current Growth Phase', 'Shows the stage of birds (Brooding, Growing, Finisher, etc.).', 'Gives a quick reminder on Overview of flock stage.', 'As birds move from brooding to grow-out.', 'Display tag only.', 'Display tag only.', 'Stage', 'Brooding'],
    'p.temp_unit': ['Temperature Display Unit', 'Chooses °C or °F for numbers shown on screen.', 'Lets you read temperatures in your familiar unit.', 'Whenever you prefer Celsius or Fahrenheit.', 'Both units convert cleanly without changing control.', 'Same.', '°C or °F', '°C'],
    'p.humidity_unit': ['Humidity Display Unit', 'Unit for air moisture readings.', 'Keeps moisture values readable as %RH.', 'Fixed to %RH.', 'N/A', 'N/A', '%RH', '60 %RH'],
    's.target_c': ['Target Shed Temperature', 'The desired comfort temperature inside the shed.', 'Guides fans, cooling pad, and heater decisions.', 'Adjust gradually as birds grow or per farm guidance.', 'Shed stays warmer before cooling starts; chicks/birds may suffer heat stress.', 'Fans/cooling run harder and heater turns on earlier than needed.', '°C (or °F)', 'Day 1 vs Day 35 target per your vet/breed guide'],
    's.critical_c': ['Critical High Temperature', 'Emergency high heat level that forces ALL installed cooling fans ON.', 'Protects birds from severe overheating.', 'Normally left safely above Target Temp per farm safety guidance.', 'Emergency full-fan backup engages too late.', 'Emergency full-fan override engages early.', '°C (or °F)', '36.0 °C (when target is 26 °C)'],
    's.critical_hyst_c': ['Critical Release Band', 'How much temperature must drop before emergency full-fan mode clears.', 'Stops fans rapidly switching ON/OFF right at critical temp.', 'Only if critical alarm triggers and clears too quickly.', 'Stays in full-fan emergency longer.', 'May toggle critical alarm repeatedly.', '°C diff', '1.0 °C'],
    's.use_age_curve': ['Use Temperature Age Curve', 'Automatically shifts target temperature by bird age table.', 'Reduces manual daily adjustments if not using 42-day planner.', 'Off when using explicit daily planner; On if relying on age table.', 'N/A (On/Off)', 'Target stays fixed at Base Target Temp.', 'ON / OFF', 'ON for automatic age drop'],
    's.rh_enable': ['High-Humidity Cooling Boost', 'Lowers effective temperature target slightly when air is very humid.', 'In humid weather birds feel hotter because sweat/evaporation slows.', 'When shed humidity regularly climbs high.', 'N/A (On/Off)', 'No extra fan boost during humid spells.', 'ON / OFF', 'ON in monsoon'],
    's.rh_high_pct': ['High Humidity Limit', 'Humidity level above which high-RH cooling shift activates.', 'Prevents damp litter and heat stress in humid air.', 'According to local weather and litter dryness.', 'Air gets muggy before extra ventilation helps.', 'Extra cooling runs too often in mild humidity.', '%RH', '75 %RH'],
    's.rh_hyst_pct': ['Humidity Release Band', 'Humidity drop needed to turn off High-RH shift.', 'Prevents frequent switching.', 'Only if RH shift flips rapidly.', 'Keeps boost running longer.', 'Toggles ON/OFF frequently.', '%RH', '5 %RH'],
    's.rh_target_shift_c': ['Target Reduction on High RH', 'How many degrees lower the controller aims when humidity is high.', 'Compensates for humid air feeling warmer.', 'Depends on farm climate guidance.', 'Too much cooling when slightly humid.', 'Very small effect on humid heat.', '°C diff', '1.0 °C'],
    's.fan_mode': ['Main Fan Control Mode', 'Selects Temperature Staging, Timer Cycle, or Hybrid airflow.', 'Balances fresh air for chicks with cooling for heavy birds.', 'Brooding often uses Cycle/Hybrid; hot weather uses Temp.', 'N/A (Mode)', 'N/A (Mode)', 'Mode', 'Hybrid during grow-out'],
    's.temp_step_c': ['Fan Stage Temperature Step', 'Temperature rise above Target before adding the next fan stage.', 'Spreads fan power smoothly instead of turning all fans at once.', 'When fans ramp too slowly or too aggressively.', 'Fans react slowly when shed gets hot.', 'Too many fans turn ON for tiny temperature bumps.', '°C per step', '1.0 °C per step'],
    's.temp_hyst_c': ['Fan Stage Stop Deadband', 'Extra temperature drop before turning a fan stage back OFF.', 'Protects fan motors from rapid ON/OFF chatter.', 'If fans click ON/OFF every few seconds.', 'Fans keep running slightly longer.', 'Fans click ON and OFF too often.', '°C diff', '0.5 °C'],
    's.temp_min_on_s': ['Fan Minimum ON Time', 'Shortest time a temp fan stays ON once started.', 'Protects fan motors and belts from short cycling.', 'Leave stable unless motor short-cycling occurs.', 'Fans stay running even after shed cools briefly.', 'Fans may turn off quickly and stress motors.', 'Seconds', '60 s'],
    's.temp_min_off_s': ['Fan Minimum OFF Time', 'Rest time after stopping before a fan can restart.', 'Allows motor cooling and reduces electrical wear.', 'Usually left unchanged.', 'Slower response if temperature spikes right after shutoff.', 'Motors restart immediately.', 'Seconds', '30 s'],
    's.temp_start_delay_s': ['Fan Stage Start Delay', 'Wait time between turning on successive fan stages.', 'Prevents sudden heavy power surge on EB/generator.', 'Increase slightly if generator dips on fan starts.', 'Slow cooling ramp in sudden heat.', 'Several fans start close together (high current spike).', 'Seconds', '10 s'],
    's.temp_rotate': ['Rotate Fans Evenly', 'Swaps which cooling fans lead so all motors share work equally.', 'Prevents one fan wearing out while others sit idle.', 'Recommended ON for multi-fan sheds.', 'N/A', 'First fans wear much faster than last fans.', 'ON / OFF', 'ON'],
    's.temp_rotate_s': ['Fan Rotation Interval', 'How often lead fans swap positions.', 'Spreads running hours across installed fans.', 'Usually daily or per cycle.', 'One fan runs for days before swapping.', 'Fans swap very frequently.', 'Seconds', '86400 s (24h)'],
    's.cycle_on_s': ['Cycle Fan ON Time', 'How long timer fans run during each fresh-air cycle.', 'Brings in oxygen and removes ammonia even when cool.', 'Adjust with bird age and air quality (stuffy/ammonia smell).', 'Cold draft / heat loss in brooding.', 'Stale air, ammonia, and wet litter.', 'Seconds', '30 s ON'],
    's.cycle_off_s': ['Cycle Fan OFF Time', 'Wait pause between fresh-air fan cycles.', 'Conserves heat while keeping minimum fresh air.', 'Shorten if shed smells stuffy; lengthen if too cold.', 'Fresh air becomes stale and damp.', 'Fans run almost nonstop, wasting heat.', 'Seconds', '120 s OFF'],
    's.cycle_stagger_s': ['Cycle Stagger Delay', 'Delay between individual cycle fans turning ON.', 'Avoids heavy startup power spikes on generator/mains.', 'Increase if lights flicker when fans start.', 'Slow airflow start.', 'High electrical inrush.', 'Seconds', '5 s'],
    's.cycle_hot_above_c': ['Cycle Heat Boost Offset', 'Degrees above Target when cycle fans add extra cooling.', 'Helps cool shed before full staging catches up.', 'Depends on farm ventilation setup.', 'Extra cycle fans engage later.', 'Cycle fans turn continuous too early.', '°C diff', '2.0 °C'],
    's.cycle_hot_hyst_c': ['Cycle Boost Hysteresis', 'Cooling drop needed to stop cycle heat boost.', 'Avoids toggling.', 'Rarely changed.', 'Keeps extra airflow longer.', 'Toggles frequently.', '°C diff', '0.5 °C'],
    's.cycle_hot_fans': ['Extra Cycle Hot Fans', 'How many cycle fans can jump in for hot boost.', 'Adds extra breeze during hot afternoons.', 'Match your installed cycle fan count.', 'Too much breeze if brooding.', 'Not enough extra air when hot.', 'Fans', '2 fans'],
    's.fan_count': ['Installed Fan Channels', 'Total number of physical fans connected (1 to 16).', 'Prevents the dashboard from counting empty channels.', 'Match exact physical fan wiring.', 'Empty unused tiles appear and affect counts.', 'Real wired fans get disabled.', 'Fans (1..16)', '12 fans wired'],
    's.pad_enable': ['Cooling Pad Master Switch', 'Turns automatic water-wall cooling permission ON or OFF.', 'Used in hot weather to cool incoming air by evaporation.', 'Turn ON only once birds handle evaporative cooling; OFF for young chicks.', 'N/A (On/Off)', 'Cooling pad pump stays OFF regardless of heat.', 'ON / OFF', 'OFF during Week 1 brooding'],
    's.pad_hot_enable': ['Cooling Pad Above-Target Trigger', 'Allows cooling pad to start based on degrees above Target Temp.', 'Links pad operation directly to the daily target curve.', 'Keep ON for standard automatic cooling.', 'N/A', 'Requires fixed absolute temp trigger or pad stays idle.', 'ON / OFF', 'ON'],
    's.pad_hot_above_c': ['Cooling Pad ON Above Target', 'Defines how many degrees above Target Temp the cooling pad turns ON.', 'Lets dry fans cool first before wetting the pads.', 'According to bird age, weather, and farm guidance.', 'Cooling starts late; shed gets hotter first.', 'Cooling starts early; shed can get damp.', '°C diff', 'Target 25 °C + 2.5 °C -> Pad ON at 27.5 °C'],
    's.pad_hot_hyst_c': ['Cooling Pad Stop Deadband', 'How much temperature drops before shutting the pad pump OFF.', 'Avoids rapid pump ON/OFF cycling.', 'If pump switches ON/OFF every few minutes.', 'Pads stay wet longer after shed cools.', 'Pump clicks ON/OFF too often.', '°C diff', '1.0 °C'],
    's.pad_abs_temp_enable': ['Absolute Max Pad Trigger', 'Starts cooling pad whenever house exceeds a fixed temperature.', 'Backup hot-weather safety trigger.', 'Optional backup above target trigger.', 'N/A', 'Only relative trigger runs.', 'ON / OFF', '32.0 °C limit'],
    's.pad_temp_limit_c': ['Absolute Pad Temperature', 'Fixed shed temperature that starts cooling pad if enabled.', 'Ensures pad cools extreme afternoon heat.', 'Per climate and bird age guidance.', 'Starts late in heat wave.', 'Wets pads on mild days.', '°C', '31.0 °C'],
    's.pad_min_fans': ['Minimum Fans for Cooling Pad', 'Minimum exhaust fans that MUST be running before water pump starts.', 'Water on pads without airflow makes the shed humid instead of cool.', 'Match minimum cooling airflow required for your pad area.', 'Pump blocked even when hot.', 'Pads get soaking wet with poor air pull.', 'Fans', 'At least 4 fans'],
    's.pad_airflow_delay_s': ['Airflow Wait Before Pump', 'Seconds to wait after enough fans turn ON before starting pump.', 'Ensures airflow is steady before wetting pads.', 'Keep small positive delay (e.g. 10–30 s).', 'Cooling starts slower.', 'Pump starts simultaneously with fan startup surge.', 'Seconds', '15 s'],
    's.pad_pulse_on_s': ['Water Pump ON Time (Pulse)', 'How many seconds the pad water pump runs per wetting cycle (0 = continuous).', 'Pulse wetting saves water and avoids over-humidifying litter.', 'Use pulse in moderate heat/humidity; set 0 for nonstop in extreme dry heat.', 'Pads stay overly wet and air gets sticky.', 'Pads dry out too fast before cooling air.', 'Seconds', '60 s ON / 180 s OFF'],
    's.pad_pulse_off_s': ['Water Pump OFF Pause', 'Dry-soak pause between water pump ON pulses.', 'Allows evaporation while dripping excess water.', 'Lengthen if humidity climbs too fast.', 'Pads dry completely between cycles.', 'Almost continuous water flow.', 'Seconds', '180 s OFF'],
    's.pad_rh_block_enable': ['Stop Cooling Pad When Air Too Humid', 'Safety lock stopping water pump when shed humidity is too high.', 'Adding water to 85–90% humid air stops evaporation and stresses birds.', 'Recommended ON in humid regions.', 'N/A', 'Pads may flood shed with moisture during rain.', 'ON / OFF', 'ON at 85 %RH'],
    's.pad_rh_block_pct': ['Humidity Cutoff Limit', 'Humidity percentage where cooling pad is blocked for bird safety.', 'Protects birds from wet, suffocating heat.', 'Per regional weather & farm guidance.', 'Pump keeps wetting even in muggy rain.', 'Cooling pad gets blocked too easily in normal weather.', '%RH', '85 %RH'],
    's.pad_dry_enable': ['Dry-Air Pad Wetting Cycle', 'Runs a protective pad cycle when shed air is excessively dry.', 'Prevents extreme dry dust if temperature is safe.', 'Only if directed for extremely dry desert climates.', 'N/A', 'Pad stays off unless heat triggers it.', 'ON / OFF', 'OFF in normal climates'],
    's.pad_dry_min_temp_c': ['Dry Cycle Minimum Temp', 'Minimum shed temperature allowed for dry-air wetting.', 'Never wets cold sheds.', 'Match warm safety floor.', 'Never triggers.', 'Risks chilling birds.', '°C', '26.0 °C'],
    's.pad_dry_rh_on_pct': ['Dry Cycle Start Humidity', 'Low humidity level below which dry cycle begins.', 'Triggers moisture when air is parched.', 'Only with dry cycle enabled.', 'Dry cycle rarely triggers.', 'Dry cycle stays active.', '%RH', '30 %RH'],
    's.pad_dry_rh_off_pct': ['Dry Cycle Stop Humidity', 'Must exceed Start Humidity; turns dry cycle off.', 'Stops wetting once air is comfortable.', 'Always higher than Start RH.', 'Excess wetting.', 'Cannot save if <= Start RH.', '%RH', '40 %RH'],
    's.sump_debounce_s': ['Water Tank Float Delay', 'Wait time to confirm low-water float switch isn’t just water sloshing.', 'Stops false Low-Water alarms caused by ripples.', 'Leave at 3–5 seconds.', 'Slow detection if pump runs dry.', 'Pump flickers from water splashes.', 'Seconds', '3 s'],
    's.heater_enable': ['Shed Heater Master Switch', 'Turns automatic brooder/heater control ON or OFF.', 'Keeps young chicks warm during brooding and cold nights.', 'ON for brooding / cold nights; OFF in warm weather.', 'N/A (On/Off)', 'Heater stays OFF permanently.', 'ON / OFF', 'ON during Week 1 brooding'],
    's.heater_on_below_c': ['Heater Turn ON Below Target', 'Degrees BELOW Target Temp where heater turns ON.', 'Warms chicks before cold stress begins.', 'Per brooding temperature tolerance.', 'Shed chills too much before heat starts.', 'Heater runs almost constantly near target.', '°C below target', 'Target 32 °C, setting 2.0 -> Heater ON at 30 °C'],
    's.heater_off_below_c': ['Heater Turn OFF Below Target', 'Degrees below target where heater shuts OFF (must be smaller than ON offset).', 'Avoids overshooting heat after burner turns off.', 'Adjust if shed overshoots or stays slightly cool.', 'Stops heating too early; shed stays cool.', 'Heats too close to fan cooling threshold.', '°C below target', '0.5 °C below target'],
    's.heater_min_on_s': ['Heater Minimum Run Time', 'Shortest time heater stays ON after ignition.', 'Reduces igniter wear and incomplete fuel burn.', 'Keep per heater manufacturer guidance.', 'Overheats small broods.', 'Short-cycles igniter.', 'Seconds', '60 s'],
    's.heater_min_off_s': ['Heater Purge / Rest Time', 'Wait pause after shutoff before heater can ignite again.', 'Allows fan purge and safe cooling.', 'Keep per burner safety manual.', 'Slow warm-up if cold draft hits.', 'Unsafe rapid re-ignition.', 'Seconds', '60 s'],
    's.heater_max_on_s': ['Heater Max Continuous Run', 'Maximum single run time before forced rest (0 = unlimited).', 'Extra thermal safety cap.', 'Use 0 unless heater manual specifies a max cycle.', 'Heater pauses mid-cold night.', 'No maximum run limit (0).', 'Seconds', '0 s'],
    's.heater_max_fans': ['Max Fans Allowed While Heating', 'Safety rule locking heater OFF if more than this many fans are running.', 'Prevents wasting fuel blowing heat straight outside! Normal protective interlock — NOT an alarm.', 'Set to your minimum fresh-air cycle fan count.', 'Heater stays ON fighting heavy exhaust fans (wastes fuel).', 'Heater stays blocked even during gentle minimum ventilation.', 'Fans', '1 or 2 cycle fans'],
    's.lights': ['Daily Lighting Windows', 'Fixed morning/evening clock times for shed lights in AUTO mode.', 'Controls day length so birds eat, rest, and grow consistently.', 'According to flock age lighting program.', 'Longer light hours (less bird rest).', 'Shorter light hours (less feeding time).', 'Time (HH:MM)', '06:00 to 22:00'],
    's.light_prog': ['Age Lighting Program', 'Changes daily light hours automatically as bird age increases.', 'Follows poultry management lighting steps without daily edits.', 'Set before flock placement per breed guide.', 'Birds get excessive light hours.', 'Birds miss expected dark rest.', 'Day + Time', 'From Day 7: 06:00–20:00'],
    'p.feeders': ['Feeder Installation & Controls', 'Separate Installed / Not Installed settings and Manual ON/OFF controls for Main Feeder + Feeder Lines 1–8.', 'Only Installed feeder channels appear in normal dashboard controls; Not Installed lines are hidden from normal use and locked OFF.', 'Mark unused feeder lines Not Installed in More Settings -> Feeders.', 'N/A', 'Not Installed lines cannot be turned ON.', 'Installed / ON / OFF', 'Main Feeder + Feeder Line 1..8'],
    's.sensors': ['Zone Temperature & Humidity Sensors (3 RS485 + I2C SHT30)', 'Four sensor slots: Entrance (sensor1), Middle (sensor2), Rear (sensor3) over RS485 Modbus (default Not Installed) and Middle I2C SHT30 on /dev/i2c-0 @ 0x44 (default Installed).', 'Lets you monitor I2C SHT30 alone or mix RS485 + I2C sensors cleanly.', 'Keep SHT30 installed; add RS485 addresses 1..3 if wired.', 'Includes all installed+checked sensors in average.', 'Excludes unchecked zones from control average.', 'Installed / Include / Address', 'sensor4=I2C 0x44; sensor1..3=1..3'],
    'p.alarm_banner': ['Pinned Top Alarm Bar', 'Shows a bright red banner across the top whenever any alarm is active.', 'Alerts you immediately on any page.', 'Keep ON.', 'N/A', 'You might miss an alarm while viewing another page.', 'ON / OFF', 'ON'],
    'p.alarm_sound': ['Local Alarm Tone', 'Plays an offline warning beep in this browser when a new alarm occurs.', 'Gets attention while viewing dashboard nearby.', 'ON for attended screen, OFF if phone must stay silent.', 'N/A', 'Visual alerts only.', 'ON / OFF', 'ON'],
    'p.alarm_auto_show': ['Auto-Open Alarms Page', 'Jumps to Alarm Management automatically when a new alarm fires (unless editing settings).', 'Shows exact alarm cause faster.', 'Keep ON unless browsing logs uninterrupted.', 'N/A', 'Stay on current tab until you tap Alarms.', 'ON / OFF', 'ON'],
    's.ff_enable': ['Fast Temperature Rise Alarm', 'Watches for sudden abnormal heat jumps over a short period.', 'Catches closed curtains, power failure, or fan failure early.', 'Recommended ON.', 'N/A', 'Relies only on fixed Critical High Temp.', 'ON / OFF', 'ON'],
    's.ff_window_s': ['Fast Rise Check Window', 'Time window over which temperature rise is measured.', 'Balances quick warning vs normal noon warmup.', 'Adjust if noon sun triggers false rise alerts.', 'Very slow detection.', 'Brief door-open triggers alarm.', 'Seconds', '600 s (10 min)'],
    's.ff_rise_c': ['Fast Rise Alarm Amount', 'Degrees of sudden heat jump inside the window that triggers warning.', 'Flags abnormal heating quickly.', 'Raise slightly if normal midday swing triggers false alert.', 'Takes larger spike to warn.', 'Normal warm-up causes false warning.', '°C jump', '3.0 °C'],
    's.fb_on_s': ['Sensor-Loss Backup Fan ON', 'If temperature sensor breaks, runs backup safety fans ON for this time.', 'Protects birds from suffocation when sensor fails.', 'Keep conservatively safe per climate guidance.', 'Cooling runs nonstop even at night on sensor failure.', 'Not enough fresh air if sensor wire breaks.', 'Seconds', '120 s ON'],
    's.fb_off_s': ['Sensor-Loss Backup Fan OFF', 'Pause between safety backup fan runs if sensor breaks.', 'Prevents chilling during sensor outage.', 'Keep short in warm weather.', 'Too little air if sensor breaks in hot weather.', 'Fans run constantly during sensor fault.', 'Seconds', '60 s OFF'],
    's.safe_min_c': ['Sensor Safe Minimum Limit', 'Lowest believable sensor reading; below this marks sensor faulty.', 'Prevents broken sensor reading -40°C from shutting off fans or overheating shed.', 'Usually left at safe climate floor.', 'Sensor fault undetected near freezing.', 'Real cold mornings falsely marked Sensor Fault.', '°C', '5.0 °C'],
    's.safe_max_c': ['Sensor Safe Maximum Limit', 'Highest believable sensor reading; above this marks sensor faulty.', 'Detects shorted temperature sensors.', 'Usually left above max outdoor heat (e.g. 45–55 °C).', 'Shorted sensor undetected.', 'Hot summer afternoon falsely marked Fault.', '°C', '45.0 °C'],
    's.sensor_lost_s': ['Sensor Lost Timeout', 'Seconds without valid sensor signal before raising Sensor Fault & failback.', 'Prevents single electrical glitch from triggering alarm.', 'Leave 10–30 s.', 'Delay before safety failback kicks in.', 'Loose wire flickers cause repeated alarms.', 'Seconds', '15 s'],
    's.sensor_recover_s': ['Sensor Recovery Wait', 'Seconds a repaired sensor must read valid values before clearing fault.', 'Ensures loose wire is truly fixed.', 'Usually 5–15 s.', 'Alarm clears slowly after fixing wire.', 'Broken wire flickers alarm ON/OFF.', 'Seconds', '10 s'],
    's.sample_interval_s': ['History Log Save Rate', 'How often board saves a temperature/humidity record to memory.', 'Balances detailed history with long storage.', 'Usually 60–300 s.', 'Long gaps between stored log points.', 'Fills log storage faster.', 'Seconds', '60 s'],
    's.manual_default_s': ['Default Manual Hold Time', 'How long a fan manual ON/OFF button stays active before returning to AUTO.', 'Prevents forgetting fans left OFF in hot weather!', '15 min to 4 hours.', 'Fans stay manual too long without automatic safety.', 'Manual fan check reverts too quickly.', 'Seconds', '14400 s (4 hours)'],
    's.manual_max_s': ['Maximum Manual Hold Cap', 'Hard ceiling on manual fan override duration.', 'Safety rule returning fans to AUTO.', 'Usually 4 hours (14400 s).', 'Extended manual override allowed.', 'Shortens allowed manual checks.', 'Seconds', '14400 s'],
    's.retention_days': ['Log Retention Days', 'How many days of board logs are kept before oldest rotate out.', 'Preserves batch history.', 'Set 45–90 days per record needs.', 'Stores older history using more flash.', 'Old batch events rotate off sooner.', 'Days', '60 days'],
    'p.hmi_refresh_ms': ['Screen Refresh Speed', 'How often this dashboard asks MYIR board for updated readings.', 'Faster feels live; slower reduces mobile battery use.', 'Keep 2000 ms (2 s) for USB HMI.', 'Slow visual updates.', 'Extra CPU/network polling.', 'Milliseconds', '2000 ms (2s)'],
    'status.power': ['Main/EB & Generator Power Detection', 'Input-only power supply detection showing whether MAIN_EB_POWER_DETECT and GENERATOR_POWER_DETECT are Available or Not Available.', 'Monitors incoming electricity availability and logs status-change alerts without controlling switches or generator relays.', 'Check Main/EB and Generator availability or review change alerts.', 'Shows AVAILABLE when input signal is detected.', 'Shows NOT AVAILABLE and raises alert when supply drops.', 'Input Detection Only', 'Main/EB: Available · Generator: Not Available'],
    'status.cooling_stage': ['Cooling Level (Ventilation Step)', 'Shows how many cooling steps the controller has turned ON based on shed warmth.', 'Lets you see at a glance if ventilation is mild or full power.', 'Controlled automatically by Target Temp and Fan Stage Step.', 'Higher step = more fans ON (16 max).', 'Step 0 = only cycle/idle airflow.', 'Step (0..16)', 'Step 16 when warm'],
    'status.heater_hold': ['Heater Protection Hold', 'Automatic rule blocking heater whenever too many exhaust fans are running or cooling pad is active.', 'Normal energy & fire safety protection — NOT an alarm.', 'Change Heater Enable or Max Fans in Cooling & Heating if needed.', 'Higher max fans allows heating with more fans.', 'Keeps heater locked off when even a few fans run.', 'Rule', 'Max 1 fan while heating'],
    'status.sim': ['Simulation Mode Safety', 'Indicates the MYIR controller is running simulated readings without moving physical relays or motors.', 'Lets you safely learn and test every menu without operating farm equipment.', 'Always kept in Simulation Mode during offline setup & training.', 'N/A', 'N/A', 'Mode', 'poultryd --sim'],
    's.fogger_enable': ['Fogger Master Switch', 'Allows automatic interior misting nozzles to spray when shed temperature climbs hot.', 'Cools birds quickly during heat spikes using fine mist without soaking litter.', 'Turn ON during dry heat waves once chicks tolerate misting; OFF during brooding.', 'N/A', 'Fogger never starts automatically.', 'ON / OFF', 'ON for hot dry afternoons'],
    's.fogger_on_above_c': ['Fogger Start Above Target', 'Degrees ABOVE Target Temp when automatic foggers begin spraying mist.', 'Lets fans and pads work before misting adds moisture inside the house.', 'Per climate dryness and bird age guidance.', 'Misting starts late in extreme heat.', 'Mists too early when shed is barely warm.', '°C diff', 'Target 25 °C + 4.0 °C -> Mist at 29 °C'],
    's.fogger_hyst_c': ['Fogger Stop Deadband', 'Cooling drop below Fogger Start threshold needed to turn foggers back OFF.', 'Stops mist valves fluttering rapidly.', 'Usually kept at 1.0 °C.', 'Foggers keep pulsing slightly longer.', 'Fogger valve cycles rapidly ON/OFF.', '°C diff', '1.0 °C'],
    's.fogger_rh_block_enable': ['Stop Fogger When Air Too Humid', 'Safety lock stopping foggers whenever shed humidity reaches the block limit.', 'Prevents wet litter and suffocating heat stress when air is already humid.', 'Always keep ON.', 'N/A', 'Foggers may spray in muggy 85%+ air.', 'ON / OFF', 'ON at 80 %RH'],
    's.fogger_rh_block_pct': ['Fogger High Humidity Limit', 'Humidity percentage above which foggers automatically lock OFF.', 'Keeps litter dry and breathing air comfortable.', 'Lower slightly in humid coastal weather.', 'Sprays mist in damp air (wet litter risk).', 'Blocks foggers even on dry afternoons.', '%RH', '80 %RH'],
    's.fogger_pulse_on_s': ['Fogger Spray ON Time', 'Seconds the fogger sprays during each misting pulse (0 = nonstop).', 'Controls mist quantity so droplets evaporate in air rather than landing wet on birds.', 'Shorten if floor gets damp; lengthen in hot dry wind.', 'Wet floor / drenched birds.', 'Too little mist cooling per cycle.', 'Seconds', '20 s ON / 120 s OFF'],
    's.fogger_pulse_off_s': ['Fogger Pause Between Sprays', 'Dry-evaporation pause between mist bursts.', 'Gives fans time to evaporate mist cleanly.', 'Shorten slightly in dry extreme heat.', 'Foggers stay idle too long between sprays.', 'Air does not clear between bursts (wet litter).', 'Seconds', '120 s pause'],
    's.rooftop_enable': ['Rooftop Cooling Master Switch', 'Turns independent exterior roof sprinkler / roof cooler permission ON or OFF.', 'Pre-cools hot tin roofs from outside without raising inside shed humidity.', 'Turn ON in sunny daytime heat waves; independent from interior cooling pads & foggers.', 'N/A', 'Rooftop cooling stays OFF automatically.', 'ON / OFF', 'ON on sunny hot days'],
    's.rooftop_on_above_c': ['Rooftop Cooling Start Above Target', 'Degrees ABOVE Target Temp where exterior roof cooling turns ON.', 'Lowers radiant roof heat before the shed interior gets hot.', 'Often set lower than interior pads/foggers so roof cools early.', 'Roof stays hot before cooling starts.', 'Runs roof cooler on mild days.', '°C diff', 'Target 25 °C + 2.0 °C -> Roof ON at 27 °C'],
    's.rooftop_hyst_c': ['Rooftop Cooling Stop Deadband', 'Temperature drop needed to stop rooftop cooling.', 'Avoids rapid roof valve/pump cycling.', 'Usually 1.0 °C.', 'Roof cools slightly longer.', 'Cycles ON/OFF repeatedly.', '°C diff', '1.0 °C'],
    's.rooftop_min_on_s': ['Rooftop Min ON Time', 'Shortest time rooftop cooler runs once started.', 'Protects exterior pump motor from short runs.', 'Leave 30 s or per pump guidance.', 'Stays wet longer.', 'Pump restarts too often.', 'Seconds', '30 s'],
    's.rooftop_min_off_s': ['Rooftop Min OFF Time', 'Minimum rest pause after rooftop cooler shuts off.', 'Lets pump cool down.', 'Leave 30 s.', 'Slower restart on sudden heat.', 'Pump rapid-cycles.', 'Seconds', '30 s'],
    'sched.label': ['Schedule Day Name', 'Optional label or note for this flock day (e.g. Week 1 Start).', 'Helps remember vaccination, feed switch, or thinning milestones.', 'Anytime while planning.', 'N/A (text only).', 'Default Day N shown.', 'Text', 'Day 7 · Vaccine Day'],
    'sched.compare': ['Compare Any Two Days', 'Side-by-side table showing every setting difference between Day A and Day B.', 'Helps check smooth daily drops from Week 1 brooding through Week 6 finisher.', 'Pick any two days before saving schedule.', 'N/A', 'N/A', 'Table Diff', 'Compare Day 1 vs Day 21']
  };

  function getAboutEntry(key, titleFallback = 'Controller Setting', unitHint = '') {
    let e = ABOUT_META[key];
    if (!e && key && key.startsWith('p.feeders.')) e = ABOUT_META['p.feeders'];
    if (!e && key && key.startsWith('p.sensor_labels')) e = ['Sensor Channel Label', 'Plain name for this temperature/humidity sensor zone.', 'Helps you recognize which part of the shed a reading comes from.', 'Name each zone (e.g. Front, Middle, Back).', 'No hardware impact.', 'Default label shown.', 'Text', 'Brooding Zone Sensor'];
    if (!e && key && key.startsWith('fan.')) e = ['Fan Configuration', 'Role (TEMP or CYCLE), Group (0..4), Display Name, and Installed status for this fan.', 'Decides whether this fan follows temperature staging or fresh-air timer cycles.', 'When wiring fans or assigning groups.', 'More TEMP fans cool hotter spikes.', 'Fewer active fans reduces shed airflow.', 'Channel config', 'Fan 1: TEMP · Group 0'];
    if (!e && key && key.startsWith('sched.')) {
      const subKey = key.slice(6);
      e = ABOUT_META['s.' + subKey] || ABOUT_META[subKey];
    }
    if (!e) {
      e = [
        titleFallback,
        `Controls "${titleFallback}" on the MYIR poultry controller.`,
        'Helps keep shed climate, airflow, feeding, or safety aligned with your flock needs.',
        'Change only when adjusting for bird age, weather, or your farm management plan.',
        'Higher values shift this limit/timing upward per its function.',
        'Lower values shift this limit/timing downward per its function.',
        unitHint || 'Controller value',
        'Check current value on screen before adjusting.'
      ];
    }
    return {
      title: e[0] || titleFallback,
      what: e[1],
      why: e[2],
      when: e[3],
      high: e[4],
      low: e[5],
      unit: unitHint || e[6],
      example: e[7]
    };
  }

  function aboutBtn(key, titleFallback = '', unitHint = '') {
    return `<button type="button" class="info-btn" data-about="${esc(key)}" data-atitle="${esc(titleFallback)}" data-aunit="${esc(unitHint)}" aria-label="About ${esc(titleFallback || key)}" title="Tap to learn what this setting does">&#9432;</button>`;
  }

  function openAboutModal(key, titleFallback = '', unitHint = '') {
    const info = getAboutEntry(key, titleFallback, unitHint);
    const modal = $('#aboutModal');
    const tEl = $('#aboutTitle');
    const bEl = $('#aboutBody');
    if (!modal || !tEl || !bEl) return;
    tEl.textContent = `About: ${info.title}`;
    bEl.innerHTML = `
      <div class="about-item"><div class="about-q">1. What is this setting?</div><div class="about-a">${esc(info.what)}</div></div>
      <div class="about-item"><div class="about-q">2. Why is it useful for poultry farming?</div><div class="about-a">${esc(info.why)}</div></div>
      <div class="about-item"><div class="about-q">3. When should the farmer change it?</div><div class="about-a">${esc(info.when)}</div></div>
      <div class="about-item"><div class="about-q">4. What happens if the value is too high?</div><div class="about-a">${esc(info.high)}</div></div>
      <div class="about-item"><div class="about-q">5. What happens if the value is too low?</div><div class="about-a">${esc(info.low)}</div></div>
      <div class="about-item"><div class="about-q">6. What is its unit?</div><div class="about-a mono">${esc(info.unit)}</div></div>
      <div class="about-item"><div class="about-q">7. Simple example</div><div class="about-a">${esc(info.example)}</div></div>
    `;
    modal.hidden = false;
    const close = () => { modal.hidden = true; };
    if ($('#aboutOkBtn')) $('#aboutOkBtn').onclick = close;
    if ($('#aboutCloseX')) $('#aboutCloseX').onclick = close;
    modal.onclick = (ev) => { if (ev.target === modal) close(); };
  }

  function defaultSchedDay(dayNum) {
    const fans = Array.from({ length: 16 }, (_, i) => ({
      id: i + 1, installed: i < 4, role: 'TEMP', mode: 'AUTO', group: 0, offset_c: 0
    }));
    return {
      day: dayNum,
      label: `Day ${dayNum}`,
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
      fans,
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

  function normSchedData(raw) {
    const out = clone(raw || {});
    out.mode = out.mode === 'manual' ? 'manual' : 'auto';
    out.status = out.status || 'NOT_STARTED';
    out.manual_start_day = Number(out.manual_start_day || 1);
    out.placement_datetime = out.placement_datetime || '';
    if (!Array.isArray(out.days) || out.days.length !== 45) {
      out.days = Array.from({ length: 45 }, (_, i) => defaultSchedDay(i + 1));
    } else {
      out.days = out.days.map((d, i) => {
        const merged = Object.assign(defaultSchedDay(i + 1), d || {});
        merged.day = i + 1;
        merged.fans = Array.from({ length: 16 }, (_, fi) => Object.assign({
          id: fi + 1, installed: fi < merged.fan_count, role: 'TEMP', mode: 'AUTO', group: 0, offset_c: 0
        }, (merged.fans && merged.fans[fi]) || {}));
        merged.lights = Array.isArray(merged.lights) ? merged.lights : [];
        return merged;
      });
    }
    return out;
  }

  function updateSchedDirtyFlag() {
    if (!savedSched || !draftSched) { schedDirty = false; return; }
    schedDirty = JSON.stringify({
      mode: savedSched.mode,
      placement_datetime: savedSched.placement_datetime,
      manual_start_day: savedSched.manual_start_day,
      days: savedSched.days
    }) !== JSON.stringify({
      mode: draftSched.mode,
      placement_datetime: draftSched.placement_datetime,
      manual_start_day: draftSched.manual_start_day,
      days: draftSched.days
    });
  }

  function syncSchedCountdownAnchor(data) {
    if (!data) return;
    schedLastSyncMs = Date.now();
    schedNextSecAtSync = data.seconds_until_next_day != null ? Number(data.seconds_until_next_day) : null;
  }

  function liveSchedRemainingSec() {
    if (schedNextSecAtSync == null || !savedSched) return null;
    if (savedSched.status === 'PAUSED') return schedNextSecAtSync;
    if (savedSched.status === 'COMPLETED') return 0;
    if (savedSched.status === 'NOT_STARTED' && !savedSched.auto_armed) return schedNextSecAtSync;
    const elapsed = Math.floor((Date.now() - schedLastSyncMs) / 1000);
    return Math.max(0, schedNextSecAtSync - elapsed);
  }

  async function loadScheduleFromBoard(forceResetDraft = true) {
    const r = await apiFetch('/api/schedule');
    if (r.ok && r.data) {
      const norm = normSchedData(r.data);
      savedSched = clone(norm);
      syncSchedCountdownAnchor(norm);
      if (forceResetDraft || !schedDirty || !draftSched) {
        draftSched = clone(norm);
        schedDirty = false;
        if (norm.configured) {
          for (let i = 1; i <= 45; i++) schedTouchedDays.add(i);
        }
      }
      schedLoaded = true;
    }
  }

  async function refreshScheduleSummary() {
    const r = await apiFetch('/api/schedule?days=0');
    if (r.ok && r.data && savedSched) {
      const keepDays = savedSched.days;
      savedSched = Object.assign(clone(savedSched), r.data, { days: keepDays });
      syncSchedCountdownAnchor(savedSched);
      if (!schedDirty && draftSched) {
        draftSched.version = savedSched.version;
        draftSched.status = savedSched.status;
        draftSched.current_day = savedSched.current_day;
        draftSched.active_profile = savedSched.active_profile;
        draftSched.next_day_preview = savedSched.next_day_preview;
        draftSched.overrides = savedSched.overrides;
        draftSched.events = savedSched.events;
      }
    }
  }

  async function loadConfigFromBoard(forceResetDraft = true) {
    const calls = [
      apiFetch('/api/settings'),
      apiFetch('/api/profile'),
      ADAPTER.caps.supportsBackups ? apiFetch('/api/config/backups') : Promise.resolve({ ok: true, data: { backups: [] } }),
      ADAPTER.caps.supportsSchedule ? loadScheduleFromBoard(forceResetDraft) : Promise.resolve()
    ];
    const [sr, pr, br] = await Promise.all(calls);
    if (pr.ok && pr.data) {
      const defP = defaultProfile();
      const merged = Object.assign(defP, pr.data);
      const rawFeed = Array.isArray(pr.data.feeders) ? pr.data.feeders : [];
      merged.feeders = defP.feeders.map((d, i) => Object.assign({}, d, rawFeed[i] || {}, { id: i }));
      const rawSl = Array.isArray(pr.data.sensor_labels) ? pr.data.sensor_labels : [];
      merged.sensor_labels = defP.sensor_labels.map((d, i) => rawSl[i] || d);
      delete merged.ok;
      delete merged.origin;
      savedProfile = clone(merged);
      if (forceResetDraft || !dirty || !draftProfile) draftProfile = clone(merged);
    }
    if (sr.ok && sr.data) {
      if (sr.data.uninitialized) {
        savedSettings = clone(sr.data);
        if (forceResetDraft || !dirty) draftSettings = clone(sr.data);
      } else {
        sr.data.fans = normFans(sr.data, null);
        sr.data.curve = Array.isArray(sr.data.curve) ? sr.data.curve : [];
        sr.data.lights = Array.isArray(sr.data.lights) ? sr.data.lights : [];
        sr.data.light_prog = Array.isArray(sr.data.light_prog) ? sr.data.light_prog : [];
        sr.data.sensors = normSensorsCfg(sr.data);
        sr.data.feeders = normFeedersCfg(sr.data, savedProfile);
        delete sr.data.feed_schedule;
        delete sr.data.engine_stop_mode;
        if (savedProfile && Array.isArray(sr.data.feeders)) {
          sr.data.feeders.forEach((f, idx) => {
            if (savedProfile.feeders[idx]) savedProfile.feeders[idx].enabled = f.installed !== false;
          });
          if ((forceResetDraft || !dirty) && draftProfile) {
            sr.data.feeders.forEach((f, idx) => {
              if (draftProfile.feeders[idx]) draftProfile.feeders[idx].enabled = f.installed !== false;
            });
          }
        }
        savedSettings = clone(sr.data);
        if (forceResetDraft || !dirty || !draftSettings || draftSettings.uninitialized) {
          draftFanPool = syncFanPoolFromSettings(sr.data, defaultFanPool());
          draftSettings = clone(sr.data);
        }
      }
    }
    if (br.ok && br.data && Array.isArray(br.data.backups)) {
      backups = br.data.backups;
    }
    cfgLoaded = true;
    updateDirtyFlag();
  }

  function closeSidebarDrawer() {
    const sb = $('#sidebar');
    const bd = $('#sidebarBackdrop');
    if (sb) sb.classList.remove('open');
    if (bd) bd.hidden = true;
  }

  function openSidebarDrawer() {
    const sb = $('#sidebar');
    const bd = $('#sidebarBackdrop');
    if (sb) sb.classList.add('open');
    if (bd) bd.hidden = false;
  }

  function renderMobileStrip() {
    const strip = $('#mobileTabStrip');
    if (!strip) return;
    strip.innerHTML = MOBILE_STRIP_TABS.map(([id, lbl]) =>
      `<button type="button" class="m-tab ${activeTab === id ? 'on' : ''}" data-mtab="${id}">${esc(lbl)}</button>`
    ).join('');
    $$('[data-mtab]').forEach((b) => {
      b.onclick = () => switchTab(b.dataset.mtab);
    });
  }

  function updateBanners() {
    const linkBadge = $('#linkBadge');
    const envBadge = $('#envBadge');
    const demoBtn = $('#demoBtn');
    const footText = $('#footText');
    const sideFoot1 = $('#sideFoot1');
    const sideFoot2 = $('#sideFoot2');
    const simBadge = $('#simBadge');
    const simBanner = $('#simBanner');
    const offlineBanner = $('#offlineBanner');
    const alarmTop = $('#alarmTopBanner');
    const connLabel = $('#connLabel');
    const scadaLed = $('#scadaLed');
    const keyBtn = $('#keyBtn');
    const pageTitle = $('#pageTitle');
    const hdrClock = $('#headerClock');
    const notifCount = $('#notifCount');
    const brandSub = $('#brandSub');
    const prof = savedProfile || defaultProfile();
    const meta = ADAPTER.getMeta();

    const opMode = getOperatingModeInfo();
    $('#brandTitle').textContent = `${prof.farm_name} · ${prof.house_name}`;
    if (brandSub) {
      brandSub.textContent = ADAPTER.isDemo()
        ? 'Offline Demo · SIMULATION Mode'
        : (ADAPTER.caps.isCloud
            ? `Cloud Apps Script · ${opMode.mode} · Role ${String(meta.role || 'unknown').toUpperCase()}`
            : `MYIR Zynq-7000 · ${opMode.mode}`);
    }
    if (envBadge) {
      const eb = ADAPTER.getEnvBadge();
      envBadge.textContent = eb.text;
      envBadge.className = eb.cls;
    }
    if (demoBtn) {
      demoBtn.hidden = !ADAPTER.caps.supportsDemoToggle;
      demoBtn.textContent = ADAPTER.isDemo() ? 'Switch to Cloud' : 'Offline Demo';
      demoBtn.className = ADAPTER.isDemo() ? 'hdr-btn pri' : 'hdr-btn';
    }
    if (footText) footText.innerHTML = ADAPTER.getFooterText();
    const sf = ADAPTER.getSidebarFoot();
    if (sideFoot1) sideFoot1.innerHTML = sf[0] || '';
    if (sideFoot2) sideFoot2.innerHTML = sf[1] || '';

    if (pageTitle) pageTitle.textContent = TAB_TITLES[activeTab] || 'Poultry Farm Controller';
    $$('#tabs .tab').forEach((x) => x.classList.toggle('on', x.dataset.tab === activeTab));
    renderMobileStrip();

    const updTxt = lastPollOkMs ? `Updated ${new Date(lastPollOkMs).toLocaleTimeString()}` : '';
    const alarms = (state && state.alarms) ? state.alarms : [];
    if (notifCount) {
      notifCount.textContent = String(alarms.length);
      notifCount.className = alarms.length > 0 ? 'pill-cnt hot' : 'pill-cnt';
    }

    const roleLbl = ADAPTER.caps.isCloud ? String(ADAPTER.getRole() || 'unknown').toUpperCase() : 'OK';
    if (connected) {
      if (ADAPTER.caps.isCloud && !ADAPTER.isDemo() && state && state.board_online === false) {
        linkBadge.textContent = 'CLOUD OK · BOARD OFFLINE';
        linkBadge.className = 'badge warn';
        offlineBanner.hidden = false;
        offlineBanner.textContent = `BOARD OFFLINE IN CLOUD — Last board sync ${fmtTs(state.last_report_ts)}. Local controller runs autonomously; queued cloud commands wait until board reconnects.`;
        connLabel.textContent = `Cloud OK · Board Offline · Role ${roleLbl}`;
        scadaLed.className = 'led warn';
      } else {
        linkBadge.textContent = busy ? 'SYNCING…' : (ADAPTER.isDemo() ? 'DEMO SIM' : (ADAPTER.caps.isCloud ? 'CLOUD + BOARD' : 'ONLINE'));
        linkBadge.className = busy ? 'badge sw-loading' : 'badge ok';
        offlineBanner.hidden = true;
        connLabel.textContent = state
          ? `${ADAPTER.isDemo() ? 'Demo' : (ADAPTER.caps.isCloud ? `Cloud (${roleLbl})` : `Daemon ${state.io_backend || 'unknown'}`)} · Phase ${state.phase || 'NORMAL'}${updTxt ? ` · ${updTxt}` : ''}`
          : `Online${updTxt ? ` · ${updTxt}` : ''}`;
        scadaLed.className = alarms.some((a) => a.level === 'CRITICAL') ? 'led bad' : (alarms.length ? 'led warn' : 'led on');
      }
      if (keyBtn) {
        keyBtn.textContent = ADAPTER.isDemo() ? `Demo: ${roleLbl}` : (ADAPTER.caps.isCloud ? `Key: ${roleLbl}` : (getKey() ? 'Key: OK' : 'Key: LOCAL'));
        keyBtn.className = 'hdr-btn';
      }
    } else if (meta.configMissing) {
      linkBadge.textContent = 'CONFIG NEEDED';
      linkBadge.className = 'badge bad';
      offlineBanner.hidden = false;
      offlineBanner.textContent = 'CONFIGURATION REQUIRED — Set APPS_SCRIPT_URL in config.js or click Offline Demo for simulated preview.';
      connLabel.textContent = 'Missing Apps Script /exec URL';
      scadaLed.className = 'led bad';
    } else if (lastErrKind === 'auth') {
      linkBadge.textContent = 'AUTH ERROR';
      linkBadge.className = 'badge bad';
      offlineBanner.hidden = false;
      offlineBanner.textContent = ADAPTER.caps.isCloud
        ? 'Cloud authentication rejected — Tap Key to enter your viewer, operator, or admin key.'
        : 'HTTP 401 Unauthorized — USB HMI key missing or invalid. Tap Key to authenticate.';
      if (keyBtn) { keyBtn.textContent = 'Key: REQUIRED'; keyBtn.className = 'hdr-btn dng'; }
      connLabel.textContent = 'Authentication Required · Tap Key';
      scadaLed.className = 'led bad';
    } else if (lastErrKind === 'lockout') {
      linkBadge.textContent = 'RATE LOCKED';
      linkBadge.className = 'badge bad';
      offlineBanner.hidden = false;
      offlineBanner.textContent = 'HTTP 429 Locked Out — Too many invalid key attempts. Wait ~60s then tap Key.';
      if (keyBtn) { keyBtn.textContent = 'Key: LOCKED'; keyBtn.className = 'hdr-btn dng'; }
      connLabel.textContent = `Locked out (retrying in ${Math.round(retryDelayMs / 1000)} s)`;
      scadaLed.className = 'led bad';
    } else if (lastErrKind === 'daemon_down') {
      linkBadge.textContent = 'DAEMON DOWN';
      linkBadge.className = 'badge bad';
      offlineBanner.hidden = false;
      offlineBanner.textContent = 'USB HMI reachable, but controller daemon (poultryd) is not responding. Retrying…';
      if (keyBtn) { keyBtn.textContent = getKey() ? 'Key: SET' : 'Key: LOCAL'; keyBtn.className = 'hdr-btn'; }
      connLabel.textContent = `Daemon down (retrying every ${Math.round(retryDelayMs / 1000)} s)`;
      scadaLed.className = 'led warn';
    } else {
      linkBadge.textContent = ADAPTER.caps.isCloud ? 'CLOUD OFFLINE' : 'OFFLINE';
      linkBadge.className = 'badge bad';
      offlineBanner.hidden = false;
      offlineBanner.textContent = ADAPTER.caps.isCloud
        ? 'CLOUD OFFLINE — Cannot reach Google Apps Script backend. Use Offline Demo or connect locally via USB/Ethernet HMI.'
        : 'OFFLINE — USB / Local Ethernet HMI Disconnected. Board daemon & FPGA autonomous safety continue running independently. Reconnecting…';
      if (keyBtn) { keyBtn.textContent = getKey() ? 'Key: SET' : 'Key: LOCAL'; keyBtn.className = 'hdr-btn'; }
      connLabel.textContent = `Offline (retrying every ${Math.round(retryDelayMs / 1000)} s)${updTxt ? ` · Last ${updTxt}` : ''}`;
      scadaLed.className = 'led bad';
    }

    const opInfo = getOperatingModeInfo();
    if (simBadge) {
      simBadge.hidden = false;
      simBadge.textContent = opInfo.mode;
      simBadge.className = opInfo.badgeCls;
      simBadge.title = opInfo.reason;
    }
    if (simBanner) {
      simBanner.hidden = !opInfo.showBanner;
      simBanner.className = opInfo.bannerCls;
      if (opInfo.showBanner) {
        simBanner.textContent = `${opInfo.mode} — ${opInfo.reason}`;
      }
    }
    const clockStr = state && state.ts_ist
      ? `${state.ts_ist} IST`
      : (state && state.ts ? fmtTs(state.ts) : new Date().toLocaleTimeString());
    if (hdrClock) hdrClock.textContent = clockStr;
    if (state) {
      $('#clockText').textContent = clockStr;
      if (alarms.length && prof.alarm_banner) {
        alarmTop.hidden = false;
        alarmTop.textContent = `ACTIVE ALARM (${alarms.length}): ${alarms.map((a) => a.id).join(', ')} — Tap to inspect`;
      } else {
        alarmTop.hidden = true;
      }
    }
  }

  $('#alarmTopBanner').onclick = () => switchTab('alarms');
  $('#alarmTopBanner').onkeydown = (e) => { if (e.key === 'Enter' || e.key === ' ') switchTab('alarms'); };
  if ($('#notifBtn')) $('#notifBtn').onclick = () => switchTab('alarms');
  if ($('#menuBtn')) $('#menuBtn').onclick = openSidebarDrawer;
  if ($('#closeSidebarBtn')) $('#closeSidebarBtn').onclick = closeSidebarDrawer;
  if ($('#sidebarBackdrop')) $('#sidebarBackdrop').onclick = closeSidebarDrawer;

  async function sendCommand(payload, label, confirmText) {
    if (!connected || busy || !ADAPTER.canControl()) return;
    if (confirmText && !(await showConfirmModal('Confirm Control Action', confirmText, 'Confirm', false))) return;
    const opKey = payload.cmd === 'set_light_mode' ? 'light' : (payload.channel || payload.cmd || 'op');
    pendingOps.add(opKey);
    busy = true;
    render();
    showCmd(`Sending: ${label}…`, '', 0);
    try {
      const r = await apiFetch('/api/command', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(payload)
      });
      if (r.status === 401) {
        lastErrKind = 'auth';
        promptKey('Access key required or invalid. Enter HMI access key:');
        throw new Error('unauthorized');
      }
      if (!r.ok || !r.data || r.data.ok === false) {
        throw new Error((r.data && (r.data.msg || r.data.error)) || `HTTP ${r.status}`);
      }
      const id = r.data.id;
      showCmd(`Queued (${id}): ${label}…`, '', 0);
      const maxTries = ADAPTER.caps.cmdPollMax || 12;
      const pollWait = ADAPTER.caps.cmdPollMs || 450;
      let done = false;
      for (let i = 0; i < maxTries; i++) {
        await new Promise((res) => setTimeout(res, pollWait));
        const pr = await apiFetch(`/api/command/${encodeURIComponent(id)}`);
        if (pr.ok && pr.data && pr.data.state && !['queued', 'delivered'].includes(pr.data.state)) {
          if (pr.data.state === 'applied') {
            showCmd(`Applied (${pr.data.source || 'UART_HMI'}): ${label}`, 'ok');
          } else {
            showCmd(`Rejected (${pr.data.state}): ${pr.data.msg || label}`, 'err');
          }
          done = true;
          break;
        }
      }
      if (!done && ADAPTER.caps.isCloud) {
        showCmd(`Still pending on board (${id}): ${label} — check Event History`, 'warn', 8000);
      }
    } catch (e) {
      showCmd(`Failed: ${label} — ${e.message}`, 'err');
    } finally {
      pendingOps.delete(opKey);
      busy = false;
      render();
      pollNow();
    }
  }

  async function sendBulkFanCommands(items, label) {
    if (!connected || busy || !items.length || !ADAPTER.canControl()) return;
    items.forEach((it) => pendingOps.add(it.channel));
    busy = true;
    render();
    let applied = 0, failed = 0;
    try {
      for (let i = 0; i < items.length; i++) {
        const it = items[i];
        showCmd(`${label} (${i + 1}/${items.length}): ${it.channel} -> ${it.value}…`, '', 0);
        const r = await apiFetch('/api/command', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ cmd: 'set_fan_mode', channel: it.channel, value: it.value, duration_s: it.duration_s || undefined })
        });
        if (r.ok && r.data && r.data.ok !== false) applied++;
        else failed++;
        if (i + 1 < items.length) await new Promise((res) => setTimeout(res, 85));
      }
      await new Promise((res) => setTimeout(res, 650));
      showCmd(`${label}: ${applied} queued${failed ? `, ${failed} rejected` : ''}`, failed ? 'warn' : 'ok');
    } catch (e) {
      showCmd(`${label} failed: ${e.message}`, 'err');
    } finally {
      items.forEach((it) => pendingOps.delete(it.channel));
      busy = false;
      render();
      pollNow();
    }
  }

  async function sendAck(alarmId, muteMin) {
    if (!connected || busy || !ADAPTER.canControl()) return;
    pendingOps.add('ack');
    busy = true;
    render();
    try {
      const body = muteMin != null ? { alarm: alarmId || 'all', mute_min: muteMin } : { alarm: alarmId || 'all' };
      const r = await apiFetch('/api/ack', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body)
      });
      if (!r.ok) throw new Error((r.data && (r.data.msg || r.data.error)) || `HTTP ${r.status}`);
      showCmd(muteMin != null ? `Acknowledge + mute (${muteMin} min) queued` : 'Alarm acknowledge queued', 'ok');
    } catch (e) {
      showCmd(`Ack failed: ${e.message}`, 'err');
    } finally {
      pendingOps.delete('ack');
      busy = false;
      pollNow();
    }
  }

  /* ---- Animated SVG Fan Indicator & SCADA Gauges ---- */
  function fanMaskReason(fan) {
    if (!state) return null;
    const ch = `fan${fan.id}`;
    const m = (state.masks || []).find((x) => x.output === ch);
    return m ? (m.reason || 'masked') : null;
  }

  function isFanSuspect(fan) {
    if (!state) return false;
    return (state.alarms || []).some((a) => a.id === 'fan_fail_suspect' && a.state === 'active') && fan.installed && fan.commanded;
  }

  function isFanFault(fan) {
    return !!fanMaskReason(fan) || isFanSuspect(fan);
  }

  function fanSvg(fan, fault, size = false) {
    const szCls = size === 'lg' ? 'lg' : (size ? 'sm' : '');
    const cls = [!fan.installed ? 'is-ni' : (fan.commanded ? 'is-on' : 'is-off'), fault ? 'is-fault' : '', szCls].filter(Boolean).join(' ');
    return `
      <svg class="fan-svg ${cls}" viewBox="0 0 48 48" role="img" aria-label="Fan ${fan.id} ${!fan.installed ? 'Not Installed' : (fan.commanded ? 'ON' : 'OFF')}">
        <circle class="fan-ring" cx="24" cy="24" r="21" />
        <g class="fan-rotor">
          <path class="fan-blade" d="M24 22 C20 12, 26 6, 31 9 C34 11, 29 19, 25 22 Z" />
          <path class="fan-blade" d="M26 24 C36 20, 42 26, 39 31 C37 34, 29 29, 26 25 Z" />
          <path class="fan-blade" d="M24 26 C28 36, 22 42, 17 39 C14 37, 19 29, 23 26 Z" />
          <path class="fan-blade" d="M22 24 C12 28, 6 22, 9 17 C11 14, 19 19, 22 23 Z" />
        </g>
        <circle class="fan-hub" cx="24" cy="24" r="4.2" />
      </svg>
    `;
  }

  const prevGaugeFrac = Object.create(null);

  function arcGaugeSvg(val, min, max, unit, targetDisp, colorVar, label) {
    const valid = val != null && !Number.isNaN(Number(val));
    const span = Math.max(0.001, max - min);
    const frac = valid ? Math.max(0, Math.min(1, (Number(val) - min) / span)) : 0;
    const key = label || unit || 'gauge';
    const prevFrac = prevGaugeFrac[key] != null ? prevGaugeFrac[key] : frac;
    prevGaugeFrac[key] = valid ? frac : 0;

    const len = 169.65;
    const off = (len * (1 - frac)).toFixed(1);
    const pOff = (len * (1 - prevFrac)).toFixed(1);
    const ang = `${(-90 + frac * 180).toFixed(1)}deg`;
    const pAng = `${(-90 + prevFrac * 180).toFixed(1)}deg`;

    const tFrac = (targetDisp != null && !Number.isNaN(Number(targetDisp)))
      ? Math.max(0, Math.min(1, (Number(targetDisp) - min) / span))
      : null;
    let tDot = '';
    if (tFrac != null) {
      const angRad = Math.PI * (1 - tFrac);
      const tx = (70 + 54 * Math.cos(angRad)).toFixed(1);
      const ty = (68 - 54 * Math.sin(angRad)).toFixed(1);
      tDot = `<circle cx="${tx}" cy="${ty}" r="4.2" fill="var(--warn)" stroke="var(--card)" stroke-width="1.4" />`;
    }
    /* Outer-rim 2D pointer sits outside the numeric digits cleanly */
    const needle = valid
      ? `<g class="gauge-needle" style="--g-ang:${ang};--g-ang-prev:${pAng}"><polygon points="70,11 65.5,3 74.5,3" fill="var(--fg)" /></g>`
      : '';
    return `
      <div class="gauge-wrap">
        <svg class="gauge-svg" viewBox="0 0 140 84" role="img" aria-label="${esc(label)} ${valid ? Number(val).toFixed(1) + unit : 'FAULT'}">
          <path d="M16 68 A54 54 0 0 1 124 68" fill="none" stroke="var(--bd)" stroke-width="10" stroke-linecap="round" />
          ${valid ? `<path class="gauge-arc-fill" d="M16 68 A54 54 0 0 1 124 68" fill="none" stroke="${colorVar}" stroke-width="10" stroke-linecap="round" style="--g-off:${off};--g-off-prev:${pOff}" />` : ''}
          ${tDot}
          ${needle}
          <text x="70" y="56" text-anchor="middle" class="mono" style="font-size:19px;font-weight:800;fill:var(--fg)">${valid ? Number(val).toFixed(1) + unit : 'FAULT'}</text>
          <text x="16" y="81" style="font-size:10px;fill:var(--mut)">${min}${esc(unit)}</text>
          <text x="124" y="81" text-anchor="end" style="font-size:10px;fill:var(--mut)">${max}${esc(unit)}</text>
        </svg>
      </div>
    `;
  }

  /* ---- Flat 2D Overview Equipment Illustrations (Backend-State Driven) ---- */
  function coolPadSvg(active, blockedOrFault, live) {
    const on = !!live && !!active && !blockedOrFault;
    const strokeMain = !live ? 'var(--mut)' : (blockedOrFault ? 'var(--warn)' : (on ? 'var(--cool)' : 'var(--bd-hi)'));
    const cls = ['ov-svg', on ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Cooling Pad ${on ? 'ON' : 'OFF'}">
        <line x1="10" y1="10" x2="62" y2="10" stroke="${strokeMain}" stroke-width="4" stroke-linecap="round" />
        <rect x="13" y="16" width="46" height="40" rx="5" fill="var(--soft)" stroke="${strokeMain}" stroke-width="2.4" />
        <line x1="25" y1="18" x2="25" y2="54" stroke="${on ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2.4" stroke-linecap="round" class="pad-stream s1" />
        <line x1="36" y1="18" x2="36" y2="54" stroke="${on ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2.4" stroke-linecap="round" class="pad-stream s2" />
        <line x1="47" y1="18" x2="47" y2="54" stroke="${on ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2.4" stroke-linecap="round" class="pad-stream s3" />
        <line x1="16" y1="29" x2="56" y2="29" stroke="var(--bd)" stroke-width="1.2" opacity="0.55" />
        <line x1="16" y1="42" x2="56" y2="42" stroke="var(--bd)" stroke-width="1.2" opacity="0.55" />
      </svg>
    `;
  }

  function heaterSvg(active, enabled, fault, live) {
    const on = !!live && !!active && !fault;
    const col = !live ? 'var(--mut)' : (fault ? 'var(--bad)' : (on ? 'var(--heat)' : (enabled ? 'var(--bd-hi)' : 'var(--mut)')));
    const cls = ['ov-svg', on ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Heater ${fault ? 'Fault' : (on ? 'ON' : 'OFF')}">
        <path class="heat-wave w1" d="M23 31 Q19 25 23 19 T23 9" fill="none" stroke="${col}" stroke-width="2.6" stroke-linecap="round" />
        <path class="heat-wave w2" d="M36 31 Q32 24 36 17 T36 7" fill="none" stroke="${col}" stroke-width="2.6" stroke-linecap="round" />
        <path class="heat-wave w3" d="M49 31 Q45 25 49 19 T49 9" fill="none" stroke="${col}" stroke-width="2.6" stroke-linecap="round" />
        <rect x="13" y="36" width="46" height="20" rx="4" fill="${on ? 'rgba(251, 146, 60, 0.14)' : 'var(--soft)'}" stroke="${col}" stroke-width="2.4" />
        <line x1="21" y1="46" x2="51" y2="46" stroke="${col}" stroke-width="3" stroke-linecap="round" />
      </svg>
    `;
  }

  function isPowerFault(p) {
    if (!p || !p.fault) return false;
    const f = String(p.fault).trim().toLowerCase();
    return f !== '' && f !== 'none' && f !== 'ok' && f !== 'clear' && f !== 'false' && f !== '0';
  }

  function getPowerFeedback(p, live) {
    const obj = p || {};
    const enabled = !!live && obj.enabled !== false;
    const ebAvail = typeof obj.main_eb_available === 'boolean' ? obj.main_eb_available : (typeof obj.grid_ok === 'boolean' ? obj.grid_ok : obj.source !== 'GEN' && obj.source !== 'NONE');
    const genAvail = typeof obj.generator_available === 'boolean' ? obj.generator_available : (typeof obj.gen_ok === 'boolean' ? obj.gen_ok : obj.source === 'GEN' || obj.source === 'BOTH');
    const src = obj.source || (ebAvail && genAvail ? 'BOTH' : (ebAvail ? 'EB' : (genAvail ? 'GEN' : 'NONE')));
    const alert = obj.alert || (!ebAvail && !genAvail ? 'both_power_lost' : (!ebAvail ? 'main_eb_power_lost' : 'none'));
    const fault = !!(live && (!ebAvail && !genAvail));
    const warn = !!(live && !ebAvail && genAvail);
    return {
      enabled,
      ebAvail,
      genAvail,
      source: src,
      alert,
      lastChangeTs: obj.last_change_ts || 0,
      fault,
      warn
    };
  }

  function powerFlowSvg(power, live) {
    const fb = getPowerFeedback(power, live);
    const anyAvail = fb.enabled && (fb.ebAvail || fb.genAvail);
    const ebCol = !live ? 'var(--mut)' : (!fb.enabled ? 'var(--mut)' : (fb.ebAvail ? 'var(--ok)' : 'var(--bad)'));
    const genCol = !live ? 'var(--mut)' : (!fb.enabled ? 'var(--mut)' : (fb.genAvail ? 'var(--ok)' : 'var(--bd-hi)'));
    const busCol = !live ? 'var(--mut)' : (fb.fault ? 'var(--bad)' : (fb.ebAvail ? 'var(--ok)' : (fb.genAvail ? 'var(--warn)' : 'var(--bd-hi)')));
    const cls = ['ov-svg', 'wide', anyAvail ? 'is-active' : ''].filter(Boolean).join(' ');
    const aria = `Power Detection: Main/EB ${fb.ebAvail ? 'Available' : 'Not Available'}, Generator ${fb.genAvail ? 'Available' : 'Not Available'}`;
    return `
      <svg class="${cls}" viewBox="0 0 210 96" role="img" aria-label="${esc(aria)}">
        <rect x="64" y="4" width="82" height="18" rx="4" fill="${anyAvail ? 'var(--ok-dim)' : 'var(--bad-dim)'}" stroke="${busCol}" stroke-width="1.8" />
        <text x="105" y="16" text-anchor="middle" style="font-size:8px;font-weight:800;fill:var(--fg)">INPUT MONITOR</text>

        <rect x="6" y="34" width="88" height="54" rx="7" fill="${fb.ebAvail ? 'var(--ok-dim)' : 'var(--bad-dim)'}" stroke="${ebCol}" stroke-width="2.2" />
        <text x="50" y="54" text-anchor="middle" style="font-size:8.5px;font-weight:800;fill:${ebCol}">MAIN / EB</text>
        <text x="50" y="70" text-anchor="middle" style="font-size:8px;font-weight:800;fill:var(--fg)">${!fb.enabled ? 'UNAVAILABLE' : (fb.ebAvail ? 'AVAILABLE' : 'NOT AVAIL')}</text>

        <rect x="116" y="34" width="88" height="54" rx="7" fill="${fb.genAvail ? 'var(--ok-dim)' : 'var(--soft)'}" stroke="${genCol}" stroke-width="2.2" />
        <text x="160" y="54" text-anchor="middle" style="font-size:8.5px;font-weight:800;fill:${genCol}">GENERATOR</text>
        <text x="160" y="70" text-anchor="middle" style="font-size:8px;font-weight:800;fill:var(--fg)">${!fb.enabled ? 'UNAVAILABLE' : (fb.genAvail ? 'AVAILABLE' : 'NOT AVAIL')}</text>

        <line x1="50" y1="34" x2="86" y2="22" stroke="${ebCol}" stroke-width="2.2" stroke-dasharray="3 2" />
        <line x1="160" y1="34" x2="124" y2="22" stroke="${genCol}" stroke-width="2.2" stroke-dasharray="3 2" />
      </svg>
    `;
  }

  function lightBulbSvg(lights, live) {
    const on = !!live && !!(lights && lights.on);
    const col = !live ? 'var(--mut)' : (on ? 'var(--warn)' : 'var(--bd-hi)');
    const cls = ['ov-svg', on ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Lights ${on ? 'ON' : 'OFF'}">
        <circle class="bulb-halo" cx="36" cy="27" r="20" fill="var(--warn)" />
        <g class="bulb-rays" stroke="${col}" stroke-width="2.4" stroke-linecap="round">
          <line x1="36" y1="4" x2="36" y2="9" />
          <line x1="16" y1="14" x2="20" y2="17" />
          <line x1="56" y1="14" x2="52" y2="17" />
          <line x1="12" y1="28" x2="17" y2="28" />
          <line x1="60" y1="28" x2="55" y2="28" />
        </g>
        <path d="M27 41 C21 37 19 29 22 22 C25 16 30 13 36 13 C42 13 47 16 50 22 C53 29 51 37 45 41 L43 47 H29 Z" fill="${on ? 'var(--warn-dim)' : 'var(--soft)'}" stroke="${col}" stroke-width="2.4" stroke-linejoin="round" />
        <line x1="30" y1="52" x2="42" y2="52" stroke="${col}" stroke-width="2.8" stroke-linecap="round" />
        <line x1="32" y1="57" x2="40" y2="57" stroke="${col}" stroke-width="2.4" stroke-linecap="round" />
      </svg>
    `;
  }

  function alarmPulseSvg(alarms, live, sizeCls = 'sm') {
    const list = Array.isArray(alarms) ? alarms : [];
    const crit = !!live && list.some((a) => a.level === 'CRITICAL');
    const warn = !!live && !crit && list.length > 0;
    const clear = !!live && list.length === 0;
    const col = !live ? 'var(--mut)' : (crit ? 'var(--bad)' : (warn ? 'var(--warn)' : 'var(--ok)'));
    const cls = ['ov-svg', sizeCls, crit ? 'is-crit' : (warn ? 'is-warn' : '')].filter(Boolean).join(' ');
    if (clear) {
      return `
        <svg class="ov-svg ${sizeCls}" viewBox="0 0 48 48" role="img" aria-label="Alarms Clear">
          <path d="M24 6 L39 12 V23 C39 32 32 39 24 42 C16 39 9 32 9 23 V12 Z" fill="var(--ok-dim)" stroke="var(--ok)" stroke-width="2.4" stroke-linejoin="round" />
          <path d="M16 24 L22 30 L33 18" fill="none" stroke="var(--ok)" stroke-width="2.8" stroke-linecap="round" stroke-linejoin="round" />
        </svg>
      `;
    }
    return `
      <svg class="${cls}" viewBox="0 0 48 48" role="img" aria-label="Alarms ${crit ? 'Critical' : (warn ? 'Warning' : 'Offline')}">
        <circle class="alarm-ring" cx="24" cy="25" r="19" fill="none" stroke="${col}" stroke-width="2.2" />
        <g class="alarm-body">
          <path d="M24 7 L42 38 H6 Z" fill="${crit ? 'var(--bad-dim)' : (warn ? 'var(--warn-dim)' : 'var(--soft)')}" stroke="${col}" stroke-width="2.4" stroke-linejoin="round" />
          <line x1="24" y1="18" x2="24" y2="28" stroke="${col}" stroke-width="2.8" stroke-linecap="round" />
          <circle cx="24" cy="33" r="1.8" fill="${col}" />
        </g>
      </svg>
    `;
  }

  function healthSummarySvg(kind) {
    if (kind === 'crit' || kind === 'warn') return alarmPulseSvg([{ level: kind === 'crit' ? 'CRITICAL' : 'WARNING' }], true, 'sm');
    if (kind === 'ok') return alarmPulseSvg([], true, 'sm');
    if (kind === 'warm') {
      return `
        <svg class="ov-svg sm" viewBox="0 0 48 48" role="img" aria-label="Warm Cooling Active">
          <circle cx="24" cy="24" r="20" fill="var(--warn-dim)" stroke="var(--warn)" stroke-width="2.4" />
          <path d="M24 12 C20 17 18 22 18 26 A6 6 0 0 0 30 26 C30 22 28 17 24 12 Z" fill="none" stroke="var(--warn)" stroke-width="2.2" />
          <circle cx="24" cy="26" r="2.6" fill="var(--warn)" />
        </svg>
      `;
    }
    return `
      <svg class="ov-svg sm" viewBox="0 0 48 48" role="img" aria-label="Link Offline">
        <circle cx="24" cy="24" r="20" fill="var(--soft)" stroke="var(--mut)" stroke-width="2.2" stroke-dasharray="4 3" />
        <line x1="16" y1="16" x2="32" y2="32" stroke="var(--mut)" stroke-width="2.4" stroke-linecap="round" />
        <line x1="32" y1="16" x2="16" y2="32" stroke="var(--mut)" stroke-width="2.4" stroke-linecap="round" />
      </svg>
    `;
  }

  function networkStatusSvg(live, nInfo, s, isCloud, isDemo) {
    if (isDemo) {
      return `
        <svg class="ov-svg" viewBox="0 0 72 64" role="img" aria-label="Demo Virtual Network">
          <rect x="10" y="18" width="52" height="28" rx="6" fill="var(--soft)" stroke="var(--warn)" stroke-width="2.2" stroke-dasharray="5 3" />
          <text x="36" y="36" text-anchor="middle" style="font-size:11px;font-weight:800;fill:var(--warn)">DEMO</text>
        </svg>
      `;
    }
    if (isCloud) {
      const boardUp = !!live && s?.board_online !== false;
      const col = !live ? 'var(--bad)' : (boardUp ? 'var(--ok)' : 'var(--warn)');
      const cls = ['ov-svg', boardUp ? 'is-active' : ''].filter(Boolean).join(' ');
      return `
        <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Cloud Wi-Fi ${boardUp ? 'Connected' : 'Offline'}">
          <path class="wifi-arc3" d="M12 26 C26 14 46 14 60 26" fill="none" stroke="${col}" stroke-width="3.2" stroke-linecap="round" opacity="${boardUp ? '1' : '0.35'}" />
          <path class="wifi-arc2" d="M20 35 C29 26 43 26 52 35" fill="none" stroke="${col}" stroke-width="3.2" stroke-linecap="round" opacity="${boardUp ? '1' : '0.45'}" />
          <path class="wifi-arc1" d="M28 43 C32 38 40 38 44 43" fill="none" stroke="${col}" stroke-width="3.2" stroke-linecap="round" />
          <circle cx="36" cy="51" r="3.4" fill="${col}" />
          ${!boardUp ? '<line x1="16" y1="50" x2="56" y2="14" stroke="var(--warn)" stroke-width="2.6" stroke-linecap="round" />' : ''}
        </svg>
      `;
    }
    const eth = String(nInfo?.eth0 || s?.net?.eth0 || '').toLowerCase();
    const hasIp = !!(nInfo?.ip || s?.net?.ip);
    const ethUp = !!live && (eth === 'up' || hasIp);
    const col = !live ? 'var(--bad)' : (ethUp ? 'var(--ok)' : 'var(--warn)');
    const cls = ['ov-svg', ethUp ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Ethernet ${ethUp ? 'Connected' : 'Down'}">
        <rect x="6" y="20" width="20" height="24" rx="4" fill="${ethUp ? 'var(--ok-dim)' : 'var(--soft)'}" stroke="${col}" stroke-width="2.2" />
        <rect x="46" y="20" width="20" height="24" rx="4" fill="${ethUp ? 'var(--ok-dim)' : 'var(--soft)'}" stroke="${col}" stroke-width="2.2" />
        <line x1="26" y1="32" x2="46" y2="32" stroke="${col}" stroke-width="3" class="eth-flow" />
        <circle cx="16" cy="32" r="3.2" fill="${col}" />
        <circle cx="56" cy="32" r="3.2" fill="${col}" />
      </svg>
    `;
  }

  function waterPumpSvg(padOn, sumpLow, blocked, live) {
    const running = !!live && !!padOn && !sumpLow && !blocked;
    const tankCol = !live ? 'var(--mut)' : (sumpLow ? 'var(--bad)' : (running ? 'var(--cool)' : 'var(--info)'));
    const cls = ['ov-svg', running ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Water Pump ${sumpLow ? 'Low Tank' : (running ? 'Running' : 'Idle')}">
        <rect x="8" y="24" width="26" height="32" rx="4" fill="var(--soft)" stroke="${tankCol}" stroke-width="2.2" />
        <rect x="11" y="${sumpLow ? '46' : '34'}" width="20" height="${sumpLow ? '7' : '19'}" rx="2" fill="${sumpLow ? 'var(--bad-dim)' : 'var(--info-dim)'}" />
        <circle cx="52" cy="40" r="11" fill="${running ? 'var(--info-dim)' : 'var(--soft)'}" stroke="${running ? 'var(--cool)' : 'var(--bd-hi)'}" stroke-width="2.2" />
        <text x="52" y="43" text-anchor="middle" style="font-size:8px;font-weight:800;fill:${running ? 'var(--cool)' : 'var(--mut)'}">PUMP</text>
        <line x1="34" y1="40" x2="41" y2="40" stroke="${tankCol}" stroke-width="2.6" />
        <line x1="52" y1="29" x2="52" y2="10" stroke="${running ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2.6" class="pad-stream s1" />
      </svg>
    `;
  }

  function foggerSvg(fogOn, rhBlocked, live) {
    const running = !!live && !!fogOn && !rhBlocked;
    const strokeCol = !live ? 'var(--mut)' : (rhBlocked ? 'var(--warn)' : (running ? 'var(--cool)' : 'var(--bd-hi)'));
    const cls = ['ov-svg', running ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Interior Fogger ${running ? 'Misting' : (rhBlocked ? 'Blocked by Humidity' : 'Off')}">
        <line x1="12" y1="16" x2="60" y2="16" stroke="${strokeCol}" stroke-width="3" stroke-linecap="round" />
        <rect x="20" y="16" width="6" height="8" rx="1" fill="${strokeCol}" />
        <rect x="33" y="16" width="6" height="8" rx="1" fill="${strokeCol}" />
        <rect x="46" y="16" width="6" height="8" rx="1" fill="${strokeCol}" />
        <line x1="23" y1="26" x2="18" y2="48" stroke="${running ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2" class="pad-stream s1" />
        <line x1="36" y1="26" x2="36" y2="50" stroke="${running ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2" class="pad-stream s2" />
        <line x1="49" y1="26" x2="54" y2="48" stroke="${running ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2" class="pad-stream s3" />
      </svg>
    `;
  }

  function rooftopCoolSvg(roofOn, live) {
    const running = !!live && !!roofOn;
    const strokeCol = !live ? 'var(--mut)' : (running ? 'var(--info)' : 'var(--bd-hi)');
    const cls = ['ov-svg', running ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 72 64" role="img" aria-label="Rooftop Cooling ${running ? 'Active' : 'Standby'}">
        <polygon points="8,36 36,16 64,36" fill="${running ? 'var(--info-dim)' : 'var(--soft)'}" stroke="${strokeCol}" stroke-width="2.4" stroke-linejoin="round" />
        <rect x="14" y="36" width="44" height="18" rx="3" fill="var(--soft)" stroke="${strokeCol}" stroke-width="2" />
        <line x1="36" y1="6" x2="36" y2="15" stroke="${running ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2.4" class="pad-stream s1" />
        <line x1="22" y1="12" x2="16" y2="26" stroke="${running ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2" class="pad-stream s2" />
        <line x1="50" y1="12" x2="56" y2="26" stroke="${running ? 'var(--cool)' : 'var(--mut)'}" stroke-width="2" class="pad-stream s3" />
      </svg>
    `;
  }

  function feederFlowSvg(mainFeeder, lines, live) {
    const mf = mainFeeder || { on: false, installed: true };
    const mfInst = mf.installed !== false;
    const mfOn = !!live && mfInst && !!mf.on;
    const mfCol = !live ? 'var(--mut)' : (!mfInst ? 'var(--bd)' : (mfOn ? 'var(--ok)' : 'var(--bd-hi)'));
    const activeLines = (lines || []).filter((l) => l && l.installed !== false);
    const rowH = 22;
    const vbH = Math.max(96, 16 + activeLines.length * rowH);
    const midY = Math.round(vbH / 2);
    const anyOn = mfOn || activeLines.some((l) => l.on && live);
    const cls = ['ov-svg', 'feeder-wide', anyOn ? 'is-active' : ''].filter(Boolean).join(' ');
    return `
      <svg class="${cls}" viewBox="0 0 264 ${vbH}" role="img" aria-label="Main Feeder and Installed Feeder Lines">
        <polygon points="14,${midY - 30} 66,${midY - 30} 54,${midY + 6} 26,${midY + 6}" fill="${mfOn ? 'var(--ok-dim)' : 'var(--soft)'}" stroke="${mfCol}" stroke-width="2.2" stroke-linejoin="round" />
        <rect x="24" y="${midY + 6}" width="32" height="20" rx="4" fill="var(--soft)" stroke="${mfCol}" stroke-width="2" />
        <text x="40" y="${midY - 8}" text-anchor="middle" style="font-size:8.5px;font-weight:800;fill:${mfCol}">MAIN</text>
        <text x="40" y="${midY + 19}" text-anchor="middle" style="font-size:8px;font-weight:700;fill:var(--fg)">${!mfInst ? 'N/I' : (mfOn ? 'ON' : 'OFF')}</text>
        <line x1="60" y1="${midY}" x2="108" y2="${midY}" stroke="${mfCol}" stroke-width="3" class="auger-flow ${mfOn ? 'flow-on' : ''}" />
        <line x1="108" y1="14" x2="108" y2="${vbH - 14}" stroke="var(--bd-hi)" stroke-width="3" stroke-linecap="round" />
        ${activeLines.map((ln, idx) => {
          const y = 18 + idx * rowH;
          const on = !!live && !!ln.on;
          const col = !live ? 'var(--mut)' : (on ? 'var(--ok)' : 'var(--bd-hi)');
          const lbl = ln.meta?.name || ln.name || ln.id;
          return `
            <line x1="108" y1="${y}" x2="150" y2="${y}" stroke="${col}" stroke-width="2.6" class="auger-flow ${on ? 'flow-on' : ''}" />
            <rect x="152" y="${y - 9}" width="104" height="17" rx="4" fill="${on ? 'var(--ok-dim)' : 'var(--soft)'}" stroke="${col}" stroke-width="1.8" />
            <text x="204" y="${y + 3}" text-anchor="middle" style="font-size:8px;font-weight:800;fill:var(--fg)">${esc(lbl.slice(0, 14))} · ${on ? 'ON' : 'OFF'}</text>
          `;
        }).join('') || `<text x="184" y="${midY + 3}" text-anchor="middle" style="font-size:9px;fill:var(--mut)">No lines installed</text>`}
      </svg>
    `;
  }

  function renderTrendSvg() {
    if (trendPoints.length === 0) {
      return '<div class="mut">Waiting for first local telemetry sample…</div>';
    }
    if (trendPoints.length === 1) {
      const p0 = trendPoints[0];
      return `<div class="mut">1st sample collected: <b>${p0.temp != null ? esc(fmtTemp(p0.temp)) : 'FAULT'}</b> · <b>${p0.rh != null ? esc(p0.rh) + '%RH' : '—'}</b> — plotting trend curve in 1s…</div>`;
    }
    const W = 560, H = 128, pad = 10;
    const temps = trendPoints.map((p) => p.temp).filter((x) => x != null);
    const tMin = temps.length ? Math.min(10, Math.floor(Math.min(...temps) - 2)) : 10;
    const tMax = temps.length ? Math.max(40, Math.ceil(Math.max(...temps) + 2)) : 45;
    const n = trendPoints.length;
    const xAt = (i) => pad + (i / Math.max(1, n - 1)) * (W - pad * 2);
    const yTemp = (c) => H - pad - ((c - tMin) / Math.max(1, tMax - tMin)) * (H - pad * 2);
    const yRh = (r) => H - pad - (Math.max(0, Math.min(100, r)) / 100) * (H - pad * 2);

    const tPts = trendPoints.map((p, i) => p.temp != null ? `${xAt(i).toFixed(1)},${yTemp(p.temp).toFixed(1)}` : null).filter(Boolean).join(' ');
    const rPts = trendPoints.map((p, i) => p.rh != null ? `${xAt(i).toFixed(1)},${yRh(p.rh).toFixed(1)}` : null).filter(Boolean).join(' ');
    const tgt = state?.target_c;
    const tgtLine = (tgt != null)
      ? `<line x1="${pad}" y1="${yTemp(tgt).toFixed(1)}" x2="${W - pad}" y2="${yTemp(tgt).toFixed(1)}" stroke="var(--warn)" stroke-width="1" stroke-dasharray="4 3" />`
      : '';

    return `
      <svg class="trend-svg" viewBox="0 0 ${W} ${H + 18}" aria-label="Local Telemetry Trend">
        <line x1="${pad}" y1="${H / 2}" x2="${W - pad}" y2="${H / 2}" stroke="var(--bd)" stroke-width="1" stroke-dasharray="2 4" />
        ${tgtLine}
        ${tPts ? `<polyline fill="none" stroke="var(--heat)" stroke-width="2.2" points="${tPts}" />` : ''}
        ${rPts ? `<polyline fill="none" stroke="var(--ac)" stroke-width="2" points="${rPts}" />` : ''}
        <text x="${pad}" y="${H + 13}" style="font-size:10px;fill:var(--mut)">
          ${n} local samples ·
          <tspan fill="var(--heat)">Temp (${cToDisp(tMin)}..${cToDisp(tMax)} ${uLabel()})</tspan> ·
          <tspan fill="var(--ac)">RH (0..100 %)</tspan>
          ${tgt != null ? ` · <tspan fill="var(--warn)">Target ${fmtTemp(tgt)}</tspan>` : ''}
        </text>
      </svg>
    `;
  }

  function activeLightWindowSummary(s, ageDays) {
    const prog = s?.light_prog || [];
    if (prog.length) {
      let best = prog[0];
      if (ageDays != null) {
        for (const row of prog) {
          if (Number(row.from_day) <= ageDays) best = row;
        }
      }
      return `Age Program (Day ${best.from_day}+): ${minToHHMM(best.on_min)}–${minToHHMM(best.off_min)}`;
    }
    const wins = s?.lights || [];
    if (wins.length) {
      return `Windows: ${wins.map((w) => `${minToHHMM(w.on_min)}–${minToHHMM(w.off_min)}`).join(', ')}`;
    }
    return 'No AUTO schedule configured (stays OFF in AUTO)';
  }

  function renderOverview() {
    const s = state;
    const prof = savedProfile || defaultProfile();
    const cfg = savedSettings;
    const sensor = s.sensor || {};
    const fans = s.fans || [];
    const fansOn = fans.filter((f) => f.installed && f.commanded).length;
    const fansInst = fans.filter((f) => f.installed).length;
    const tempFansOn = fans.filter((f) => f.installed && f.role === 'TEMP' && f.commanded).length;
    const cycFansOn = fans.filter((f) => f.installed && f.role === 'CYCLE' && f.commanded).length;
    const manualCount = fans.filter((f) => f.installed && f.mode !== 'AUTO').length;
    const alarms = s.alarms || [];
    const unacked = (s.alarm_summary?.unacked || []).length;
    const pad = s.pad || {};
    const heater = s.heater || {};
    const lights = s.lights || {};
    const feeders = s.feeders || { enabled: false, items: [] };
    const feedersOn = (feeders.items || []).filter((f) => f.on).length;
    const power = s.power || {};
    const board = s.board || {};
    const masks = s.masks || [];
    const disabled = !connected || busy ? 'disabled' : '';
    const ageVal = getLiveAgeDays();
    const ageD = ageVal != null ? `${ageVal} d${s.age_held ? ' (held)' : ''}` : '—';
    const effTargetC = s.eff_target_dC != null ? s.eff_target_dC / 10 : s.target_c;
    const rhShifted = s.target_c != null && effTargetC != null && Math.abs(effTargetC - s.target_c) > 0.05;
    const dispTemp = cToDisp(sensor.temp);
    const dispTgt = cToDisp(effTargetC ?? s.target_c);
    const minDisp = activeUnit() === 'F' ? 50 : 10;
    const maxDisp = activeUnit() === 'F' ? 115 : 45;

    const fanMatrix = fans.map((f, idx) => {
      const fault = isFanFault(f);
      const maskR = fanMaskReason(f);
      const suspect = isFanSuspect(f);
      const pend = pendingOps.has(`fan${f.id}`);
      const customName = prof.fan_names[idx] || `Fan ${f.id}`;
      const grp = cfg?.fans?.[idx]?.group ?? 0;
      const mismatch = f.installed && (!!f.desired !== !!f.commanded);
      const cls = [
        !f.installed ? 'ni' : (f.commanded ? 'on' : ''),
        fault ? 'fault' : '',
        pend ? 'sw-loading' : ''
      ].filter(Boolean).join(' ');
      const stateTxt = pend ? 'LOADING…' : (!f.installed ? 'N/I (DISABLED)' : (suspect ? 'FAULT' : (maskR ? `MASKED` : (f.commanded ? 'ON' : 'OFF'))));
      return `
        <button type="button" class="scada-fan-tile ${cls}" data-jump-fan="${f.id}" title="${esc(customName)} · Actual ${f.commanded ? 'ON' : 'OFF'} / Req ${f.desired ? 'ON' : 'OFF'} (${esc(f.role)} · G${grp} · ${esc(f.mode)}${maskR ? ' · ' + esc(maskR) : ''})">
          ${fanSvg(f, fault, true)}
          <div class="scada-fan-tile-info">
            <b>F${f.id} ${esc(stateTxt)}</b>
            <small>${esc(f.role)}·G${grp}${f.mode !== 'AUTO' ? '·MAN' : ''}${mismatch ? '·≠REQ' : ''}</small>
          </div>
        </button>
      `;
    }).join('');

    const padMinFans = cfg?.pad_min_fans ?? 1;
    const heaterMaxFans = cfg?.heater_max_fans ?? 1;
    const sumpLow = alarms.some((a) => a.id === 'sump_low');
    const heaterFault = alarms.some((a) => a.id === 'heater_hw_fault');
    const padRhBlocked = cfg?.pad_rh_block_enable && sensor.rh != null && sensor.rh >= cfg.pad_rh_block_pct;
    const padMasks = masks.filter((m) => m.output === 'pad');
    const heaterMasks = masks.filter((m) => m.output === 'heater');

    const sensorsList = (sensor.sensors || []).map((x, idx) => {
      const isSht = idx === 3 || x.id === 'sensor4';
      const lbl = prof.sensor_labels[idx] || x.name || (isSht ? 'Middle (I2C SHT30)' : x.id);
      const busLbl = isSht ? 'I2C 0x44' : `#${esc(x.slave_addr ?? idx + 1)}`;
      const stLbl = x.installed === false ? 'NOT INSTALLED' : (x.fault ? (x.comm_status || 'FAULT') : (x.included_in_calc ? 'IN AVG' : 'EXCLUDED'));
      const valCls = x.installed === false ? 'mut' : (x.valid ? (x.included_in_calc ? 'ok' : 'mut') : 'bad');
      return `
        <div class="interlock-row">
          <span><b>${esc(lbl)}</b> <span class="mut">(${busLbl} · ${esc(stLbl)})</span></span>
          <span class="mono ${valCls}">${x.valid ? `${esc(fmtTemp(x.temp))} · ${x.rh != null ? esc(x.rh) + '%RH' : '—'}` : esc(stLbl)}</span>
        </div>
      `;
    }).join('') || '<div class="mut">No individual sensor entries</div>';

    const installedFeeders = (feeders.items || []).map((f, idx) => ({ f, idx, meta: prof.feeders[idx] || { name: f.name || f.id, enabled: true } }))
      .filter(({ f, meta }) => f.installed !== false && meta.enabled !== false);
    const feedersInstOn = installedFeeders.filter(({ f }) => f.on).length;
    const feederChips = installedFeeders.map(({ f, meta }) =>
      `<span class="chip ${f.on ? 'ok' : ''}">${esc(meta.name)}: ${f.on ? 'ON' : 'OFF'}</span>`
    ).join('');

    const lightSelVal = lights.mode === 'AUTO' ? 'AUTO' : (lights.on ? 'ON' : 'OFF');
    const maskSummary = masks.length
      ? masks.map((m) => `<span class="chip warn">${esc(m.output)}: ${esc(m.reason)}</span>`).join('')
      : '<span class="chip ok">No safety output masks active</span>';
    const sc = savedSched;
    const scRem = liveSchedRemainingSec();
    const scStatCls = sc?.status === 'RUNNING' ? 'ok' : (sc?.status === 'PAUSED' ? 'warn' : (sc?.status === 'COMPLETED' ? 'info' : ''));
    const scDayTxt = sc?.current_day >= 1 ? `Day ${sc.current_day} / 45` : (sc?.auto_armed ? 'Armed (Pre-Placement)' : 'Not Started');
    const scOvr = sc?.overrides?.active ? `<span class="chip warn">Overrides: ${esc(sc.overrides.count)}</span>` : '';

    const boardLive = !!connected && (!ADAPTER.caps.isCloud || ADAPTER.isDemo() || s.board_online !== false);
    const padBlocked = !!(sumpLow || padRhBlocked || padMasks.length);
    const padTileCls = !boardLive ? '' : (padBlocked ? 'is-warn' : (pad.on ? 'is-cool' : ''));
    const padStateLbl = !boardLive ? 'Offline' : (sumpLow ? 'Low Water Tank' : (padRhBlocked ? 'Humidity Too High' : (pad.on ? 'ON · Water Flowing' : (String(pad.reason || '').toLowerCase() === 'disabled' ? 'OFF (Disabled)' : 'OFF · Standby'))));
    const padSubLbl = !boardLive ? 'Waiting for board link' : (pad.on ? 'Water cooling active' : `Needs at least ${padMinFans} fan(s) to run`);

    const heaterHoldByPad = !!cfg?.heater_enable && !!pad.on;
    const heaterHoldByFans = !!cfg?.heater_enable && !pad.on && fansOn > heaterMaxFans;
    const heaterTileCls = !boardLive ? '' : (heaterFault ? 'is-bad' : (heater.on ? 'is-heat' : ''));
    const heaterModeTxt = heater.mode === 'MANUAL' ? 'MANUAL' : 'AUTO';
    const heaterStateLbl = !boardLive ? 'Offline' : (s.estop?.tripped ? 'OFF · E-Stop Active' : (heaterFault ? 'Heater Fault (Alarm)' : (heater.on ? `ON · Heating (${heaterModeTxt})` : (heater.mode === 'MANUAL' ? 'OFF (Manual)' : (!cfg?.heater_enable ? 'OFF (Not Used)' : (heaterHoldByPad ? 'Standby · Pad Active' : (heaterHoldByFans ? 'Safe Hold · Fans Cooling' : 'OFF · Ready')))))));
    const heaterSubLbl = !boardLive ? 'Waiting for board link' : (s.estop?.tripped ? 'Emergency Stop open — output forced OFF' : (heaterFault ? 'Check heater thermal cut-out & alarms' : (heater.mode === 'MANUAL' ? `Mode: MANUAL · ${heater.reason || 'manual'}` : (!cfg?.heater_enable ? 'Disabled in settings · No fault' : (heaterHoldByFans ? `Auto hold while >${heaterMaxFans} fan(s) run` : `Mode: AUTO · Up to ${heaterMaxFans} fan(s)`)))));

    const pwrFb = getPowerFeedback(power, boardLive);
    const pwrFault = pwrFb.fault;
    const pwrIsGen = boardLive && pwrFb.enabled && !pwrFb.ebAvail && pwrFb.genAvail;
    const pwrIsEb = boardLive && pwrFb.enabled && pwrFb.ebAvail;
    const pwrTileCls = !boardLive ? '' : (pwrFault ? 'is-bad' : (pwrIsGen ? 'is-warn' : (pwrIsEb ? 'is-ok' : 'is-warn')));
    const pwrStateLbl = !boardLive ? 'Offline' : (!pwrFb.enabled ? 'NOT CONFIGURED' : (pwrFault ? 'BOTH POWER LOST' : (pwrIsGen ? 'GENERATOR ONLY' : (pwrFb.ebAvail && pwrFb.genAvail ? 'EB + GEN AVAILABLE' : 'MAIN EB AVAILABLE'))));
    const pwrSubLbl = !boardLive
      ? 'No power input telemetry'
      : `Main/EB: ${pwrFb.ebAvail ? 'Available' : 'Not Available'} · Generator: ${pwrFb.genAvail ? 'Available' : 'Not Available'} · Input Monitor Only`;

    const lightTileCls = !boardLive ? '' : (lights.on ? 'is-warn' : '');
    const lightStateLbl = !boardLive ? 'Offline' : `${lights.on ? 'ON' : 'OFF'} (${lights.mode || 'AUTO'})`;
    const ethState = String(netInfo?.eth0 || s.net?.eth0 || '').toLowerCase();
    const ethIp = netInfo?.ip || s.net?.ip || '';
    const netLive = connected && (ethState === 'up' || !!ethIp);
    const netTileCls = !connected ? 'is-bad' : (netLive ? 'is-ok' : 'is-warn');
    const netStateLbl = !connected ? 'Disconnected' : (netLive ? 'Connected (Local Cable)' : 'Link Waiting');
    const netSubLbl = !connected ? 'Check Ethernet / USB cable' : 'MYIR offline board link active';

    const tolTemp = activeUnit() === 'F' ? 3.6 : 2.0;
    const tolClose = activeUnit() === 'F' ? 1.8 : 1.0;
    const tempDiff = (sensor.valid && dispTemp != null && dispTgt != null) ? (dispTemp - dispTgt) : null;
    const comfortTxt = tempDiff == null
      ? 'Sensor fault — check wiring'
      : (Math.abs(tempDiff) <= tolClose
          ? 'Comfort Zone (Near Goal)'
          : (tempDiff > 0 ? `Warm (+${Math.abs(tempDiff).toFixed(1)}${uLabel()} above goal)` : `Cool (-${Math.abs(tempDiff).toFixed(1)}${uLabel()} below goal)`));

    const hasCritAlarm = alarms.some((a) => a.level === 'CRITICAL');
    const hasWarnAlarm = alarms.length > 0 && !hasCritAlarm;
    const sensorProblem = !sensor.valid || (sensor.age_s != null && sensor.age_s > 60);
    let healthKind = 'ok';
    let healthHeadline = 'ALL SYSTEMS NORMAL · COMFORT ZONE';
    let healthDetail = 'Temperature, fans, power supply, and alarms are all normal.';
    if (!connected) {
      healthKind = 'off';
      healthHeadline = 'CONTROLLER LINK DISCONNECTED';
      healthDetail = 'Cannot reach the MYIR board right now. Automatic board safety controls keep running independently.';
    } else if (s.estop?.tripped) {
      healthKind = 'crit';
      healthHeadline = 'EMERGENCY STOP ACTIVE — OUTPUTS FORCED SAFE';
      healthDetail = 'Hardware E-Stop circuit (estop_ok) is open. Heater, feeders, pad, fogger, rooftop cooling, and lights are held OFF.';
    } else if (hasCritAlarm) {
      healthKind = 'crit';
      healthHeadline = `URGENT ATTENTION NEEDED (${alarms.length} ALARM${alarms.length > 1 ? 'S' : ''})`;
      healthDetail = alarms.map((a) => a.text || a.id).slice(0, 2).join(' · ') || 'Critical shed condition active — open Alarm Management.';
    } else if (hasWarnAlarm || sensorProblem) {
      healthKind = 'warn';
      healthHeadline = sensorProblem ? 'CHECK SHED SENSOR READING' : `WARNING ACTIVE (${alarms.length})`;
      healthDetail = alarms.length
        ? (alarms.map((a) => a.text || a.id).slice(0, 2).join(' · '))
        : 'Temperature/humidity sensor reading is missing or stale (>60s).';
    } else if (tempDiff != null && tempDiff > tolTemp) {
      healthKind = 'warm';
      healthHeadline = `WARM SHED — COOLING RUNNING (${fansOn} OF ${fansInst} FANS ON)`;
      healthDetail = `House is ${fmtTemp(sensor.temp)} (goal ${fmtTemp(effTargetC ?? s.target_c)}), so cooling fans are running automatically. No active alarms or faults.`;
    } else if (tempDiff != null && tempDiff < -tolTemp) {
      healthKind = 'warm';
      healthHeadline = `COOL SHED — ${heater.on ? 'HEATING ACTIVE' : 'LOW TEMPERATURE'}`;
      healthDetail = `House is ${fmtTemp(sensor.temp)} (below ${fmtTemp(effTargetC ?? s.target_c)} goal). No active hardware alarms.`;
    } else {
      healthKind = 'ok';
      healthHeadline = `SHED HEALTHY · COMFORT ZONE (${fansOn} / ${fansInst} FANS)`;
      healthDetail = `Temperature (${sensor.temp != null ? fmtTemp(sensor.temp) : '—'}) is near target with 0 active alarms.`;
    }

    const activeAlarmsNote = alarms.length
      ? alarms.map((a) => `<div class="interlock-row"><span class="${a.level === 'CRITICAL' ? 'bad' : 'warn'}">${esc(a.level || 'ALARM')}</span><span>${esc(a.text || a.id)}</span></div>`).join('')
      : '<div class="mut">No active problems. Warning icon pulses automatically if any alarm triggers.</div>';

    const heaterRuleLabel = !boardLive
      ? '<span class="mut">Offline</span>'
      : (heaterFault
          ? '<span class="bad">HEATER HARDWARE FAULT (Alarm Active)</span>'
          : (!cfg?.heater_enable
              ? '<span class="mut">Not Used (Turned Off in Settings)</span>'
              : (pad.on
                  ? '<span class="info">Safe Hold — Water Cooling Pad Running</span>'
                  : (fansOn > heaterMaxFans
                      ? `<span class="info">Safe Hold — Cooling Fans Active (${fansOn} &gt; limit ${heaterMaxFans})</span>`
                      : '<span class="ok">Ready for Heating</span>'))));

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">${esc(prof.farm_name)} — ${esc(prof.house_name)}${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip info">Mode: ${esc(s.phase || 'NORMAL')}</span>
            <span class="chip">Cooling Level: Step ${esc(s.stage ?? 0)} ${aboutBtn('status.cooling_stage', 'Cooling Level Step', 'Step 0..16')}</span>
            <span class="chip">Birds: ${esc(prof.bird_count)}</span>
            <span class="chip">Flock Age: ${esc(ageD)}</span>
            <span class="chip ${scStatCls}">Farm Plan: ${esc(sc?.status === 'RUNNING' ? `Running · ${scDayTxt}` : scDayTxt)}${scRem != null ? ` · Next ${esc(fmtDur(scRem))}` : ''}</span>
            ${scOvr}
          </div>
        </div>
        <div class="row" style="margin-top:0">
          <button type="button" id="goScheduleBtn">Farm Schedule (45d)</button>
          <button type="button" id="goFansBtn">Manage 16 Fans</button>
          <button type="button" class="pri" id="goSettingsBtn">More Settings</button>
        </div>
      </div>

      <section class="health-summary is-${healthKind}" aria-label="Farm Health Summary">
        <div class="hs-top">
          <div class="hs-left">
            ${healthSummarySvg(healthKind)}
            <div>
              <div class="hs-title">${esc(healthHeadline)} ${simTag()} ${aboutBtn('status.sim', 'Simulation & Health Summary', 'Live status')}</div>
              <div class="hs-sub">${esc(healthDetail)}</div>
            </div>
          </div>
          <div class="hs-right">
            <span class="badge ${alarms.length ? 'bad' : 'ok'}">${alarms.length ? `${alarms.length} ACTIVE ALARM${alarms.length > 1 ? 'S' : ''}` : 'ALARMS: NONE ACTIVE'}</span>
            <div class="mut" style="margin-top:4px">${isSim() ? 'Simulated Data · No real hardware moved' : 'Live Controller Data'}</div>
          </div>
        </div>
        <div class="hs-pillars">
          <div class="hs-pill"><small>House Temperature</small><b class="${tempDiff != null && Math.abs(tempDiff) > tolTemp ? 'warn' : 'ok'}">${sensor.valid && sensor.temp != null ? esc(fmtTemp(sensor.temp)) : 'FAULT'} (Goal ${s.target_c != null ? esc(fmtTemp(effTargetC ?? s.target_c)) : '—'})</b></div>
          <div class="hs-pill"><small>Airflow &amp; Fans</small><b class="${fansOn > 0 ? 'ok' : ''}">${fansOn} of ${fansInst} Fans Running</b></div>
          <div class="hs-pill"><small>Electricity Supply</small><b class="${pwrFault ? 'bad' : (pwrIsGen ? 'ok' : 'info')}">${esc(pwrStateLbl)}</b></div>
          <div class="hs-pill"><small>Alarms &amp; Safety</small><b class="${alarms.length ? 'bad' : 'ok'}">${alarms.length ? `${alarms.length} Active` : 'All Clear (0 Alarms)'}</b></div>
        </div>
      </section>

      <div class="grid">
        <div class="card">
          <div class="card-hdr"><h3>House Temperature${simTag()}</h3><div style="display:flex;align-items:center;gap:6px">${aboutBtn('s.target_c', 'House Temperature Goal', uLabel())}<span class="badge ${sensor.selected_fault ? 'warn' : (sensor.valid ? 'ok' : 'bad')}">${!sensor.valid ? 'FALLBACK' : (sensor.selected_fault ? 'PARTIAL FAULT' : 'SENSOR OK')}</span></div></div>
          ${arcGaugeSvg(dispTemp, minDisp, maxDisp, uLabel(), dispTgt, 'var(--heat)', 'Temperature')}
          <div class="mut" style="text-align:center">Goal: <b>${s.target_c != null ? esc(fmtTemp(s.target_c)) : '—'}</b>${rhShifted ? ` → Eff: <b>${esc(fmtTemp(effTargetC))}</b>` : ''} · ${esc(comfortTxt)}</div>
          ${(() => {
            const sIds = ['sensor1', 'sensor2', 'sensor3', 'sensor4'];
            const lblFor = (id) => {
              const i = sIds.indexOf(id);
              const liveS = (sensor.sensors || []).find((z) => z && z.id === id);
              return (i >= 0 && prof.sensor_labels[i]) ? prof.sensor_labels[i] : (liveS?.name || id);
            };
            const instIds = (Array.isArray(sensor.installed_sensors) && sensor.installed_sensors.length)
              ? sensor.installed_sensors
              : (sensor.sensors || []).filter((z) => z && z.installed !== false).map((z) => z.id);
            const incIds = Array.isArray(sensor.included_sensors)
              ? sensor.included_sensors
              : (sensor.sensors || []).filter((z) => z && z.installed !== false && (z.included_in_calc || z.include_in_avg)).map((z) => z.id);
            return `<div class="mut" style="text-align:center;font-size:11.5px;margin-top:4px">Installed: <b>${instIds.length ? esc(instIds.map(lblFor).join(', ')) : 'None'}</b> · In Avg: <b>${incIds.length ? esc(incIds.map(lblFor).join(', ')) : 'None'}</b></div>`;
          })()}
        </div>

        <div class="card">
          <div class="card-hdr"><h3>Air Humidity${simTag()}</h3><div style="display:flex;align-items:center;gap:6px">${aboutBtn('s.rh_high_pct', 'Air Humidity Limit', '%RH')}<span class="badge ${sensor.age_s == null || sensor.age_s > 60 ? 'bad' : (sensor.age_s <= 30 ? 'ok' : 'warn')}">${sensor.age_s == null ? 'NO DATA' : (sensor.age_s > 60 ? `STALE ${esc(sensor.age_s)}s` : `FRESH · ${esc(sensor.age_s)}s`)}</span></div></div>
          ${arcGaugeSvg(sensor.rh, 0, 100, '%', null, 'var(--ac)', 'Humidity')}
          <div class="mut" style="text-align:center">Safe Temp Range: ${cfg ? `${esc(fmtTemp(cfg.safe_min_c))} to ${esc(fmtTemp(cfg.safe_max_c))}` : '—'}</div>
        </div>

        <div class="card">
          <div class="card-hdr"><h3>Shed Alarms${simTag()}</h3><span class="badge ${alarms.length ? 'bad' : 'ok'}">${alarms.length ? `${alarms.length} ACTIVE` : 'ALL CLEAR'}</span></div>
          <div style="display:flex;align-items:center;gap:10px;margin:4px 0 8px">
            ${alarmPulseSvg(alarms, boardLive, 'sm')}
            <div>
              <div class="big ${alarms.length ? 'bad' : 'ok'}" style="margin:0">${alarms.length ? `${alarms.length} Active` : '0 Alarms'}</div>
              <div class="mut">Buzzer: ${s.buzzer?.on ? 'ON' : 'Off'}${s.buzzer?.muted ? ' (Muted)' : ''} · Siren Relay: ${s.alarm_relay ? 'ON' : 'Off'}</div>
            </div>
          </div>
          ${activeAlarmsNote}
        </div>

        <div class="card">
          <div class="card-hdr"><h3>Controller Link${simTag()}</h3><span class="badge ${netLive ? 'ok' : 'warn'}">${connected ? 'CONNECTED' : 'OFFLINE'}</span></div>
          <div style="display:flex;align-items:center;gap:12px;margin:4px 0 8px">
            ${networkStatusSvg(connected, netInfo, s, ADAPTER.caps.isCloud, ADAPTER.isDemo())}
            <div>
              <div class="big ${netLive ? 'ok' : 'warn'}" style="margin:0;font-size:18px">${esc(netStateLbl)}</div>
              <div class="mut">${esc(netSubLbl)}</div>
            </div>
          </div>
          <div class="interlock-row"><span>Controller Clock</span><span class="mono ${s.clock?.synced ? 'ok' : 'warn'}">${s.clock?.synced ? 'Synced' : 'Local Time'}</span></div>
          <div class="interlock-row"><span>Control Mode</span><span class="mono">${manualCount ? `${manualCount} Manual` : 'Full Auto'}</span></div>
        </div>
      </div>

      <div class="ov-equipment-strip" aria-label="2D Farm Equipment Status Overview">
        <div class="ov-eq-tile ${boardLive && fansOn > 0 ? 'is-ok' : ''}">
          ${fanSvg({ id: 0, installed: fansInst > 0, commanded: boardLive && fansOn > 0 }, fans.some((f) => isFanFault(f)), 'lg')}
          <div class="ov-eq-meta">
            <div class="ov-eq-title">Ventilation Fans ${aboutBtn('s.fan_mode', 'Ventilation Fans', 'Fans')}</div>
            <div class="ov-eq-state">${fansOn} of ${fansInst} ON</div>
            <div class="ov-eq-sub">Temp fans: ${tempFansOn} · Timer fans: ${cycFansOn}</div>
          </div>
        </div>
        <div class="ov-eq-tile ${padTileCls}">
          ${coolPadSvg(pad.on, padBlocked, boardLive)}
          <div class="ov-eq-meta">
            <div class="ov-eq-title">Cooling Pad (Water Wall) ${aboutBtn('s.pad_enable', 'Cooling Pad System', 'ON / OFF')}</div>
            <div class="ov-eq-state">${esc(padStateLbl)}</div>
            <div class="ov-eq-sub">${esc(padSubLbl)}</div>
          </div>
        </div>
        <div class="ov-eq-tile ${boardLive && s.fogger?.on ? 'is-cool' : ''}">
          ${foggerSvg(s.fogger?.on, !!(cfg?.fogger_rh_block_enable && sensor.rh != null && sensor.rh >= cfg.fogger_rh_block_pct), boardLive)}
          <div class="ov-eq-meta">
            <div class="ov-eq-title">Fogger System ${aboutBtn('s.fogger_enable', 'Independent Fogger', 'AUTO / MANUAL')}</div>
            <div class="ov-eq-state">${s.fogger?.on ? 'ON (Misting)' : (s.fogger?.mode === 'MANUAL' ? 'OFF (Manual)' : (cfg?.fogger_enable ? 'Standby' : 'Disabled'))}</div>
            <div class="ov-eq-sub">Mode: ${esc(s.fogger?.mode || 'AUTO')} · ${esc(s.fogger?.reason || 'independent')}</div>
          </div>
        </div>
        <div class="ov-eq-tile ${boardLive && s.rooftop_cooling?.on ? 'is-cool' : ''}">
          ${rooftopCoolSvg(s.rooftop_cooling?.on, boardLive)}
          <div class="ov-eq-meta">
            <div class="ov-eq-title">Rooftop Cooling ${aboutBtn('s.rooftop_enable', 'Independent Rooftop Cooling', 'AUTO / MANUAL')}</div>
            <div class="ov-eq-state">${s.rooftop_cooling?.on ? 'ON (Cooling Roof)' : (s.rooftop_cooling?.mode === 'MANUAL' ? 'OFF (Manual)' : (cfg?.rooftop_enable ? 'Standby' : 'Disabled'))}</div>
            <div class="ov-eq-sub">Mode: ${esc(s.rooftop_cooling?.mode || 'AUTO')} · ${esc(s.rooftop_cooling?.reason || 'independent')}</div>
          </div>
        </div>
        <div class="ov-eq-tile ${heaterTileCls}">
          ${heaterSvg(heater.on, cfg?.heater_enable, heaterFault, boardLive)}
          <div class="ov-eq-meta">
            <div class="ov-eq-title">Shed Heater ${aboutBtn('s.heater_enable', 'Shed Heater System', 'ON / OFF')}</div>
            <div class="ov-eq-state">${esc(heaterStateLbl)}</div>
            <div class="ov-eq-sub">${esc(heaterSubLbl)}</div>
          </div>
        </div>
        <div class="ov-eq-tile pwr-wide ${pwrTileCls}">
          ${powerFlowSvg(power, boardLive)}
          <div class="ov-eq-meta">
            <div class="ov-eq-title">Power Supply Detection (EB Mains &amp; Generator) ${aboutBtn('status.power', 'Power Supply Detection', 'Input Monitor')}</div>
            <div class="ov-eq-state">${esc(pwrStateLbl)}</div>
            <div class="ov-eq-sub">${esc(pwrSubLbl)}</div>
            <div class="pwr-chips">
              <span class="chip ${pwrFb.ebAvail ? 'ok' : 'bad'}">Main/EB: ${pwrFb.ebAvail ? 'Available' : 'Not Available'}</span>
              <span class="chip ${pwrFb.genAvail ? 'ok' : ''}">Generator: ${pwrFb.genAvail ? 'Available' : 'Not Available'}</span>
            </div>
          </div>
        </div>
        <div class="ov-eq-tile ${lightTileCls}">
          ${lightBulbSvg(lights, boardLive)}
          <div class="ov-eq-meta">
            <div class="ov-eq-title">Shed Lights ${aboutBtn('s.lights', 'Shed Lighting', 'ON / OFF')}</div>
            <div class="ov-eq-state">${esc(lightStateLbl)}</div>
            <div class="ov-eq-sub">${lights.on ? 'Lights turned ON' : 'Lights turned OFF'}</div>
          </div>
        </div>
      </div>

      <div class="card" style="margin-top:10px">
        <div class="card-hdr">
          <h3>16-Fan SCADA Matrix${simTag()}</h3>
          <span class="mut">Spinning = Running · Still = Stopped · Red = Problem (tap any fan)</span>
        </div>
        <div class="scada-fan-matrix">${fanMatrix}</div>
      </div>

      <div class="grid-2" style="margin-top:10px">
        <div class="card">
          <div class="card-hdr">
            <h3>Cooling &amp; Heating Protection Rules${simTag()}</h3>
            <div style="display:flex;align-items:center;gap:6px">${aboutBtn('status.heater_hold', 'Heater & Cooling Protection Rules', 'Safety Rule')}<span class="badge info">AUTO SAFE</span></div>
          </div>
          <div class="interlock-row"><span>Enough fans running for Cooling Pad?</span><span class="${fansOn >= padMinFans ? 'ok' : 'warn'}">${fansOn >= padMinFans ? `Yes (${fansOn} on, need ${padMinFans})` : `Waiting (${fansOn} of ${padMinFans})`}</span></div>
          <div class="interlock-row"><span>Water tank &amp; high-humidity check</span><span class="${sumpLow || padRhBlocked ? 'bad' : 'ok'}">${sumpLow ? 'Low Water Tank' : (padRhBlocked ? 'Blocked (Air Too Humid)' : 'OK — Safe')}</span></div>
          <div class="interlock-row"><span>Heater protection status</span>${heaterRuleLabel}</div>
          <div class="mut" style="margin-top:6px">Protective interlocks (such as holding Heater off when &gt;${heaterMaxFans} cooling fan(s) run) are normal safety rules — not alarms.</div>
          ${(padMasks.length || heaterMasks.length) ? `<div class="kpi-chips">${maskSummary}</div>` : ''}
        </div>

        <div class="card">
          <div class="card-hdr">
            <h3>Shed Lighting &amp; Manual Feeders (${installedFeeders.length}/6 Installed)${simTag()}</h3>
            <div style="display:flex;align-items:center;gap:6px">${aboutBtn('p.feeders', 'Lighting & Feeders', 'Manual / Auto')}<span class="badge ${lights.on ? 'warn' : ''}">${lights.on ? 'LIGHT ON' : 'LIGHT OFF'}</span></div>
          </div>
          <div class="interlock-row"><span>Lighting Status</span><span class="mono">${esc(lights.mode || 'AUTO')} · ${lights.on ? 'ON' : 'OFF'}</span></div>
          <div class="mut" style="margin:4px 0 6px">${esc(activeLightWindowSummary(cfg, ageVal))}</div>
          <div class="row" style="margin-top:4px; margin-bottom:10px">
            <select id="lightSel" ${disabled}>
              <option value="AUTO" ${lightSelVal === 'AUTO' ? 'selected' : ''}>AUTO</option>
              <option value="ON" ${lightSelVal === 'ON' ? 'selected' : ''}>ON (Manual)</option>
              <option value="OFF" ${lightSelVal === 'OFF' ? 'selected' : ''}>OFF (Manual)</option>
            </select>
            <button id="lightBtn" type="button" class="pri" ${disabled}>Set Light</button>
          </div>
          <div class="interlock-row"><span>Installed Manual Feeders</span><span class="mono">${feeders.enabled ? `${feedersInstOn} / ${installedFeeders.length} ON` : 'Disabled'}</span></div>
          <div class="kpi-chips">${feederChips || '<span class="mut">No installed feeders</span>'}</div>
          <div class="kpi-chips" style="margin-top:8px">${maskSummary}</div>
        </div>
      </div>

      ${(() => {
        const gpItems = Array.isArray(s.gp?.items) ? s.gp.items : [];
        const gpOnCnt = gpItems.filter((g) => g.on).length;
        return `
          <div class="card" style="margin-top:10px">
            <div class="card-hdr">
              <h3>General Purpose Outputs (GP OUT 1–5)${simTag()}</h3>
              <div style="display:flex;align-items:center;gap:6px"><span class="badge ${gpOnCnt ? 'sw-on' : 'sw-off'}">${s.gp?.enabled ? `${gpOnCnt} / 5 ON` : 'DISABLED'}</span><button type="button" data-jump-tab="gp">Manage GP Out</button></div>
            </div>
            <div class="kpi-chips">${gpItems.map((g) => `<span class="chip ${g.on ? 'ok' : ''}">${esc(g.name || g.id)}: ${g.on ? 'ON' : 'OFF'} (${esc(String(g.mode || 'off').toUpperCase())}${g.remaining_s ? ' ' + esc(fmtDur(g.remaining_s)) : ''})</span>`).join('') || '<span class="mut">No GP telemetry</span>'}</div>
          </div>
        `;
      })()}

      <div class="card" style="margin-top:10px">
        <div class="card-hdr"><h3>Temperature &amp; Humidity Trend (Local Offline)${simTag()}</h3><span class="mut">${trendPoints.length} / ${TREND_MAX} samples</span></div>
        ${renderTrendSvg()}
      </div>

      <details class="diag-drawer">
        <summary>
          <span>Technical Diagnostics (Secondary Info · Board Network, Sensors, Power Feedback &amp; Daemon)</span>
          <span class="badge ${board.healthy !== false && s.healthy !== false ? 'ok' : 'bad'}">${board.healthy !== false && s.healthy !== false ? 'HEALTHY' : 'CHECK'}</span>
        </summary>
        ${sensorsList}
        <div class="interlock-row"><span>Sensor Age &amp; Validity</span><span class="mono ${sensor.age_s == null || sensor.age_s > 60 ? 'bad' : 'ok'}">${sensor.age_s == null ? 'UNAVAILABLE' : (sensor.age_s > 60 ? `STALE ${esc(sensor.age_s)}s` : `${esc(sensor.age_s)}s (FRESH)`)}</span></div>
        <div class="interlock-row"><span>Clock Sync</span><span class="mono ${s.clock?.synced ? 'ok' : 'warn'}">${s.clock?.synced ? `SYNCED (${esc(s.clock.source || 'system')})` : 'NOT SYNCED'}${s.ts_ist ? ` · ${esc(s.ts_ist)}` : ''}</span></div>
        <div class="interlock-row"><span>Board Ethernet</span><span class="mono ${netInfo?.eth0 === 'up' && netInfo?.ip ? 'ok' : 'warn'}">eth0 ${esc((netInfo?.eth0 || s.net?.eth0 || 'unavailable').toUpperCase())} · ${esc(netInfo?.ip || s.net?.ip || 'NO IP')}${netInfo?.gw ? ` (gw ${esc(netInfo.gw)})` : ''}</span></div>
        <div class="interlock-row"><span>Local Tunnel &amp; Command Source</span><span class="mono">${esc(netInfo?.usb_tunnel || ADAPTER.getUiCopy().defaultTunnel)} · ${esc(s.cmd_source || 'auto')}</span></div>
        <div class="interlock-row"><span>Power / AMF Contactors</span><span class="mono">${power.enabled ? `${esc(power.source || '—')} · ${esc(power.state || '—')} (eb_closed=${!!power.eb_closed}, gen_closed=${!!power.gen_closed}, fault=${esc(power.fault || 'none')})` : 'Disabled in sim map (EB default)'}</span></div>
        <div class="interlock-row"><span>Board / Daemon</span><span class="mono">${esc(board.daemon || 'poultryd')} · up ${fmtDur(s.uptime_s)} · lag ${esc(s.loop_lag_ms ?? 0)} ms · ${board.free_mem_kb != null ? `${esc(board.free_mem_kb)} kB` : '—'}</span></div>
      </details>
    `;
  }

  function renderFans() {
    const fans = state.fans || [];
    const prof = savedProfile || defaultProfile();
    const cfg = savedSettings;
    const disabled = !connected || busy || !ADAPTER.canControl() ? 'disabled' : '';
    const adminDisabled = !connected || busy || !ADAPTER.canAdmin() ? 'disabled' : '';
    const manualFans = fans.filter((f) => f.installed && f.mode !== 'AUTO');
    const faultCount = fans.filter((f) => isFanFault(f)).length;
    const disabledCount = fans.filter((f) => !f.installed).length;
    const updTxt = lastPollOkMs ? new Date(lastPollOkMs).toLocaleTimeString() : '—';

    const matchesFilter = (f, idx) => {
      const grp = cfg?.fans?.[idx]?.group ?? 0;
      if (fanGroupFilter !== 'all' && String(grp) !== fanGroupFilter) return false;
      if (fanFilter === 'installed') return f.installed;
      if (fanFilter === 'on') return f.installed && f.commanded;
      if (fanFilter === 'off') return f.installed && !f.commanded;
      if (fanFilter === 'fault') return isFanFault(f);
      if (fanFilter === 'disabled') return !f.installed;
      if (fanFilter === 'TEMP') return f.installed && f.role === 'TEMP';
      if (fanFilter === 'CYCLE') return f.installed && f.role === 'CYCLE';
      if (fanFilter === 'manual') return f.installed && f.mode !== 'AUTO';
      return true;
    };

    const filterBtns = [
      ['all', `All (${fans.length})`],
      ['on', `ON (${fans.filter((f) => f.installed && f.commanded).length})`],
      ['off', `OFF (${fans.filter((f) => f.installed && !f.commanded).length})`],
      ['fault', `FAULT (${faultCount})`],
      ['disabled', `DISABLED (${disabledCount})`],
      ['TEMP', 'TEMP'],
      ['CYCLE', 'CYCLE'],
      ['manual', `Manual (${manualFans.length})`]
    ].map(([id, lbl]) => `<button type="button" class="cat-pill ${fanFilter === id ? 'on' : ''}" data-fflt="${id}">${esc(lbl)}</button>`).join('');

    const cards = fans.map((f, idx) => {
      if (!matchesFilter(f, idx)) return '';
      const fault = isFanFault(f);
      const maskR = fanMaskReason(f);
      const suspect = isFanSuspect(f);
      const pend = pendingOps.has(`fan${f.id}`);
      const mismatch = f.installed && (!!f.desired !== !!f.commanded);
      const cls = [!f.installed ? 'off-ni' : (f.commanded ? 'on' : ''), fault ? 'fault' : '', pend ? 'sw-loading' : ''].filter(Boolean).join(' ');
      const customName = prof.fan_names[idx] || `Fan ${f.id}`;
      const fcfg = cfg?.fans?.[idx] || { installed: f.installed, role: f.role, group: 0, offset_c: 0 };
      const remSec = (f.manual_until && state.ts) ? Math.max(0, Number(f.manual_until) - Number(state.ts)) : null;
      const isQOpen = openQuickCfgFan === f.id;
      const stateBadgeCls = pend ? 'sw-loading' : (!f.installed ? 'sw-disabled' : (fault ? 'sw-fault' : (f.commanded ? 'sw-on' : 'sw-off')));
      const stateBadgeTxt = pend ? 'LOADING…' : (!f.installed ? 'DISABLED' : (fault ? 'FAULT' : (f.commanded ? 'ON (ROTATING)' : 'OFF')));

      return `
        <div class="card fan-card ${cls}" data-fan-card="${f.id}">
          <div class="fan-head">
            ${fanSvg(f, fault, false)}
            <div class="fan-head-meta">
              <h3>#${f.id} · ${esc(customName)}${simTag()}</h3>
              <div class="kpi-chips" style="margin-top:3px">
                <span class="chip ${stateBadgeCls}">${stateBadgeTxt}</span>
                <span class="chip">${esc(f.role)} · G${esc(fcfg.group ?? 0)}</span>
                ${suspect ? '<span class="chip sw-fault">FAULT (SUSPECT)</span>' : ''}
                ${maskR ? `<span class="chip warn">MASKED: ${esc(maskR)}</span>` : ''}
                ${mismatch ? '<span class="chip warn">REQ ≠ ACTUAL</span>' : ''}
              </div>
            </div>
          </div>

          <div class="mut">
            Actual: <b>${f.installed ? (f.commanded ? 'ON' : 'OFF') : 'DISABLED'}</b> · Requested: <b>${f.desired ? 'ON' : 'OFF'}</b> · Mode: <code>${esc(f.mode)}</code>
          </div>
          <div class="mut">
            Fault: <b>${fault ? (suspect ? 'Fan Fail Suspect' : esc(maskR || 'FAULT')) : 'None'}</b> · Runtime: <b>${remSec != null && f.mode !== 'AUTO' ? `Hold ${fmtDur(remSec)}` : (f.runtime_s != null ? fmtDur(f.runtime_s) : 'UNAVAILABLE (no daemon counter)')}</b>
          </div>
          <div class="mut">
            Updated: <b>${esc(updTxt)}</b>${f.next_change_s != null ? ` · Next cycle: ${esc(f.next_change_s)}s` : ''}${fcfg.offset_c ? ` · Offset: ${esc(dToDisp(fcfg.offset_c))} ${uLabel()}` : ''}
          </div>

          <div class="row">
            ${f.installed ? `
              <button type="button" class="${f.mode === 'AUTO' ? 'act' : ''}" data-fan="${f.id}" data-val="AUTO" ${disabled}>AUTO</button>
              <button type="button" class="${f.mode === 'MANUAL_ON' ? 'okb' : 'pri'}" data-fan="${f.id}" data-val="MANUAL_ON" ${disabled}>ON</button>
              <button type="button" class="${f.mode === 'MANUAL_OFF' ? 'dng' : ''}" data-fan="${f.id}" data-val="MANUAL_OFF" ${disabled}>OFF</button>
            ` : '<span class="badge sw-disabled">DISABLED (N/I)</span>'}
            <button type="button" data-qcfg-toggle="${f.id}">${isQOpen ? 'Close Config' : 'Configure'}</button>
          </div>

          ${isQOpen ? `
            <div class="fan-qcfg">
              <div style="font-size:12px;font-weight:700;margin-bottom:6px">Quick Configure (Fan #${f.id})</div>
              ${dirty ? `<div class="mut">You have unsaved edits in the Settings tab. <button type="button" data-open-fan-settings="${f.id}">Open Settings D</button></div>` : `
                <div class="form-grid" style="gap:6px">
                  <div class="fld"><label>Display Name</label><input type="text" id="qfName_${f.id}" maxlength="31" value="${esc(customName)}" ${ADAPTER.caps.supportsQuickFanNames ? '' : 'disabled'}>${ADAPTER.caps.supportsQuickFanNames ? '' : '<small>Fan labels stored on Local HMI only</small>'}</div>
                  <div class="fld"><label>Role</label>
                    <select id="qfRole_${f.id}" ${adminDisabled}>
                      <option value="TEMP" ${fcfg.role === 'TEMP' ? 'selected' : ''}>TEMP</option>
                      <option value="CYCLE" ${fcfg.role === 'CYCLE' ? 'selected' : ''}>CYCLE</option>
                    </select>
                  </div>
                  <div class="fld"><label>Group (0..4)</label><input type="number" id="qfGrp_${f.id}" min="0" max="4" step="1" value="${esc(fcfg.group ?? 0)}" ${adminDisabled}></div>
                  <div class="fld"><label>Offset (${uLabel()})</label><input type="number" id="qfOff_${f.id}" min="${dToDisp(-5)}" max="${dToDisp(5)}" step="0.1" value="${esc(dToDisp(fcfg.offset_c ?? 0))}" ${adminDisabled}></div>
                  <label class="chk"><input type="checkbox" id="qfInst_${f.id}" ${fcfg.installed ? 'checked' : ''} ${adminDisabled}><span>Installed (within fan_count=${esc(cfg?.fan_count ?? 16)})</span></label>
                </div>
                <div class="row">
                  <button type="button" class="pri" data-qcfg-save="${f.id}" ${adminDisabled}>Save Fan ${f.id}</button>
                  <button type="button" data-open-fan-settings="${f.id}">Full Settings D</button>
                </div>
              `}
            </div>
          ` : ''}
        </div>
      `;
    }).filter(Boolean).join('');

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">16-Fan SCADA Matrix &amp; Control${simTag()}</div>
          <div class="mut">Installed: <b>${fans.filter((f) => f.installed).length}/16</b> · Running: <b>${fans.filter((f) => f.installed && f.commanded).length}</b> · Faulted: <b>${faultCount}</b> · Manual overrides expire safely</div>
        </div>
        <div class="row" style="margin-top:0">
          <label class="mut">Manual duration:
            <select id="fanDur">
              <option value="900">15 min</option>
              <option value="3600">1 hour</option>
              <option value="14400" selected>4 hours (max)</option>
            </select>
          </label>
        </div>
      </div>

      <div class="card" style="margin-bottom:10px">
        <div class="row" style="margin-top:0">
          <button type="button" class="pri" id="allFansAutoBtn" ${disabled || manualFans.length === 0 ? 'disabled' : ''}>Return All Manual (${manualFans.length}) to AUTO</button>
          <select id="bulkGroupSel">
            <option value="0">Group 0</option>
            <option value="1">Group 1</option>
            <option value="2">Group 2</option>
            <option value="3">Group 3</option>
            <option value="4">Group 4</option>
          </select>
          <button type="button" data-grp-cmd="AUTO" ${disabled}>Group &rarr; AUTO</button>
          <button type="button" data-grp-cmd="MANUAL_ON" ${disabled}>Group &rarr; ON</button>
          <button type="button" data-grp-cmd="MANUAL_OFF" ${disabled}>Group &rarr; OFF</button>
        </div>

        <div class="filter-bar" style="margin-top:8px; margin-bottom:0">
          ${filterBtns}
          <select id="fanGrpFilterSel" style="width:auto;min-height:35px">
            <option value="all" ${fanGroupFilter === 'all' ? 'selected' : ''}>All Groups</option>
            <option value="0" ${fanGroupFilter === '0' ? 'selected' : ''}>Group 0</option>
            <option value="1" ${fanGroupFilter === '1' ? 'selected' : ''}>Group 1</option>
            <option value="2" ${fanGroupFilter === '2' ? 'selected' : ''}>Group 2</option>
            <option value="3" ${fanGroupFilter === '3' ? 'selected' : ''}>Group 3</option>
            <option value="4" ${fanGroupFilter === '4' ? 'selected' : ''}>Group 4</option>
          </select>
        </div>
      </div>

      <div class="fan-grid-4x4">${cards || '<div class="card"><div class="mut">No fans match the selected filter.</div></div>'}</div>
    `;
  }

  function renderFeeders() {
    const feeders = state.feeders || { enabled: false, items: [] };
    const prof = savedProfile || defaultProfile();
    const s = draftSettings;
    const p = draftProfile;
    const disabled = !connected || busy || !ADAPTER.canControl() ? 'disabled' : '';
    if (!feeders.enabled) {
      return `<div class="card"><h3>Feeding System (6)${simTag()}</h3><p class="badge sw-disabled">NOT AVAILABLE</p><p class="mut">Feeder channels are not enabled on this controller map.</p></div>`;
    }
    const itemsArr = feeders.items || [];
    const boardLive = !!connected && (!ADAPTER.caps.isCloud || ADAPTER.isDemo() || state?.board_online !== false);
    const enriched = itemsArr.map((f, idx) => {
      const meta = prof.feeders[idx] || { name: f.name || f.id, enabled: true, capacity_kg: 0, note: '' };
      const inst = f.installed !== false && meta.enabled !== false;
      return { ...f, idx, meta, installed: inst };
    });
    const mainItem = enriched[0];
    const lineItems = enriched.slice(1, 6);
    const installedLines = lineItems.filter((l) => l.installed);

    const renderOneFeederCard = (f, roleHint) => {
      if (!f || !f.installed) return '';
      const pend = pendingOps.has(f.id);
      const badgeCls = pend ? 'sw-loading' : (f.on ? 'sw-on' : 'sw-off');
      const badgeTxt = pend ? 'LOADING…' : (f.on ? 'ON (RUNNING)' : 'OFF (IDLE)');
      return `
        <div class="card ${pend ? 'sw-loading' : ''}" style="border-left:4px solid ${f.on ? 'var(--ok)' : 'var(--bd)'}">
          <div class="card-hdr">
            <h3>${esc(f.meta.name)}${simTag()}</h3>
            <span class="badge ${badgeCls}">${badgeTxt}</span>
          </div>
          <div class="big ${f.on ? 'ok' : ''}">${pend ? 'UPDATING…' : (f.on ? 'RUNNING' : 'STOPPED')}</div>
          <div class="mut" style="margin-top:4px">${esc(roleHint)} · ${f.meta.capacity_kg ? `Hopper: ${esc(f.meta.capacity_kg)} kg` : 'Hopper size not set'}</div>
          ${f.meta.note ? `<div class="mut">${esc(f.meta.note)}</div>` : ''}
          <div class="row">
            <button type="button" class="${f.on ? 'dng' : 'pri'}" data-feeder="${esc(f.id)}" data-name="${esc(f.meta.name)}" data-next="${f.on ? 'OFF' : 'ON'}" ${disabled}>
              ${pend ? 'Please Wait…' : `Turn ${f.on ? 'OFF' : 'ON'}`}
            </button>
          </div>
        </div>
      `;
    };

    const feederCfgHtml = (s && p) ? (() => {
      const catDiffs = computeCategoryDiffs();
      const sFeeders = normFeedersCfg(s, p);
      const fRows = (p.feeders || []).map((f, idx) => {
        const inst = sFeeders[idx]?.installed !== false;
        return `
          <div class="card">
            <div class="row" style="margin-top:0; justify-content:space-between">
              <b>${idx === 0 ? 'Main Feeder (Supply Auger)' : `Feeder Line ${idx}`}</b>
              <div style="display:flex;align-items:center;gap:6px">
                ${aboutBtn(`p.feeders.${idx}`, idx === 0 ? 'Main Feeder Settings' : `Feeder Line ${idx}`, 'Installed / Metadata')}
                <label class="chk" style="min-height:32px; padding:3px 8px">
                  <input type="checkbox" data-finst="${idx}" ${inst ? 'checked' : ''}>
                  <span>${inst ? 'Installed' : 'Not Installed'}</span>
                </label>
              </div>
            </div>
            <div class="form-grid" style="margin-top:8px">
              <div class="${fCls(`p.feeders.${idx}.name`)}" data-fpath="p.feeders.${idx}.name">
                <div class="fld-label-row"><label>Feeder Name</label></div>
                <input type="text" data-fprof="name" data-idx="${idx}" maxlength="31" value="${esc(f.name)}">
                ${fErrHtml(`p.feeders.${idx}.name`)}
              </div>
              <div class="fld">
                <div class="fld-label-row"><label>Hopper Capacity (kg)</label><span class="fld-cur">${esc(f.capacity_kg)} kg</span></div>
                <input type="number" data-fprof="capacity_kg" data-idx="${idx}" min="0" max="50000" step="1" value="${esc(f.capacity_kg)}">
              </div>
            </div>
          </div>
        `;
      }).join('');

      return `
        <section class="card sec-card" style="margin-top:10px">
          <div class="sec-head">
            <div style="display:flex;align-items:center;gap:8px"><h2>Feeder Line Installation &amp; Names</h2>${aboutBtn('p.feeders', 'Feeder Installation Rules', 'Installed / Not Installed')}</div>
            <span class="mut">Manual ON/OFF only (no timers)</span>
          </div>
          <div class="note-box" style="margin-top:0; margin-bottom:10px">
            <b>Manual Feeders Policy:</b> Only feeders marked <b>Installed</b> appear in dashboard controls above. Any line marked <b>Not Installed</b> stays hidden from normal controls and refuses <code>ON</code> commands. Feeder timers and schedules are disabled.
          </div>
          <div class="form-grid">${fRows}</div>
        </section>
        ${renderSaveBarHtml(s, p, catDiffs)}
      `;
    })() : '';

    const feederEvents = events.filter((ev) => {
      const txt = `${ev.kind || ''} ${ev.type || ''} ${ev.code || ''} ${ev.text || ''} ${ev.msg || ''}`.toUpperCase();
      return txt.includes('FEED') || txt.includes('MAIN_FEEDER') || txt.includes('FEED_LINE');
    }).slice(-15).reverse();
    const evRows = feederEvents.map((ev) => `
      <div class="interlock-row">
        <span><b>${esc(ev.code || ev.type || ev.kind || 'FEEDER')}</b> &middot; ${esc(ev.text || ev.msg || '')}</span>
        <span class="mut mono">${fmtTs(ev.ts || ev.utc)}</span>
      </div>
    `).join('') || '<div class="mut">No feeder events recorded yet.</div>';

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Manual Feeders — Main Feeder &amp; Lines 1–5${simTag()}</div>
          <div class="mut">Showing installed feeders only (${(mainItem?.installed ? 1 : 0) + installedLines.length} of 6 installed). Manual ON/OFF with confirmation; no automatic timers.</div>
        </div>
        <div class="row" style="margin-top:0">
          ${aboutBtn('p.feeders', 'Manual Feeders (Main + Lines 1–5)', 'Manual ON/OFF')}
          <button type="button" id="refreshEventsBtn" ${disabled}>Refresh Logs</button>
        </div>
      </div>

      <div class="feeder-arch-card">
        ${feederFlowSvg(mainItem, lineItems, boardLive)}
        <div style="flex:1;min-width:220px">
          <div style="font-size:15px;font-weight:800">Active Installed Feeders</div>
          <div class="mut" style="margin-top:4px">1. <b>Main Feeder:</b> ${!mainItem?.installed ? '<span class="mut">Not Installed</span>' : (mainItem.on ? '<b class="ok">ON (RUNNING)</b>' : 'OFF (Idle)')}.</div>
          <div class="mut" style="margin-top:2px">2. <b>Installed Feeder Lines:</b> ${installedLines.filter((x) => x.on).length} of ${installedLines.length} installed lines currently ON.</div>
        </div>
      </div>

      <div class="feeder-split">
        <div>${mainItem?.installed ? renderOneFeederCard(mainItem, 'Main Supply Auger') : '<div class="card"><div class="mut">Main Feeder is marked <b>Not Installed</b>. Enable it below or in Settings &rarr; Feeders.</div></div>'}</div>
        <div class="grid">${installedLines.map((l) => renderOneFeederCard(l, `Inside Shed Feeder Line ${l.idx}`)).join('') || '<div class="card"><div class="mut">No Feeder Lines (1–5) are marked Installed.</div></div>'}</div>
      </div>

      ${feederCfgHtml}

      <div class="card" style="margin-top:10px">
        <div class="card-hdr"><h3>Recent Feeder Activity</h3><span class="mut">${feederEvents.length} events</span></div>
        ${evRows}
      </div>
    `;
  }

  const ALARM_HELP = {
    sensor_lost: 'All selected temperature sensors lost/faulted — safe fallback ventilation active.',
    sensor_fault: 'One or more selected RS485 sensors failed — excluded without reusing stale data; valid selected sensors remain active.',
    main_eb_power_lost: 'MAIN_EB_POWER_DETECT input indicates utility Main/EB supply is Not Available.',
    both_power_lost: 'Both MAIN_EB_POWER_DETECT and GENERATOR_POWER_DETECT inputs are Not Available.',
    high_temp: 'House temperature exceeded target band; cooling staging active.',
    crit_temp: 'Critical high temperature limit exceeded — all installed fans forced ON.',
    low_temp: 'House temperature fell below safe minimum.',
    fan_fail_suspect: 'Airflow/tach feedback mismatch suspected while fan commanded ON.',
    pad_hw_fault: 'Cooling pad sump/water tank fault detected — pad locked OFF.',
    heater_hw_fault: 'Heater thermal/interlock fault detected — heater locked OFF.',
    estop_active: 'Hardware Emergency Stop circuit (estop_ok) is open — controlled outputs forced safe.',
    clock_unsynced: 'Board clock is running local/unsynced; verify RTC/NTP.',
    watchdog: 'Controller daemon watchdog supervision event.'
  };

  function renderAlarms() {
    const alarms = state.alarms || [];
    const disabled = !connected || busy || !ADAPTER.canControl() ? 'disabled' : '';
    const refDisabled = !connected || busy ? 'disabled' : '';
    const muteRem = (state.buzzer?.muted_until && state.ts) ? Math.max(0, Number(state.buzzer.muted_until) - Number(state.ts)) : null;
    const rows = alarms.map((a) => {
      const help = ALARM_HELP[a.id] || 'Active safety or process alarm — inspect hardware before clearing condition.';
      return `
        <div class="card alarm-item ${a.level === 'WARNING' ? 'warn-lvl' : ''}">
          <div class="card-hdr">
            <div><b>${esc(a.id)}</b> &middot; <span class="${a.level === 'CRITICAL' ? 'bad' : 'warn'}">${esc(a.level)}</span> &middot; ${esc(a.state)}</div>
            <span class="badge ${a.acked ? 'info' : 'sw-fault'}">${a.acked ? 'ACKED' : 'UNACKED'}</span>
          </div>
          <div class="mut">${esc(a.text || '')} &middot; Since: ${fmtTs(a.since)}</div>
          <div class="mut" style="margin-top:4px">${esc(help)}</div>
          <div class="row">
            <button type="button" data-ack="${esc(a.id)}" ${disabled}>Acknowledge</button>
          </div>
        </div>
      `;
    }).join('') || `<div class="card" style="margin-bottom:10px"><div class="ok"><b>No active alarms</b></div><div class="mut">Safety alarms remain active until physical conditions recover (acknowledgement silences alerts without bypassing interlocks).</div></div>`;

    const evMatches = (ev) => {
      const k = String(ev.kind || ev.type || ev.code || '').toUpperCase();
      if (alarmHistFilter === 'alarms') return k.includes('ALARM') || k.includes('MUTE') || k.includes('ACK') || k.includes('FAULT') || k.includes('MASK');
      if (alarmHistFilter === 'commands') return k.includes('CMD') || k.includes('MANUAL') || k.includes('FEED') || k.includes('LIGHT');
      if (alarmHistFilter === 'config') return k.includes('SETTINGS') || k.includes('BOOT') || k.includes('CLOCK') || k.includes('SHUTDOWN');
      return true;
    };
    const filteredEvents = events.filter(evMatches).slice(-40).reverse();
    const hist = filteredEvents.map((ev) => `
      <div class="interlock-row">
        <span><b>${esc(ev.code || ev.type || ev.kind || 'EVENT')}</b> &middot; ${esc(ev.text || ev.msg || '')}</span>
        <span class="mut mono">${fmtTs(ev.ts || ev.utc)}</span>
      </div>
    `).join('') || '<div class="mut">No matching alarm events loaded yet.</div>';

    const histPills = [
      ['all', `All (${events.length})`],
      ['alarms', 'Alarms & Safety'],
      ['commands', 'Commands & Manual'],
      ['config', 'Settings & System']
    ].map(([id, lbl]) => `<button type="button" class="cat-pill ${alarmHistFilter === id ? 'on' : ''}" data-ahflt="${id}">${esc(lbl)}</button>`).join('');

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Alarm Management &amp; Safety Supervision${simTag()}</div>
          <div class="mut">Buzzer: <b>${state.buzzer?.on ? 'ON' : 'off'}</b>${state.buzzer?.muted ? (muteRem != null ? ` (muted ${fmtDur(muteRem)})` : ' (muted)') : ''} &middot; Alarm Relay: <b>${state.alarm_relay ? 'ON' : 'off'}</b> &middot; Safety interlocks never auto-clear while fault persists</div>
        </div>
        <div class="row" style="margin-top:0">
          <button type="button" class="pri" id="ackAllBtn" ${disabled}>Acknowledge All</button>
          <select id="muteSel" ${disabled}>
            <option value="15">15 min</option>
            <option value="60">60 min</option>
            <option value="240">240 min</option>
          </select>
          <button type="button" id="muteBtn" ${disabled}>Mute Buzzer</button>
          <button type="button" id="refreshEventsBtn" ${refDisabled}>Refresh History</button>
        </div>
      </div>
      ${rows}
      <div class="card" style="margin-top:10px">
        <div class="card-hdr"><h3>Alarm &amp; Safety Event Log</h3><span class="mut">Showing ${filteredEvents.length} recent</span></div>
        <div class="filter-bar">${histPills}</div>
        ${hist}
      </div>
    `;
  }

  function renderMonitoring() {
    const s = state || {};
    const prof = savedProfile || defaultProfile();
    const sensor = s.sensor || {};
    const fans = s.fans || [];
    const pad = s.pad || {};
    const heater = s.heater || {};
    const lights = s.lights || {};
    const feeders = s.feeders || { enabled: false, items: [] };
    const power = s.power || { enabled: false };
    const masks = s.masks || [];

    const sensorZones = (sensor.sensors || []).map((z, idx) => {
      const lbl = (prof.sensor_labels && prof.sensor_labels[idx]) || z.name || `Sensor ${idx + 1}`;
      const busTag = idx === 3 ? 'I2C 0x44 · /dev/i2c-0' : `RS485 #${esc(z.slave_addr ?? idx + 1)}`;
      const tag = z.installed === false ? 'NOT INSTALLED' : (z.fault ? (z.comm_status || 'FAULT') : (z.included_in_calc ? 'INCLUDED' : 'EXCLUDED'));
      const cls = z.installed === false ? 'mut' : (z.fault ? 'bad' : (z.included_in_calc ? 'ok' : 'mut'));
      return `
        <div class="interlock-row">
          <span><b>${esc(lbl)}</b> <span class="mut">(${busTag} · ${esc(tag)})</span></span>
          <span class="mono ${cls}">${z.valid ? `${esc(fmtTemp(z.temp ?? z.temp_c))} · ${z.rh != null ? `${esc(z.rh)} %RH` : 'RH N/A'}` : esc(tag)}</span>
        </div>
      `;
    }).join('') || `
      <div class="interlock-row"><span><b>Aggregate House Sensor</b></span><span class="mono">${sensor.valid ? esc(fmtTemp(sensor.temp)) : '<span class="bad">FAULT</span>'} · ${sensor.rh != null ? `${esc(sensor.rh)} %RH` : 'UNAVAILABLE'}</span></div>
    `;

    const fanMatrix = fans.map((f, idx) => {
      const fault = isFanFault(f);
      const cls = !f.installed ? 'ni' : (fault ? 'fault' : (f.commanded ? 'on' : ''));
      const nm = prof.fan_names[idx] || `Fan ${f.id}`;
      return `
        <div class="scada-fan-tile ${cls}" data-jump-fan="${f.id}" title="Open Fan #${f.id} Control">
          ${fanSvg(f, fault, true)}
          <div class="scada-fan-tile-info">
            <b>#${f.id} ${esc(nm)}</b>
            <small>${!f.installed ? 'DISABLED' : (fault ? 'FAULT' : (f.commanded ? 'ON' : 'OFF'))} · ${esc(f.mode)}</small>
          </div>
        </div>
      `;
    }).join('');

    const feederOutputs = (feeders.items || []).map((f, idx) => {
      const meta = prof.feeders[idx] || { name: f.name || f.id };
      const inst = f.installed !== false && meta.enabled !== false;
      return `<div class="interlock-row"><span>${esc(meta.name)} (<code>${esc(f.id)}</code>)</span><span class="badge ${!inst ? 'sw-disabled' : (f.on ? 'sw-on' : 'sw-off')}">${!inst ? 'NOT INSTALLED' : (f.on ? 'ON' : 'OFF')}</span></div>`;
    }).join('') || '<div class="mut">Feeders unavailable in daemon map</div>';
    const pwrFbM = getPowerFeedback(power, true);

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Live Telemetry &amp; Digital Output Matrix${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip ${sensor.valid ? 'ok' : 'bad'}">Temp: ${sensor.valid ? esc(fmtTemp(sensor.temp)) : 'FAULT'}</span>
            <span class="chip">${sensor.rh != null ? `${esc(sensor.rh)} %RH` : 'RH: UNAVAILABLE'}</span>
            <span class="chip">Stage: ${esc(s.stage ?? 0)}</span>
            <span class="chip ${s.clock?.synced ? 'ok' : 'warn'}">Clock: ${s.clock?.synced ? 'SYNCED' : 'NOT SYNCED'}</span>
            <span class="chip">Masks: ${masks.length}</span>
          </div>
        </div>
      </div>

      <div class="grid-2" style="margin-bottom:10px">
        <div class="card">
          <div class="card-hdr"><h3>Multi-Sensor &amp; Freshness Diagnostics</h3><span class="badge ${sensor.age_s != null && sensor.age_s <= 60 ? 'ok' : 'bad'}">${sensor.age_s != null ? `${esc(sensor.age_s)}s` : 'UNKNOWN'}</span></div>
          ${sensorZones}
          <div class="interlock-row"><span>Sensor Age / Freshness</span><span class="mono">${sensor.age_s == null ? 'UNAVAILABLE' : (sensor.age_s > 60 ? `STALE (${esc(sensor.age_s)}s)` : `${esc(sensor.age_s)}s (FRESH)`)}</span></div>
          <div class="interlock-row"><span>Controller Phase / Mode</span><span class="mono">${esc(s.phase || 'NORMAL')} · ${esc(s.io_backend || 'unknown').toUpperCase()}</span></div>
        </div>

        <div class="card">
          <div class="card-hdr"><h3>HVAC, Lighting, Feeders &amp; Power Inputs</h3><span class="mut">Readback</span></div>
          <div class="interlock-row"><span>Cooling Pad Pump</span><span class="badge ${pad.on ? 'sw-on' : 'sw-off'}">${pad.on ? 'ON' : 'OFF'} (${esc(pad.reason || 'idle')})</span></div>
          <div class="interlock-row"><span>Heater Output (Bit 19)</span><span class="badge ${heater.on ? 'warn' : 'sw-off'}">${heater.on ? 'ON' : 'OFF'} (${esc(heater.mode || 'AUTO')} · ${esc(heater.reason || 'standby')})</span></div>
          <div class="interlock-row"><span>Emergency Stop (estop_ok)</span><span class="badge ${s.estop?.tripped ? 'bad' : (s.estop?.monitored ? 'ok' : 'mut')}">${s.estop?.tripped ? 'TRIPPED (OPEN)' : (s.estop?.monitored ? 'OK (CLOSED)' : 'NOT MONITORED')}</span></div>
          <div class="interlock-row"><span>House Lighting</span><span class="badge ${lights.on ? 'warn' : 'sw-off'}">${lights.on ? 'ON' : 'OFF'} (${esc(lights.mode || 'AUTO')})</span></div>
          <div class="interlock-row"><span>Alarm Relay / Buzzer</span><span class="mono">Relay ${s.alarm_relay ? 'ACTIVE' : 'CLEAR'} · Buzzer ${s.buzzer?.on ? 'ON' : 'off'}</span></div>
          <div class="interlock-row"><span>Main/EB &amp; Generator Inputs</span><span class="mono">${power.enabled ? `EB: ${pwrFbM.ebAvail ? 'Available' : 'Lost'} · Gen: ${pwrFbM.genAvail ? 'Available' : 'Off'}` : 'NOT IN MAP'}</span></div>
          ${feederOutputs}
          <div class="interlock-row"><span>Fogger System (Bit 27)</span><span class="badge ${s.fogger?.on ? 'info' : 'sw-off'}">${s.fogger?.on ? 'ON' : 'OFF'} (${esc(s.fogger?.mode || 'AUTO')} · ${esc(s.fogger?.reason || 'idle')})</span></div>
          <div class="interlock-row"><span>Rooftop Cooling (Bit 28)</span><span class="badge ${s.rooftop_cooling?.on ? 'info' : 'sw-off'}">${s.rooftop_cooling?.on ? 'ON' : 'OFF'} (${esc(s.rooftop_cooling?.mode || 'AUTO')} · ${esc(s.rooftop_cooling?.reason || 'idle')})</span></div>
          ${(s.gp?.items || []).map((g, gi) => `<div class="interlock-row"><span>${esc(g.name || g.id)} (GP ${gi + 1})</span><span class="badge ${g.on ? 'sw-on' : 'sw-off'}">${g.on ? 'ON' : 'OFF'} (${esc(String(g.mode || 'off').toUpperCase())}${g.remaining_s ? ' · ' + esc(fmtDur(g.remaining_s)) : ''})</span></div>`).join('')}
        </div>
      </div>

      <div class="card" style="margin-bottom:10px">
        <div class="card-hdr"><h3>Live Temperature &amp; Humidity Trend</h3><span class="mut">${trendPoints.length} samples</span></div>
        ${renderTrendSvg()}
      </div>

      <div class="card" style="margin-bottom:10px">
        <div class="card-hdr"><h3>16-Fan Live Output Matrix</h3><span class="mut">Tap any fan to inspect or override</span></div>
        <div class="scada-fan-matrix">${fanMatrix}</div>
      </div>

      <div class="card">
        <div class="card-hdr"><h3>Active Safety Output Masks (${masks.length})</h3></div>
        ${masks.length ? masks.map((m) => `<div class="interlock-row"><span class="mono">${esc(m.output)}</span><span class="warn">${esc(m.reason)}</span></div>`).join('') : '<div class="mut">No safety output masks active.</div>'}
      </div>
    `;
  }

  function uninitCloudNotice(title) {
    return `
      <div class="card sec-card">
        <h2>${esc(title)}</h2>
        <div class="note-box">
          <b>Cloud Settings Not Initialized:</b> The cloud backend has no synced settings document from the MYIR board yet. No default values were invented by the dashboard. Wait for board sync or configure via Local USB HMI first.
        </div>
      </div>
    `;
  }

  function renderVentilation() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading ventilation settings…</h3></div>';
    if (draftSettings.uninitialized) return uninitCloudNotice('Ventilation Control');
    const s = draftSettings;
    const p = draftProfile;
    const st = state || {};
    const disabled = !connected || busy || !ADAPTER.canControl() ? 'disabled' : '';
    const manualFans = (st.fans || []).filter((f) => f.installed && f.mode !== 'AUTO').length;
    const tempOn = (st.fans || []).filter((f) => f.installed && f.role === 'TEMP' && f.commanded).length;
    const cycOn = (st.fans || []).filter((f) => f.installed && f.role === 'CYCLE' && f.commanded).length;
    const catDiffs = computeCategoryDiffs();
    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Ventilation &amp; Fresh-Air Cycle Timing${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip info">Cooling Step: ${esc(st.stage ?? 0)}</span>
            <span class="chip ok">Temp Fans ON: ${tempOn}</span>
            <span class="chip info">Timer Fans ON: ${cycOn}</span>
            <span class="chip">Mode: ${esc((s.fan_mode || 'temp').toUpperCase())}</span>
          </div>
        </div>
        <div class="row" style="margin-top:0">
          <button type="button" class="pri" id="allFansAutoBtn" ${disabled || manualFans === 0 ? 'disabled' : ''}>Return Manual Fans (${manualFans}) to AUTO</button>
          <button type="button" id="goFansBtn">Open 16-Fan Control</button>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <section class="card sec-card">
        <div class="sec-head"><h2>Daily Fan Settings (Always Visible)</h2><span class="mut">Common fan controls</span></div>
        <div class="form-grid">
          <div class="${fCls('s.fan_mode')}" data-fpath="s.fan_mode">
            <div class="fld-label-row">
              <label>Main Fan Control Mode</label>
              <span class="fld-cur" data-cur="s.fan_mode">${esc((s.fan_mode || 'temp').toUpperCase())}</span>
              ${aboutBtn('s.fan_mode', 'Main Fan Control Mode', 'Mode')}
            </div>
            <select data-bind="s.fan_mode">
              <option value="temp" ${s.fan_mode === 'temp' ? 'selected' : ''}>Temperature Staging (Hot Cooling)</option>
              <option value="cycle" ${s.fan_mode === 'cycle' ? 'selected' : ''}>Minimum Fresh-Air Timer Cycle</option>
              <option value="hybrid" ${s.fan_mode === 'hybrid' ? 'selected' : ''}>Hybrid (Fresh-Air Cycle + Heat Cooling)</option>
            </select>
            ${fErrHtml('s.fan_mode')}
          </div>
          ${fieldDelta('s.temp_step_c', 'Temp Rise per Extra Fan Stage', s.temp_step_c, 0.1, 10, 'How much heat adds next fans')}
          ${fieldNum('s.cycle_on_s', 'Fresh-Air Timer ON (s)', s.cycle_on_s, 1, 604800, 1, 'How long cycle fans run', false, 's')}
          ${fieldNum('s.cycle_off_s', 'Fresh-Air Timer OFF (s)', s.cycle_off_s, 0, 604800, 1, 'Rest pause between runs', false, 's')}
        </div>

        <details class="more-settings">
          <summary>
            <span>More Settings — Advanced Fan Protection, Rotation &amp; Boost</span>
            <span class="badge">Hidden by Default</span>
          </summary>
          <div class="form-grid">
            ${fieldDelta('s.temp_hyst_c', 'Stage Stop Deadband', s.temp_hyst_c, 0, 10, 'Cooling drop before turning fans off')}
            ${fieldNum('s.temp_min_on_s', 'Min ON Time (s)', s.temp_min_on_s, 0, 3600, 1, 'Anti-short-cycle', false, 's')}
            ${fieldNum('s.temp_min_off_s', 'Min OFF Rest Time (s)', s.temp_min_off_s, 0, 3600, 1, 'Motor cool-down rest', false, 's')}
            ${fieldNum('s.temp_start_delay_s', 'Stage Start Delay (s)', s.temp_start_delay_s, 0, 600, 1, 'Wait between stages', false, 's')}
            ${fieldBool('s.temp_rotate', 'Rotate TEMP Fans Evenly', s.temp_rotate, 'Equalizes motor runtime')}
            ${fieldNum('s.temp_rotate_s', 'Rotation Interval (s)', s.temp_rotate_s, 0, 604800, 1, '0 = rotate on cycle', false, 's')}
            ${fieldNum('s.cycle_stagger_s', 'Cycle Fan Stagger Delay (s)', s.cycle_stagger_s, 0, 600, 1, 'Reduces startup power spike', false, 's')}
            ${fieldDelta('s.cycle_hot_above_c', 'Cycle Heat Boost Above Goal', s.cycle_hot_above_c, 0.1, 20, 'Extra airflow on heat')}
            ${fieldDelta('s.cycle_hot_hyst_c', 'Cycle Boost Deadband', s.cycle_hot_hyst_c, 0, 10, 'Release band')}
            ${fieldNum('s.cycle_hot_fans', 'Extra Cycle Hot Fans', s.cycle_hot_fans, 0, s.fan_count || 16, 1, '0..16', false, 'fans')}
          </div>
        </details>
      </section>

      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  function renderClimate() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading temperature &amp; humidity settings…</h3></div>';
    if (draftSettings.uninitialized) return uninitCloudNotice('Temperature & Humidity');
    const s = draftSettings;
    const p = draftProfile;
    const st = state || {};
    const sensor = st.sensor || {};
    const effC = st.eff_target_dC != null ? st.eff_target_dC / 10 : s.target_c;
    const catDiffs = computeCategoryDiffs();
    const curveRows = (s.curve || []).map((pt, idx) => `
      <div class="tbl-row">
        <div class="${fCls('s.curve')}" data-fpath="s.curve"><label>Bird Age (days)</label><input type="number" data-curve-day="${idx}" min="0" max="120" step="1" value="${esc(pt.age_days)}"></div>
        <div class="${fCls('s.curve')}" data-fpath="s.curve"><label>Goal Temp (${uLabel()})</label><input type="number" data-curve-temp="${idx}" min="${cToDisp(10)}" max="${cToDisp(45)}" step="0.1" value="${esc(cToDisp(pt.target_c))}"></div>
        <div><button type="button" class="dng" data-del-curve="${idx}">Remove</button></div>
      </div>
    `).join('');

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Temperature &amp; Humidity Settings${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip ${sensor.valid ? 'ok' : 'bad'}">Live Temp: ${sensor.valid ? esc(fmtTemp(sensor.temp)) : 'FAULT'}</span>
            <span class="chip">Active Goal: ${esc(fmtTemp(effC))}</span>
            <span class="chip">Live Humidity: ${sensor.rh != null ? `${esc(sensor.rh)} %RH` : 'UNAVAILABLE'}</span>
          </div>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <div class="grid-2" style="margin-bottom:10px">
        <div class="card">${arcGaugeSvg(cToDisp(sensor.temp), cToDisp(5), cToDisp(50), uLabel(), cToDisp(effC), 'var(--ok)', 'Average Temp')}</div>
        <div class="card">${arcGaugeSvg(sensor.rh, 0, 100, '%', s.rh_enable ? s.rh_high_pct : null, 'var(--info)', 'Average RH')}</div>
      </div>

      ${(() => {
        s.sensors = normSensorsCfg(s);
        const liveSensors = Array.isArray(sensor.sensors) ? sensor.sensors : [];
        const sTopNames = ['RS485 1', 'RS485 2', 'RS485 3', 'IIC1'];
        const sSubZones = ['Entrance', 'Middle', 'Rear', 'Middle SHT30'];
        const sLblById = (id, fb) => {
          const i = ['sensor1', 'sensor2', 'sensor3', 'sensor4'].indexOf(id);
          return i >= 0 ? sTopNames[i] : (fb || id);
        };
        const instList = s.sensors.filter((x) => x.installed).map((x) => sLblById(x.id, x.name));
        const incList = (Array.isArray(sensor.included_sensors) && sensor.included_sensors.length
          ? sensor.included_sensors
          : s.sensors.filter((x) => x.installed && x.include_in_avg).map((x) => x.id)
        ).map((id) => {
          const cfgMatch = s.sensors.find((x) => x.id === id);
          return sLblById(id, cfgMatch?.name);
        });
        const zCards = s.sensors.map((cfgS, idx) => {
          const live = liveSensors.find((x) => x && x.id === cfgS.id) || liveSensors[idx] || {};
          const topNm = sTopNames[idx] || cfgS.name;
          const subLbl = idx === 3 ? `${sSubZones[idx]} · I2C 0x44 (/dev/i2c-0)` : `${sSubZones[idx]} · Modbus Slave #${esc(cfgS.slave_addr)}`;
          const cSt = live.comm_status || (cfgS.installed ? (cfgS.include_in_avg ? 'OK' : 'EXCLUDED') : 'NOT_INSTALLED');
          const bCls = !cfgS.installed ? 'sw-disabled' : (live.fault ? 'sw-fault' : (live.included_in_calc ? 'sw-on' : 'sw-off'));
          return `
            <div class="card" style="border-left:4px solid ${!cfgS.installed ? 'var(--bd)' : (live.fault ? 'var(--bad)' : (cfgS.include_in_avg ? 'var(--ok)' : 'var(--bd-hi)'))}">
              <div class="card-hdr">
                <b>${esc(topNm)} (<code>${esc(cfgS.id)}</code>)</b>
                <span class="badge ${bCls}">${esc(cSt)}</span>
              </div>
              <div class="big ${live.valid ? 'ok' : (cfgS.installed && live.fault ? 'bad' : '')}" style="font-size:20px">
                ${live.valid ? `${esc(fmtTemp(live.temp))} · ${live.rh != null ? esc(live.rh) + '%RH' : '—'}` : esc(cSt)}
              </div>
              <div class="mut" style="font-size:11.5px;margin-top:4px">
                ${subLbl}${live.fault_reason ? ` · Fault: ${esc(live.fault_reason)}` : ''}
              </div>
              <div class="row" style="margin-top:8px">
                <label class="chk" style="min-height:32px;padding:4px 8px"><input type="checkbox" data-scfg-inst="${idx}" ${cfgS.installed ? 'checked' : ''}><span>Installed</span></label>
                <label class="chk" style="min-height:32px;padding:4px 8px"><input type="checkbox" data-scfg-inc="${idx}" ${cfgS.include_in_avg && cfgS.installed ? 'checked' : ''} ${!cfgS.installed ? 'disabled' : ''}><span>Include in Avg</span></label>
              </div>
            </div>
          `;
        }).join('');
        return `
          <section class="card sec-card" style="margin-bottom:10px">
            <div class="sec-head">
              <div style="display:flex;align-items:center;gap:8px"><h2>4 Shed Sensors (RS485 1, RS485 2, RS485 3 &amp; IIC1)</h2>${aboutBtn('s.sensors', '4 Climate Zone Sensors', 'RS485 1..3 + IIC1')}</div>
              <div class="row" style="margin-top:0">
                <button type="button" id="presetSensorsAllBtn">All Installed</button>
                <button type="button" id="presetSensorsBroodBtn">Brooding: Middle Only</button>
              </div>
            </div>
            ${sensor.selected_fault ? '<div class="err-box" style="margin-bottom:8px"><b>Selected Sensor Fault:</b> One or more included sensors faulted; faulted readings are excluded (never silently reused). Valid selected sensors stay active.</div>' : ''}
            ${!sensor.valid ? '<div class="err-box" style="margin-bottom:8px"><b>0 Selected Sensors Valid:</b> Controller is in Safe Fallback ventilation until at least one selected sensor recovers.</div>' : ''}
            <div class="kpi-chips" style="margin-bottom:10px">
              <span class="chip ${sensor.valid ? 'ok' : 'bad'}">Average Output: ${sensor.valid ? `${esc(fmtTemp(sensor.temp))} · ${sensor.rh != null ? esc(sensor.rh) + ' %RH' : '—'}` : 'FALLBACK (0 valid)'}</span>
              <span class="chip ok">Installed (${instList.length}): ${instList.length ? esc(instList.join(', ')) : 'None'}</span>
              <span class="chip info">Included in Avg (${incList.length}): ${incList.length ? esc(incList.join(', ')) : 'None'}</span>
            </div>
            <div class="grid">${zCards}</div>
          </section>
        `;
      })()}

      <section class="card sec-card">
        <div class="sec-head"><h2>Daily Temperature &amp; Humidity Settings (Always Visible)</h2><span class="mut">Adjust with slider or number</span></div>
        <div class="form-grid">
          ${fieldTemp('s.target_c', 'Target Shed Temperature', s.target_c, 10, 45, 'Comfort goal (10..45 °C)', true)}
          ${fieldBool('s.rh_enable', 'High-Humidity Extra Cooling', s.rh_enable, 'Lowers effective goal when humid')}
          ${fieldNum('s.rh_high_pct', 'High Humidity Limit (%RH)', s.rh_high_pct, 0, 100, 0.5, '0..100 %RH', true, '%RH')}
        </div>

        <details class="more-settings">
          <summary>
            <span>More Settings — Emergency Temp, Humidity Shift Amount &amp; Unit</span>
            <span class="badge">Hidden by Default</span>
          </summary>
          <div class="form-grid">
            ${fieldTemp('s.critical_c', 'Critical High Temperature (All Fans ON)', s.critical_c, 15, 60, 'Must exceed Target Temp', true)}
            ${fieldDelta('s.critical_hyst_c', 'Critical Alarm Deadband', s.critical_hyst_c, 0, 10, 'Release band')}
            ${fieldNum('s.rh_hyst_pct', 'Humidity Release Band (%RH)', s.rh_hyst_pct, 0, 30, 0.5, 'Deadband', false, '%RH')}
            ${fieldDelta('s.rh_target_shift_c', 'Humidity Target Drop', s.rh_target_shift_c, 0, 10, 'Cooling shift when humid')}
            <div class="fld">
              <div class="fld-label-row"><label>Display Unit</label><span class="fld-cur">${uLabel()}</span>${aboutBtn('p.temp_unit', 'Temperature Display Unit', '°C / °F')}</div>
              <select data-bind="p.temp_unit">
                <option value="C" ${p.temp_unit === 'C' ? 'selected' : ''}>°C (Celsius)</option>
                <option value="F" ${p.temp_unit === 'F' ? 'selected' : ''}>°F (Fahrenheit)</option>
              </select>
            </div>
          </div>
        </details>
      </section>

      <section class="card sec-card">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:8px"><h2>Temperature Age Curve (${(s.curve || []).length}/8)</h2>${aboutBtn('s.use_age_curve', 'Temperature Age Curve', 'Day + Temp')}</div>
          <button type="button" id="addCurveBtn" ${(s.curve || []).length >= 8 ? 'disabled' : ''}>+ Add Age Point</button>
        </div>
        <div class="form-grid" style="margin-bottom:8px">${fieldBool('s.use_age_curve', 'Auto-Follow Bird Age Temperature Curve', s.use_age_curve, 'Shifts goal temperature automatically by bird age')}</div>
        ${fErrHtml('s.curve')}
        ${curveRows || '<div class="mut">No age curve points configured.</div>'}
      </section>

      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  function renderCoolingHeating() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading cooling &amp; heating settings…</h3></div>';
    if (draftSettings.uninitialized) return uninitCloudNotice('Cooling & Heating');
    const s = draftSettings;
    const p = draftProfile;
    const st = state || {};
    const pad = st.pad || {};
    const heater = st.heater || {};
    const sensor = st.sensor || {};
    const fansOn = (st.fans || []).filter((f) => f.installed && f.commanded).length;
    const padRhBlocked = s.pad_rh_block_enable && sensor.rh != null && sensor.rh >= s.pad_rh_block_pct;
    const sumpLow = (st.alarms || []).some((a) => a.id === 'sump_low');
    const heaterFault = (st.alarms || []).some((a) => a.id === 'heater_hw_fault');
    const boardLive = !!connected && (!ADAPTER.caps.isCloud || ADAPTER.isDemo() || st.board_online !== false);
    const catDiffs = computeCategoryDiffs();

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Cooling System &amp; Heating Control${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip ${pad.on ? 'info' : ''}">Cooling Pad: ${pad.on ? 'ON (Water Flowing)' : 'OFF'}</span>
            <span class="chip ${heater.on ? 'warn' : ''}">Heater: ${heater.on ? 'ON (Heating)' : 'OFF'}</span>
            <span class="chip ${padRhBlocked ? 'warn' : 'ok'}">Humidity Safety: ${padRhBlocked ? 'Blocking Pad (Too Humid)' : 'OK'}</span>
            <span class="chip">Running Fans: ${fansOn}</span>
          </div>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <section class="card sec-card">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:10px">${coolPadSvg(pad.on, sumpLow || padRhBlocked, boardLive)}<div><h2>Cooling Pad System (Always Visible)</h2><span class="mut">Needs ${fansOn}/${s.pad_min_fans} fans &amp; water in sump</span></div></div>
          <span class="badge ${pad.on ? 'info' : ''}">${pad.on ? 'ON' : (s.pad_enable ? 'STANDBY' : 'DISABLED')}</span>
        </div>
        <div class="form-grid">
          ${fieldBool('s.pad_enable', 'Allow Cooling Pad Operation', s.pad_enable, 'Master cooling pad switch')}
          ${fieldBool('s.pad_hot_enable', 'Start Above Target Temp', s.pad_hot_enable, 'Recommended auto trigger')}
          ${fieldDelta('s.pad_hot_above_c', 'Cooling Pad ON Above Goal', s.pad_hot_above_c, 0, 20, 'Degrees above Target Temp')}
          ${fieldBool('s.pad_rh_block_enable', 'Stop Pad If Air Too Humid', s.pad_rh_block_enable, 'Protects shed from excess dampness')}
          ${fieldNum('s.pad_rh_block_pct', 'Humidity Stop Limit (%RH)', s.pad_rh_block_pct, 0, 100, 0.5, '0..100 %RH', true, '%RH')}
        </div>
        <details class="more-settings">
          <summary>
            <span>More Cooling Settings — Hysteresis, Absolute Cutoff &amp; Fan Delay</span>
            <span class="badge">Hidden by Default</span>
          </summary>
          <div class="form-grid">
            ${fieldDelta('s.pad_hot_hyst_c', 'Pad Stop Deadband', s.pad_hot_hyst_c, 0, 10, 'Degrees drop before stopping pump')}
            ${fieldBool('s.pad_abs_temp_enable', 'Fixed Max Temp Backup Trigger', s.pad_abs_temp_enable, 'Starts at fixed temperature')}
            ${fieldTemp('s.pad_temp_limit_c', 'Absolute Pad Temp Limit', s.pad_temp_limit_c, 0, 60, '0..60 °C')}
            ${fieldNum('s.pad_min_fans', 'Minimum Fans for Pad', s.pad_min_fans, 0, 16, 1, 'Airflow interlock', false, 'fans')}
            ${fieldNum('s.pad_airflow_delay_s', 'Airflow Wait Before Pump (s)', s.pad_airflow_delay_s, 0, 600, 1, 'Wait after fans start', false, 's')}
          </div>
        </details>
      </section>

      <section class="card sec-card">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:10px">${heaterSvg(heater.on, s.heater_enable, heaterFault, boardLive)}<div><h2>Heating &amp; Brooding Control (GPIO Bit 19 · Always Visible)</h2><span class="mut">Mode: <b>${esc(heater.mode || 'AUTO')}</b> · Status: ${esc(heater.reason || 'standby')} · Safety rule: held off if Cooling Pad ON or &gt; ${esc(s.heater_max_fans)} fan(s) running</span></div></div>
          <span class="badge ${heater.on ? 'warn' : ''}">${heater.on ? 'ON' : (heater.mode === 'MANUAL' ? 'MANUAL OFF' : (s.heater_enable ? 'STANDBY' : 'DISABLED'))}</span>
        </div>
        <div class="op-ctrl-row">
          <b>Heater Mode &amp; Manual Control:</b>
          <button type="button" class="${heater.mode !== 'MANUAL' ? 'act' : ''}" data-heater-cmd="AUTO" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>AUTO</button>
          <button type="button" class="${heater.mode === 'MANUAL' && heater.on ? 'okb' : ''}" data-heater-cmd="ON" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>MANUAL ON</button>
          <button type="button" class="${heater.mode === 'MANUAL' && !heater.on ? 'dng' : ''}" data-heater-cmd="OFF" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>MANUAL OFF</button>
          ${aboutBtn('s.heater_enable', 'Heater AUTO/MANUAL Control', 'AUTO / ON / OFF')}
        </div>
        <div class="form-grid">
          ${fieldBool('s.heater_enable', 'Allow Shed Heater Operation', s.heater_enable, 'Master brooder/heater switch')}
          ${fieldDelta('s.heater_on_below_c', 'Turn Heater ON Below Target', s.heater_on_below_c, 0.1, 20, 'How cold below target before heat starts')}
          ${fieldDelta('s.heater_off_below_c', 'Turn Heater OFF Below Target', s.heater_off_below_c, -5, 20, 'Must be smaller than ON offset')}
          ${fieldNum('s.heater_max_fans', 'Max Cooling Fans While Heating', s.heater_max_fans, 0, 16, 1, 'Safety rule to avoid heat loss', false, 'fans')}
        </div>
        <details class="more-settings">
          <summary>
            <span>More Heating Settings — Run &amp; Purge Protection Timers</span>
            <span class="badge">Hidden by Default</span>
          </summary>
          <div class="form-grid">
            ${fieldNum('s.heater_min_on_s', 'Min ON Time (s)', s.heater_min_on_s, 0, 3600, 1, 'Burner short-cycle protection', false, 's')}
            ${fieldNum('s.heater_min_off_s', 'Min OFF Purge Rest (s)', s.heater_min_off_s, 0, 3600, 1, 'Cool-down pause before restart', false, 's')}
            ${fieldNum('s.heater_max_on_s', 'Max Continuous Run (s)', s.heater_max_on_s, 0, 86400, 1, '0 = unlimited', false, 's')}
          </div>
        </details>
      </section>

      <section class="card sec-card">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:10px">${foggerSvg(st.fogger?.on, !!(s.fogger_rh_block_enable && sensor.rh != null && sensor.rh >= s.fogger_rh_block_pct), boardLive)}<div><h2>Fogger Control (Independent from Cooling Pads)</h2><span class="mut">Mode: <b>${esc(st.fogger?.mode || 'AUTO')}</b> · Status: ${esc(st.fogger?.reason || 'standby')}</span></div></div>
          <span class="badge ${st.fogger?.on ? 'info' : ''}">${st.fogger?.on ? 'ON (MISTING)' : (st.fogger?.mode === 'MANUAL' ? 'MANUAL OFF' : (s.fogger_enable ? 'AUTO STANDBY' : 'DISABLED'))}</span>
        </div>
        <div class="op-ctrl-row">
          <b>Fogger Mode &amp; Manual Control:</b>
          <button type="button" class="${st.fogger?.mode !== 'MANUAL' ? 'act' : ''}" data-fogger-cmd="AUTO" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>AUTO</button>
          <button type="button" class="${st.fogger?.mode === 'MANUAL' && st.fogger?.on ? 'okb' : ''}" data-fogger-cmd="ON" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>MANUAL ON</button>
          <button type="button" class="${st.fogger?.mode === 'MANUAL' && !st.fogger?.on ? 'dng' : ''}" data-fogger-cmd="OFF" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>MANUAL OFF</button>
          ${aboutBtn('s.fogger_enable', 'Fogger AUTO/MANUAL Control', 'AUTO / ON / OFF')}
        </div>
        <div class="form-grid">
          ${fieldBool('s.fogger_enable', 'Allow Automatic Fogger', s.fogger_enable, 'Independent from cooling pads')}
          ${fieldDelta('s.fogger_on_above_c', 'Fogger ON Above Target', s.fogger_on_above_c, 0, 20, 'Degrees above Target Temp')}
          ${fieldBool('s.fogger_rh_block_enable', 'Stop Fogger If Too Humid', s.fogger_rh_block_enable, 'Prevents wet shed litter')}
          ${fieldNum('s.fogger_rh_block_pct', 'Fogger Humidity Stop (%RH)', s.fogger_rh_block_pct, 0, 100, 0.5, '0..100 %RH', true, '%RH')}
        </div>
        <details class="more-settings">
          <summary><span>More Fogger Settings — Spray Pulse &amp; Deadband</span><span class="badge">Hidden by Default</span></summary>
          <div class="form-grid">
            ${fieldDelta('s.fogger_hyst_c', 'Fogger Stop Deadband', s.fogger_hyst_c, 0, 10, '0..10 °C')}
            ${fieldNum('s.fogger_pulse_on_s', 'Fogger Mist ON (s)', s.fogger_pulse_on_s, 0, 3600, 1, '0 = nonstop spray', false, 's')}
            ${fieldNum('s.fogger_pulse_off_s', 'Fogger Pause OFF (s)', s.fogger_pulse_off_s, 0, 3600, 1, 'Evaporation wait', false, 's')}
          </div>
        </details>
      </section>

      <section class="card sec-card">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:10px">${rooftopCoolSvg(st.rooftop_cooling?.on, boardLive)}<div><h2>Rooftop Cooling Control (Independent Exterior Sprinkler)</h2><span class="mut">Mode: <b>${esc(st.rooftop_cooling?.mode || 'AUTO')}</b> · Status: ${esc(st.rooftop_cooling?.reason || 'standby')}</span></div></div>
          <span class="badge ${st.rooftop_cooling?.on ? 'info' : ''}">${st.rooftop_cooling?.on ? 'ON (COOLING ROOF)' : (st.rooftop_cooling?.mode === 'MANUAL' ? 'MANUAL OFF' : (s.rooftop_enable ? 'AUTO STANDBY' : 'DISABLED'))}</span>
        </div>
        <div class="op-ctrl-row">
          <b>Rooftop Cooling Mode &amp; Manual Control:</b>
          <button type="button" class="${st.rooftop_cooling?.mode !== 'MANUAL' ? 'act' : ''}" data-rooftop-cmd="AUTO" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>AUTO</button>
          <button type="button" class="${st.rooftop_cooling?.mode === 'MANUAL' && st.rooftop_cooling?.on ? 'okb' : ''}" data-rooftop-cmd="ON" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>MANUAL ON</button>
          <button type="button" class="${st.rooftop_cooling?.mode === 'MANUAL' && !st.rooftop_cooling?.on ? 'dng' : ''}" data-rooftop-cmd="OFF" ${!connected || busy || !ADAPTER.canControl() ? 'disabled' : ''}>MANUAL OFF</button>
          ${aboutBtn('s.rooftop_enable', 'Rooftop AUTO/MANUAL Control', 'AUTO / ON / OFF')}
        </div>
        <div class="form-grid">
          ${fieldBool('s.rooftop_enable', 'Allow Automatic Rooftop Cooling', s.rooftop_enable, 'Independent exterior roof cooling')}
          ${fieldDelta('s.rooftop_on_above_c', 'Rooftop ON Above Target', s.rooftop_on_above_c, 0, 20, 'Degrees above Target Temp')}
        </div>
        <details class="more-settings">
          <summary><span>More Rooftop Cooling Settings — Deadband &amp; Pump Timers</span><span class="badge">Hidden by Default</span></summary>
          <div class="form-grid">
            ${fieldDelta('s.rooftop_hyst_c', 'Rooftop Stop Deadband', s.rooftop_hyst_c, 0, 10, '0..10 °C')}
            ${fieldNum('s.rooftop_min_on_s', 'Min ON Time (s)', s.rooftop_min_on_s, 0, 3600, 1, '0..3600 s', false, 's')}
            ${fieldNum('s.rooftop_min_off_s', 'Min OFF Rest (s)', s.rooftop_min_off_s, 0, 3600, 1, '0..3600 s', false, 's')}
          </div>
        </details>
      </section>

      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  function renderWater() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading water &amp; pump settings…</h3></div>';
    if (draftSettings.uninitialized) return uninitCloudNotice('Water Management');
    const s = draftSettings;
    const p = draftProfile;
    const st = state || {};
    const pad = st.pad || {};
    const sensor = st.sensor || {};
    const fansOn = (st.fans || []).filter((f) => f.installed && f.commanded).length;
    const sumpLow = (st.alarms || []).some((a) => a.id === 'sump_low');
    const padRhBlocked = s.pad_rh_block_enable && sensor.rh != null && sensor.rh >= s.pad_rh_block_pct;
    const boardLive = !!connected && (!ADAPTER.caps.isCloud || ADAPTER.isDemo() || st.board_online !== false);
    const catDiffs = computeCategoryDiffs();

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Water Management &amp; Cooling Pump Safety${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip ${sumpLow ? 'bad' : 'ok'}">Water Sump Tank: ${sumpLow ? 'LOW WATER ALARM' : 'OK (Water Available)'}</span>
            <span class="chip ${pad.on ? 'info' : ''}">Water Pump: ${pad.on ? 'ON (Pumping)' : 'OFF'}</span>
            <span class="chip">Airflow Interlock: ${fansOn} / ${esc(s.pad_min_fans)} fans</span>
          </div>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <div class="ov-eq-tile ${sumpLow ? 'is-bad' : (pad.on && !padRhBlocked ? 'is-cool' : '')}" style="margin-bottom:10px">
        ${waterPumpSvg(pad.on, sumpLow, padRhBlocked, boardLive)}
        <div class="ov-eq-meta">
          <div class="ov-eq-title">Cooling Water Tank &amp; Circulation Pump</div>
          <div class="ov-eq-state">${sumpLow ? 'LOW WATER IN SUMP TANK — PUMP STOPPED FOR SAFETY' : (pad.on ? 'Pump Running — Flowing Water to Cooling Pads' : 'Water Tank Ready · Pump Idle')}</div>
          <div class="ov-eq-sub">Pulse Setting: ${Number(s.pad_pulse_on_s) > 0 ? `${esc(s.pad_pulse_on_s)}s ON / ${esc(s.pad_pulse_off_s)}s OFF` : 'Continuous flow when Cooling Pad is ON'}</div>
        </div>
      </div>

      <section class="card sec-card">
        <div class="sec-head"><h2>Daily Water &amp; Fog/Pad Timing (Always Visible)</h2><span class="mut">Pump cycle &amp; dry protection</span></div>
        <div class="form-grid">
          ${fieldNum('s.pad_pulse_on_s', 'Water Pump ON Time (s)', s.pad_pulse_on_s, 0, 3600, 1, '0 = continuous flow when pad active', false, 's')}
          ${fieldNum('s.pad_pulse_off_s', 'Water Pump OFF Rest Time (s)', s.pad_pulse_off_s, 0, 3600, 1, 'Soak pause between pump runs', false, 's')}
          ${fieldNum('s.pad_min_fans', 'Min Running Fans Before Water', s.pad_min_fans, 0, 16, 1, 'Stops wetting pads without air pull', false, 'fans')}
          ${fieldBool('s.pad_dry_enable', 'Low-Humidity Pad Dry Cycle', s.pad_dry_enable, 'Optional cycle for very dry air')}
        </div>

        <details class="more-settings">
          <summary>
            <span>More Water Settings — Sump Sensor Delay &amp; Dry-Air Limits</span>
            <span class="badge">Hidden by Default</span>
          </summary>
          <div class="form-grid">
            ${fieldNum('s.sump_debounce_s', 'Sump Float Delay (s)', s.sump_debounce_s, 0, 600, 1, 'Ignores short water splashes', false, 's')}
            ${fieldNum('s.pad_airflow_delay_s', 'Airflow Wait Delay (s)', s.pad_airflow_delay_s, 0, 600, 1, 'Wait after fans turn ON', false, 's')}
            ${fieldTemp('s.pad_dry_min_temp_c', 'Dry-Air Min House Temp', s.pad_dry_min_temp_c, 0, 50, 'Never wets cold shed')}
            ${fieldNum('s.pad_dry_rh_on_pct', 'Dry Cycle Start Humidity (%RH)', s.pad_dry_rh_on_pct, 0, 100, 0.5, 'Starts below this RH', false, '%RH')}
            ${fieldNum('s.pad_dry_rh_off_pct', 'Dry Cycle Stop Humidity (%RH)', s.pad_dry_rh_off_pct, 0, 100, 0.5, 'Must exceed Start RH', false, '%RH')}
          </div>
        </details>
      </section>

      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  function renderLighting() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading lighting settings…</h3></div>';
    if (draftSettings.uninitialized) return uninitCloudNotice('Lighting Program');
    const s = draftSettings;
    const p = draftProfile;
    const lights = state?.lights || {};
    const boardLive = !!connected && (!ADAPTER.caps.isCloud || ADAPTER.isDemo() || state?.board_online !== false);
    const disabled = !connected || busy || !ADAPTER.canControl() ? 'disabled' : '';
    const lightSelVal = lights.mode === 'AUTO' ? 'AUTO' : (lights.on ? 'ON' : 'OFF');
    const catDiffs = computeCategoryDiffs();

    const winRows = (s.lights || []).map((w, idx) => `
      <div class="tbl-row">
        <div class="fld"><label>Window ${idx + 1} ON Time</label><input type="time" data-lwin-on="${idx}" value="${minToHHMM(w.on_min)}"></div>
        <div class="fld"><label>Window ${idx + 1} OFF Time</label><input type="time" data-lwin-off="${idx}" value="${minToHHMM(w.off_min)}"></div>
        <div><button type="button" class="dng" data-del-lwin="${idx}">Remove</button></div>
      </div>
    `).join('');
    const progRows = (s.light_prog || []).map((pr, idx) => `
      <div class="tbl-row">
        <div class="${fCls('s.light_prog')}" data-fpath="s.light_prog"><label>From Bird Age (Day)</label><input type="number" data-lp-day="${idx}" min="0" max="120" step="1" value="${esc(pr.from_day)}"></div>
        <div class="fld"><label>ON Time</label><input type="time" data-lp-on="${idx}" value="${minToHHMM(pr.on_min)}"></div>
        <div class="fld"><label>OFF Time</label><input type="time" data-lp-off="${idx}" value="${minToHHMM(pr.off_min)}"></div>
        <div><button type="button" class="dng" data-del-lp="${idx}">Remove</button></div>
      </div>
    `).join('');

    return `
      <div class="scada-hero">
        <div style="display:flex;align-items:center;gap:12px">
          ${lightBulbSvg(lights, boardLive)}
          <div>
            <div style="font-size:16px;font-weight:700">Shed Lighting Control &amp; Schedule${simTag()}</div>
            <div class="kpi-chips">
              <span class="chip ${lights.on ? 'warn' : ''}">Lights: ${lights.on ? 'ON' : 'OFF'}</span>
              <span class="chip info">Mode: ${esc(lights.mode || 'AUTO')}</span>
            </div>
            <div class="mut" style="margin-top:4px">${esc(activeLightWindowSummary(savedSettings, getLiveAgeDays()))}</div>
          </div>
        </div>
        <div class="row" style="margin-top:0">
          <select id="lightSel" ${disabled}>
            <option value="AUTO" ${lightSelVal === 'AUTO' ? 'selected' : ''}>AUTO (Follow Schedule)</option>
            <option value="ON" ${lightSelVal === 'ON' ? 'selected' : ''}>Turn ON Now (Manual)</option>
            <option value="OFF" ${lightSelVal === 'OFF' ? 'selected' : ''}>Turn OFF Now (Manual)</option>
          </select>
          <button type="button" id="lightBtn" class="pri" ${disabled}>Apply</button>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <section class="card sec-card">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:8px"><h2>Daily Fixed Lighting Times (${(s.lights || []).length}/2)</h2>${aboutBtn('s.lights', 'Daily Fixed Lighting Times', 'HH:MM')}</div>
          <button type="button" id="addLwinBtn" ${(s.lights || []).length >= 2 ? 'disabled' : ''}>+ Add Window</button>
        </div>
        ${winRows || '<div class="mut">No fixed light times set (lights stay OFF in AUTO unless age program applies).</div>'}
      </section>

      <section class="card sec-card">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:8px"><h2>Flock-Age Lighting Program (${(s.light_prog || []).length}/6)</h2>${aboutBtn('s.light_prog', 'Flock-Age Lighting Program', 'Day + HH:MM')}</div>
          <button type="button" id="addLpBtn" ${(s.light_prog || []).length >= 6 ? 'disabled' : ''}>+ Add Age Step</button>
        </div>
        ${fErrHtml('s.light_prog')}
        ${progRows || '<div class="mut">No age lighting stages added yet.</div>'}
      </section>

      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  function renderGpCardsHtml(s, p) {
    s.gp = normGpCfg(s);
    const liveGp = Array.isArray(state?.gp?.items) ? state.gp.items : [];
    const disabled = !connected || busy || !ADAPTER.canControl() ? 'disabled' : '';
    const gpEnabled = state?.gp?.enabled !== false;
    return s.gp.map((g, idx) => {
      const lv = liveGp[idx] || {};
      const isOn = !!lv.on && gpEnabled;
      const pend = pendingOps.has(g.id);
      const badgeCls = pend ? 'sw-loading' : (!gpEnabled ? 'sw-disabled' : (isOn ? 'sw-on' : 'sw-off'));
      const badgeTxt = pend ? 'UPDATING…' : (!gpEnabled ? 'DISABLED' : (isOn ? 'ON' : 'OFF'));
      const pinNote = [
        'Bit 29 · B20 (D15 · Row 15)',
        'Bit 30 · E17 (D17 · Row 16)',
        'Bit 31 · D18 (D18 · Row 17)',
        'Ch2 Bit 0 · B19 (D19 · Row 18)',
        'Ch2 Bit 1 · A20 (D20 · Row 19)'
      ][idx] || '';
      const winRows = (g.schedule || []).map((w, wi) => `
        <div class="tbl-row">
          <div class="fld"><label>Win ${wi + 1} ON</label><input type="time" data-gp-won="${idx}:${wi}" value="${minToHHMM(w.on_min)}"></div>
          <div class="fld"><label>Win ${wi + 1} OFF</label><input type="time" data-gp-woff="${idx}:${wi}" value="${minToHHMM(w.off_min)}"></div>
          <div><button type="button" class="dng" data-gp-delw="${idx}:${wi}">Remove</button></div>
        </div>
      `).join('');
      return `
        <div class="card" style="border-left:4px solid ${isOn ? 'var(--ok)' : 'var(--bd)'}">
          <div class="card-hdr">
            <div>
              <b>${esc(g.name || `GP Out ${idx + 1}`)}</b> <span class="mut mono">(<code>${esc(g.id)}</code> · ${pinNote})</span>
              ${g.note ? `<div class="mut">${esc(g.note)}</div>` : ''}
            </div>
            <div style="display:flex;align-items:center;gap:6px">
              <span class="badge ${badgeCls}">${badgeTxt}${lv.remaining_s ? ` · ${esc(fmtDur(lv.remaining_s))}` : ''}</span>
            </div>
          </div>
          <div class="mut" style="font-size:12px;margin-bottom:8px">
            Live Status: <b>${esc(String(lv.mode || g.mode).toUpperCase())}</b> · ${esc(lv.reason || 'off')}
          </div>
          <div class="row" style="margin-top:0;margin-bottom:8px">
            <button type="button" class="${isOn && lv.mode === 'manual' ? 'okb' : 'pri'}" data-gp-cmd="${esc(g.id)}" data-gp-val="ON" ${disabled}>Manual ON</button>
            <button type="button" class="${!isOn && lv.mode === 'off' ? 'act' : ''}" data-gp-cmd="${esc(g.id)}" data-gp-val="OFF" ${disabled}>Turn OFF</button>
            <button type="button" data-gp-cmd="${esc(g.id)}" data-gp-val="TIMER" ${disabled}>Run Timer</button>
            <button type="button" data-gp-cmd="${esc(g.id)}" data-gp-val="SCHEDULE" ${disabled}>Run Schedule</button>
          </div>
          <div class="form-grid">
            <div class="${fCls(`s.gp.${idx}.name`)}" data-fpath="s.gp.${idx}.name">
              <div class="fld-label-row"><label>Output Name</label></div>
              <input type="text" data-gp-fld="${idx}:name" maxlength="31" value="${esc(g.name)}">
              ${fErrHtml(`s.gp.${idx}.name`)}
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Operator Note</label></div>
              <input type="text" data-gp-fld="${idx}:note" maxlength="63" value="${esc(g.note)}">
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Saved Control Mode</label></div>
              <select data-gp-fld="${idx}:mode">
                <option value="off" ${g.mode === 'off' ? 'selected' : ''}>Off (Disabled)</option>
                <option value="manual" ${g.mode === 'manual' ? 'selected' : ''}>1. Manual ON/OFF</option>
                <option value="timer" ${g.mode === 'timer' ? 'selected' : ''}>2. Timer (Countdown / Repeat)</option>
                <option value="schedule" ${g.mode === 'schedule' ? 'selected' : ''}>3. Schedule (Daily Windows)</option>
              </select>
            </div>
            ${g.mode === 'manual' ? `
              <div class="fld">
                <div class="fld-label-row"><label>Manual Target State</label></div>
                <label class="chk"><input type="checkbox" data-gp-fld="${idx}:manual_on" ${g.manual_on ? 'checked' : ''}><span>${g.manual_on ? 'Manual ON' : 'Manual OFF'}</span></label>
              </div>
            ` : ''}
            ${g.mode === 'timer' ? `
              <div class="fld">
                <div class="fld-label-row"><label>Timer ON Duration (s)</label></div>
                <input type="number" data-gp-fld="${idx}:timer_on_s" min="1" max="604800" step="1" value="${esc(g.timer_on_s)}">
              </div>
              <div class="fld">
                <div class="fld-label-row"><label>Timer OFF Duration (s)</label></div>
                <input type="number" data-gp-fld="${idx}:timer_off_s" min="0" max="604800" step="1" value="${esc(g.timer_off_s)}" ${g.timer_repeat ? '' : 'disabled'}>
              </div>
              <div class="fld">
                <div class="fld-label-row"><label>Repeat Cycle</label></div>
                <label class="chk"><input type="checkbox" data-gp-fld="${idx}:timer_repeat" ${g.timer_repeat ? 'checked' : ''}><span>Repeat ON/OFF Continuously</span></label>
              </div>
            ` : ''}
          </div>
          ${g.mode === 'schedule' ? `
            <div style="margin-top:8px;padding-top:8px;border-top:1px solid var(--bd)">
              <div class="row" style="margin-top:0;justify-content:space-between">
                <b>Daily Time Windows (${(g.schedule || []).length}/4)</b>
                <button type="button" data-gp-addw="${idx}" ${(g.schedule || []).length >= 4 ? 'disabled' : ''}>+ Add Window</button>
              </div>
              <div style="margin-top:6px">${winRows || '<div class="mut">No schedule windows configured. Add a daily HH:MM ON/OFF window.</div>'}</div>
            </div>
          ` : ''}
        </div>
      `;
    }).join('');
  }

  function renderGp() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading General Purpose Outputs…</h3></div>';
    if (draftSettings.uninitialized) return uninitCloudNotice('General Purpose Outputs (GP OUT 1–5)');
    const s = draftSettings;
    const p = draftProfile;
    const catDiffs = computeCategoryDiffs();
    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">General Purpose Relay Settings (GP OUT 1–5)${simTag()}</div>
          <div class="mut">Grouped auxiliary relays (D15, D17–D20 Outer). Each channel supports Name + Note, 1. Manual ON/OFF, 2. Timer / Repeat Cycle, and 3. Daily Schedule Windows. Hardware E-Stop forces all OFF.</div>
        </div>
        <div class="row" style="margin-top:0">
          <button type="button" data-jump-tab="relay">Open GPIO &amp; Pin Map</button>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}
      <section class="card sec-card">
        <div class="sec-head">
          <h2>5 General Purpose Relay Channels</h2>
          <span class="mut">Quick commands take effect immediately; Name, Note, Timer &amp; Schedule persist via Save Settings</span>
        </div>
        <div class="grid">${renderGpCardsHtml(s, p)}</div>
      </section>
      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  function renderPower() {
    const s = state || {};
    const power = s.power || { enabled: false };
    const boardLive = !!connected && (!ADAPTER.caps.isCloud || ADAPTER.isDemo() || s.board_online !== false);
    const fb = getPowerFeedback(power, boardLive);
    const adminDisabled = !connected || busy || !ADAPTER.canAdmin() ? 'disabled' : '';
    const pwrEvents = events.filter((ev) => {
      const k = String(ev.kind || '').toLowerCase();
      const c = String(ev.code || ev.type || '').toUpperCase();
      return k === 'power' || c.startsWith('POWER_');
    }).slice(-15).reverse();
    const pwrEvRows = pwrEvents.map((ev) => `
      <div class="interlock-row">
        <span><b>${esc(ev.code || ev.type || 'POWER')}</b> · ${esc(ev.text || ev.msg || '')}</span>
        <span class="mut mono">${fmtTs(ev.ts || ev.utc)}</span>
      </div>
    `).join('') || '<div class="mut">No power detection change events recorded yet.</div>';
    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Power Supply Detection — Main/EB &amp; Generator (Input Only)${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip ${fb.fault ? 'bad' : (fb.ebAvail ? 'ok' : 'warn')}">Source Status: ${esc(fb.source)}</span>
            <span class="chip ${fb.ebAvail ? 'ok' : 'bad'}">Main / EB Power: ${fb.ebAvail ? 'Available' : 'Not Available'}</span>
            <span class="chip ${fb.genAvail ? 'ok' : ''}">Generator Power: ${fb.genAvail ? 'Available' : 'Not Available'}</span>
            ${fb.lastChangeTs ? `<span class="chip">Last Change: ${esc(fmtTs(fb.lastChangeTs))}</span>` : ''}
          </div>
        </div>
        <div class="row" style="margin-top:0">
          ${aboutBtn('status.power', 'Input-Only Power Detection', 'EB & Generator Detect')}
          ${ADAPTER.caps.supportsSyncClock ? `<button type="button" id="syncClockBtn" ${adminDisabled}>Sync Board Clock</button>` : ''}
        </div>
      </div>

      ${fb.alert === 'both_power_lost' ? '<div class="err-box" style="margin-bottom:10px"><b>CRITICAL POWER ALERT:</b> Both Main/EB Power and Generator Power inputs indicate <b>Not Available</b>.</div>' : ''}
      ${fb.alert === 'main_eb_power_lost' ? '<div class="note-box" style="margin-bottom:10px"><b>POWER WARNING:</b> Main/EB Power is <b>Not Available</b> (Generator detection: ' + (fb.genAvail ? '<b>Available</b>' : '<b>Not Available</b>') + ').</div>' : ''}

      <div class="ov-eq-tile pwr-wide ${fb.fault ? 'is-bad' : (fb.ebAvail ? 'is-ok' : 'is-warn')}" style="margin-bottom:10px">
        ${powerFlowSvg(power, boardLive)}
        <div class="ov-eq-meta">
          <div class="ov-eq-title">Power Input Signals (Read-Only Detection)</div>
          <div class="ov-eq-state">${fb.fault ? 'NO POWER DETECTED' : (fb.ebAvail && fb.genAvail ? 'BOTH EB & GENERATOR AVAILABLE' : (fb.ebAvail ? 'MAIN EB AVAILABLE' : 'GENERATOR AVAILABLE'))}</div>
          <div class="ov-eq-sub">MAIN_EB_POWER_DETECT: <b>${fb.ebAvail ? 'AVAILABLE' : 'NOT AVAILABLE'}</b> · GENERATOR_POWER_DETECT: <b>${fb.genAvail ? 'AVAILABLE' : 'NOT AVAILABLE'}</b></div>
        </div>
      </div>

      <div class="grid-2">
        <div class="card">
          <div class="card-hdr"><h3>Detection Status</h3><span class="badge ${fb.fault ? 'sw-fault' : (fb.warn ? 'warn' : 'sw-on')}">${esc(fb.source)}</span></div>
          <div class="interlock-row"><span>Main / EB Power (<code>MAIN_EB_POWER_DETECT</code>)</span><span class="badge ${fb.ebAvail ? 'sw-on' : 'sw-fault'}">${fb.ebAvail ? 'Available' : 'Not Available'}</span></div>
          <div class="interlock-row"><span>Generator Power (<code>GENERATOR_POWER_DETECT</code>)</span><span class="badge ${fb.genAvail ? 'sw-on' : 'sw-off'}">${fb.genAvail ? 'Available' : 'Not Available'}</span></div>
          <div class="interlock-row"><span>Monitoring Mode</span><span class="mono">Input Detection Only (No Gen/ATS Outputs)</span></div>
          <div class="interlock-row"><span>Last Status Change</span><span class="mono">${fb.lastChangeTs ? esc(fmtTs(fb.lastChangeTs)) : 'No change since boot'}</span></div>
        </div>
        <div class="card">
          <div class="card-hdr"><h3>Power Status Change Alerts</h3><span class="mut">${pwrEvents.length} events</span></div>
          ${pwrEvRows}
        </div>
      </div>
    `;
  }

  function renderEvents() {
    const disabled = !connected || busy ? 'disabled' : '';
    const q = (eventSearch || '').trim().toUpperCase();
    const isCloud = ADAPTER.caps.isCloud;
    const filtered = events.filter((ev) => {
      const k = `${ev.kind || ''} ${ev.type || ''} ${ev.code || ''} ${ev.text || ''} ${ev.msg || ''}`.toUpperCase();
      if (eventKindFilter === 'alarms' && !k.includes('ALARM') && !k.includes('FAULT') && !k.includes('ACK') && !k.includes('MUTE')) return false;
      if (eventKindFilter === 'fans' && !k.includes('FAN') && !k.includes('CMD') && !k.includes('MANUAL')) return false;
      if (eventKindFilter === 'feeders' && !k.includes('FEED') && !k.includes('LIGHT')) return false;
      if (eventKindFilter === 'schedule' && !k.includes('SCHED') && !k.includes('DAY')) return false;
      if (eventKindFilter === 'config' && !k.includes('SETTINGS') && !k.includes('PROFILE') && !k.includes('BOOT') && !k.includes('BACKUP') && !k.includes('RESTORE') && !k.includes('CONFIG')) return false;
      if (q && !k.includes(q)) return false;
      return true;
    }).slice(-100).reverse();

    const pills = [
      ['all', `All (${events.length})`],
      ['alarms', 'Alarms & Safety'],
      ['fans', 'Fans & Commands'],
      ['feeders', 'Feeders & Lights'],
      ['schedule', '45-Day Schedule'],
      ['config', 'Settings & System']
    ].map(([id, lbl]) => `<button type="button" class="cat-pill ${eventKindFilter === id ? 'on' : ''}" data-evflt="${id}">${esc(lbl)}</button>`).join('');

    const cloudTabBar = isCloud ? `
      <div class="filter-bar" style="margin-bottom:8px">
        ${['commands', 'alarms', 'telemetry', 'power_events', 'feed_events', 'config_changes', 'board_health'].map((t) =>
          `<button type="button" class="cat-pill ${cloudLogTab === t ? 'on' : ''}" data-cltab="${t}">${esc(t)}</button>`
        ).join('')}
        <button type="button" id="cloudCsvBtn" ${disabled}>Download CSV</button>
      </div>
    ` : '';

    const rows = filtered.map((ev) => `
      <div class="interlock-row">
        <span><b>${esc(ev.code || ev.type || ev.kind || 'EVENT')}</b> &middot; ${esc(ev.text || ev.msg || '')}</span>
        <span class="mut mono">${fmtTs(ev.ts || ev.utc)}</span>
      </div>
    `).join('') || '<div class="mut">No matching board events found.</div>';

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Board Event &amp; Audit History${simTag()}</div>
          <div class="mut">Source: <code>${isCloud ? `Google Sheets (${esc(cloudLogTab)})` : '/api/events'}</code> &middot; Showing ${filtered.length} of ${events.length} loaded events</div>
        </div>
        <div class="row" style="margin-top:0">
          <input type="text" id="eventSearchInput" placeholder="Search events (fan, feed, alarm, schedule…)" value="${esc(eventSearch)}" style="width:240px">
          <button type="button" class="pri" id="refreshEventsBtn" ${disabled}>Refresh Logs</button>
        </div>
      </div>
      <div class="card">
        ${cloudTabBar}
        <div class="filter-bar">${pills}</div>
        ${rows}
      </div>
    `;
  }

  function renderDiagnostics() {
    const s = state || {};
    const sensor = s.sensor || {};
    const stNet = netInfo || s.net || {};
    const stBoard = stNet.board || s.board || {};
    const meta = ADAPTER.getMeta();
    const disabled = !connected || busy ? 'disabled' : '';
    const updTxt = lastPollOkMs ? new Date(lastPollOkMs).toLocaleTimeString() : 'Never';
    const ethUp = String(stNet.eth0 || '').toLowerCase() === 'up';
    const sched = savedSched || { status: 'NOT_STARTED', current_day: 0 };
    const isCloud = ADAPTER.caps.isCloud;

    const gpioSection = ADAPTER.caps.supportsGpio ? (() => {
      const pins = stNet.gpio_pins || gpioPins || [];
      const rows = pins.map((p) => {
        const stU = String(p.state || 'UNKNOWN').toUpperCase();
        const badgeCls = stU === 'CONFIRMED' ? 'ok' : (stU === 'PENDING' ? 'warn' : (stU === 'MISMATCH' || stU === 'ERROR' ? 'bad' : ''));
        const hardRo = p.backend === 'led' && ['mmc0::', 'mmc1::'].includes(String(p.led || ''));
        const canWr = p.dir === 'out' && p.allow_write === true && ADAPTER.canControl() && !hardRo;
        const nextHigh = !(p.desired === true || (p.desired === null && p.actual === true));
        return `
          <tr>
            <td><b>${esc(p.label || p.id)}</b><br><small class="mut mono">${esc(p.id)}</small>${p.backend === 'led' ? '<br><small class="mut">LED driver state</small>' : ''}</td>
            <td class="mono">${esc(String(p.dir || '—').toUpperCase())}</td>
            <td class="mono">${p.desired === true ? 'HIGH' : (p.desired === false ? 'LOW' : '—')}</td>
            <td class="mono">${p.actual === true ? 'HIGH' : (p.actual === false ? 'LOW' : '—')}</td>
            <td><span class="badge ${badgeCls}">${esc(stU)}</span>${p.error ? `<div class="bad" style="font-size:11px">${esc(p.error)}</div>` : ''}</td>
            <td>${canWr ? `<button type="button" data-gpio-pin="${esc(p.id)}" data-gpio-val="${nextHigh ? 'HIGH' : 'LOW'}" ${disabled || stU === 'PENDING' ? 'disabled' : ''}>Set ${nextHigh ? 'ON' : 'OFF'}</button>` : '<span class="mut">Read only</span>'}</td>
          </tr>
        `;
      }).join('') || '<tr><td colspan="6" class="mut">No verified GPIO pin inventory reported by board yet.</td></tr>';
      return `
        <div class="card" style="margin-top:10px">
          <div class="card-hdr">
            <h3>Cloud Board GPIO Read-Back &amp; Safe Controls${simTag()}</h3>
            <span class="badge ${stNet.gpio_online ? 'ok' : 'warn'}">${stNet.gpio_online ? 'GPIO ONLINE' : 'GPIO OFFLINE'}</span>
          </div>
          <p class="mut">Desired values are requests; actual values reflect board read-back. LED-class outputs report Linux LED driver state rather than an independent pin probe.</p>
          <div style="overflow-x:auto">
            <table class="pin-table">
              <thead><tr><th>Pin</th><th>Dir</th><th>Desired</th><th>Actual</th><th>Status</th><th>Control</th></tr></thead>
              <tbody>${rows}</tbody>
            </table>
          </div>
        </div>
      `;
    })() : '';

    const opDiag = getOperatingModeInfo();
    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">MYIR Board &amp; HMI Connection Diagnostics${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip ${opDiag.mode === 'HARDWARE CONNECTED' ? 'ok' : (opDiag.mode === 'SENSOR FAULT' || opDiag.mode === 'SIMULATION' ? 'warn' : 'bad')}">Mode: ${esc(opDiag.mode)}</span>
            <span class="chip ${connected ? 'ok' : 'bad'}">Link: ${connected ? (isCloud && s.board_online === false ? 'CLOUD OK · BOARD OFFLINE' : 'ONLINE') : 'OFFLINE'}</span>
            <span class="chip ${ethUp && stNet.ip ? 'ok' : 'warn'}">eth0: ${esc((stNet.eth0 || 'unavailable').toUpperCase())}</span>
            <span class="chip ${s.clock?.synced ? 'ok' : 'warn'}">Clock: ${s.clock?.synced ? 'SYNCED' : 'NOT SYNCED'}</span>
            <span class="chip ${isSim() ? 'warn' : 'info'}">Backend: ${esc(s.io_backend || 'unknown').toUpperCase()}</span>
          </div>
        </div>
        <div class="row" style="margin-top:0">
          <button type="button" class="pri" id="diagRefreshBtn" ${disabled}>Run Live Check</button>
        </div>
      </div>

      <div class="grid-2">
        <div class="card">
          <div class="card-hdr"><h3>Network, USB Link &amp; API Transport</h3><span class="badge ${connected ? 'ok' : 'bad'}">${connected ? 'ONLINE' : 'OFFLINE'}</span></div>
          <div class="interlock-row"><span>Operating Environment</span><span class="mono">${ADAPTER.isDemo() ? 'OFFLINE DEMO (SIMULATED)' : (isCloud ? `CLOUD (${esc(String(meta.role).toUpperCase())})` : 'LOCAL USB / ETHERNET')}</span></div>
          <div class="interlock-row"><span>Board IP Address</span><span class="mono">${esc(stNet.ip || 'UNAVAILABLE')}</span></div>
          <div class="interlock-row"><span>Direct USB HMI Target</span><span class="mono">${isCloud ? 'Local board interface (not exposed in Cloud)' : esc(ADAPTER.getUiCopy().usbTarget || ADAPTER.getUiCopy().defaultTunnel)}</span></div>
          <div class="interlock-row"><span>Ethernet (<code>eth0</code>)</span><span class="mono">${esc((stNet.eth0 || 'unknown').toUpperCase())}${stNet.gw ? ` · gw ${esc(stNet.gw)}` : ''}</span></div>
          <div class="interlock-row"><span>Transport / API Host</span><span class="mono">${isCloud ? 'Google Apps Script (Cloud API)' : esc(stNet.usb_tunnel || ADAPTER.getUiCopy().defaultTunnel)}</span></div>
          <div class="interlock-row"><span>Last Board Sync (Cloud)</span><span class="mono">${isCloud ? (meta.lastReportTs ? `${fmtTs(meta.lastReportTs)} (${meta.lastReportAgoS ?? '?'}s ago)` : 'No report yet') : 'N/A (Direct Board Polling)'}</span></div>
          <div class="interlock-row"><span>API Polling Status</span><span class="mono">${connected ? `OK · Last ${esc(updTxt)}` : `Error: ${esc(lastErrKind || 'offline')}`}</span></div>
        </div>

        <div class="card">
          <div class="card-hdr"><h3>Operating Mode, Daemon, Sensor &amp; Storage</h3><span class="${opDiag.badgeCls}">${esc(opDiag.mode)}</span></div>
          <div class="interlock-row"><span>Operating Mode Status</span><span class="mono">${esc(opDiag.mode)} — ${esc(opDiag.reason)}</span></div>
          <div class="interlock-row"><span>Device / Daemon / Agent</span><span class="mono">${esc(stBoard.device_id || 'MYIR-Y7Z020')} · d=${esc(stBoard.daemon || s.io_backend || '—')} · a=${esc(stBoard.agent || '—')}</span></div>
          <div class="interlock-row"><span>IO Backend</span><span class="mono">${isSim() ? 'SIMULATION (daemon --sim / io.backend=sim)' : esc(s.io_backend || 'UNKNOWN')}</span></div>
          <div class="interlock-row"><span>Clock Synchronization</span><span class="mono ${s.clock?.synced ? 'ok' : 'warn'}">${s.clock?.synced ? `SYNCED (${esc(s.clock.source || 'system')})` : 'NOT SYNCED'} · ${esc(s.ts_ist || fmtTs(s.ts))}</span></div>
          <div class="interlock-row"><span>Sensor Status &amp; Freshness</span><span class="mono ${sensor.valid && (sensor.age_s ?? 0) <= 60 ? 'ok' : 'warn'}">${sensor.valid ? 'VALID' : 'FAULT'} · Age ${sensor.age_s != null ? `${esc(sensor.age_s)}s` : 'UNAVAILABLE'}</span></div>
          <div class="interlock-row"><span>Config Sync State</span><span class="mono">${isCloud ? `Web v${esc(meta.cloudVersion ?? '?')} · Applied v${esc(meta.appliedVersion ?? '?')}${meta.cloudPending ? ` (Pending ${esc(meta.pendingId)})` : ''}` : `Settings v${esc(savedSettings?.version ?? savedSettings?.revision ?? '—')} · Profile v${esc(savedProfile?.version ?? '—')}`}</span></div>
          <div class="interlock-row"><span>Backups &amp; 45-Day Schedule</span><span class="mono">${isCloud ? `Backups Board-Local · Schedule ${esc(sched.status)} (Day ${esc(sched.current_day || '—')})` : `${backups.length} backups · Schedule ${esc(sched.status)} (Day ${esc(sched.current_day || '—')})`}</span></div>
        </div>
      </div>
      ${(() => {
        const fansOnD = (s.fans || []).filter((f) => f.installed && f.commanded).length;
        const gpOnD = (s.gp?.items || []).filter((g) => g.on).length;
        const pwrD = getPowerFeedback(s.power || {}, connected);
        const shtLive = (sensor.sensors || []).find((z) => z && z.id === 'sensor4') || (sensor.sensors || [])[3] || {};
        const gpQuickBtns = (s.gp?.items || []).map((g, gi) => {
          const pinN = ['B20', 'E17', 'D18', 'B19', 'A20'][gi] || '';
          const nxt = g.on ? 'OFF' : 'ON';
          return `<button type="button" class="${g.on ? 'dng' : 'pri'}" data-gp-cmd="${esc(g.id)}" data-gp-val="${nxt}" ${disabled}>${esc(g.name || g.id)} (${pinN}): ${g.on ? 'ON -> OFF' : 'OFF -> ON'}</button>`;
        }).join('');
        return `
          <div class="card" style="margin-top:10px">
            <div class="card-hdr">
              <h3>Hardware PL GPIO, Relay &amp; I2C0 Map (Bank 35)${simTag()}</h3>
              <button type="button" class="pri" data-jump-tab="relay">Open Full GPIO &amp; Pin Map</button>
            </div>
            <div class="interlock-row"><span>AXI GPIO Outputs (<code>0x41220000</code> ch1/ch2)</span><span class="mono">${fansOnD}/16 Fans · Fogger(D20):${s.fogger?.on ? 'ON' : 'OFF'} · Rooftop(C20):${s.rooftop_cooling?.on ? 'ON' : 'OFF'} · GP 1–5:${gpOnD}/5 ON</span></div>
            <div class="interlock-row"><span>AXI GPIO Inputs (<code>0x41210000</code> <code>din[0..4]</code>)</span><span class="mono">F16..D19 (D7..D12): EB=${pwrD.ebAvail ? 'HIGH' : 'LOW'} · GEN=${pwrD.genAvail ? 'HIGH' : 'LOW'} · E-Stop(K14)=${s.estop?.tripped ? 'OPEN' : 'OK'}</span></div>
            <div class="interlock-row"><span>PS I2C0 EMIO (<code>0xE0004000</code> · <code>L16/L17</code>)</span><span class="mono ${shtLive.valid ? 'ok' : (shtLive.installed === false ? 'mut' : 'warn')}">/dev/i2c-0 @ 0x44 (SHT30 Middle): ${shtLive.installed === false ? 'NOT INSTALLED' : (shtLive.valid ? `${esc(fmtTemp(shtLive.temp))} · ${shtLive.rh != null ? esc(shtLive.rh) + '%RH' : '—'}` : esc(shtLive.comm_status || 'PENDING'))}</span></div>
            <div class="row" style="margin-top:8px">${gpQuickBtns}</div>
          </div>
        `;
      })()}
      ${gpioSection}
    `;
  }

  function renderAutopilot() { return renderVentilation(); }

  function renderClassic() {
    const s = state;
    const prof = savedProfile || defaultProfile();
    const cfg = savedSettings;
    const sensor = s.sensor || {};
    const fans = s.fans || [];
    const feeders = s.feeders || { enabled: false, items: [] };
    const lights = s.lights || {};
    const alarms = s.alarms || [];
    const disabled = !connected || busy ? 'disabled' : '';
    const ageVal = getLiveAgeDays();
    const lightSelVal = lights.mode === 'AUTO' ? 'AUTO' : (lights.on ? 'ON' : 'OFF');

    const fanRows = fans.map((f, idx) => {
      const fault = isFanFault(f);
      const maskR = fanMaskReason(f);
      const pend = pendingOps.has(`fan${f.id}`);
      const cname = prof.fan_names[idx] || `Fan ${f.id}`;
      const grp = cfg?.fans?.[idx]?.group ?? 0;
      const stCls = pend ? 'sw-loading' : (!f.installed ? 'sw-disabled' : (fault ? 'sw-fault' : (f.commanded ? 'sw-on' : 'sw-off')));
      const stTxt = pend ? 'LOADING…' : (!f.installed ? 'DISABLED (N/I)' : (isFanSuspect(f) ? 'FAULT' : (maskR ? `MASKED` : (f.commanded ? 'ON' : 'OFF'))));
      return `
        <tr>
          <td data-label="Fan"><div style="display:flex;align-items:center;gap:6px">${fanSvg(f, fault, true)}<span><b>F${f.id}</b> ${esc(cname)}</span></div></td>
          <td data-label="Role / Group">${esc(f.role)} · G${grp}</td>
          <td data-label="Actual / Req"><span class="badge ${stCls}">${stTxt}</span> <span class="mut">Req: ${f.desired ? 'ON' : 'OFF'}</span></td>
          <td data-label="Mode" class="mono">${esc(f.mode)}</td>
          <td data-label="Control">
            ${f.installed ? `
              <div class="row" style="margin-top:0">
                <button type="button" class="${f.mode === 'AUTO' ? 'act' : ''}" data-fan="${f.id}" data-val="AUTO" ${disabled}>AUTO</button>
                <button type="button" class="${f.mode === 'MANUAL_ON' ? 'okb' : 'pri'}" data-fan="${f.id}" data-val="MANUAL_ON" ${disabled}>ON</button>
                <button type="button" class="${f.mode === 'MANUAL_OFF' ? 'dng' : ''}" data-fan="${f.id}" data-val="MANUAL_OFF" ${disabled}>OFF</button>
              </div>` : '<span class="badge sw-disabled">DISABLED (N/I)</span>'}
          </td>
        </tr>
      `;
    }).join('');

    const instFeederBtns = (feeders.items || []).map((f, idx) => ({ f, idx, meta: prof.feeders[idx] || { name: f.name || f.id, enabled: true } }))
      .filter(({ f, meta }) => f.installed !== false && meta.enabled !== false);
    const feederBtns = instFeederBtns.map(({ f, meta }) => {
      const pend = pendingOps.has(f.id);
      return `
        <div class="card ${pend ? 'sw-loading' : ''}">
          <h3>${esc(meta.name)}</h3>
          <div class="big ${f.on ? 'ok' : ''}">${pend ? 'PENDING…' : (f.on ? 'ON' : 'OFF')}</div>
          <div class="row">
            <button type="button" class="${f.on ? 'dng' : 'pri'}" data-feeder="${esc(f.id)}" data-name="${esc(meta.name)}" data-next="${f.on ? 'OFF' : 'ON'}" ${disabled}>${pend ? 'Updating…' : `Turn ${f.on ? 'OFF' : 'ON'}`}</button>
          </div>
        </div>
      `;
    }).join('');

    return `
      <div class="card" style="margin-bottom:10px">
        <div class="card-hdr"><h3>Classic Direct Controller Panel${simTag()}</h3><span class="mut">Phase ${esc(s.phase || 'NORMAL')} · Stage ${esc(s.stage ?? 0)} · Age ${ageVal != null ? `${ageVal} d` : '—'}</span></div>
        <div class="grid">
          <div><span class="mut">Temperature</span><div class="big">${sensor.temp != null ? esc(fmtTemp(sensor.temp)) : 'FAULT'}</div></div>
          <div><span class="mut">Target</span><div class="big">${s.target_c != null ? esc(fmtTemp(s.target_c)) : '—'}</div></div>
          <div><span class="mut">Humidity</span><div class="big">${sensor.rh != null ? `${esc(sensor.rh)} %` : '—'}</div></div>
          <div><span class="mut">Pad / Heater</span><div class="big">${s.pad?.on ? 'PAD' : '—'} / ${s.heater?.on ? 'HEAT' : '—'}</div></div>
          <div><span class="mut">Alarms</span><div class="big ${alarms.length ? 'bad' : 'ok'}">${alarms.length}</div></div>
        </div>
        <div class="row">
          <select id="lightSel" ${disabled}>
            <option value="AUTO" ${lightSelVal === 'AUTO' ? 'selected' : ''}>Light: AUTO</option>
            <option value="ON" ${lightSelVal === 'ON' ? 'selected' : ''}>Light: ON</option>
            <option value="OFF" ${lightSelVal === 'OFF' ? 'selected' : ''}>Light: OFF</option>
          </select>
          <button type="button" id="lightBtn" class="pri" ${disabled}>Apply Light</button>
          <button type="button" id="ackAllBtn" ${disabled}>Acknowledge All Alarms</button>
          <label class="mut">Manual duration:
            <select id="fanDur">
              <option value="900">15 min</option>
              <option value="3600">1 hour</option>
              <option value="14400" selected>4 hours</option>
            </select>
          </label>
        </div>
      </div>

      <div class="card" style="margin-bottom:10px">
        <h3>Classic 16-Fan Bank${simTag()}</h3>
        <div class="tbl-wrap">
          <table class="relay-tbl">
            <thead><tr><th>Fan</th><th>Role / Group</th><th>Actual / Req</th><th>Mode</th><th>Control</th></tr></thead>
            <tbody>${fanRows}</tbody>
          </table>
        </div>
      </div>

      <div class="card">
        <h3>Classic Installed Manual Feeders (${instFeederBtns.length}/9)${simTag()}</h3>
        <div class="grid">${feederBtns || '<div class="mut">No installed feeders</div>'}</div>
      </div>
    `;
  }

  function renderProgram() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading programs…</h3></div>';
    const s = draftSettings;
    const p = draftProfile;
    const catDiffs = computeCategoryDiffs();
    const curveRows = (s.curve || []).map((pt, idx) => `
      <div class="tbl-row">
        <div class="${fCls('s.curve')}" data-fpath="s.curve"><label>Age (days)</label><input type="number" data-curve-day="${idx}" min="0" max="120" step="1" value="${esc(pt.age_days)}"></div>
        <div class="${fCls('s.curve')}" data-fpath="s.curve"><label>Target (${uLabel()})</label><input type="number" data-curve-temp="${idx}" min="${cToDisp(10)}" max="${cToDisp(45)}" step="0.1" value="${esc(cToDisp(pt.target_c))}"></div>
        <div><button type="button" class="dng" data-del-curve="${idx}">Remove</button></div>
      </div>
    `).join('');
    const winRows = (s.lights || []).map((w, idx) => `
      <div class="tbl-row">
        <div class="fld"><label>Window ${idx + 1} ON</label><input type="time" data-lwin-on="${idx}" value="${minToHHMM(w.on_min)}"></div>
        <div class="fld"><label>Window ${idx + 1} OFF</label><input type="time" data-lwin-off="${idx}" value="${minToHHMM(w.off_min)}"></div>
        <div><button type="button" class="dng" data-del-lwin="${idx}">Remove</button></div>
      </div>
    `).join('');
    const progRows = (s.light_prog || []).map((pr, idx) => `
      <div class="tbl-row">
        <div class="${fCls('s.light_prog')}" data-fpath="s.light_prog"><label>From Day</label><input type="number" data-lp-day="${idx}" min="0" max="120" step="1" value="${esc(pr.from_day)}"></div>
        <div class="fld"><label>ON Time</label><input type="time" data-lp-on="${idx}" value="${minToHHMM(pr.on_min)}"></div>
        <div class="fld"><label>OFF Time</label><input type="time" data-lp-off="${idx}" value="${minToHHMM(pr.off_min)}"></div>
        <div><button type="button" class="dng" data-del-lp="${idx}">Remove</button></div>
      </div>
    `).join('');

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Climate &amp; Lighting Programs${simTag()}</div>
          <div class="mut">Active Light Summary: ${esc(activeLightWindowSummary(savedSettings, getLiveAgeDays()))}</div>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <section class="card sec-card">
        <div class="sec-head"><h2>Temperature Age Curve (${(s.curve || []).length}/8)</h2><button type="button" id="addCurveBtn" ${(s.curve || []).length >= 8 ? 'disabled' : ''}>+ Add Point</button></div>
        <div class="form-grid" style="margin-bottom:8px">${fieldBool('s.use_age_curve', 'Enable Temperature Age Curve', s.use_age_curve, 'Interpolates target temp by flock age')}</div>
        ${fErrHtml('s.curve')}
        ${curveRows || '<div class="mut">No age curve points configured.</div>'}
      </section>

      <section class="card sec-card">
        <div class="sec-head"><h2>Daily Fixed Lighting Windows (${(s.lights || []).length}/2)</h2><button type="button" id="addLwinBtn" ${(s.lights || []).length >= 2 ? 'disabled' : ''}>+ Add Window</button></div>
        ${winRows || '<div class="mut">No fixed light windows set.</div>'}
        <div class="sec-head" style="margin-top:12px"><h2>Flock-Age Lighting Program (${(s.light_prog || []).length}/6)</h2><button type="button" id="addLpBtn" ${(s.light_prog || []).length >= 6 ? 'disabled' : ''}>+ Add Stage</button></div>
        ${fErrHtml('s.light_prog')}
        ${progRows || '<div class="mut">No flock-age lighting stages configured.</div>'}
      </section>

      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  function renderRelay() {
    const s = state;
    const prof = savedProfile || defaultProfile();
    const fans = s.fans || [];
    const feeders = s.feeders || { enabled: false, items: [] };
    const lights = s.lights || {};
    const power = s.power || {};
    const masks = s.masks || [];
    const disabled = !connected || busy ? 'disabled' : '';
    const lightSelVal = lights.mode === 'AUTO' ? 'AUTO' : (lights.on ? 'ON' : 'OFF');

    const fanRelayRows = fans.map((f, idx) => {
      const bit = idx;
      const fault = isFanFault(f);
      const maskR = fanMaskReason(f);
      const pend = pendingOps.has(`fan${f.id}`);
      const cname = prof.fan_names[idx] || `Fan ${f.id}`;
      const stCls = pend ? 'sw-loading' : (!f.installed ? 'sw-disabled' : (fault ? 'sw-fault' : (f.commanded ? 'sw-on' : 'sw-off')));
      const stTxt = pend ? 'LOADING…' : (!f.installed ? 'DISABLED (N/I)' : (isFanSuspect(f) ? 'FAULT' : (maskR ? 'MASKED' : (f.commanded ? 'ENERGIZED' : 'OFF'))));
      return `
        <tr>
          <td data-label="Bit" class="mono">Bit ${bit}</td>
          <td data-label="Channel"><b>${esc(cname)}</b> (<code>fan${f.id}</code>)</td>
          <td data-label="Relay State"><span class="badge ${stCls}">${stTxt}</span> <span class="mut">Req:${f.desired ? 'ON' : 'OFF'}</span></td>
          <td data-label="Owner / Mode" class="mono">${esc(f.mode)}</td>
          <td data-label="Command">
            ${f.installed ? `<div class="row" style="margin-top:0">
              <button type="button" class="${f.mode === 'AUTO' ? 'act' : ''}" data-fan="${f.id}" data-val="AUTO" ${disabled}>AUTO</button>
              <button type="button" class="${f.mode === 'MANUAL_ON' ? 'okb' : 'pri'}" data-fan="${f.id}" data-val="MANUAL_ON" ${disabled}>ON</button>
              <button type="button" class="${f.mode === 'MANUAL_OFF' ? 'dng' : ''}" data-fan="${f.id}" data-val="MANUAL_OFF" ${disabled}>OFF</button>
            </div>` : '<span class="badge sw-disabled">DISABLED (N/I)</span>'}
          </td>
        </tr>
      `;
    }).join('');

    const feederBits = [21, 22, 23, 24, 25, 26];
    const feederRows = (feeders.items || []).map((f, idx) => {
      const meta = prof.feeders[idx] || { name: f.name || f.id, enabled: true };
      const inst = f.installed !== false && meta.enabled !== false;
      const pend = pendingOps.has(f.id);
      const stCls = pend ? 'sw-loading' : (!inst ? 'sw-disabled' : (f.on ? 'sw-on' : 'sw-off'));
      const stTxt = pend ? 'LOADING…' : (!inst ? 'NOT INSTALLED' : (f.on ? 'ENERGIZED' : 'OFF'));
      return `
        <tr>
          <td data-label="Bit" class="mono">Bit ${feederBits[idx] ?? (21 + idx)}</td>
          <td data-label="Channel"><b>${esc(meta.name)}</b> (<code>${esc(f.id)}</code>)</td>
          <td data-label="Relay State"><span class="badge ${stCls}">${stTxt}</span></td>
          <td data-label="Owner / Mode" class="mono">${inst ? 'Manual ON/OFF' : 'Not Installed'}</td>
          <td data-label="Command">${inst ? `<button type="button" class="${f.on ? 'dng' : 'pri'}" data-feeder="${esc(f.id)}" data-name="${esc(meta.name)}" data-next="${f.on ? 'OFF' : 'ON'}" ${disabled}>${pend ? 'Updating…' : `Turn ${f.on ? 'OFF' : 'ON'}`}</button>` : '<span class="badge sw-disabled">Hidden (N/I)</span>'}</td>
        </tr>
      `;
    }).join('');
    const gpRows = (s.gp?.items || []).map((g, gi) => {
      const bitTxt = gi < 3 ? `Bit ${29 + gi}` : `Ch2.${gi - 3}`;
      const pinTxt = ['B20 (D15)', 'E17 (D17)', 'D18 (D18)', 'B19 (D19)', 'A20 (D20)'][gi] || '';
      const isManOn = g.mode === 'manual' && !!g.manual_on;
      const isOff = g.mode === 'off' || (g.mode === 'manual' && !g.manual_on);
      return `
        <tr>
          <td data-label="Bit" class="mono">${bitTxt} · ${pinTxt}</td>
          <td data-label="Channel"><b>${esc(g.name || g.id)}</b> (<code>${esc(g.id)}</code>)</td>
          <td data-label="Relay State"><span class="badge ${g.on ? 'sw-on' : 'sw-off'}">${g.on ? 'ENERGIZED' : 'OFF'}</span></td>
          <td data-label="Owner / Mode" class="mono">${esc(String(g.mode || 'off').toUpperCase())} (${esc(g.reason || 'off')})</td>
          <td data-label="Command">
            <div class="row" style="margin-top:0">
              <button type="button" class="${isManOn ? 'okb' : 'pri'}" data-gp-cmd="${esc(g.id)}" data-gp-val="ON" ${disabled}>ON</button>
              <button type="button" class="${isOff ? 'dng' : ''}" data-gp-cmd="${esc(g.id)}" data-gp-val="OFF" ${disabled}>OFF</button>
              <button type="button" class="${g.mode === 'timer' ? 'act' : ''}" data-gp-cmd="${esc(g.id)}" data-gp-val="TIMER" ${disabled}>Timer</button>
              <button type="button" class="${g.mode === 'schedule' ? 'act' : ''}" data-gp-cmd="${esc(g.id)}" data-gp-val="SCHEDULE" ${disabled}>Sched</button>
              <button type="button" data-jump-tab="gp">Config</button>
            </div>
          </td>
        </tr>
      `;
    }).join('');
    const pwrFbR = getPowerFeedback(power, true);
    const shtGpio = (s.sensor?.sensors || []).find((z) => z && z.id === 'sensor4') || (s.sensor?.sensors || [])[3] || {};

    return `
      <div class="card" style="margin-bottom:10px">
        <div class="card-hdr"><h3>Logical Relay Output Matrix (34 Outputs)${simTag()}</h3><span class="mut">Backend: ${esc(s.io_backend || 'sim')}</span></div>
        <div class="mut">Reflects <code>io_map.json</code> channels (Fans Bits 0–15, Alarms/Pad/Heater/Lights Bits 16–20, 6 Feeders Bits 21–26, Fogger Bit 27, Rooftop Bit 28, GP Out 1–3 Bits 29–31, GP Out 4–5 Ch2 Bits 0–1).</div>
        <div class="row">
          <label class="mut">Manual duration:
            <select id="fanDur">
              <option value="900">15 min</option>
              <option value="3600">1 hour</option>
              <option value="14400" selected>4 hours</option>
            </select>
          </label>
        </div>
      </div>

      <div class="card" style="margin-bottom:10px">
        <div class="tbl-wrap">
          <table class="relay-tbl">
            <thead><tr><th>Bit</th><th>Channel</th><th>Relay State</th><th>Owner / Mode</th><th>Command</th></tr></thead>
            <tbody>
              ${fanRelayRows}
              <tr>
                <td data-label="Bit" class="mono">Bit 16</td><td data-label="Channel"><b>Alarm Relay</b> (<code>alarm_relay</code>)</td>
                <td data-label="Relay State"><span class="badge ${pendingOps.has('ack') ? 'sw-loading' : (s.alarm_relay ? 'sw-fault' : 'sw-on')}">${pendingOps.has('ack') ? 'LOADING…' : (s.alarm_relay ? 'ACTIVE' : 'CLEAR')}</span></td>
                <td data-label="Owner / Mode" class="mono">Alarms Engine</td>
                <td data-label="Command"><button type="button" id="ackAllBtn" ${disabled}>Acknowledge All</button></td>
              </tr>
              <tr>
                <td data-label="Bit" class="mono">Bit 17</td><td data-label="Channel"><b>Buzzer</b> (<code>buzzer</code>)</td>
                <td data-label="Relay State"><span class="badge ${pendingOps.has('ack') ? 'sw-loading' : (s.buzzer?.on ? 'warn' : 'sw-off')}">${s.buzzer?.on ? 'SOUNDING' : (s.buzzer?.muted ? 'MUTED' : 'OFF')}</span></td>
                <td data-label="Owner / Mode" class="mono">Alarms Engine</td>
                <td data-label="Command"><button type="button" id="muteRelayBtn" ${disabled}>Mute 15m</button></td>
              </tr>
              <tr>
                <td data-label="Bit" class="mono">Bit 18</td><td data-label="Channel"><b>Cooling Pad Pump</b> (<code>pad_pump</code>)</td>
                <td data-label="Relay State"><span class="badge ${s.pad?.on ? 'info' : 'sw-off'}">${s.pad?.on ? 'ENERGIZED' : 'OFF'}</span></td>
                <td data-label="Owner / Mode" class="mono">Auto (${esc(s.pad?.reason || 'idle')})</td>
                <td data-label="Command"><span class="badge sw-disabled">Firmware interlocked</span></td>
              </tr>
              <tr>
                <td data-label="Bit" class="mono">Bit 19</td><td data-label="Channel"><b>Heater</b> (<code>heater</code>)</td>
                <td data-label="Relay State"><span class="badge ${s.heater?.on ? 'warn' : 'sw-off'}">${s.heater?.on ? 'ENERGIZED' : 'OFF'}</span></td>
                <td data-label="Owner / Mode" class="mono">Auto Interlock</td>
                <td data-label="Command"><span class="badge sw-disabled">Firmware interlocked</span></td>
              </tr>
              <tr>
                <td data-label="Bit" class="mono">Bit 20</td><td data-label="Channel"><b>House Lighting</b> (<code>light</code>)</td>
                <td data-label="Relay State"><span class="badge ${pendingOps.has('light') ? 'sw-loading' : (lights.on ? 'warn' : 'sw-off')}">${pendingOps.has('light') ? 'LOADING…' : (lights.on ? 'ENERGIZED' : 'OFF')}</span></td>
                <td data-label="Owner / Mode" class="mono">${esc(lights.mode || 'AUTO')}</td>
                <td data-label="Command">
                  <div class="row" style="margin-top:0">
                    <select id="lightSel" ${disabled}>
                      <option value="AUTO" ${lightSelVal === 'AUTO' ? 'selected' : ''}>AUTO</option>
                      <option value="ON" ${lightSelVal === 'ON' ? 'selected' : ''}>ON</option>
                      <option value="OFF" ${lightSelVal === 'OFF' ? 'selected' : ''}>OFF</option>
                    </select>
                    <button type="button" id="lightBtn" class="pri" ${disabled}>Set</button>
                  </div>
                </td>
              </tr>
              ${feederRows}
              <tr>
                <td data-label="Bit" class="mono">Bit 27 · D20 (D13)</td><td data-label="Channel"><b>Fogger System</b> (<code>fogger</code>)</td>
                <td data-label="Relay State"><span class="badge ${s.fogger?.on ? 'info' : 'sw-off'}">${s.fogger?.on ? 'ENERGIZED' : 'OFF'}</span></td>
                <td data-label="Owner / Mode" class="mono">${esc(s.fogger?.mode || 'AUTO')} (${esc(s.fogger?.reason || 'idle')})</td>
                <td data-label="Command">
                  <div class="row" style="margin-top:0">
                    <button type="button" class="${s.fogger?.mode !== 'MANUAL' ? 'act' : ''}" data-fogger-cmd="AUTO" ${disabled}>AUTO</button>
                    <button type="button" class="${s.fogger?.mode === 'MANUAL' && s.fogger?.on ? 'okb' : 'pri'}" data-fogger-cmd="ON" ${disabled}>ON</button>
                    <button type="button" class="${s.fogger?.mode === 'MANUAL' && !s.fogger?.on ? 'dng' : ''}" data-fogger-cmd="OFF" ${disabled}>OFF</button>
                  </div>
                </td>
              </tr>
              <tr>
                <td data-label="Bit" class="mono">Bit 28 · C20 (D14)</td><td data-label="Channel"><b>Rooftop Cooling</b> (<code>rooftop_cooling</code>)</td>
                <td data-label="Relay State"><span class="badge ${s.rooftop_cooling?.on ? 'info' : 'sw-off'}">${s.rooftop_cooling?.on ? 'ENERGIZED' : 'OFF'}</span></td>
                <td data-label="Owner / Mode" class="mono">${esc(s.rooftop_cooling?.mode || 'AUTO')} (${esc(s.rooftop_cooling?.reason || 'idle')})</td>
                <td data-label="Command">
                  <div class="row" style="margin-top:0">
                    <button type="button" class="${s.rooftop_cooling?.mode !== 'MANUAL' ? 'act' : ''}" data-rooftop-cmd="AUTO" ${disabled}>AUTO</button>
                    <button type="button" class="${s.rooftop_cooling?.mode === 'MANUAL' && s.rooftop_cooling?.on ? 'okb' : 'pri'}" data-rooftop-cmd="ON" ${disabled}>ON</button>
                    <button type="button" class="${s.rooftop_cooling?.mode === 'MANUAL' && !s.rooftop_cooling?.on ? 'dng' : ''}" data-rooftop-cmd="OFF" ${disabled}>OFF</button>
                  </div>
                </td>
              </tr>
              ${gpRows}
              <tr>
                <td data-label="Bit" class="mono">DIN 0–1 · F16/F17</td><td data-label="Channel"><b>Power Detect Inputs</b> (<code>eb_sense, gen_sense</code>)</td>
                <td data-label="Relay State"><span class="badge ${pwrFbR.fault ? 'sw-fault' : (pwrFbR.ebAvail ? 'sw-on' : 'warn')}">${power.enabled ? esc(pwrFbR.source) : 'NOT IN MAP'}</span></td>
                <td data-label="Owner / Mode" class="mono">${power.enabled ? `EB:${pwrFbR.ebAvail ? 'AVAIL' : 'LOST'} · GEN:${pwrFbR.genAvail ? 'AVAIL' : 'OFF'}` : 'Input Detect Only'}</td>
                <td data-label="Command"><span class="badge sw-disabled">Input-only detect</span></td>
              </tr>
              <tr>
                <td data-label="Bit" class="mono">DIN 2–4 · E18..D19</td><td data-label="Channel"><b>Safety Inputs</b> (<code>sump_float, estop_sense, heater_ok</code>)</td>
                <td data-label="Relay State"><span class="badge ${s.estop?.tripped ? 'sw-fault' : 'sw-on'}">${s.estop?.tripped ? 'ESTOP OPEN' : 'OK'}</span></td>
                <td data-label="Owner / Mode" class="mono">K14 E-Stop:${s.estop?.ok !== false ? 'OK' : 'OPEN'} · J14 Override:${s.override ? 'ON' : 'OFF'}</td>
                <td data-label="Command"><span class="badge sw-disabled">Hardwired interlock</span></td>
              </tr>
              <tr>
                <td data-label="Bit" class="mono">I2C0 · L16/L17</td><td data-label="Channel"><b>SHT30 Middle Sensor</b> (<code>/dev/i2c-0 @ 0x44</code>)</td>
                <td data-label="Relay State"><span class="badge ${shtGpio.valid ? 'sw-on' : (shtGpio.installed === false ? 'sw-disabled' : 'sw-off')}">${shtGpio.installed === false ? 'N/I' : (shtGpio.valid ? `${esc(fmtTemp(shtGpio.temp))} · ${shtGpio.rh != null ? esc(shtGpio.rh) + '%RH' : '—'}` : esc(shtGpio.comm_status || 'WAIT'))}</span></td>
                <td data-label="Owner / Mode" class="mono">D24 SCL / D25 SDA · Bank 35</td>
                <td data-label="Command"><button type="button" data-jump-tab="climate">Open Sensors</button></td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>

      <div class="card">
        <h3>Active Safety Output Masks (${masks.length})</h3>
        ${masks.length ? masks.map((m) => `<div class="interlock-row"><span class="mono">${esc(m.output)}</span><span class="warn">${esc(m.reason)}</span></div>`).join('') : '<div class="mut">No output masks active.</div>'}
      </div>
    `;
  }

  function renderFarm() {
    if (!draftSettings || !draftProfile) return '<div class="card"><h3>Loading farm profile…</h3></div>';
    const s = draftSettings;
    const p = draftProfile;
    const catDiffs = computeCategoryDiffs();
    const ageCalculated = computeAgeDays(s.flock_start_date);
    const sLbls = (p.sensor_labels || []).map((lbl, idx) => `
      <div class="${fCls(`p.sensor_labels.${idx}`)}" data-fpath="p.sensor_labels.${idx}">
        <label>Sensor Zone ${idx + 1} Label</label>
        <input type="text" data-slabel="${idx}" maxlength="31" value="${esc(lbl)}">
        ${fErrHtml(`p.sensor_labels.${idx}`)}
      </div>
    `).join('');

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Farm &amp; House Profile${simTag()}</div>
          <div class="mut">Live Age: <b>${getLiveAgeDays() != null ? `${getLiveAgeDays()} days` : 'Not set'}</b> · Stored offline in <code>hmi_profile.json</code> &amp; <code>settings.json</code></div>
        </div>
      </div>
      ${valErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <section class="card sec-card">
        <div class="sec-head"><h2>House, Flock &amp; Units</h2><span class="mut">Category A &amp; Zone Labels</span></div>
        <div class="form-grid">
          ${fieldText('p.farm_name', 'Farm name', p.farm_name, 63, 'Displayed in HMI header')}
          ${fieldText('p.house_name', 'Poultry house name', p.house_name, 63, 'Identifier for this house')}
          ${fieldNum('p.bird_count', 'Number of birds', p.bird_count, 0, 1000000, 1, '0 .. 1,000,000')}
          ${fieldText('p.house_dimensions', 'House dimensions', p.house_dimensions, 47, 'e.g. 120m x 14m x 3.2m')}
          <div class="${fCls('s.flock_start_date')}" data-fpath="s.flock_start_date">
            <label>Flock start date</label>
            <div class="row" style="margin-top:0; flex-wrap:nowrap">
              <input type="date" data-bind="s.flock_start_date" value="${esc(s.flock_start_date || '')}">
              <button type="button" id="clearFlockDateBtn">Clear</button>
            </div>
            ${fErrHtml('s.flock_start_date')}
            <small>Calculated Bird Age: <b>${ageCalculated != null ? `${ageCalculated} days` : 'Not set'}</b></small>
          </div>
          <div class="fld">
            <label>Set Flock Start from Bird Age (days)</label>
            <div class="row" style="margin-top:0; flex-wrap:nowrap">
              <input type="number" id="ageDaysHelper" min="0" max="3650" step="1" value="${ageCalculated != null ? ageCalculated : ''}" placeholder="e.g. 14">
              <button type="button" id="applyAgeDaysBtn">Apply</button>
            </div>
          </div>
          <div class="fld">
            <label>Production phase</label>
            <select data-bind="p.production_phase">
              <option value="brooding" ${p.production_phase === 'brooding' ? 'selected' : ''}>Brooding</option>
              <option value="growing" ${p.production_phase === 'growing' ? 'selected' : ''}>Growing</option>
              <option value="finisher" ${p.production_phase === 'finisher' ? 'selected' : ''}>Finisher</option>
              <option value="layer" ${p.production_phase === 'layer' ? 'selected' : ''}>Layer</option>
              <option value="breeder" ${p.production_phase === 'breeder' ? 'selected' : ''}>Breeder</option>
            </select>
          </div>
          <div class="fld">
            <label>Temperature unit</label>
            <select data-bind="p.temp_unit">
              <option value="C" ${p.temp_unit === 'C' ? 'selected' : ''}>°C (Celsius)</option>
              <option value="F" ${p.temp_unit === 'F' ? 'selected' : ''}>°F (Fahrenheit)</option>
            </select>
          </div>
          ${sLbls}
          <div class="fld">
            <label>Site / Operator Notes</label>
            <textarea data-bind="p.notes" rows="2" maxlength="255">${esc(p.notes || '')}</textarea>
          </div>
        </div>
      </section>

      ${renderSaveBarHtml(s, p, catDiffs)}
    `;
  }

  /* ---- Settings Helpers with Field-Level Error Highlighting ---- */
  function fErrHtml(path) {
    return valFieldErrors[path] ? `<span class="fld-err">${esc(valFieldErrors[path])}</span>` : '';
  }
  function fCls(path) {
    return valFieldErrors[path] ? 'fld invalid' : 'fld';
  }
  function fieldNum(path, label, val, min, max, step, hint, slider = false, unitTxt = '') {
    const u = unitTxt || (/^\s*[^\s]+\s+\(([^)]+)\)/.exec(label)?.[1]) || (/(\%RH|s|ms|kg|days|fans)\b/i.exec(hint || label)?.[1]) || '';
    return `
      <div class="${fCls(path)}" data-fpath="${esc(path)}">
        <div class="fld-label-row">
          <label>${esc(label)}</label>
          <span class="fld-cur" data-cur="${esc(path)}">${esc(val)}${u ? ' ' + esc(u) : ''}</span>
          ${aboutBtn(path, label, u)}
        </div>
        ${slider ? `<input type="range" data-range="${esc(path)}" min="${min}" max="${max}" step="${step}" value="${esc(val)}">` : ''}
        <input type="number" data-bind="${esc(path)}" min="${min}" max="${max}" step="${step}" value="${esc(val)}">
        ${fErrHtml(path)}
        ${hint ? `<small>${esc(hint)}</small>` : ''}
      </div>
    `;
  }
  function fieldTemp(path, label, cVal, minC, maxC, hint, slider = false) {
    const dv = cToDisp(cVal);
    const dMin = cToDisp(minC);
    const dMax = cToDisp(maxC);
    return `
      <div class="${fCls(path)}" data-fpath="${esc(path)}">
        <div class="fld-label-row">
          <label>${esc(label)} (${uLabel()})</label>
          <span class="fld-cur" data-cur="${esc(path)}">${esc(dv)} ${uLabel()}</span>
          ${aboutBtn(path, label, uLabel())}
        </div>
        ${slider ? `<input type="range" data-trange="${esc(path)}" min="${dMin}" max="${dMax}" step="0.1" value="${esc(dv)}">` : ''}
        <input type="number" data-tbind="${esc(path)}" min="${dMin}" max="${dMax}" step="0.1" value="${esc(dv)}">
        ${fErrHtml(path)}
        ${hint ? `<small>${esc(hint)}</small>` : ''}
      </div>
    `;
  }
  function fieldDelta(path, label, dcVal, minDC, maxDC, hint) {
    const dv = dToDisp(dcVal);
    const dMin = dToDisp(minDC);
    const dMax = dToDisp(maxDC);
    return `
      <div class="${fCls(path)}" data-fpath="${esc(path)}">
        <div class="fld-label-row">
          <label>${esc(label)} (${uLabel()})</label>
          <span class="fld-cur" data-cur="${esc(path)}">${esc(dv)} ${uLabel()}</span>
          ${aboutBtn(path, label, uLabel() + ' diff')}
        </div>
        <input type="number" data-dbind="${esc(path)}" min="${dMin}" max="${dMax}" step="0.1" value="${esc(dv)}">
        ${fErrHtml(path)}
        ${hint ? `<small>${esc(hint)}</small>` : ''}
      </div>
    `;
  }
  function fieldText(path, label, val, maxLen, hint) {
    return `
      <div class="${fCls(path)}" data-fpath="${esc(path)}">
        <div class="fld-label-row">
          <label>${esc(label)}</label>
          ${aboutBtn(path, label, 'Text')}
        </div>
        <input type="text" data-bind="${esc(path)}" maxlength="${maxLen}" value="${esc(val ?? '')}">
        ${fErrHtml(path)}
        ${hint ? `<small>${esc(hint)}</small>` : ''}
      </div>
    `;
  }
  function fieldBool(path, label, checked, hint) {
    return `
      <div class="fld">
        <div class="fld-label-row">
          <span class="fld-cur" data-cur="${esc(path)}">${checked ? 'ON' : 'OFF'}</span>
          ${aboutBtn(path, label, 'ON / OFF')}
        </div>
        <label class="chk">
          <input type="checkbox" data-bind="${esc(path)}" ${checked ? 'checked' : ''}>
          <span>${esc(label)}</span>
        </label>
        ${hint ? `<small class="mut">${esc(hint)}</small>` : ''}
      </div>
    `;
  }

  function showCat(cat) { return activeCat === 'all' || activeCat === cat; }

  function renderSettings() {
    if (!draftSettings || !draftProfile) {
      return '<div class="card"><h3>Loading settings…</h3></div>';
    }
    if (draftSettings.uninitialized) return uninitCloudNotice('Settings & Configuration');
    const s = draftSettings;
    const p = draftProfile;
    const catDiffs = computeCategoryDiffs();
    const cats = [
      ['all', 'All'], ['A', 'A. Farm'], ['B', 'B. Temp'], ['C', 'C. Humidity'],
      ['D', 'D. Fans (16)'], ['E', 'E. Cooling Pad'], ['F', 'F. Heater'],
      ['G', 'G. Lighting'], ['H', 'H. Feeders (6)'], ['I', 'I. Alarms'],
      ['J', 'J. Sensors (4)'], ['K', 'K. System & Backup'], ['GP', 'L. General Purpose (5)']
    ];
    const ageCalculated = computeAgeDays(s.flock_start_date);
    const catBar = `<div class="cat-bar">${cats.map(([id, lbl]) => {
      const isDirtyCat = id === 'all' ? Object.keys(catDiffs).length > 0 : !!catDiffs[id];
      return `<button type="button" class="cat-pill ${activeCat === id ? 'on' : ''} ${isDirtyCat ? 'dirty' : ''}" data-cat="${id}">${esc(lbl)}</button>`;
    }).join('')}</div>`;

    const errBox = valErrors.length ? `
      <div class="err-box">
        <b>Fix validation errors before saving:</b>
        <ul style="margin:6px 0 0 18px; padding:0">${valErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul>
      </div>` : '';

    const drawerOpen = (activeCat !== 'all' || moreSettingsOpen || valErrors.length > 0) ? 'open' : '';

    let html = `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Shed Settings &amp; More Settings${simTag()}</div>
          <div class="mut">Daily basics are right here. Tap <b>More Settings</b> below for all advanced Categories A–K or tap ⓘ next to any setting to learn what it does.</div>
        </div>
      </div>
      ${errBox}
      <section class="card sec-card">
        <div class="sec-head"><h2>Everyday Farm Basics (Always Visible)</h2><span class="mut">Most commonly changed settings</span></div>
        <div class="form-grid">
          ${fieldText('p.farm_name', 'Farm name', p.farm_name, 63, 'Shown at top of screen')}
          ${fieldText('p.house_name', 'Shed / House name', p.house_name, 63, 'Shed identifier')}
          ${fieldNum('p.bird_count', 'Number of birds', p.bird_count, 0, 1000000, 1, 'Total birds inside shed', false, 'birds')}
          <div class="${fCls('s.flock_start_date')}" data-fpath="s.flock_start_date">
            <div class="fld-label-row"><label>Flock start date</label>${aboutBtn('s.flock_start_date', 'Flock Start Date', 'YYYY-MM-DD')}</div>
            <div class="row" style="margin-top:0; flex-wrap:nowrap">
              <input type="date" data-bind="s.flock_start_date" value="${esc(s.flock_start_date || '')}">
              <button type="button" class="clear-flock-date-btn">Clear</button>
            </div>
            ${fErrHtml('s.flock_start_date')}
            <small>Bird Age: <b>${ageCalculated != null ? `${ageCalculated} days` : 'Not set'}</b></small>
          </div>
          ${fieldTemp('s.target_c', 'Target Shed Temperature', s.target_c, 10, 45, 'Daily comfort target', true)}
          ${fieldBool('s.pad_enable', 'Cooling Pad Enabled', s.pad_enable, 'Water wall cooling permission')}
          ${fieldBool('s.heater_enable', 'Shed Heater Enabled', s.heater_enable, 'Brooder heating permission')}
        </div>
      </section>

      <details id="moreSettingsDrawer" class="more-settings" ${drawerOpen}>
        <summary>
          <span>More Settings — Advanced Controls, Equipment Setup, Calibration &amp; Backups (Categories A–K)</span>
          <span class="badge info">${drawerOpen ? 'Expanded' : 'Hidden by Default · Tap to Open'}</span>
        </summary>
        ${catBar}
    `;

    if (showCat('A')) {
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>A. Farm Configuration</h2><span class="mut">Persistent local profile &amp; flock date</span></div>
          <div class="form-grid">
            ${fieldText('p.farm_name', 'Farm name', p.farm_name, 63, 'Displayed in HMI header')}
            ${fieldText('p.house_name', 'Poultry house name', p.house_name, 63, 'Identifier for this house')}
            ${fieldNum('p.bird_count', 'Number of birds', p.bird_count, 0, 1000000, 1, '0 .. 1,000,000', false, 'birds')}
            ${fieldText('p.house_dimensions', 'House dimensions', p.house_dimensions, 47, 'e.g. 120m x 14m x 3.2m')}
            <div class="${fCls('s.flock_start_date')}" data-fpath="s.flock_start_date">
              <div class="fld-label-row"><label>Flock start date</label>${aboutBtn('s.flock_start_date', 'Flock Start Date', 'YYYY-MM-DD')}</div>
              <div class="row" style="margin-top:0; flex-wrap:nowrap">
                <input type="date" data-bind="s.flock_start_date" value="${esc(s.flock_start_date || '')}">
                <button type="button" class="clear-flock-date-btn">Clear</button>
              </div>
              ${fErrHtml('s.flock_start_date')}
              <small>Calculated Bird Age: <b>${ageCalculated != null ? `${ageCalculated} days` : 'Not set'}</b></small>
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Set Flock Start from Bird Age (days)</label>${aboutBtn('s.flock_start_date', 'Set Flock Start from Bird Age', 'Days')}</div>
              <div class="row" style="margin-top:0; flex-wrap:nowrap">
                <input type="number" id="ageDaysHelper" min="0" max="3650" step="1" value="${ageCalculated != null ? ageCalculated : ''}" placeholder="e.g. 14">
                <button type="button" id="applyAgeDaysBtn">Apply</button>
              </div>
              <small>Updates Flock start date automatically using today's date</small>
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Current production phase</label>${aboutBtn('p.production_phase', 'Current Growth Phase', 'Stage')}</div>
              <select data-bind="p.production_phase">
                <option value="brooding" ${p.production_phase === 'brooding' ? 'selected' : ''}>Brooding</option>
                <option value="growing" ${p.production_phase === 'growing' ? 'selected' : ''}>Growing</option>
                <option value="finisher" ${p.production_phase === 'finisher' ? 'selected' : ''}>Finisher</option>
                <option value="layer" ${p.production_phase === 'layer' ? 'selected' : ''}>Layer</option>
                <option value="breeder" ${p.production_phase === 'breeder' ? 'selected' : ''}>Breeder</option>
              </select>
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Temperature display unit</label>${aboutBtn('p.temp_unit', 'Temperature Unit', '°C or °F')}</div>
              <select data-bind="p.temp_unit">
                <option value="C" ${p.temp_unit === 'C' ? 'selected' : ''}>°C (Celsius — canonical board unit)</option>
                <option value="F" ${p.temp_unit === 'F' ? 'selected' : ''}>°F (Fahrenheit — auto converted)</option>
              </select>
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Humidity unit</label>${aboutBtn('p.humidity_unit', 'Humidity Unit', '%RH')}</div>
              <select data-bind="p.humidity_unit">
                <option value="%RH" selected>%RH (Relative Humidity %)</option>
              </select>
            </div>
          </div>
        </section>
      `;
    }

    if (showCat('B')) {
      const curveRows = (s.curve || []).map((pt, idx) => `
        <div class="tbl-row">
          <div class="${fCls('s.curve')}" data-fpath="s.curve"><div class="fld-label-row"><label>Age (days)</label>${aboutBtn('s.use_age_curve', 'Age Curve Day', 'Days')}</div><input type="number" data-curve-day="${idx}" min="0" max="120" step="1" value="${esc(pt.age_days)}"></div>
          <div class="${fCls('s.curve')}" data-fpath="s.curve"><div class="fld-label-row"><label>Target (${uLabel()})</label>${aboutBtn('s.target_c', 'Age Target Temperature', uLabel())}</div><input type="number" data-curve-temp="${idx}" min="${cToDisp(10)}" max="${cToDisp(45)}" step="0.1" value="${esc(cToDisp(pt.target_c))}"></div>
          <div><button type="button" class="dng" data-del-curve="${idx}">Remove</button></div>
        </div>
      `).join('');
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>B. Temperature &amp; Age Curve Configuration</h2><span class="mut">Control setpoints, staging &amp; cycle timing</span></div>
          <div class="form-grid">
            ${fieldTemp('s.target_c', 'Target temperature', s.target_c, 10, 45, 'Range 10..45 °C (manual baseline)', true)}
            ${fieldTemp('s.critical_c', 'Critical high temperature', s.critical_c, 15, 60, 'Must exceed Target temp (critical alarm)', true)}
            ${fieldDelta('s.critical_hyst_c', 'Critical alarm hysteresis', s.critical_hyst_c, 0, 10, '0..10 °C')}
            ${fieldDelta('s.temp_step_c', 'Fan stage step', s.temp_step_c, 0.1, 10, '°C rise per additional temp fan stage')}
            ${fieldDelta('s.temp_hyst_c', 'Fan stage hysteresis', s.temp_hyst_c, 0, 10, '0..10 °C deadband before staging off')}
            ${fieldNum('s.temp_min_on_s', 'Temp fan min ON (s)', s.temp_min_on_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.temp_min_off_s', 'Temp fan min OFF (s)', s.temp_min_off_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.temp_start_delay_s', 'Stage start delay (s)', s.temp_start_delay_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.temp_rotate_s', 'Fan rotation interval (s)', s.temp_rotate_s, 0, 604800, 60, '0 = disabled; up to 604800 s')}
            ${fieldBool('s.temp_rotate', 'Rotate temp fans evenly', s.temp_rotate, 'Balances wear across temp fans')}
            ${fieldNum('s.cycle_on_s', 'Minimum ventilation cycle ON (s)', s.cycle_on_s, 1, 604800, 1, '1..604800 s')}
            ${fieldNum('s.cycle_off_s', 'Minimum ventilation cycle OFF (s)', s.cycle_off_s, 0, 604800, 1, '0..604800 s')}
            ${fieldDelta('s.cycle_hot_above_c', 'Cycle override above target', s.cycle_hot_above_c, 0.1, 20, '°C above target to force cycle fans hot')}
            ${fieldDelta('s.cycle_hot_hyst_c', 'Cycle hot hysteresis', s.cycle_hot_hyst_c, 0, 10, '0..10 °C')}
            ${fieldNum('s.cycle_hot_fans', 'Extra cycle hot fans', s.cycle_hot_fans, 0, s.fan_count || 16, 1, `0..${s.fan_count || 16}`)}
            ${fieldBool('s.use_age_curve', 'Enable Temperature Age Curve', s.use_age_curve, 'Interpolates Target temp from bird age')}
          </div>
          <div style="margin-top:10px">
            <div class="row" style="justify-content:space-between">
              <b>Age Curve Points (${(s.curve || []).length}/8)</b>
              <button type="button" id="addCurveBtn" ${(s.curve || []).length >= 8 ? 'disabled' : ''}>+ Add Age Point</button>
            </div>
            ${fErrHtml('s.curve')}
            <div style="margin-top:8px">${curveRows || '<div class="mut">No curve points configured.</div>'}</div>
          </div>
          <div class="note-box">
            <b>Firmware Scope Note:</b> Lower safety temp threshold is configured in <b>J. Sensors (Safe Min Temp)</b> and low-temp heating threshold in <b>F. Heater (ON below target)</b>. Night-offset time windows are not implemented in firmware schema v2.
          </div>
        </section>
      `;
    }

    if (showCat('C')) {
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>C. Humidity Configuration</h2><span class="mut">RH ventilation shift &amp; pad protection</span></div>
          <div class="form-grid">
            ${fieldBool('s.rh_enable', 'Enable High-RH target shift', s.rh_enable, 'Lowers effective temp target when RH exceeds High setpoint')}
            ${fieldNum('s.rh_high_pct', 'High humidity threshold (%RH)', s.rh_high_pct, 0, 100, 0.5, '0..100 %RH', true)}
            ${fieldNum('s.rh_hyst_pct', 'RH hysteresis (%RH)', s.rh_hyst_pct, 0, 50, 0.5, '0..50 %RH')}
            ${fieldDelta('s.rh_target_shift_c', 'RH target shift reduction', s.rh_target_shift_c, 0, 10, '°C reduction when RH high')}
            ${fieldBool('s.pad_rh_block_enable', 'Block cooling pad on high RH', s.pad_rh_block_enable, 'Prevents saturation during humid weather')}
            ${fieldNum('s.pad_rh_block_pct', 'Pad RH block threshold (%RH)', s.pad_rh_block_pct, 0, 100, 0.5, '0..100 %RH', true)}
            ${fieldBool('s.pad_dry_enable', 'Enable low-RH pad dry cycle', s.pad_dry_enable, 'Keep dry OFF > dry ON')}
            ${fieldNum('s.pad_dry_rh_on_pct', 'Pad dry RH ON (%RH)', s.pad_dry_rh_on_pct, 0, 100, 0.5, 'Start below this RH')}
            ${fieldNum('s.pad_dry_rh_off_pct', 'Pad dry RH OFF (%RH)', s.pad_dry_rh_off_pct, 0, 100, 0.5, 'Must be > Pad dry RH ON')}
          </div>
          <div class="note-box">
            <b>Firmware Scope Note:</b> High/low humidity alarm notifications derive from <code>rh_high_pct</code> and <code>pad_dry_rh_on_pct</code>; firmware schema v2 has no standalone RH alarm relay limit outside those bounds.
          </div>
        </section>
      `;
    }

    if (showCat('D')) {
      const fanRows = (s.fans || []).map((f, idx) => `
        <div class="card">
          <div class="row" style="margin-top:0; justify-content:space-between">
            <b>Fan ${f.id}</b>
            <label class="chk" style="min-height:34px; padding:4px 8px">
              <input type="checkbox" data-fan-cfg="installed" data-idx="${idx}" ${f.installed ? 'checked' : ''}>
              <span>Installed</span>
            </label>
          </div>
          <div class="form-grid" style="margin-top:8px">
            <div class="${fCls(`p.fan_names.${idx}`)}" data-fpath="p.fan_names.${idx}">
              <div class="fld-label-row"><label>Display Name</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Display Name`, 'Text')}</div>
              <input type="text" data-fan-name="${idx}" maxlength="31" value="${esc(p.fan_names[idx] || `Fan ${f.id}`)}">
              ${fErrHtml(`p.fan_names.${idx}`)}
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Role</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Role`, 'TEMP / CYCLE')}</div>
              <select data-fan-cfg="role" data-idx="${idx}">
                <option value="TEMP" ${f.role === 'TEMP' ? 'selected' : ''}>TEMP (Staging)</option>
                <option value="CYCLE" ${f.role === 'CYCLE' ? 'selected' : ''}>CYCLE (Min Vent)</option>
              </select>
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Mode</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Mode`, 'AUTO / MANUAL')}</div>
              <select data-fan-cfg="mode" data-idx="${idx}">
                <option value="AUTO" ${f.mode === 'AUTO' ? 'selected' : ''}>AUTO</option>
                <option value="MANUAL_ON" ${f.mode === 'MANUAL_ON' ? 'selected' : ''}>MANUAL_ON</option>
                <option value="MANUAL_OFF" ${f.mode === 'MANUAL_OFF' ? 'selected' : ''}>MANUAL_OFF</option>
              </select>
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Group (0..4)</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Group`, 'Group 0..4')}</div>
              <input type="number" data-fan-cfg="group" data-idx="${idx}" min="0" max="4" step="1" value="${esc(f.group)}">
            </div>
            <div class="fld">
              <div class="fld-label-row"><label>Offset (${uLabel()}) [Reserved]</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Offset`, uLabel())}</div>
              <input type="number" data-fan-off="${idx}" min="${dToDisp(-5)}" max="${dToDisp(5)}" step="0.1" value="${esc(dToDisp(f.offset_c))}">
            </div>
          </div>
        </div>
      `).join('');

      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>D. Fans Configuration (16)</h2><span class="mut">Count, roles, stagger &amp; per-fan assignment</span></div>
          <div class="form-grid">
            ${fieldNum('s.fan_count', 'Configured Fan Count', s.fan_count, 1, 16, 1, '1..16 channels (drafts preserved)')}
            <div class="fld">
              <div class="fld-label-row"><label>Default Fan Strategy</label>${aboutBtn('s.fan_mode', 'Main Fan Control Mode', 'Mode')}</div>
              <select data-bind="s.fan_mode">
                <option value="temp" ${s.fan_mode === 'temp' ? 'selected' : ''}>Temperature Staging</option>
                <option value="cycle" ${s.fan_mode === 'cycle' ? 'selected' : ''}>Cycle Ventilation</option>
              </select>
            </div>
            ${fieldNum('s.cycle_stagger_s', 'Fan start stagger delay (s)', s.cycle_stagger_s, 0, 600, 1, '0..600 s between starts')}
          </div>
          ${fErrHtml('s.fans')}
          <div class="note-box">
            <b>Firmware Note:</b> At least 1 fan must remain Installed. Draft slots 1–16 are preserved in memory if you adjust fan count before saving. Per-fan <code>offset_c</code> (-5..+5 °C) is stored cleanly in <code>settings.json</code> and reserved for future firmware staging shifts.
          </div>
          <div class="fan-grid-4x4" style="margin-top:10px">${fanRows}</div>
        </section>
      `;
    }

    if (showCat('E')) {
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>E. Cooling Pad Configuration</h2><span class="mut">Evaporative pump control &amp; airflow interlocks</span></div>
          <div class="form-grid">
            ${fieldBool('s.pad_enable', 'Enable Cooling Pad', s.pad_enable, 'Master cooling pad enable')}
            ${fieldBool('s.pad_hot_enable', 'Enable relative above-target trigger', s.pad_hot_enable, 'Start pad relative to target temp')}
            ${fieldDelta('s.pad_hot_above_c', 'Start above target', s.pad_hot_above_c, 0, 20, '0..20 °C above target')}
            ${fieldDelta('s.pad_hot_hyst_c', 'Stop hysteresis', s.pad_hot_hyst_c, 0, 10, '0..10 °C')}
            ${fieldBool('s.pad_abs_temp_enable', 'Enable absolute temp trigger', s.pad_abs_temp_enable, 'Start pad at fixed max temp')}
            ${fieldTemp('s.pad_temp_limit_c', 'Absolute pad temp limit', s.pad_temp_limit_c, 0, 60, '0..60 °C')}
            ${fieldNum('s.pad_min_fans', 'Min active fans interlock', s.pad_min_fans, 0, s.fan_count || 16, 1, `0..${s.fan_count || 16}`)}
            ${fieldNum('s.pad_airflow_delay_s', 'Airflow delay before pump (s)', s.pad_airflow_delay_s, 0, 600, 1, '0..600 s')}
            ${fieldTemp('s.pad_dry_min_temp_c', 'Dry-run min house temp', s.pad_dry_min_temp_c, 0, 50, '0..50 °C')}
            ${fieldNum('s.pad_pulse_on_s', 'Pulse ON duration (s)', s.pad_pulse_on_s, 0, 3600, 1, '0 = continuous')}
            ${fieldNum('s.pad_pulse_off_s', 'Pulse OFF duration (s)', s.pad_pulse_off_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.sump_debounce_s', 'Sump float debounce (s)', s.sump_debounce_s, 0, 600, 1, '0..600 s')}
            ${fieldBool('s.fogger_enable', 'Enable Independent Fogger', s.fogger_enable, 'Interior mist cooling')}
            ${fieldDelta('s.fogger_on_above_c', 'Fogger ON above target', s.fogger_on_above_c, 0, 20, '0..20 °C above target')}
            ${fieldDelta('s.fogger_hyst_c', 'Fogger hysteresis', s.fogger_hyst_c, 0, 10, '0..10 °C')}
            ${fieldBool('s.fogger_rh_block_enable', 'Block fogger on high RH', s.fogger_rh_block_enable, 'Safety stop on high humidity')}
            ${fieldNum('s.fogger_rh_block_pct', 'Fogger RH block (%RH)', s.fogger_rh_block_pct, 0, 100, 0.5, '0..100 %RH')}
            ${fieldNum('s.fogger_pulse_on_s', 'Fogger pulse ON (s)', s.fogger_pulse_on_s, 0, 3600, 1, '0 = nonstop')}
            ${fieldNum('s.fogger_pulse_off_s', 'Fogger pulse OFF (s)', s.fogger_pulse_off_s, 0, 3600, 1, '0..3600 s')}
            ${fieldBool('s.rooftop_enable', 'Enable Rooftop Cooling', s.rooftop_enable, 'Exterior roof sprinkler/cooler')}
            ${fieldDelta('s.rooftop_on_above_c', 'Rooftop ON above target', s.rooftop_on_above_c, 0, 20, '0..20 °C above target')}
            ${fieldDelta('s.rooftop_hyst_c', 'Rooftop hysteresis', s.rooftop_hyst_c, 0, 10, '0..10 °C')}
            ${fieldNum('s.rooftop_min_on_s', 'Rooftop min ON (s)', s.rooftop_min_on_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.rooftop_min_off_s', 'Rooftop min OFF (s)', s.rooftop_min_off_s, 0, 3600, 1, '0..3600 s')}
          </div>
        </section>
      `;
    }

    if (showCat('F')) {
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>F. Heater Configuration</h2><span class="mut">Interlocked against cooling pad &amp; sensor faults</span></div>
          <div class="form-grid">
            ${fieldBool('s.heater_enable', 'Enable Heater Control', s.heater_enable, 'Interlocked in hardware/firmware')}
            ${fieldDelta('s.heater_on_below_c', 'Turn ON below target by', s.heater_on_below_c, 0.1, 20, 'e.g. 5.0 -> ON at Target - 5.0')}
            ${fieldDelta('s.heater_off_below_c', 'Turn OFF below target by', s.heater_off_below_c, -5, 20, 'Must be < ON offset (e.g. 2.0 -> OFF at Target - 2.0)')}
            ${fieldNum('s.heater_min_on_s', 'Min ON time (s)', s.heater_min_on_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.heater_min_off_s', 'Min OFF time (s)', s.heater_min_off_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.heater_max_on_s', 'Max continuous run (s)', s.heater_max_on_s, 0, 86400, 10, '0 = unlimited; max 86400 s')}
            ${fieldNum('s.heater_max_fans', 'Max fans allowed while heating', s.heater_max_fans, 0, s.fan_count || 16, 1, `0..${s.fan_count || 16}`)}
          </div>
        </section>
      `;
    }

    if (showCat('G')) {
      const winRows = (s.lights || []).map((w, idx) => `
        <div class="tbl-row">
          <div class="fld"><div class="fld-label-row"><label>Window ${idx + 1} ON</label>${aboutBtn('s.lights', 'Daily Light ON Time', 'HH:MM')}</div><input type="time" data-lwin-on="${idx}" value="${minToHHMM(w.on_min)}"></div>
          <div class="fld"><div class="fld-label-row"><label>Window ${idx + 1} OFF</label>${aboutBtn('s.lights', 'Daily Light OFF Time', 'HH:MM')}</div><input type="time" data-lwin-off="${idx}" value="${minToHHMM(w.off_min)}"></div>
          <div><button type="button" class="dng" data-del-lwin="${idx}">Remove</button></div>
        </div>
      `).join('');
      const progRows = (s.light_prog || []).map((pr, idx) => `
        <div class="tbl-row">
          <div class="${fCls('s.light_prog')}" data-fpath="s.light_prog"><div class="fld-label-row"><label>From Day</label>${aboutBtn('s.light_prog', 'Light Stage Start Day', 'Day')}</div><input type="number" data-lp-day="${idx}" min="0" max="120" step="1" value="${esc(pr.from_day)}"></div>
          <div class="fld"><div class="fld-label-row"><label>ON Time</label>${aboutBtn('s.light_prog', 'Stage Light ON Time', 'HH:MM')}</div><input type="time" data-lp-on="${idx}" value="${minToHHMM(pr.on_min)}"></div>
          <div class="fld"><div class="fld-label-row"><label>OFF Time</label>${aboutBtn('s.light_prog', 'Stage Light OFF Time', 'HH:MM')}</div><input type="time" data-lp-off="${idx}" value="${minToHHMM(pr.off_min)}"></div>
          <div><button type="button" class="dng" data-del-lp="${idx}">Remove</button></div>
        </div>
      `).join('');

      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>G. Lighting Configuration</h2><span class="mut">Daily schedule windows &amp; flock-age program</span></div>
          <div class="row" style="margin-top:0; justify-content:space-between">
            <div>
              <b>Daily Fixed Windows (${(s.lights || []).length}/2)</b>
              <div class="mut">Current live light mode: <code>${esc(state?.lights?.mode || 'AUTO')}</code> (toggle live mode in Overview)</div>
            </div>
            <button type="button" id="addLwinBtn" ${(s.lights || []).length >= 2 ? 'disabled' : ''}>+ Add Window</button>
          </div>
          <div style="margin-top:8px">${winRows || '<div class="mut">No fixed light windows set (lights stay off in AUTO unless program applies).</div>'}</div>
          <div class="row" style="margin-top:12px; justify-content:space-between">
            <b>Flock-Age Lighting Program (${(s.light_prog || []).length}/6)</b>
            <button type="button" id="addLpBtn" ${(s.light_prog || []).length >= 6 ? 'disabled' : ''}>+ Add Stage</button>
          </div>
          ${fErrHtml('s.light_prog')}
          <div style="margin-top:8px">${progRows || '<div class="mut">No flock-age lighting stages configured.</div>'}</div>
        </section>
      `;
    }

    if (showCat('H')) {
      const sFeeders = normFeedersCfg(s, p);
      const fRows = (p.feeders || []).map((f, idx) => {
        const inst = sFeeders[idx]?.installed !== false;
        return `
          <div class="card">
            <div class="row" style="margin-top:0; justify-content:space-between">
              <b>${idx === 0 ? 'Main Feeder' : `Feeder Line ${idx}`} (<code>${esc(FEEDER_IDS[idx])}</code>)</b>
              <label class="chk" style="min-height:34px; padding:4px 8px">
                <input type="checkbox" data-finst="${idx}" ${inst ? 'checked' : ''}>
                <span>${inst ? 'Installed' : 'Not Installed'}</span>
              </label>
            </div>
            <div class="form-grid" style="margin-top:8px">
              <div class="${fCls(`p.feeders.${idx}.name`)}" data-fpath="p.feeders.${idx}.name">
                <div class="fld-label-row"><label>Feeder Name</label>${aboutBtn(`p.feeders.${idx}`, `${f.name || 'Feeder'} Name`, 'Text')}</div>
                <input type="text" data-fprof="name" data-idx="${idx}" maxlength="31" value="${esc(f.name)}">
                ${fErrHtml(`p.feeders.${idx}.name`)}
              </div>
              <div class="fld"><div class="fld-label-row"><label>Hopper Capacity (kg)</label>${aboutBtn(`p.feeders.${idx}`, 'Hopper Size', 'kg')}</div><input type="number" data-fprof="capacity_kg" data-idx="${idx}" min="0" max="50000" step="1" value="${esc(f.capacity_kg)}"></div>
              <div class="fld"><div class="fld-label-row"><label>Operator Note</label>${aboutBtn(`p.feeders.${idx}`, 'Feeder Note', 'Text')}</div><input type="text" data-fprof="note" data-idx="${idx}" maxlength="63" value="${esc(f.note)}"></div>
            </div>
          </div>
        `;
      }).join('');

      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>H. Feeders Configuration (6 Manual Feeders)</h2><span class="mut">Installed / Not Installed &amp; Manual ON/OFF only</span></div>
          <div class="note-box" style="margin-top:0; margin-bottom:10px">
            <b>Feeder Installation &amp; Control:</b> Feeders operate in <b>Manual ON/OFF mode only</b> (no timers or schedules). Lines marked <b>Not Installed</b> are hidden from normal dashboard controls and reject <code>ON</code> commands.
          </div>
          <div class="form-grid">${fRows}</div>
        </section>
      `;
    }

    if (showCat('I')) {
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>I. Alarms &amp; Failback Configuration</h2><span class="mut">Thresholds, rate-of-rise &amp; local HMI alerts</span></div>
          <div class="form-grid">
            ${fieldBool('p.alarm_banner', 'Show top alarm banner in HMI', p.alarm_banner, 'Pinned banner whenever >=1 alarm is active')}
            ${fieldBool('p.alarm_sound', 'Play offline tone on new alarm', p.alarm_sound, 'Uses local WebAudio tone (no internet)')}
            ${fieldBool('p.alarm_auto_show', 'Switch to Alarms tab on new alarm', p.alarm_auto_show, 'Skipped if you have unsaved edits')}
            ${fieldBool('s.ff_enable', 'Enable fast temperature rise alarm', s.ff_enable, 'Rapid rise detection inside window')}
            ${fieldNum('s.ff_window_s', 'Fast rise window (s)', s.ff_window_s, 1, 7200, 10, '1..7200 s')}
            ${fieldDelta('s.ff_rise_c', 'Fast rise threshold', s.ff_rise_c, 0.1, 10, '0.1..10 °C')}
            ${fieldNum('s.fb_on_s', 'Sensor-loss failback fan ON (s)', s.fb_on_s, 1, 86400, 5, '1..86400 s')}
            ${fieldNum('s.fb_off_s', 'Sensor-loss failback fan OFF (s)', s.fb_off_s, 0, 86400, 5, '0..86400 s')}
          </div>
        </section>
      `;
    }

    if (showCat('J')) {
      s.sensors = normSensorsCfg(s);
      const sLbls = (s.sensors || []).map((sc, idx) => {
        const topName = ['RS485 1', 'RS485 2', 'RS485 3', 'IIC1'][idx] || sc.name;
        const lbl = p.sensor_labels?.[idx] ?? topName;
        return `
          <div class="card">
            <div class="row" style="margin-top:0;justify-content:space-between">
              <b>${esc(topName)} (<code>${esc(sc.id)}</code>)</b>
              <div style="display:flex;gap:8px">
                <label class="chk" style="min-height:32px;padding:3px 8px"><input type="checkbox" data-scfg-inst="${idx}" ${sc.installed ? 'checked' : ''}><span>${sc.installed ? 'Installed' : 'Not Installed'}</span></label>
                <label class="chk" style="min-height:32px;padding:3px 8px"><input type="checkbox" data-scfg-inc="${idx}" ${sc.include_in_avg && sc.installed ? 'checked' : ''} ${!sc.installed ? 'disabled' : ''}><span>Include Avg</span></label>
              </div>
            </div>
            <div class="form-grid" style="margin-top:8px">
              <div class="${fCls(`p.sensor_labels.${idx}`)}" data-fpath="p.sensor_labels.${idx}">
                <div class="fld-label-row"><label>Zone Label</label>${aboutBtn(`p.sensor_labels.${idx}`, `Sensor ${idx + 1} Zone Label`, 'Text')}</div>
                <input type="text" data-slabel="${idx}" maxlength="31" value="${esc(lbl)}">
                ${fErrHtml(`p.sensor_labels.${idx}`)}
              </div>
              ${idx === 3 ? `
              <div class="fld">
                <div class="fld-label-row"><label>I2C Bus / Address</label></div>
                <input type="text" readonly value="/dev/i2c-0 · 0x44 (68)">
              </div>
              ` : `
              <div class="${fCls(`s.sensors.${idx}.slave_addr`)}" data-fpath="s.sensors.${idx}.slave_addr">
                <div class="fld-label-row"><label>Modbus Slave Addr (1..247)</label>${aboutBtn('s.sensors', 'Unique RS485 Slave ID', '1..247')}</div>
                <input type="number" data-scfg-addr="${idx}" min="1" max="247" step="1" value="${esc(sc.slave_addr)}">
                ${fErrHtml(`s.sensors.${idx}.slave_addr`)}
              </div>
              `}
            </div>
          </div>
        `;
      }).join('');
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>J. Sensors &amp; Safety Bounds (3 RS485 + I2C SHT30)</h2><span class="mut">Installed, Averaging Inclusion &amp; Bus Addresses</span></div>
          <div class="form-grid">
            ${fieldTemp('s.safe_min_c', 'Safe Minimum Temp Limit', s.safe_min_c, -20, 50, 'Below this marks sensor fault / cold floor')}
            ${fieldTemp('s.safe_max_c', 'Safe Maximum Temp Limit', s.safe_max_c, 0, 80, 'Must exceed Safe Minimum Temp Limit')}
            ${fieldNum('s.sensor_lost_s', 'Sensor lost timeout (s)', s.sensor_lost_s, 1, 3600, 1, '1..3600 s before failback')}
            ${fieldNum('s.sensor_recover_s', 'Sensor recovery debounce (s)', s.sensor_recover_s, 0, 3600, 1, '0..3600 s')}
            ${fieldNum('s.sample_interval_s', 'Telemetry sample interval (s)', s.sample_interval_s, 1, 86400, 1, '1..86400 s')}
          </div>
          <div class="form-grid" style="margin-top:10px">${sLbls}</div>
          <div class="note-box">
            <b>RS485 Zoning &amp; Fault Policy:</b> Only <b>Installed</b> + <b>Included</b> sensors drive control averaging. Faulted sensors are never silently reused; if partial valid selected sensors remain, a <code>sensor_fault</code> warning is raised while control continues normally.
          </div>
        </section>
      `;
    }

    if (showCat('K')) {
      const bRows = backups.map((b) => `
        <div class="tbl-row" style="grid-template-columns: 1fr auto">
          <div>
            <b>${esc(b.label)}</b> <span class="mut">(<code>${esc(b.id)}</code>)</span>
            <div class="mut">${fmtTs(b.created_at)} · ${esc(b.bytes)} bytes</div>
          </div>
          <button type="button" data-restore-id="${esc(b.id)}">Restore</button>
        </div>
      `).join('') || '<div class="mut">No HMI configuration backups saved yet on board.</div>';

      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>K. System, Clock &amp; Offline Backup / Restore</h2><span class="mut">100% local MYIR board storage</span></div>
          <div class="form-grid">
            ${fieldNum('s.manual_default_s', 'Default manual override duration (s)', s.manual_default_s, 10, 86400, 60, '10..86400 s')}
            ${fieldNum('s.manual_max_s', 'Maximum manual override duration (s)', s.manual_max_s, 60, 86400, 60, '60..86400 s')}
            ${fieldNum('s.retention_days', 'Log retention (days)', s.retention_days, 1, 3650, 1, '1..3650 days')}
            ${fieldNum('p.hmi_refresh_ms', 'HMI telemetry poll interval (ms)', p.hmi_refresh_ms, 1000, 30000, 250, '1000..30000 ms')}
            <div class="fld">
              <div class="fld-label-row"><label>Site / Operator Notes</label>${aboutBtn('p.notes', 'Site / Operator Notes', 'Text')}</div>
              <textarea data-bind="p.notes" rows="2" maxlength="255">${esc(p.notes || '')}</textarea>
            </div>
          </div>

          <div class="card" style="margin-top:10px; background:var(--soft)">
            <b>Board Clock &amp; Firmware Policy</b>
            <div class="mut">Current Board Time: <b>${state?.ts_ist ? `${esc(state.ts_ist)} IST` : fmtTs(state?.ts)}</b> · Storage: <code>${esc(ADAPTER.getUiCopy().storagePath)}</code></div>
            <div class="mut">Simulation Safety Notice: <code>sync_clock</code> OS clock changes are blocked in <code>--sim</code> mode, and timezone (IST +05:30) is read from daemon startup config.</div>
          </div>

          <div class="card" style="margin-top:10px">
            <b>Export / Import / On-Board Backup &amp; Reset</b>
            ${!ADAPTER.caps.supportsBackups ? ADAPTER.getUiCopy().backupNote : ''}
            <div class="row">
              <button type="button" class="pri" id="createBackupBtn" ${ADAPTER.caps.supportsBackups ? '' : 'disabled'}>Create Board Backup</button>
              <button type="button" id="exportCfgBtn">Export Config (.json)</button>
              <label class="cat-pill" style="cursor:pointer; display:inline-flex; align-items:center${ADAPTER.caps.supportsImportReset ? '' : '; opacity:0.5; pointer-events:none'}">
                Import Config (.json)
                <input type="file" id="importFileInput" accept=".json,application/json" style="display:none" ${ADAPTER.caps.supportsImportReset ? '' : 'disabled'}>
              </label>
              <button type="button" class="dng" id="resetDefBtn" ${ADAPTER.caps.supportsImportReset ? '' : 'disabled'}>Reset to Defaults</button>
            </div>
            ${importPreview ? `
              <div class="note-box" style="margin-top:10px">
                <b>Ready to import:</b> ${esc(importPreview.name)} (${esc(importPreview.farm)} / ${esc(importPreview.house)}, Target ${esc(importPreview.target_c)} °C, Fans ${esc(importPreview.fan_count)}).
                <div class="row">
                  <button type="button" class="okb" id="confirmImportBtn">Confirm &amp; Apply Import</button>
                  <button type="button" id="cancelImportBtn">Discard File</button>
                </div>
              </div>` : ''}
            <div style="margin-top:10px">
              <div class="row" style="justify-content:space-between; margin-top:0">
                <b>Saved Board Backups (${backups.length})</b>
                <button type="button" id="refreshBackupsBtn">Refresh List</button>
              </div>
              <div style="margin-top:8px">${bRows}</div>
            </div>
          </div>
        </section>
      `;
    }

    if (showCat('GP')) {
      html += `
        <section class="card sec-card">
          <div class="sec-head"><h2>L. General Purpose Outputs (GP OUT 1–5)</h2><span class="mut">Name, Note, Manual ON/OFF, Timer &amp; Schedule</span></div>
          <div class="grid">${renderGpCardsHtml(s, p)}</div>
        </section>
      `;
    }

    html += `</details>` + renderSaveBarHtml(s, p, catDiffs);
    return html;
  }

  function renderSaveBarHtml(s, p, catDiffs) {
    const diffKeys = Object.keys(catDiffs);
    const diffHtml = diffKeys.length
      ? `<div class="diff-list">${diffKeys.map((k) => `<span class="diff-tag">Cat ${esc(k)}: ${catDiffs[k]} change${catDiffs[k] > 1 ? 's' : ''}</span>`).join('')}</div>`
      : '';
    const meta = ADAPTER.getMeta();
    const adminLocked = !ADAPTER.canAdmin();
    const statusTxt = dirty
      ? '<span class="warn">Unsaved changes</span>'
      : (meta.cloudPending ? `<span class="warn">Cloud edit queued (${esc(meta.pendingId || '')}) — waiting for board sync</span>` : '<span class="ok">All changes saved on board</span>');
    const lockNote = adminLocked ? `<div class="warn" style="font-size:12px">Read-only (${esc(meta.role)}): Admin key required to save settings to board.</div>` : '';
    return `
      <div class="savebar">
        <div>
          <b>${statusTxt}</b>
          <div class="mut">Settings v${esc(s.version ?? s.revision ?? '?')}${ADAPTER.caps.isCloud ? ` (Board applied v${esc(meta.appliedVersion ?? '?')})` : ` · Profile v${esc(p.version ?? 1)}`}</div>
          ${lockNote}
          ${diffHtml}
        </div>
        <div class="row" style="margin-top:0">
          <button type="button" id="cancelSettingsBtn" ${!dirty || saving ? 'disabled' : ''}>Cancel Changes</button>
          <button type="button" class="pri" id="saveSettingsBtn" ${!connected || saving || !dirty || adminLocked ? 'disabled' : ''}>${saving ? 'Saving…' : 'Save Settings'}</button>
        </div>
      </div>
    `;
  }

  function validateDraft() {
    const errs = [];
    const fErrs = {};
    const addErr = (path, msg) => {
      errs.push(msg);
      if (path && !fErrs[path]) fErrs[path] = msg;
    };
    const s = draftSettings;
    const p = draftProfile;

    if (!p.farm_name || !p.farm_name.trim()) addErr('p.farm_name', 'Category A: Farm name is required.');
    if (!p.house_name || !p.house_name.trim()) addErr('p.house_name', 'Category A: House name is required.');
    if (s.flock_start_date && computeAgeDays(s.flock_start_date) === null) addErr('s.flock_start_date', 'Category A: Flock start date must be YYYY-MM-DD or empty.');
    if (Number(s.target_c) < 10 || Number(s.target_c) > 45) addErr('s.target_c', 'Category B: Target temperature must be 10..45 °C.');
    if (Number(s.critical_c) <= Number(s.target_c)) addErr('s.critical_c', 'Category B: Critical high temperature must exceed Target temperature.');
    if (s.use_age_curve) {
      for (let i = 1; i < (s.curve || []).length; i++) {
        if (Number(s.curve[i].age_days) <= Number(s.curve[i - 1].age_days)) {
          addErr('s.curve', 'Category B: Age curve days must be strictly increasing.');
          break;
        }
      }
    }
    if (s.pad_dry_enable && Number(s.pad_dry_rh_off_pct) <= Number(s.pad_dry_rh_on_pct)) {
      addErr('s.pad_dry_rh_off_pct', 'Category C: Pad dry RH OFF must exceed Pad dry RH ON.');
    }
    const cnt = Math.max(1, Math.min(16, Number(s.fan_count || 16)));
    const installedCount = (s.fans || []).slice(0, cnt).filter((f) => f.installed).length;
    if (installedCount < 1) addErr('s.fans', 'Category D: At least 1 configured fan must remain Installed.');
    (p.fan_names || []).slice(0, cnt).forEach((nm, idx) => {
      if (!nm || !String(nm).trim()) addErr(`p.fan_names.${idx}`, `Category D: Fan ${idx + 1} display name cannot be empty.`);
    });
    if (Number(s.cycle_hot_fans) > cnt) addErr('s.cycle_hot_fans', `Category B: Cycle hot fans (${s.cycle_hot_fans}) cannot exceed Fan Count (${cnt}).`);
    if (Number(s.pad_min_fans) > cnt) addErr('s.pad_min_fans', `Category E: Pad min fans (${s.pad_min_fans}) cannot exceed Fan Count (${cnt}).`);
    if (Number(s.heater_off_below_c) >= Number(s.heater_on_below_c)) {
      addErr('s.heater_off_below_c', 'Category F: Heater OFF offset must be smaller than Heater ON offset.');
    }
    for (let i = 1; i < (s.light_prog || []).length; i++) {
      if (Number(s.light_prog[i].from_day) < Number(s.light_prog[i - 1].from_day)) {
        addErr('s.light_prog', 'Category G: Light program From Day values must be non-decreasing.');
        break;
      }
    }
    (p.feeders || []).forEach((f, idx) => {
      if (!f.name || !String(f.name).trim()) addErr(`p.feeders.${idx}.name`, `Category H: Feeder ${idx + 1} name cannot be empty.`);
    });
    if (Number(s.temp_step_c) <= 0) addErr('s.temp_step_c', 'Category B: Fan stage step must be > 0.');
    if (Number(s.cycle_on_s) < 1) addErr('s.cycle_on_s', 'Category B: Cycle ON duration must be >= 1 s.');
    if (s.ff_enable && (Number(s.ff_window_s) < 1 || Number(s.ff_rise_c) <= 0)) {
      addErr('s.ff_rise_c', 'Category I: Fast rise window >= 1 s and threshold > 0 required.');
    }
    if (Number(s.sensor_lost_s) < 1) addErr('s.sensor_lost_s', 'Category J: Sensor lost timeout must be >= 1 s.');
    if (Number(s.fb_on_s) < 1) addErr('s.fb_on_s', 'Category I: Failback ON duration must be >= 1 s.');
    if (Number(s.safe_min_c) >= Number(s.safe_max_c)) addErr('s.safe_min_c', 'Category J: Safe Min Temp must be below Safe Max Temp.');
    (p.sensor_labels || []).forEach((lbl, idx) => {
      if (!lbl || !String(lbl).trim()) addErr(`p.sensor_labels.${idx}`, `Category J: Sensor ${idx + 1} label cannot be empty.`);
    });
    {
      const scArr = normSensorsCfg(s);
      const seenAddr = new Map();
      scArr.forEach((sc, idx) => {
        const a = Math.round(Number(sc.slave_addr));
        if (!Number.isFinite(a) || a < 1 || a > 247) {
          addErr(`s.sensors.${idx}.slave_addr`, `Category J: ${sc.name} slave address must be 1..247.`);
        } else if (seenAddr.has(a)) {
          addErr(`s.sensors.${idx}.slave_addr`, `Category J: ${sc.name} slave address ${a} duplicates ${seenAddr.get(a)}.`);
        } else {
          seenAddr.set(a, sc.name);
        }
      });
    }
    if (Number(s.manual_default_s) > Number(s.manual_max_s)) addErr('s.manual_default_s', 'Category K: Default manual override cannot exceed Max duration.');
    if (Number(p.hmi_refresh_ms) < 1000 || Number(p.hmi_refresh_ms) > 30000) addErr('p.hmi_refresh_ms', 'Category K: HMI refresh interval must be 1000..30000 ms.');
    normGpCfg(s).forEach((g, idx) => {
      if (!g.name || !String(g.name).trim()) addErr(`s.gp.${idx}.name`, `GP Out ${idx + 1}: Name cannot be empty.`);
    });

    valFieldErrors = fErrs;
    return errs;
  }

  function refreshFieldHighlightsInPlace() {
    if (!valErrors.length && !Object.keys(valFieldErrors).length) return;
    validateDraft();
    $$('[data-fpath]').forEach((el) => {
      const hasErr = !!valFieldErrors[el.dataset.fpath];
      el.classList.toggle('invalid', hasErr);
    });
  }

  async function saveSettingsAll() {
    valErrors = validateDraft();
    if (valErrors.length) {
      showCatErrSummary();
      render();
      return;
    }
    const diffSummary = Object.entries(computeCategoryDiffs()).map(([k, v]) => `Group ${k}: ${v} change(s)`).join(', ') || 'Updated settings';
    const confirmed = await showConfirmModal(
      'Confirm Settings Save',
      `${isSim() ? '[SIMULATION] ' : ''}Save changes (${diffSummary}) to the MYIR board controller?`,
      'Save & Apply'
    );
    if (!confirmed) return;
    saving = true;
    render();
    try {
      const sChanged = JSON.stringify(savedSettings) !== JSON.stringify(draftSettings);
      const pChanged = JSON.stringify(savedProfile) !== JSON.stringify(draftProfile);
      if (pChanged) {
        const pPayload = clone(draftProfile);
        pPayload.base_version = savedProfile.version;
        delete pPayload.version;
        const pr = await apiFetch('/api/profile', {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(pPayload)
        });
        if (!pr.ok) throw new Error((pr.data && (pr.data.msg || pr.data.error)) || `Profile HTTP ${pr.status}`);
      }
      if (sChanged) {
        const sPayload = clone(draftSettings);
        sPayload.base_version = savedSettings.version ?? savedSettings.revision;
        delete sPayload.version;
        delete sPayload.revision;
        sPayload.schema_version = 2;
        sPayload.fans = normFans(sPayload, draftFanPool);
        sPayload.sensors = normSensorsCfg(sPayload);
        sPayload.feeders = normFeedersCfg(sPayload, draftProfile);
        sPayload.gp = normGpCfg(sPayload);
        delete sPayload.feed_schedule;
        delete sPayload.engine_stop_mode;
        const sr = await apiFetch('/api/settings', {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(sPayload)
        });
        if (sr.status === 409) {
          await loadConfigFromBoard(false);
          throw new Error('Board/Cloud settings changed meanwhile (version conflict). Reloaded latest metadata; review and click Save again.');
        }
        if (!sr.ok) throw new Error((sr.data && (sr.data.msg || sr.data.error)) || `Settings HTTP ${sr.status}`);
        if (sr.data && sr.data.queued && sr.data.id) {
          showCmd(`Queued settings (${sr.data.id} · v${sr.data.version}) — waiting for board…`, '', 0);
          const maxTries = ADAPTER.caps.cmdPollMax || 18;
          const pollWait = ADAPTER.caps.cmdPollMs || 5000;
          for (let i = 0; i < maxTries; i++) {
            await new Promise((res) => setTimeout(res, pollWait));
            const pr = await apiFetch(`/api/command/${encodeURIComponent(sr.data.id)}`);
            if (pr.ok && pr.data && pr.data.state && !['queued', 'delivered'].includes(pr.data.state)) {
              if (pr.data.state !== 'applied') throw new Error(pr.data.msg || `Settings ${pr.data.state}`);
              break;
            }
          }
        }
      }
      await loadConfigFromBoard(true);
      valErrors = [];
      valFieldErrors = {};
      showCmd(`Settings saved (v${savedSettings?.version ?? '?'})`, 'ok', 7000);
    } catch (e) {
      valErrors = [e.message];
      showCmd(`Save failed: ${e.message}`, 'err', 9000);
    } finally {
      saving = false;
      render();
    }
  }

  async function saveQuickSingleFan(fanId) {
    if (!connected || busy || dirty || !ADAPTER.canAdmin()) return;
    const idx = fanId - 1;
    const name = ($('#qfName_' + fanId)?.value || '').trim();
    const role = $('#qfRole_' + fanId)?.value === 'CYCLE' ? 'CYCLE' : 'TEMP';
    const group = Math.max(0, Math.min(4, Math.round(Number($('#qfGrp_' + fanId)?.value || 0))));
    const offsetC = dispToD($('#qfOff_' + fanId)?.value || 0);
    const installed = !!$('#qfInst_' + fanId)?.checked;
    if (!name) { showCmd(`Fan ${fanId} name cannot be empty`, 'err'); return; }
    const ok = await showConfirmModal(
      'Confirm Fan Configuration',
      `${isSim() ? '[SIMULATION] ' : ''}Save Fan #${fanId} ("${name}") as ${role}, Group ${group}, ${installed ? 'Installed' : 'Disabled'} to controller settings?`,
      `Save Fan ${fanId}`,
      false
    );
    if (!ok) return;
    const nextFanCount = Math.max(savedSettings?.fan_count || 16, fanId);

    busy = true;
    render();
    try {
      if (ADAPTER.caps.supportsProfileBoard) {
        const pPayload = clone(savedProfile);
        pPayload.base_version = savedProfile.version;
        delete pPayload.version;
        pPayload.fan_names[idx] = name;
        const pr = await apiFetch('/api/profile', {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(pPayload)
        });
        if (!pr.ok) throw new Error((pr.data && (pr.data.msg || pr.data.error)) || `Profile HTTP ${pr.status}`);
      }

      const sPayload = clone(savedSettings);
      sPayload.base_version = savedSettings.version ?? savedSettings.revision;
      delete sPayload.version;
      delete sPayload.revision;
      sPayload.schema_version = 2;
      sPayload.fan_count = nextFanCount;
      const oldCnt = savedSettings?.fan_count || 16;
      const tmpPool = syncFanPoolFromSettings(sPayload, draftFanPool);
      for (let k = oldCnt; k < nextFanCount - 1; k++) {
        tmpPool[k] = Object.assign({}, tmpPool[k], { id: k + 1, installed: false });
      }
      tmpPool[idx] = Object.assign({}, tmpPool[idx], { id: fanId, installed, role, group, offset_c: Number.isNaN(offsetC) ? 0 : offsetC });
      sPayload.fans = normFans(sPayload, tmpPool);
      if (sPayload.fans.filter((x) => x.installed).length < 1) {
        throw new Error('At least 1 fan must remain Installed');
      }
      const sr = await apiFetch('/api/settings', {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(sPayload)
      });
      if (!sr.ok) throw new Error((sr.data && (sr.data.msg || sr.data.error)) || `Settings HTTP ${sr.status}`);
      if (sr.data && sr.data.queued && sr.data.id) {
        const maxTries = ADAPTER.caps.cmdPollMax || 18;
        const pollWait = ADAPTER.caps.cmdPollMs || 5000;
        for (let i = 0; i < maxTries; i++) {
          await new Promise((res) => setTimeout(res, pollWait));
          const qr = await apiFetch(`/api/command/${encodeURIComponent(sr.data.id)}`);
          if (qr.ok && qr.data && qr.data.state && !['queued', 'delivered'].includes(qr.data.state)) {
            if (qr.data.state !== 'applied') throw new Error(qr.data.msg || `Settings ${qr.data.state}`);
            break;
          }
        }
      }
      await loadConfigFromBoard(true);
      openQuickCfgFan = null;
      showCmd(`Saved configuration for Fan ${fanId} (${name})`, 'ok');
    } catch (e) {
      showCmd(`Quick config failed: ${e.message}`, 'err');
    } finally {
      busy = false;
      pollNow();
    }
  }

  function showCatErrSummary() {
    showCmd(`Validation failed (${valErrors.length} issue${valErrors.length > 1 ? 's' : ''}) — see highlighted fields`, 'err', 7000);
  }

  function setByPath(path, val) {
    const parts = path.split('.');
    let obj = parts[0] === 's' ? draftSettings : draftProfile;
    for (let i = 1; i < parts.length - 1; i++) obj = obj[parts[i]];
    obj[parts[parts.length - 1]] = val;
    if (path === 's.fan_count') {
      draftFanPool = syncFanPoolFromSettings(draftSettings, draftFanPool);
      draftSettings.fans = normFans(draftSettings, draftFanPool);
    }
    updateDirtyFlag();
    refreshFieldHighlightsInPlace();
  }

  function updateDirtyBarText() {
    const sb = $('.savebar');
    if (!sb) return;
    const catDiffs = computeCategoryDiffs();
    const diffKeys = Object.keys(catDiffs);
    sb.querySelector('b').innerHTML = dirty
      ? '<span class="warn">Unsaved changes</span>'
      : '<span class="ok">All changes saved on board</span>';
    let dl = sb.querySelector('.diff-list');
    if (diffKeys.length) {
      const markup = diffKeys.map((k) => `<span class="diff-tag">Cat ${esc(k)}: ${catDiffs[k]} change${catDiffs[k] > 1 ? 's' : ''}</span>`).join('');
      if (!dl) {
        dl = document.createElement('div');
        dl.className = 'diff-list';
        sb.firstElementChild.appendChild(dl);
      }
      dl.innerHTML = markup;
    } else if (dl) {
      dl.remove();
    }
    $$('[data-cat]').forEach((b) => {
      const id = b.dataset.cat;
      b.classList.toggle('dirty', id === 'all' ? diffKeys.length > 0 : !!catDiffs[id]);
    });
    const saveB = $('#saveSettingsBtn');
    const cancelB = $('#cancelSettingsBtn');
    if (saveB) saveB.disabled = !connected || saving || !dirty;
    if (cancelB) cancelB.disabled = saving || !dirty;
  }

  function updateLiveCurDom(path, txt) {
    $$(`[data-cur="${path}"]`).forEach((el) => { el.textContent = txt; });
  }

  function bindSettingsHandlers() {
    const moreDr = $('#moreSettingsDrawer');
    if (moreDr) {
      moreDr.addEventListener('toggle', () => {
        moreSettingsOpen = moreDr.open;
        const badge = moreDr.querySelector('summary .badge');
        if (badge) badge.textContent = moreDr.open ? 'Expanded' : 'Hidden by Default · Tap to Open';
      });
    }

    $$('[data-cat]').forEach((b) => {
      b.onclick = () => { activeCat = b.dataset.cat; render(); };
    });

    $$('[data-bind]').forEach((el) => {
      const evName = el.type === 'checkbox' || el.tagName === 'SELECT' || el.type === 'date' ? 'change' : 'input';
      el.addEventListener(evName, () => {
        const val = el.type === 'checkbox' ? el.checked : (el.type === 'number' ? Number(el.value) : el.value);
        const path = el.dataset.bind;
        setByPath(path, val);
        $$(`[data-range="${path}"],[data-bind="${path}"]`).forEach((peer) => {
          if (peer === el) return;
          if (peer.type === 'checkbox') peer.checked = !!val;
          else peer.value = val;
        });
        if (el.type === 'checkbox') updateLiveCurDom(path, val ? 'ON' : 'OFF');
        else if (el.type === 'number') {
          const curEl = $(`[data-cur="${path}"]`);
          const unitMatch = curEl ? /\s+([^\d.\-+]+)$/.exec(curEl.textContent) : null;
          updateLiveCurDom(path, unitMatch ? `${val} ${unitMatch[1]}` : `${val}`);
        }
        if (path === 'p.temp_unit' || path === 's.fan_count' || path === 's.flock_start_date') {
          render();
        } else {
          updateDirtyBarText();
        }
      });
    });

    $$('[data-range]').forEach((el) => {
      el.addEventListener('input', () => {
        const val = Number(el.value);
        const path = el.dataset.range;
        setByPath(path, val);
        $$(`[data-bind="${path}"],[data-range="${path}"]`).forEach((peer) => { if (peer !== el) peer.value = val; });
        const curEl = $(`[data-cur="${path}"]`);
        const unitMatch = curEl ? /\s+([^\d.\-+]+)$/.exec(curEl.textContent) : null;
        updateLiveCurDom(path, unitMatch ? `${val} ${unitMatch[1]}` : `${val}`);
        updateDirtyBarText();
      });
    });

    $$('[data-tbind]').forEach((el) => {
      el.addEventListener('input', () => {
        const c = dispToC(el.value);
        const path = el.dataset.tbind;
        if (!Number.isNaN(c)) {
          setByPath(path, c);
          $$(`[data-trange="${path}"],[data-tbind="${path}"]`).forEach((peer) => { if (peer !== el) peer.value = el.value; });
          updateLiveCurDom(path, `${el.value} ${uLabel()}`);
          updateDirtyBarText();
        }
      });
    });
    $$('[data-trange]').forEach((el) => {
      el.addEventListener('input', () => {
        const c = dispToC(el.value);
        const path = el.dataset.trange;
        if (!Number.isNaN(c)) {
          setByPath(path, c);
          $$(`[data-tbind="${path}"],[data-trange="${path}"]`).forEach((peer) => { if (peer !== el) peer.value = el.value; });
          updateLiveCurDom(path, `${el.value} ${uLabel()}`);
          updateDirtyBarText();
        }
      });
    });
    $$('[data-dbind]').forEach((el) => {
      el.addEventListener('input', () => {
        const dc = dispToD(el.value);
        const path = el.dataset.dbind;
        if (!Number.isNaN(dc)) {
          setByPath(path, dc);
          updateLiveCurDom(path, `${el.value} ${uLabel()}`);
          updateDirtyBarText();
        }
      });
    });

    $$('.clear-flock-date-btn, #clearFlockDateBtn').forEach((btn) => {
      btn.onclick = () => { draftSettings.flock_start_date = ''; updateDirtyFlag(); render(); };
    });
    const applyAge = $('#applyAgeDaysBtn');
    if (applyAge) applyAge.onclick = () => {
      draftSettings.flock_start_date = dateFromAgeDays($('#ageDaysHelper').value);
      updateDirtyFlag();
      render();
    };

    const addCurve = $('#addCurveBtn');
    if (addCurve) addCurve.onclick = () => {
      const c = draftSettings.curve || [];
      const nextDay = c.length ? Number(c[c.length - 1].age_days) + 7 : 1;
      c.push({ age_days: Math.min(120, nextDay), target_c: draftSettings.target_c || 25 });
      draftSettings.curve = c;
      updateDirtyFlag();
      render();
    };
    $$('[data-del-curve]').forEach((b) => {
      b.onclick = () => { draftSettings.curve.splice(Number(b.dataset.delCurve), 1); updateDirtyFlag(); render(); };
    });
    $$('[data-curve-day]').forEach((el) => {
      el.oninput = () => { draftSettings.curve[Number(el.dataset.curveDay)].age_days = Number(el.value); updateDirtyFlag(); refreshFieldHighlightsInPlace(); updateDirtyBarText(); };
    });
    $$('[data-curve-temp]').forEach((el) => {
      el.oninput = () => { draftSettings.curve[Number(el.dataset.curveTemp)].target_c = dispToC(el.value); updateDirtyFlag(); refreshFieldHighlightsInPlace(); updateDirtyBarText(); };
    });

    $$('[data-fan-cfg]').forEach((el) => {
      const idx = Number(el.dataset.idx);
      const fld = el.dataset.fanCfg;
      const ev = el.type === 'number' ? 'input' : 'change';
      el.addEventListener(ev, () => {
        const v = el.type === 'checkbox' ? el.checked : (el.type === 'number' ? Number(el.value) : el.value);
        draftSettings.fans[idx][fld] = v;
        if (draftFanPool[idx]) draftFanPool[idx][fld] = v;
        updateDirtyFlag();
        refreshFieldHighlightsInPlace();
        updateDirtyBarText();
      });
    });
    $$('[data-fan-name]').forEach((el) => {
      el.oninput = () => { draftProfile.fan_names[Number(el.dataset.fanName)] = el.value; updateDirtyFlag(); refreshFieldHighlightsInPlace(); updateDirtyBarText(); };
    });
    $$('[data-fan-off]').forEach((el) => {
      el.oninput = () => {
        const v = dispToD(el.value);
        draftSettings.fans[Number(el.dataset.fanOff)].offset_c = v;
        if (draftFanPool[Number(el.dataset.fanOff)]) draftFanPool[Number(el.dataset.fanOff)].offset_c = v;
        updateDirtyFlag();
        updateDirtyBarText();
      };
    });

    const addLwin = $('#addLwinBtn');
    if (addLwin) addLwin.onclick = () => {
      draftSettings.lights = draftSettings.lights || [];
      draftSettings.lights.push({ on_min: 360, off_min: 1320 });
      updateDirtyFlag();
      render();
    };
    $$('[data-del-lwin]').forEach((b) => {
      b.onclick = () => { draftSettings.lights.splice(Number(b.dataset.delLwin), 1); updateDirtyFlag(); render(); };
    });
    $$('[data-lwin-on]').forEach((el) => {
      el.onchange = () => { const m = hhmmToMin(el.value); if (!Number.isNaN(m)) draftSettings.lights[Number(el.dataset.lwinOn)].on_min = m; updateDirtyFlag(); updateDirtyBarText(); };
    });
    $$('[data-lwin-off]').forEach((el) => {
      el.onchange = () => { const m = hhmmToMin(el.value); if (!Number.isNaN(m)) draftSettings.lights[Number(el.dataset.lwinOff)].off_min = m; updateDirtyFlag(); updateDirtyBarText(); };
    });

    const addLp = $('#addLpBtn');
    if (addLp) addLp.onclick = () => {
      draftSettings.light_prog = draftSettings.light_prog || [];
      const nextD = draftSettings.light_prog.length ? Number(draftSettings.light_prog[draftSettings.light_prog.length - 1].from_day) + 7 : 0;
      draftSettings.light_prog.push({ from_day: Math.min(120, nextD), on_min: 360, off_min: 1200 });
      updateDirtyFlag();
      render();
    };
    $$('[data-del-lp]').forEach((b) => {
      b.onclick = () => { draftSettings.light_prog.splice(Number(b.dataset.delLp), 1); updateDirtyFlag(); render(); };
    });
    $$('[data-lp-day]').forEach((el) => {
      el.oninput = () => { draftSettings.light_prog[Number(el.dataset.lpDay)].from_day = Number(el.value); updateDirtyFlag(); refreshFieldHighlightsInPlace(); updateDirtyBarText(); };
    });
    $$('[data-lp-on]').forEach((el) => {
      el.onchange = () => { const m = hhmmToMin(el.value); if (!Number.isNaN(m)) draftSettings.light_prog[Number(el.dataset.lpOn)].on_min = m; updateDirtyFlag(); updateDirtyBarText(); };
    });
    $$('[data-lp-off]').forEach((el) => {
      el.onchange = () => { const m = hhmmToMin(el.value); if (!Number.isNaN(m)) draftSettings.light_prog[Number(el.dataset.lpOff)].off_min = m; updateDirtyFlag(); updateDirtyBarText(); };
    });

    $$('[data-fprof]').forEach((el) => {
      const idx = Number(el.dataset.idx);
      const fld = el.dataset.fprof;
      const ev = el.type === 'checkbox' ? 'change' : 'input';
      el.addEventListener(ev, () => {
        draftProfile.feeders[idx][fld] = el.type === 'checkbox' ? el.checked : (el.type === 'number' ? Number(el.value) : el.value);
        updateDirtyFlag();
        refreshFieldHighlightsInPlace();
        updateDirtyBarText();
      });
    });

    $$('[data-finst]').forEach((el) => {
      el.onchange = () => {
        const idx = Number(el.dataset.finst);
        const inst = !!el.checked;
        draftSettings.feeders = normFeedersCfg(draftSettings, draftProfile);
        draftSettings.feeders[idx].installed = inst;
        if (draftProfile.feeders?.[idx]) draftProfile.feeders[idx].enabled = inst;
        updateDirtyFlag();
        render();
      };
    });

    $$('[data-scfg-inst]').forEach((el) => {
      el.onchange = () => {
        const idx = Number(el.dataset.scfgInst);
        draftSettings.sensors = normSensorsCfg(draftSettings);
        draftSettings.sensors[idx].installed = !!el.checked;
        if (!el.checked) draftSettings.sensors[idx].include_in_avg = false;
        updateDirtyFlag();
        render();
      };
    });
    $$('[data-scfg-inc]').forEach((el) => {
      el.onchange = () => {
        const idx = Number(el.dataset.scfgInc);
        draftSettings.sensors = normSensorsCfg(draftSettings);
        if (draftSettings.sensors[idx].installed) draftSettings.sensors[idx].include_in_avg = !!el.checked;
        updateDirtyFlag();
        render();
      };
    });
    $$('[data-scfg-addr]').forEach((el) => {
      el.oninput = () => {
        const idx = Number(el.dataset.scfgAddr);
        draftSettings.sensors = normSensorsCfg(draftSettings);
        draftSettings.sensors[idx].slave_addr = Number(el.value);
        updateDirtyFlag();
        refreshFieldHighlightsInPlace();
        updateDirtyBarText();
      };
    });
    const presetAllBtn = $('#presetSensorsAllBtn');
    if (presetAllBtn) presetAllBtn.onclick = () => {
      draftSettings.sensors = normSensorsCfg(draftSettings).map((sc) => ({ ...sc, include_in_avg: sc.installed }));
      updateDirtyFlag();
      render();
    };
    const presetBroodBtn = $('#presetSensorsBroodBtn');
    if (presetBroodBtn) presetBroodBtn.onclick = () => {
      draftSettings.sensors = normSensorsCfg(draftSettings).map((sc, i) => ({
        ...sc,
        installed: i === 3 ? true : sc.installed,
        include_in_avg: i === 3
      }));
      updateDirtyFlag();
      render();
    };

    $$('[data-gp-fld]').forEach((el) => {
      const [idxStr, fld] = String(el.dataset.gpFld).split(':');
      const idx = Number(idxStr);
      const evName = (el.type === 'checkbox' || el.tagName === 'SELECT') ? 'change' : 'input';
      el.addEventListener(evName, () => {
        draftSettings.gp = normGpCfg(draftSettings);
        const val = el.type === 'checkbox' ? !!el.checked : (el.type === 'number' ? Number(el.value) : el.value);
        draftSettings.gp[idx][fld] = val;
        updateDirtyFlag();
        if (fld === 'mode' || fld === 'manual_on' || fld === 'timer_repeat') render();
        else { refreshFieldHighlightsInPlace(); updateDirtyBarText(); }
      });
    });
    $$('[data-gp-addw]').forEach((b) => {
      b.onclick = () => {
        const idx = Number(b.dataset.gpAddw);
        draftSettings.gp = normGpCfg(draftSettings);
        const sched = draftSettings.gp[idx].schedule || [];
        if (sched.length < 4) sched.push({ on_min: 360, off_min: 420 });
        draftSettings.gp[idx].schedule = sched;
        updateDirtyFlag();
        render();
      };
    });
    $$('[data-gp-delw]').forEach((b) => {
      b.onclick = () => {
        const [idxStr, wiStr] = String(b.dataset.gpDelw).split(':');
        draftSettings.gp = normGpCfg(draftSettings);
        draftSettings.gp[Number(idxStr)].schedule.splice(Number(wiStr), 1);
        updateDirtyFlag();
        render();
      };
    });
    $$('[data-gp-won]').forEach((el) => {
      el.onchange = () => {
        const [idxStr, wiStr] = String(el.dataset.gpWon).split(':');
        const m = hhmmToMin(el.value);
        if (!Number.isNaN(m)) {
          draftSettings.gp = normGpCfg(draftSettings);
          draftSettings.gp[Number(idxStr)].schedule[Number(wiStr)].on_min = m;
          updateDirtyFlag();
          updateDirtyBarText();
        }
      };
    });
    $$('[data-gp-woff]').forEach((el) => {
      el.onchange = () => {
        const [idxStr, wiStr] = String(el.dataset.gpWoff).split(':');
        const m = hhmmToMin(el.value);
        if (!Number.isNaN(m)) {
          draftSettings.gp = normGpCfg(draftSettings);
          draftSettings.gp[Number(idxStr)].schedule[Number(wiStr)].off_min = m;
          updateDirtyFlag();
          updateDirtyBarText();
        }
      };
    });

    $$('[data-slabel]').forEach((el) => {
      el.oninput = () => { draftProfile.sensor_labels[Number(el.dataset.slabel)] = el.value; updateDirtyFlag(); refreshFieldHighlightsInPlace(); updateDirtyBarText(); };
    });

    const saveBtn = $('#saveSettingsBtn');
    if (saveBtn) saveBtn.onclick = saveSettingsAll;
    const cancelBtn = $('#cancelSettingsBtn');
    if (cancelBtn) cancelBtn.onclick = () => {
      draftSettings = clone(savedSettings);
      draftFanPool = syncFanPoolFromSettings(savedSettings, defaultFanPool());
      draftProfile = clone(savedProfile);
      valErrors = [];
      valFieldErrors = {};
      updateDirtyFlag();
      showCmd('Reverted unsaved changes.', 'warn');
      render();
    };

    const backupBtn = $('#createBackupBtn');
    if (backupBtn) backupBtn.onclick = async () => {
      const lbl = window.prompt('Backup label:', `HMI ${new Date().toLocaleDateString()}`);
      if (lbl === null) return;
      const r = await apiFetch('/api/config/backup', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ label: lbl.trim() || 'Manual backup' })
      });
      if (r.ok) {
        showCmd(`Created board backup: ${r.data.id}`, 'ok');
        await loadConfigFromBoard(false);
        render();
      } else {
        showCmd(`Backup failed: ${r.data?.msg || r.status}`, 'err');
      }
    };

    const refreshBkBtn = $('#refreshBackupsBtn');
    if (refreshBkBtn) refreshBkBtn.onclick = async () => { await loadConfigFromBoard(false); render(); };

    $$('[data-restore-id]').forEach((b) => {
      b.onclick = async () => {
        const id = b.dataset.restoreId;
        if (!window.confirm(`Restore backup "${id}"? An automatic backup of your current configuration will be created first.`)) return;
        const r = await apiFetch('/api/config/restore', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ id })
        });
        if (r.ok) {
          importPreview = null;
          await loadConfigFromBoard(true);
          showCmd(`Restored backup ${id} cleanly! (Safety backup: ${r.data?.backup_id || 'saved'})`, 'ok');
          render();
        } else {
          showCmd(`Restore failed: ${r.data?.msg || r.status}`, 'err');
        }
      };
    });

    const exportBtn = $('#exportCfgBtn');
    if (exportBtn) exportBtn.onclick = async () => {
      const r = await apiFetch('/api/config/export');
      if (!r.ok) { showCmd(`Export failed: ${r.data?.msg || r.status}`, 'err'); return; }
      const blob = new Blob([r.text], { type: 'application/json' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = `poultry_hmi_config_${new Date().toISOString().slice(0, 10)}.json`;
      document.body.appendChild(a);
      a.click();
      a.remove();
      URL.revokeObjectURL(url);
      showCmd('Configuration exported cleanly.', 'ok');
    };

    const impIn = $('#importFileInput');
    if (impIn) impIn.onchange = async () => {
      const file = impIn.files && impIn.files[0];
      if (!file) return;
      try {
        const txt = await file.text();
        const obj = JSON.parse(txt);
        if (!obj || typeof obj !== 'object' || !obj.settings || !obj.profile) {
          throw new Error('File must contain "settings" and "profile" objects');
        }
        importPreview = {
          name: file.name,
          raw: txt,
          farm: obj.profile.farm_name || '—',
          house: obj.profile.house_name || '—',
          target_c: obj.settings.target_c ?? '—',
          fan_count: obj.settings.fan_count ?? '—'
        };
        render();
      } catch (e) {
        importPreview = null;
        showCmd(`Invalid import file: ${e.message}`, 'err');
        render();
      }
    };
    const confirmImp = $('#confirmImportBtn');
    if (confirmImp) confirmImp.onclick = async () => {
      if (!importPreview) return;
      const r = await apiFetch('/api/config/import', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: importPreview.raw
      });
      if (r.ok) {
        importPreview = null;
        await loadConfigFromBoard(true);
        showCmd(`Imported configuration cleanly! (Pre-import backup: ${r.data?.backup_id || 'saved'})`, 'ok');
        render();
      } else {
        showCmd(`Import failed: ${r.data?.msg || r.status}`, 'err');
      }
    };
    const cancelImp = $('#cancelImportBtn');
    if (cancelImp) cancelImp.onclick = () => { importPreview = null; render(); };

    const resetBtn = $('#resetDefBtn');
    if (resetBtn) resetBtn.onclick = async () => {
      if (!window.confirm('Reset ALL settings and HMI profile to factory defaults (16 fans, 25 °C target)? An automatic board backup will be saved first.')) return;
      const r = await apiFetch('/api/config/reset', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' });
      if (r.ok) {
        await loadConfigFromBoard(true);
        valErrors = [];
        valFieldErrors = {};
        showCmd(`Reset to defaults cleanly! (Pre-reset backup: ${r.data?.backup_id || 'saved'})`, 'ok');
        render();
      } else {
        showCmd(`Reset failed: ${r.data?.msg || r.status}`, 'err');
      }
    };
  }

  /* ---- 45-Day Farm Schedule Module ---- */
  function validateScheduleDraft() {
    const errs = [];
    if (!draftSched || !Array.isArray(draftSched.days) || draftSched.days.length !== 45) {
      return ['45-Day schedule not initialized.'];
    }
    if (draftSched.mode === 'auto' && draftSched.placement_datetime &&
        !/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}$/.test(draftSched.placement_datetime)) {
      errs.push('Placement Date & Time must be YYYY-MM-DDTHH:MM.');
    }
    draftSched.days.forEach((d) => {
      const p = `Day ${d.day}`;
      if (Number(d.target_c) < 10 || Number(d.target_c) > 45) errs.push(`${p}: Target temp must be 10..45 °C.`);
      if (Number(d.critical_c) <= Number(d.target_c)) errs.push(`${p}: Critical temp must exceed Target temp.`);
      if (Number(d.fan_count) < 1 || Number(d.fan_count) > 16) errs.push(`${p}: Fan count must be 1..16.`);
      const cnt = Math.max(1, Math.min(16, Number(d.fan_count || 1)));
      if ((d.fans || []).slice(0, cnt).filter((f) => f.installed).length < 1) errs.push(`${p}: At least 1 configured fan must be installed.`);
      if (Number(d.heater_off_below_c) >= Number(d.heater_on_below_c)) errs.push(`${p}: Heater OFF offset must be < Heater ON offset.`);
      if (d.pad_dry_enable && Number(d.pad_dry_rh_off_pct) <= Number(d.pad_dry_rh_on_pct)) errs.push(`${p}: Pad dry RH OFF must exceed ON.`);
      if (Number(d.safe_max_c) <= Number(d.safe_min_c)) errs.push(`${p}: Safe Max temp must exceed Safe Min temp.`);
      if (Number(d.manual_default_s) > Number(d.manual_max_s)) errs.push(`${p}: Manual default duration cannot exceed manual max.`);
    });
    return errs;
  }

  function compareSchedDays(a, b, includeSame = false) {
    if (!a || !b) return [];
    const rows = [
      ['1. Temperature', 'Day Label', a.label, b.label],
      ['1. Temperature', 'Growth Stage', a.production_phase, b.production_phase],
      ['1. Temperature', 'Target Temperature', fmtTemp(a.target_c), fmtTemp(b.target_c)],
      ['1. Temperature', 'Critical High Temp', fmtTemp(a.critical_c), fmtTemp(b.critical_c)],
      ['1. Temperature', 'Fan Stage Step / Hyst', `${dToDisp(a.temp_step_c)}/${dToDisp(a.temp_hyst_c)} ${uLabel()}`, `${dToDisp(b.temp_step_c)}/${dToDisp(b.temp_hyst_c)} ${uLabel()}`],
      ['2. Humidity', 'High-RH Target Shift', a.rh_enable ? `ON (>=${a.rh_high_pct}%, -${dToDisp(a.rh_target_shift_c)}${uLabel()})` : 'OFF', b.rh_enable ? `ON (>=${b.rh_high_pct}%, -${dToDisp(b.rh_target_shift_c)}${uLabel()})` : 'OFF'],
      ['2. Humidity', 'Humidity Cutoff Block', a.pad_rh_block_enable ? `ON (>=${a.pad_rh_block_pct}%)` : 'OFF', b.pad_rh_block_enable ? `ON (>=${b.pad_rh_block_pct}%)` : 'OFF'],
      ['3. Fans', 'Fan Count & Mode', `${a.fan_count} (${a.fan_mode.toUpperCase()})`, `${b.fan_count} (${b.fan_mode.toUpperCase()})`],
      ['3. Fans', 'Cycle ON / OFF', `${a.cycle_on_s}s / ${a.cycle_off_s}s`, `${b.cycle_on_s}s / ${b.cycle_off_s}s`],
      ['4. Fogger', 'Independent Fogger', a.fogger_enable ? `ON (+${dToDisp(a.fogger_on_above_c)}${uLabel()}, ${a.fogger_pulse_on_s}/${a.fogger_pulse_off_s}s, RH<${a.fogger_rh_block_pct}%)` : 'OFF', b.fogger_enable ? `ON (+${dToDisp(b.fogger_on_above_c)}${uLabel()}, ${b.fogger_pulse_on_s}/${b.fogger_pulse_off_s}s, RH<${b.fogger_rh_block_pct}%)` : 'OFF'],
      ['5. Rooftop Cooling', 'Rooftop Cooling', a.rooftop_enable ? `ON (+${dToDisp(a.rooftop_on_above_c)}${uLabel()})` : 'OFF', b.rooftop_enable ? `ON (+${dToDisp(b.rooftop_on_above_c)}${uLabel()})` : 'OFF'],
      ['6. Cooling Pads', 'Cooling Pad System', a.pad_enable ? `ON (+${dToDisp(a.pad_hot_above_c)}${uLabel()}, min ${a.pad_min_fans}f)` : 'OFF', b.pad_enable ? `ON (+${dToDisp(b.pad_hot_above_c)}${uLabel()}, min ${b.pad_min_fans}f)` : 'OFF'],
      ['7. Heating', 'Heater & Max Fans', a.heater_enable ? `ON (-${dToDisp(a.heater_on_below_c)}..-${dToDisp(a.heater_off_below_c)}${uLabel()}, <=${a.heater_max_fans}f)` : 'OFF', b.heater_enable ? `ON (-${dToDisp(b.heater_on_below_c)}..-${dToDisp(b.heater_off_below_c)}${uLabel()}, <=${b.heater_max_fans}f)` : 'OFF'],
      ['8. Lighting', 'Lighting Windows', (a.lights || []).map((w) => `${minToHHMM(w.on_min)}-${minToHHMM(w.off_min)}`).join(', ') || 'None', (b.lights || []).map((w) => `${minToHHMM(w.on_min)}-${minToHHMM(w.off_min)}`).join(', ') || 'None'],
      ['9. Water Management', 'Water Pump Pulse & Float', `${a.pad_pulse_on_s}s ON/${a.pad_pulse_off_s}s OFF · Float ${a.sump_debounce_s}s`, `${b.pad_pulse_on_s}s ON/${b.pad_pulse_off_s}s OFF · Float ${b.sump_debounce_s}s`],
      ['Safety', 'Safe Temp Band', `${fmtTemp(a.safe_min_c)} .. ${fmtTemp(a.safe_max_c)}`, `${fmtTemp(b.safe_min_c)} .. ${fmtTemp(b.safe_max_c)}`],
      ['Safety', 'Fast-Rise Alarm', a.ff_enable ? `ON (+${dToDisp(a.ff_rise_c)}${uLabel()} / ${a.ff_window_s}s)` : 'OFF', b.ff_enable ? `ON (+${dToDisp(b.ff_rise_c)}${uLabel()} / ${b.ff_window_s}s)` : 'OFF']
    ];
    for (let i = 0; i < 16; i++) {
      const fa = a.fans?.[i], fb = b.fans?.[i];
      if (!fa || !fb) continue;
      const sa = `${fa.installed ? 'INST' : 'N/I'} ${fa.role} ${fa.mode} G${fa.group}`;
      const sb = `${fb.installed ? 'INST' : 'N/I'} ${fb.role} ${fb.mode} G${fb.group}`;
      if (sa !== sb) rows.push(['3. Fans', `Fan ${i + 1}`, sa, sb]);
    }
    const mapped = rows.map((r) => ({ group: r[0], label: r[1], aVal: r[2], bVal: r[3], diff: String(r[2]) !== String(r[3]) }));
    return includeSame ? mapped : mapped.filter((r) => r.diff);
  }

  function renderSchedDaySummaryHtml(pd, title) {
    if (!pd) return `<div class="card"><h3>${esc(title)}</h3><div class="mut">Schedule not started yet — pick Day 1 or start schedule to push active settings.</div></div>`;
    const lightsTxt = (pd.lights || []).map((w) => `${minToHHMM(w.on_min)}–${minToHHMM(w.off_min)}`).join(', ') || 'OFF / None';
    return `
      <div class="card">
        <div class="card-hdr"><h3>${esc(title)}</h3><span class="badge info">Day ${esc(pd.day)} · ${esc(String(pd.production_phase || '').toUpperCase())}</span></div>
        <div class="interlock-row"><span>Target / Critical Temp</span><span class="mono">${esc(fmtTemp(pd.target_c))} / ${esc(fmtTemp(pd.critical_c))}</span></div>
        <div class="interlock-row"><span>Fans &amp; Strategy</span><span class="mono">${esc(pd.fan_count)} fans · ${esc(String(pd.fan_mode || 'temp').toUpperCase())}</span></div>
        <div class="interlock-row"><span>Cooling Systems</span><span class="mono">Pad ${pd.pad_enable ? 'ON' : 'OFF'} · Fog ${pd.fogger_enable ? 'ON' : 'OFF'} · Roof ${pd.rooftop_enable ? 'ON' : 'OFF'}</span></div>
        <div class="interlock-row"><span>Heater / RH Shift</span><span class="mono">Heat ${pd.heater_enable ? 'ON' : 'OFF'} · ${pd.rh_enable ? `RH>=${esc(pd.rh_high_pct)}%` : 'RH OFF'}</span></div>
        <div class="interlock-row"><span>Lighting Windows</span><span class="mono">${esc(lightsTxt)}</span></div>
      </div>
    `;
  }

  function isSchedKeyEdited(key) {
    const curD = draftSched?.days?.[schedSelectedDay - 1];
    const savD = savedSched?.days?.[schedSelectedDay - 1];
    if (!curD || !savD) return false;
    return JSON.stringify(curD[key]) !== JSON.stringify(savD[key]);
  }
  function schedFldNum(key, label, val, min, max, step, hint) {
    const unit = (/^\s*[^\s]+\s+\(([^)]+)\)/.exec(label)?.[1]) || (/(\%RH|s|days|fans)\b/i.exec(hint || label)?.[1]) || '';
    const chg = isSchedKeyEdited(key) ? ' cell-changed' : '';
    return `<div class="fld${chg}" data-sfwrap="${esc(key)}"><div class="fld-label-row"><label>${esc(label)}</label><span class="fld-cur" data-scur="${esc(key)}">${esc(val)}${unit ? ' ' + esc(unit) : ''}</span>${aboutBtn(`sched.${key}`, label, unit)}</div><input type="number" data-sday="${esc(key)}" min="${min}" max="${max}" step="${step}" value="${esc(val)}">${hint ? `<small>${esc(hint)}</small>` : ''}</div>`;
  }
  function schedFldTemp(key, label, cVal, minC, maxC, hint) {
    const dv = cToDisp(cVal);
    const chg = isSchedKeyEdited(key) ? ' cell-changed' : '';
    return `<div class="fld${chg}" data-sfwrap="${esc(key)}"><div class="fld-label-row"><label>${esc(label)} (${uLabel()})</label><span class="fld-cur" data-scur="${esc(key)}">${esc(dv)} ${uLabel()}</span>${aboutBtn(`sched.${key}`, label, uLabel())}</div><input type="number" data-stemp="${esc(key)}" min="${cToDisp(minC)}" max="${cToDisp(maxC)}" step="0.1" value="${esc(dv)}">${hint ? `<small>${esc(hint)}</small>` : ''}</div>`;
  }
  function schedFldDelta(key, label, dcVal, minDC, maxDC, hint) {
    const dv = dToDisp(dcVal);
    const chg = isSchedKeyEdited(key) ? ' cell-changed' : '';
    return `<div class="fld${chg}" data-sfwrap="${esc(key)}"><div class="fld-label-row"><label>${esc(label)} (${uLabel()})</label><span class="fld-cur" data-scur="${esc(key)}">${esc(dv)} ${uLabel()}</span>${aboutBtn(`sched.${key}`, label, uLabel() + ' diff')}</div><input type="number" data-sdelta="${esc(key)}" min="${dToDisp(minDC)}" max="${dToDisp(maxDC)}" step="0.1" value="${esc(dv)}">${hint ? `<small>${esc(hint)}</small>` : ''}</div>`;
  }
  function schedFldBool(key, label, checked, hint) {
    const chg = isSchedKeyEdited(key) ? ' cell-changed' : '';
    return `<div class="fld${chg}" data-sfwrap="${esc(key)}"><div class="fld-label-row"><span class="fld-cur" data-scur="${esc(key)}">${checked ? 'ON' : 'OFF'}</span>${aboutBtn(`sched.${key}`, label, 'ON / OFF')}</div><label class="chk"><input type="checkbox" data-sbool="${esc(key)}" ${checked ? 'checked' : ''}><span>${esc(label)}</span></label>${hint ? `<small class="mut">${esc(hint)}</small>` : ''}</div>`;
  }

  function renderSchedule() {
    if (!ADAPTER.caps.supportsSchedule) {
      const cfg = savedSettings;
      const age = getLiveAgeDays();
      const dayTarget = cfg && !cfg.uninitialized ? fmtTemp(cfg.target_c) : 'UNAVAILABLE';
      const st = state || {};
      return `
        <div class="scada-hero">
          <div>
            <div style="font-size:16px;font-weight:700">45-Day Poultry Growth Schedule${simTag()}</div>
            <div class="kpi-chips">
              <span class="chip warn">NOT AVAILABLE IN CLOUD MODE</span>
              <span class="chip">Owner: MYIR Board (<code>schedule_45d.json</code>)</span>
              <span class="chip">Synced Age: ${age != null ? `Day ${age}` : 'Not set'}</span>
            </div>
          </div>
        </div>
        <div class="card sec-card">
          <div class="note-box" style="margin-top:0">
            <b>NOT AVAILABLE IN CLOUD MODE:</b> The 45-Day Automatic Poultry Management Schedule (all 45 day profiles, placement-date 24h rollover timer, pause/resume, manual day correction, and 3-layer schedule overrides) runs and persists exclusively on the local MYIR Zynq-7000 board (<code>/api/schedule</code> in Local USB / Ethernet HMI). Cloud Apps Script does not store or mutate the 45-day schedule.
          </div>
          <div class="grid-2" style="margin-top:10px">
            <div class="card">
              <h3>Synced Flock Context from Board</h3>
              <div class="interlock-row"><span>Controller Phase / Stage</span><span class="mono">${esc(st.phase || 'NORMAL')} · Stage ${esc(st.stage ?? '—')}</span></div>
              <div class="interlock-row"><span>Flock Start Date</span><span class="mono">${esc(cfg?.flock_start_date || 'Not set / Uninitialized')}</span></div>
              <div class="interlock-row"><span>Current Effective Target</span><span class="mono">${esc(dayTarget)}</span></div>
              <div class="interlock-row"><span>Age Curve Points</span><span class="mono">${Array.isArray(cfg?.curve) ? cfg.curve.length : 0}</span></div>
            </div>
            <div class="card">
              <h3>Board-Only Schedule Controls</h3>
              <p class="mut">${esc(ADAPTER.getUiCopy().scheduleCloudHelp)}</p>
              <div class="row">
                <button type="button" disabled>Save 45-Day Plan (Local HMI Only)</button>
                <button type="button" disabled>Start / Pause Schedule (Local HMI Only)</button>
              </div>
            </div>
          </div>
        </div>
      `;
    }
    if (!draftSched || !savedSched) {
      return '<div class="card"><h3>Loading 45-Day Farm Schedule from MYIR board…</h3></div>';
    }
    const sc = savedSched;
    const ds = draftSched;
    const d = ds.days[schedSelectedDay - 1] || ds.days[0];
    const remSec = liveSchedRemainingSec();
    const statusCls = sc.status === 'RUNNING' ? 'ok' : (sc.status === 'PAUSED' ? 'warn' : (sc.status === 'COMPLETED' ? 'info' : ''));
    const showExtDays = schedShowExtraDays || sc.current_day > 42 || schedSelectedDay > 42;
    const planDaysCount = showExtDays ? 45 : 42;
    const curDayLbl = sc.current_day >= 1 ? `Day ${sc.current_day} / ${planDaysCount}` : (sc.auto_armed ? 'Pre-Placement (Day 0)' : 'Not Started');
    const progPct = sc.status === 'COMPLETED' ? 100 : (sc.current_day >= 1 ? Math.min(100, Math.round((sc.current_day / planDaysCount) * 1000) / 10) : 0);
    const activeDayObj = sc.current_day >= 1 ? sc.days[sc.current_day - 1] : null;
    const nextDayNum = sc.current_day >= 1 ? (sc.current_day < 45 ? sc.current_day + 1 : null) : 1;
    const nextDayObj = nextDayNum ? sc.days[nextDayNum - 1] : null;
    const ovr = sc.overrides || { active: false, count: 0, items: [] };
    const dayOpts = Array.from({ length: 45 }, (_, i) => `<option value="${i + 1}">Day ${i + 1} (${esc(ds.days[i].production_phase)}, ${esc(fmtTemp(ds.days[i].target_c))})</option>`).join('');

    const dayChangedCount = (idx) => {
      const a = ds.days[idx], b = sc.days[idx];
      if (!a || !b) return 0;
      return JSON.stringify(a) === JSON.stringify(b) ? 0 : 1;
    };
    const totalEditedDays = ds.days.reduce((n, _, idx) => n + dayChangedCount(idx), 0);

    const visibleDays = ds.days.slice(0, planDaysCount).filter((item, idx) => {
      if (schedTableFilter === 'changed') return dayChangedCount(idx) > 0;
      if (schedTableFilter === 'brooding') return item.day <= 7;
      if (schedTableFilter === 'growing') return item.day >= 8 && item.day <= 28;
      if (schedTableFilter === 'finisher') return item.day >= 29;
      return true;
    });

    const grpEq = (x, y, keys) => !!x && !!y && keys.every((k) => JSON.stringify(x[k]) === JSON.stringify(y[k]));
    const cellCls = (item, keys) => {
      const sd = sc.days[item.day - 1];
      const pd = item.day > 1 ? ds.days[item.day - 2] : null;
      const changedSaved = !grpEq(item, sd, keys);
      const diffPrev = schedDiffPrevMode && pd && !grpEq(item, pd, keys);
      return [changedSaved ? 'cell-changed' : '', diffPrev ? 'cell-diff-base' : ''].filter(Boolean).join(' ');
    };
    const stageName = (day) => (day <= 7 ? 'Brooding' : day <= 14 ? 'Early Gr' : day <= 21 ? 'Growing' : day <= 28 ? 'Develop' : day <= 35 ? 'Finish' : day <= 42 ? 'Final' : 'Extended');

    const tblRowsHtml = visibleDays.map((item) => {
      const isSel = item.day === schedSelectedDay;
      const isActive = sc.current_day === item.day && sc.status !== 'NOT_STARTED';
      const isMod = !grpEq(item, sc.days[item.day - 1], ['label', 'production_phase', 'target_c', 'critical_c', 'rh_enable', 'rh_high_pct', 'pad_rh_block_enable', 'pad_rh_block_pct', 'fan_count', 'fan_mode', 'cycle_on_s', 'cycle_off_s', 'fogger_enable', 'fogger_on_above_c', 'rooftop_enable', 'rooftop_on_above_c', 'pad_enable', 'pad_hot_above_c', 'pad_min_fans', 'heater_enable', 'heater_on_below_c', 'heater_off_below_c', 'heater_max_fans', 'lights', 'pad_pulse_on_s', 'pad_pulse_off_s', 'sump_debounce_s', 'fans']);
      const trCls = [isSel ? 'is-sel' : '', isActive ? 'is-active' : '', isMod ? 'is-edited' : ''].filter(Boolean).join(' ');
      return `
        <tr class="${trCls}" data-pick-sday="${item.day}">
          <td>
            <b>Day ${item.day}</b>${isActive ? ' <span class="badge ok">LIVE</span>' : ''}${isMod ? ' <span class="badge warn">EDITED</span>' : ''}
            <span class="sched-cell-sub">${esc(stageName(item.day))} · ${esc(item.label || '')}</span>
          </td>
          <td class="${cellCls(item, ['target_c', 'critical_c'])}">
            <b>${esc(fmtTemp(item.target_c))}</b>
            <span class="sched-cell-sub">Crit ${esc(fmtTemp(item.critical_c))}</span>
          </td>
          <td class="${cellCls(item, ['rh_enable', 'rh_high_pct', 'pad_rh_block_enable', 'pad_rh_block_pct'])}">
            ${item.rh_enable ? `Shift >=${esc(item.rh_high_pct)}%` : 'Shift OFF'}
            <span class="sched-cell-sub">${item.pad_rh_block_enable ? `Stop >=${esc(item.pad_rh_block_pct)}%` : 'No RH stop'}</span>
          </td>
          <td class="${cellCls(item, ['fan_count', 'fan_mode', 'cycle_on_s', 'cycle_off_s', 'fans'])}">
            ${esc(item.fan_count)} · ${esc(item.fan_mode.toUpperCase())}
            <span class="sched-cell-sub">${esc(item.cycle_on_s)}s/${esc(item.cycle_off_s)}s cyc</span>
          </td>
          <td class="${cellCls(item, ['fogger_enable', 'fogger_on_above_c', 'fogger_pulse_on_s', 'fogger_rh_block_pct'])}">
            <span class="badge ${item.fogger_enable ? 'info' : ''}">${item.fogger_enable ? 'ON' : 'OFF'}</span>
            <span class="sched-cell-sub">+${esc(dToDisp(item.fogger_on_above_c))}${uLabel()} · RH&lt;${esc(item.fogger_rh_block_pct)}%</span>
          </td>
          <td class="${cellCls(item, ['rooftop_enable', 'rooftop_on_above_c'])}">
            <span class="badge ${item.rooftop_enable ? 'info' : ''}">${item.rooftop_enable ? 'ON' : 'OFF'}</span>
            <span class="sched-cell-sub">+${esc(dToDisp(item.rooftop_on_above_c))}${uLabel()}</span>
          </td>
          <td class="${cellCls(item, ['pad_enable', 'pad_hot_above_c', 'pad_min_fans'])}">
            <span class="badge ${item.pad_enable ? 'info' : ''}">${item.pad_enable ? 'ON' : 'OFF'}</span>
            <span class="sched-cell-sub">+${esc(dToDisp(item.pad_hot_above_c))}${uLabel()} · &ge;${esc(item.pad_min_fans)}f</span>
          </td>
          <td class="${cellCls(item, ['heater_enable', 'heater_on_below_c', 'heater_off_below_c', 'heater_max_fans'])}">
            <span class="badge ${item.heater_enable ? 'warn' : ''}">${item.heater_enable ? 'ON' : 'OFF'}</span>
            <span class="sched-cell-sub">-${esc(dToDisp(item.heater_on_below_c))}${uLabel()} · &le;${esc(item.heater_max_fans)}f</span>
          </td>
          <td class="${cellCls(item, ['lights'])}">
            ${(item.lights || []).length} Win
            <span class="sched-cell-sub">${(item.lights || []).slice(0, 1).map((w) => `${minToHHMM(w.on_min)}-${minToHHMM(w.off_min)}`).join('') || 'Lights OFF'}</span>
          </td>
          <td class="${cellCls(item, ['pad_pulse_on_s', 'pad_pulse_off_s', 'sump_debounce_s'])}">
            ${item.pad_pulse_on_s ? `${esc(item.pad_pulse_on_s)}/${esc(item.pad_pulse_off_s)}s` : 'Cont'}
            <span class="sched-cell-sub">Float ${esc(item.sump_debounce_s)}s</span>
          </td>
          <td>
            <div style="display:flex;gap:4px">
              <button type="button" data-pick-sday="${item.day}" style="padding:4px 8px;min-height:28px;font-size:11px">Edit</button>
              <button type="button" data-row-copy="${item.day}" style="padding:4px 8px;min-height:28px;font-size:11px" title="Copy Day ${item.day} into currently opened Day ${schedSelectedDay}">Copy→D${schedSelectedDay}</button>
              <button type="button" class="dng" data-row-reset="${item.day}" style="padding:4px 8px;min-height:28px;font-size:11px" title="Reset Day ${item.day}">Reset</button>
            </div>
          </td>
        </tr>
      `;
    }).join('') || '<tr><td colspan="11" class="mut">No days match the selected filter.</td></tr>';

    const mobCardsHtml = visibleDays.map((item) => {
      const isSel = item.day === schedSelectedDay;
      const isMod = dayChangedCount(item.day - 1) > 0;
      return `
        <div class="sched-mob-card ${isSel ? 'is-sel' : ''} ${isMod ? 'is-edited' : ''}" data-pick-sday="${item.day}">
          <div class="card-hdr">
            <b>Day ${item.day} (${esc(stageName(item.day))})</b>
            <span>${isMod ? '<span class="badge warn">EDITED</span> ' : ''}<span class="badge info">${esc(fmtTemp(item.target_c))}</span></span>
          </div>
          <div class="mut" style="font-size:11.5px">Fans: ${esc(item.fan_count)} (${esc(item.fan_mode.toUpperCase())}) · Pad: ${item.pad_enable ? 'ON' : 'OFF'} · Fog: ${item.fogger_enable ? 'ON' : 'OFF'} · Roof: ${item.rooftop_enable ? 'ON' : 'OFF'} · Heat: ${item.heater_enable ? 'ON' : 'OFF'} · Lights: ${(item.lights || []).length}</div>
        </div>
      `;
    }).join('');

    const cmpAObj = ds.days[(schedCmpA || 1) - 1] || ds.days[0];
    const cmpBObj = ds.days[(schedCmpB || 2) - 1] || ds.days[0];
    const cmpRows = compareSchedDays(cmpAObj, cmpBObj, !schedCmpOnlyDiffs);
    const cmpTableHtml = cmpRows.length ? `
      <div style="overflow-x:auto">
        <table class="sched-cmp-tbl">
          <thead><tr><th>Group</th><th>Setting</th><th>Day ${schedCmpA}</th><th>Day ${schedCmpB}</th></tr></thead>
          <tbody>
            ${cmpRows.map((r) => `
              <tr class="${r.diff ? 'row-diff' : ''}">
                <td>${esc(r.group)}</td>
                <td>${esc(r.label)}</td>
                <td class="mono">${esc(r.aVal)}</td>
                <td class="mono">${esc(r.bVal)}</td>
              </tr>
            `).join('')}
          </tbody>
        </table>
      </div>
    ` : `<div class="mut">Day ${schedCmpA} and Day ${schedCmpB} are identical across all 10 parameter groups.</div>`;

    const fanRowsHtml = (d.fans || []).map((f, idx) => `
      <div class="tbl-row">
        <div><b>Fan ${f.id}</b></div>
        <div class="fld"><div class="fld-label-row"><label class="chk" style="min-height:36px"><input type="checkbox" data-sfan="installed" data-idx="${idx}" ${f.installed ? 'checked' : ''}><span>Installed</span></label>${aboutBtn(`fan.${f.id}`, `Day ${schedSelectedDay} Fan ${f.id}`, 'Installed')}</div></div>
        <div class="fld"><div class="fld-label-row"><label>Role</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Role`, 'TEMP / CYCLE')}</div><select data-sfan="role" data-idx="${idx}"><option value="TEMP" ${f.role === 'TEMP' ? 'selected' : ''}>TEMP</option><option value="CYCLE" ${f.role === 'CYCLE' ? 'selected' : ''}>CYCLE</option></select></div>
        <div class="fld"><div class="fld-label-row"><label>Mode</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Mode`, 'AUTO / MANUAL')}</div><select data-sfan="mode" data-idx="${idx}"><option value="AUTO" ${f.mode === 'AUTO' ? 'selected' : ''}>AUTO</option><option value="MANUAL_ON" ${f.mode === 'MANUAL_ON' ? 'selected' : ''}>MANUAL_ON</option><option value="MANUAL_OFF" ${f.mode === 'MANUAL_OFF' ? 'selected' : ''}>MANUAL_OFF</option></select></div>
        <div class="fld"><div class="fld-label-row"><label>Group</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Group`, '0..4')}</div><input type="number" data-sfan="group" data-idx="${idx}" min="0" max="4" step="1" value="${esc(f.group)}"></div>
        <div class="fld"><div class="fld-label-row"><label>Offset (${uLabel()})</label>${aboutBtn(`fan.${f.id}`, `Fan ${f.id} Offset`, uLabel())}</div><input type="number" data-sfan-off="${idx}" min="${dToDisp(-5)}" max="${dToDisp(5)}" step="0.1" value="${esc(dToDisp(f.offset_c))}"></div>
      </div>
    `).join('');

    const lightRowsHtml = (d.lights || []).map((w, idx) => `
      <div class="tbl-row">
        <div class="fld"><div class="fld-label-row"><label>Window ${idx + 1} Lights ON</label>${aboutBtn('sched.lights', 'Lights ON Time', 'HH:MM')}</div><input type="time" data-slwin-on="${idx}" value="${minToHHMM(w.on_min)}"></div>
        <div class="fld"><div class="fld-label-row"><label>Window ${idx + 1} Lights OFF</label>${aboutBtn('sched.lights', 'Lights OFF Time', 'HH:MM')}</div><input type="time" data-slwin-off="${idx}" value="${minToHHMM(w.off_min)}"></div>
        <div><button type="button" class="dng" data-del-slwin="${idx}">Remove Entry</button></div>
      </div>
    `).join('') || '<div class="mut">No lighting windows on this day (lights off in AUTO). Tap + Add Light Window to create one.</div>';

    const evHtml = (sc.events || []).slice(0, 25).map((e) => `
      <div class="interlock-row">
        <span><b class="mono">${esc(e.code)}</b> ${e.day ? `<span class="chip">D${esc(e.day)}</span>` : ''} — ${esc(e.text)}</span>
        <span class="mut mono">${esc(fmtTs(e.ts))}</span>
      </div>
    `).join('') || '<div class="mut">No 45-day schedule events recorded yet.</div>';

    const ovrHtml = ovr.active
      ? (ovr.items || []).map((it) => `
          <div class="interlock-row">
            <span><b>${esc(it.label)}</b> <span class="mut">(${esc(it.layer)})</span></span>
            <span class="mono warn">Plan: ${esc(it.planned)} · Live: ${esc(it.actual)}</span>
          </div>
        `).join('')
      : '<div class="mut">No active manual overrides — live controller matches Layer 2 active daily settings.</div>';

    const schedReadOnly = !ADAPTER.canAdmin();
    const roDis = schedReadOnly ? 'disabled' : '';
    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">45-Day Poultry Growth Schedule Table${simTag()}</div>
          <div class="kpi-chips">
            <span class="chip ${statusCls}" id="schedStatusChip">Status: ${esc(sc.status)}</span>
            <span class="chip info">Mode: ${sc.mode === 'auto' ? 'AUTOMATIC (Placement Date)' : 'MANUAL'}</span>
            <span class="chip">${esc(curDayLbl)}</span>
            <span class="chip ${ovr.active ? 'warn' : 'ok'}">${ovr.active ? `${esc(ovr.count)} Manual Override(s)` : 'Scheduled Control'}</span>
            ${ADAPTER.caps.isCloud ? `<span class="chip ${schedReadOnly ? 'warn' : 'ok'}">${schedReadOnly ? 'READ ONLY (Admin Key Required)' : 'CLOUD ADMIN UNLOCKED'}</span>` : ''}
          </div>
        </div>
        <div class="row" style="margin-top:0">
          <button type="button" id="schedPreset45Btn" class="pri" ${roDis}>Load Standard 45-Day Plan</button>
          <button type="button" id="schedRefreshBtn">${ADAPTER.caps.isCloud ? 'Sync Cloud' : 'Sync Board'}</button>
          ${sc.status === 'RUNNING' ? `<button type="button" id="schedPauseBtn" ${roDis}>Pause Schedule</button>` : ''}
          ${sc.status === 'PAUSED' ? `<button type="button" class="okb" id="schedResumeBtn" ${roDis}>Resume Schedule</button>` : ''}
          ${sc.current_day >= 1 ? `<button type="button" class="pri" id="schedRestoreBtn" ${roDis}>Restore Scheduled Settings</button>` : ''}
          ${(sc.status === 'RUNNING' || sc.status === 'PAUSED' || sc.auto_armed) ? `<button type="button" class="dng" id="schedCancelBtn" ${roDis}>Cancel Schedule</button>` : ''}
        </div>
      </div>

      ${ADAPTER.caps.isCloud ? `<div class="${schedReadOnly ? 'warn-box' : 'ok-box'}" style="margin-top:8px">${schedReadOnly ? '<b>Read-Only 45-Day View:</b> Sign in with the <b>Admin Access Key</b> in Cloud Mode to edit Day 1–45 settings, save templates, start/arm Placement Date, pause/resume, or jump days.' : '<b>Cloud Admin Mode:</b> Full 45-Day Growth Schedule editing &amp; lifecycle control unlocked. Active day targets sync to the MYIR controller.'}</div>` : ''}
      ${schedValErrors.length ? `<div class="err-box"><b>Fix validation errors:</b><ul style="margin:6px 0 0 18px;padding:0">${schedValErrors.map((e) => `<li>${esc(e)}</li>`).join('')}</ul></div>` : ''}

      <section class="card sec-card">
        <div class="sec-head">
          <h2>Interactive ${planDaysCount}-Day Settings Table (Main Planner)</h2>
          <span class="mut">Tap any row to open all 9 setting groups for that day (never starts equipment)</span>
        </div>

        <div class="sched-tbl-toolbar">
          <div class="filter-bar" style="margin:0">
            <button type="button" class="${schedTableFilter === 'all' ? 'act' : ''}" data-stblflt="all">All (${planDaysCount})</button>
            <button type="button" class="${schedTableFilter === 'changed' ? 'act' : ''}" data-stblflt="changed">Changed (${totalEditedDays})</button>
            <button type="button" class="${schedTableFilter === 'brooding' ? 'act' : ''}" data-stblflt="brooding">Brooding 1–7</button>
            <button type="button" class="${schedTableFilter === 'growing' ? 'act' : ''}" data-stblflt="growing">Growth 8–28</button>
            <button type="button" class="${schedTableFilter === 'finisher' ? 'act' : ''}" data-stblflt="finisher">Finish 29–45</button>
          </div>
          <div class="row" style="margin:0">
            <button type="button" class="${schedDiffPrevMode ? 'act' : ''}" id="schedDiffPrevBtn">Highlight Diffs vs Prev Day: ${schedDiffPrevMode ? 'ON' : 'OFF'}</button>
            <button type="button" id="schedToggleExtBtn">${showExtDays ? 'Show 42-Day View (1–42)' : 'Show Full 45 Days (1–45)'}</button>
            <button type="button" id="schedMobViewBtn">${schedMobCards ? 'Show Full Table' : 'Mobile Card View'}</button>
          </div>
        </div>

        <div class="sched-tbl-wrap ${schedMobCards ? 'is-card-hidden' : ''}">
          <table class="sched-tbl" aria-label="45-Day Poultry Settings Table">
            <thead>
              <tr>
                <th><div class="sched-th-inner"><span>Day</span>${aboutBtn('sched.label', 'Day & Stage Row', '1..45')}</div></th>
                <th><div class="sched-th-inner"><span>1. Temp</span>${aboutBtn('s.target_c', '1. Temperature', uLabel())}</div></th>
                <th><div class="sched-th-inner"><span>2. Humidity</span>${aboutBtn('s.rh_high_pct', '2. Humidity', '%RH')}</div></th>
                <th><div class="sched-th-inner"><span>3. Fans</span>${aboutBtn('s.fan_mode', '3. Fans', 'Count/Mode')}</div></th>
                <th><div class="sched-th-inner"><span>4. Fogger</span>${aboutBtn('s.fogger_enable', '4. Fogger', 'ON/OFF')}</div></th>
                <th><div class="sched-th-inner"><span>5. Rooftop</span>${aboutBtn('s.rooftop_enable', '5. Rooftop Cooling', 'ON/OFF')}</div></th>
                <th><div class="sched-th-inner"><span>6. Cool Pad</span>${aboutBtn('s.pad_enable', '6. Cooling Pads', 'ON/OFF')}</div></th>
                <th><div class="sched-th-inner"><span>7. Heating</span>${aboutBtn('s.heater_enable', '7. Heating', 'ON/OFF')}</div></th>
                <th><div class="sched-th-inner"><span>8. Lighting</span>${aboutBtn('s.lights', '8. Lighting', 'Windows')}</div></th>
                <th><div class="sched-th-inner"><span>9. Water</span>${aboutBtn('s.pad_pulse_on_s', '9. Water Management', 'Pulse/Float')}</div></th>
                <th>Actions</th>
              </tr>
            </thead>
            <tbody>${tblRowsHtml}</tbody>
          </table>
        </div>
        <div class="sched-mob-cards ${schedMobCards ? 'is-card-view' : ''}">${mobCardsHtml}</div>

        <div class="filter-bar" style="margin-top:10px">
          <button type="button" id="schedPrevDayBtn" ${schedSelectedDay <= 1 ? 'disabled' : ''}>◀ Prev Day</button>
          <button type="button" class="act" id="schedNextDayBtn" ${schedSelectedDay >= 45 ? 'disabled' : ''}>Next Day (Auto-Copy) ▶</button>
          <label class="chk" style="min-height:36px; padding:4px 8px">
            <input type="checkbox" id="schedAutoCopyChk" ${schedAutoCopyNext ? 'checked' : ''}>
            <span>Auto-copy Day N → untouched Day N+1</span>
          </label>
          <select id="schedCopyFromSel" style="width:auto; max-width:210px">${dayOpts.replace(`value="${schedCopyFromDay}"`, `value="${schedCopyFromDay}" selected`)}</select>
          <button type="button" id="schedCopyFromBtn">Copy → Day ${schedSelectedDay}</button>
          <button type="button" id="schedCascadeBtn">Cascade D${schedSelectedDay} → D${schedSelectedDay + 1}..${planDaysCount}</button>
          <button type="button" id="schedSeedLiveBtn">Load Current Shed → D${schedSelectedDay}</button>
          <button type="button" class="dng" id="schedResetDayBtn">Reset Day ${schedSelectedDay}</button>
        </div>

        <div class="card" id="schedDayEditor" style="margin-top:10px; background:var(--soft)">
          <div class="card-hdr">
            <h3>Day ${schedSelectedDay} — All 10 Setting Groups (${esc(stageName(schedSelectedDay))})</h3>
            <span class="badge ${dayChangedCount(schedSelectedDay - 1) ? 'warn' : (schedTouchedDays.has(schedSelectedDay) ? 'ok' : '')}">${dayChangedCount(schedSelectedDay - 1) ? 'Modified vs Saved' : (schedTouchedDays.has(schedSelectedDay) ? 'Synced / Reviewed' : 'Saved Default')}</span>
          </div>
          <div class="form-grid">
            <div class="fld${isSchedKeyEdited('label') ? ' cell-changed' : ''}">
              <div class="fld-label-row"><label>Day Name / Label</label>${aboutBtn('sched.label', 'Day Label', 'Text')}</div>
              <input type="text" data-stext="label" maxlength="47" value="${esc(d.label || `Day ${d.day}`)}">
            </div>
            <div class="fld${isSchedKeyEdited('production_phase') ? ' cell-changed' : ''}">
              <div class="fld-label-row"><label>Growth Stage</label>${aboutBtn('p.production_phase', 'Day Growth Stage', 'Stage')}</div>
              <select data-sselect="production_phase">
                <option value="brooding" ${d.production_phase === 'brooding' ? 'selected' : ''}>Brooding (Warm Chicks)</option>
                <option value="growing" ${d.production_phase === 'growing' ? 'selected' : ''}>Growing</option>
                <option value="finisher" ${d.production_phase === 'finisher' ? 'selected' : ''}>Finisher</option>
                <option value="layer" ${d.production_phase === 'layer' ? 'selected' : ''}>Layer</option>
                <option value="breeder" ${d.production_phase === 'breeder' ? 'selected' : ''}>Breeder</option>
              </select>
            </div>
          </div>

          <details class="sched-subsec" open>
            <summary>1. Temperature (Goal ${esc(fmtTemp(d.target_c))} · Crit ${esc(fmtTemp(d.critical_c))})</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldTemp('target_c', 'Target Shed Temperature', d.target_c, 10, 45, 'Daily comfort goal')}
              ${schedFldTemp('critical_c', 'Emergency High Temp Limit', d.critical_c, 15, 60, 'Forces all fans ON if reached')}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Temperature Staging &amp; Deadbands</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldDelta('critical_hyst_c', 'Emergency release deadband', d.critical_hyst_c, 0, 10, '0..10 °C')}
                ${schedFldDelta('temp_step_c', 'Fan stage temperature step', d.temp_step_c, 0.1, 10, '0.1..10 °C per step')}
                ${schedFldDelta('temp_hyst_c', 'Fan stage stop deadband', d.temp_hyst_c, 0, 10, '0..10 °C')}
                ${schedFldNum('temp_min_on_s', 'Temp fan minimum ON (s)', d.temp_min_on_s, 0, 3600, 1)}
                ${schedFldNum('temp_min_off_s', 'Temp fan minimum OFF (s)', d.temp_min_off_s, 0, 3600, 1)}
                ${schedFldNum('temp_start_delay_s', 'Stage start delay (s)', d.temp_start_delay_s, 0, 3600, 1)}
                ${schedFldNum('temp_rotate_s', 'Fan rotation interval (s)', d.temp_rotate_s, 0, 604800, 60)}
                ${schedFldBool('temp_rotate', 'Rotate temp fans evenly', d.temp_rotate)}
                ${schedFldBool('use_age_curve', 'Use age curve override', d.use_age_curve, 'Normally OFF in daily planner')}
              </div>
            </details>
          </details>

          <details class="sched-subsec">
            <summary>2. Humidity (High-RH Shift ${d.rh_enable ? `>=${esc(d.rh_high_pct)}%` : 'OFF'} · Cutoff ${d.pad_rh_block_enable ? `>=${esc(d.pad_rh_block_pct)}%` : 'OFF'})</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldBool('rh_enable', 'High-Humidity Cooling Boost', d.rh_enable)}
              ${schedFldNum('rh_high_pct', 'High humidity limit (%RH)', d.rh_high_pct, 0, 100, 0.5)}
              ${schedFldBool('pad_rh_block_enable', 'Stop Cooling Pad When Too Humid', d.pad_rh_block_enable)}
              ${schedFldNum('pad_rh_block_pct', 'Humidity Cutoff Limit (%RH)', d.pad_rh_block_pct, 0, 100, 0.5)}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Humidity Shifts &amp; Dry Cycle</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldNum('rh_hyst_pct', 'Humidity release band (%RH)', d.rh_hyst_pct, 0, 50, 0.5)}
                ${schedFldDelta('rh_target_shift_c', 'Target reduction on High RH', d.rh_target_shift_c, 0, 10)}
                ${schedFldBool('pad_dry_enable', 'Low-RH dry pad wetting', d.pad_dry_enable)}
                ${schedFldTemp('pad_dry_min_temp_c', 'Dry-run min house temp', d.pad_dry_min_temp_c, 0, 50)}
                ${schedFldNum('pad_dry_rh_on_pct', 'Dry cycle start RH (%RH)', d.pad_dry_rh_on_pct, 0, 100, 0.5)}
                ${schedFldNum('pad_dry_rh_off_pct', 'Dry cycle stop RH (%RH)', d.pad_dry_rh_off_pct, 0, 100, 0.5)}
              </div>
            </details>
          </details>

          <details class="sched-subsec">
            <summary>3. Fans (${esc(d.fan_count)} fans · ${esc(d.fan_mode.toUpperCase())})</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldNum('fan_count', 'Installed Fan Channels', d.fan_count, 1, 16, 1, '1..16 fans wired')}
              <div class="fld${isSchedKeyEdited('fan_mode') ? ' cell-changed' : ''}">
                <div class="fld-label-row"><label>Main Fan Control Mode</label>${aboutBtn('sched.fan_mode', 'Fan Strategy', 'TEMP / CYCLE')}</div>
                <select data-sselect="fan_mode">
                  <option value="temp" ${d.fan_mode === 'temp' ? 'selected' : ''}>Temperature Staging (Auto Cool)</option>
                  <option value="cycle" ${d.fan_mode === 'cycle' ? 'selected' : ''}>Cycle Timer (Fresh Air)</option>
                </select>
              </div>
              ${schedFldNum('cycle_on_s', 'Fresh-Air Fan ON Time (s)', d.cycle_on_s, 1, 604800, 1)}
              ${schedFldNum('cycle_off_s', 'Fresh-Air Fan OFF Pause (s)', d.cycle_off_s, 0, 604800, 1)}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Fan 1–16 Entries &amp; Stagger Timers</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldNum('cycle_stagger_s', 'Fan stagger delay (s)', d.cycle_stagger_s, 0, 600, 1)}
                ${schedFldDelta('cycle_hot_above_c', 'Cycle heat boost above target', d.cycle_hot_above_c, 0.1, 20)}
                ${schedFldDelta('cycle_hot_hyst_c', 'Cycle heat boost deadband', d.cycle_hot_hyst_c, 0, 10)}
                ${schedFldNum('cycle_hot_fans', 'Extra cycle hot fans', d.cycle_hot_fans, 0, d.fan_count || 16, 1)}
              </div>
              <div class="fan-grid" style="margin-top:10px">${fanRowsHtml}</div>
            </details>
          </details>

          <details class="sched-subsec">
            <summary>4. Fogger (Independent: ${d.fogger_enable ? 'ON' : 'OFF'} · +${esc(dToDisp(d.fogger_on_above_c))}${uLabel()})</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldBool('fogger_enable', 'Allow Independent Fogger', d.fogger_enable, 'Spray interior mist independently from cooling pads')}
              ${schedFldDelta('fogger_on_above_c', 'Fogger ON Above Target', d.fogger_on_above_c, 0, 20)}
              ${schedFldBool('fogger_rh_block_enable', 'Stop Fogger If Too Humid', d.fogger_rh_block_enable)}
              ${schedFldNum('fogger_rh_block_pct', 'Fogger Humidity Stop (%RH)', d.fogger_rh_block_pct, 0, 100, 0.5)}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Fogger Spray Pulse &amp; Deadband</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldDelta('fogger_hyst_c', 'Fogger stop deadband', d.fogger_hyst_c, 0, 10)}
                ${schedFldNum('fogger_pulse_on_s', 'Fogger spray ON (s)', d.fogger_pulse_on_s, 0, 3600, 1)}
                ${schedFldNum('fogger_pulse_off_s', 'Fogger pause OFF (s)', d.fogger_pulse_off_s, 0, 3600, 1)}
              </div>
            </details>
          </details>

          <details class="sched-subsec">
            <summary>5. Rooftop Cooling (Independent: ${d.rooftop_enable ? 'ON' : 'OFF'} · +${esc(dToDisp(d.rooftop_on_above_c))}${uLabel()})</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldBool('rooftop_enable', 'Allow Independent Rooftop Cooling', d.rooftop_enable, 'Exterior roof cooling independent from indoor pads & foggers')}
              ${schedFldDelta('rooftop_on_above_c', 'Rooftop ON Above Target', d.rooftop_on_above_c, 0, 20)}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Rooftop Deadband &amp; Timers</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldDelta('rooftop_hyst_c', 'Rooftop stop deadband', d.rooftop_hyst_c, 0, 10)}
                ${schedFldNum('rooftop_min_on_s', 'Min ON time (s)', d.rooftop_min_on_s, 0, 3600, 1)}
                ${schedFldNum('rooftop_min_off_s', 'Min OFF rest (s)', d.rooftop_min_off_s, 0, 3600, 1)}
              </div>
            </details>
          </details>

          <details class="sched-subsec">
            <summary>6. Cooling Pads (Pad ${d.pad_enable ? 'ENABLED' : 'OFF'} · +${esc(dToDisp(d.pad_hot_above_c))}${uLabel()})</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldBool('pad_enable', 'Enable Cooling Pad', d.pad_enable, 'Water wall evaporative pad permission')}
              ${schedFldDelta('pad_hot_above_c', 'Cooling Pad ON Above Target', d.pad_hot_above_c, 0, 20)}
              ${schedFldNum('pad_min_fans', 'Minimum Fans Running First', d.pad_min_fans, 0, d.fan_count || 16, 1)}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Cooling Pad Triggers &amp; Airflow Delay</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldBool('pad_hot_enable', 'Relative above-target trigger', d.pad_hot_enable)}
                ${schedFldDelta('pad_hot_hyst_c', 'Cooling pad stop deadband', d.pad_hot_hyst_c, 0, 10)}
                ${schedFldBool('pad_abs_temp_enable', 'Absolute max temp trigger', d.pad_abs_temp_enable)}
                ${schedFldTemp('pad_temp_limit_c', 'Absolute pad temp limit', d.pad_temp_limit_c, 0, 60)}
                ${schedFldNum('pad_airflow_delay_s', 'Airflow wait before pump (s)', d.pad_airflow_delay_s, 0, 600, 1)}
              </div>
            </details>
          </details>

          <details class="sched-subsec">
            <summary>7. Heating (Heater ${d.heater_enable ? 'ON' : 'OFF'} · Max Fans ${esc(d.heater_max_fans)})</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldBool('heater_enable', 'Shed Heater Allowed', d.heater_enable, 'Allow brooder heating if shed gets cold')}
              ${schedFldDelta('heater_on_below_c', 'Heater Turn ON Below Target', d.heater_on_below_c, 0.1, 20)}
              ${schedFldDelta('heater_off_below_c', 'Heater Turn OFF Below Target', d.heater_off_below_c, -5, 20)}
              ${schedFldNum('heater_max_fans', 'Max Fans Allowed While Heating', d.heater_max_fans, 0, d.fan_count || 16, 1)}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Heater Min ON/OFF &amp; Safety Timers</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldNum('heater_min_on_s', 'Heater minimum run time (s)', d.heater_min_on_s, 0, 3600, 1)}
                ${schedFldNum('heater_min_off_s', 'Heater purge rest time (s)', d.heater_min_off_s, 0, 3600, 1)}
                ${schedFldNum('heater_max_on_s', 'Heater max single run (s)', d.heater_max_on_s, 0, 86400, 10)}
              </div>
            </details>
          </details>

          <details class="sched-subsec">
            <summary>8. Lighting (${(d.lights || []).length}/4 daily light windows)</summary>
            <div class="row" style="justify-content:space-between; margin-top:8px">
              <span class="mut">Daily clock ON/OFF times in AUTO light mode</span>
              <button type="button" id="addSchedLwinBtn" ${(d.lights || []).length >= 4 ? 'disabled' : ''}>+ Add Light Window</button>
            </div>
            <div style="margin-top:8px">${lightRowsHtml}</div>
          </details>

          <details class="sched-subsec">
            <summary>9. Water Management (Pulse ${d.pad_pulse_on_s ? `${d.pad_pulse_on_s}s ON/${d.pad_pulse_off_s}s OFF` : 'Continuous'} · Float ${esc(d.sump_debounce_s)}s)</summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldNum('pad_pulse_on_s', 'Water Pump ON Pulse (s)', d.pad_pulse_on_s, 0, 3600, 1, '0 = nonstop')}
              ${schedFldNum('pad_pulse_off_s', 'Water Pump OFF Pause (s)', d.pad_pulse_off_s, 0, 3600, 1, 'Drain/soak pause')}
            </div>
            <details class="more-settings" style="margin-top:8px">
              <summary><span>More Settings — Sump Tank Float &amp; Water Safety</span><span class="badge info">Hidden by Default</span></summary>
              <div class="form-grid" style="margin-top:8px">
                ${schedFldNum('sump_debounce_s', 'Water Tank Float Delay (s)', d.sump_debounce_s, 0, 600, 1, 'Stops false low-water alarm from splashes')}
              </div>
            </details>
          </details>

          <details class="more-settings" style="margin-top:10px">
            <summary><span>More Settings — Alarm Thresholds, Sensors &amp; Safety Bounds (Hidden by Default)</span><span class="badge info">Tap to Expand</span></summary>
            <div class="form-grid" style="margin-top:8px">
              ${schedFldBool('ff_enable', 'Enable fast temp rise alarm', d.ff_enable)}
              ${schedFldNum('ff_window_s', 'Fast rise window (s)', d.ff_window_s, 1, 7200, 10)}
              ${schedFldDelta('ff_rise_c', 'Fast rise threshold', d.ff_rise_c, 0.1, 10)}
              ${schedFldNum('fb_on_s', 'Sensor-loss failback ON (s)', d.fb_on_s, 1, 86400, 5)}
              ${schedFldNum('fb_off_s', 'Sensor-loss failback OFF (s)', d.fb_off_s, 0, 86400, 5)}
              ${schedFldTemp('safe_min_c', 'Safe Minimum Temp Limit', d.safe_min_c, -20, 50)}
              ${schedFldTemp('safe_max_c', 'Safe Maximum Temp Limit', d.safe_max_c, 0, 80)}
              ${schedFldNum('sensor_lost_s', 'Sensor lost timeout (s)', d.sensor_lost_s, 1, 3600, 1)}
              ${schedFldNum('sensor_recover_s', 'Sensor recovery debounce (s)', d.sensor_recover_s, 0, 3600, 1)}
              ${schedFldNum('sample_interval_s', 'Log sample interval (s)', d.sample_interval_s, 1, 86400, 1)}
              ${schedFldNum('manual_default_s', 'Default manual override (s)', d.manual_default_s, 10, 86400, 60)}
              ${schedFldNum('manual_max_s', 'Max manual override (s)', d.manual_max_s, 60, 86400, 60)}
              ${schedFldBool('alarm_banner', 'Show top alarm banner', d.alarm_banner)}
              ${schedFldBool('alarm_sound', 'Play offline alarm tone', d.alarm_sound)}
              ${schedFldBool('alarm_auto_show', 'Switch to Alarms on new alarm', d.alarm_auto_show)}
            </div>
          </details>
        </div>

        <div class="savebar">
          <div>
            <b id="schedDirtyStatus">${schedDirty ? '<span class="warn">Unsaved Farm Schedule changes</span>' : '<span class="ok">Farm Schedule synced with MYIR board</span>'}</b>
            <div class="mut" id="schedMetaStatus">Version v${esc(sc.version || 1)} · Unsaved modified days: ${totalEditedDays}/${planDaysCount}</div>
          </div>
          <div class="row" style="margin-top:0">
            <button type="button" id="schedDiscardBtn" ${!schedDirty || schedSaving ? 'disabled' : ''}>Discard Draft</button>
            <button type="button" class="pri" id="schedSaveAllBtn" ${!connected || schedSaving || schedReadOnly ? 'disabled' : ''}>${schedSaving ? 'Saving…' : 'Save Farm Schedule'}</button>
          </div>
        </div>
      </section>

      <section class="card sec-card" style="margin-top:10px">
        <div class="sec-head">
          <div style="display:flex;align-items:center;gap:8px"><h2>Compare Any Two Days (Side-by-Side Matrix)</h2>${aboutBtn('sched.compare', 'Compare Any Two Days', 'Diff Table')}</div>
          <label class="chk" style="min-height:30px;padding:3px 8px">
            <input type="checkbox" id="schedCmpDiffChk" ${schedCmpOnlyDiffs ? 'checked' : ''}>
            <span>Show differences only</span>
          </label>
        </div>
        <div class="row" style="margin-top:0">
          <select id="schedCmpASel" style="flex:1;min-width:130px">${Array.from({ length: 45 }, (_, i) => `<option value="${i + 1}" ${schedCmpA === i + 1 ? 'selected' : ''}>Day ${i + 1}</option>`).join('')}</select>
          <span class="mut">vs</span>
          <select id="schedCmpBSel" style="flex:1;min-width:130px">${Array.from({ length: 45 }, (_, i) => `<option value="${i + 1}" ${schedCmpB === i + 1 ? 'selected' : ''}>Day ${i + 1}</option>`).join('')}</select>
        </div>
        <div style="margin-top:8px">${cmpTableHtml}</div>
      </section>

      <details class="more-settings" style="margin-top:10px">
        <summary><span>Schedule Status, Placement Date, Manual Day Control &amp; 3-Layer Overrides</span><span class="badge info">${ovr.active ? `${esc(ovr.count)} Override(s)` : esc(curDayLbl)}</span></summary>
        <section class="card sec-card" style="margin-top:8px">
          <div class="grid">
            <div class="card"><h3>Current Bird Day</h3><div class="big ${sc.status === 'RUNNING' ? 'ok' : ''}">${esc(curDayLbl)}</div><div class="mut">Last Applied: ${sc.last_applied_day ? `Day ${esc(sc.last_applied_day)}` : 'None'}</div></div>
            <div class="card"><h3>Placement Start (IST)</h3><div class="big" style="font-size:17px">${esc((sc.start_datetime || sc.placement_datetime || 'Not configured').replace('T', ' '))}</div><div class="mut">Mode: <b>${sc.mode === 'auto' ? 'Automatic Placement-Date' : 'Manual Start'}</b></div></div>
            <div class="card"><h3>Next Day In</h3><div class="big info" id="schedCountdown">${remSec != null ? esc(fmtDur(remSec)) : '—'}</div><div class="mut">${sc.status === 'PAUSED' ? 'Paused (timer frozen)' : (sc.auto_armed ? 'Countdown to Day 1' : '24h cycle on MYIR board')}</div></div>
            <div class="card"><h3>Last Saved</h3><div class="big" style="font-size:15px">${sc.last_saved_ts ? esc(fmtTs(sc.last_saved_ts)) : 'Not saved yet'}</div><div class="mut">Plan v${esc(sc.version || 1)}</div></div>
          </div>
          <div style="margin-top:10px">
            <div class="row" style="justify-content:space-between; margin-top:0">
              <b style="font-size:12px">Cycle Progress (${planDaysCount}-Day View)</b>
              <span class="mono mut">${esc(progPct)}% (Day ${esc(sc.current_day || 0)} of ${planDaysCount})</span>
            </div>
            <div class="sched-progress-track"><div class="sched-progress-fill" style="width:${esc(progPct)}%"></div></div>
          </div>
          <div class="grid" style="margin-top:10px">
            ${renderSchedDaySummaryHtml(activeDayObj, 'Today Active Settings (Layer 2)')}
            ${renderSchedDaySummaryHtml(nextDayObj, nextDayNum ? `Tomorrow Preview (Day ${nextDayNum})` : 'Next Day Preview')}
          </div>
          <div class="form-grid" style="margin-top:10px">
            <div class="fld">
              <div class="fld-label-row"><label>Schedule Start Mode</label>${aboutBtn('s.flock_start_date', 'Schedule Start Mode', 'Auto / Manual')}</div>
              <select id="schedModeSel">
                <option value="auto" ${ds.mode === 'auto' ? 'selected' : ''}>Automatic Placement-Date Mode (Default)</option>
                <option value="manual" ${ds.mode === 'manual' ? 'selected' : ''}>Manual Mode</option>
              </select>
            </div>
            ${ds.mode === 'auto' ? `
              <div class="fld">
                <div class="fld-label-row"><label>Chick Placement Date &amp; Time (IST +05:30)</label>${aboutBtn('s.flock_start_date', 'Placement Date & Time', 'IST Date/Time')}</div>
                <input type="datetime-local" id="schedPlaceDt" value="${esc(ds.placement_datetime || '')}">
              </div>
            ` : `
              <div class="fld">
                <div class="fld-label-row"><label>Manual Starting Day (1..45)</label>${aboutBtn('s.flock_start_date', 'Manual Starting Day', 'Day 1..45')}</div>
                <select id="schedManualStartDay">${Array.from({ length: 45 }, (_, i) => `<option value="${i + 1}" ${Number(ds.manual_start_day) === i + 1 ? 'selected' : ''}>Day ${i + 1}</option>`).join('')}</select>
              </div>
            `}
            <div class="fld">
              <label>Start / Arm Schedule</label>
              <button type="button" class="okb" id="schedStartBtn" ${roDis}>${ds.mode === 'auto' ? 'Start / Arm Placement Schedule' : 'Start Manual Schedule'}</button>
            </div>
            <div class="fld">
              <label>Manual Day Correction (with confirmation)</label>
              <div class="row" style="margin-top:0; flex-wrap:nowrap">
                <select id="schedJumpDaySel">${Array.from({ length: 45 }, (_, i) => `<option value="${i + 1}" ${(sc.current_day || schedSelectedDay) === i + 1 ? 'selected' : ''}>Day ${i + 1}</option>`).join('')}</select>
                <button type="button" id="schedSetDayBtn" ${roDis}>Apply Day</button>
              </div>
            </div>
          </div>
          <div class="sched-layers" style="margin-top:10px">
            <div class="sched-layer-box"><b>Layer 1: Planned Schedule</b><div class="mut">Stored in <code>schedule_45d.json</code>.</div></div>
            <div class="sched-layer-box layer2"><b>Layer 2: Active Daily Settings</b><div class="mut">${sc.current_day >= 1 ? `Active Day ${sc.current_day} pushed to controller.` : 'Waiting for Day 1 start.'}</div></div>
            <div class="sched-layer-box layer3"><b>Layer 3: Temporary Manual Overrides</b><div class="mut">${ovr.active ? `${ovr.count} temporary override(s) active.` : 'None active.'}</div></div>
          </div>
          <div style="margin-top:8px">${ovrHtml}</div>
        </section>
      </details>

      <section class="card sec-card" style="margin-top:10px">
        <div class="sec-head"><h2>Schedule Event History</h2><span class="mut">Persistent audit trail (starts, advances, manual corrections, pauses, restores)</span></div>
        ${evHtml}
      </section>
    `;
  }

  function bindScheduleHandlers() {
    if (!draftSched) return;
    const ds = draftSched;
    const d = ds.days[schedSelectedDay - 1];

    const refreshLiveCountdownDom = () => {
      const el = $('#schedCountdown');
      const rem = liveSchedRemainingSec();
      if (el) el.textContent = rem != null ? fmtDur(rem) : '—';
    };

    const refBtn = $('#schedRefreshBtn');
    if (refBtn) refBtn.onclick = async () => {
      await loadScheduleFromBoard(!schedDirty);
      render();
    };

    const modeSel = $('#schedModeSel');
    if (modeSel) modeSel.onchange = () => {
      ds.mode = modeSel.value === 'manual' ? 'manual' : 'auto';
      updateSchedDirtyFlag();
      render();
    };
    const plDt = $('#schedPlaceDt');
    if (plDt) plDt.onchange = () => {
      ds.placement_datetime = plDt.value;
      updateSchedDirtyFlag();
    };
    const mStart = $('#schedManualStartDay');
    if (mStart) mStart.onchange = () => {
      ds.manual_start_day = Number(mStart.value || 1);
      updateSchedDirtyFlag();
    };

    const selectDay = (nextDay) => {
      const target = Math.max(1, Math.min(45, Number(nextDay)));
      if (target > 42) schedShowExtraDays = true;
      if (schedAutoCopyNext && target === schedSelectedDay + 1 && !schedTouchedDays.has(target)) {
        const src = ds.days[schedSelectedDay - 1];
        const copied = clone(src);
        copied.day = target;
        if (!copied.label || copied.label === `Day ${src.day}`) copied.label = `Day ${target}`;
        ds.days[target - 1] = copied;
        schedTouchedDays.add(target);
        updateSchedDirtyFlag();
        showCmd(`Copied Day ${schedSelectedDay} settings into Day ${target} for editing.`, 'ok');
      }
      schedSelectedDay = target;
      schedCmpA = target;
      schedCmpB = target < 45 ? target + 1 : 44;
      render();
    };

    const preset45Btn = $('#schedPreset45Btn');
    if (preset45Btn) preset45Btn.onclick = async () => {
      const ok = await showConfirmModal(
        'Load Standard 45-Day Plan',
        'Populate Days 1–45 with a full broiler climate/fan/cooling/heating/lighting plan? Review in the table and click Save 45-Day Plan to store on the board.',
        'Load 45-Day Plan'
      );
      if (!ok) return;
      ds.days = Array.from({ length: 45 }, (_, idx) => {
        const day = idx + 1;
        const base = defaultSchedDay(day);
        const tgt = Math.max(20.0, Math.round((33.0 - idx * 0.295) * 2) / 2);
        base.target_c = tgt;
        base.critical_c = Math.round((tgt + 6.0) * 10) / 10;
        base.use_age_curve = false;
        if (day <= 7) {
          base.production_phase = 'brooding';
          base.label = `Brooding D${day}`;
          base.fan_count = 4;
          base.fan_mode = 'cycle';
          base.cycle_on_s = 30;
          base.cycle_off_s = 270;
          base.heater_enable = true;
          base.heater_on_below_c = 2.0;
          base.heater_off_below_c = 0.5;
          base.heater_max_fans = 1;
          base.pad_enable = false;
          base.fogger_enable = false;
          base.rooftop_enable = false;
          base.lights = [{ on_min: day <= 3 ? 0 : 60, off_min: 1380 }];
        } else if (day <= 14) {
          base.production_phase = 'brooding';
          base.label = `Early Grow D${day}`;
          base.fan_count = 6;
          base.fan_mode = 'temp';
          base.cycle_on_s = 60;
          base.cycle_off_s = 240;
          base.heater_enable = day <= 10;
          base.heater_on_below_c = 2.5;
          base.heater_off_below_c = 1.0;
          base.pad_enable = false;
          base.fogger_enable = false;
          base.rooftop_enable = true;
          base.rooftop_on_above_c = 3.0;
          base.lights = [{ on_min: 240, off_min: 1320 }];
        } else if (day <= 28) {
          base.production_phase = 'growing';
          base.label = `Growing D${day}`;
          base.fan_count = day <= 21 ? 10 : 12;
          base.fan_mode = 'temp';
          base.temp_step_c = 0.8;
          base.heater_enable = false;
          base.rh_enable = true;
          base.rh_high_pct = 70.0;
          base.pad_enable = true;
          base.pad_hot_above_c = 3.0;
          base.pad_min_fans = 3;
          base.pad_rh_block_enable = true;
          base.pad_rh_block_pct = 85.0;
          base.rooftop_enable = true;
          base.rooftop_on_above_c = 2.0;
          base.fogger_enable = day >= 21;
          base.fogger_on_above_c = 4.0;
          base.lights = [{ on_min: 240, off_min: 1320 }];
        } else {
          base.production_phase = 'finisher';
          base.label = `Finisher D${day}`;
          base.fan_count = day <= 35 ? 14 : 16;
          base.fan_mode = 'temp';
          base.temp_step_c = 0.6;
          base.heater_enable = false;
          base.rh_enable = true;
          base.rh_high_pct = 70.0;
          base.pad_enable = true;
          base.pad_hot_above_c = 2.5;
          base.pad_min_fans = 4;
          base.pad_rh_block_enable = true;
          base.pad_rh_block_pct = 85.0;
          base.rooftop_enable = true;
          base.rooftop_on_above_c = 2.0;
          base.fogger_enable = true;
          base.fogger_on_above_c = 3.5;
          base.fogger_pulse_on_s = 20;
          base.fogger_pulse_off_s = 100;
          base.lights = [{ on_min: 240, off_min: 1380 }];
        }
        base.fans = Array.from({ length: 16 }, (_, fi) => ({
          id: fi + 1,
          installed: fi < base.fan_count,
          role: (day <= 7 && fi < 2) ? 'CYCLE' : 'TEMP',
          mode: 'AUTO',
          group: fi % 4,
          offset_c: 0.0
        }));
        schedTouchedDays.add(day);
        return base;
      });
      schedShowExtraDays = true;
      updateSchedDirtyFlag();
      showCmd('Loaded Standard 45-Day Broiler Plan into draft. Tap Save 45-Day Plan to store on board.', 'ok');
      render();
    };

    const toggleExtBtn = $('#schedToggleExtBtn');
    if (toggleExtBtn) toggleExtBtn.onclick = () => { schedShowExtraDays = !schedShowExtraDays; render(); };

    $$('[data-stblflt]').forEach((b) => { b.onclick = () => { schedTableFilter = b.dataset.stblflt; render(); }; });
    const diffPrevBtn = $('#schedDiffPrevBtn');
    if (diffPrevBtn) diffPrevBtn.onclick = () => { schedDiffPrevMode = !schedDiffPrevMode; render(); };
    const mobViewBtn = $('#schedMobViewBtn');
    if (mobViewBtn) mobViewBtn.onclick = () => { schedMobCards = !schedMobCards; render(); };
    const cmpDiffChk = $('#schedCmpDiffChk');
    if (cmpDiffChk) cmpDiffChk.onchange = () => { schedCmpOnlyDiffs = cmpDiffChk.checked; render(); };

    $$('[data-row-copy]').forEach((b) => {
      b.onclick = (ev) => {
        ev.stopPropagation();
        const fromD = Number(b.dataset.rowCopy);
        const copied = clone(ds.days[fromD - 1]);
        copied.day = schedSelectedDay;
        copied.label = `Day ${schedSelectedDay}`;
        ds.days[schedSelectedDay - 1] = copied;
        schedTouchedDays.add(schedSelectedDay);
        updateSchedDirtyFlag();
        showCmd(`Copied Day ${fromD} settings into Day ${schedSelectedDay}.`, 'ok');
        render();
      };
    });
    $$('[data-row-reset]').forEach((b) => {
      b.onclick = async (ev) => {
        ev.stopPropagation();
        const targetD = Number(b.dataset.rowReset);
        const ok = await showConfirmModal('Reset Day Settings', `Reset Day ${targetD} to saved/default controller profile?`, `Reset Day ${targetD}`, true);
        if (!ok) return;
        ds.days[targetD - 1] = clone(savedSched.days[targetD - 1] || defaultSchedDay(targetD));
        schedTouchedDays.add(targetD);
        updateSchedDirtyFlag();
        showCmd(`Restored Day ${targetD} to saved board values.`, 'ok');
        render();
      };
    });

    $$('[data-pick-sday]').forEach((b) => { b.onclick = () => selectDay(Number(b.dataset.pickSday)); });
    const prevBtn = $('#schedPrevDayBtn');
    if (prevBtn) prevBtn.onclick = () => { if (schedSelectedDay > 1) { schedSelectedDay--; schedCmpA = schedSelectedDay; schedCmpB = Math.min(45, schedSelectedDay + 1); render(); } };
    const nextBtn = $('#schedNextDayBtn');
    if (nextBtn) nextBtn.onclick = () => { if (schedSelectedDay < 45) selectDay(schedSelectedDay + 1); };
    const autoChk = $('#schedAutoCopyChk');
    if (autoChk) autoChk.onchange = () => { schedAutoCopyNext = autoChk.checked; };

    const copySel = $('#schedCopyFromSel');
    if (copySel) copySel.onchange = () => { schedCopyFromDay = Number(copySel.value || 1); };
    const copyBtn = $('#schedCopyFromBtn');
    if (copyBtn) copyBtn.onclick = () => {
      const fromD = Number($('#schedCopyFromSel')?.value || schedCopyFromDay || 1);
      const copied = clone(ds.days[fromD - 1]);
      copied.day = schedSelectedDay;
      copied.label = `Day ${schedSelectedDay}`;
      ds.days[schedSelectedDay - 1] = copied;
      schedTouchedDays.add(schedSelectedDay);
      updateSchedDirtyFlag();
      showCmd(`Copied Day ${fromD} into Day ${schedSelectedDay}.`, 'ok');
      render();
    };

    const cascadeBtn = $('#schedCascadeBtn');
    if (cascadeBtn) cascadeBtn.onclick = async () => {
      if (schedSelectedDay >= 45) return;
      const ok = await showConfirmModal('Cascade Daily Settings', `Copy Day ${schedSelectedDay} settings forward into Days ${schedSelectedDay + 1}..45?`, 'Cascade Forward', false);
      if (!ok) return;
      const src = ds.days[schedSelectedDay - 1];
      for (let i = schedSelectedDay + 1; i <= 45; i++) {
        const c = clone(src);
        c.day = i;
        c.label = `Day ${i}`;
        ds.days[i - 1] = c;
        schedTouchedDays.add(i);
      }
      updateSchedDirtyFlag();
      showCmd(`Cascaded Day ${schedSelectedDay} through Day 45.`, 'ok');
      render();
    };

    const seedLiveBtn = $('#schedSeedLiveBtn');
    if (seedLiveBtn) seedLiveBtn.onclick = () => {
      if (!savedSettings) return;
      const s = savedSettings;
      const p = savedProfile || defaultProfile();
      const target = clone(d);
      target.production_phase = p.production_phase || target.production_phase;
      ['target_c', 'critical_c', 'critical_hyst_c', 'temp_step_c', 'temp_hyst_c',
        'temp_min_on_s', 'temp_min_off_s', 'temp_start_delay_s', 'temp_rotate', 'temp_rotate_s',
        'use_age_curve', 'fan_count', 'fan_mode', 'cycle_on_s', 'cycle_off_s', 'cycle_stagger_s',
        'cycle_hot_above_c', 'cycle_hot_hyst_c', 'cycle_hot_fans', 'rh_enable', 'rh_high_pct',
        'rh_hyst_pct', 'rh_target_shift_c', 'pad_rh_block_enable', 'pad_rh_block_pct',
        'pad_dry_enable', 'pad_dry_rh_on_pct', 'pad_dry_rh_off_pct', 'pad_enable',
        'pad_hot_enable', 'pad_hot_above_c', 'pad_hot_hyst_c', 'pad_abs_temp_enable',
        'pad_temp_limit_c', 'pad_min_fans', 'pad_airflow_delay_s', 'pad_dry_min_temp_c',
        'pad_pulse_on_s', 'pad_pulse_off_s', 'sump_debounce_s', 'heater_enable',
        'heater_on_below_c', 'heater_off_below_c', 'heater_min_on_s', 'heater_min_off_s',
        'heater_max_on_s', 'heater_max_fans',
        'fogger_enable', 'fogger_on_above_c', 'fogger_hyst_c', 'fogger_rh_block_enable',
        'fogger_rh_block_pct', 'fogger_pulse_on_s', 'fogger_pulse_off_s',
        'rooftop_enable', 'rooftop_on_above_c', 'rooftop_hyst_c',
        'rooftop_min_on_s', 'rooftop_min_off_s',
        'ff_enable', 'ff_window_s', 'ff_rise_c',
        'fb_on_s', 'fb_off_s', 'safe_min_c', 'safe_max_c', 'sensor_lost_s',
        'sensor_recover_s', 'sample_interval_s', 'manual_default_s', 'manual_max_s'
      ].forEach((k) => { if (s[k] !== undefined) target[k] = clone(s[k]); });
      target.fans = normFans(s, null);
      target.lights = clone(s.lights || []);
      target.alarm_banner = !!p.alarm_banner;
      target.alarm_sound = !!p.alarm_sound;
      target.alarm_auto_show = !!p.alarm_auto_show;
      ds.days[schedSelectedDay - 1] = target;
      schedTouchedDays.add(schedSelectedDay);
      updateSchedDirtyFlag();
      showCmd(`Loaded current board settings into Day ${schedSelectedDay}.`, 'ok');
      render();
    };

    const resetDayBtn = $('#schedResetDayBtn');
    if (resetDayBtn) resetDayBtn.onclick = async () => {
      const ok = await showConfirmModal('Reset Day Settings', `Reset Day ${schedSelectedDay} to factory controller defaults?`, 'Reset Day', true);
      if (!ok) return;
      ds.days[schedSelectedDay - 1] = defaultSchedDay(schedSelectedDay);
      schedTouchedDays.add(schedSelectedDay);
      updateSchedDirtyFlag();
      showCmd(`Reset Day ${schedSelectedDay} to defaults.`, 'ok');
      render();
    };

    const cmpA = $('#schedCmpASel');
    if (cmpA) cmpA.onchange = () => { schedCmpA = Number(cmpA.value || 1); render(); };
    const cmpB = $('#schedCmpBSel');
    if (cmpB) cmpB.onchange = () => { schedCmpB = Number(cmpB.value || 2); render(); };

    // Field bindings for selected day
    const markTouched = () => {
      schedTouchedDays.add(schedSelectedDay);
      updateSchedDirtyFlag();
      const stEl = $('#schedDirtyStatus');
      if (stEl) stEl.innerHTML = schedDirty ? '<span class="warn">Unsaved 45-Day Schedule changes</span>' : '<span class="ok">45-Day Schedule synced with MYIR board</span>';
      const disc = $('#schedDiscardBtn');
      if (disc) disc.disabled = !schedDirty || schedSaving;
    };
    const syncSchedFieldHighlight = (key) => {
      const wrap = $(`[data-sfwrap="${key}"]`);
      if (wrap) wrap.classList.toggle('cell-changed', isSchedKeyEdited(key));
    };
    const updateSchedCur = (key, txt) => {
      const el = $(`[data-scur="${key}"]`);
      if (el) el.textContent = txt;
      syncSchedFieldHighlight(key);
    };
    $$('[data-stext]').forEach((el) => {
      el.oninput = () => {
        const key = el.dataset.stext;
        d[key] = el.value;
        syncSchedFieldHighlight(key);
        markTouched();
      };
    });
    $$('[data-sselect]').forEach((el) => {
      el.onchange = () => {
        d[el.dataset.sselect] = el.value;
        markTouched();
        render();
      };
    });
    $$('[data-sday]').forEach((el) => {
      el.oninput = () => {
        const key = el.dataset.sday;
        d[key] = Number(el.value);
        const curEl = $(`[data-scur="${key}"]`);
        const unitMatch = curEl ? /\s+([^\d.\-+]+)$/.exec(curEl.textContent) : null;
        updateSchedCur(key, unitMatch ? `${el.value} ${unitMatch[1]}` : `${el.value}`);
        markTouched();
      };
    });
    $$('[data-stemp]').forEach((el) => {
      el.oninput = () => {
        const key = el.dataset.stemp;
        const c = dispToC(el.value);
        if (!Number.isNaN(c)) {
          d[key] = c;
          updateSchedCur(key, `${el.value} ${uLabel()}`);
          markTouched();
        }
      };
    });
    $$('[data-sdelta]').forEach((el) => {
      el.oninput = () => {
        const key = el.dataset.sdelta;
        const dc = dispToD(el.value);
        if (!Number.isNaN(dc)) {
          d[key] = dc;
          updateSchedCur(key, `${el.value} ${uLabel()}`);
          markTouched();
        }
      };
    });
    $$('[data-sbool]').forEach((el) => {
      el.onchange = () => {
        const key = el.dataset.sbool;
        d[key] = el.checked;
        updateSchedCur(key, el.checked ? 'ON' : 'OFF');
        markTouched();
      };
    });
    $$('[data-sfan]').forEach((el) => {
      const ev = el.type === 'number' ? 'input' : 'change';
      el.addEventListener(ev, () => {
        const idx = Number(el.dataset.idx);
        const k = el.dataset.sfan;
        d.fans[idx][k] = el.type === 'checkbox' ? el.checked : (el.type === 'number' ? Number(el.value) : el.value);
        markTouched();
      });
    });
    $$('[data-sfan-off]').forEach((el) => {
      el.oninput = () => {
        const idx = Number(el.dataset.sfanOff);
        const dc = dispToD(el.value);
        if (!Number.isNaN(dc)) { d.fans[idx].offset_c = dc; markTouched(); }
      };
    });

    const addLwin = $('#addSchedLwinBtn');
    if (addLwin) addLwin.onclick = () => {
      if ((d.lights || []).length < 4) { d.lights.push({ on_min: 360, off_min: 1080 }); markTouched(); render(); }
    };
    $$('[data-del-slwin]').forEach((b) => {
      b.onclick = () => { d.lights.splice(Number(b.dataset.delSlwin), 1); markTouched(); render(); };
    });
    $$('[data-slwin-on]').forEach((el) => {
      el.onchange = () => { const m = hhmmToMin(el.value); if (!Number.isNaN(m)) { d.lights[Number(el.dataset.slwinOn)].on_min = m; markTouched(); } };
    });
    $$('[data-slwin-off]').forEach((el) => {
      el.onchange = () => { const m = hhmmToMin(el.value); if (!Number.isNaN(m)) { d.lights[Number(el.dataset.slwinOff)].off_min = m; markTouched(); } };
    });

    const discBtn = $('#schedDiscardBtn');
    if (discBtn) discBtn.onclick = () => {
      draftSched = clone(savedSched);
      schedDirty = false;
      schedValErrors = [];
      showCmd('Discarded unsaved 45-day schedule changes.', 'warn');
      render();
    };

    const saveAllBtn = $('#schedSaveAllBtn');
    if (saveAllBtn) saveAllBtn.onclick = async () => {
      if (!ADAPTER.canAdmin()) { showCmd('Administrator key required to save the 45-Day Schedule.', 'warn'); return; }
      schedValErrors = validateScheduleDraft();
      if (schedValErrors.length) { render(); return; }
      if (savedSched.configured) {
        const ok = await showConfirmModal(
          'Overwrite Saved 45-Day Schedule',
          ADAPTER.caps.isCloud
            ? 'An existing 45-Day Farm Schedule is saved in Cloud Admin. Save and overwrite it with your current 45-day plan?'
            : 'An existing 45-Day Farm Schedule is already saved on the MYIR board. Save and overwrite it with your current 45-day plan?',
          'Overwrite & Save', false
        );
        if (!ok) return;
      }
      schedSaving = true;
      render();
      try {
        const payload = {
          base_version: savedSched.version,
          confirm_overwrite: true,
          mode: ds.mode,
          placement_datetime: ds.placement_datetime || '',
          manual_start_day: Number(ds.manual_start_day || 1),
          days: ds.days
        };
        const r = await apiFetch('/api/schedule', {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(payload)
        });
        if (r.ok && r.data) {
          await loadScheduleFromBoard(true);
          schedValErrors = [];
          showCmd(ADAPTER.caps.isCloud ? '45-Day Farm Schedule saved in Cloud Admin!' : '45-Day Farm Schedule saved cleanly to MYIR board!', 'ok');
        } else {
          showCmd(`Schedule save failed: ${r.data?.msg || r.status}`, 'err');
        }
      } finally {
        schedSaving = false;
        render();
      }
    };

    const startBtn = $('#schedStartBtn');
    if (startBtn) startBtn.onclick = async () => {
      if (!ADAPTER.canAdmin()) { showCmd('Administrator key required to start the 45-Day Schedule.', 'warn'); return; }
      if (ds.mode === 'auto' && !ds.placement_datetime) {
        showCmd('Enter Chick Placement Date & Time (IST) before starting automatic mode.', 'err');
        return;
      }
      if (schedDirty) {
        const saveFirst = await showConfirmModal(
          'Save Unsaved 45-Day Plan Before Starting?',
          'You have unsaved edits in the 45-Day Schedule. Save them to the MYIR board before starting?',
          'Save & Continue', false
        );
        if (!saveFirst) return;
        schedValErrors = validateScheduleDraft();
        if (schedValErrors.length) { render(); return; }
        const sr = await apiFetch('/api/schedule', {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            base_version: savedSched.version,
            confirm_overwrite: true,
            mode: ds.mode,
            placement_datetime: ds.placement_datetime || '',
            manual_start_day: Number(ds.manual_start_day || 1),
            days: ds.days
          })
        });
        if (!sr.ok) { showCmd(`Save failed: ${sr.data?.msg || sr.status}`, 'err'); return; }
        await loadScheduleFromBoard(true);
      }
      if (savedSched.status === 'RUNNING' || savedSched.status === 'PAUSED') {
        const ok = await showConfirmModal(
          'Restart Active Schedule',
          'A schedule is already active. Confirm restarting with the selected mode and start parameters?',
          'Restart Schedule', true
        );
        if (!ok) return;
      }
      const r = await apiFetch('/api/schedule/start', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          mode: ds.mode,
          placement_datetime: ds.placement_datetime || '',
          start_day: Number(ds.manual_start_day || 1),
          confirm: true
        })
      });
      if (r.ok && r.data) {
        await loadConfigFromBoard(true);
        showCmd(`Schedule started/armed (${r.data.status}${r.data.current_day ? ` · Day ${r.data.current_day}` : ''})!`, 'ok');
        render();
      } else {
        showCmd(`Start failed: ${r.data?.msg || r.status}`, 'err');
      }
    };

    const pauseBtn = $('#schedPauseBtn');
    if (pauseBtn) pauseBtn.onclick = async () => {
      const r = await apiFetch('/api/schedule/pause', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' });
      if (r.ok) { await loadScheduleFromBoard(!schedDirty); showCmd('Schedule paused.', 'warn'); render(); }
      else showCmd(`Pause failed: ${r.data?.msg || r.status}`, 'err');
    };

    const resumeBtn = $('#schedResumeBtn');
    if (resumeBtn) resumeBtn.onclick = async () => {
      const r = await apiFetch('/api/schedule/resume', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' });
      if (r.ok) { await loadConfigFromBoard(!schedDirty); showCmd('Schedule resumed.', 'ok'); render(); }
      else showCmd(`Resume failed: ${r.data?.msg || r.status}`, 'err');
    };

    const cancelBtn = $('#schedCancelBtn');
    if (cancelBtn) cancelBtn.onclick = async () => {
      const ok = await showConfirmModal(
        'Cancel Active Schedule',
        'Cancel the running/armed schedule? Your saved 45-day planned settings remain preserved.',
        'Cancel Schedule', true
      );
      if (!ok) return;
      const r = await apiFetch('/api/schedule/cancel', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ confirm: true }) });
      if (r.ok) { await loadScheduleFromBoard(!schedDirty); showCmd('Schedule cancelled (planned 45-day template preserved).', 'warn'); render(); }
      else showCmd(`Cancel failed: ${r.data?.msg || r.status}`, 'err');
    };

    const setDayBtn = $('#schedSetDayBtn');
    if (setDayBtn) setDayBtn.onclick = async () => {
      const td = Number($('#schedJumpDaySel')?.value || 1);
      const ok = await showConfirmModal(
        'Confirm Manual Day Correction',
        `Manually switch the schedule to Day ${td}? This will immediately apply Day ${td} settings to the controller and log the change in Event History.`,
        `Switch to Day ${td}`, true
      );
      if (!ok) return;
      const r = await apiFetch('/api/schedule/set_day', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ day: td, confirm: true }) });
      if (r.ok) { await loadConfigFromBoard(!schedDirty); showCmd(`Manual day correction applied: Day ${td}.`, 'ok'); render(); }
      else showCmd(`Manual day correction failed: ${r.data?.msg || r.status}`, 'err');
    };

    const restoreBtn = $('#schedRestoreBtn');
    if (restoreBtn) restoreBtn.onclick = async () => {
      const ok = await showConfirmModal(
        'Restore Scheduled Settings',
        `Re-apply Day ${savedSched.current_day} planned settings to the controller and release temporary fan/light/feeder manual overrides?`,
        'Restore Scheduled Settings', false
      );
      if (!ok) return;
      const r = await apiFetch('/api/schedule/restore', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' });
      if (r.ok) { await loadConfigFromBoard(!schedDirty); showCmd(`Restored Day ${savedSched.current_day} scheduled settings.`, 'ok'); render(); }
      else showCmd(`Restore failed: ${r.data?.msg || r.status}`, 'err');
    };

    refreshLiveCountdownDom();
  }

  function renderHelp() {
    const u = uLabel();
    const topics = [
      ['1. Overview Screen — Farm Health & Live Status', 'overview',
        'Shows shed warmth, air moisture, active power source, cooling fans, water cooling, and alarms in one glance. Green chips mean normal. Yellow/Red cards tell you clearly what needs attention.',
        'Example: If Fan Power shows 8 / 12 fans ON and Cooling Level is Step 8, ventilation is actively cooling the shed.'],
      ['2. Using the ⓘ About Info Button on Any Setting', 'settings',
        'Tap the round ⓘ button beside any switch, number, or slider to open a plain-English card explaining: What it is, Why poultry farmers use it, When to adjust it, Too High / Too Low effects, Unit, and Example.',
        'Example: Tap ⓘ next to Target Shed Temperature to see how changing it shifts fans, cooling pad, and heater together.'],
      ['3. Everyday Settings vs More Settings', 'settings',
        'Commonly changed controls (Target Temp, Fan Mode, Cooling Pad, Heater, Water Pump Pulse, Feeding, Lighting) are always shown directly in their own sections. Rarely changed engineering setup & backups stay neatly tucked inside "More Settings".',
        'Example: Open Shed Settings to update bird count or target temperature right away; tap More Settings only when calibrating or backing up.'],
      ['4. Cooling Fans & Air Circulation', 'ventilation',
        'Cycle Timer fans bring steady fresh air for young chicks (removes ammonia & moisture). Temperature Staging adds extra fans step by step as shed temperature rises above Target.',
        'Example: With Target 25 °C and Fan Step 1.0 °C, each 1 °C warmer turns on the next cooling fan group.'],
      ['5. Cooling Pad & Water Management', 'water',
        'Wets the shed cooling pads to chill hot outdoor air entering the house. Safety rules stop wetting when too humid (%RH cutoff) or when not enough exhaust fans are running to pull air through the pads.',
        'Example: Set 60 s ON / 180 s OFF water pump pulse so pads stay damp without overflowing water or soaking shed litter.'],
      ['6. Brooding & Shed Heating Protection', 'cooling_heating',
        'Keeps baby chicks warm during brooding and cool nights. Notice "Heater Protected" or "Too Many Exhaust Fans" is NORMAL safety behavior (prevents wasting gas/power when fans would suck heat straight outside) — it is NOT an alarm.',
        'Example: If you want heating with 2 fresh-air fans running, increase Max Fans While Heating to 2.'],
      ['7. Feeders (Main Feeder + Lines 1–5), GP OUT 1–5 & Lighting', 'feeders',
        'Main Feeder and Feeder Lines 1–5 appear in dashboard controls only when marked Installed (Manual ON/OFF only). GP OUT 1–5 supports Off, Manual, Timer, and Daily Schedule with E-stop safe OFF, and GPIO & Pin Map shows live Bank 35 pins + I2C0 SHT30.',
        'Example: Mark unused Feeder Lines as Not Installed in Settings -> Feeders, or check Board Diagnostics / GPIO & Pin Map for D-edge pin states.'],
      ['8. Using the 45-Day Poultry Growth Schedule', 'schedule',
        'Plans day-by-day temperature, fans, fogger, rooftop cooling, cooling pad, heating, lighting, and water across Days 1–45. Set Chick Placement Date once and the board advances days automatically every 24h.',
        'Example: Tap Load Standard 45-Day Plan or edit Day 1 settings, click Next Day (Auto-Copy) to copy forward, and Save 45-Day Plan.'],
      ['9. Main/EB & Generator Power Detection', 'power',
        'Input-only power detection monitors MAIN_EB_POWER_DETECT and GENERATOR_POWER_DETECT and raises change events/alerts if Main/EB or both supplies drop.',
        'Example: Green Available badge on Main/EB indicates utility electricity is present.'],
      ['10. Alarms & Simulation Safety Mode', 'alarms',
        'When [SIMULATED] appears, the controller runs with safe test readings so you can learn every screen, adjust draft values, and click ⓘ safely without moving real motors or relays.',
        'Example: Tap Mute 15 min on Alarms while you inspect a fan or float switch, then tap Acknowledge after checking.']
    ];

    return `
      <div class="scada-hero">
        <div>
          <div style="font-size:16px;font-weight:700">Help / How to Use This Poultry Controller${simTag()}</div>
          <div class="mut">Simple step-by-step farmer guide — <b>See it, Understand it, Adjust it.</b> Current unit: <b>${esc(u)}</b></div>
        </div>
        <button type="button" class="pri" data-jump-tab="overview">Back to Overview</button>
      </div>
      <section class="card sec-card">
        <div class="sec-head"><h2>Quick Golden Rules</h2><span class="mut">Read before changing shed controls</span></div>
        <div class="note-box ok" style="margin-top:0">
          <b>1. Look for &#9432; Everywhere:</b> Never guess what a number does — tap <b>&#9432;</b> next to any control for an instant explanation.<br>
          <b>2. No Surprise Saves:</b> Changing a box never changes the controller until you press <b>Save Settings</b> and confirm.<br>
          <b>3. Tapping Schedule Days Is Safe:</b> Opening any Day 1–42 only opens its settings editor — it never switches fans, heaters, or feeders on or off.
        </div>
      </section>
      <div class="help-grid">
        ${topics.map(([title, targetTab, body, ex]) => `
          <div class="help-card">
            <h3>${esc(title)}</h3>
            <p class="mut" style="margin:0; line-height:1.45">${esc(body)}</p>
            <div class="note-box" style="margin-top:auto">${esc(ex)}</div>
            <div class="row" style="margin-top:8px">
              <button type="button" data-jump-tab="${esc(targetTab)}">Open This Screen</button>
            </div>
          </div>
        `).join('')}
      </div>
    `;
  }

  document.addEventListener('keydown', (ev) => {
    if (ev.key === 'Escape') {
      const ab = $('#aboutModal');
      if (ab && !ab.hidden) ab.hidden = true;
      const cm = $('#confirmModal');
      if (cm && !cm.hidden && $('#confirmCancelBtn')) $('#confirmCancelBtn').click();
    }
  });

  function render() {
    updateBanners();
    const app = $('#app');
    const formTabs = [...FORM_TABS, 'schedule'];
    if (!state && !formTabs.includes(activeTab)) {
      if (lastErrKind === 'auth') {
        const isCloud = ADAPTER.caps.isCloud;
        const uiCopy = ADAPTER.getUiCopy();
        app.innerHTML = `
          <div class="card sec-card" style="max-width:520px; margin:16px auto">
            <div class="card-hdr"><h3>${isCloud ? 'Cloud Access Key Required' : 'Local HMI Access Key Required'}</h3><span class="badge bad">HTTP 401</span></div>
            <p class="mut">${uiCopy.authHelp}</p>
            <div class="fld" style="margin-top:10px">
              <label>${isCloud ? 'Cloud Access Key' : 'USB HMI Access Key'}</label>
              <div class="row" style="margin-top:0; flex-wrap:nowrap">
                <input type="password" id="authKeyInput" value="${esc(getKey())}" placeholder="${esc(uiCopy.authPlaceholder)}">
                <button type="button" id="authToggleBtn">Show</button>
              </div>
            </div>
            <div class="row" style="margin-top:12px">
              <button type="button" class="pri" id="authConnectBtn">${isCloud ? 'Connect to Cloud Backend' : 'Connect to MYIR Board'}</button>
              ${ADAPTER.caps.supportsDemoToggle ? '<button type="button" id="authDemoBtn">Offline Demo Mode</button>' : ''}
            </div>
          </div>`;
        if ($('#authDemoBtn') && $('#demoBtn')) $('#authDemoBtn').onclick = () => $('#demoBtn').click();
        const inp = $('#authKeyInput');
        const tBtn = $('#authToggleBtn');
        const cBtn = $('#authConnectBtn');
        if (tBtn && inp) tBtn.onclick = () => {
          const show = inp.type === 'password';
          inp.type = show ? 'text' : 'password';
          tBtn.textContent = show ? 'Hide' : 'Show';
        };
        const submitKey = () => {
          const v = (inp?.value || '').trim();
          if (!v) return;
          setKey(v);
          lastErrKind = null;
          retryDelayMs = 2000;
          cfgLoaded = false;
          pollNow();
        };
        if (cBtn) cBtn.onclick = submitKey;
        if (inp) inp.onkeydown = (ev) => { if (ev.key === 'Enter') submitKey(); };
        return;
      }
      if (lastErrKind === 'daemon_down') {
        const isCloud = ADAPTER.caps.isCloud;
        const uiCopy = ADAPTER.getUiCopy();
        app.innerHTML = isCloud
          ? `<div class="card"><h3>Cloud Backend Configuration Required</h3><p class="mut">Set <code>APPS_SCRIPT_URL</code> in <code>config.js</code> or switch to Offline Demo Mode to preview SIMULATED SCADA telemetry.</p><div class="row"><button type="button" class="pri" id="retryConnBtn">Retry</button>${ADAPTER.caps.supportsDemoToggle ? '<button type="button" id="offlineDemoBtn">Switch to Offline Demo Mode</button>' : ''}</div></div>`
          : `<div class="card"><h3>Board Controller Daemon Offline</h3><p class="mut">${uiCopy.daemonDownHtml}</p><div class="row"><button type="button" class="pri" id="retryConnBtn">Retry Now</button></div></div>`;
        if ($('#retryConnBtn')) $('#retryConnBtn').onclick = pollNow;
        if ($('#offlineDemoBtn') && $('#demoBtn')) $('#offlineDemoBtn').onclick = () => $('#demoBtn').click();
        return;
      }
      const uiCopyOff = ADAPTER.getUiCopy();
      app.innerHTML = ADAPTER.caps.isCloud
        ? `<div class="card"><h3>Cloud Status Unavailable</h3><p class="mut">Cannot reach Google Apps Script backend. Check internet access and your Apps Script access key, or preview using Offline Demo Mode.</p><div class="row"><button type="button" class="pri" id="retryConnBtn">Retry Now</button>${ADAPTER.caps.supportsDemoToggle ? '<button type="button" id="offlineDemoBtn">Switch to Offline Demo Mode (SIMULATED)</button>' : ''}</div></div>`
        : `<div class="card"><h3>Connecting to MYIR Board…</h3><p class="mut">${uiCopyOff.connectingHtml}</p><div class="row"><button type="button" class="pri" id="retryConnBtn">Retry Now</button></div></div>`;
      if ($('#retryConnBtn')) $('#retryConnBtn').onclick = pollNow;
      if ($('#offlineDemoBtn') && $('#demoBtn')) $('#offlineDemoBtn').onclick = () => $('#demoBtn').click();
      return;
    }
    if (activeTab === 'overview') app.innerHTML = renderOverview();
    else if (activeTab === 'monitoring') app.innerHTML = renderMonitoring();
    else if (activeTab === 'fans') app.innerHTML = renderFans();
    else if (activeTab === 'feeders') app.innerHTML = renderFeeders();
    else if (activeTab === 'ventilation') app.innerHTML = renderVentilation();
    else if (activeTab === 'climate') app.innerHTML = renderClimate();
    else if (activeTab === 'cooling_heating') app.innerHTML = renderCoolingHeating();
    else if (activeTab === 'water') app.innerHTML = renderWater();
    else if (activeTab === 'lighting') app.innerHTML = renderLighting();
    else if (activeTab === 'gp') app.innerHTML = renderGp();
    else if (activeTab === 'power') app.innerHTML = renderPower();
    else if (activeTab === 'schedule') app.innerHTML = renderSchedule();
    else if (activeTab === 'alarms') app.innerHTML = renderAlarms();
    else if (activeTab === 'events') app.innerHTML = renderEvents();
    else if (activeTab === 'settings') app.innerHTML = renderSettings();
    else if (activeTab === 'diagnostics') app.innerHTML = renderDiagnostics();
    else if (activeTab === 'help') app.innerHTML = renderHelp();
    else if (activeTab === 'autopilot') app.innerHTML = renderAutopilot();
    else if (activeTab === 'classic') app.innerHTML = renderClassic();
    else if (activeTab === 'program') app.innerHTML = renderProgram();
    else if (activeTab === 'relay') app.innerHTML = renderRelay();
    else if (activeTab === 'farm') app.innerHTML = renderFarm();

    $$('[data-about]').forEach((b) => {
      b.onclick = (ev) => {
        ev.preventDefault();
        ev.stopPropagation();
        openAboutModal(b.dataset.about, b.dataset.atitle || '', b.dataset.aunit || '');
      };
    });
    $$('[data-jump-tab]').forEach((b) => {
      b.onclick = () => switchTab(b.dataset.jumpTab);
    });

    const goSc = $('#goScheduleBtn');
    if (goSc) goSc.onclick = () => switchTab('schedule');
    const goS = $('#goSettingsBtn');
    if (goS) goS.onclick = () => switchTab('settings');
    const goF = $('#goFansBtn');
    if (goF) goF.onclick = () => switchTab('fans');

    $$('[data-jump-fan]').forEach((b) => {
      b.onclick = () => {
        openQuickCfgFan = Number(b.dataset.jumpFan);
        switchTab('fans');
      };
    });

    const lb = $('#lightBtn');
    if (lb) lb.onclick = () => sendCommand({ cmd: 'set_light_mode', value: $('#lightSel').value }, `Light ${$('#lightSel').value}`);

    $$('[data-fogger-cmd]').forEach((b) => {
      b.onclick = () => {
        const v = b.dataset.foggerCmd;
        sendCommand(
          { cmd: 'set_fogger_mode', value: v },
          `Fogger -> ${v}`,
          v === 'AUTO' ? '' : `${isSim() ? '[SIMULATION] ' : ''}Switch Fogger to MANUAL ${v}? Safety RH interlock and watchdog limits remain active.`
        );
      };
    });
    $$('[data-rooftop-cmd]').forEach((b) => {
      b.onclick = () => {
        const v = b.dataset.rooftopCmd;
        sendCommand(
          { cmd: 'set_rooftop_mode', value: v },
          `Rooftop Cooling -> ${v}`,
          v === 'AUTO' ? '' : `${isSim() ? '[SIMULATION] ' : ''}Switch Rooftop Cooling to MANUAL ${v}? Confirm hardware area is clear.`
        );
      };
    });
    $$('[data-heater-cmd]').forEach((b) => {
      b.onclick = () => {
        const v = b.dataset.heaterCmd;
        sendCommand(
          { cmd: 'set_heater_mode', value: v },
          `Heater -> ${v}`,
          v === 'AUTO' ? '' : `${isSim() ? '[SIMULATION] ' : ''}Switch Heater (bit 19) to MANUAL ${v}? Thermal cut-out, critical heat, and E-Stop interlocks remain active.`
        );
      };
    });

    $$('[data-fflt]').forEach((b) => {
      b.onclick = () => { fanFilter = b.dataset.fflt; render(); };
    });
    const fgSel = $('#fanGrpFilterSel');
    if (fgSel) fgSel.onchange = () => { fanGroupFilter = fgSel.value; render(); };

    const allAutoBtn = $('#allFansAutoBtn');
    if (allAutoBtn) allAutoBtn.onclick = () => {
      const items = (state.fans || []).filter((f) => f.installed && f.mode !== 'AUTO')
        .map((f) => ({ channel: `fan${f.id}`, value: 'AUTO' }));
      sendBulkFanCommands(items, 'Return all manual fans to AUTO');
    };

    $$('[data-grp-cmd]').forEach((b) => {
      b.onclick = () => {
        const grp = Number($('#bulkGroupSel')?.value || 0);
        const val = b.dataset.grpCmd;
        const dur = Number($('#fanDur')?.value || 14400);
        const items = (state.fans || []).filter((f, idx) => f.installed && Number(savedSettings?.fans?.[idx]?.group ?? 0) === grp)
          .map((f) => ({ channel: `fan${f.id}`, value: val, duration_s: val === 'AUTO' ? undefined : dur }));
        if (!items.length) { showCmd(`No installed fans assigned to Group ${grp}`, 'warn'); return; }
        sendBulkFanCommands(items, `Group ${grp} -> ${val}`);
      };
    });

    $$('[data-fan]').forEach((b) => {
      b.onclick = () => {
        const dur = Number($('#fanDur')?.value || 14400);
        const val = b.dataset.val;
        const ch = `fan${b.dataset.fan}`;
        const body = val === 'AUTO' ? { cmd: 'set_fan_mode', channel: ch, value: val } : { cmd: 'set_fan_mode', channel: ch, value: val, duration_s: dur };
        sendCommand(body, `${ch} -> ${val}`);
      };
    });

    $$('[data-qcfg-toggle]').forEach((b) => {
      b.onclick = () => {
        const fid = Number(b.dataset.qcfgToggle);
        openQuickCfgFan = openQuickCfgFan === fid ? null : fid;
        render();
      };
    });
    $$('[data-qcfg-save]').forEach((b) => {
      b.onclick = () => saveQuickSingleFan(Number(b.dataset.qcfgSave));
    });
    $$('[data-open-fan-settings]').forEach((b) => {
      b.onclick = () => { activeCat = 'D'; switchTab('settings'); };
    });

    $$('[data-feeder]').forEach((b) => {
      b.onclick = () => {
        const ch = b.dataset.feeder;
        const label = b.dataset.name || ch;
        const val = b.dataset.next;
        sendCommand({ cmd: 'set_feeder', channel: ch, value: val }, `${label} ${val}`,
          `${isSim() ? '[SIMULATION] ' : ''}Switch ${label} (${ch}) ${val}? Confirm equipment is safe.`);
      };
    });

    $$('[data-gp-cmd]').forEach((b) => {
      b.onclick = () => {
        const ch = b.dataset.gpCmd;
        const val = b.dataset.gpVal;
        const modeMap = { ON: 'manual', MANUAL_ON: 'manual', OFF: 'off', MANUAL_OFF: 'manual', TIMER: 'timer', SCHEDULE: 'schedule' };
        if (draftSettings) {
          draftSettings.gp = normGpCfg(draftSettings);
          const item = draftSettings.gp.find((x) => x.id === ch);
          if (item && modeMap[val]) {
            item.mode = modeMap[val];
            if (val === 'ON' || val === 'MANUAL_ON') item.manual_on = true;
            if (val === 'OFF' || val === 'MANUAL_OFF') item.manual_on = false;
          }
        }
        sendCommand({ cmd: 'set_gp', channel: ch, value: val }, `${ch} -> ${val}`,
          val === 'OFF' ? '' : `${isSim() ? '[SIMULATION] ' : ''}Switch ${ch} to ${val}?`);
      };
    });

    const syncClkBtn = $('#syncClockBtn');
    if (syncClkBtn) syncClkBtn.onclick = () => sendCommand({ cmd: 'sync_clock', value: Math.floor(Date.now() / 1000) },
      'Sync Board Clock', 'Sync MYIR board clock to current UTC time?');

    $$('[data-ack]').forEach((b) => { b.onclick = () => sendAck(b.dataset.ack, null); });
    const ackAll = $('#ackAllBtn');
    if (ackAll) ackAll.onclick = () => sendAck('all', null);
    const muteBtn = $('#muteBtn');
    if (muteBtn) muteBtn.onclick = () => sendAck('all', Number($('#muteSel').value));
    const muteRelayBtn = $('#muteRelayBtn');
    if (muteRelayBtn) muteRelayBtn.onclick = () => sendAck('all', 15);
    $$('[data-ahflt]').forEach((b) => { b.onclick = () => { alarmHistFilter = b.dataset.ahflt; render(); }; });
    $$('[data-evflt]').forEach((b) => { b.onclick = () => { eventKindFilter = b.dataset.evflt; render(); }; });
    $$('[data-cltab]').forEach((b) => {
      b.onclick = async () => {
        cloudLogTab = b.dataset.cltab;
        const evr = await apiFetch(`/api/events?max=100&tab=${encodeURIComponent(cloudLogTab)}`);
        if (evr.ok && evr.data && Array.isArray(evr.data.events)) events = evr.data.events;
        render();
      };
    });
    const csvBtn = $('#cloudCsvBtn');
    if (csvBtn) csvBtn.onclick = () => {
      const cl = ADAPTER.getMeta().cloudLogs;
      if (!cl || !Array.isArray(cl.rows) || !cl.rows.length) { showCmd('No rows loaded to export CSV', 'warn'); return; }
      const cols = cl.header && cl.header.length ? cl.header : Object.keys(cl.rows[0]);
      const q = (v) => `"${String(v ?? '').replace(/"/g, '""')}"`;
      const csv = [cols.map(q).join(','), ...cl.rows.map((row) => cols.map((c) => q(row[c])).join(','))].join('\r\n');
      const a = document.createElement('a');
      a.href = URL.createObjectURL(new Blob([csv], { type: 'text/csv' }));
      a.download = `${cl.tab || cloudLogTab}.csv`;
      document.body.appendChild(a);
      a.click();
      a.remove();
      URL.revokeObjectURL(a.href);
      showCmd(`Downloaded ${cl.tab || cloudLogTab}.csv`, 'ok');
    };
    const evSearchEl = $('#eventSearchInput');
    if (evSearchEl) evSearchEl.oninput = () => {
      const pos = evSearchEl.selectionStart;
      eventSearch = evSearchEl.value;
      render();
      const nx = $('#eventSearchInput');
      if (nx) { nx.focus(); if (pos != null) nx.setSelectionRange(pos, pos); }
    };
    const refEvBtn = $('#refreshEventsBtn');
    if (refEvBtn) refEvBtn.onclick = async () => {
      const evr = await apiFetch(`/api/events?max=100&tab=${encodeURIComponent(cloudLogTab)}`);
      if (evr.ok && evr.data && Array.isArray(evr.data.events)) events = evr.data.events;
      render();
    };
    const diagBtn = $('#diagRefreshBtn');
    if (diagBtn) diagBtn.onclick = async () => {
      try {
        const nr = await apiFetch('/api/net');
        if (nr.ok && nr.data && nr.data.ok) {
          netInfo = nr.data;
          gpioPins = nr.data.gpio_pins || [];
          gpioPending = gpioPins.some((x) => String(x.state).toUpperCase() === 'PENDING');
        }
      } catch (_) {}
      pollNow();
    };
    $$('[data-gpio-pin]').forEach((b) => {
      b.onclick = async () => {
        const pin = b.dataset.gpioPin;
        const val = b.dataset.gpioVal;
        if (val === 'HIGH') {
          const ok = await showConfirmModal('Confirm GPIO Output', `Turn GPIO pin "${pin}" ON (HIGH)? Confirm only a test LED with a series resistor is connected and NO load, relay, or motor is attached.`, 'Set HIGH', true);
          if (!ok) return;
        }
        const r = await apiFetch('/api/gpio/set', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ pin, value: val })
        });
        if (r.ok) {
          gpioPending = true;
          showCmd(`GPIO ${pin} -> ${val} queued (waiting for board read-back)`, 'ok');
          try { const nr = await apiFetch('/api/net'); if (nr.ok && nr.data) { netInfo = nr.data; gpioPins = nr.data.gpio_pins || []; } } catch (_) {}
          render();
        } else {
          showCmd(`GPIO ${pin} failed: ${(r.data && r.data.msg) || r.status}`, 'err');
        }
      };
    });

    if (FORM_TABS.includes(activeTab)) bindSettingsHandlers();
    if (activeTab === 'schedule' && ADAPTER.caps.supportsSchedule) bindScheduleHandlers();
  }

  function switchTab(next) {
    closeSidebarDrawer();
    if (next === activeTab) return;
    if (FORM_TABS.includes(activeTab) && !FORM_TABS.includes(next) && dirty && !window.confirm('You have unsaved configuration changes. Leave editor anyway? (Your draft remains until Save/Cancel, or reload discards.)')) {
      return;
    }
    if (activeTab === 'schedule' && next !== 'schedule' && schedDirty && !window.confirm('You have unsaved 45-Day Farm Schedule changes. Leave schedule planner anyway? (Draft stays in memory until Save/Discard.)')) {
      return;
    }
    if (next !== 'fans') openQuickCfgFan = null;
    activeTab = next;
    $$('#tabs .tab').forEach((x) => x.classList.toggle('on', x.dataset.tab === next));
    if (['alarms', 'events', 'feeders'].includes(next) && connected) {
      lastEventFetchMs = Date.now();
      apiFetch(`/api/events?max=100&tab=${encodeURIComponent(cloudLogTab)}`).then((evr) => {
        if (evr.ok && evr.data && Array.isArray(evr.data.events)) events = evr.data.events;
        render();
      });
    } else if (next === 'schedule' && connected && !schedLoaded && ADAPTER.caps.supportsSchedule) {
      loadScheduleFromBoard(true).then(render);
    } else if (FORM_TABS.includes(next) && connected && !cfgLoaded) {
      loadConfigFromBoard(true).then(render);
    } else {
      render();
    }
  }

  $$('#tabs .tab').forEach((t) => {
    t.onclick = () => switchTab(t.dataset.tab);
  });

  function pushTrendSample(st) {
    if (!st) return;
    if (Array.isArray(st.trend) && st.trend.length && trendPoints.length < 2) {
      trendPoints = st.trend.slice(-TREND_MAX).map((p) => ({
        ts: p.ts || Math.floor(Date.now() / 1000),
        temp: p.temp != null ? Number(p.temp) : null,
        rh: p.rh != null ? Number(p.rh) : null
      }));
      return;
    }
    if (!st.sensor) return;
    const t = st.sensor.valid ? st.sensor.temp : null;
    const r = st.sensor.rh;
    if (t == null && r == null) return;
    trendPoints.push({ ts: st.ts || Math.floor(Date.now() / 1000), temp: t, rh: r });
    if (trendPoints.length > TREND_MAX) trendPoints.shift();
  }

  async function pollCycle() {
    try {
      const h = await apiFetch('/health');
      if (!h.ok || !h.data || h.data.ok !== true) throw new Error('health failed');
      if (!h.data.daemon_up) {
        connected = false;
        lastErrKind = 'daemon_down';
        retryDelayMs = Math.min(15000, retryDelayMs + 2000);
        if (!FORM_TABS.includes(activeTab) && activeTab !== 'schedule') render(); else updateBanners();
        return;
      }
      const st = await apiFetch('/api/state');
      if (st.status === 401) {
        connected = false;
        lastErrKind = 'auth';
        retryDelayMs = 30000;
        if (!FORM_TABS.includes(activeTab) && activeTab !== 'schedule') render(); else updateBanners();
        return;
      }
      if (st.status === 429) {
        connected = false;
        lastErrKind = 'lockout';
        retryDelayMs = 15000;
        if (!FORM_TABS.includes(activeTab) && activeTab !== 'schedule') render(); else updateBanners();
        return;
      }
      if (!st.ok || !st.data) throw new Error(`state HTTP ${st.status}`);
      state = st.data;
      pushTrendSample(state);
      consecutivePollFailures = 0;
      connected = true;
      lastErrKind = null;
      lastPollOkMs = Date.now();
      retryDelayMs = ADAPTER.caps.isCloud ? (ADAPTER.isDemo() ? 3000 : (ADAPTER.caps.pollMs || 15000)) : (savedProfile?.hmi_refresh_ms || 2000);

      if (!cfgLoaded) {
        await loadConfigFromBoard(true);
      }
      const nowMs = Date.now();
      if (!netInfo || (activeTab === 'diagnostics' && gpioPending) || nowMs - lastNetFetchMs > (ADAPTER.caps.isCloud ? 20000 : 6000)) {
        lastNetFetchMs = nowMs;
        try {
          const nr = await apiFetch('/api/net');
          if (nr.ok && nr.data && nr.data.ok) {
            netInfo = nr.data;
            gpioPins = nr.data.gpio_pins || [];
            gpioPending = gpioPins.some((x) => String(x.state).toUpperCase() === 'PENDING');
          }
        } catch (_) {}
      }
      if (ADAPTER.caps.supportsSchedule && nowMs - lastSchedFetchMs > 4000) {
        lastSchedFetchMs = nowMs;
        await refreshScheduleSummary();
      }
      if (['alarms', 'events', 'feeders'].includes(activeTab) && nowMs - lastEventFetchMs > 6000) {
        lastEventFetchMs = nowMs;
        const evr = await apiFetch(`/api/events?max=100&tab=${encodeURIComponent(cloudLogTab)}`);
        if (evr.ok && evr.data && Array.isArray(evr.data.events)) events = evr.data.events;
      }

      const alarmIds = (state.alarms || []).map((a) => a.id).join(',');
      if (alarmIds && alarmIds !== lastAlarmIds) {
        if (savedProfile?.alarm_sound) playAlertTone();
        if (savedProfile?.alarm_auto_show && !dirty && !schedDirty && !FORM_TABS.includes(activeTab) && activeTab !== 'schedule') {
          activeTab = 'alarms';
          $$('#tabs .tab').forEach((x) => x.classList.toggle('on', x.dataset.tab === 'alarms'));
        }
      }
      lastAlarmIds = alarmIds;

      // Never overwrite user form inputs while editing configuration tabs, Schedule, or Quick Config
      const editingInput = !!(document.activeElement && document.activeElement.closest && document.activeElement.closest('#app input, #app select, #app textarea'));
      if ((FORM_TABS.includes(activeTab) && (dirty || editingInput)) || activeTab === 'schedule' || (activeTab === 'fans' && openQuickCfgFan !== null)) {
        updateBanners();
        updateDirtyBarText();
      } else {
        render();
      }
    } catch (_) {
      consecutivePollFailures++;
      const transientGrace = ADAPTER.caps.isCloud && !ADAPTER.isDemo() && connected && consecutivePollFailures < 2;
      if (transientGrace) {
        retryDelayMs = 4000;
        updateBanners();
      } else {
        connected = false;
        lastErrKind = 'offline';
        retryDelayMs = Math.min(15000, Math.round(retryDelayMs * 1.5));
        if (!FORM_TABS.includes(activeTab) && activeTab !== 'schedule') render(); else updateBanners();
      }
    } finally {
      schedulePoll();
    }
  }

  setInterval(() => {
    if (activeTab === 'schedule' && ADAPTER.caps.supportsSchedule) {
      const el = $('#schedCountdown');
      const rem = liveSchedRemainingSec();
      if (el) el.textContent = rem != null ? fmtDur(rem) : '—';
    }
  }, 1000);

  function schedulePoll() {
    if (pollTimer) clearTimeout(pollTimer);
    let delay = retryDelayMs;
    if (connected) {
      if (ADAPTER.caps.isCloud) {
        delay = (activeTab === 'diagnostics' && gpioPending) ? 2500 : (ADAPTER.isDemo() ? 3000 : (ADAPTER.caps.pollMs || 15000));
      } else {
        delay = Math.max(1000, savedProfile?.hmi_refresh_ms || 2000);
        if (trendPoints.length < 2) delay = 1000;
      }
    }
    pollTimer = setTimeout(pollCycle, delay);
  }

  function pollNow() {
    if (pollTimer) clearTimeout(pollTimer);
    pollCycle();
  }

  pollNow();

