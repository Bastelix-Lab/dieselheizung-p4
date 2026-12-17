// Offline fault-injection tests for the production C6 maintenance UI.
// Fetch/XHR are fully mocked: no device, heater command or firmware upload occurs.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {createRequire} from 'node:module';
import {state,settings,installOfflineTransport} from './web_ui_fixture.mjs';
const require=createRequire(import.meta.url);
let JSDOM,VirtualConsole;
try{({JSDOM,VirtualConsole}=require('jsdom'));}catch{console.log('SKIP: C6-DOM-Test braucht npm ci --prefix tests.');process.exit(0);}
const html=fs.readFileSync(new URL('../firmware/main/web/index.html',import.meta.url),'utf8');
const manifest=JSON.parse(fs.readFileSync(new URL('../c6-wlan/image-manifest.json',import.meta.url),'utf8'));
const ready={running:'2.3.0',target:manifest.version,file:`esp-hosted-c6-${manifest.version}-ota.bin`,
 size:manifest.bytes,sha256:manifest.sha256,supported:true,matched:false,busy:false,phase:'idle',result:'none'};
const standby={...state,on:false,run_state:0,run_text:'Aus/Standby',priming:false,wartung:false,bus_ok:true};
const settle=async()=>{for(let i=0;i<5;i++)await new Promise(setImmediate);};
let environments=0,checks=0;

async function withUI(test){
 const errors=[],timers=new Map(),requests=[],uploads=[];
 let timerSeq=0,intervals=0,c6Reply={...ready},statusCalls=0;
 const statusQueue=[];
 const vc=new VirtualConsole();vc.on('jsdomError',e=>errors.push(e));
 const dom=new JSDOM(html,{url:'http://display.test/',runScripts:'dangerously',virtualConsole:vc,beforeParse(w){
  installOfflineTransport(w,standby,settings);
  const base=w.fetch;
  w.fetch=async(url,options={})=>{
   url=String(url);
   if(url!=='/api/c6')return base(url,options);
   statusCalls++;requests.push({url,method:options.method||'GET',options});
   const reply=statusQueue.length?statusQueue.shift():c6Reply;
   if(reply instanceof Error)throw reply;
   if(typeof reply==='function')return reply(options);
   return {ok:true,status:200,json:async()=>JSON.parse(JSON.stringify(reply))};
  };
  w.XMLHttpRequest=class{
   constructor(){this.upload={};this.status=0;this.responseText='';}
   open(method,url){this.method=method;this.url=url;}
   setRequestHeader(){}
   send(file){this.file=file;uploads.push(this);requests.push({url:this.url,method:this.method,file});}
   respond(status,body={}){this.status=status;this.responseText=JSON.stringify(body);this.onload?.();}
   fail(kind='error'){this['on'+kind]?.();}
   progress(loaded,total){this.upload.onprogress?.({lengthComputable:true,loaded,total});}
  };
  w.setTimeout=(callback,ms,...args)=>{const id=++timerSeq;timers.set(id,{callback,ms,args});return id;};
  w.clearTimeout=id=>timers.delete(id);
  w.setInterval=()=>++intervals;
 }});
 const w=dom.window,d=w.document,$=id=>d.getElementById(id);
 const api={w,d,$,timers,requests,uploads,statusQueue,errors,
  get statusCalls(){return statusCalls;},get intervals(){return intervals;},
  reply(value){c6Reply=value;},
  file(size=manifest.bytes,name=ready.file){Object.defineProperty($('c6Datei'),'files',{configurable:true,
   value:[new w.File([new Uint8Array(size)],name,{type:'application/octet-stream'})]});},
  nofile(){Object.defineProperty($('c6Datei'),'files',{configurable:true,value:[]});},
  prepare(){api.file();$('c6Pin').value='1234';w.render({...standby});w.confirm=()=>true;},
  pollTimers(){return [...timers.entries()].filter(([,v])=>v.ms===2000);},
  async poll(){const [id,t]=api.pollTimers()[0]||[];assert(t,'A C6 retry timer must be pending');timers.delete(id);t.callback(...t.args);await settle();},
  async fire(id){const t=timers.get(id);assert(t);timers.delete(id);t.callback(...t.args);await settle();},
  hint(){return $('c6Hint').textContent;},
  noHeat(){assert(![...w.__requests,...requests].some(r=>r.url.startsWith('/api/cmd')),'C6 UI never commands the heater');}
 };
 try{
  await settle();environments++;
  assert.deepEqual(errors,[]);
  await test(api);
  api.noHeat();assert.deepEqual(errors,[]);
 }finally{dom.window.close();}
}

