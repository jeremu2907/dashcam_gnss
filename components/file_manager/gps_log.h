#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

void write_gps_log(QueueHandle_t queue);
