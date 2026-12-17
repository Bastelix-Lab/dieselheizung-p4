#include <assert.h>
#include <stdio.h>
#include "network_core.h"
int main(void) {
    tw_network_t n;
    tw_network_init(&n,true);
    assert(tw_network_step(&n,0,false,false)==TW_NET_START_HOME);
    assert(tw_network_step(&n,1000000,true,false)==TW_NET_IDLE&&n.mode==TW_NET_HOME);
    // A dead P4 has no input to this state machine: a working home WiFi stays.
    assert(tw_network_step(&n,INT64_C(900000000),true,false)==TW_NET_IDLE&&n.mode==TW_NET_HOME);
    assert(tw_network_step(&n,INT64_C(901000000),false,true)==TW_NET_IDLE);
    assert(tw_network_step(&n,INT64_C(906000000),false,false)==TW_NET_RECONNECT);
    assert(tw_network_step(&n,INT64_C(930999999),false,false)==TW_NET_RECONNECT);
    assert(tw_network_step(&n,INT64_C(931000000),false,false)==TW_NET_START_HEATER);
    assert(n.mode==TW_NET_HEATER);
    assert(tw_network_step(&n,INT64_C(932000000),true,false)==TW_NET_IDLE);
    assert(tw_network_step(&n,INT64_C(1230999999),true,false)==TW_NET_IDLE);
    assert(tw_network_step(&n,INT64_C(1231000000),true,false)==TW_NET_START_HOME); // Five minute home retry.
    assert(tw_network_step(&n,INT64_C(1232000000),true,false)==TW_NET_IDLE&&n.mode==TW_NET_HOME);
    tw_network_init(&n,true);
    assert(tw_network_step(&n,0,false,false)==TW_NET_START_HOME);
    assert(tw_network_step(&n,30000000,false,false)==TW_NET_START_HEATER); // Bounded home attempt.
    assert(tw_network_step(&n,330000000,false,false)==TW_NET_START_HOME);
    assert(tw_network_step(&n,360000000,false,false)==TW_NET_START_HEATER); // Return if still absent.
    tw_network_init(&n,false);
    assert(tw_network_step(&n,0,false,false)==TW_NET_START_HEATER);
    assert(tw_network_step(&n,1000000,false,true)==TW_NET_IDLE);
    assert(tw_network_step(&n,5999999,false,false)==TW_NET_IDLE);
    assert(tw_network_step(&n,6000000,false,false)==TW_NET_RECONNECT);
    assert(tw_network_step(&n,21000000,false,false)==TW_NET_RECONNECT); // Lost-event watchdog.
    assert(tw_network_step(&n,INT64_C(999000000000),true,false)==TW_NET_IDLE&&n.mode==TW_NET_HEATER);
    puts("OK: home WiFi priority, 30s fallback, 5min home retry, disconnected backoff/watchdog, no home configured");
    return 0;
}
