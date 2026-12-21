// Offline fixture shared by DOM and real-browser layout checks. Never contacts a device.
export const state = {
 language:'de',language_rev:0,run_state:5,run_text:'Läuft',on:true,
 ist:21.1,ist_genau:21.1,soll:22,voltage:11.9,fan_rpm:1900,fan_v:5.4,hx_temp:155,
 glow_v:0,glow_i:0,pump_hz:1.6,error:0,error_text:'',bus_ok:true,start_ok:false,
 fest_hz:false,temp_ok:true,temp_source:1,temp_quelle:'Gartenhaus',temp_alter:2,
 intern_temp:19.5,intern_feuchte:61,link:true,rssi:-49,uptime:4000,
 zeit_ok:true,zeit:'Di 03.11. 17:30',zeit_quelle:'Zeitserver',sanft:true,regel_hz:1.7,
 verbrauch:{heizstart_erfasst:true,l_h:.12672,liter:.325,ml_1000:22,luecken_s:3},
 tank:{quelle:2,kapazitaet_l:20,waage:true,waage_frisch:true,gueltig:true,
 netto_kg:7.334,liter:7.334/.835,prozent:43.9,alter_s:2,dichte_kg_l:.835,
 revision:7,start_ok:true,sperre:0}
};
export const settings = {
 ok:true,version:'offline-ui-preview',partition:'ota_0',language:'de',net_mode:0,
 heiz_modus:0,regel_sanft:true,pump_min:1.7,pump_max:5.4,pump_grenze_min:.8,
 pump_grenze_max:6,not_hz:1.7,pumpe_ml1000:22,tank_dichte_kg_l:.835,
 tank_kapazitaet_ml:20000,tank_quelle:2,tank_waage:true,tank_waage_id:'aabbccddeeff',
 tank_tara_g:1300,tank_tara_gueltig:true,fan_min:1680,fan_max:4500,
 fan_grenze_min:1000,fan_grenze_max:6000,voltage:120,fan_sensor:1,glow_power:5,
 fuehler:[{id:'garden',name:'Gartenhaus',t:21.1,alter:2,korr:0,regelt:true}],
 regelfuehler:'garden',lokal:true,offset:0,korr_grenze:100,rtc:true,zeit_quelle:'Zeitserver'
};

// This function is serializable into the isolated browser preview HTML.
export function installOfflineTransport(w, inputState, inputSettings) {
 const clone=x=>JSON.parse(JSON.stringify(x));
 w.__requests=[];w.__fixtureState=clone(inputState);w.__fixtureSettings=clone(inputSettings);
 w.__lang='de';w.__langRevision=0;w.confirm=()=>false;
 w.WebSocket=class {static OPEN=1;constructor(){this.readyState=0;}send(){}close(){}};
 w.fetch=async(url,options={})=>{
  url=String(url);w.__requests.push({url,method:options.method||'GET',body:options.body});let data;
  if(url==='/api/language'){
   w.__lang=options.body;w.__langRevision++;
   data={ok:true,language:w.__lang,language_rev:w.__langRevision};
  } else if(url.startsWith('/api/state'))data={...w.__fixtureState,language:w.__lang,language_rev:w.__langRevision};
  else if(url.startsWith('/api/settings'))data=w.__fixtureSettings;
  else if(url.startsWith('/api/tankwaage'))data={ok:true,p4_id:'123abc',waagen:[{id:'aabbccddeeff',name:'Tankwaage',alter_s:2,ausgewaehlt:true}]};
  else if(url.startsWith('/api/zeitplan'))data={naechster:'–',slots:[]};
  else if(url.startsWith('/api/wifi'))data={ssid:'Offline preview',verbunden:true,rssi:-49,ap_ssid:'Dieselheizung',ap_pass:'test-only'};
  else if(url.startsWith('/api/mqtt'))data={uri:'mqtt://broker.test',aktiv:true,verbunden:true,user:'test'};
  else if(url==='/api/ble')data=w.__ble||{zustand:'scannt',kopplung:{phase:'aus',rest_s:0},fuehler:[{id:'f2b64d6ec170',name:'Gartenhaus',gekoppelt:true,wird_entfernt:false,frisch:true,letzte_s:12,rssi:-71,spannung_v:3.92,akku_schwach:false}]};
  else if(url.startsWith('/api/log'))data={zeilen:[],frames:[],stand:0,ab:0};
  else if(url==='/api/c6')data={running:'2.3.0',target:'2.12.11',file:'esp-hosted-c6-2.12.11-ota.bin',size:1226704,supported:true,matched:false,busy:false,phase:'idle',result:'none'};
  else throw new Error('Unexpected offline request '+url);
  return {ok:true,status:200,json:async()=>clone(data)};
 };
}
