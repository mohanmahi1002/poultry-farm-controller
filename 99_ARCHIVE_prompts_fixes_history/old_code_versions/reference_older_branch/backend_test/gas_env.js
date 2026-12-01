// Google Apps Script mock (Sheets, Properties, Mail, Lock, Content, Utilities) that loads code.gs in a sandbox.
// Used by gas_harness.js and by the website end-to-end test (1_WEBSITE_github_pages/test/web_test.js).
const vm = require('vm'), fs = require('fs'), crypto = require('crypto'), path = require('path');
function createGas(opts) {
  let NOW = (opts && opts.now) || Date.UTC(2026, 10, 21, 10, 0, 0);          // Sat 21 Nov 2026 10:00 UTC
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
    getSheets: () => sheets, getSpreadsheetTimeZone: () => 'UTC', setSpreadsheetTimeZone: z => { ssObj.tzSet = z; }, getUrl: () => 'https://sheet.example/x' };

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
  vm.runInContext(fs.readFileSync((opts && opts.code) || path.join(__dirname, '..', 'code.gs'), 'utf8'), ctx);
  const run = s => vm.runInContext(s, ctx);

  function post(obj) { const r = ctx.doPost({ postData: { contents: typeof obj === 'string' ? obj : JSON.stringify(obj) } }); return JSON.parse(r.getContent()); }
  return { ctx, run, post, ssObj, sheets, propStore, mails, triggers, Sheet, FDate, RealDate,
           getNow: () => NOW, setNow: v => { NOW = v; }, addNow: d => { NOW += d; }, getQuota: () => quota };
}
module.exports = { createGas };
