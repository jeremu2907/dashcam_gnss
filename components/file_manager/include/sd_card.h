#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

// Returns the queue for GPS readings, or NULL for live streaming without an SD card.
QueueHandle_t start_sd_card(void);