// Opening or repeatedly checking Maintenance is read-only and adds no intervals.
await withUI(async a=>{
 const {w,$}=a,n=a.intervals;
 for(let i=0;i<8;i++){w.setupTabZeigen('wartung');await settle();}
 assert.equal(a.statusCalls,8);assert(a.requests.every(r=>r.method==='GET'));
 assert.equal(a.uploads.length,0);assert.equal(a.intervals,n);assert.equal(a.pollTimers().length,0);
 assert.match($('c6Version').textContent,/2\.3\.0.*2\.12\.11/);
 assert.match(a.hint(),/esp-hosted-c6-2\.12\.11-ota\.bin/);
 assert.match($('c6Datei').getAttribute('aria-label'),/C6-Firmwaredatei/);
 await w.languageToggle();assert.equal(a.d.documentElement.lang,'en');
 assert.equal($('c6Knopf').textContent,'Install C6 update');
 assert.equal($('c6StatusKnopf').textContent,'Check C6 status');
 assert.equal($('c6Datei').getAttribute('aria-label'),'C6 firmware file');
 assert.equal($('c6Pin').placeholder,'Device PIN');assert.match(a.hint(),/Use only.*heater must be stopped/);
 const heading=[...a.d.querySelectorAll('h3')].find(e=>e.textContent==='Wi-Fi module (C6)');assert(heading);
 const c6Help=[...a.d.querySelectorAll('[data-help="wartung"]')].find(e=>e.querySelector('h3')?.textContent==='Update C6 separately');
 assert(c6Help);assert.match(c6Help.textContent,/checks the full file size and SHA-256/);
 assert.match(c6Help.textContent,/Rollback is not guaranteed.*cable access on site/);
 assert.doesNotMatch(c6Help.textContent,/Das WLAN-Modul|Während des Updates/);
 await w.languageToggle();assert.equal($('c6Knopf').textContent,'C6-Update einspielen');
 checks+=11;
});

// Client-side gates stop malformed/inappropriate attempts before a POST.
await withUI(async a=>{
 const {w,$}=a;
 const blocked=async(pattern)=>{const before=a.uploads.length;await w.c6Senden();assert.equal(a.uploads.length,before);assert.match(a.hint(),pattern);assert(!$('c6Knopf').disabled);checks++;};
 a.prepare();a.nofile();await blocked(/Datei zuerst/);
 a.prepare();$('c6Pin').value='';await blocked(/PIN falsch/);
 for(const pin of ['1','12345','abcd','1 23']){a.prepare();$('c6Pin').value=pin;await blocked(/PIN falsch/);}
 for(const z of [{on:true,run_state:5},{bus_ok:false},{priming:true},{wartung:true},{run_state:1}]){
  a.prepare();w.render({...standby,...z});await blocked(/bestätigten Stillstand/);
 }
 a.prepare();a.file(manifest.bytes-1);await blocked(/Datei passt nicht/);
 a.prepare();a.file(manifest.bytes+1);await blocked(/Datei passt nicht/);
 a.prepare();w.confirm=()=>false;await blocked(/Version wird geprüft|Nur esp-hosted|Datei passt nicht/);
 a.prepare();a.reply({...ready,supported:false,running:'2.2.0'});await blocked(/nicht unterstützt/);
 a.reply({...ready,busy:true});await blocked(/nicht unterstützt|läuft/);
 a.reply(new Error('offline'));await blocked(/nicht unterstützt|nicht erreichbar/);
 a.reply({...ready,matched:true,running:manifest.version,supported:false});await blocked(/nicht unterstützt|passenden Version/);
 assert.equal(a.uploads.length,0);
});

