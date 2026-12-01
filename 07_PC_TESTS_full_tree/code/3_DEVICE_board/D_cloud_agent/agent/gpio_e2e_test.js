'use strict';
/* Website GPIO action contract -> Apps Script handlers -> real C agent -> fake sysfs GPIO -> Apps Script read-back.
 * Run: node gpio_e2e_test.js (requires node, make, cc, curl or wget). No physical GPIO is accessed. */
const assert = require('assert');
const crypto = require('crypto');
const fs = require('fs');
const http = require('http');
const os = require('os');
const path = require('path');
const { spawn, spawnSync } = require('child_process');
const vm = require('vm');

const HERE = __dirname;
const AGENT_DIR = path.join(HERE, 'agent');
const GAS_FILE = path.resolve(HERE, '../../2_BACKEND_google_apps_script/code.gs');
const WEB_FILE = path.resolve(HERE, '../../1_WEBSITE_github_pages/web/app.js');
let pass = 0;
function check(name, fn) {
  try { fn(); pass++; console.log('PASS ' + name); }
  catch (e) { console.log('FAIL ' + name + ' — ' + (e && e.stack || e)); process.exitCode = 1; }
}

// Minimal Apps Script runtime, intentionally sharing the same test semantics as gas_harness.js.
class Range {
  constructor(sh, r, c, nr, nc) { Object.assign(this, { sh, r, c, nr, nc }); }
  getValues() { return Array.from({length:this.nr},(_,i)=>Array.from({length:this.nc},(_,j)=>this.sh.cell(this.r+i,this.c+j))); }
  getValue() { return this.sh.cell(this.r,this.c); }
  setValues(rows) { rows.forEach((row,i)=>row.forEach((v,j)=>this.sh.set(this.r+i,this.c+j,v))); return this; }
  setValue(v) { this.sh.set(this.r,this.c,v); return this; }
  setNumberFormat() { return this; }
}
class Sheet {
  constructor(name) { this.name=name; this.data=new Map(); this.maxRows=1000; this.maxCols=26; }
  key(r,c) { return `${r},${c}`; }
  cell(r,c) { return this.data.has(this.key(r,c))?this.data.get(this.key(r,c)):''; }
  set(r,c,v) { if(v===''||v===undefined)this.data.delete(this.key(r,c));else this.data.set(this.key(r,c),v); }
  getName(){return this.name;} setName(n){this.name=n;}
  getLastRow(){let n=0;for(const k of this.data.keys())n=Math.max(n,Number(k.split(',')[0]));return n;}
  getLastColumn(){let n=0;for(const k of this.data.keys())n=Math.max(n,Number(k.split(',')[1]));return n;}
  getMaxRows(){return this.maxRows;} getMaxColumns(){return this.maxCols;}
  insertRowsAfter(a,n){this.maxRows+=n;} insertColumnsAfter(a,n){this.maxCols+=n;}
  getRange(r,c,nr=1,nc=1){return new Range(this,r,c,nr,nc);}
  setFrozenRows(){}
  deleteRows(start,n){const next=new Map();for(const[k,v]of this.data){let[r,c]=k.split(',').map(Number);if(r>=start&&r<start+n)continue;if(r>=start+n)r-=n;next.set(`${r},${c}`,v);}this.data=next;}
}
const sheets=[];
const ss={getSheetByName:n=>sheets.find(x=>x.name===n)||null,insertSheet:n=>{const x=new Sheet(n);sheets.push(x);return x;},getSheets:()=>sheets,getSpreadsheetTimeZone:()=>'Asia/Kolkata',setSpreadsheetTimeZone(){},deleteSheet:x=>{const i=sheets.indexOf(x);if(i>=0)sheets.splice(i,1);},getUrl:()=>'https://sheet.example/test'};
const prop={};
const props={getProperty:k=>Object.prototype.hasOwnProperty.call(prop,k)?prop[k]:null,setProperty:(k,v)=>{prop[k]=String(v);}};
const triggers=[];
const ctx={console,Logger:{log(){}},PropertiesService:{getScriptProperties:()=>props},SpreadsheetApp:{getActive:()=>ss},Session:{getScriptTimeZone:()=>'UTC'},LockService:{getScriptLock:()=>({waitLock(){},tryLock:()=>true,releaseLock(){}})},ContentService:{MimeType:{JSON:'json',TEXT:'text'},createTextOutput:s=>({s,setMimeType(){return this;},getContent(){return this.s;}})},MailApp:{sendEmail(){},getRemainingDailyQuota:()=>100},ScriptApp:{getProjectTriggers:()=>triggers.slice(),deleteTrigger:t=>{const i=triggers.indexOf(t);if(i>=0)triggers.splice(i,1);},newTrigger:h=>{const b={timeBased(){return b;},everyMinutes(){return b;},atHour(){return b;},everyDays(){return b;},create(){const t={h,getHandlerFunction:()=>h};triggers.push(t);return t;}};return b;}},Utilities:{sleep(){},getUuid:()=>crypto.randomUUID(),Charset:{UTF_8:'utf8'},DigestAlgorithm:{SHA_256:'SHA_256'},computeDigest:(a,s)=>Array.from(crypto.createHash('sha256').update(s).digest()).map(b=>b>127?b-256:b),formatDate:(d,tz,f)=>{const x=new Date(d.getTime()),p=n=>String(n).padStart(2,'0');return f.replace('yyyy',x.getUTCFullYear()).replace('MM',p(x.getUTCMonth()+1)).replace('dd',p(x.getUTCDate())).replace('HH',p(x.getUTCHours())).replace('mm',p(x.getUTCMinutes())).replace('ss',p(x.getUTCSeconds()));}}};
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(GAS_FILE,'utf8'),ctx);
const run=s=>vm.runInContext(s,ctx);
function api(payload){return JSON.parse(ctx.doPost({postData:{contents:JSON.stringify(payload)}}).getContent());}
const keys=run('setup()');

