#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openssl/evp.h>
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_http_server.h"

static esp_partition_t factory={.type=0,.subtype=0,.address=0x10000,.size=0xf0000,.label="factory"};
static esp_partition_t slot0={.type=0,.subtype=0x10,.address=0x110000,.size=0xf0000,.label="ota_0"};
static esp_partition_t slot1={.type=0,.subtype=0x11,.address=0x210000,.size=0xf0000,.label="ota_1"};
static const esp_partition_t *running=&factory,*target=&slot0,*chosen;
static unsigned begins,writes,ends,boot_sets,image_checks,invalidations;
static size_t written,fragment=512,fail_read_after=SIZE_MAX;
static esp_err_t begin_error,write_error,end_error,image_error,boot_error,invalidate_error;
static int image_length_delta;
static const char *sha_header;
static char sha_text[65],status_text[40],reply_body[256];
static int64_t now=1;
static bool factory_missing;
static jmp_buf restart_jump;
static unsigned char input[2048],uploaded[2048];

const esp_partition_t *esp_ota_get_running_partition(void) {return running;}
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *p) {(void)p;return target;}
const esp_partition_t *esp_partition_find_first(uint8_t type,uint8_t subtype,const char *label) {
    (void)label;assert(type==0&&subtype==0);return factory_missing?NULL:&factory;
}
esp_err_t esp_ota_begin(const esp_partition_t *p,size_t n,esp_ota_handle_t *handle) {
    begins++;assert(p==target&&p!=running);
    assert((n/4096+1)*4096<=p->size);*handle=42;return begin_error;
}
esp_err_t esp_ota_write(esp_ota_handle_t h,const void *p,size_t n) {
    assert(h==42&&n<=512);writes++;
    if(write_error)return write_error;
    assert(written+n<=sizeof(uploaded));memcpy(uploaded+written,p,n);written+=n;return ESP_OK;
}
esp_err_t esp_ota_end(esp_ota_handle_t h) {assert(h==42);ends++;return end_error;}
esp_err_t esp_partition_write(const esp_partition_t *p,size_t offset,const void *data,size_t n) {
    assert(p==target&&p!=running&&offset==0&&n==4);
    uint32_t header;memcpy(&header,data,4);assert(!header);invalidations++;return invalidate_error;
}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) {boot_sets++;chosen=p;return boot_error;}
esp_err_t esp_image_load(esp_image_load_mode_t mode,const esp_partition_pos_t *p,esp_image_metadata_t *out) {
    image_checks++;assert(mode==ESP_IMAGE_VERIFY&&p->offset==target->address&&p->size==target->size);
    memset(out,0,sizeof(*out));out->image_len=(uint32_t)((int)written+image_length_delta);return image_error;
}
int64_t esp_timer_get_time(void) {return now;}
void esp_restart(void) {longjmp(restart_jump,1);}
uint32_t esp_get_free_heap_size(void) {return 36000;}
size_t httpd_req_get_hdr_value_len(httpd_req_t *r,const char *key) {
    const char *s=!strcmp(key,"X-Firmware-SHA256")?sha_header:r->type;return s?strlen(s):0;
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r,const char *key,char *out,size_t cap) {
    const char *s=!strcmp(key,"X-Firmware-SHA256")?sha_header:r->type;
    if(!s||strlen(s)>=cap)return ESP_FAIL;
    strcpy(out,s);return ESP_OK;
}
esp_err_t httpd_resp_set_status(httpd_req_t *r,const char *s) {(void)r;snprintf(status_text,sizeof(status_text),"%s",s);return ESP_OK;}
esp_err_t httpd_resp_set_type(httpd_req_t *r,const char *s) {(void)r;assert(!strcmp(s,"application/json"));return ESP_OK;}
esp_err_t httpd_resp_set_hdr(httpd_req_t *r,const char *k,const char *v) {(void)r;(void)k;(void)v;return ESP_OK;}
esp_err_t httpd_resp_send(httpd_req_t *r,const char *p,size_t n) {(void)r;assert(n<sizeof(reply_body));memcpy(reply_body,p,n);reply_body[n]=0;return ESP_OK;}
int httpd_req_recv(httpd_req_t *r,char *out,size_t n) {
    if(r->read>=fail_read_after)return ESP_FAIL;
    if(r->read>=1024)return 0;
    if(n>fragment)n=fragment;
    if(n>1024-r->read)n=1024-r->read;
    if(n>fail_read_after-r->read)n=fail_read_after-r->read;
    memcpy(out,r->body+r->read,n);r->read+=n;return (int)n;
}

#include "../firmware/main/ota.c"

