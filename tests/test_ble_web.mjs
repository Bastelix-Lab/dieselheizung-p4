// Bluetooth-Fühler auf der Webseite: Kopplung mit Code, Entfernen, DE/EN. Kein Gerät nötig.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {createRequire} from 'node:module';
import {state,settings,installOfflineTransport} from './web_ui_fixture.mjs';
const require=createRequire(import.meta.url);
let JSDOM;
try{({JSDOM}=require('jsdom'));}catch{console.log('SKIP: BLE-DOM-Test braucht npm ci --prefix tests.');process.exit(0);}
const html=fs.readFileSync(new URL('../firmware/main/web/index.html',import.meta.url),'utf8');
let timers=new Map(),nr=0;
const dom=new JSDOM(html,{url:'http://display.test/',runScripts:'dangerously',beforeParse(w){
 installOfflineTransport(w,state,settings);
 w.setInterval=()=>1;w.TextEncoder=TextEncoder;
 w.setTimeout=(f,ms)=>{timers.set(++nr,{f,ms});return nr;};w.clearTimeout=id=>timers.delete(id);
}});
const w=dom.window,$=id=>w.document.getElementById(id);
const settle=async()=>{for(let i=0;i<8;i++)await new Promise(setImmediate);};
const bleAnfragen=()=>w.__requests.filter(r=>r.url==='/api/ble');
const poll=()=>[...timers].filter(([,t])=>t.ms===1000||t.ms===5000);
const weiter=async()=>{const p=poll();assert.equal(p.length,1,'genau eine wartende Abfrage');timers.delete(p[0][0]);p[0][1].f();await settle();};
const fuehler=[{id:'f2b64d6ec170',name:'Gartenhaus',gekoppelt:true,wird_entfernt:false,frisch:true,letzte_s:12,rssi:-71,spannung_v:2.94,akku_schwach:true}];
const phase=(k,f=[])=>{w.__ble={kopplung:{rest_s:20,...k},fuehler:f};};
await settle();
assert.equal(bleAnfragen().length,0,'bei geschlossenen Einstellungen keine Abfrage');

phase({phase:'aus'});
w.setupOeffnen();await settle();
assert.equal($('bleKnopf').textContent,'Fühler koppeln');assert($('bleKopplung').hidden);assert(!$('bleKnopf').disabled);
assert.equal(poll()[0][1].ms,5000);

// Kopplung: Suche -> Code -> bestätigt -> fertig
phase({phase:'sucht'});$('bleKnopf').click();await settle();
assert.deepEqual({...bleAnfragen().at(-1)},{url:'/api/ble',method:'POST',body:'start'});
assert.match($('bleText').textContent,/^Suche Fühler/);assert.equal($('bleKnopf').textContent,'Kopplung abbrechen');
assert($('bleCode').hidden&&$('bleJa').hidden&&$('bleNein').hidden);
assert.equal(poll()[0][1].ms,1000,'während der Kopplung jede Sekunde');
phase({phase:'code',code:'021398'});await weiter();
assert.equal($('bleCode').textContent,'021 398');assert(!$('bleCode').hidden&&!$('bleJa').hidden&&!$('bleNein').hidden);
await w.languageToggle();await settle();
assert.equal($('bleText').textContent,'Does the sensor show the same code?');assert.equal($('bleJa').textContent,'Code matches');
await w.languageToggle();await settle();
const davor=w.__requests.filter(r=>r.url.startsWith('/api/settings')).length;
phase({phase:'prueft'});$('bleJa').click();await settle();
assert.equal(bleAnfragen().at(-1).body,'ja 021398');assert($('bleJa').hidden);
$('bleJa').click();await settle();assert.equal(bleAnfragen().filter(r=>/^ja/.test(r.body||'')).length,1,'ohne anstehenden Code keine zweite Antwort');
phase({phase:'fertig',name:'Raumfühler c170'},fuehler);await weiter();
assert.equal($('bleText').textContent,'Gekoppelt: Raumfühler c170');assert.equal($('bleKnopf').textContent,'Fertig');
assert.equal(w.__requests.filter(r=>r.url.startsWith('/api/settings')).length,davor+1,'Fühlerauswahl einmal neu geladen');
await weiter();assert.equal(w.__requests.filter(r=>r.url.startsWith('/api/settings')).length,davor+1);
phase({phase:'aus'},fuehler);$('bleKnopf').click();await settle();assert.equal(bleAnfragen().at(-1).body,'ende');

