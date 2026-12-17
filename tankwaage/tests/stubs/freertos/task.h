#pragma once
#include "FreeRTOS.h"
#define taskENTER_CRITICAL() do {} while (0)
#define taskEXIT_CRITICAL() do {} while (0)
static inline uint32_t uxTaskGetStackHighWaterMark(void *task) {(void)task;return 2048;}
#ifdef TW_TEST_TASK_DELAY
void vTaskDelay(uint32_t ticks);
#else
static inline void vTaskDelay(uint32_t ticks) { (void)ticks; }
#endif
int xTaskCreate(void (*entry)(void *), const char *name, unsigned stack, void *context, unsigned priority, void *handle);
