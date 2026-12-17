"""Exercise the actual generated ISR/flush path and reject unreviewed ports."""
from pathlib import Path
import importlib.util, os, re, subprocess, tempfile

repo=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('patch',repo/'firmware/compat/patch_lvgl_cache_safe.py')
patch=importlib.util.module_from_spec(spec);spec.loader.exec_module(patch)
src=repo/'firmware/managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port_disp.c'
if not src.exists():
 print('SKIP: DSI-Pfadtest braucht die festgelegte esp_lvgl_port-Komponente.');raise SystemExit()
data=src.read_bytes();adapted=patch.adapt(data).decode()
try:patch.adapt(data+b'\n')
except ValueError:pass
else:raise AssertionError('Unknown upstream source accepted')
callback=re.search(r'static IRAM_ATTR bool lvgl_port_flush_dpi_panel_ready_callback\([^;]+?\n\{.*?\n\}',adapted,re.S)[0]
start=adapted.index('    } else if (disp_ctx->disp_type == LVGL_PORT_DISP_TYPE_DSI) {')
end=adapted.index('\n    if (disp_ctx->disp_type',start)
branch=adapted[start:end]
c=r'''#include <assert.h>
#include <stdbool.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#define IRAM_ATTR
#define pdFALSE 0
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define ESP_OK 0
#define ESP_ERR_TIMEOUT 2
#define LVGL_PORT_DISP_TYPE_DSI 3
typedef int BaseType_t;
typedef void *esp_lcd_panel_handle_t;
typedef struct {int unused;} esp_lcd_dpi_panel_event_data_t;
typedef struct {int token;} semaphore_t;
typedef semaphore_t *SemaphoreHandle_t;
typedef struct {int disp_type;SemaphoreHandle_t trans_sem;void *panel_handle;} lvgl_port_display_ctx_t;
static bool isr,pending;
static int mode,ready,draws,fault;
static jmp_buf failure;
static semaphore_t sem;
static lvgl_port_display_ctx_t context={LVGL_PORT_DISP_TYPE_DSI,&sem,NULL},*disp_ctx=&context;
static void *drv=(void *)(uintptr_t)0x1234;
static uint8_t pixels[16],*color_map=pixels;
static int offsetx1,offsety1,offsetx2=1,offsety2=1;
static int xPortInIsrContext(void){return isr;}
static int xSemaphoreGive(SemaphoreHandle_t s){assert(!isr&&s==&sem);s->token=1;return pdTRUE;}
static int xSemaphoreGiveFromISR(SemaphoreHandle_t s,BaseType_t*w){assert(isr&&s==&sem);s->token=1;*w=pdTRUE;return pdTRUE;}
'''+callback+r'''
static void done(bool from_isr){isr=from_isr;assert(lvgl_port_flush_dpi_panel_ready_callback(NULL,NULL,&context)==from_isr);isr=false;pending=false;}
static int xSemaphoreTake(SemaphoreHandle_t s,unsigned ticks){assert(!isr&&s==&sem);if(ticks&&pending)done(true);if(s->token){s->token=0;return pdTRUE;}return pdFALSE;}
static int esp_lcd_panel_draw_bitmap(void*p,int x,int y,int xx,int yy,const void*b){(void)p;(void)x;(void)y;(void)xx;(void)yy;assert(b==pixels&&!isr);draws++;if(mode==3)return 9;if(mode==0)done(true);if(mode==1)pending=true;if(mode==4)done(false);return ESP_OK;}
static void check(int err){if(err){fault=err;longjmp(failure,1);}}
#define ESP_ERROR_CHECK(x) check(x)
static void lv_disp_flush_ready(void*p){assert(!isr&&p==drv&&sem.token==0&&!pending);ready++;}
static void flush(void){if(0){
'''+branch+r'''
}
int main(void){
 for(int i=0;i<1200;i++){mode=i%3==2?4:i%3;sem.token=1;flush();} // stale token; immediate/deferred IRQ and task callback
 assert(ready==1200&&draws==1200);
 mode=2;if(!setjmp(failure)){flush();assert(0);}assert(fault==ESP_ERR_TIMEOUT&&ready==1200);
 mode=3;if(!setjmp(failure)){flush();assert(0);}assert(fault==9&&ready==1200);
 puts("OK: DSI: 1200 immediate/deferred IRQ and task completions, stale tokens, timeout/submit error; no LVGL in ISR; unknown upstream rejected");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(c)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)


def function(text, name):
 """Extract the production definition, ignoring earlier indented call sites."""
 match=re.search(r'(?m)^[A-Za-z_][^\n;{}]*\b'+re.escape(name)+r'\(',text)
 assert match,name
 begin=match.start();brace=text.index('{',match.end())
 depth=1;end=brace+1
 while depth:
  if text[end]=='{':depth+=1
  if text[end]=='}':depth-=1
  end+=1
 return text[begin:end]


def run_c(code):
 with tempfile.TemporaryDirectory() as tmp:
  p=Path(tmp);(p/'test.c').write_text(code)
  subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
  subprocess.run([str(p/'test')],check=True)


# Execute the real generated cleanup with partial allocations. ASan detects
# semaphore-after-containing-free; tracking also forbids freeing borrowed buffers.
cleanup_start=adapted.index('\nerr:\n')
cleanup_end=adapted.index('\n#if LVGL_PORT_HANDLE_FLUSH_READY',cleanup_start)
cleanup=adapted[cleanup_start:cleanup_end]
remove=function(adapted,'lvgl_port_remove_disp')
allocator=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static struct {void *p;size_t n;} live[64];
static int alloc_step, fail_at;
static void *tracked_alloc(size_t n){
 if(++alloc_step==fail_at)return NULL;
 void*p=malloc(n);assert(p);for(int i=0;i<64;i++)if(!live[i].p){live[i].p=p;live[i].n=n;return p;}
 assert(0);return NULL;
}
static void tracked_free(void*p){if(!p)return;for(int i=0;i<64;i++)if(live[i].p==p){live[i].p=NULL;free(p);return;}assert(0);}
static bool alive(const void*p){for(int i=0;i<64;i++)if(live[i].p&&(uintptr_t)p>=(uintptr_t)live[i].p&&(uintptr_t)p<(uintptr_t)live[i].p+live[i].n)return true;return false;}
static void empty(void){for(int i=0;i<64;i++)assert(!live[i].p);}
#define free tracked_free
#define malloc tracked_alloc
'''
run_c(allocator+r'''
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define LVGL_PORT_PPA 1
#define SOC_MIPI_DSI_SUPPORTED 1
#define ESP_IDF_VERSION_VAL(a,b,c) ((a)*10000+(b)*100+(c))
#define ESP_IDF_VERSION ESP_IDF_VERSION_VAL(5,5,5)
#define LVGL_PORT_DISP_TYPE_DSI 3
typedef struct {unsigned marker;} semaphore_t;
typedef semaphore_t *SemaphoreHandle_t;
typedef struct {
 void *draw_buffs[3], *oled_buffer, *ppa_handle, *panel_handle;
 int disp_type;
 SemaphoreHandle_t trans_sem;
 semaphore_t storage;
} lvgl_port_display_ctx_t;
typedef struct {lvgl_port_display_ctx_t *ctx;} lv_display_t;
typedef struct {bool avoid_tearing;} lvgl_port_disp_priv_cfg_t;
typedef struct {void *on_color_trans_done,*on_vsync,*on_frame_buf_complete;} esp_lcd_dpi_panel_event_callbacks_t;
static lvgl_port_display_ctx_t *registered;
static bool detach_fail;
static int locks, callbacks;
static bool lvgl_port_lock(int n){(void)n;locks++;return true;}
static void lvgl_port_unlock(void){assert(locks>0);locks--;}
static void *lv_display_get_driver_data(lv_display_t*d){assert(alive(d));return d->ctx;}
static int esp_lcd_dpi_panel_register_event_callbacks(void*p,const esp_lcd_dpi_panel_event_callbacks_t*c,void*u){
 (void)p;assert(!c->on_color_trans_done&&!c->on_vsync&&!c->on_frame_buf_complete&&!u);
 if(detach_fail)return ESP_FAIL;
 registered=NULL;return ESP_OK;
}
static void lv_disp_remove(lv_display_t*d){assert(alive(d)&&alive(d->ctx)&&registered!=d->ctx);free(d);}
static void vSemaphoreDelete(SemaphoreHandle_t s){assert(alive(s));assert(s->marker==42);s->marker=0;}
static void lvgl_port_ppa_delete(void*p){assert(alive(p));free(p);}
static void late_completion(void){if(registered){assert(alive(registered));assert(registered->trans_sem->marker==42);callbacks++;}}
static lv_display_t *cleanup_error(lvgl_port_display_ctx_t*disp_ctx,lv_display_t*disp,
 const lvgl_port_disp_priv_cfg_t *priv_cfg,void*buf1,void*buf2,SemaphoreHandle_t trans_sem){
 int ret=ESP_FAIL;goto err;
'''+cleanup+'\n'+remove+r'''
static uint8_t borrowed1[8],borrowed2[8];
int main(void){
 for(int stage=0;stage<7;stage++){
  lvgl_port_display_ctx_t *ctx=NULL;lv_display_t*d=NULL;void*b1=NULL,*b2=NULL;
  lvgl_port_disp_priv_cfg_t cfg={.avoid_tearing=stage==6};
  if(stage){ctx=malloc(sizeof(*ctx));memset(ctx,0,sizeof(*ctx));ctx->storage.marker=42;ctx->trans_sem=&ctx->storage;}
  if(stage>=2)b1=stage==6?borrowed1:malloc(16);
  if(stage>=3)b2=stage==6?borrowed2:malloc(16);
  if(stage>=4){d=malloc(sizeof(*d));d->ctx=ctx;}
  if(stage==5){ctx->ppa_handle=malloc(8);ctx->oled_buffer=malloc(8);ctx->draw_buffs[2]=malloc(8);}
  assert(cleanup_error(ctx,d,&cfg,b1,b2,ctx?ctx->trans_sem:NULL)==NULL);empty();
 }
 for(int i=0;i<200;i++){
  lvgl_port_display_ctx_t *ctx=malloc(sizeof(*ctx));memset(ctx,0,sizeof(*ctx));
  ctx->disp_type=LVGL_PORT_DISP_TYPE_DSI;ctx->storage.marker=42;ctx->trans_sem=&ctx->storage;
  ctx->draw_buffs[0]=malloc(8);ctx->draw_buffs[2]=malloc(8);ctx->ppa_handle=malloc(8);
  lv_display_t*d=malloc(sizeof(*d));d->ctx=ctx;registered=ctx;
  late_completion();int before=callbacks;
  if(!i){detach_fail=true;assert(lvgl_port_remove_disp(d)==ESP_FAIL);assert(alive(ctx));late_completion();before=callbacks;detach_fail=false;}
  assert(lvgl_port_remove_disp(d)==ESP_OK);assert(!locks);late_completion();assert(callbacks==before);empty();
 }
 puts("OK: LVGL cleanup: context/partial-buffer/display/PPA failure, semaphore-before-free, borrowed buffers; detach failure and 200 late-IRQ teardown cycles");
}
''')

