"""Run the complete boot-video source against asynchronous DMA/AVI mocks."""
from pathlib import Path
import re,subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
production=(repo/'firmware/main/boot_video.c').read_text()
production=re.sub(r'^#include[^\n]*\n','',production,flags=re.M)
prefix=r'''#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
typedef int esp_err_t,BaseType_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT 2
#define ESP_LOGI(t,...) ((void)(t))
#define ESP_LOGE(t,...) ((void)(t))
#define IRAM_ATTR
#define pdFALSE 0
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define tskNO_AFFINITY -1
#define DISPLAY_H_RES 480
#define DISPLAY_V_RES 800
#define FRAME_TYPE_VIDEO 1
#define JPEG_DECODE_OUT_FORMAT_RGB565 1
#define JPEG_DEC_RGB_ELEMENT_ORDER_BGR 1
#define JPEG_YUV_RGB_CONV_STD_BT601 1
#define JPEG_DEC_ALLOC_OUTPUT_BUFFER 1
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_MMAP_DATA 1
typedef struct {int count;} StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
typedef void *jpeg_decoder_handle_t;
typedef struct {int output_format,rgb_order,conv_std;} jpeg_decode_cfg_t;
typedef struct {int timeout_ms;} jpeg_decode_engine_cfg_t;
typedef struct {int buffer_direction;} jpeg_decode_memory_alloc_cfg_t;
typedef struct {int type;uint8_t*data;size_t data_bytes;struct{int width,height;}video_info;} frame_data_t;
typedef void *avi_player_handle_t,*esp_lcd_panel_handle_t;
typedef struct {int unused;} esp_lcd_dpi_panel_event_data_t;
typedef bool(*done_cb_t)(esp_lcd_panel_handle_t,esp_lcd_dpi_panel_event_data_t*,void*);
typedef struct {done_cb_t on_color_trans_done;} esp_lcd_dpi_panel_event_callbacks_t;
typedef struct {size_t buffer_size;void(*video_cb)(frame_data_t*,void*);void(*avi_play_end_cb)(void*);int priority,coreID;size_t stack_size;} avi_player_config_t;
typedef struct {size_t size;} esp_partition_t;
typedef int esp_partition_mmap_handle_t;
static bool pending,isr,started,stopped,no_partition;
static int mode,fault,decoders,mappings,heap_allocations,frames,unregistered;
static void *allocated_rgb;
static done_cb_t installed;
static avi_player_config_t player_cfg;
static jmp_buf error_jump;
static void check(int err){if(err){fault=err;longjmp(error_jump,1);}}
#define ESP_ERROR_CHECK(x) check(x)
static void release(void*p){if(p){free(p);heap_allocations--;}}
static void tracked_free(void*p){if(p){assert(p==allocated_rgb&&!pending&&(!started||stopped));release(p);allocated_rgb=NULL;}}
#define free tracked_free
static const esp_partition_t*esp_partition_find_first(int t,int s,const char*n){(void)t;(void)s;(void)n;static esp_partition_t p={64};return no_partition?NULL:&p;}
static int esp_partition_mmap(const esp_partition_t*p,int off,size_t n,int type,const void**out,esp_partition_mmap_handle_t*h){(void)p;(void)off;(void)n;(void)type;static const uint8_t avi[64]={'R','I','F','F',12,0,0,0,'A','V','I',' '};*out=avi;*h=1;mappings++;return ESP_OK;}
static void esp_partition_munmap(esp_partition_mmap_handle_t h){(void)h;assert(!started||stopped);mappings--;}
static int jpeg_new_decoder_engine(const jpeg_decode_engine_cfg_t*c,jpeg_decoder_handle_t*h){(void)c;*h=(void*)(uintptr_t)1;decoders++;return ESP_OK;}
static int jpeg_del_decoder_engine(jpeg_decoder_handle_t h){(void)h;assert(!pending&&(!started||stopped));decoders--;return ESP_OK;}
static void*jpeg_alloc_decoder_mem(size_t n,const jpeg_decode_memory_alloc_cfg_t*c,size_t*out){(void)c;*out=n;if(mode==3)return NULL;allocated_rgb=malloc(n);assert(allocated_rgb);heap_allocations++;return allocated_rgb;}
static int jpeg_decoder_process(jpeg_decoder_handle_t h,const jpeg_decode_cfg_t*c,const void*in,size_t n,void*out,size_t cap,uint32_t*len){(void)h;(void)c;(void)in;(void)n;assert(!pending&&out==allocated_rgb);memset(out,0x12,cap);*len=(uint32_t)cap;return ESP_OK;}
static bool xPortInIsrContext(void){return isr;}
static int xSemaphoreGive(SemaphoreHandle_t s){assert(s&&!isr);s->count=1;return pdTRUE;}
static int xSemaphoreGiveFromISR(SemaphoreHandle_t s,BaseType_t*w){assert(s&&isr);s->count=1;*w=pdTRUE;return pdTRUE;}
static void complete(void){assert(pending&&installed);pending=false;isr=mode!=1;installed(NULL,NULL,NULL);isr=false;}
static int xSemaphoreTake(SemaphoreHandle_t s,unsigned ticks){assert(s&&!isr);if(ticks&&pending&&mode!=2)complete();if(s->count){s->count=0;return pdTRUE;}return pdFALSE;}
static SemaphoreHandle_t xSemaphoreCreateBinary(void){if(mode==4)return NULL;SemaphoreHandle_t s=malloc(sizeof(*s));assert(s);s->count=0;heap_allocations++;return s;}
static SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t*s){s->count=0;return s;}
static void vSemaphoreDelete(SemaphoreHandle_t s){assert(s&&!pending&&(!started||stopped));release(s);}
static void*display_panel(void){return (void*)(uintptr_t)1;}
static int esp_lcd_panel_draw_bitmap(void*p,int x,int y,int xx,int yy,const void*b){(void)p;(void)x;(void)y;(void)xx;(void)yy;assert(b==allocated_rgb&&!pending);pending=true;frames++;if(mode==0)complete();return ESP_OK;}
static int esp_lcd_dpi_panel_register_event_callbacks(void*p,const esp_lcd_dpi_panel_event_callbacks_t*c,void*u){(void)p;assert(!u&&!pending);installed=c->on_color_trans_done;if(!installed)unregistered++;return ESP_OK;}
static int avi_player_init(avi_player_config_t c,avi_player_handle_t*h){if(mode==5)return ESP_FAIL;player_cfg=c;*h=(void*)(uintptr_t)1;started=true;return ESP_OK;}
static int avi_player_play_from_memory(avi_player_handle_t h,uint8_t*data,size_t n){(void)h;(void)data;(void)n;frame_data_t f={.type=FRAME_TYPE_VIDEO,.video_info={480,800}};for(int i=0;i<3;i++)player_cfg.video_cb(&f,NULL);player_cfg.avi_play_end_cb(NULL);return ESP_OK;}
static int avi_player_deinit(avi_player_handle_t h){(void)h;if(mode==6)return ESP_ERR_TIMEOUT;assert(!pending);stopped=true;return ESP_OK;}
'''
suffix=r'''
#undef free
static void reset(void){assert(!heap_allocations&&!mappings&&!decoders);started=stopped=pending=isr=no_partition=false;installed=NULL;fault=0;}
static void simulated_reset_cleanup(void){pending=false;stopped=true;if(s_rgb){tracked_free(s_rgb);s_rgb=NULL;}if(s_fertig){vSemaphoreDelete(s_fertig);s_fertig=NULL;}if(s_dec){jpeg_del_decoder_engine(s_dec);s_dec=NULL;}mappings=0;installed=NULL;}
int main(void){
 for(int i=0;i<100;i++){reset();mode=i%2;boot_video_abspielen();assert(frames==(i+1)*3&&!installed);}
 for(mode=3;mode<=5;mode++){reset();boot_video_abspielen();assert(!installed&&!heap_allocations&&!decoders&&!mappings);}
 reset();mode=2;if(!setjmp(error_jump)){boot_video_abspielen();assert(0);}assert(fault==ESP_ERR_TIMEOUT&&allocated_rgb);simulated_reset_cleanup();
 reset();mode=6;if(!setjmp(error_jump)){boot_video_abspielen();assert(0);}assert(fault==ESP_ERR_TIMEOUT&&allocated_rgb);simulated_reset_cleanup();
 reset();no_partition=true;mode=0;boot_video_abspielen();reset();
 assert(unregistered==100);
 puts("OK: Produktions-Bootvideo: 300 DMA-Frames, IRQ/Task, Puffer-Wiederverwendung, OOM, Deinit-/DMA-Timeout ohne vorzeitiges Free, 100 sichere Uebernahmen an LVGL");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(prefix+production+suffix)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
