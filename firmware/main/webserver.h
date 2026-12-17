// HTTP-Server: liefert die Glass-SPA (/) und /api/state (JSON, 1-s-Polling),
// nimmt Bedienkommandos ueber /api/cmd?c=... entgegen.
#pragma once
#include <stdbool.h>
void webserver_start(void);

bool webserver_bereit(void);
