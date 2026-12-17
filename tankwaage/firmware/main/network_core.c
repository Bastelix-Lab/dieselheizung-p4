#include "network_core.h"
#include <string.h>
#define HOME_TRY_US INT64_C(30000000)
#define HOME_RETRY_US INT64_C(300000000)
#define RETRY_US INT64_C(5000000)
#define PENDING_LIMIT_US INT64_C(15000000)
void tw_network_init(tw_network_t *n,bool configured) {
    memset(n,0,sizeof(*n));n->home_configured=configured;
}
static tw_net_action_t start(tw_network_t *n,int64_t now,tw_net_mode_t mode) {
    n->mode=mode;n->pending=true;n->was_connected=false;n->pending_since_us=now;
    if(mode==TW_NET_HOME)n->home_deadline_us=now+HOME_TRY_US;
    else n->home_retry_us=now+HOME_RETRY_US;
    return mode==TW_NET_HOME ? TW_NET_START_HOME : TW_NET_START_HEATER;
}
tw_net_action_t tw_network_step(tw_network_t *n,int64_t now,bool connected,bool failed) {
    if(!n||now<0)return TW_NET_IDLE;
    if(n->mode==TW_NET_NONE)return start(n,now,n->home_configured ? TW_NET_HOME : TW_NET_HEATER);
    if(n->mode==TW_NET_HEATER&&n->home_configured&&now>=n->home_retry_us)return start(n,now,TW_NET_HOME);
    if(connected){n->was_connected=true;n->pending=false;return TW_NET_IDLE;}
    if(n->was_connected){
        n->was_connected=false;n->pending=false;n->retry_us=now+RETRY_US;
        if(n->mode==TW_NET_HOME)n->home_deadline_us=now+HOME_TRY_US;
    }
    if(n->mode==TW_NET_HOME&&now>=n->home_deadline_us)return start(n,now,TW_NET_HEATER);
    if(failed){n->pending=false;n->retry_us=now+RETRY_US;}
    // An absent/delayed event or DHCP stall must not strand a disconnected
    // fallback indefinitely. This watchdog only requests asynchronous retries.
    if(n->pending&&now-n->pending_since_us>=PENDING_LIMIT_US){n->pending=false;n->retry_us=now;}
    if(!n->pending&&now>=n->retry_us){n->pending=true;n->pending_since_us=now;return TW_NET_RECONNECT;}
    return TW_NET_IDLE;
}
