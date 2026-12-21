"""Run the host's real length function across the 20-bit counter wrap, before and after the correction."""
from pathlib import Path
import importlib.util, re, subprocess, tempfile

repo=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('patch',repo/'firmware/compat/patch_esp_hosted_sdio.py')
patch=importlib.util.module_from_spec(spec);spec.loader.exec_module(patch)
src=repo/'firmware/managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c'
if not src.exists():
 print('SKIP: SDIO-Zählertest braucht die festgelegte esp_hosted-Komponente.');raise SystemExit()
data=src.read_bytes()
try:patch.adapt(data+b'\n')
except ValueError:pass
else:raise AssertionError('Unknown upstream source accepted')
original,adapted=data.decode(),patch.adapt(data).decode()
assert 'dropping read");\n\t\treturn ESP_FAIL;' in adapted and 'PKT_LEN reg all-ones' not in adapted

c=r'''#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define ESP_FAIL -1
#define ESP_SLAVE_LEN_MASK 0xFFFFF
#define ESP_RX_BYTE_MAX 0x100000
#define ESP_RX_BUFFER_SIZE 1536
#define H_SDIO_HOST_STREAMING_MODE 1
#define H_SDIO_HOST_RX_MODE 1
#define ESP_SLAVE_PACKET_LEN_REG 0x60
#define ACQUIRE_LOCK true
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define TAG ""
static uint32_t sdio_rx_byte_count, reg; static void *sdio_handle;
static int read_reg(void *c,uint32_t r,uint8_t *d,uint16_t n,bool l){(void)c;(void)r;(void)l;(void)n;*(uint32_t*)(void*)d=reg;return 0;}
static struct {struct {int (*_h_sdio_read_reg)(void*,uint32_t,uint8_t*,uint16_t,bool);} *funcs;} g_h;
static __typeof__(*g_h.funcs) funcs={read_reg};
@FN@
static int laenge(uint32_t *n){
#if KOMBI
 return sdio_get_len_from_slave(n,reg,ACQUIRE_LOCK);
#else
 return sdio_get_len_from_slave(n,ACQUIRE_LOCK);
#endif
}
/* Upper 12 bits hold a check value for the counter, modelled as the sum of its
 * two 10-bit halves. The device log prints the real register at 0xFFFFF. */
static uint32_t hw(uint32_t z){z&=0xFFFFF;return (((z&0x3FF)+(z>>10))<<20)|z;}
int main(void){
 uint32_t n; g_h.funcs=&funcs;
 /* Every transition to and from the critical value. */
 for(uint32_t l=1;l<=40000;l++){
  sdio_rx_byte_count=0xFFFFF-l; reg=hw(0xFFFFF);
  if(laenge(&n)||n!=l) return 10;
  sdio_rx_byte_count=0xFFFFF; reg=hw(0xFFFFF+l);
  if(laenge(&n)||n!=l) return 11;
 }
 /* C6 model: no new packet until the last one has been fetched. */
 uint32_t c6=0; uint64_t bytes=0,treffer=0; srand(1); sdio_rx_byte_count=0;
 while(bytes<20000000000ULL && treffer<20){
  uint32_t l=24+(uint32_t)rand()%400; c6=(c6+l)&0xFFFFF; reg=hw(c6); treffer+=c6==0xFFFFF;
  if(laenge(&n)) {printf("%.0f MB",bytes/1048576.0);return 12;}
  if(n!=l) return 13;
  sdio_rx_byte_count=(sdio_rx_byte_count+n)%ESP_RX_BYTE_MAX; bytes+=l;
 }
 if(treffer<20) return 14;
 /* A truly disconnected bus must still be rejected. */
 reg=UINT32_MAX; if(!laenge(&n)||n) return 15;
 return 0;
}
'''
def lauf(text,kombi):
 fns=re.findall(r'^static int sdio_get_len_from_slave\(.*?^\}',text,re.S|re.M)
 assert len(fns)==2
 with tempfile.TemporaryDirectory() as d:
  p=Path(d);(p/'t.c').write_text(c.replace('@FN@',fns[0 if kombi else 1]))
  subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-variable','-Wno-unused-function','-Wno-unused-parameter','-O1','-fsanitize=undefined,address',
                  f'-DKOMBI={kombi}',str(p/'t.c'),'-o',str(p/'t')],check=True)
  return subprocess.run([str(p/'t')],capture_output=True,text=True)
for kombi in (1,0):
 assert lauf(original,kombi).returncode==10,'Original muss den gültigen Zählerstand verwerfen'
 r=lauf(adapted,kombi);assert r.returncode==0,(kombi,r.returncode,r.stdout,r.stderr)
print('OK: SDIO-Bytezähler: 0xFFFFF wird gelesen statt verworfen (Original verwirft), 20 Treffer im Dauerlauf, Busfehler bleibt erkannt')
