import assert from 'node:assert/strict';
import fs from 'node:fs';
import {createRequire} from 'node:module';
const require=createRequire(import.meta.url);
let JSDOM,VirtualConsole;
try{({JSDOM,VirtualConsole}=require('jsdom'));}catch{console.log('SKIP: Sprach-DOM-Test braucht npm ci --prefix tests.');process.exit(0);}
const html=fs.readFileSync(new URL('../firmware/main/web/index.html',import.meta.url),'utf8');
const errors=[],requests=[];
let lang='de',revision=0,failSave=false,failScales=false;
const state={intern_temp:18.3,intern_feuchte:63,language:'de',language_rev:0,run_state:5,run_text:'Läuft',on:true,ist:21,ist_genau:21.1,soll:22,voltage:11.7,fan_rpm:1900,fan_v:5.4,hx_temp:155,glow_v:0,glow_i:0,pump_hz:1.6,error:0,error_text:'',bus_ok:true,start_ok:false,fest_hz:false,temp_ok:true,temp_source:2,temp_quelle:'Sensor im Gerät',temp_alter:2,link:true,rssi:-52,uptime:300,zeit_ok:true,zeit:'So 01.11. 13:42',zeit_quelle:'Zeitserver',sanft:true,regel_hz:2.3,verbrauch:{l_h:.12672,liter:.01,ml_1000:22,luecken_s:3},tank:{kapazitaet_l:20,waage:true,waage_frisch:true,gueltig:true,netto_kg:7.62,liter:7.62/.835,prozent:53.4,alter_s:1,dichte_kg_l:.835}};
const setup={ok:true,version:'test7',partition:'ota_0',language:'de',net_mode:0,heiz_modus:0,regel_sanft:true,pump_min:1.3,pump_max:5.4,pump_grenze_min:.8,pump_grenze_max:6,not_hz:1.5,pumpe_ml1000:22,tank_dichte_kg_l:.835,tank_kapazitaet_ml:20000,fan_min:1680,fan_max:4500,fan_grenze_min:1000,fan_grenze_max:6000,voltage:120,fan_sensor:1,glow_power:5,fuehler:[{id:'test-user',name:'Spannung',t:21,alter:1,korr:0,regelt:true}],regelfuehler:'test-user',lokal:true,offset:0,korr_grenze:100,rtc:true,zeit_quelle:'Zeitserver'};
const plan={naechster:'Mo 06:00 ein',slots:[{aktiv:true,tage:62,ein:360,aus:480,soll:18}]};
const vc=new VirtualConsole();vc.on('jsdomError',e=>errors.push(e));
const dom=new JSDOM(html,{url:'http://display.test/',runScripts:'dangerously',virtualConsole:vc,beforeParse(w){
 w.setInterval=()=>1;w.setTimeout=()=>1;w.clearTimeout=()=>{};
 w.WebSocket=class{static OPEN=1;constructor(){this.readyState=0;}};
 w.confirm=()=>false;w.TextEncoder=TextEncoder;
 w.fetch=async(url,options={})=>{
  url=String(url);requests.push({url,...options});let data;
  if(url==='/api/language'){
   if(failSave)return {ok:false,status:500,json:async()=>({ok:false,language:lang,language_rev:revision})};
   assert.equal(options.method,'POST');assert.match(options.body,/^(de|en)$/);
   lang=options.body;revision++;data={ok:true,language:lang,language_rev:revision};
  }else if(url.startsWith('/api/state'))data={...state,language:lang,language_rev:revision};
  else if(url.startsWith('/api/settings'))data=setup;
  else if(url.startsWith('/api/zeitplan'))data=plan;
  else if(url.startsWith('/api/wifi'))data={ssid:'Spannung',verbunden:true,rssi:-52,ap_ssid:'Dieselheizung',ap_pass:'test'};
  else if(url.startsWith('/api/mqtt'))data={uri:'mqtt://broker.test',aktiv:true,verbunden:true,user:'test'};
  else if(url.startsWith('/api/tankwaage')){if(failScales)throw new Error('offline');data={ok:true,p4_id:'123abc',waagen:[{id:'aabbccddeeff',name:'Spannung',alter_s:1,ausgewaehlt:false}]};}
  else if(url.startsWith('/api/log'))data={zeilen:[],frames:[],stand:0,ab:0};
  else throw new Error('Unexpected request '+url);
  return {ok:true,status:200,json:async()=>structuredClone(data)};
 };
}});
const w=dom.window,doc=w.document,$=id=>doc.getElementById(id);
const settle=async()=>{for(let i=0;i<5;i++)await new Promise(setImmediate);};
await settle();assert.deepEqual(errors,[]);
await w.setupLaden();await w.wlanLaden();await w.mqttLaden();await w.planLaden();
assert.deepEqual(errors,[]);
assert.equal($('stateTxt').textContent,'Läuft');
assert.match($('tankKg').textContent,/7,62/);
// Keine alten ECU-Werte als aktuelle Messung anzeigen; Regel-/SHT-Daten bleiben.
const telemetryIds=['voltage','fan_rpm','fan_v','hx_temp','pump_hz','glow_v','glow_i'];
w.render({...state,bus_ok:false,on:true,error:7,error_text:'Zündung fehlgeschlagen',voltage:9,fan_rpm:2222,hx_temp:59,glow_i:1.2});
for(const id of telemetryIds)assert.equal($(id).textContent,'–');
assert.equal($('stateTxt').textContent,'Status unbekannt');assert.equal($('onTxt').textContent,'keine Antwort der Heizung');
assert(!$('err').classList.contains('show'));assert(!$('btnStop').classList.contains('active'));assert($('btnStart').disabled);
assert.equal($('ist').textContent,'21,1');assert.equal($('soll').textContent,'22');assert.equal($('internTemp').textContent,'18,3 °C');
w.render({...state,bus_ok:false,fest_hz:true,ist_hz:5.5,soll_hz:2.3});
assert.equal($('ist').textContent,'–');assert.equal($('soll').textContent,'2,3');
w.render({...state,bus_ok:true,voltage:0,fan_rpm:0,fan_v:0,hx_temp:0,pump_hz:0,glow_v:0,glow_i:0});
assert.equal($('voltage').textContent,'0,0');assert.equal($('fan_rpm').textContent,'0');assert.equal($('hx_temp').textContent,'0');
w.render(state);

