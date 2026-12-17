#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "scale_core.h"
int main(void){
 assert(tw_decode24(0)==0&&tw_decode24(0x7fffff)==8388607);
 assert(tw_decode24(0x800000)==-8388608&&tw_decode24(0xffffff)==-1);
 tw_calibration_t c={.known=true,.zero_raw=100000,.counts_per_kg=23000};
 tw_filter_t f;tw_filter_init(&f);
 int64_t t=0;for(int i=0;i<13;i++){t+=100000;tw_filter_push(&f,299441+(i%3)-1,t);}
 tw_sample_t s=tw_filter_sample(&f,&c,t);assert(s.valid&&fabs(s.gross_kg-199441/23000.0)<1e-9);
 tw_calibration_t empty={0};s=tw_filter_sample(&f,&empty,t);assert(!s.valid&&s.raw_ready);
 assert(!tw_filter_sample(&f,&c,t+1500001).valid);
 tw_filter_push(&f,8388607,t+100000);assert(!tw_filter_sample(&f,&c,t+100000).valid);
 tw_filter_init(&f);for(int i=0;i<13;i++){t+=100000;tw_filter_push(&f,299441+(i%2?50000:0),t);}
 assert(!tw_filter_sample(&f,&c,t).valid); // Schwappen/Bewegen nicht als stabile Menge melden.
 assert(tw_calibrate(100000,146000,2,&c)&&c.counts_per_kg==23000);
 assert(!tw_calibrate(100000,100001,2,&c));assert(!tw_calibrate(100000,146000,NAN,&c));
 char body[256];assert(tw_payload(body,sizeof(body),"aabbccddeeff","Tankwaage",true,8.671347)>0);
 assert(strstr(body,"\"gewicht_kg\":8.671")&&strstr(body,"\"gueltig\":true"));
 tw_payload(body,sizeof(body),"aabbccddeeff","Tankwaage",true,NAN);assert(strstr(body,"null")&&strstr(body,"false"));
 assert(tw_payload(body,sizeof(body),"bad","Tank",true,1)<0);
 tw_ack_t a;
 const char *ok="{\"ok\":true,\"p4_id\":\"123abc\",\"ausgewaehlt\":true,\"uebernommen\":false,\"intervall_s\":10}";
 assert(tw_ack_parse(ok,strlen(ok),&a)&&a.ok&&a.selected&&!a.accepted&&!strcmp(a.p4_id,"123abc"));
 const char *bad[]={"{\"ok\":true}","{\"ok\":true,\"ok\":false}","[]","<html>ok</html>","{\"ok\":true,\"p4_id\":\"123abc\",\"ausgewaehlt\":true,\"uebernommen\":false,}","{\"ok\":{\"ok\":true},\"p4_id\":\"123abc\",\"ausgewaehlt\":true,\"uebernommen\":false}"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!tw_ack_parse(bad[i],strlen(bad[i]),&a));
 assert(tw_host_valid("192.0.2.10")&&tw_host_valid("dieselheizung.local"));
 assert(!tw_host_valid("http://192.0.2.10")&&!tw_host_valid("p4/api/cmd")&&!tw_host_valid(""));
 puts("OK: HX711 decode, median/stability, stale/saturated/uncalibrated data, explicit calibration, gross-kg payload and bounded P4 identity responses");
 return 0;
}
