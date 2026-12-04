import assert from 'node:assert/strict';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import os from 'node:os';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '..');

function findChrome() {
  const candidates = [
    'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe',
    'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe'
  ];
  for (const c of candidates) if (fs.existsSync(c)) return c;
  throw new Error('No Chromium binary found');
}

function serveDir(dirPath) {
  const mime = {
    '.html': 'text/html; charset=utf-8',
    '.css': 'text/css; charset=utf-8',
    '.js': 'application/javascript; charset=utf-8',
    '.json': 'application/json; charset=utf-8'
  };
  return new Promise((resolve) => {
    const srv = http.createServer((req, res) => {
      const cleanPath = (req.url || '/').split('?')[0];
      const rel = cleanPath === '/' ? 'index.html' : cleanPath.replace(/^\/+/, '');
      const full = path.join(dirPath, rel);
      if (!full.startsWith(dirPath) || !fs.existsSync(full)) {
        res.writeHead(404); res.end('Not found'); return;
      }
      const ext = path.extname(full);
      res.writeHead(200, { 'Content-Type': mime[ext] || 'application/octet-stream' });
      fs.createReadStream(full).pipe(res);
    });
    srv.listen(0, '127.0.0.1', () => {
      const { port } = srv.address();
      resolve({ srv, url: `http://127.0.0.1:${port}/?mock=1` });
    });
  });
}

async function launchChrome(url) {
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'poultry-cdp-'));
  const chrome = spawn(findChrome(), [
    '--headless=new',
    '--disable-gpu',
    '--no-sandbox',
    '--remote-debugging-port=0',
    `--user-data-dir=${userDataDir}`,
    url
  ], { stdio: ['ignore', 'ignore', 'pipe'] });

  const wsUrl = await new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('CDP startup timeout')), 12000);
    let buf = '';
    chrome.stderr.on('data', (d) => {
      buf += d.toString();
      const m = buf.match(/DevTools listening on (ws:\/\/[^\s]+)/);
      if (m) { clearTimeout(timer); resolve(m[1]); }
    });
  });

  const portMatch = wsUrl.match(/:(\d+)\//);
  const targets = await fetch(`http://127.0.0.1:${portMatch[1]}/json`).then((r) => r.json());
  const pageTarget = targets.find((t) => t.type === 'page') || targets[0];
  const ws = new WebSocket(pageTarget.webSocketDebuggerUrl);
  await new Promise((r, j) => { ws.onopen = r; ws.onerror = j; });

  let seq = 1;
  const pending = new Map();
  const consoleErrors = [];
  const pageErrors = [];
  ws.onmessage = (ev) => {
    const msg = JSON.parse(ev.data);
    if (msg.id && pending.has(msg.id)) {
      const { res, rej } = pending.get(msg.id);
      pending.delete(msg.id);
      if (msg.error) rej(new Error(msg.error.message));
      else res(msg.result);
    } else if (msg.method === 'Runtime.consoleAPICalled' && msg.params?.type === 'error') {
      consoleErrors.push(JSON.stringify(msg.params.args || []));
    } else if (msg.method === 'Runtime.exceptionThrown') {
      pageErrors.push(msg.params?.exceptionDetails?.text || 'exception');
    }
  };
  const send = (method, params = {}) => new Promise((res, rej) => {
    const id = seq++;
    pending.set(id, { res, rej });
    ws.send(JSON.stringify({ id, method, params }));
  });
  await send('Runtime.enable');
  await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 800, deviceScaleFactor: 1, mobile: false });

  const evalJs = async (expression) => {
    const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error('Eval error: ' + JSON.stringify(r.exceptionDetails));
    return r.result?.value;
  };

  // Wait until demo state renders Overview cards
  for (let i = 0; i < 30; i++) {
    const txt = await evalJs('document.body ? document.body.innerText : ""');
    if (txt && txt.includes('OFFLINE DEMO') && txt.includes('Fogger System')) break;
    await new Promise((r) => setTimeout(r, 200));
  }

  return {
    chrome, ws, userDataDir, send, evalJs, consoleErrors, pageErrors,
    async close() {
      try { ws.close(); } catch (_) {}
      try { chrome.kill(); } catch (_) {}
      await new Promise((r) => setTimeout(r, 250));
      try { fs.rmSync(userDataDir, { recursive: true, force: true }); } catch (_) {}
    }
  };
}

