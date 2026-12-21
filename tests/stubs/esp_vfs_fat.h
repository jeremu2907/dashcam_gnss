#pragma once
#include <stdint.h>
#define ESP_OK 0
int esp_vfs_fat_info(const char *path, uint64_t *total, uint64_t *available);
