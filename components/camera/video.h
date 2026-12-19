#pragma once

#include <stdatomic.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define SENSOR_WIDTH 1296
#define SENSOR_HEIGHT 972
#define SENSOR_FPS 45
// Packed OUYY/EVYY. DMA buffers include four extra rows for H.264 macroblocks.
#define FRAME_SIZE ((size_t)SENSOR_WIDTH * SENSOR_HEIGHT * 3 / 2)
#define BUFFER_SIZE ((size_t)SENSOR_WIDTH * ((SENSOR_HEIGHT + 15) & ~15) * 3 / 2)

typedef struct
{
    QueueHandle_t available;
    QueueHandle_t frames;
    QueueHandle_t stream;
    atomic_bool stream_requested;
    atomic_bool recording;
    void *discard;
    volatile uint32_t dropped;
} capture_t;

void record_video(capture_t *capture);
esp_err_t stream_start(capture_t *capture);
