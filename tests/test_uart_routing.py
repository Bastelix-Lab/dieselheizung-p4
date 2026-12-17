#!/usr/bin/env python3
"""GPIO/UART-Reihenfolge gegen die installierte ESP-IDF pruefen.

Die GPIO-Funktionen und uart_init werden unveraendert aus dem Quellcode
uebernommen. Nur Hardware-HAL und UART-Anbindung sind simuliert.
Der alte Fehler bleibt als Gegenprobe erhalten.
"""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
idf = Path(os.environ.get("IDF_PATH", str(Path.home() / "esp/esp-idf-5.5")))
gpio = idf / "components/esp_driver_gpio/src/gpio.c"
if not gpio.is_file():
    raise SystemExit("ESP-IDF fehlt: IDF_PATH fuer den UART-Routing-Test setzen")


def funktion(text, signatur):
    a = text.index(signatur)
    pos = text.index("{", a) + 1
    tiefe = 1
    while tiefe:
        if text[pos] == "{":
            tiefe += 1
        elif text[pos] == "}":
            tiefe -= 1
        pos += 1
    return text[a:pos]


sdk = gpio.read_text()
produktion = (repo / "firmware/main/controller.c").read_text()
neu = funktion(produktion, "static void uart_init(")
alt = neu
start = alt.index("    // Zuerst High")
ende = alt.index("    // Einmaliger Registerdump", start)
alt = alt[:start] + """
    ESP_ERROR_CHECK(uart_set_pin(BW_UART, BW_TX_PIN, BW_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(gpio_set_direction(BW_TX_PIN, GPIO_MODE_OUTPUT_OD));
""" + alt[ende:]
alt = alt.replace("static void uart_init(", "static void uart_init_alt(")
alt = alt.replace(
    "gpio_dump_io_configuration(stdout, (1ULL << BW_TX_PIN) | (1ULL << BW_RX_PIN));", ""
)

rahmen = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef int esp_err_t;
typedef int gpio_num_t;
typedef int gpio_mode_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG -1
#define GPIO_IS_VALID_OUTPUT_GPIO(n) ((n) >= 0 && (n) < 55)
#define GPIO_IS_VALID_GPIO(n) GPIO_IS_VALID_OUTPUT_GPIO(n)
#define GPIO_CHECK(ok,msg,err) do { if (!(ok)) return (err); } while(0)
#define GPIO_MODE_DEF_INPUT 1
#define GPIO_MODE_DEF_OUTPUT 2
#define GPIO_MODE_DEF_OD 4
#define GPIO_MODE_OUTPUT_OD 6
#define PIN_FUNC_GPIO 1
#define ESP_ERROR_CHECK(f) assert((f)==ESP_OK)
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGE(...) ((void)0)
#define BW_UART 1
#define BW_TX_PIN 32
#define BW_RX_PIN 33
#define BW_RX_BUFSIZE 1024
#define BLUEWIRE_BAUD 25000
#define UART_PIN_NO_CHANGE -1
#define UART_DATA_8_BITS 8
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 1
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_SCLK_DEFAULT 0
static const char *TAG="uart-test";
static struct { int route; bool output; bool od; int level; } hw;
static struct { void *gpio_hal; } gpio_context;
static void gpio_hal_matrix_out_default(void *h,int n){(void)h;(void)n;hw.route=256;}
static void gpio_hal_output_enable(void *h,int n){(void)h;(void)n;hw.output=true;}
static void gpio_hal_func_sel(void *h,int n,int f){(void)h;(void)n;(void)f;}
static void gpio_hal_od_enable(void *h,int n){(void)h;(void)n;hw.od=true;}
static esp_err_t gpio_input_enable(int n){(void)n;return 0;}
static esp_err_t gpio_input_disable(int n){(void)n;return 0;}
static esp_err_t gpio_output_disable(int n){(void)n;hw.output=false;return 0;}
static esp_err_t gpio_od_disable(int n){(void)n;hw.od=false;return 0;}
static esp_err_t gpio_set_level(int n,int v){assert(n==32);hw.level=v;return 0;}
typedef struct {int baud_rate,data_bits,parity,stop_bits,flow_ctrl,source_clk;} uart_config_t;
static int uart_driver_install(int u,int rx,int tx,int q,void *h,int f){
 (void)tx;(void)q;(void)h;(void)f;assert(u==1&&rx==1024);return 0;
}
static int uart_param_config(int u,const uart_config_t *c){
 assert(u==1&&c->baud_rate==25000);return 0;
}
static int uart_set_pin(int u,int tx,int rx,int rts,int cts){
 assert(u==1&&tx==32&&rx==33&&rts==-1&&cts==-1);
 hw.route=13;hw.output=true;return 0;
}
static int gpio_dump_io_configuration(FILE *f,uint64_t mask){
 (void)f;assert(mask==((1ULL<<32)|(1ULL<<33)));
 assert(hw.route==13&&hw.output&&hw.od);return 0;
}
"""
for name in ["gpio_output_enable", "gpio_od_enable", "gpio_set_direction"]:
    rahmen += funktion(sdk, "esp_err_t " + name + "(") + "\n"
rahmen += alt + "\n" + neu
rahmen += r"""
int main(void) {
 uart_init_alt();
 assert(hw.route==256 && hw.od);
 puts("OK: Test1-Fehler reproduziert: Open-Drain aktiv, UART-TX abgetrennt");
 hw.route=0;hw.output=false;hw.od=false;hw.level=0;
 uart_init();
 assert(hw.route==13 && hw.od && hw.output && hw.level==1);
 puts("OK: Korrigiertes uart_init behaelt UART1-TX und Open-Drain gemeinsam");
}
"""
with tempfile.TemporaryDirectory(prefix="diesel-uart-") as temp:
    ort = Path(temp)
    (ort / "test.c").write_text(rahmen)
    subprocess.run(
        ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
         "-fsanitize=address,undefined", str(ort / "test.c"), "-o", str(ort / "test")],
        check=True,
    )
    subprocess.run([str(ort / "test")], check=True)
