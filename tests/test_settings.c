#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/settings.c"

static struct { const char *key; unsigned value; } werte[32];
static int anzahl;
static bool fail_language_write, reenter_language;
static int reenter_result;
static unsigned char tank_blob[32];
static size_t tank_blob_len;
static unsigned char tank_pending[32];
static size_t tank_pending_len;
static bool fail_tank_write;
static bool fail_tank_commit;
static unsigned char auto_blob[16], auto_pending[16];
static size_t auto_blob_len, auto_pending_len;
static bool fail_auto_write, fail_auto_commit, reenter_auto;
static int auto_reenter_result, mode_reenter_result;
static unsigned auto_commits, nvs_writes;
static bool frame_reenter_result;
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*v,size_t*n){
 (void)h;const unsigned char *blob;size_t len;
 if(!strcmp(k,"tank_cfg")){blob=tank_blob;len=tank_blob_len;}
 else if(!strcmp(k,"automatik")){blob=auto_blob;len=auto_blob_len;}
 else return ESP_FAIL;
 if(!len||*n<len)return ESP_FAIL;
 memcpy(v,blob,len);*n=len;return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*v,size_t n){
 (void)h;nvs_writes++;if(!strcmp(k,"automatik")){if(n>sizeof(auto_blob)||fail_auto_write)return ESP_FAIL;memcpy(auto_pending,v,n);auto_pending_len=n;return ESP_OK;}
 if(strcmp(k,"tank_cfg")||n>sizeof(tank_blob)||fail_tank_write)return ESP_FAIL;
 memcpy(tank_pending,v,n);tank_pending_len=n;return ESP_OK;
}
esp_err_t nvs_open(const char*n,int m,nvs_handle_t*h){(void)n;(void)m;*h=1;return ESP_OK;}
void nvs_close(nvs_handle_t h){(void)h;tank_pending_len=0;auto_pending_len=0;}
esp_err_t nvs_commit(nvs_handle_t h){(void)h;if(fail_tank_commit)return ESP_FAIL;if(tank_pending_len){memcpy(tank_blob,tank_pending,tank_pending_len);tank_blob_len=tank_pending_len;tank_pending_len=0;}if(auto_pending_len){if(fail_auto_commit)return ESP_FAIL;memcpy(auto_blob,auto_pending,auto_pending_len);auto_blob_len=auto_pending_len;auto_pending_len=0;auto_commits++;}
 if(reenter_auto){reenter_auto=false;frame_reenter_result=settings_automatik_rahmen_begin();auto_reenter_result=settings_set_automatik(false,12,15);mode_reenter_result=settings_set_heiz_modus(HEIZ_MODUS_FEST_HZ);}
 if(reenter_language){reenter_language=false;reenter_result=settings_set_language(LANG_EN);}return ESP_OK;}