ppa_src=src.parents[1]/'common/ppa/lcd_ppa.c'
ppa_data=ppa_src.read_bytes();ppa=patch.adapt_ppa(ppa_data).decode()
try:patch.adapt_ppa(ppa_data+b'\n')
except ValueError:pass
else:raise AssertionError('Unknown PPA upstream source accepted')
ppa_struct=ppa[ppa.index('struct lvgl_port_ppa_t {'):ppa.index('};',ppa.index('struct lvgl_port_ppa_t {'))+2]
run_c(allocator+r'''
typedef int esp_err_t, ppa_srm_color_mode_t;
typedef void *ppa_client_handle_t,*lvgl_port_ppa_handle_t;
typedef struct {int oper_type;} ppa_client_config_t;
typedef struct {uint32_t buffer_size;ppa_srm_color_mode_t color_mode;struct {bool buff_dma,buff_spiram;} flags;} lvgl_port_ppa_cfg_t;
typedef struct lvgl_port_ppa_t lvgl_port_ppa_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 1
#define PPA_OPERATION_SRM 1
#define MALLOC_CAP_DMA 1
#define MALLOC_CAP_SPIRAM 2
#define MALLOC_CAP_DEFAULT 4
#define CONFIG_CACHE_L2_CACHE_LINE_SIZE 64
#define PPA_LCD_ENABLE_CB 0
#define ALIGN_UP(n,a) (((n)+(a)-1)&~((a)-1))
#define ESP_GOTO_ON_FALSE(c,e,l,...) do{if(!(c)){ret=(e);goto l;}}while(0)
#define ESP_GOTO_ON_ERROR(c,l,...) do{int e=(c);if(e){ret=e;goto l;}}while(0)
static bool partial_register_failure;
static void *heap_caps_aligned_calloc(size_t a,size_t n,size_t s,unsigned caps){(void)a;(void)caps;void*p=malloc(n*s);if(p)memset(p,0,n*s);return p;}
static int ppa_register_client(const ppa_client_config_t*c,ppa_client_handle_t*h){(void)c;*h=malloc(8);return !*h||partial_register_failure?ESP_ERR_NO_MEM:ESP_OK;}
static int ppa_unregister_client(ppa_client_handle_t h){assert(alive(h));free(h);return ESP_OK;}
'''+ppa_struct+'\n'+function(ppa,'lvgl_port_ppa_create')+'\n'+function(ppa,'lvgl_port_ppa_delete')+r'''
int main(void){
 const lvgl_port_ppa_cfg_t cfg={.buffer_size=128,.flags.buff_spiram=true};
 for(int stage=1;stage<=3;stage++){alloc_step=0;fail_at=stage;assert(lvgl_port_ppa_create(&cfg)==NULL);empty();}
 fail_at=0;partial_register_failure=true;assert(lvgl_port_ppa_create(&cfg)==NULL);empty();partial_register_failure=false;
 for(int i=0;i<200;i++){void*p=lvgl_port_ppa_create(&cfg);assert(p);lvgl_port_ppa_delete(p);empty();}
 puts("OK: Actual PPA constructor: context/buffer/client OOM, partial registration cleanup, 200 allocate/free cycles; unknown upstream rejected");
}
''')

