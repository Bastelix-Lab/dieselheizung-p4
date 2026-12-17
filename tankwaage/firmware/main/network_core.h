#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { TW_NET_NONE, TW_NET_HOME, TW_NET_HEATER } tw_net_mode_t;
typedef enum { TW_NET_IDLE, TW_NET_START_HOME, TW_NET_START_HEATER, TW_NET_RECONNECT } tw_net_action_t;
typedef struct {
    bool home_configured,was_connected,pending;
    tw_net_mode_t mode;
    int64_t home_deadline_us,home_retry_us,retry_us,pending_since_us;
} tw_network_t;
void tw_network_init(tw_network_t *network,bool home_configured);
tw_net_action_t tw_network_step(tw_network_t *network,int64_t now_us,bool connected,bool failed);
