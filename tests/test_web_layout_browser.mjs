// Optional real-Chrome geometry/screenshot check; all API traffic is mocked offline.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {pathToFileURL} from 'node:url';
import {state,settings,installOfflineTransport} from './web_ui_fixture.mjs';
const chrome=process.env.CHROME_BIN||'/usr/bin/google-chrome';
if(!fs.existsSync(chrome)){console.log('SKIP: Echter Layout-Test benötigt CHROME_BIN oder /usr/bin/google-chrome.');process.exit(0);}
if(typeof WebSocket!=='function'){console.log('SKIP: Echter Layout-Test benötigt Node.js mit eingebautem WebSocket (Node 22+).');process.exit(0);}
const output=path.resolve(process.argv[2]||fs.mkdtempSync(path.join(os.tmpdir(),'p4-layout-review-')));
fs.mkdirSync(output,{recursive:true});
const html=fs.readFileSync(new URL('../firmware/main/web/index.html',import.meta.url),'utf8');
const reports=[];
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
async function browserSnapshot(directory,file,scenario,screenshot){
 // Chrome CLI windows stop shrinking at 500px. Device emulation avoids a
 // false mobile pass and tests the actual requested 360/390px viewport.
 const child=spawn(chrome,['--headless=new','--no-sandbox','--disable-dev-shm-usage','--disable-gpu','--hide-scrollbars','--force-device-scale-factor=1','--host-resolver-rules=MAP * ~NOTFOUND',`--user-data-dir=${directory}`,'--remote-debugging-port=0','about:blank'],{stdio:['ignore','ignore','pipe']});
 let stderr='';child.stderr.on('data',x=>{stderr=(stderr+x).slice(-2000)});
 let ws;
 try{
  const marker=path.join(directory,'DevToolsActivePort');
  for(let i=0;i<200&&!fs.existsSync(marker);i++)await sleep(50);
  assert(fs.existsSync(marker),'Chrome did not start: '+stderr);
  const port=Number(fs.readFileSync(marker,'utf8').split('\n')[0]);
  const targets=await(await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  ws=new WebSocket(targets.find(t=>t.type==='page').webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{ws.addEventListener('open',resolve,{once:true});ws.addEventListener('error',reject,{once:true});});
  let nextId=0;const pending=new Map();
  ws.addEventListener('message',event=>{const data=JSON.parse(event.data);if(!data.id)return;const item=pending.get(data.id);if(!item)return;pending.delete(data.id);clearTimeout(item.timer);if(data.error)item.reject(Error(JSON.stringify(data.error)));else item.resolve(data.result);});
  const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++nextId;const timer=setTimeout(()=>{pending.delete(id);reject(Error('Chrome protocol timeout '+method));},15000);pending.set(id,{resolve,reject,timer});ws.send(JSON.stringify({id,method,params}));});
  await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride',{width:scenario.width,height:scenario.height,deviceScaleFactor:1,mobile:scenario.width<600});
  await send('Page.navigate',{url:pathToFileURL(file).href});
  const evaluation=await send('Runtime.evaluate',{expression:`new Promise((resolve,reject)=>{let count=0;const timer=setInterval(()=>{const result=document.getElementById('layout-test-result');if(result){clearInterval(timer);resolve(JSON.parse(result.textContent));}else if(++count>160){clearInterval(timer);reject(Error('Layout fixture did not finish'));}},50);})`,awaitPromise:true,returnByValue:true});
  assert(!evaluation.exceptionDetails,JSON.stringify(evaluation.exceptionDetails));
  const report=evaluation.result.value;
  const capture=await send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false,clip:{x:0,y:0,width:scenario.width,height:scenario.height,scale:1}});
  fs.writeFileSync(screenshot,Buffer.from(capture.data,'base64'));
  return report;
 }finally{
  ws?.close();child.kill('SIGTERM');
  if(child.exitCode===null)await Promise.race([new Promise(r=>child.once('exit',r)),sleep(2000)]);
  if(child.exitCode===null)child.kill('SIGKILL');
  fs.rmSync(directory,{recursive:true,force:true,maxRetries:5,retryDelay:100});
 }
}
for(const scenario of [
 {name:'desktop-main',width:1440,height:1000,view:'main'},
 {name:'desktop-consumption',width:1920,height:1080,view:'consumption'},
 {name:'desktop-consumption-en',width:1440,height:1000,view:'consumption',language:'en'},
 {name:'desktop-settings',width:1440,height:1000,view:'settings'},
 {name:'desktop-connection',width:1440,height:1000,view:'connection'},
 {name:'desktop-connection-en',width:1440,height:1000,view:'connection',language:'en'},
 {name:'desktop-c6-update',width:1440,height:1000,view:'maintenance'},
 {name:'desktop-c6-update-en',width:1440,height:1000,view:'maintenance',language:'en'},
 {name:'desktop-pairing',width:1440,height:1000,view:'pairing'},
 {name:'mobile-pairing',width:360,height:780,view:'pairing'},
 {name:'mobile-pairing-en',width:360,height:780,view:'pairing',language:'en'},
 {name:'mobile-main',width:390,height:844,view:'main'},
 {name:'mobile-consumption',width:390,height:844,view:'consumption'},
 {name:'mobile-consumption-en',width:360,height:780,view:'consumption',language:'en'},
 {name:'mobile-settings',width:360,height:780,view:'settings'},
 {name:'mobile-connection',width:360,height:780,view:'connection'},
 {name:'mobile-c6-update',width:360,height:780,view:'maintenance'},
 {name:'mobile-c6-update-en',width:360,height:780,view:'maintenance',language:'en'},
]){
 const directory=fs.mkdtempSync(path.join(os.tmpdir(),'p4-chrome-profile-'));
 const mock=`<script>window.__browserErrors=[];window.addEventListener('error',e=>__browserErrors.push(e.message));(${installOfflineTransport.toString()})(window,${JSON.stringify(state)},${JSON.stringify(settings)});</script>`;
 const inspect=`<script>window.addEventListener('load',()=>setTimeout(async()=>{
  try{
   render(window.__fixtureState);
   const view=${JSON.stringify(scenario.view)};
   if(view==='consumption')verbrauchOeffnen();
   if(view==='settings'){setupOeffnen();setupTabZeigen('verbrauch');await setupLaden();}
   if(view==='pairing'){window.__ble={kopplung:{phase:'code',rest_s:21,code:'021398'},fuehler:[{id:'f2b64d6ec170',name:'Raumfühler im Gartenhaus',gekoppelt:true,wird_entfernt:false,frisch:true,letzte_s:12,rssi:-71,spannung_v:2.94,akku_schwach:true}]};setupOeffnen();setupTabZeigen('heizung');await setupLaden();}
   if(view==='connection'){setupOeffnen();setupTabZeigen('verbindung');await setupLaden();}
   if(view==='maintenance'){setupOeffnen();setupTabZeigen('wartung');await setupLaden();await c6StatusLaden();}
   if(${JSON.stringify(scenario.language||'de')}==='en')await languageToggle();
   await new Promise(r=>setTimeout(r,100));
   if(view==='maintenance')document.getElementById('c6Version').scrollIntoView({block:'center'});
   if(view==='pairing')document.getElementById('bleText').scrollIntoView({block:'center'});
   const active=view==='consumption'?document.querySelector('#verbrauchModal .sheet'):(view==='settings'||view==='maintenance'||view==='connection'||view==='pairing')?document.querySelector('#modal .sheet'):document.querySelector('.app');
   const rect=active.getBoundingClientRect();
   const visible=[...active.querySelectorAll('input,select,button,.srow,strong')].filter(e=>e.getBoundingClientRect().width>0);
   const overflowing=visible.filter(e=>{const r=e.getBoundingClientRect();return r.left<rect.left-1||r.right>rect.right+1}).map(e=>e.id||e.className||e.tagName);
   const karte=c=>{const r=document.querySelector('#modal section.'+c).getBoundingClientRect();return {left:r.left,top:r.top,bottom:r.bottom,height:r.height};};
   const verbindung=view==='connection'?{art:karte('net-mode'),wlan:karte('wifi-settings'),mqtt:karte('mqtt-settings')}:null;
   const result={verbindung,width:innerWidth,documentWidth:document.documentElement.scrollWidth,activeWidth:rect.width,activeLeft:rect.left,activeRight:rect.right,scrollWidth:active.scrollWidth,clientWidth:active.clientWidth,overflowing,errors:window.__browserErrors,requests:window.__requests};
   const pre=document.createElement('pre');pre.id='layout-test-result';pre.style.display='none';pre.textContent=JSON.stringify(result);document.body.append(pre);
  }catch(e){const pre=document.createElement('pre');pre.id='layout-test-result';pre.textContent=JSON.stringify({fatal:String(e),errors:window.__browserErrors});document.body.append(pre);}
 },300));</script>`;
 const preview=html.replace('<head>','<head>'+mock).replace('</body>',inspect+'<div style="position:fixed;bottom:5px;right:10px;font:11px system-ui;color:#9aa5c0;z-index:99;pointer-events:none">Offline-Vorschau · simulierte Werte</div></body>');
 const file=path.join(output,scenario.name+'.html'),screenshot=path.join(output,scenario.name+'.png');fs.writeFileSync(file,preview);
 const report=await browserSnapshot(directory,file,scenario,screenshot);
 assert(!report.fatal,JSON.stringify(report));assert.deepEqual(report.errors,[],scenario.name);
 assert.equal(report.width,scenario.width,scenario.name+' must use the requested actual viewport');
 assert(report.documentWidth<=report.width+1,scenario.name+' page overflows viewport');
 assert(report.activeLeft>=-1&&report.activeRight<=report.width+1,scenario.name+' panel leaves viewport');
 assert(report.scrollWidth<=report.clientWidth+1,scenario.name+' panel has horizontal overflow');
 assert.deepEqual(report.overflowing,[],scenario.name+' controls overflow panel');
 assert(report.activeWidth>=(scenario.width>=1000?900:scenario.width-40),scenario.name+' panel does not use available width');
 assert(!report.requests.some(r=>r.url.startsWith('/api/cmd')||(r.method==='POST'&&r.url!=='/api/language')),scenario.name+' browser preview wrote device state');
 if(scenario.view==='connection'){
  const {art,wlan,mqtt}=report.verbindung;
  assert(art.height>0&&wlan.height>0&&mqtt.height>0,scenario.name+' connection cards visible');
  if(scenario.width>=900){
   // Zwei Spalten: MQTT direkt unter Verbindungsart, WLAN rechts daneben ab gleicher Hoehe.
   assert(Math.abs(mqtt.left-art.left)<=1&&wlan.left>art.left+100,scenario.name+' connection columns');
   assert(Math.abs(wlan.top-art.top)<=1,scenario.name+' WLAN starts beside connection mode');
   assert(mqtt.top-art.bottom>=0&&mqtt.top-art.bottom<=30,scenario.name+' MQTT directly below connection mode: gap '+(mqtt.top-art.bottom));
  }else{
   assert(art.bottom<=wlan.top+1&&wlan.bottom<=mqtt.top+1,scenario.name+' mobile order mode, WLAN, MQTT');
  }
 }
 reports.push({...scenario,...report,screenshot});
 console.log('OK: '+scenario.name+' '+report.activeWidth+'px; no horizontal overflow, mocked APIs only');
}
fs.writeFileSync(path.join(output,'layout-report.json'),JSON.stringify(reports,null,2)+'\n');
console.log('Screenshots: '+output);