$('wlanSsid').value='Meine Küche';$('wlanPass').value='unsubmitted-secret';$('pinFeld').value='12';$('tankDichte').value='0.842';
const planInput=doc.querySelector('#planListe input[type=time]');planInput.value='13:37';
const listener=planInput.onchange;planInput.focus();
const beforeCalls=requests.length;
await w.languageToggle();assert.equal(doc.documentElement.lang,'en');
assert.equal($('stateTxt').textContent,'Running');assert.match($('tankKg').textContent,/7.62/);assert.equal($('dieselRate').textContent,'0.127');
assert.equal($('btnStop').textContent,'Stop');assert.equal($('languageButton').title,'Language');
assert.match($('istLbl').textContent,/Internal sensor/);
w.render({...state,language:'en',language_rev:1,bus_ok:false,error:7});
assert.equal($('stateTxt').textContent,'Status unknown');assert.equal($('onTxt').textContent,'no response from heater');
assert.equal($('voltage').textContent,'–');assert.match($('internTemp').textContent,/18.3/);
w.render({...state,language:'en',language_rev:1});

assert.match($('regelHint').textContent,/Only the selected sensor/);assert.match($('korrRows').textContent,/Correction/);assert.equal(doc.querySelector('#korrRows input').getAttribute('aria-label'),'Sensor name');
assert.match($('planNaechster').textContent,/Mon 06:00 on/);
assert.equal(doc.querySelector('#planListe .zrow label').textContent,'On');
assert.equal($('wlanSsid').value,'Meine Küche');assert.equal($('wlanPass').value,'unsubmitted-secret');assert.equal($('pinFeld').value,'12');assert.equal($('tankDichte').value,'0.842');
assert.equal(doc.querySelector('#planListe input[type=time]'),planInput);assert.equal(planInput.value,'13:37');assert.equal(planInput.onchange,listener);assert.equal(doc.activeElement,planInput);
assert.deepEqual(requests.slice(beforeCalls).map(x=>x.url),['/api/language']);
assert.match($('korrekturen')?.textContent||doc.body.textContent,/Spannung/); // Nutzername, kein Systemtext
await w.languageToggle();assert.equal(doc.documentElement.lang,'de');assert.equal($('btnStop').textContent,'Stopp');assert.equal($('stateTxt').textContent,'Läuft');
assert.match($('regelHint').textContent,/Nur der ausgewählte/);assert.match($('korrRows').textContent,/0,0 K/);assert.equal(planInput.value,'13:37');
// Externe Spracheinstellungen ueber Zustands-Push, verspaetete Frames ignorieren.
w.render({...state,language:'en',language_rev:20,temp_source:1,temp_quelle:'Spannung'});
assert.match($('internTemp').textContent,/18.3/);assert.match($('internFeuchte').textContent,/63/);
assert.equal(doc.documentElement.lang,'en');assert.match($('istLbl').textContent,/Spannung/);assert.doesNotMatch($('istLbl').textContent,/Voltage/);
w.render({...state,language:'de',language_rev:19});assert.equal(doc.documentElement.lang,'en');
w.eval('ws.onopen()');w.render({...state,language:'en',language_rev:0});assert.equal(doc.documentElement.lang,'en');
// PIN- und Netzwerkvalidierung auch nach Sprachwechsel direkt englisch.
$('pinFeld').value='1';await w.pinEntsperren();assert.equal($('pinHint').textContent,'Enter 4 digits.');
// Serverfehler: keine vorgetaeuschte Speicherung.
failSave=true;await w.languageToggle();assert.equal(doc.documentElement.lang,'en');assert.equal($('languageHint').hidden,false);assert.match($('languageHint').textContent,/Could not save/);failSave=false;
// Geraeteneustart setzt den Laufzeitzaehler zurueck, NVS-Sprache bleibt autoritativ.
w.render({...state,language:'de',language_rev:0,uptime:1});assert.equal(doc.documentElement.lang,'de');
// Wiederholte Wechsel und Neubau dynamischer Listen; keine toten DOM-Zeiger sammeln.
for(let i=1;i<=250;i++){
 w.setupZeichnen();w.planZeichnen();w.render({...state,language:i%2?'en':'de',language_rev:i,uptime:i+1});
}
assert(w.eval('uiBindings.size')<=768);assert.deepEqual(errors,[]);
assert(!requests.some(x=>x.url.startsWith('/api/cmd')));
// Small tank and reserve display must not round a blocked 4.98% up to 5%.
w.eval('tankKonfigWartet=true');
w.render({...state,language:'en',language_rev:251,tank:{...state.tank,waage:false,revision:77,kapazitaet_l:5,liter:.249,start_ok:false,sperre:2}});
assert.equal(w.eval('tankKonfigWartet'),false);assert.equal($('tankPlus').disabled,false);
assert.match($('tankLiter').textContent,/0.249 l · 4.9 %/);assert.equal($('tankMenge').max,'5');
assert.match($('tankGrenze').textContent,/0.250/);
w.render({...state,language:'de',language_rev:252,tank:{...state.tank,waage:false,revision:77,kapazitaet_l:5,liter:.249,start_ok:false,sperre:2}});
assert.match($('tankLiter').textContent,/0,249 l · 4,9 %/);
// Direktwahl bleibt explizit; angekuendigte Waage wird nicht automatisch Quelle.
w.setupTabZeigen('verbrauch');await settle();
assert.equal($('tankWaageId').value,'');
assert.match($('tankWaageId').textContent,/Spannung · aabbccddeeff/);
assert.equal($('tankDirektAuswahl').hidden,true);
$('tankQuelle').value='2';w.tankWaagenAuswahlZeigen();assert.equal($('tankDirektAuswahl').hidden,false);
$('tankWaageId').value='aabbccddeeff';$('tankTara').value='1.3';$('tankKapazitaet').value='20';
w.render({...state,language:'en',language_rev:253});
assert.equal($('tankWaageId').value,'aabbccddeeff');assert.match($('tankWaageId').textContent,/Spannung/);assert.doesNotMatch($('tankWaageId').textContent,/Voltage/);
// Fremde Benutzernamen werden nur als Text eingefuegt.
w.eval('tankWaagen=[{id:"112233445566",name:"<img src=x onerror=alert(1)>",alter_s:200}]');
w.tankWaagenZeichnen('aabbccddeeff');assert.equal(doc.querySelector('#tankWaageId img'),null);
assert.match($('tankWaageId').textContent,/aabbccddeeff · unreachable/);assert.equal($('tankWaageId').value,'aabbccddeeff');
w.render({...state,language:'de',language_rev:254});assert.match($('tankWaageId').textContent,/nicht erreichbar/);
assert.equal($('tankQuelle').value,'2');assert.equal($('tankWaageId').value,'aabbccddeeff');
failScales=true;await w.tankWaagenLaden();assert.equal($('tankWaageId').value,'aabbccddeeff');assert.match($('tankWaagenStatus').textContent,/bleibt erhalten/);failScales=false;
// Fehlende ID darf keinen Konfigurationsaufruf ausloesen.
$('tankWaageId').value='';const beforeMissing=requests.length;await w.tankquelleSpeichern();
assert.equal(requests.length,beforeMissing);assert.match($('tankAktion').textContent,/Direktwaage auswählen/);
setup.tank_quelle=2;setup.tank_waage=true;setup.tank_waage_id='aabbccddeeff';state.tank.revision=88;
$('tankWaageId').value='aabbccddeeff';await w.tankquelleSpeichern();
assert(requests.some(r=>r.url.includes('tank_quelle=2&tank_waage_id=aabbccddeeff')));
assert.equal($('tankQuelle').value,'2');assert.equal($('tankWaageId').value,'aabbccddeeff');
assert.equal(w.eval('tankKonfigWartet'),false);
w.render({...state,language:'de',language_rev:254,tank:{...state.tank,quelle:2,topic:'mqtt/unused'}});
assert.equal($('tankQuelleText').textContent,'Direktwaage');assert.doesNotMatch($('tankStatus').textContent,/MQTT/);
assert.deepEqual(errors,[]);assert(!requests.some(r=>r.url.startsWith('/api/cmd')));
console.log('OK: Ganze Weboberflaeche DE/EN, Live-Push, Neustart, 250 Wechsel, Formular/Fokus/Listener erhalten, Nutzernamen, Speicherfehler, keine Heizbefehle');
dom.window.close();
