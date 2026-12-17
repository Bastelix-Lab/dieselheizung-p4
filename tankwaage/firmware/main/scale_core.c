#include "scale_core.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool adc_valid(int32_t raw) { return raw > -8388608 && raw < 8388607; }
int32_t tw_decode24(uint32_t bits) {
    bits &= UINT32_C(0xffffff);
    return bits & UINT32_C(0x800000) ? (int32_t)(bits & UINT32_C(0x7fffff)) - 8388608 : (int32_t)bits;
}
bool tw_calibration_valid(const tw_calibration_t *c) {
    return c && c->known && adc_valid(c->zero_raw) && isfinite(c->counts_per_kg) &&
           fabs(c->counts_per_kg) >= 100 && fabs(c->counts_per_kg) <= 8388608.0;
}
bool tw_calibrate(int32_t zero, int32_t reference, double kg, tw_calibration_t *out) {
    if (!out || !adc_valid(zero) || !adc_valid(reference) || !isfinite(kg) || kg < .1 || kg > TW_WEIGHT_MAX_KG)
        return false;
    const int64_t delta = (int64_t)reference - zero;
    if (llabs(delta) < 100) return false;
    tw_calibration_t c = {.known=true,.zero_raw=zero,.counts_per_kg=delta/kg};
    if (!tw_calibration_valid(&c)) return false;
    *out=c;
    return true;
}
void tw_filter_init(tw_filter_t *f) { if (f) { memset(f,0,sizeof(*f)); f->discard=4; } }
void tw_filter_fault(tw_filter_t *f) { if (f) { f->fault=true; f->count=0; f->next=0; f->discard=4; } }
bool tw_filter_push(tw_filter_t *f, int32_t raw, int64_t now) {
    if (!f || now < 0 || !adc_valid(raw)) { tw_filter_fault(f); return false; }
    if (f->count && now < f->last_us) return false;
    if (f->count && now-f->last_us > TW_SAMPLE_MAX_AGE_US) { f->count=0;f->next=0; }
    f->last_us=now;
    f->fault=false;
    if (f->discard) { f->discard--;return false; }
    f->values[f->next]=raw;
    f->next=(uint8_t)((f->next+1)%TW_WINDOW);
    if (f->count<TW_WINDOW) f->count++;
    return true;
}
static void sort(int32_t *v,size_t n) {
    for(size_t i=1;i<n;i++){int32_t x=v[i];size_t j=i;while(j&&v[j-1]>x){v[j]=v[j-1];j--;}v[j]=x;}
}
tw_sample_t tw_filter_sample(const tw_filter_t *f,const tw_calibration_t *cal,int64_t now) {
    tw_sample_t s={.calibrated=tw_calibration_valid(cal)};
    if (!f || now<0 || now<f->last_us) return s;
    const int64_t age=now-f->last_us;
    s.age_ms=(uint32_t)(age/1000>UINT32_MAX?UINT32_MAX:age/1000);
    if (f->fault || f->count<TW_WINDOW || age>TW_SAMPLE_MAX_AGE_US) return s;
    int32_t v[TW_WINDOW], deviation[TW_WINDOW];
    memcpy(v,f->values,sizeof(v));sort(v,TW_WINDOW);
    s.raw=v[TW_WINDOW/2];s.spread=v[TW_WINDOW-1]-v[0];s.raw_ready=true;
    for(size_t i=0;i<TW_WINDOW;i++) deviation[i]=(int32_t)llabs((int64_t)v[i]-s.raw);
    sort(deviation,TW_WINDOW);
    // Ohne Kalibrierung darf der stabile Rohwert beim ausdruecklichen
    // Kalibrieren helfen, wird aber NIEMALS als kg-Messwert ausgegeben.
    if (!tw_calibration_valid(cal)) { s.stable=s.spread<=1000;return s; }
    const double factor=fabs(cal->counts_per_kg);
    s.stable=deviation[TW_WINDOW/2]/factor<=.025 && s.spread/factor<=.15;
    s.gross_kg=((double)s.raw-cal->zero_raw)/cal->counts_per_kg;
    s.valid=s.stable && isfinite(s.gross_kg) && s.gross_kg>=0 && s.gross_kg<=TW_WEIGHT_MAX_KG;
    return s;
}
bool tw_hex_id(const char *s,size_t n) {
    if(!s||strlen(s)!=n)return false;
    for(size_t i=0;i<n;i++)if(!isxdigit((unsigned char)s[i]))return false;
    return true;
}
bool tw_host_valid(const char *s) {
    if(!s||!*s||strlen(s)>63||!isalnum((unsigned char)*s))return false;
    const size_t n=strlen(s);
    if(!isalnum((unsigned char)s[n-1]))return false;
    for(size_t i=0;i<n;i++)if(!isalnum((unsigned char)s[i])&&s[i]!='.'&&s[i]!='-')return false;
    return true;
}

