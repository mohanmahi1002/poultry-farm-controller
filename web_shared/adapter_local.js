  // ============================================================================
  // LOCAL USB / ETHERNET BOARD ADAPTER (Zero external network, MYIR board authoritative)
  // ============================================================================
  const KEY_STORAGE = 'poultry_usb_hmi_key';

  function _getKey() {
    try { return localStorage.getItem(KEY_STORAGE) || ''; } catch (_) { return ''; }
  }
  function _setKey(k) {
    try { localStorage.setItem(KEY_STORAGE, k); } catch (_) {}
  }
  try {
    const hm = /^#key=([^&]+)/.exec(window.location.hash || '');
    if (hm && hm[1]) {
      _setKey(decodeURIComponent(hm[1]).trim());
      window.history.replaceState(null, '', window.location.pathname + window.location.search);
    }
  } catch (_) {}

  const ADAPTER = {
    caps: {
      env: 'local',
      envLabel: 'LOCAL USB/ETH',
      isCloud: false,
      pollMs: 2000,
      cmdPollMs: 450,
      cmdPollMax: 12,
      supportsSchedule: true,
      supportsProfileBoard: true,
      supportsBackups: true,
      supportsImportReset: true,
      supportsQuickFanNames: true,
      supportsGpio: false,
      supportsSyncClock: false,
      supportsDemoToggle: false
    },
    getRole() { return 'admin'; },
    isDemo() { return false; },
    canControl() { return true; },
    canAdmin() { return true; },
    getKey: _getKey,
    setKey: _setKey,
    getMeta() {
      return {
        env: 'local',
        role: 'admin',
        isDemo: false,
        cloudOnline: false,
        boardOnline: true,
        cloudPending: false,
        pendingId: null,
        cloudVersion: null,
        appliedVersion: null,
        uninitializedSettings: false,
        configMissing: false,
        appsScriptUrl: ''
      };
    },
    getEnvBadge() {
      return { text: 'LOCAL HMI', cls: 'badge info' };
    },
    getFooterText() {
      return 'MYIR MYD-Y7Z020 Industrial SCADA · Offline Direct USB/LAN HMI · Source: <code>UART_HMI</code>';
    },
    getSidebarFoot() {
      return ['Offline SCADA · <code>UART_HMI</code>', 'Direct USB / LAN · Zero Cloud Dependency'];
    },
    getUiCopy() {
      const host = (typeof window !== 'undefined' && window.location && window.location.host) ? window.location.host : '192.168.7.1:8082';
      return {
        defaultTunnel: host,
        usbTarget: '192.168.7.1:8082 (usb0 when UDC/gadget kernel active)',
        storagePath: '/var/lib/poultryd/ (or /var/lib/poultryd_sim/ in --sim)',
        backupNote: '',
        scheduleCloudHelp: '',
        authHelp: 'This MYIR Local HMI requires the local <code>hmi_key</code> from <code>/etc/poultryd/usb_hmi.conf</code>. Enter it once to save in this browser and load board telemetry.',
        authPlaceholder: 'Paste local hmi_key',
        daemonDownHtml: `<code>usb_hmi_srv</code> is reachable at <code>${host}</code>, but loopback <code>poultryd</code> is not responding yet.`,
        connectingHtml: `Waiting for MYIR board HMI at <code>${host}</code>. For direct phone USB OTG use <code>192.168.7.1:8082</code> (when USB Ethernet gadget is active); for LAN use Ethernet (<code>192.168.137.55:8081</code>).`
      };
    },
    setDemoMode() {},
    async request(path, opts = {}) {
      const ctrl = new AbortController();
      const timer = setTimeout(() => ctrl.abort(), 5000);
      try {
        const headers = Object.assign({}, opts.headers || {});
        const k = _getKey();
        if (k) headers['X-API-Key'] = k;
        const res = await fetch(path, {
          method: opts.method || 'GET',
          headers,
          body: opts.body,
          cache: 'no-store',
          signal: ctrl.signal
        });
        const text = await res.text();
        let data = null;
        try { data = JSON.parse(text); } catch (_) {}
        return { ok: res.ok, status: res.status, data, text };
      } finally {
        clearTimeout(timer);
      }
    }
  };
