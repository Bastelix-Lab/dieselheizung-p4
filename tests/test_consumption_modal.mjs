import assert from 'node:assert/strict';
import fs from 'node:fs';
import {createRequire} from 'node:module';
import {state,settings,installOfflineTransport} from './web_ui_fixture.mjs';
const require=createRequire(import.meta.url);
let JSDOM,VirtualConsole;
try{({JSDOM,VirtualConsole}=require('jsdom'));}catch{console.log('SKIP: Verbrauchsmodal-DOM-Test braucht npm ci --prefix tests.');process.exit(0);}
const html=fs.readFileSync(new URL('../firmware/main/web/index.html',import.meta.url),'utf8');
const errors=[],vc=new VirtualConsole();vc.on('jsdomError',e=>errors.push(e));
let intervals=0;
const dom=new JSDOM(html,{url:'http://display.test/',runScripts:'dangerously',virtualConsole:vc,beforeParse(w){
 installOfflineTransport(w,state,settings);w.setInterval=()=>++intervals;w.setTimeout=()=>1;w.clearTimeout=()=>{};
}});
const w=dom.window,d=w.document,$=id=>d.getElementById(id);
const settle=async()=>{for(let i=0;i<5;i++)await new Promise(setImmediate);};
await settle();assert.deepEqual(errors,[]);
const ids=[...d.querySelectorAll('[id]')].map(x=>x.id);
assert.equal(new Set(ids).size,ids.length,'DOM IDs must be unique');
const modal=$('verbrauchModal'),button=$('verbrauchAnsehen');
assert(modal&&button,'Dedicated consumption dialog and entry point exist');
assert.equal(modal.getAttribute('role'),'dialog');assert.equal(modal.getAttribute('aria-modal'),'true');
assert.equal(modal.getAttribute('aria-labelledby'),'verbrauchTitel');
const tankSettings=[...d.querySelectorAll('#modal [data-tab="verbrauch"]')];assert(tankSettings.length);
for(const id of ['tankQuelle','tankWaageId','tankTara','tankKapazitaet','tankMenge','pumpenMenge'])assert(tankSettings.some(s=>s.contains($(id))),id+' stays in settings');
for(const id of ['tankQuelleText','tankKg','tankLiter','tankReichweite','tankStatus','tankSperre','dieselAktuell','dieselSumme','dieselZeitraum'])assert(modal.contains($(id)),id+' belongs to statistics');
assert.equal(modal.querySelectorAll('input,select,textarea,form').length,0,'Statistics are read-only');
assert(!modal.classList.contains('show'));
button.focus();const before=w.__requests.length,beforeIntervals=intervals;button.click();await settle();
assert(modal.classList.contains('show'));assert(!$('modal').classList.contains('show'));
assert.equal(modal.getAttribute('aria-hidden'),'false');assert(d.body.classList.contains('dialog-open'));
assert.equal(w.__requests.length,before,'Opening statistics must not fetch settings or create another poll');
assert.match($('dieselSumme').textContent,/0,325 l/);assert.match($('tankLiter').textContent,/8,8 l/);
assert(modal.contains(d.activeElement),'Dialog receives keyboard focus');
const dialogButtons=modal.querySelectorAll('button');
assert.equal(d.activeElement,dialogButtons[dialogButtons.length-1]);
d.dispatchEvent(new w.KeyboardEvent('keydown',{key:'Tab',bubbles:true,cancelable:true}));assert.equal(d.activeElement,dialogButtons[0]);
d.dispatchEvent(new w.KeyboardEvent('keydown',{key:'Tab',shiftKey:true,bubbles:true,cancelable:true}));assert.equal(d.activeElement,dialogButtons[dialogButtons.length-1]);
// Push updates use the existing state renderer even while the dialog is open.
w.render({...state,verbrauch:{...state.verbrauch,liter:.425,l_h:.23},tank:{...state.tank,liter:8.5}});
assert.equal($('dieselSumme').textContent,'0,425 l');assert.equal($('dieselAktuell').textContent,'0,230 l/h');
assert.match($('tankLiter').textContent,/8,5 l/);
// An interior click keeps the dialog open; a real backdrop click closes it.
$('dieselSumme').dispatchEvent(new w.MouseEvent('click',{bubbles:true}));assert(modal.classList.contains('show'));
modal.dispatchEvent(new w.MouseEvent('click',{bubbles:true}));assert(!modal.classList.contains('show'));assert.equal(d.activeElement,button);
assert.equal(modal.getAttribute('aria-hidden'),'true');assert(!d.body.classList.contains('dialog-open'));
button.click();$('verbrauchSchliessen').click();assert(!modal.classList.contains('show'));assert.equal(d.activeElement,button);
// Closed-dialog pushes and reopening must show the latest data immediately.
w.render({...state,verbrauch:{...state.verbrauch,liter:.525}});button.click();assert.equal($('dieselSumme').textContent,'0,525 l');
d.dispatchEvent(new w.KeyboardEvent('keydown',{key:'Escape',bubbles:true}));assert(!modal.classList.contains('show'));assert.equal(d.activeElement,button);
// Keep unsaved tank configuration and its DOM nodes through dialog/language cycles.
await w.setupLaden();$('tankKapazitaet').value='5';$('tankTara').value='1.45';$('tankMenge').value='2.5';
const capacity=$('tankKapazitaet'),tara=$('tankTara');button.click();
const languageCalls=w.__requests.length;await w.languageToggle();
assert.equal(d.documentElement.lang,'en');assert.equal($('dieselSumme').textContent,'0.525 l');assert.match($('tankQuelleText').textContent,/Direct/);
assert.match($('verbrauchTitel').textContent,/consumption/i);
assert.deepEqual(w.__requests.slice(languageCalls).map(x=>x.url),['/api/language']);
assert.equal($('tankKapazitaet'),capacity);assert.equal($('tankTara'),tara);
assert.equal(capacity.value,'5');assert.equal(tara.value,'1.45');assert.equal($('tankMenge').value,'2.5');
w.render({...state,language:'en',language_rev:1,bus_ok:false,verbrauch:{...state.verbrauch,l_h:.8,liter:.525}});
assert.equal($('dieselAktuell').textContent,'– l/h');assert.equal($('tankReichweite').textContent,'–');
assert.equal($('dieselSumme').textContent,'0.525 l','Bus outage does not discard accumulated consumption');
await w.languageToggle();assert.equal(d.documentElement.lang,'de');
for(let i=0;i<100;i++){w.verbrauchSchliessen();button.click();w.render({...state,verbrauch:{...state.verbrauch,liter:i/1000}});}
assert(w.eval('uiBindings.size')<=768,'Opening statistics does not retain additional DOM bindings');
assert.equal(intervals,beforeIntervals,'Statistics do not add polling intervals');
assert.equal(capacity.value,'5');assert.equal(tara.value,'1.45');
assert(!w.__requests.some(x=>x.url.startsWith('/api/cmd')||x.url.startsWith('/api/tank?')||x.url.includes('pumpe_ml1000_dml=')),'Viewing statistics cannot write heater/tank settings');
assert.deepEqual(errors,[]);
console.log('OK: Statistikmodal getrennt von Tankkonfiguration; Live-Push, DE/EN, Fokus/ESC/Backdrop, Formulare erhalten und keine Steuerbefehle');
dom.window.close();