async function testSite(relDir) {
  const fullDir = path.join(repoRoot, relDir);
  const { srv, url } = await serveDir(fullDir);
  const cdp = await launchChrome(url);
  try {
    // 1. Overview (1280x800): 4 sensors (RS485 + I2C SHT30 in Installed & In Avg), Fogger, Rooftop, GP Outputs, Power Detection, zero overflow
    const ov = await cdp.evalJs(`({
      title: document.title,
      badge: document.querySelector('#envBadge')?.textContent,
      text: document.body.textContent,
      overflow: document.documentElement.scrollWidth > window.innerWidth
    })`);
    assert.ok(ov.title.includes('Poultry Cloud HMI'), `${relDir}: title`);
    assert.equal(ov.badge, 'OFFLINE DEMO', `${relDir}: demo badge`);
    assert.ok(ov.text.includes('Installed:') && ov.text.includes('In Avg:') && ov.text.includes('IIC1'), `${relDir}: IIC1 shown in Installed & In Avg`);
    assert.ok(ov.text.includes('GP Out') && ov.text.includes('Fogger System') && ov.text.includes('Rooftop Cooling') && ov.text.includes('General Purpose'), `${relDir}: GP Out, fogger, rooftop & GP tiles`);
    assert.equal(ov.overflow, false, `${relDir}: desktop horizontal overflow`);

    // 1b. Temp & Humidity: Installed + Included in Avg show 4 sensors RS485 1, RS485 2, RS485 3, IIC1; GPIO & Pin Map shows Bank 35 pins
    await cdp.evalJs(`document.querySelector('[data-tab="climate"]').click()`);
    await new Promise((r) => setTimeout(r, 200));
    const clTxt = await cdp.evalJs(`document.body.textContent`);
    assert.ok(clTxt.includes('Installed (') && clTxt.includes('Included in Avg (') && clTxt.includes('RS485 1') && clTxt.includes('RS485 2') && clTxt.includes('RS485 3') && clTxt.includes('IIC1'), `${relDir}: Climate shows RS485 1..3 and IIC1`);
    await cdp.evalJs(`document.querySelector('[data-tab="relay"]').click()`);
    await new Promise((r) => setTimeout(r, 200));
    const gpioTabTxt = await cdp.evalJs(`document.body.textContent`);
    assert.ok(gpioTabTxt.includes('SHT30 Middle Sensor') && gpioTabTxt.includes('GP Out 1') && gpioTabTxt.includes('Timer') && gpioTabTxt.includes('Sched'), `${relDir}: GPIO & Pin Map tab renders GP relay pin operation + SHT30`);
    const hasGpOp = await cdp.evalJs(`!!document.querySelector('[data-gp-cmd="gp1"][data-gp-val="ON"]') && !!document.querySelector('[data-fogger-cmd="ON"]') && !!document.querySelector('[data-rooftop-cmd="ON"]')`);
    assert.equal(hasGpOp, true, `${relDir}: GPIO & Pin Map renders direct GP/Fogger/Rooftop pin operation buttons`);

    // 2. Feeding System (6): click tab, verify Main + Lines 1..5
    await cdp.evalJs(`document.querySelector('[data-tab="feeders"]').click()`);
    await new Promise((r) => setTimeout(r, 250));
    const fTxt = await cdp.evalJs(`document.body.textContent`);
    assert.ok(fTxt.includes('Main Feeder') && fTxt.includes('Feeder Line 5') && !fTxt.includes('Feeder Line 6'), `${relDir}: 6 feeders listed`);
    assert.ok(!fTxt.includes('Schedule Feed') && !fTxt.includes('Feed Timer'), `${relDir}: no feed schedule timers`);

    // 2b. General Purpose Outputs (5): click tab, verify GP Out 1..5
    await cdp.evalJs(`document.querySelector('[data-tab="gp"]').click()`);
    await new Promise((r) => setTimeout(r, 250));
    const gpTxt = await cdp.evalJs(`document.body.textContent`);
    assert.ok(gpTxt.includes('GP Out 1') && gpTxt.includes('GP Out 5'), `${relDir}: 5 GP outputs listed`);

    // 3. Power Monitor: input-only detection, no generator start/stop
    await cdp.evalJs(`document.querySelector('[data-tab="power"]').click()`);
    await new Promise((r) => setTimeout(r, 250));
    const pTxt = await cdp.evalJs(`document.body.textContent`);
    assert.ok(pTxt.includes('Main') && pTxt.includes('Generator'), `${relDir}: dual input-only power signals`);
    assert.ok(!pTxt.includes('Start Generator') && !pTxt.includes('Stop Generator'), `${relDir}: no generator output controls`);

    // 4. Farm Schedule (45d) Admin flow in Cloud Mode & About popup
    await cdp.evalJs(`document.querySelector('[data-tab="schedule"]').click()`);
    await new Promise((r) => setTimeout(r, 300));
    const sTxt = await cdp.evalJs(`document.body.textContent`);
    assert.ok(sTxt.includes('45-Day') && sTxt.includes('CLOUD ADMIN UNLOCKED') && sTxt.includes('Save Farm Schedule'), `${relDir}: 45-Day schedule UI unlocked in Cloud Admin`);
    assert.ok(!sTxt.includes('NOT AVAILABLE IN CLOUD MODE'), `${relDir}: 45-Day schedule no longer blocked in Cloud Mode`);
    const saveDisabled = await cdp.evalJs(`!!document.querySelector('#schedSaveAllBtn')?.disabled`);
    assert.equal(saveDisabled, false, `${relDir}: Save Farm Schedule button enabled for Cloud Admin`);
    await cdp.evalJs(`document.querySelector('#schedPauseBtn')?.click()`);
    await new Promise((r) => setTimeout(r, 250));
    const pausedTxt = await cdp.evalJs(`document.querySelector('#schedStatusChip')?.textContent || ''`);
    assert.ok(pausedTxt.includes('PAUSED'), `${relDir}: Cloud Admin Pause transitions status to PAUSED`);
    await cdp.evalJs(`document.querySelector('#schedResumeBtn')?.click()`);
    await new Promise((r) => setTimeout(r, 250));
    const resumedTxt = await cdp.evalJs(`document.querySelector('#schedStatusChip')?.textContent || ''`);
    assert.ok(resumedTxt.includes('RUNNING'), `${relDir}: Cloud Admin Resume transitions status to RUNNING`);

    // 5. Cooling & Heating: Fogger & Rooftop controls + About modal
    await cdp.evalJs(`document.querySelector('[data-tab="cooling_heating"]').click()`);
    await new Promise((r) => setTimeout(r, 250));
    const chTxt = await cdp.evalJs(`document.body.textContent`);
    assert.ok(chTxt.includes('Fogger') && chTxt.includes('Rooftop'), `${relDir}: cooling_heating shows fogger & rooftop`);
    await cdp.evalJs(`document.querySelector('[data-about]')?.click()`);
    await new Promise((r) => setTimeout(r, 150));
    const aboutOpen = await cdp.evalJs(`!document.querySelector('#aboutModal').hidden && document.querySelector('#aboutBody').innerText.length > 10`);
    assert.equal(aboutOpen, true, `${relDir}: About (i) popup opens`);
    await cdp.evalJs(`document.querySelector('#aboutOkBtn').click()`);

    // 6. Mobile viewport (390x844): zero horizontal overflow
    await cdp.send('Emulation.setDeviceMetricsOverride', { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
    await cdp.evalJs(`document.querySelector('[data-tab="overview"]').click()`);
    await new Promise((r) => setTimeout(r, 250));
    const mobOverflow = await cdp.evalJs(`document.documentElement.scrollWidth > window.innerWidth`);
    assert.equal(mobOverflow, false, `${relDir}: mobile 390x844 horizontal overflow`);

    assert.equal(cdp.consoleErrors.length, 0, `${relDir}: console errors: ${cdp.consoleErrors.join('; ')}`);
    assert.equal(cdp.pageErrors.length, 0, `${relDir}: page errors: ${cdp.pageErrors.join('; ')}`);
    console.log(`PASS CLOUD_CDP ${relDir} (desktop 1280x800 + mobile 390x844, 0 errors, 0 overflow)`);
  } finally {
    await cdp.close();
    srv.close();
  }
}

await testSite('04_CLOUD_WEBSITE_DEPLOY');
await testSite('poultry-farm-web');
console.log('ALL_CLOUD_CDP_PASS');
