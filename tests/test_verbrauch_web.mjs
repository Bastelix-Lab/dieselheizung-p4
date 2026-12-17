import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
const html=fs.readFileSync(new URL('../firmware/main/web/index.html',import.meta.url),'utf8');
const code=html.slice(html.indexOf('function verbrauchZeichnen'),html.indexOf('// ---- Rendern eines State-Objekts'));
const felder=Object.fromEntries(['tankWaageId','tankDirektAuswahl','tankWaagenStatus','tankKapazitaet','tankGrenze','tankQuelleText','tankSperre','tankPlus','tankSetzen','tankMenge','tankQuelle','tankTara','tankAktion','tankKg','tankLiter','tankReichweite','tankStatus','tankDichte','tankSpeichern','dieselRate','dieselAktuell','dieselSumme','dieselZeitraum','dieselSpeichern','pumpenMenge'].map(k=>[k,{textContent:'',value:''}]));
felder.tankKapazitaet.value='20';
const aufrufe=[],posts=[];
let fail=false,failState=false,serverState=null;
const c={tr:x=>x,uiSet:(e,p,r)=>e[p]=r(),uiAppend:(e,p,r)=>e[p]+=r(),Number,Math,URLSearchParams,letzterZustand:null,setup:null,$:id=>felder[id],nf:(n,d)=>n.toFixed(d),
  setupLaden:async q=>{aufrufe.push(q);c.setup={ok:true};}};
c.render=d=>{c.letzterZustand=d;};
c.fetch=async(url,options={})=>{
 if(options.method==='POST'){
  posts.push(String(url));if(!fail)c.letzterZustand.tank.revision++;
  return {ok:!fail,json:async()=>({ok:!fail})};
 }
 if(failState)throw new Error("state unavailable");
 return {ok:true,json:async()=>serverState??c.letzterZustand};
};
vm.createContext(c);vm.runInContext(code,c);
c.verbrauchZeichnen({uptime:3600,tank:{kapazitaet_l:20,waage:true,waage_frisch:true,gueltig:true,netto_kg:7.62,liter:7.62/.835,prozent:7.62/.835*5,alter_s:10,dichte_kg_l:.835},verbrauch:{heizstart_erfasst:true,l_h:.12672,liter:.12672,luecken_s:3,ml_1000:22}});
assert.equal(felder.dieselRate.textContent,'0.127');
assert.match(felder.tankLiter.textContent,/9.1 l/);
assert.match(felder.tankKg.textContent,/7.62/);
assert.equal(felder.dieselSumme.textContent,'0.127 l');
assert.match(felder.dieselZeitraum.textContent,/3 Sekunden/);
c.verbrauchZeichnen({verbrauch:{l_h:null,liter:.127,ml_1000:22}});
assert.equal(felder.dieselRate.textContent,'–'); // Busluecke ist keine Nullfoerderung.
c.verbrauchZeichnen({});
assert.equal(felder.dieselSumme.textContent,'–');
assert.equal(felder.tankLiter.textContent,'–'); // Alte Firmware bleibt benutzbar.
for(const wert of ['','NaN','0','4.9','100.1']) {
  felder.pumpenMenge.value=wert;await c.pumpenmengeSpeichern();
}
assert.equal(aufrufe.length,0);
felder.pumpenMenge.value='22.5';await c.pumpenmengeSpeichern();
assert.deepEqual(aufrufe,['?pumpe_ml1000_dml=225']);
assert.match(felder.dieselSpeichern.textContent,/gespeichert/);
assert.match(felder.dieselSpeichern.textContent,/gespeichert/);
c.letzterZustand={tank:{kapazitaet_l:20,waage:false,revision:1}};
for(const value of ['','NaN','-1','21']){felder.tankMenge.value=value;await c.tankManuell('setzen');}
assert.equal(posts.length,0);
felder.tankMenge.value='10';
await Promise.all([c.tankManuell('nachfuellen'),c.tankManuell('nachfuellen')]);
assert.equal(posts.length,1);assert.match(posts[0],/revision=1/);assert.equal(felder.tankMenge.value,'');
assert.match(felder.tankAktion.textContent,/gespeichert/);
fail=true;felder.tankMenge.value='3';await c.tankManuell('nachfuellen');
assert.match(felder.tankAktion.textContent,/Nicht gespeichert/);assert.equal(felder.tankPlus.disabled,false);
c.letzterZustand.tank.waage=true;const before=posts.length;await c.tankManuell('nachfuellen');assert.equal(posts.length,before);
felder.tankQuelle.value='1';felder.tankTara.value='';await c.tankquelleSpeichern();assert.equal(aufrufe.length,1);
felder.tankTara.value='1.3';await c.tankquelleSpeichern();assert.equal(aufrufe.at(-1),'?tank_quelle=1&tank_waage_id=&tank_tara_g=1300&tank_kapazitaet_ml=20000');
c.verbrauchZeichnen({tank:{kapazitaet_l:5,gueltig:true,liter:5,prozent:17,waage:false}});
assert.match(felder.tankLiter.textContent,/5.0 l · 100 %/);assert.equal(felder.tankMenge.max,'5');
assert.match(felder.tankGrenze.textContent,/0.250/);
c.verbrauchZeichnen({tank:{kapazitaet_l:5,gueltig:true,liter:.249,sperre:2,waage:false}});
assert.match(felder.tankLiter.textContent,/0.249 l · 4.9 %/);assert.match(felder.tankSperre.textContent,/unter 5/);
c.letzterZustand={tank:{kapazitaet_l:5,waage:false,revision:2}};
felder.tankMenge.value='5.1';const count=posts.length;await c.tankManuell('nachfuellen');assert.equal(posts.length,count);
for(const n of ['','0.9','100.1','NaN']){felder.tankKapazitaet.value=n;const before=aufrufe.length;await c.tankquelleSpeichern();assert.equal(aufrufe.length,before);}
felder.tankKapazitaet.value='5';await c.tankquelleSpeichern();assert.match(aufrufe.at(-1),/tank_kapazitaet_ml=5000/);
// Config response is followed by a fresh revision before another manual POST.
serverState={tank:{kapazitaet_l:5,waage:false,revision:77}};
felder.tankQuelle.value='0';felder.tankKapazitaet.value='5';await c.tankquelleSpeichern();
assert.equal(c.letzterZustand.tank.revision,77);
fail=false;felder.tankMenge.value='1';await c.tankManuell('nachfuellen');assert.match(posts.at(-1),/revision=77/);
serverState=null;failState=true;await c.tankquelleSpeichern();
assert.equal(vm.runInContext('tankKonfigWartet',c),true);assert.equal(felder.tankPlus.disabled,true);
const oldPosts=posts.length;felder.tankMenge.value='1';await c.tankManuell('nachfuellen');assert.equal(posts.length,oldPosts);
console.log('OK: Verbrauchsanzeige, Brutto/Tara, Heizungszyklus, alte Firmware; POST/Doppelklick/Fehler und Quellenauswahl');
