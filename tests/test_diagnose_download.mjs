import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import vm from 'node:vm';
import os from 'node:os';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';

const repo=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const html=await fs.readFile(path.join(repo,'firmware/main/web/index.html'),'utf8');
const start=html.indexOf('// ZIP-Archiv ohne externe Bibliothek');
const end=html.indexOf('/* ==========================================================================\n   Zeitschaltuhr (Modal)',start);
assert(start>=0 && end>start);
const code=html.slice(start,end);
// Auch alle anderen eingebetteten Skripte auf Syntaxfehler prüfen.
for(const [i,m] of [...html.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].entries())
  new vm.Script(m[1],{filename:'web-script-'+i+'.js'});
assert.match(html,/id="diagnoseKnopf" onclick="diagnoseHerunterladen\(\)"/);

const fixture={
  '/api/log?was=frames':{stand:1210,ab:10,frames:Array.from({length:1200},(_,i)=>({
    t:300*i,tx:i%2===0,b:'7816000016163605DC10CC78013208230500EB470DAC0000'
  }))},
  '/api/log':{stand:2,ab:0,zeilen:['I (30) ctrl: bereit','W (99) ctrl: Fühler "Flur" fehlt\nzweite Zeile']},
  '/api/log?was=vorher':{stand:1,ab:0,zeilen:['W (9) H_SDIO_DRV: RX buffer alloc failed']},
  '/api/state':{run_state:0,on:false,bus_ok:false,ist:-5,soll:22,soll_hz:1.5},
  '/api/settings':{version:'2026.10.31-test3',not_hz:1.5,fuehler:[{name:'Küche',id:'test'}]}
};
function umgebung(fehler=null){
  const aufrufe=[],downloads=[],blobs=[],timers=new Map();
  let stop=0,fortsetzen=0,angezeigt=true,entfernt=0,timerNr=0;
  const warnungen=new Set();
  const knopf={disabled:false,textContent:'Diagnose als ZIP herunterladen'};
  const hinweis={textContent:'',classList:{
    add:x=>warnungen.add(x),remove:x=>warnungen.delete(x)
  }};
  const modal={classList:{contains:()=>angezeigt}};
  const context={tr:x=>x,uiSet:(e,p,r)=>e[p]=r(),uiAppend:(e,p,r)=>e[p]+=r(),
    TextEncoder,Blob,AbortController,Date,console,setupTab:'mitschnitt',
    $:id=>({diagnoseKnopf:knopf,diagnoseHinweis:hinweis,modal})[id],
    logStoppen:()=>stop++,logStarten:()=>fortsetzen++,
    setTimeout:(f,ms)=>{timers.set(++timerNr,{f,ms});return timerNr;},
    clearTimeout:id=>timers.delete(id),
    URL:{createObjectURL:blob=>{blobs.push(blob);return 'blob:diagnose';},
      revokeObjectURL:()=>{}},
    document:{body:{appendChild:()=>{}},createElement:tag=>{
      assert.equal(tag,'a');
      return {href:'',download:'',click(){
        downloads.push(this.download);
      },remove(){entfernt++;}};
    }},
    fetch:async(pfad,optionen)=>{
      aufrufe.push(pfad);
      assert.equal(optionen.cache,'no-store');
      assert.equal(optionen.method,undefined); // Ausschließlich lesende GETs.
      assert(optionen.signal);
      await Promise.resolve();
      if(fehler==='zu' && pfad==='/api/state') angezeigt=false;
      if(fehler==='netz' && pfad==='/api/log') throw new Error('Funk weg');
      if(fehler==='timeout'){
        const {f}=Array.from(timers.values()).find(t=>t.ms===15000);
        f();
        assert(optionen.signal.aborted);
        const e=new Error('aborted');e.name='AbortError';throw e;
      }
      return {
        ok:!(fehler==='http' && pfad==='/api/log'),status:503,
        json:async()=>{
          if(fehler==='json' && pfad==='/api/settings')
            throw new SyntaxError('invalid JSON');
          if(fehler==='schema' && pfad==='/api/log') return {};
          return fixture[pfad];
        }
      };
    }
  };
  vm.createContext(context);
  vm.runInContext(code,context);
  return {context,aufrufe,downloads,blobs,knopf,hinweis,warnungen,timers,
    status:()=>({stop,fortsetzen,entfernt})};
}
const gut=umgebung();
await Promise.all([
  gut.context.diagnoseHerunterladen(),gut.context.diagnoseHerunterladen()
]);
assert.deepEqual(gut.aufrufe,Object.keys(fixture));
assert.equal(gut.downloads.length,1); // Doppelter Klick wird abgefangen.
assert.match(gut.downloads[0],/^dieselheizung-diagnose-\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d\.zip$/);
assert.equal(gut.blobs[0].type,'application/zip');
assert.equal(gut.knopf.disabled,false);
assert.deepEqual(gut.status(),{stop:1,fortsetzen:1,entfernt:1});
assert.equal(vm.runInContext('diagnoseLaeuft',gut.context),false);
assert.equal(gut.warnungen.size,0);
assert.equal([...gut.timers.values()].filter(t=>t.ms===15000).length,0);
assert.equal(gut.context.diagnoseCrc32(new TextEncoder().encode('123456789')),0xcbf43926);

