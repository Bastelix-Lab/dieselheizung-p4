// Offline UI contract tests: no real HTTP/commands, activation needs a confirmed save.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {createRequire} from 'node:module';
import {state,settings,installOfflineTransport} from './web_ui_fixture.mjs';
const require=createRequire(import.meta.url);
let JSDOM,VirtualConsole;
try{({JSDOM,VirtualConsole}=require('jsdom'));}catch{console.log('SKIP: Automatik-DOM-Test braucht npm ci --prefix tests.');process.exit(0);}
const html=fs.readFileSync(new URL('../firmware/main/web/index.html',import.meta.url),'utf8');
const errors=[],vc=new VirtualConsole();vc.on('jsdomError',e=>errors.push(e));
let intervals=0,failMode='',failLanguage=false,saveGate;
const dom=new JSDOM(html,{url:'http://display.test/',runScripts:'dangerously',virtualConsole:vc,beforeParse(w){
 installOfflineTransport(w,{...state,automatik_aktiv:false,automatik_status:0,automatik_rest_s:0},
   {...settings,automatik_aktiv:false,automatik_ein_c:12,automatik_aus_c:15});
 const old=w.fetch;
 w.fetch=async(url,opt={})=>{
  if(String(url)==='/api/language'&&failLanguage){w.__requests.push({url:String(url),method:opt.method||'GET'});return {ok:false,status:500,json:async()=>({ok:false})};}
  if(!String(url).startsWith('/api/settings?automatik_aktiv='))return old(url,opt);
  w.__requests.push({url:String(url),method:opt.method||'GET'});
  if(saveGate)await saveGate;
  if(failMode==='network')throw Error('offline');
  const q=new URL(String(url),'http://display.test/').searchParams;
  const activation=q.get('automatik_aktiv')==='1';
  if(failMode==='409')return {ok:false,status:409,json:async()=>({ok:false})};
  const next={...w.__fixtureSettings,automatik_aktiv:activation,automatik_ein_c:Number(q.get('automatik_ein_c')),automatik_aus_c:Number(q.get('automatik_aus_c'))};
  if(failMode==='reject')return {ok:true,status:200,json:async()=>({...next,ok:false})};
  if(failMode==='incomplete')return {ok:true,status:200,json:async()=>({ok:true})};
  w.__fixtureSettings=next;
  return {ok:true,status:200,json:async()=>next};
 };
 w.setInterval=()=>++intervals;w.setTimeout=()=>1;w.clearTimeout=()=>{};
}});
const w=dom.window,d=w.document,$=id=>d.getElementById(id);
const settle=async()=>{for(let i=0;i<5;i++)await new Promise(setImmediate);};
const edit=(ein,aus,aktiv='1')=>{$('automatikEin').value=ein;$('automatikAus').value=aus;$('automatikAktiv').value=aktiv;w.automatikFormGeaendert();};
const saves=()=>w.__requests.filter(r=>r.url.startsWith('/api/settings?automatik_aktiv='));
await settle();await w.setupLaden();
assert.deepEqual(errors,[]);assert.equal($('automatikEin').value,'12');assert.equal($('automatikAus').value,'15');assert.equal($('automatikAktiv').value,'0');
assert.equal($('automatikEin').min,'8');assert.equal($('automatikAus').max,'35');
const ids=[...d.querySelectorAll('[id]')].map(x=>x.id);assert.equal(new Set(ids).size,ids.length);
const pollCount=intervals;
// No malformed or incomplete threshold configuration reaches the device.
for(const [a,b] of [['','15'],['12',''],['7','15'],['12','36'],['15','15'],['16','15'],['12.5','15'],['-2','0']]){
 const n=saves().length;edit(a,b);await w.automatikSpeichern();assert.equal(saves().length,n);
 assert.match($('automatikSpeichernStatus').textContent,/ganze Temperaturen/);
}
// Drafts stay untouched by pushes, language changes and other settings reads.
edit('11','16');$('tankTara').value='1.45';$('tankKapazitaet').value='5';
w.render({...state,automatik_aktiv:false,automatik_status:0,automatik_rest_s:0});await w.setupLaden();
assert.equal($('automatikEin').value,'11');assert.equal($('automatikAus').value,'16');assert.equal($('automatikAktiv').value,'1');
await w.languageToggle();assert.equal(d.documentElement.lang,'en');
assert.equal($('automatikEin').value,'11');assert.match(d.querySelector('label[for="automatikEin"]').textContent,/Switch on/);
// Failed/ambiguous saves never claim success or discard drafts.
for(const mode of ['network','reject','incomplete']){
 failMode=mode;await w.automatikSpeichern();assert.match($('automatikSpeichernStatus').textContent,/Could not save/);assert.equal($('automatikEin').value,'11');assert.equal($('automatikAktiv').value,'1');assert(!$('automatikSpeichernKnopf').disabled);
}
failMode='409';await w.automatikSpeichern();assert.match($('automatikSpeichernStatus').textContent,/Thermostat/);
failMode='';
// One explicit save carries only the three automation fields, no unrelated settings.
$('tankTara').value='1.45';$('tankKapazitaet').value='5';await w.automatikSpeichern();
assert.match($('automatikSpeichernStatus').textContent,/Automation saved/);
assert.equal(saves().at(-1).url,'/api/settings?automatik_aktiv=1&automatik_ein_c=11&automatik_aus_c=16');
assert.equal($('tankTara').value,'1.45');assert.equal($('tankKapazitaet').value,'5');
// Server state is authoritative; Start remains blocked, Stop available.
for(let status=1;status<=9;status++){
 w.render({...state,language:'en',language_rev:1,on:false,run_state:0,start_ok:true,automatik_aktiv:true,automatik_status:status,automatik_rest_s:status===6?123:0});
 assert($('btnStart').disabled);assert($('btnSollMinus').disabled);assert($('btnSollPlus').disabled);assert($('btnPrime').disabled);assert(!$('btnStop').disabled);assert(!$('automatikKurzstatus').hidden);assert($('automatikStatus').textContent.length>10);
 if(status===6)assert.match($('automatikKurzstatus').textContent,/Minimum pause.*123/);
}
const beforeSoll=w.__requests.length;await w.sollSchritt(1);await w.sollSchritt(-1);assert.equal(w.__requests.length,beforeSoll);
const beforeMode=w.__requests.length;$('heizChips').querySelectorAll('button')[1].click();await settle();assert.equal(w.__requests.length,beforeMode);assert.match($('automatikSpeichernStatus').textContent,/disable local automation/);
w.render({...state,language:'en',language_rev:1,on:false,run_state:0,start_ok:true,automatik_aktiv:false,automatik_status:0,automatik_rest_s:0});
assert(!$('btnStart').disabled);assert(!$('btnSollMinus').disabled);assert(!$('btnPrime').disabled);assert($('automatikKurzstatus').hidden);assert.equal($('automatikAktiv').value,'0');
// Boundary values are accepted, and duplicate clicks while saving are suppressed.
let release;saveGate=new Promise(r=>{release=r;});edit('8','35');const n=saves().length;
const first=w.automatikSpeichern(), second=w.automatikSpeichern();assert.equal(saves().length,n+1);assert($('automatikSpeichernKnopf').disabled);assert($('automatikEin').disabled);release();await Promise.all([first,second]);saveGate=null;
assert.equal(saves().at(-1).url,'/api/settings?automatik_aktiv=1&automatik_ein_c=8&automatik_aus_c=35');assert(!$('automatikEin').disabled);
await w.languageToggle();assert.equal(d.documentElement.lang,'de');assert.match($('automatikSpeichernStatus').textContent,/Automatik gespeichert/);
const beforeModal=w.__requests.length;w.verbrauchOeffnen();w.verbrauchSchliessen();assert.equal(w.__requests.length,beforeModal);assert.equal(intervals,pollCount);
// Shared help root covers the main page, each settings tab, schedules and statistics.
const help=$('hilfeModal'),contexts=['start','heizung','verbindung','verbrauch','geschuetzt','wartung','mitschnitt','zeitplan','statistik'];
assert.equal(help.getAttribute('role'),'dialog');assert.equal(help.getAttribute('aria-modal'),'true');
assert.equal(help.getAttribute('aria-labelledby'),'hilfeTitel');assert.equal(help.getAttribute('aria-hidden'),'true');
assert.equal(help.querySelectorAll('input,select,textarea,form').length,0,'Help has no configuration controls');
const draftValues=()=>['automatikEin','automatikAus','automatikAktiv','tankTara','wlanSsid','mqttUri','pinFeld'].map(id=>$(id).value);
edit('11','17');$('tankTara').value='1.45';$('wlanSsid').value='WLAN Entwurf';$('mqttUri').value='mqtt://draft.local';$('pinFeld').value='12';
const expectedDraft=draftValues();
for(const context of contexts){
 w.setupSchliessen();w.planSchliessen();w.verbrauchSchliessen();
 let trigger,underlying;
 if(context==='start')trigger=$('hilfeStart');
 else if(context==='zeitplan'){w.planOeffnen();await settle();trigger=$('hilfeZeitplan');underlying=$('planModal');}
 else if(context==='statistik'){w.verbrauchOeffnen();trigger=$('hilfeStatistik');underlying=$('verbrauchModal');}
 else{w.setupTabZeigen(context);$('modal').classList.add('show');await settle();trigger=$('hilfeSetup');underlying=$('modal');}
 trigger.focus();const count=w.__requests.length,periods=intervals;trigger.click();
 assert(help.classList.contains('show'),context);assert.equal(help.getAttribute('aria-hidden'),'false');
 assert.equal(w.__requests.length,count,context+' help does not fetch or save');assert.equal(intervals,periods);
 const sections=[...help.querySelectorAll('[data-help]')].filter(e=>!e.hidden);assert(sections.length>0);
 assert(sections.every(e=>e.dataset.help===context),context+' shows only matching sections');
 assert.equal(d.activeElement,$('hilfeSchliessen'));assert(d.querySelector('.app').inert);
 if(underlying){assert(underlying.classList.contains('show'));assert(underlying.inert);}
 const buttons=help.querySelectorAll('button');
 d.dispatchEvent(new w.KeyboardEvent('keydown',{key:'Tab',bubbles:true,cancelable:true}));assert.equal(d.activeElement,buttons[0]);
 d.dispatchEvent(new w.KeyboardEvent('keydown',{key:'Tab',shiftKey:true,bubbles:true,cancelable:true}));assert.equal(d.activeElement,buttons[buttons.length-1]);
 // Language is an explicit action; switching keeps the current help section and drafts.
 await w.languageToggle();assert.equal(d.documentElement.lang,'en');assert.match($('hilfeTitel').textContent,/Help/);
 assert.deepEqual(draftValues(),expectedDraft);assert(sections.every(e=>!e.hidden));
 assert.match(trigger.getAttribute('aria-label'),/Help/);
 await w.languageToggle();assert.equal(d.documentElement.lang,'de');assert.match($('hilfeTitel').textContent,/Hilfe/);
 assert.deepEqual(w.__requests.slice(count).map(r=>r.url),['/api/language','/api/language']);
 // Escape closes help alone, preserving the underlying modal and focus target.
 d.dispatchEvent(new w.KeyboardEvent('keydown',{key:'Escape',bubbles:true,cancelable:true}));
 assert(!help.classList.contains('show'));assert.equal(help.getAttribute('aria-hidden'),'true');assert.equal(d.activeElement,trigger);
 if(underlying)assert(underlying.classList.contains('show'),context+' underlying modal stays open');
 assert(!d.querySelector('.app').inert);assert(!$('modal').inert);assert.deepEqual(draftValues(),expectedDraft);
 trigger.click();help.querySelector('h3:not([hidden])')?.dispatchEvent(new w.MouseEvent('click',{bubbles:true}));assert(help.classList.contains('show'));
 help.dispatchEvent(new w.MouseEvent('click',{bubbles:true}));assert(!help.classList.contains('show'));assert.equal(d.activeElement,trigger);
}
// Failed language persistence remains visible in the currently open help overlay.
$('hilfeStart').click();failLanguage=true;const failedLanguageCalls=w.__requests.length;await w.languageToggle();
assert.equal(d.documentElement.lang,'de');assert(!$('hilfeLanguageHint').hidden);assert.match($('hilfeLanguageHint').textContent,/nicht gespeichert/);
assert(!$('languageHint').hidden);assert.equal(w.__requests.length,failedLanguageCalls+1);assert(!$('hilfeSchliessen').disabled);
failLanguage=false;await w.languageToggle();assert.equal(d.documentElement.lang,'en');assert($('hilfeLanguageHint').hidden);
await w.languageToggle();$('hilfeSchliessen').click();assert(!help.classList.contains('show'));
// Fixed DOM and single event handler: repeated opening adds no bindings, timers or requests.
const count=w.__requests.length,bindings=w.eval('uiBindings.size'),periods=intervals;
for(let i=0;i<100;i++){w.hilfeOeffnen(contexts[i%contexts.length],$('hilfeStart'));w.hilfeSchliessen();}
assert.equal(w.__requests.length,count);assert.equal(intervals,periods);assert.equal(w.eval('uiBindings.size'),bindings);
assert.deepEqual(draftValues(),expectedDraft);
assert(!$('otaHint').hidden);assert.match($('otaHint').textContent,/Stillstand.*Strom trennen/);
assert.match(d.querySelector('[data-help="heizung"]').textContent,/Thermostat/);
assert.match([...help.querySelectorAll('[data-help="heizung"]')].map(x=>x.textContent).join(' '),/10 Minuten.*Stromausfall|Stromausfall.*10/);

assert(!w.__requests.some(r=>r.url.startsWith('/api/cmd')));assert.deepEqual(errors,[]);
console.log('OK: Lokale Heizautomatik + kontextbezogene Hilfe (9 Seiten) DE/EN; Grenzen/Save/Fehler, Entwürfe/Fokus/ESC/Backdrop, Sprachfehler sichtbar, 100 Hilfezyklen ohne neue Polls/Bindings/Heizbefehle');
dom.window.close();
