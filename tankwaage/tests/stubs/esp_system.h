#pragma once
#include <stdint.h>
uint32_t esp_random(void);
uint32_t esp_get_free_heap_size(void);
void esp_restart(void) __attribute__((noreturn));
