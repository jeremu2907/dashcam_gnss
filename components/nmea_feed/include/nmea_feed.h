#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "gps_data.h"

// Pass a queue of GpsData records or NULL to disable CSV logging.
void task_parse_nmea(void *gps_log);
void push_nmea_to_queue(const char *data, size_t size);
bool get_gps_data(GpsData *data);
