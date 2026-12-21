#pragma once

#include <stdbool.h>

// Pass a pointer to the SD mount result (bool).
void task_camera(void *pvParameters);

// True after the first frame reaches the MP4 writer, through clip rollovers.
bool camera_is_recording(void);