// One explicit accepted transfer. 202/progress/matching-without-confirmation are not success.
await withUI(async a=>{
 const {w,$}=a;
 a.prepare();const intervals=a.intervals;
 const first=w.c6Senden(),second=w.c6Senden();await Promise.all([first,second]);
 assert.equal(a.uploads.length,1);const x=a.uploads[0];
 assert.equal(x.url,'/api/c6/ota?pin=1234');assert.equal(x.file.name,ready.file);
 assert.equal(x.timeout,210000);
 for(const id of ['c6Knopf','c6Datei','c6Pin','otaKnopf'])assert($(id).disabled,id);
 x.progress(manifest.bytes,manifest.bytes);assert.match(a.hint(),/Datei übertragen/);assert.doesNotMatch(a.hint(),/bestätigt/);
 a.reply({...ready,busy:true,phase:'write',result:'pending'});x.respond(202,{ok:true,reboot:true});await settle();
 assert.match(a.hint(),/angenommen/);assert($('c6Knopf').disabled);assert.equal(a.pollTimers().length,1);
 await w.c6Senden();await w.otaSenden();assert.equal(a.uploads.length,1);
 a.reply({...ready,busy:false,matched:true,running:manifest.version,result:'none'});await a.poll();
 assert($('c6Knopf').disabled);assert.doesNotMatch(a.hint(),/nach Neustart bestätigt/);assert.equal(a.pollTimers().length,1);
 a.reply({...ready,busy:false,matched:false,result:'pending'});await a.poll();assert($('c6Knopf').disabled);
 a.reply({...ready,busy:false,matched:true,running:manifest.version,result:'confirmed'});await a.poll();
 assert.match(a.hint(),/nach Neustart bestätigt: 2\.12\.11/);assert.equal($('c6Pin').value,'');assert.equal($('c6Fortschritt').style.width,'100%');
 assert(!$('c6Knopf').disabled);assert.equal(a.pollTimers().length,0);assert.equal(a.uploads.length,1);assert.equal(a.intervals,intervals);
 await w.languageToggle();assert.match(a.hint(),/version confirmed after reboot: 2\.12\.11/);
 checks+=20;
});

// Lost HTTP responses/timeouts are ambiguous: poll, never auto-resend or claim unchanged firmware.
for(const event of ['error','timeout'])await withUI(async a=>{
 const {w,$}=a;a.prepare();await w.c6Senden();
 a.reply(new Error('network unavailable'));a.uploads[0].fail(event);await settle();
 assert.match(a.hint(),/unterbrochen.*nicht erneut senden/);assert($('c6Knopf').disabled);
 assert.doesNotMatch(a.hint(),/unverändert|Nichts kaputt|einfach nochmal/);assert.equal(a.pollTimers().length,1);
 await w.c6Senden();assert.equal(a.uploads.length,1);
 a.reply({...ready,matched:true,running:manifest.version,result:'confirmed'});await a.poll();
 assert.match(a.hint(),/bestätigt/);assert.equal(a.uploads.length,1);checks+=7;
});

// A late failure stays a failure, also after language switching; no automatic retries.
await withUI(async a=>{
 const {w,$}=a;a.prepare();await w.c6Senden();
 a.reply({...ready,busy:false,phase:'failed',result:'failed'});a.uploads[0].respond(202,{ok:true});await settle();
 assert.match(a.hint(),/fehlgeschlagen.*nicht automatisch erneut/);assert(!$('c6Knopf').disabled);assert.equal(a.pollTimers().length,0);
 await w.languageToggle();assert.match(a.hint(),/failed.*do not resend automatically/);assert.equal(a.uploads.length,1);checks+=5;
});

// Every API refusal is translated and unlocks both update targets, without success claims.
await withUI(async a=>{
 const {w,$}=a;await w.languageToggle();
 const errors={pin:/PIN incorrect/,image:/does not match/,busy:/in progress/,standstill:/confirmed standby/,
 version:/unsupported/,memory:/Out of memory/,upload:/Upload incomplete/,p4_probe:/P4 startup validation/,unknown:/cannot be prepared safely/};
 for(const [code,pattern] of Object.entries(errors)){
  a.prepare();await w.c6Senden();const before=a.uploads.length;
  a.uploads.at(-1).respond(code==='pin'?403:400,{ok:false,error:code});await settle();
  assert.match(a.hint(),pattern);assert.match(a.hint(),/rejected/);assert(!$('c6Knopf').disabled);assert(!$('otaKnopf').disabled);
  assert.equal(a.pollTimers().length,0);assert.equal(a.uploads.length,before);checks+=5;
 }
});