# Configure only a small CMake fixture, never build/flash a second firmware.
# Verify that the successful PPA path is retained and both checked copies are
# actually selected; unsafe static-allocation/LVGL variants must fail early.
import sys
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);fixture=p/'fixture';fixture.mkdir()
 cmake=r'''
cmake_minimum_required(VERSION 3.16)
project(cache_safe_fixture C)
set(CONFIG_LCD_DSI_ISR_CACHE_SAFE ${ENABLE_CACHE})
set(CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION ${STATIC_ALLOCATION})
set(CONFIG_LVGL_VERSION_MAJOR ${LVGL_MAJOR})
set(CONFIG_LVGL_PORT_ENABLE_PPA ${ENABLE_PPA})
set(PYTHON "@PYTHON@")
function(idf_component_get_property result component property)
 set(${result} "@PORT@" PARENT_SCOPE)
endfunction()
set(sources "@PORT@/src/lvgl9/esp_lvgl_port_disp.c")
if(ENABLE_PPA)
 list(APPEND sources "@PORT@/src/common/ppa/lcd_ppa.c")
endif()
add_library(lvgl_port_lib STATIC EXCLUDE_FROM_ALL ${sources})
include("@COMPAT@")
get_target_property(chosen lvgl_port_lib SOURCES)
file(WRITE "${CMAKE_BINARY_DIR}/chosen.txt" "${chosen}")
'''.replace('@PYTHON@',sys.executable).replace('@PORT@',str(src.parents[2])).replace('@COMPAT@',str(repo/'firmware/compat/lvgl_cache_safe.cmake'))
 (fixture/'CMakeLists.txt').write_text(cmake)
 for name,cache,ppa_on,static,major,success in [('ppa',1,1,1,9,True),('no_ppa',1,0,1,9,True),
       ('no_static',1,1,0,9,False),('lvgl8',1,1,1,8,False),('cache_off',0,0,0,8,True)]:
  dest=p/name
  result=subprocess.run(['cmake','-S',str(fixture),'-B',str(dest),f'-DENABLE_CACHE={cache}',f'-DENABLE_PPA={ppa_on}',
                         f'-DSTATIC_ALLOCATION={static}',f'-DLVGL_MAJOR={major}'],capture_output=True,text=True)
  assert (result.returncode==0)==success,(name,result.stdout,result.stderr)
  if not success:continue
  chosen=(dest/'chosen.txt').read_text()
  if cache:
   assert str(dest/'cache_safe/esp_lvgl_port_disp.c') in chosen
   assert ('cache_safe/lcd_ppa.c' in chosen)==bool(ppa_on)
   outputs=[dest/'cache_safe/esp_lvgl_port_disp.c']
   args=[sys.executable,str(repo/'firmware/compat/patch_lvgl_cache_safe.py'),str(src),str(outputs[0])]
   if ppa_on:
    outputs.append(dest/'cache_safe/lcd_ppa.c');args.extend([str(ppa_src),str(outputs[-1])])
   times=[f.stat().st_mtime_ns for f in outputs]
   subprocess.run(args,check=True)
   assert times==[f.stat().st_mtime_ns for f in outputs]
  else:assert 'cache_safe/' not in chosen
 print('OK: CMake: SHA-checked display/PPA copies selected, PPA preserved; static allocation/LVGL guards and idempotent regeneration')

build=Path(os.environ.get('P4_BUILD_DIR',str(repo/'firmware/build')))
config=build/'config/sdkconfig.h'
if config.exists() and '#define CONFIG_LCD_DSI_ISR_CACHE_SAFE 1' in config.read_text():
 commands=__import__('json').loads((build/'compile_commands.json').read_text())
 compiler=__import__('shlex').split(commands[0]['command'])[0]
 objdump=str(Path(compiler).with_name('riscv32-esp-elf-objdump'))
 table=subprocess.check_output([objdump,'-t',str(build/'dieselheizung-fw.elf')],text=True)
 for name in ['lvgl_port_flush_dpi_panel_ready_callback','xQueueGiveFromISR','xQueueGenericSend','xPortInIsrContext',
              'mipi_dsi_dma_trans_done_cb','mipi_dsi_bridge_isr_handler','async_fbcpy_done_cb']:
  row=next(line for line in table.splitlines() if line.split()[-1:]==[name])
  assert '.iram0.text' in row,row
 print('OK: Real P4 ELF: DSI/DW-GDMA refresh, FBCPY completion and FreeRTOS semaphore/context operations are in IRAM')
else:print('SKIP: ELF placement check needs a P4 CACHE_SAFE build (P4_BUILD_DIR).')
