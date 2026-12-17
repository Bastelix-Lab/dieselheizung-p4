#pragma once
#include <stdbool.h>
/* Called periodically by the ADC loop. No broker/DNS operation occurs here. */
void tw_mqtt_start_if_enabled(void);
bool tw_mqtt_connected(void);
