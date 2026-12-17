#pragma once
static inline void vTaskDelay(int n) {(void)n;}
static inline int xTaskCreate(void (*f)(void *), const char *name, int stack, void *arg, int prio, void *handle) {
 (void)f;(void)name;(void)stack;(void)arg;(void)prio;(void)handle;return 1;
}