// Flache, begrenzte Antwort. Keine rekursive JSON-Auswertung im kleinen
// ESP8266-Stack und keine Teilantwort-/Substring-Akzeptanz fuer die Ziel-ID.
typedef struct { const char *p,*end; } reader_t;
static void ws(reader_t*r){while(r->p<r->end&&isspace((unsigned char)*r->p))r->p++;}
static bool string(reader_t*r,char*out,size_t n){
    if(r->p==r->end||*r->p++!='"')return false;
    size_t used=0;
    while(r->p<r->end){unsigned char c=(unsigned char)*r->p++;
        if(c=='"'){out[used]=0;return true;}
        if(c<32)return false;
        if(c=='\\'){if(r->p==r->end)return false;c=(unsigned char)*r->p++;if(c!='"'&&c!='\\'&&c!='/')return false;}
        if(used+1>=n)return false;
        out[used++]=(char)c;
    }return false;
}
static bool scalar(const char *p) {
    if (!strcmp(p,"true") || !strcmp(p,"false") || !strcmp(p,"null")) return true;
    if (*p == '-') ++p;
    if (*p == '0') ++p;
    else {
        if (*p < '1' || *p > '9') return false;
        do { ++p; } while (isdigit((unsigned char)*p));
    }
    if (*p == '.') {
        ++p;
        if (!isdigit((unsigned char)*p)) return false;
        do { ++p; } while (isdigit((unsigned char)*p));
    }
    if (*p == 'e' || *p == 'E') {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        if (!isdigit((unsigned char)*p)) return false;
        do { ++p; } while (isdigit((unsigned char)*p));
    }
    return !*p;
}
bool tw_ack_parse(const char *json,size_t length,tw_ack_t*out){
    if(!json||!out||!length||length>256)return false;
    reader_t r={json,json+length};tw_ack_t a={0};unsigned seen=0;
    ws(&r);if(r.p==r.end||*r.p++!='{')return false;ws(&r);
    for(unsigned item=0;item<12;item++){
        if(r.p<r.end&&*r.p=='}'){r.p++;ws(&r);if(r.p!=r.end||seen!=15)return false;*out=a;return true;}
        char key[32],value[80];if(!string(&r,key,sizeof(key)))return false;
        ws(&r);if(r.p==r.end||*r.p++!=':')return false;ws(&r);
        const bool quoted=r.p<r.end&&*r.p=='"';
        if(quoted){if(!string(&r,value,sizeof(value)))return false;}
        else{size_t n=0;while(r.p<r.end&&*r.p!=','&&*r.p!='}'&&!isspace((unsigned char)*r.p)){
            if(n+1>=sizeof(value))return false;
            value[n++]=*r.p++;
        }value[n]=0;if(!n || !scalar(value))return false;}
        unsigned bit=0;
        if(!strcmp(key,"ok"))bit=1;else if(!strcmp(key,"p4_id"))bit=2;
        else if(!strcmp(key,"ausgewaehlt"))bit=4;else if(!strcmp(key,"uebernommen"))bit=8;
        if(bit&&(seen&bit))return false;
        seen|=bit;
        if(bit==2){if(!quoted||!tw_hex_id(value,6))return false;for(size_t i=0;i<7;i++)a.p4_id[i]=(char)tolower((unsigned char)value[i]);}
        else if(bit){if(quoted||(strcmp(value,"true")&&strcmp(value,"false")))return false;
            bool yes=!strcmp(value,"true");if(bit==1)a.ok=yes;else if(bit==4)a.selected=yes;else a.accepted=yes;}
        else if(!strcmp(key,"intervall_s")){char*end;long n=strtol(value,&end,10);if(quoted||!*value||*end||n<1||n>300)return false;a.interval_s=(unsigned)n;}
        ws(&r);if(r.p==r.end)return false;if(*r.p==','){r.p++;ws(&r);if(r.p==r.end||*r.p=='}')return false;}
        else if(*r.p!='}')return false;
    }return false;
}
int tw_payload(char *buf,size_t n,const char *id,const char *name,bool valid,double kg){
    if(!buf||!n||!tw_hex_id(id,12)||!name||strlen(name)>23)return -1;
    char escaped[48];size_t used=0;
    for(const unsigned char*p=(const unsigned char*)name;*p;p++){
        if(*p<32)return -1;
        if(*p=='"'||*p=='\\')escaped[used++]='\\';
        escaped[used++]=(char)*p;
    }escaped[used]=0;
    valid=valid&&isfinite(kg)&&kg>=0&&kg<=TW_WEIGHT_MAX_KG;
    if(!valid)return snprintf(buf,n,"{\"id\":\"%s\",\"name\":\"%s\",\"gewicht_kg\":null,\"gueltig\":false}",id,escaped);
    const unsigned grams=(unsigned)lround(kg*1000);
    return snprintf(buf,n,"{\"id\":\"%s\",\"name\":\"%s\",\"gewicht_kg\":%u.%03u,\"gueltig\":true}",id,escaped,grams/1000,grams%1000);
}
