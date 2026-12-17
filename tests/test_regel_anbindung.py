"""Prueft den tatsaechlichen Regelungs-/Frameabschnitt des Controllers als C."""
from pathlib import Path
import tempfile, subprocess
repo=Path(__file__).resolve().parents[1]
s=(repo/'firmware/main/controller.c').read_text()
a=s[s.index('        const bool notbetrieb ='):s.index('        if (!thermostat_moeglich && cfg.heiz_modus')]
b=s[s.index('        c.cmd          = current_cmd_byte();'):s.index('        c.start        = (s_uebernahme_rest')]
source=r'''#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "heater_state.h"
#include "sanftregelung.h"
#include "betriebslogik.h"
static settings_t cfg;
static heater_state_t meldung;
static int64_t now;
static int bus;
#define CTRL_BUS_OK 1
static int controller_bus_state(void){return bus;}
static heater_state_t heater_state_snapshot_stub(void){return meldung;}
#define heater_state_snapshot heater_state_snapshot_stub
static int64_t esp_timer_get_time(void){return now;}
static uint8_t current_cmd_byte(void){return 0;}
static uint8_t s_soll=22,s_soll_dHz=30;
static int8_t s_ist=21;
static sanftregler_t s_sanft;
// Diese Regression prueft die Leistungsregelung ohne lokale Startautomatik.
// Deren Queue-/Frameguard-Pfade prueft test_automatik_controller.py separat.
static betriebslogik_t s_betrieb;
static bool s_auto_start_befehl;
static char s_regler_quelle[24];
static uint8_t hz_begrenzen(int n){return n<cfg.pump_min_dHz?cfg.pump_min_dHz:n>cfg.pump_max_dHz?cfg.pump_max_dHz:n;}
static bool ausgabe_fest,ausgabe_sanft;
static bluewire_ctrl_t frame(bool thermostat_moeglich) {
 const bool auto_guard = true;
 struct {int16_t grad_dC;char name[24];} rt={210,"Sensor"};
 bluewire_ctrl_t c;bluewire_ctrl_defaults(&c);
'''+a+b+r'''
 ausgabe_fest=fest_hz;ausgabe_sanft=sanft;return c;
}
int main(void){
 cfg=(settings_t){.heiz_modus=HEIZ_MODUS_THERMOSTAT,.regel_sanft=true,.pump_min_dHz=13,.pump_max_dHz=54,.notbetrieb_dHz=22,.fan_min_rpm=1680,.fan_max_rpm=4500,.voltage_dV=120,.fan_sensor=1,.glow_power=5};
 meldung=(heater_state_t){.run_state=BLUEWIRE_RS_RUN,.pump_dHz=30};bus=1;
 bluewire_ctrl_t c=frame(true);
 assert(c.mode==BLUEWIRE_MODE_FIXED_HZ && !ausgabe_fest && ausgabe_sanft);
 assert(bluewire_sollbyte_zu_hz(c.soll_temp,13,54)>=29);
 now=10000000;frame(true);assert(s_sanft.ausgabe_dHz==29);
 bus=0;now=100000000;frame(true);assert(s_sanft.ausgabe_dHz==29 && ausgabe_sanft);
 bus=1;
 c=frame(false);assert(ausgabe_fest && !ausgabe_sanft && !s_sanft.bereit);
 assert(c.mode==BLUEWIRE_MODE_FIXED_HZ && c.soll_temp==bluewire_hz_zu_sollbyte(22,13,54));
 cfg.heiz_modus=HEIZ_MODUS_FEST_HZ;s_soll_dHz=45;
 c=frame(true);assert(ausgabe_fest && !ausgabe_sanft && c.soll_temp==bluewire_hz_zu_sollbyte(45,13,54));
 cfg.heiz_modus=HEIZ_MODUS_THERMOSTAT;
 for(int rs=0;rs<=8;rs++){
  if(rs==BLUEWIRE_RS_RUN)continue;
  meldung.run_state=rs;c=frame(true);
  assert(c.mode==BLUEWIRE_MODE_THERMOSTAT && c.soll_temp==22 && !ausgabe_sanft);
 }
 meldung.run_state=BLUEWIRE_RS_RUN;cfg.regel_sanft=false;c=frame(true);
 assert(c.mode==BLUEWIRE_MODE_THERMOSTAT && !ausgabe_fest && !ausgabe_sanft);
 puts("OK: Produktions-Controller: Sanft, Start/Nachlauf, manuell, Fühlerausfall, Busluecke, Original");
}
'''
with tempfile.TemporaryDirectory() as d:
 path=Path(d);(path/'test.c').write_text(source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),str(path/'test.c'),str(repo/'firmware/main/sanftregelung.c'),str(repo/'firmware/components/bluewire/bluewire.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