// Das tatsächlich erzeugte Archiv mit einer unabhängigen ZIP-Implementierung
// öffnen: Inhalt, CRC32, Umlaute und die ungekürzten 1200 Bus-Frames prüfen.
const temp=await fs.mkdtemp(path.join(os.tmpdir(),'diesel-diagnose-'));
try{
  await fs.writeFile(path.join(temp,'diagnose.zip'),
    Buffer.from(await gut.blobs[0].arrayBuffer()));
  const erwartet=Object.fromEntries([
    ['bus-frames.json',fixture['/api/log?was=frames']],
    ['meldungen.json',fixture['/api/log']],
    ['meldungen-vor-neustart.json',fixture['/api/log?was=vorher']],
    ['zustand.json',fixture['/api/state']],
    ['einstellungen.json',fixture['/api/settings']]
  ]);
  await fs.writeFile(path.join(temp,'erwartet.json'),JSON.stringify(erwartet));
  execFileSync('python3',['-c',
    'import json,sys,zipfile; from pathlib import Path; p=Path(sys.argv[1]); e=json.loads((p/"erwartet.json").read_text()); z=zipfile.ZipFile(p/"diagnose.zip"); assert z.testzip() is None; assert z.namelist()==list(e); assert all(json.loads(z.read(n).decode("utf-8"))==v for n,v in e.items()); assert len(json.loads(z.read("bus-frames.json"))["frames"])==1200',
    temp]);
}finally{await fs.rm(temp,{recursive:true,force:true});}
console.log('OK: ZIP mit fünf vollständigen Dateien, CRC32, UTF-8 und 1200 Bus-Frames');

for(const fehler of ['http','json','schema','netz','timeout']){
  const fall=umgebung(fehler);
  await fall.context.diagnoseHerunterladen();
  assert.equal(fall.downloads.length,0,fehler);
  assert.equal(fall.knopf.disabled,false,fehler);
  assert(fall.warnungen.has('warn'),fehler);
  assert.match(fall.hinweis.textContent,/Download nicht erstellt/,fehler);
  assert.equal(fall.status().fortsetzen,1,fehler);
  assert.equal(vm.runInContext('diagnoseLaeuft',fall.context),false,fehler);
  assert.equal(fall.timers.size,0,fehler);
}
const zu=umgebung('zu');
await zu.context.diagnoseHerunterladen();
assert.equal(zu.downloads.length,1);
assert.equal(zu.status().fortsetzen,0);
console.log('OK: HTTP-/JSON-/Netz-/Timeout-Fehler, Doppelklick und geschlossener Reiter');