// Bounded polling: even a long outage leaves one transient timer, no intervals or resubmission.
await withUI(async a=>{
 const {w,$}=a;a.prepare();await w.c6Senden();a.reply(new Error('persistent offline'));
 a.uploads[0].respond(202,{ok:true});await settle();const n=a.intervals;
 let ticks=0;
 while(a.pollTimers().length){assert.equal(a.pollTimers().length,1);await a.poll();assert(++ticks<=100,'C6 retry loop must be bounded');}
 assert(ticks>=1);assert.match(a.hint(),/noch nicht bestätigt.*nicht erneut senden/);assert(!$('c6Knopf').disabled);
 assert.equal(a.uploads.length,1);assert.equal(a.intervals,n);
 await w.languageToggle();assert.match(a.hint(),/not confirmed yet.*do not resend/);checks+=7;
});

// All C6 status paths and transient text remain readable in English.
await withUI(async a=>{
 const {w,$}=a;await w.languageToggle();
 for(const [reply,pattern] of [
  [{...ready,busy:true},/update in progress/],
  [{...ready,result:'failed'},/update failed/],
  [{...ready,matched:true,supported:false,running:manifest.version},/already runs the matching version/],
  [{...ready,supported:false},/unsupported or unavailable/],
  [new Error('offline'),/unavailable.*Check status again/]
 ]){a.reply(reply);await w.c6StatusLaden();assert.match(a.hint(),pattern);assert(!$('c6StatusKnopf').disabled);}
 a.reply({...ready});a.prepare();a.nofile();await w.c6Senden();assert.match(a.hint(),/Select the C6 file first/);
 a.prepare();let confirmation='';w.confirm=text=>{confirmation=text;return true;};await w.c6Senden();
 assert.match(confirmation,/Update C6.*Wi-Fi.*cable access on site/);
 a.uploads[0].progress(manifest.bytes/2,manifest.bytes);assert.match(a.hint(),/C6: uploading file.*50/);
 a.reply(new Error('offline'));a.uploads[0].fail('timeout');await settle();assert.match(a.hint(),/Connection interrupted.*do not resend/);
 checks+=10;
});

// Wall-clock deadline also bounds polling when each network failure is slow.
await withUI(async a=>{
 const {w,$}=a;let now=1000000;w.Date.now=()=>now;
 a.prepare();await w.c6Senden();a.reply(new Error('offline'));a.uploads[0].respond(202,{ok:true});await settle();
 assert.equal(a.pollTimers().length,1);now+=181000;await a.poll();
 assert.equal(a.pollTimers().length,0);assert.match(a.hint(),/noch nicht bestätigt/);assert(!$('c6Knopf').disabled);
 assert.equal(a.uploads.length,1);checks+=5;
});

// A stalled status GET must be abortable, or even the first update click can stay locked forever.
await withUI(async a=>{
 const {w,$}=a;a.prepare();
 let aborted=false,finished=false;
 a.statusQueue.push(options=>new Promise((resolve,reject)=>{
  if(options.signal)options.signal.addEventListener('abort',()=>{aborted=true;reject(new Error('aborted'));},{once:true});
 }));
 const promise=w.c6Senden().then(()=>{finished=true;});await settle();
 const timeout=[...a.timers.entries()].find(([,t])=>t.ms>0&&t.ms<=15000);
 assert(timeout,'C6 status request must have a finite timeout');await a.fire(timeout[0]);
 assert(aborted,'Stalled GET was aborted');assert(finished,'Stalled preparation returns after deadline');
 await promise;assert(!$('c6Knopf').disabled);assert.equal(a.uploads.length,0);assert.equal(a.pollTimers().length,0);checks+=6;
});

console.log(`OK: C6 maintenance DE/EN: ${checks} checks in ${environments} isolated offline DOM scenarios; standby/PIN/file gates, one-shot upload, ambiguous faults, post-reboot confirmation and bounded polling`);