const web=fs.readFileSync(WEB_FILE,'utf8');
check('website Pins page issues the gpio_set {pin,value} action',()=>{
  assert.match(web,/api\('gpio_set',\{pin:pin\.id,value:value\?'HIGH':'LOW'\}\)/);
  assert.match(web,/if\(value===true&&!confirm\(/);
  assert.match(web,/if\(s==='CONFIRMED'\)return\['Confirmed','ok'\]/);
});

const tmp=fs.mkdtempSync(path.join(os.tmpdir(),'poultry-gpio-e2e-'));
const LAN_IP=Object.values(os.networkInterfaces()).flat().find(x=>x&&x.family==='IPv4'&&!x.internal&&(/^10\./.test(x.address)||/^192\.168\./.test(x.address)||(/^172\./.test(x.address)&&Number(x.address.split('.')[1])>=16&&Number(x.address.split('.')[1])<=31)))?.address;
assert(LAN_IP,'E2E requires a private RFC1918 IPv4 address on the host');
const sysroot=path.join(tmp,'sys','class','gpio');
const gpioDir=path.join(sysroot,'gpio17');
fs.mkdirSync(gpioDir,{recursive:true});
fs.writeFileSync(path.join(gpioDir,'direction'),'in\n');
fs.writeFileSync(path.join(gpioDir,'value'),'0\n');
const pinFile=path.join(tmp,'gpio_pins.json');
const mapFile=path.join(tmp,'io_map.json');
fs.writeFileSync(pinFile,JSON.stringify({schema_version:1,pins:[{id:'TEST_LED',label:'Fake sysfs LED',backend:'sysfs',number:17,dir:'out',active_low:false,boot_state:'LOW',allow_write:true,owner:'user'}]}));
fs.writeFileSync(mapFile,JSON.stringify({default_backend:'sim',sysfs_gpio:{chip_base:0},channels:[]}));

let redirectSeq=0;
let serverOffline=true; /* exercise boot-offline then recovery without restarting the agent */
const replies=new Map();
const server=http.createServer((req,res)=>{
  if(req.method==='POST'&&req.url==='/exec'){
    const chunks=[];req.on('data',x=>chunks.push(x));req.on('end',()=>{
      if(serverOffline){res.writeHead(503,{'Content-Type':'text/plain'});res.end('offline');return;}
      try{
        const answer=api(JSON.parse(Buffer.concat(chunks).toString('utf8')));
        const id=++redirectSeq;replies.set(id,answer);
        res.writeHead(302,{Location:`http://${LAN_IP}:${server.address().port}/reply/${id}`,'Content-Length':'0'});res.end();
      }catch(e){res.writeHead(500);res.end(String(e));}
    });
  } else if(req.method==='GET'&&/^\/reply\/\d+$/.test(req.url)){
    const id=Number(req.url.split('/').pop());const body=JSON.stringify(replies.get(id)||{ok:false,error:'missing redirect reply'});
    res.writeHead(200,{'Content-Type':'application/json','Content-Length':Buffer.byteLength(body)});res.end(body);
  } else {res.writeHead(404);res.end();}
});

function startAgent(confPath){
  const child=spawn(path.join(AGENT_DIR,'poultry-agent'),['-c',confPath]);
  let stdout='',stderr='';
  child.stdout.on('data',x=>stdout+=x);child.stderr.on('data',x=>stderr+=x);
  child.logs=()=>({stdout,stderr});
  return child;
}
async function runAgentOnce(confPath,args=['-G']){
  const child=spawn(path.join(AGENT_DIR,'poultry-agent'),['-c',confPath,...args]);
  let stdout='',stderr='';
  child.stdout.on('data',x=>stdout+=x);child.stderr.on('data',x=>stderr+=x);
  const result=await new Promise((resolve,reject)=>{
    child.once('error',reject);
    child.once('close',(status,signal)=>resolve({status,signal,stdout,stderr}));
    setTimeout(()=>{if(child.exitCode===null)child.kill('SIGKILL');},20000).unref();
  });
  return result;
}
async function waitFor(fn, label, timeoutMs=12000){
  const until=Date.now()+timeoutMs;
  while(Date.now()<until){if(fn())return;await new Promise(r=>setTimeout(r,100));}
  throw new Error('timed out waiting for '+label);
}
async function stopAgent(child){
  if(child.exitCode!==null)return;
  child.kill('SIGTERM');
  await new Promise(resolve=>child.once('close',resolve));
}

(async()=>{
  try {
    const build=spawnSync('make',['-s','-C',AGENT_DIR,'clean','all'],{encoding:'utf8',timeout:120000});
    assert.equal(build.status,0,build.stdout+'\n'+build.stderr);
    await new Promise(resolve=>server.listen(0,LAN_IP,resolve));
    const port=server.address().port;
    const conf=path.join(tmp,'agent.conf');
    fs.writeFileSync(conf,[
      'cloud_url=https://script.google.com/macros/s/HOST_TEST/exec',
      `lan_test_url=http://${LAN_IP}:${port}/exec`,
      'allow_insecure_lan=1',
      `device_key=${keys.device}`,
      'device_id=gpio-e2e',
      'daemon_port=65534',
      'sync_interval_s=10',
      `state_file=${path.join(tmp,'agent.state')}`,
      `tmp_dir=${path.join(tmp,'run')}`,
      `local_status_file=${path.join(tmp,'agent.status')}`,
      'http_client=curl',
      'gpio_only=1',
      `gpio_pins_file=${pinFile}`,
      `gpio_poultry_map_file=${mapFile}`,
      `gpio_sysfs_root=${sysroot}`,
      'gpio_idle_poll_s=5','gpio_pending_poll_s=2','http_timeout_s=8',''
    ].join('\n'));
    fs.chmodSync(conf,0o600);

    const agent=startAgent(conf);
    await new Promise(r=>setTimeout(r,800));
    await waitFor(()=>fs.existsSync(path.join(tmp,'agent.status')),'local offline status file');
    let status=api({key:keys.viewer,action:'gpio_status'});
    check('offline startup keeps the fake GPIO at boot LOW and reports board offline',()=>{
      assert.equal(status.board_online,false);assert.equal(fs.readFileSync(path.join(gpioDir,'value'),'utf8').trim(),'0');
      assert.match(fs.readFileSync(path.join(tmp,'agent.status'),'utf8'),/offline:/);
    });
    serverOffline=false;
    await waitFor(()=>api({key:keys.viewer,action:'gpio_status'}).board_online===true,'board report after network recovery');
    status=api({key:keys.viewer,action:'gpio_status'});
    check('agent recovers cloud polling without reboot and reports fake GPIO inventory/read-back',()=>{
      assert.equal(status.ok,true);assert.equal(status.board_online,true);assert.equal(status.pins.length,1);
      assert.match(fs.readFileSync(path.join(tmp,'agent.status'),'utf8'),/online/);
      assert.equal(status.pins[0].desired,false);assert.equal(status.pins[0].actual,false);assert.equal(status.pins[0].state,'CONFIRMED');
    });

    // Payload is exactly the one formed by website setPin() after its ON confirmation.
    const command=api({key:keys.operator,action:'gpio_set',pin:'TEST_LED',value:'HIGH'});
    check('operator website command is accepted by Apps Script and queues request id',()=>{
      assert.equal(command.ok,true);assert.equal(command.state,'PENDING');assert.match(command.request_id,/^G\d+$/);
    });
    await waitFor(()=>{const s=api({key:keys.viewer,action:'gpio_status'});return s.pins&&s.pins[0]&&s.pins[0].state==='CONFIRMED'&&s.pins[0].request_id===command.request_id;},'GPIO read-back confirmation',12000);
    const actual=fs.readFileSync(path.join(gpioDir,'value'),'utf8').trim();
    status=api({key:keys.viewer,action:'gpio_status'});
    await stopAgent(agent);
    check('agent polls, writes fake GPIO, reads back physical value, reports request id and page state CONFIRMED',()=>{
      assert.equal(actual,'1');assert.equal(status.pins[0].desired,true);assert.equal(status.pins[0].actual,true);
      assert.equal(status.pins[0].request_id,command.request_id);assert.equal(status.pins[0].state,'CONFIRMED');
    });

    const down=api({key:keys.operator,action:'gpio_set',pin:'TEST_LED',value:'LOW'});
    const staleInv=[{id:'TEST_LED',label:'Fake sysfs LED',backend:'sysfs',number:17,address:null,bit:null,chip:null,dir:'out',active_low:false,boot_state:'LOW',allow_write:true,owner:'user'}];
    const mismatch=api({key:keys.device,action:'gpio_report',report_ts_ms:Date.now(),pins:staleInv,states:[{pin:'TEST_LED',actual:true,request_id:down.request_id,error:''}]});
    check('mismatch failure path is surfaced when read-back disagrees with desired LOW',()=>{
      assert.equal(mismatch.ok,true);const s=api({key:keys.viewer,action:'gpio_status'});assert.equal(s.pins[0].state,'MISMATCH');assert.equal(s.pins[0].desired,false);assert.equal(s.pins[0].actual,true);
    });

    const stale=api({key:keys.device,action:'gpio_report',report_ts_ms:Date.now()-1000,pins:staleInv,states:[{pin:'TEST_LED',actual:false,request_id:down.request_id,error:''}]});
    check('stale report is ignored and cannot overwrite mismatch state',()=>{
      assert.equal(stale.ok,true);assert.equal(stale.stale,true);const s=api({key:keys.viewer,action:'gpio_status'});assert.equal(s.pins[0].state,'MISMATCH');
    });

    const badPoll=api({key:'wrong-device-key',action:'gpio_poll'});
    const badReport=api({key:'wrong-device-key',action:'gpio_report',report_ts_ms:Date.now(),pins:staleInv,states:[]});
    check('bad device key cannot poll or report GPIO state',()=>{assert.equal(badPoll.error,'auth');assert.equal(badReport.error,'auth');});

    // A placeholder or inaccessible backend must never become writable, even if the source JSON asks for it.
    const placeholderFile=path.join(tmp,'gpio_placeholder.json');
    fs.writeFileSync(placeholderFile,JSON.stringify({schema_version:1,pins:[{id:'TODO_PIN',label:'Unassigned example',backend:'sysfs',number:'TODO_USER',dir:'out',active_low:false,boot_state:'LOW',allow_write:true,owner:'user'}]}));
    const placeholderConf=path.join(tmp,'placeholder-agent.conf');
    fs.writeFileSync(placeholderConf,[
      'cloud_url=https://script.google.com/macros/s/HOST_TEST/exec',
      `lan_test_url=http://${LAN_IP}:${port}/exec`,
      'allow_insecure_lan=1',`device_key=${keys.device}`,'device_id=gpio-placeholder','daemon_port=65534',
      `state_file=${path.join(tmp,'placeholder.state')}`,`tmp_dir=${path.join(tmp,'placeholder-run')}`,'sync_interval_s=10','http_client=curl','gpio_only=1',
      `gpio_pins_file=${placeholderFile}`,`gpio_poultry_map_file=${mapFile}`,`gpio_sysfs_root=${sysroot}`,'http_timeout_s=8',''
    ].join('\n'));
    fs.chmodSync(placeholderConf,0o600);
    const placeholderRun=await runAgentOnce(placeholderConf);
    check('TODO_USER placeholder is reported read-only and cannot be enabled',()=>{
      assert.equal(placeholderRun.status,0,placeholderRun.stdout+'\n'+placeholderRun.stderr);
      const s=api({key:keys.viewer,action:'gpio_status'});assert.equal(s.pins.length,1);assert.equal(s.pins[0].allow_write,false);
      const rejected=api({key:keys.operator,action:'gpio_set',pin:'TODO_PIN',value:'HIGH'});assert.equal(rejected.error,'pin_read_only');
    });

    // A poultry-owned line in a different Linux GPIO backend is treated as a possible alias.
    const crossMap=path.join(tmp,'io_map_cross_backend.json');
    fs.writeFileSync(crossMap,JSON.stringify({default_backend:'sim',gpiochips:[],axi_gpio:[],channels:[{name:'POULTRY_GPIO',backend:'gpiod',chip:'/dev/gpiochip0',line:17,dir:'out'}]}));
    const crossConf=path.join(tmp,'cross-backend-agent.conf');
    fs.writeFileSync(crossConf,[
      'cloud_url=https://script.google.com/macros/s/HOST_TEST/exec',
      `lan_test_url=http://${LAN_IP}:${port}/exec`,
      'allow_insecure_lan=1',`device_key=${keys.device}`,'device_id=gpio-cross-backend','daemon_port=65534',
      `state_file=${path.join(tmp,'cross-backend.state')}`,`tmp_dir=${path.join(tmp,'cross-backend-run')}`,'sync_interval_s=10','http_client=curl','gpio_only=1',
      `gpio_pins_file=${pinFile}`,`gpio_poultry_map_file=${crossMap}`,`gpio_sysfs_root=${sysroot}`,'http_timeout_s=8',''
    ].join('\n'));
    fs.chmodSync(crossConf,0o600);
    const crossRun=await runAgentOnce(crossConf);
    check('cross-backend ownership ambiguity fails closed (sysfs candidate versus poultryd gpiod map)',()=>{
      assert.equal(crossRun.status,0,crossRun.stdout+'\n'+crossRun.stderr);
      const s=api({key:keys.viewer,action:'gpio_status'});assert.equal(s.pins[0].allow_write,false);assert.equal(s.pins[0].owner,'poultryd');
      const rejected=api({key:keys.operator,action:'gpio_set',pin:'TEST_LED',value:'HIGH'});assert.equal(rejected.error,'pin_read_only');
    });

    props.setProperty('GPIO_LAST_REPORT_MS',String(Date.now()));
    props.setProperty('GPIO_LAST_REPORT_RECV_MS',String(Date.now()-16001));
    const offline=api({key:keys.viewer,action:'gpio_status'});
    check('board offline after more than 15 seconds is visible to Pins page',()=>{assert.equal(offline.board_online,false);});

    console.log(`RESULT: ${pass}/11 passed`);
    if(pass!==11)process.exitCode=1;
  } catch(e) {
    console.error('FAIL e2e setup/runtime —',e&&e.stack||e);process.exitCode=1;
  } finally {
    server.close();
    fs.rmSync(tmp,{recursive:true,force:true});
  }
})();