// Ablehnen und Fehlertext in beiden Sprachen
phase({phase:'code',code:'750126'},fuehler);await weiter();
phase({phase:'fehler',text:'Code abgelehnt, nicht gekoppelt'},fuehler);$('bleNein').click();await settle();
assert.equal(bleAnfragen().at(-1).body,'nein 750126');
assert.equal($('bleText').textContent,'Code abgelehnt, nicht gekoppelt');assert($('bleText').classList.contains('warn'));
await w.languageToggle();await settle();assert.equal($('bleText').textContent,'Code rejected, not paired');
await w.languageToggle();await settle();assert.equal($('bleKnopf').textContent,'Fühler koppeln');
// Jeder Fehlertext der Firmware hat eine Übersetzung.
const link=fs.readFileSync(new URL('../firmware/main/ble_link.c',import.meta.url),'utf8');
const texte=[...link.matchAll(/"([A-ZÄÖÜ][^"%\n]* [^"%\n]*)"/g)].map(m=>m[1]).filter(t=>!link.includes('ESP_LOG')||!new RegExp('ESP_LOG[^;]*"'+t.replace(/[.*+?^${}()|[\]\\]/g,'\\$&')+'"').test(link));
assert(texte.length>=9,texte.join());
const en=JSON.parse(html.match(/const I18N_EN = (\{[\s\S]*?\});\nlet uiLanguage/)[1]);
const display=fs.readFileSync(new URL('../firmware/main/language_texts.def',import.meta.url),'utf8');
for(const t of new Set(texte)){assert(en[t],'Web-Übersetzung fehlt: '+t);assert(display.includes(`X("${t}",`),'Display-Übersetzung fehlt: '+t);}

// Liste: Akkuwarnung, Entfernen nur nach Rückfrage
assert.match($('bleListe').textContent,/Gartenhaus.*zuletzt vor 12 s · -71 dBm · 2,94 V · Akku schwach, bitte laden/s);
const n=bleAnfragen().length;
w.confirm=()=>false;$('bleListe').querySelector('button').click();await settle();assert.equal(bleAnfragen().length,n);
let frage='';w.confirm=t=>{frage=t;return true;};
// Die Antwort meldet ihn als entfernt: sofort weg aus der Liste, die
// Abmeldung beim Fühler läuft im Hintergrund.
phase({phase:'aus'},[{...fuehler[0],wird_entfernt:true}]);$('bleListe').querySelector('button').click();await settle();
assert.match(frage,/Gartenhaus · f2b64d6ec170/);assert.equal(bleAnfragen().at(-1).body,'entfernen f2b64d6ec170');
assert.equal($('bleListe').children.length,0);assert.doesNotMatch($('bleListe').textContent,/Gartenhaus/);

// Anderer Reiter oder geschlossen: keine weitere Abfrage
w.setupTabZeigen('wartung');await settle();assert.equal(poll().filter(([,t])=>String(t.f).includes('/api/ble')).length,0);
w.setupTabZeigen('heizung');await settle();w.setupSchliessen();
assert.equal(poll().filter(([,t])=>String(t.f).includes('/api/ble')).length,0);
assert(!w.__requests.some(r=>r.url.startsWith('/api/cmd')));
console.log('OK: Bluetooth-Fühler im Web: Code bestätigen/ablehnen, alle Fehlertexte DE/EN, Entfernen mit Rückfrage, Abfrage nur bei offenem Reiter');
process.exit(0);
