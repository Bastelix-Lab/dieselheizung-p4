"""Compile the actual controller queue/automation decision paths on the host.

Only hardware/RTOS transport is stubbed. Command admission, queue draining,
manual-stop latch and frame decisions are extracted from production controller.c;
the real operating-state and automation state machines are linked unchanged.
"""
from pathlib import Path
import re
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
s = (repo / 'firmware/main/controller.c').read_text()

def function(name):
    # Mask comments and quoted strings before finding balanced braces.
    masked = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                    lambda m: ' ' * len(m[0]), s, flags=re.S)
    match = re.search(r'(?m)^static [^\n;]*\b' + re.escape(name) + r'\([^;]*?\)\s*\{', masked)
    assert match, name
    begin = masked.index('{', match.start())
    depth = 1
    end = begin + 1
    while depth:
        depth += (masked[end] == '{') - (masked[end] == '}')
        end += 1
    return s[match.start():end]

# Keep the real snapshot/decision expression, including its settings generation.
decision = s[s.index('        const bool auto_guard = settings_automatik_rahmen_begin();'):
             s.index('        if (thermostat_moeglich) {', s.index('        const bool auto_guard ='))]
command = s[s.index('        if (s_auto_start_befehl && (!auto_aktiv'):
            s.index('        c.ist_temp     =', s.index('        if (s_auto_start_befehl && (!auto_aktiv'))]
