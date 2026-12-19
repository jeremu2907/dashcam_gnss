#pragma once
#include <stdbool.h>
#include "gps_data.h"

void push_nmea_to_queue(const char* nmea, size_t size);

void task_parse_nmea(void* pvParameters);

bool get_gps_data(GpsData* gps_data);
