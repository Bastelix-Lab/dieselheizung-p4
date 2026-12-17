"""Execute production OTA trial/atomic UI heartbeat using a virtual clock.

No firmware build, flash, real network, GPIO or device access occurs here.
"""
from pathlib import Path
import re, subprocess, tempfile

repo=Path(__file__).resolve().parents[1]
main=(repo/'firmware/main/main.c').read_text()
ui=(repo/'firmware/main/ui.c').read_text()
probe=main[main.index('static bool ota_probe_gesund('):main.index('\nvoid app_main(')]
heartbeat=ui[ui.index('uint32_t ui_fortschritt(void)'):ui.index('\n}',ui.index('uint32_t ui_fortschritt(void)'))+2]
tick=ui[ui.index('static void tick_cb('):ui.index('// --- Aufbau')]
advance=re.search(r'    atomic_fetch_add_explicit\(&s_ui_ticks, 1, memory_order_relaxed\);',tick)[0]
assert tick.index(advance)>tick.rfind('lv_label_set_text')
start=ui[ui.index('esp_err_t ui_start(void)'):]
assert start.index('atomic_store_explicit(&s_ui_ticks, 0')<start.index('lvgl_port_init')
tail=start[start.rindex('    if (lvgl_port_lock(0))'):]
assert 'esp_timer_start_once(s_ota_probe, 60LL * 1000000)' in main
check=main.index('const bool gesund = ota_probe_gesund(')
assert check<main.index('esp_ota_mark_app_valid_cancel_rollback()')

code=r'''#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <limits.h>
static _Atomic uint32_t s_ui_ticks;
'''+heartbeat+r'''
static const char *TAG="trial";
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_NO_MEM 2
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
#define ESP_RETURN_ON_FALSE(c,e,...) do{if(!(c))return(e);}while(0)
#define pdMS_TO_TICKS(x) (x)
#define NET_MODE_OFF 2
static int64_t now, next_tick, freeze_at, bus_ready_at, web_ready_at, bus_dead_at, web_dead_at;
static bool network_off;
static struct {int net_mode;} settings_get(void){return (__typeof__(settings_get())){.net_mode=network_off?NET_MODE_OFF:0};}
static bool controller_bereit(void){return now>=bus_ready_at&&now<bus_dead_at;}
static bool webserver_bereit(void){return now>=web_ready_at&&now<web_dead_at;}
static int64_t esp_timer_get_time(void){return now;}
static void completed_tick(void){
'''+advance+r'''
}
static void vTaskDelay(unsigned ms){
 now+=(int64_t)ms*1000;
 while(next_tick<=now){if(next_tick<freeze_at)completed_tick();next_tick+=500000;}
}
'''+probe+r'''
typedef int esp_err_t, lv_timer_t, lv_display_t;
static bool lock_ok, timer_fail;
static unsigned locks, timer_creates, builds;
static lv_timer_t timer_storage;
static bool lvgl_port_lock(int ticks){(void)ticks;if(!lock_ok)return false;locks++;return true;}
static void lvgl_port_unlock(void){assert(locks);locks--;}
static void lv_display_set_rotation(lv_display_t*d,int r){(void)d;(void)r;assert(locks);}
static void ui_bauen(void){builds++;}
static void setup_bauen(void){}
static void service_bauen(void){}
static void automatik_bauen(void){}
static void plan_bauen(void){}
static void info_bauen(void){}
static void wisch_cb(void*x){(void)x;}
static void tick_cb(lv_timer_t*t){(void)t;}
static lv_timer_t *lv_timer_create(void(*callback)(lv_timer_t*),unsigned period,void*arg){assert(callback==tick_cb&&period==500&&!arg&&locks);timer_creates++;return timer_fail?NULL:&timer_storage;}
static void lv_obj_add_event_cb(void*o,void(*cb)(void*),int e,void*u){(void)o;(void)cb;(void)e;(void)u;}
#define LV_DISPLAY_ROTATION_90 1
#define LV_EVENT_GESTURE 1
#define DISPLAY_V_RES 800
#define DISPLAY_H_RES 480
#define SEITEN 6
static void *s_seiten[SEITEN],*s_screen_haupt,*s_screen_automatik,*s_screen_plan,*s_screen_setup,*s_screen_service,*s_screen_info;
static esp_err_t ui_start_tail(void){lv_display_t *disp=NULL;
'''+tail+r'''
static void reset(void){
 now=0;next_tick=500000;freeze_at=bus_dead_at=web_dead_at=INT64_MAX;
 bus_ready_at=web_ready_at=0;network_off=false;atomic_store(&s_ui_ticks,0);
 locks=timer_creates=builds=0;lock_ok=true;timer_fail=false;
}
int main(void){
 reset();assert(ota_probe_gesund(true,true,true));assert(now==10000000&&ui_fortschritt()==20);
 reset();assert(!ota_probe_gesund(true,true,false)&&now==0); // Wi-Fi never substitutes for a missing UI.
 reset();assert(!ota_probe_gesund(false,true,true)&&now==0);
 reset();assert(!ota_probe_gesund(true,false,true)&&now==0);
 reset();freeze_at=0;assert(!ota_probe_gesund(true,true,true)&&now<=2000000); // Before the DMA timeout.
 reset();freeze_at=5000000;assert(!ota_probe_gesund(true,true,true)&&now<10000000);
 reset();bus_dead_at=6000000;assert(!ota_probe_gesund(true,true,true));
 reset();web_dead_at=6000000;assert(!ota_probe_gesund(true,true,true));
 reset();web_ready_at=INT64_MAX;assert(!ota_probe_gesund(true,true,true)&&now==10000000);
 reset();bus_ready_at=INT64_MAX;assert(!ota_probe_gesund(true,true,true)&&now==10000000);
 reset();bus_ready_at=2000000;web_ready_at=3000000;assert(ota_probe_gesund(true,true,true)&&now==13000000);
 reset();network_off=true;web_ready_at=INT64_MAX;assert(ota_probe_gesund(true,true,true));
 reset();atomic_store(&s_ui_ticks,UINT32_MAX-3);assert(ota_probe_gesund(true,true,true)); // Wrap is progress too.
 reset();lock_ok=false;assert(ui_start_tail()==ESP_FAIL&&!locks&&!builds&&!timer_creates);
 reset();timer_fail=true;assert(ui_start_tail()==ESP_ERR_NO_MEM&&!locks&&builds==1&&timer_creates==1);
 reset();assert(ui_start_tail()==ESP_OK&&!locks&&builds==1&&timer_creates==1);
 puts("OK: Production OTA trial: UI mandatory, 10s real tick progress, frozen UI/dead bus/web rejected, delayed network/offline mode/wrap; UI lock/timer failures truthful; 60s fallback preserved");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(code)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
