#pragma once
#include "esp_err.h"
#include <stdint.h>
#define ESP_IMAGE_HEADER_MAGIC 0xe9
#define ESP_IMAGE_MAX_SEGMENTS 16
typedef struct {
    uint8_t magic, segment_count, spi_mode;
    uint8_t spi_speed:4, spi_size:4;
    uint32_t entry_addr;
} __attribute__((packed)) esp_image_header_t;
typedef struct { uint32_t load_addr, data_len; } esp_image_segment_header_t;
typedef struct {
    uint32_t start_addr;
    esp_image_header_t image;
    esp_image_segment_header_t segments[16];
    uint32_t segment_data[16], image_len;
} esp_image_metadata_t;
typedef struct { uint32_t offset, size; } esp_partition_pos_t;
typedef enum {ESP_IMAGE_VERIFY, ESP_IMAGE_VERIFY_SILENT, ESP_IMAGE_LOAD} esp_image_load_mode_t;
esp_err_t esp_image_load(esp_image_load_mode_t, const esp_partition_pos_t *, esp_image_metadata_t *);