# Guard release is intentionally after UART completion, not merely before building
# the frame. The compiled test below exercises the START/IDLE decision itself.
task = s[s.index('static void controller_task('):s.index('bool controller_start(void)')]
assert task.index('settings_automatik_rahmen_begin()') < task.index('uart_write_bytes(')
assert task.index('uart_write_bytes(') < task.index('uart_wait_tx_done(') < task.rindex('settings_automatik_rahmen_ende()')
# Persistence must remain outside the controller lock and out of STOP draining.
persist = task.index('settings_automatik_stop_sichern(')
assert persist < task.index('xSemaphoreTake(s_betrieb_lock, portMAX_DELAY)')
assert 'settings_set_' not in function('automatik_manuell_stoppen')
assert 'settings_set_' not in function('drain_cmd_queue')
persistence = task[task.index('        // Seltene Wiederholung bei NVS-Fehler;'):task.index('        xSemaphoreTake(s_betrieb_lock, portMAX_DELAY);')]

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "controller.h"
#include "settings.h"
#include "heater_state.h"
#include "raumtemp.h"
#include "betriebslogik.h"
#include "automatik.h"
#include "bluewire.h"
#define pdTRUE 1
#define pdFALSE 0
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define SOLL_MIN CTRL_SOLL_MIN
#define SOLL_MAX CTRL_SOLL_MAX
#define UEBERNAHME_FRAMES 10
static const char *TAG = "host-controller";
typedef struct { controller_cmd_t cmd; uint8_t wert; } ctrl_msg_t;
struct host_queue { ctrl_msg_t items[8]; unsigned count; } queue;
typedef struct host_queue *QueueHandle_t;
static QueueHandle_t s_cmd_q;
static betriebslogik_t s_betrieb;
static automatik_t s_automatik;
static bool s_stop_angefordert, s_auto_start_befehl, s_automatik_stop_sperre;
static int64_t s_auto_sichern_us;
static uint32_t s_auto_stop_generation;
static uint8_t s_soll, s_soll_dHz;
static int s_uebernahme_rest;
static settings_t cfg_store;
static betriebsstand_t stand;
static heater_state_t heater;
static raumtemp_stand_t room;
static bool locked, lock_available = true, guard_available = true, guard_held, in_frame, guard_called;
static int resets, sends, plan_overrides, hz_steps, fallback_steps, flash_calls, auto_steps, guard_ends;
static bool persist_flash_fail, persist_race;
static int64_t esp_timer_get_time(void) { return stand.jetzt_us; }
static bool betrieb_sperren(void) {
    if (!lock_available) return false;
    assert(!locked); locked = true; return true;
}
static void betrieb_freigeben(void) { assert(locked); locked = false; }
static betriebsstand_t betriebsstand(void) { return stand; }
settings_t settings_get(void) {
    if (in_frame) assert(guard_called); // Snapshot follows the guard attempt.
    return cfg_store;
}
esp_err_t settings_set_automatik(bool active, uint8_t low, uint8_t high) {
    (void)active; (void)low; (void)high; flash_calls++;
    assert(!locked && !guard_held); return ESP_FAIL;
}
esp_err_t settings_automatik_stop_sichern(uint32_t expected_generation) {
    assert(!locked && !guard_held);
    if (persist_race) { cfg_store.automatik_generation++; persist_race=false; }
    if (cfg_store.automatik_generation!=expected_generation) return ESP_ERR_INVALID_STATE;
    flash_calls++;
    if (persist_flash_fail) return ESP_FAIL;
    cfg_store.automatik_aktiv=false; return ESP_OK;
}
raumtemp_stand_t raumtemp_stand(void) { return room; }
heater_state_t heater_state_snapshot(void) { return heater; }
static int xQueueSend(QueueHandle_t q, const ctrl_msg_t *item, int ticks) {
    assert(locked && q == &queue && ticks == 0); sends++;
    if (q->count == 8) return pdFALSE;
    q->items[q->count++] = *item; return pdTRUE;
}
static int xQueueReceive(QueueHandle_t q, ctrl_msg_t *item, int ticks) {
    assert(locked && q == &queue && ticks == 0);
    if (!q->count) return pdFALSE;
    *item = q->items[0]; q->count--;
    memmove(q->items, q->items + 1, q->count * sizeof(*item)); return pdTRUE;
}
static void xQueueReset(QueueHandle_t q) {
    assert(locked && q == &queue); q->count = 0; resets++;
}
static void zeitplan_manuell_uebersteuern(void) { plan_overrides++; }
static void hz_stufe(int direction) { hz_steps += direction; }
static void notbetrieb_stufe(int direction) { fallback_steps += direction; }
static uint8_t hz_begrenzen(int n) { return n < 8 ? 8 : n > 60 ? 60 : n; }
bool settings_automatik_rahmen_begin(void) {
    assert(locked && !guard_held && in_frame); guard_called = true;
    guard_held = guard_available; return guard_available;
}
void settings_automatik_rahmen_ende(void) { assert(guard_held); guard_held = false; guard_ends++; }
static automatik_aktion_t counted_automatik_schritt(automatik_t *a, automatik_eingang_t e) {
    assert(guard_held); auto_steps++; return automatik_schritt(a, e);
}
''' + function('automatik_manuell_stoppen') + '\n' + function('current_cmd_byte') + '\n' + function('drain_cmd_queue') + '\n' + function('nachricht_senden') + r'''
static uint8_t decision_frame(void) {
    assert(!locked); locked = true; in_frame = true; guard_called = false;
#define automatik_schritt counted_automatik_schritt
''' + decision + command + r'''
#undef automatik_schritt
    if (auto_guard) settings_automatik_rahmen_ende();
    in_frame = false; betrieb_freigeben(); return c.cmd;
}
static void deferred_persistence(void) {
''' + persistence + r'''
}
static void reset(void) {
    memset(&queue, 0, sizeof(queue)); s_cmd_q = &queue;
    s_betrieb = (betriebslogik_t){0}; s_automatik = (automatik_t){0};
    s_stop_angefordert = s_auto_start_befehl = s_automatik_stop_sperre = false;
    s_auto_sichern_us = 0; s_auto_stop_generation = 0; s_soll = 22; s_soll_dHz = 30; s_uebernahme_rest = 0;
    cfg_store = (settings_t){.heiz_modus=HEIZ_MODUS_THERMOSTAT,
        .automatik_ein_c=12,.automatik_aus_c=15,.automatik_generation=1};
    stand = (betriebsstand_t){.jetzt_us=1000000,.bus_ok=true,.run_state=BLUEWIRE_RS_OFF};
    heater = (heater_state_t){.run_state=BLUEWIRE_RS_OFF};
    room = (raumtemp_stand_t){.quelle=RAUMTEMP_QUELLE_LOKAL,.grad_c=10,.grad_dC=100};
    locked = guard_held = in_frame = guard_called = false; lock_available = guard_available = true;
    resets = sends = plan_overrides = hz_steps = fallback_steps = flash_calls = auto_steps = guard_ends = 0;
    persist_flash_fail = persist_race = false;
}
static void drain(void) { assert(!locked); locked = true; drain_cmd_queue(); betrieb_freigeben(); }
static void inject(controller_cmd_t cmd, uint8_t value) {
    assert(queue.count < 8); queue.items[queue.count++] = (ctrl_msg_t){cmd,value};
}
static void local_excludes_external_commands(void) {
    const controller_cmd_t excluded[] = {CTRL_CMD_START,CTRL_CMD_START_PLAN,CTRL_CMD_STOP_PLAN,
        CTRL_CMD_SOLL_UP,CTRL_CMD_SOLL_DOWN,CTRL_CMD_SOLL_SET,CTRL_CMD_HZ_SET,CTRL_CMD_PRIME_ON};
    for (unsigned i=0;i<sizeof(excluded)/sizeof(excluded[0]);i++) {
        reset(); cfg_store.automatik_aktiv = true;
        inject(CTRL_CMD_UEBERNAHME,0); // A rejected scheduled STOP must not reset this queue.
        assert(!nachricht_senden(excluded[i],25));
        assert(!locked && !s_stop_angefordert && queue.count==1 && !resets && !sends);
        assert(!s_automatik_stop_sperre && !flash_calls);
    }
    // Commands admitted before enabling local control are checked again at drain.
    for (unsigned i=0;i<sizeof(excluded)/sizeof(excluded[0]);i++) {
        reset(); assert(nachricht_senden(excluded[i],25));
        assert(queue.count==1); cfg_store.automatik_aktiv=true; drain();
        assert(!queue.count && !s_stop_angefordert && !s_automatik_stop_sperre);
        assert(s_betrieb.befehl==BETRIEB_RUHE && !s_betrieb.priming);
        assert(s_soll==22 && s_soll_dHz==30 && !hz_steps && !fallback_steps && !plan_overrides && !flash_calls);
    }
    reset(); cfg_store.automatik_aktiv=true;
    s_betrieb.priming=true;
    assert(nachricht_senden(CTRL_CMD_PRIME_OFF,0)); drain(); assert(!s_betrieb.priming);
    assert(nachricht_senden(CTRL_CMD_UEBERNAHME,0)); drain(); assert(s_uebernahme_rest==UEBERNAHME_FRAMES);
}
static void manual_stop_wins_without_flash(void) {
    for (int unavailable=0;unavailable<3;unavailable++) {
        reset(); cfg_store.automatik_aktiv=true;
        stand.bus_ok=unavailable!=1; stand.run_state=BLUEWIRE_RS_RUN; stand.an=true;
        s_betrieb.wartung=unavailable==2; s_betrieb.priming=true;
        for(unsigned i=0;i<8;i++)inject(CTRL_CMD_START,0);
        assert(nachricht_senden(CTRL_CMD_STOP,0));
        assert(queue.count==1 && queue.items[0].cmd==CTRL_CMD_STOP && resets==1 && s_stop_angefordert);
        drain();
        assert(s_betrieb.befehl==BETRIEB_STOP && !s_betrieb.priming && !s_stop_angefordert);
        assert(s_automatik_stop_sperre && s_auto_sichern_us==0 && plan_overrides==1);
        assert(cfg_store.automatik_aktiv && flash_calls==0); // Persisted later, outside lock.
    }
    reset(); cfg_store.automatik_aktiv=true; lock_available=false;
    assert(!nachricht_senden(CTRL_CMD_START,0)); assert(!locked && !queue.count);
    reset(); s_cmd_q=NULL; assert(!nachricht_senden(CTRL_CMD_START,0)); assert(!locked);
}
static void deferred_stop_persistence(void) {
    reset(); cfg_store.automatik_aktiv=true;
    assert(nachricht_senden(CTRL_CMD_STOP,0)); drain();
    assert(flash_calls==0 && s_betrieb.befehl==BETRIEB_STOP);
    deferred_persistence(); assert(flash_calls==1 && !cfg_store.automatik_aktiv);
    deferred_persistence(); assert(flash_calls==1); // No per-frame NVS writes.
    // Failed commits cannot clear the in-RAM stop latch; retry only every 30 s.
    reset(); cfg_store.automatik_aktiv=true; persist_flash_fail=true;
    assert(nachricht_senden(CTRL_CMD_STOP,0)); drain(); deferred_persistence();
    assert(flash_calls==1 && cfg_store.automatik_aktiv && s_automatik_stop_sperre);
    deferred_persistence(); assert(flash_calls==1);
    stand.jetzt_us+=30LL*1000000; deferred_persistence(); assert(flash_calls==2);
    // A completed re-arm before the persistence snapshot must not be disabled.
    reset(); cfg_store.automatik_aktiv=true;
    assert(nachricht_senden(CTRL_CMD_STOP,0)); drain(); cfg_store.automatik_generation++;
    deferred_persistence(); assert(!flash_calls && cfg_store.automatik_aktiv && !s_automatik_stop_sperre);
    // Also cover a re-arm racing between snapshot and the settings CAS call.
    reset(); cfg_store.automatik_aktiv=true;
    assert(nachricht_senden(CTRL_CMD_STOP,0)); drain(); persist_race=true;
    deferred_persistence(); assert(!flash_calls && cfg_store.automatik_aktiv);
    decision_frame(); assert(!s_automatik_stop_sperre);
}
static void external_operation_still_works(void) {
    reset(); assert(nachricht_senden(CTRL_CMD_START,0)); drain(); assert(s_betrieb.befehl==BETRIEB_START);
    reset(); assert(nachricht_senden(CTRL_CMD_SOLL_SET,25)); drain(); assert(s_soll==25);
    assert(nachricht_senden(CTRL_CMD_HZ_SET,40)); drain(); assert(s_soll_dHz==40);
    reset(); assert(nachricht_senden(CTRL_CMD_STOP_PLAN,0)); assert(s_stop_angefordert);
    drain(); assert(s_betrieb.befehl==BETRIEB_STOP && !s_automatik_stop_sperre && !s_stop_angefordert);
    reset(); stand.tank_gesperrt=true; assert(!nachricht_senden(CTRL_CMD_START,0));
    reset(); stand.run_state=BLUEWIRE_RS_COOLDOWN; assert(!nachricht_senden(CTRL_CMD_START,0));
}
static void frame_snapshot_and_start_cancellation(void) {
    reset(); cfg_store.automatik_aktiv=true;
    assert(decision_frame()==BLUEWIRE_CMD_IDLE && s_soll==15 && auto_steps==1 && guard_ends==1);
    stand.jetzt_us += 600LL*1000000;
    guard_available=false; int previous=auto_steps;
    assert(decision_frame()==BLUEWIRE_CMD_IDLE && auto_steps==previous && !guard_held);
    guard_available=true;
    assert(decision_frame()==BLUEWIRE_CMD_START && s_auto_start_befehl);
    guard_available=false;
    assert(decision_frame()==BLUEWIRE_CMD_IDLE && s_auto_start_befehl); // Busy writer cannot be overtaken.
    guard_available=true; cfg_store.automatik_aktiv=false;
    assert(decision_frame()==BLUEWIRE_CMD_IDLE && !s_auto_start_befehl && s_betrieb.befehl==BETRIEB_RUHE);
    // Missing temperature, heater error or insufficient stock cancels an open auto-START.
    for(int missing=0;missing<3;missing++) {
        reset(); cfg_store.automatik_aktiv=true; decision_frame(); stand.jetzt_us+=600LL*1000000;
        assert(decision_frame()==BLUEWIRE_CMD_START);
        if(missing==0)room.quelle=RAUMTEMP_QUELLE_KEINE;
        if(missing==1)heater.error=2;
        if(missing==2)stand.tank_gesperrt=true;
        assert(decision_frame()==BLUEWIRE_CMD_IDLE && !s_auto_start_befehl);
    }
    assert(!flash_calls && !guard_held && !locked);
    // A deliberate re-arm between controller snapshots releases an old manual-stop
    // latch; the unobserved intermediate disabled snapshot is not required.
    reset(); cfg_store.automatik_aktiv=true;
    assert(nachricht_senden(CTRL_CMD_STOP,0)); drain();
    assert(s_automatik_stop_sperre && s_auto_stop_generation==cfg_store.automatik_generation);
    cfg_store.automatik_generation++;
    assert(decision_frame()==BLUEWIRE_CMD_IDLE && !s_automatik_stop_sperre && cfg_store.automatik_aktiv);
    // A configuration generation change resets a fault even if a complete off/on
    // cycle happened between controller rounds and only the final snapshot is seen.
    reset(); cfg_store.automatik_aktiv=true; heater.error=2;
    decision_frame(); assert(s_automatik.fehler);
    heater.error=0; cfg_store.automatik_generation++;
    decision_frame(); assert(!s_automatik.fehler && s_automatik.generation==cfg_store.automatik_generation);
}
int main(void) {
    local_excludes_external_commands(); manual_stop_wins_without_flash();
    external_operation_still_works(); frame_snapshot_and_start_cancellation(); deferred_stop_persistence();
    puts("OK: Produktions-Controller: lokale/externe Befehle, queued Moduswechsel, STOP-Vorrang ohne Flash, Frameguard/Busy, Auto-START-Abbruch und Generation");
}
'''
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / 'test.c').write_text(source)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-g', '-I'+str(repo/'tests/stubs'), '-I'+str(repo/'firmware/main'),
                    '-I'+str(repo/'firmware/components/bluewire/include'), str(path/'test.c'),
                    str(repo/'firmware/main/betriebslogik.c'), str(repo/'firmware/main/automatik.c'),
                    str(repo/'firmware/components/bluewire/bluewire.c'), '-o', str(path/'test')], check=True)
    subprocess.run([str(path/'test')], check=True)