static void reset(void) {
    busy=false;restart_pending=false;restart_at=0;
    begins=writes=ends=boot_sets=image_checks=invalidations=0;written=0;fragment=512;fail_read_after=SIZE_MAX;
    begin_error=write_error=end_error=image_error=boot_error=invalidate_error=ESP_OK;image_length_delta=0;
    factory_missing=false;running=&factory;target=&slot0;chosen=NULL;now=1;
    memset(input,0,sizeof(input));memset(uploaded,0,sizeof(uploaded));
    input[0]=0xe9;input[1]=1;input[2]=3;input[3]=0x20;
    uint32_t entry=0x40100080;memcpy(input+4,&entry,4);
    uint32_t address=0x40100000,length=964;memcpy(input+8,&address,4);memcpy(input+12,&length,4);
    memcpy(input+500,tw_ota_identity(),strlen(tw_ota_identity()));
    sha_header=sha_text;status_text[0]=reply_body[0]=0;
}
static void digest(void) {
    unsigned char out[32];unsigned n=0;
    assert(EVP_Digest(input,1024,out,&n,EVP_sha256(),NULL)==1&&n==32);
    for(unsigned i=0;i<32;i++)snprintf(sha_text+2*i,3,"%02x",out[i]);
}
static httpd_req_t request(void) {httpd_req_t r={.content_len=1024,.body=(char*)input,.type="application/octet-stream"};digest();return r;}
static void rejected(httpd_req_t *r,bool opened) {
    assert(tw_ota_handle(r)==ESP_FAIL);assert(strncmp(status_text,"200",3));
    assert(!boot_sets&&!restart_pending&&!tw_ota_busy());assert(ends==(unsigned)opened);
}
static void real_image(const char *path) {
    FILE *file=fopen(path,"rb");assert(file);
    assert(!fseek(file,0,SEEK_END));long size=ftell(file);assert(size>0&&size<0xf0000);rewind(file);
    unsigned char *data=malloc((size_t)size);assert(data&&fread(data,1,(size_t)size,file)==(size_t)size);fclose(file);
    const size_t fragments[]={1,7,512,997};
    const uint32_t addresses[]={0x110000,0x210000};
    for(unsigned a=0;a<2;a++)for(unsigned f=0;f<4;f++) {
        image_reader_t image={0};
        for(size_t offset=0;offset<(size_t)size;) {
            size_t count=(size_t)size-offset;if(count>fragments[f])count=fragments[f];
            assert(image_feed(&image,data+offset,count,(size_t)size,addresses[a]));offset+=count;
        }
        assert(image.phase==3&&image.entry_found&&image.offset==(size_t)size);
    }
    free(data);puts("OK: actual production streaming parser accepts the real built binary in both OTA slots with 1/7/512/997-byte fragments");
}
int main(int argc,char **argv) {
    reset();assert(tw_ota_max_size()==0xeffff);assert(!strcmp(tw_ota_running_label(),"factory"));
    httpd_req_t r=request();fragment=1;
    assert(tw_ota_handle(&r)==ESP_FAIL);assert(!strcmp(status_text,"200 OK"));
    assert(begins==1&&ends==1&&boot_sets==1&&image_checks==1&&chosen==&slot0);
    assert(written==1024&&!memcmp(input,uploaded,1024)&&tw_ota_busy());
    r=request();assert(tw_ota_handle(&r)==ESP_FAIL&&!strcmp(status_text,"409 Conflict"));assert(begins==1);
    now=1499999;tw_ota_poll();now=1500001;
    if(!setjmp(restart_jump)){tw_ota_poll();assert(!"restart was not requested");}
    reset();r=request();running=&slot0;target=&slot1;assert(tw_ota_handle(&r)==ESP_FAIL&&chosen==&slot1);
    reset();r=request();running=&slot1;target=&slot0;assert(tw_ota_handle(&r)==ESP_FAIL&&chosen==&slot0);
    reset();r=request();target=running;rejected(&r,false);assert(!begins);
    reset();r=request();target=NULL;rejected(&r,false);assert(!begins&&tw_ota_max_size()==0);
    reset();r=request();r.content_len=slot0.size;rejected(&r,false);assert(!begins);
    reset();r=request();r.content_len=slot0.size-1;rejected(&r,true);assert(begins==1);
    reset();r=request();r.content_len=15;rejected(&r,false);assert(!begins);
    reset();r=request();r.type="multipart/form-data";rejected(&r,false);assert(!begins);
    reset();r=request();sha_header=NULL;rejected(&r,false);assert(!begins);
    reset();r=request();sha_header="abcd";rejected(&r,false);assert(!begins);
    reset();r=request();sha_text[0]='z';rejected(&r,false);assert(!begins);
    reset();r=request();input[0]=0;digest();rejected(&r,false);assert(!begins);
    reset();r=request();input[1]=17;digest();rejected(&r,false);assert(!begins);
    reset();r=request();input[2]=4;digest();rejected(&r,false);assert(!begins);
    reset();r=request();memset(input+4,0,4);digest();rejected(&r,false);assert(!begins);
    reset();r=request();memset(input+500,0,strlen(tw_ota_identity()));digest();rejected(&r,true);
    reset();r=request();input[700]^=1;rejected(&r,true);assert(!image_checks);
    reset();r=request();fail_read_after=513;rejected(&r,true);
    reset();r=request();r.content_len=2048;rejected(&r,true);assert(written<=1024);
    reset();r=request();begin_error=ESP_ERR_NO_MEM;rejected(&r,false);assert(begins==1);
    reset();r=request();write_error=ESP_FAIL;rejected(&r,true);assert(writes==1);
    reset();r=request();end_error=ESP_FAIL;rejected(&r,true);assert(!image_checks);
    reset();r=request();image_error=ESP_FAIL;rejected(&r,true);assert(image_checks==1);
    reset();r=request();image_length_delta=-16;rejected(&r,true);
    reset();r=request();boot_error=ESP_FAIL;assert(tw_ota_handle(&r)==ESP_FAIL);assert(boot_sets==1&&!tw_ota_busy());
    reset();r=request();input[700]^=1;invalidate_error=ESP_FAIL;
    assert(tw_ota_handle(&r)==ESP_FAIL&&invalidations==1&&!ends&&!boot_sets&&restart_pending);
    reset();r=request();uint32_t bad_length=0xffffffff;memcpy(input+12,&bad_length,4);digest();rejected(&r,false);assert(!begins);
    reset();r=request();uint32_t bad_address=0x40000000;memcpy(input+8,&bad_address,4);digest();rejected(&r,false);assert(!begins);
    reset();r=request();uint32_t wrong_entry=0x40107000;memcpy(input+4,&wrong_entry,4);digest();rejected(&r,true);
    reset();r=request();uint32_t mapped=0x40210010;memcpy(input+4,&mapped,4);memcpy(input+8,&mapped,4);digest();
    assert(tw_ota_handle(&r)==ESP_FAIL&&chosen==&slot0&&!strcmp(status_text,"200 OK"));
    reset();r=request();mapped=0x40210014;memcpy(input+4,&mapped,4);memcpy(input+8,&mapped,4);digest();rejected(&r,false);assert(!begins);
    reset();r=request();bad_length=963;memcpy(input+12,&bad_length,4);digest();rejected(&r,false);assert(!begins);
    reset();r=request();bad_address=0x40107ffc;memcpy(input+8,&bad_address,4);digest();rejected(&r,false);assert(!begins);
    reset();r=request();bad_address=0x40100001;memcpy(input+8,&bad_address,4);digest();rejected(&r,false);assert(!begins);
    reset();r=request();bad_address=0x3ffe8001;memcpy(input+8,&bad_address,4);digest();rejected(&r,false);assert(!begins);
    for(unsigned extra=4;extra<=12;extra+=4) {
        reset();fragment=7;input[1]=2;memset(input+500,0,strlen(tw_ota_identity()));
        uint32_t entry=0x40210010,address=0x40210010,length=480;
        memcpy(input+4,&entry,4);memcpy(input+8,&address,4);memcpy(input+12,&length,4);
        address=0x402101f8-extra;length=476;
        memcpy(input+496,&address,4);memcpy(input+500,&length,4);
        memcpy(input+600,tw_ota_identity(),strlen(tw_ota_identity()));r=request();
        if(extra==8)assert(tw_ota_handle(&r)==ESP_FAIL&&chosen==&slot0&&!strcmp(status_text,"200 OK"));
        else rejected(&r,true);
    }
    reset();r=request();assert(tw_ota_factory(&r)==ESP_FAIL&&!strcmp(status_text,"200 OK")&&chosen==&factory&&restart_pending);assert(!begins&&!writes);
    r=request();assert(tw_ota_factory(&r)==ESP_FAIL&&!strcmp(status_text,"409 Conflict"));assert(boot_sets==1);
    reset();r=request();factory_missing=true;assert(tw_ota_factory(&r)==ESP_FAIL&&!strcmp(status_text,"500 Internal Server Error"));assert(!boot_sets&&!restart_pending);
    reset();r=request();boot_error=ESP_FAIL;assert(tw_ota_factory(&r)==ESP_FAIL&&!restart_pending);
    puts("OK: streamed OTA, actual SHA256, fragmented header/marker, inactive slots, bounded writes, invalid/truncated/wrong images, SDK failures, cleanup, deferred restart and factory restore");
    if(argc>1)real_image(argv[1]);
    return 0;
}
