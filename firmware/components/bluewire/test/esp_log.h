// Ersatz-Header fuer den Lauf auf dem PC. Der Protokoll-Kern ist reines C
// und haengt nur ueber diese drei Makros an ESP-IDF — hier werden sie auf
// printf abgebildet, damit der Selbsttest ohne Hardware laufen kann.
#pragma once
#include <stdio.h>

#define ESP_LOGI(tag, fmt, ...) printf("I %s: " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) printf("W %s: " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGE(tag, fmt, ...) printf("E %s: " fmt "\n", tag, ##__VA_ARGS__)