esp_err_t nvs_get_u8(nvs_handle_t h,const char*k,uint8_t*v){(void)h;for(int i=0;i<anzahl;i++)if(!strcmp(werte[i].key,k)){*v=werte[i].value;return ESP_OK;}return ESP_FAIL;}
esp_err_t nvs_set_u8(nvs_handle_t h,const char*k,uint8_t v){(void)h;nvs_writes++;if(fail_language_write&&!strcmp(k,"language"))return ESP_FAIL;for(int i=0;i<anzahl;i++)if(!strcmp(werte[i].key,k)){werte[i].value=v;return ESP_OK;}werte[anzahl].key=k;werte[anzahl++].value=v;return ESP_OK;}
esp_err_t nvs_get_u16(nvs_handle_t h,const char*k,uint16_t*v){(void)h;for(int i=0;i<anzahl;i++)if(!strcmp(werte[i].key,k)){*v=werte[i].value;return ESP_OK;}return ESP_FAIL;}
esp_err_t nvs_set_u16(nvs_handle_t h,const char*k,uint16_t v){(void)h;nvs_writes++;for(int i=0;i<anzahl;i++)if(!strcmp(werte[i].key,k)){werte[i].value=v;return ESP_OK;}werte[anzahl].key=k;werte[anzahl++].value=v;return ESP_OK;}
static unsigned gespeichert(const char*k){uint8_t v=0;assert(nvs_get_u8(1,k,&v)==ESP_OK);return v;}
int main(void){
 nvs_set_u8(1,"pump_min",13);nvs_set_u8(1,"pump_max",54);nvs_set_u8(1,"soll_hz",15);
 settings_init();assert(settings_get().notbetrieb_dHz==15);assert(gespeichert("notbetrieb_hz")==15);
 assert(settings_soll_sichern(22,45)==ESP_OK);
 settings_init();assert(settings_get().notbetrieb_dHz==15);assert(gespeichert("soll_hz")==45);
 assert(settings_set_notbetrieb(20)==ESP_OK);settings_init();assert(settings_get().notbetrieb_dHz==20);
 assert(settings_set_pump(25,54)==ESP_OK);assert(settings_get().notbetrieb_dHz==25);
 settings_init();assert(settings_get().notbetrieb_dHz==25);
 assert(settings_set_notbetrieb(61)==ESP_ERR_INVALID_ARG);assert(settings_get().notbetrieb_dHz==25);
 anzahl=0;settings_init();assert(settings_get().notbetrieb_dHz==settings_get().pump_min_dHz);
 nvs_set_u8(1,"pump_min",255);nvs_set_u8(1,"pump_max",60);nvs_set_u8(1,"notbetrieb_hz",255);
 settings_init();const settings_t c=settings_get();assert(c.pump_min_dHz<c.pump_max_dHz);assert(c.pump_max_dHz<=60);assert(c.notbetrieb_dHz<=c.pump_max_dHz);
 assert(settings_get().tank_dichte_g_l==835);
 // Ab Werk kein Leergewicht: Mit Waage sperrt TANK_TARA_FEHLT den Start.
 assert(settings_get().tank_tara_g==0 && !settings_get().tank_tara_gueltig && !settings_get().tank_waage);
 assert(settings_get().tank_kapazitaet_ml==20000);
 // V2-Altwaage migriert ausdruecklich zu MQTT; noch keine Direktgeraete-ID.
 const struct {uint8_t version,flags;uint16_t tara;uint32_t cap;} v2={2,3,1300,5000};
 nvs_set_blob(1,"tank_cfg",&v2,sizeof(v2));nvs_commit(1);settings_init();
 assert(settings_get().tank_quelle==TANK_QUELLE_MQTT);
 // V1 (4 Byte) enthielt nur Quelle/Tara. Deren Werte bleiben, Kapazitaet wird20l.
 const struct {uint8_t version,flags;uint16_t tara;} legacy={1,3,1750};
 assert(sizeof(legacy)==4);nvs_set_blob(1,"tank_cfg",&legacy,sizeof(legacy));nvs_commit(1);
 settings_init();assert(settings_get().tank_waage&&settings_get().tank_tara_g==1750&&settings_get().tank_tara_gueltig);
 assert(settings_get().tank_kapazitaet_ml==20000);
 assert(settings_set_tankquelle(false,1400,true,5000)==ESP_OK);assert(tank_blob_len==24&&tank_blob[0]==3);
 settings_init();assert(!settings_get().tank_waage&&settings_get().tank_tara_g==1400&&settings_get().tank_kapazitaet_ml==5000);
 fail_tank_commit=true;assert(settings_set_tankquelle(true,1500,true,100000)==ESP_FAIL);fail_tank_commit=false;
 assert(settings_get().tank_kapazitaet_ml==5000&&!settings_get().tank_waage&&settings_get().tank_tara_g==1400);
 settings_init();assert(settings_get().tank_kapazitaet_ml==5000&&!settings_get().tank_waage);
 assert(settings_set_tankquelle(false,1300,true,999)==ESP_ERR_INVALID_ARG);
 assert(settings_set_tankquelle(false,1300,true,100001)==ESP_ERR_INVALID_ARG);
 assert(settings_set_tankquelle(false,1300,true,1000)==ESP_OK);settings_init();assert(settings_get().tank_kapazitaet_ml==1000);
 assert(settings_set_tankquelle(false,1300,true,100000)==ESP_OK);settings_init();assert(settings_get().tank_kapazitaet_ml==100000);
 const struct {uint8_t version,flags;uint16_t tara;uint32_t cap;} invalid={2,3,1700,0};
 nvs_set_blob(1,"tank_cfg",&invalid,sizeof(invalid));nvs_commit(1);settings_init();
 assert(settings_get().tank_kapazitaet_ml==20000&&!settings_get().tank_waage&&settings_get().tank_tara_g==0&&!settings_get().tank_tara_gueltig);
 assert(settings_set_tankquelle(true,1450,true,20000)==ESP_OK);settings_init();
 assert(settings_get().tank_waage && settings_get().tank_tara_g==1450);
 fail_tank_write=true;assert(settings_set_tankquelle(false,500,true,20000)==ESP_FAIL);
 assert(settings_get().tank_waage && settings_get().tank_tara_g==1450&&settings_get().tank_kapazitaet_ml==20000);fail_tank_write=false;
 assert(settings_set_tankquelle(false,1300,true,20000)==ESP_OK);
 assert(settings_set_tankquelle(true,30001,true,20000)==ESP_ERR_INVALID_ARG);
 // Explizite Direktwahl wird atomar gespeichert und ueber Neustart erhalten.
 assert(settings_set_tankquelle_id(TANK_QUELLE_DIREKT,"AABBCCDDEEFF",1300,true,20000)==ESP_OK);
 settings_init();assert(settings_get().tank_waage&&settings_get().tank_quelle==TANK_QUELLE_DIREKT);
 assert(!strcmp(settings_get().tank_waage_id,"aabbccddeeff"));
 assert(settings_set_tankquelle(true,1400,true,5000)==ESP_OK);
 settings_init();assert(settings_get().tank_quelle==TANK_QUELLE_DIREKT&&settings_get().tank_kapazitaet_ml==5000);
 assert(!strcmp(settings_get().tank_waage_id,"aabbccddeeff"));
 assert(settings_set_tankquelle_id(TANK_QUELLE_DIREKT,"bad",1300,true,20000)==ESP_ERR_INVALID_ARG);
 assert(settings_set_tankquelle_id((tank_quelle_t)3,"",1300,true,20000)==ESP_ERR_INVALID_ARG);
 fail_tank_commit=true;assert(settings_set_tankquelle_id(TANK_QUELLE_DIREKT,"112233445566",1300,true,20000)==ESP_FAIL);fail_tank_commit=false;
 settings_init();assert(!strcmp(settings_get().tank_waage_id,"aabbccddeeff"));
 assert(settings_set_tankquelle_id(TANK_QUELLE_MQTT,"aabbccddeeff",1300,true,20000)==ESP_OK);
 settings_init();assert(settings_get().tank_quelle==TANK_QUELLE_MQTT);
 assert(settings_set_tankdichte(840)==ESP_OK);settings_init();assert(settings_get().tank_dichte_g_l==840);
 assert(settings_set_tankdichte(0)==ESP_ERR_INVALID_ARG);
 assert(settings_get().regel_sanft);
 assert(settings_set_regel_sanft(false)==ESP_OK);settings_init();assert(!settings_get().regel_sanft);
 assert(settings_set_regel_sanft(true)==ESP_OK);settings_init();assert(settings_get().regel_sanft);
 assert(settings_get().pumpe_ml1000_dml==220);
 assert(settings_set_pumpenmenge(320)==ESP_OK);assert(settings_get().pumpe_ml1000_dml==320);settings_init();assert(settings_get().pumpe_ml1000_dml==320);
 assert(settings_set_pumpenmenge(0)==ESP_ERR_INVALID_ARG);assert(settings_get().pumpe_ml1000_dml==320);
 // Alte NVS-Daten starten deutsch; Sprache ist unabhaengig von Heizwerten.
 assert(settings_get().language==LANG_DE && settings_get().language_revision==0);
 settings_t before=settings_get();
 assert(settings_set_language(LANG_EN)==ESP_OK);
 assert(settings_get().language==LANG_EN && settings_get().language_revision==1);
 assert(settings_get().heiz_modus==before.heiz_modus && settings_get().notbetrieb_dHz==before.notbetrieb_dHz);
 assert(settings_get().pump_min_dHz==before.pump_min_dHz && settings_get().pumpe_ml1000_dml==before.pumpe_ml1000_dml);
 assert(settings_set_language(LANG_EN)==ESP_OK && settings_get().language_revision==1);
 settings_init();assert(settings_get().language==LANG_EN && settings_get().language_revision==0);
 assert(settings_set_language((language_t)-1)==ESP_ERR_INVALID_ARG);
 assert(settings_set_language((language_t)2)==ESP_ERR_INVALID_ARG);
 fail_language_write=true;
 assert(settings_set_language(LANG_DE)==ESP_FAIL && settings_get().language==LANG_EN && settings_get().language_revision==0);
 fail_language_write=false;reenter_language=true;
 assert(settings_set_language(LANG_DE)==ESP_OK && reenter_result==ESP_FAIL);
 assert(settings_get().language==LANG_DE && settings_get().language_revision==1);
 nvs_set_u8(1,"language",255);settings_init();assert(settings_get().language==LANG_DE);
 // Lokale Automatik: Defaults fuer alte Installationen, atomarer Datensatz.
 assert(!settings_get().automatik_aktiv&&settings_get().automatik_ein_c==12&&settings_get().automatik_aus_c==15&&settings_get().automatik_generation==0);
 assert(settings_set_automatik(true,12,15)==ESP_OK);assert(auto_blob_len==4&&auto_blob[0]==1&&auto_blob[1]==1);
 assert(settings_get().automatik_aktiv&&settings_get().automatik_generation==1);settings_init();assert(settings_get().automatik_aktiv&&settings_get().automatik_generation==1);
 unsigned n=auto_commits;assert(settings_set_automatik(true,12,15)==ESP_OK&&auto_commits==n);
 assert(settings_set_heiz_modus(HEIZ_MODUS_FEST_HZ)==ESP_ERR_INVALID_STATE);
 assert(settings_get().heiz_modus==HEIZ_MODUS_THERMOSTAT);
 assert(settings_set_automatik(true,7,15)==ESP_ERR_INVALID_ARG);
 assert(settings_set_automatik(true,15,15)==ESP_ERR_INVALID_ARG);
 assert(settings_set_automatik(true,16,15)==ESP_ERR_INVALID_ARG);
 assert(settings_set_automatik(true,12,36)==ESP_ERR_INVALID_ARG);
 assert(settings_set_automatik(true,255,15)==ESP_ERR_INVALID_ARG);
 assert(settings_set_automatik(true,12,0)==ESP_ERR_INVALID_ARG);
 assert(auto_commits==n&&settings_get().automatik_ein_c==12);
 fail_auto_write=true;assert(settings_set_automatik(false,10,14)==ESP_FAIL);fail_auto_write=false;
 assert(settings_get().automatik_aktiv&&settings_get().automatik_ein_c==12);
 fail_auto_commit=true;assert(settings_set_automatik(false,10,14)==ESP_FAIL);fail_auto_commit=false;
 assert(settings_get().automatik_aktiv&&settings_get().automatik_aus_c==15);
 settings_init();assert(settings_get().automatik_aktiv&&settings_get().automatik_ein_c==12);
 reenter_auto=true;assert(settings_set_automatik(true,10,14)==ESP_OK);
 assert(auto_reenter_result==ESP_ERR_INVALID_STATE&&mode_reenter_result==ESP_ERR_INVALID_STATE&&!frame_reenter_result);
 assert(settings_get().automatik_aktiv&&settings_get().automatik_ein_c==10);
 assert(settings_set_automatik(false,8,35)==ESP_OK);settings_init();assert(!settings_get().automatik_aktiv);
 assert(settings_get().automatik_ein_c==8&&settings_get().automatik_aus_c==35);
 assert(settings_set_heiz_modus(HEIZ_MODUS_FEST_HZ)==ESP_OK);
 assert(settings_set_automatik(true,12,15)==ESP_ERR_INVALID_STATE);
 assert(!settings_get().automatik_aktiv&&settings_get().heiz_modus==HEIZ_MODUS_FEST_HZ);
 assert(settings_set_automatik(false,12,15)==ESP_OK);
 assert(settings_set_heiz_modus(HEIZ_MODUS_THERMOSTAT)==ESP_OK);
 assert(settings_set_automatik(true,12,15)==ESP_OK);
 auto_blob[0]=2;settings_init();assert(!settings_get().automatik_aktiv&&settings_get().automatik_ein_c==12);
 auto_blob[0]=1;auto_blob[1]=2;settings_init();assert(!settings_get().automatik_aktiv);
 auto_blob[1]=1;auto_blob[2]=15;auto_blob[3]=12;settings_init();assert(!settings_get().automatik_aktiv);
 auto_blob[2]=8;auto_blob[3]=35;auto_blob_len=3;settings_init();assert(!settings_get().automatik_aktiv);
 auto_blob_len=5;settings_init();assert(!settings_get().automatik_aktiv);
 auto_blob_len=4;nvs_set_u8(1,"heiz_modus",HEIZ_MODUS_FEST_HZ);settings_init();assert(!settings_get().automatik_aktiv);
 nvs_set_u8(1,"heiz_modus",HEIZ_MODUS_THERMOSTAT);settings_init();assert(settings_get().automatik_aktiv);
 // Frameguard bleibt ohne Warten/Flash und blockiert beide Schreiber.
 const settings_t guarded=settings_get();unsigned writes=nvs_writes;
 assert(settings_automatik_rahmen_begin());assert(!settings_automatik_rahmen_begin());
 assert(settings_set_automatik(false,12,15)==ESP_ERR_INVALID_STATE);
 assert(settings_set_heiz_modus(HEIZ_MODUS_FEST_HZ)==ESP_ERR_INVALID_STATE);
 assert(nvs_writes==writes&&settings_get().automatik_aktiv==guarded.automatik_aktiv);
 assert(settings_get().automatik_generation==guarded.automatik_generation);
 settings_automatik_rahmen_ende();
 // Ein vollstaendiges Aus/Ein zwischen Controller-Frames bleibt erkennbar.
 const uint32_t generation=settings_get().automatik_generation;
 assert(settings_set_automatik(false,8,35)==ESP_OK);
 assert(settings_get().automatik_generation==generation);
 assert(settings_set_automatik(true,8,35)==ESP_OK);
 assert(settings_get().automatik_generation==generation+1);
 assert(settings_set_automatik(true,8,35)==ESP_OK);
 assert(settings_set_automatik(true,9,35)==ESP_OK);
 assert(settings_get().automatik_generation==generation+1);
 assert(settings_set_automatik(false,9,35)==ESP_OK);
 fail_auto_commit=true;assert(settings_set_automatik(true,9,35)==ESP_FAIL);fail_auto_commit=false;
 assert(!settings_get().automatik_aktiv&&settings_get().automatik_generation==generation+1);
 assert(settings_set_automatik(true,9,35)==ESP_OK);
 assert(settings_get().automatik_generation==generation+2);
 settings_init();assert(settings_get().automatik_aktiv&&settings_get().automatik_generation==1);
 assert(settings_automatik_rahmen_begin());settings_automatik_rahmen_ende();
 // Verzoegerte Stop-Sicherung nimmt aktuelle Grenzen, aber nur dieselbe Aktivierung.
 const uint32_t stop_generation=settings_get().automatik_generation;
 assert(settings_set_automatik(true,10,34)==ESP_OK);
 assert(settings_get().automatik_generation==stop_generation);
 writes=nvs_writes;
 assert(settings_automatik_rahmen_begin());
 assert(settings_automatik_stop_sichern(stop_generation)==ESP_ERR_INVALID_STATE&&nvs_writes==writes);
 settings_automatik_rahmen_ende();
 assert(settings_automatik_stop_sichern(stop_generation)==ESP_OK);
 assert(!settings_get().automatik_aktiv&&settings_get().automatik_ein_c==10&&settings_get().automatik_aus_c==34);
 assert(auto_blob[1]==0&&auto_blob[2]==10&&auto_blob[3]==34);
 writes=nvs_writes;assert(settings_automatik_stop_sichern(stop_generation)==ESP_OK&&nvs_writes==writes);
 assert(settings_set_automatik(true,11,33)==ESP_OK);
 assert(settings_get().automatik_generation==stop_generation+1);
 writes=nvs_writes;assert(settings_automatik_stop_sichern(stop_generation)==ESP_ERR_INVALID_STATE&&nvs_writes==writes);
 assert(settings_get().automatik_aktiv&&settings_get().automatik_ein_c==11&&settings_get().automatik_aus_c==33);
 fail_auto_write=true;assert(settings_automatik_stop_sichern(stop_generation+1)==ESP_FAIL);fail_auto_write=false;
 assert(settings_get().automatik_aktiv&&auto_blob[1]==1);
 fail_auto_commit=true;assert(settings_automatik_stop_sichern(stop_generation+1)==ESP_FAIL);fail_auto_commit=false;
 assert(settings_get().automatik_aktiv&&auto_blob[1]==1);
 assert(settings_automatik_stop_sichern(stop_generation+1)==ESP_OK);
 assert(!settings_get().automatik_aktiv&&settings_get().automatik_ein_c==11&&settings_get().automatik_aus_c==33);
 assert(settings_get().automatik_generation==stop_generation+1);
 settings_init();assert(!settings_get().automatik_aktiv&&settings_get().automatik_generation==0);
 assert(settings_get().automatik_ein_c==11&&settings_get().automatik_aus_c==33);
 puts("OK: Automatik-Settings: Defaults, Persistenz, atomare Fehler, Grenzen, Modus-Sperre, no-op, Frameguard, Generation, Stop-CAS und konkurrierende Schreiber");
 puts("OK: Sprache: Migration, Persistenz, ungültige Werte, Speicherfehler, paralleler Schreibversuch; Heizwerte unverändert");
 puts("OK: Frostschutz-Migration, unabhaengige Speicherung und Pumpengrenzen");
 puts("OK: Tankkonfiguration: 1..100 l, atomare Quelle/Tara/Kapazitaet, V1-Migration, V2-Persistenz und NVS-Fehler");
}
