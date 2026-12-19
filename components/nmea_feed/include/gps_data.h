#pragma once

#include <stddef.h>

typedef struct gps_data
{
    float utc,
        lat,
        lon,
        speed,
        heading;

    short day,
        month,
        year;
} GpsData;

void log_info_gps_data(const GpsData *g);

int gps_data_to_string(const GpsData *g, char *buf, size_t buf_size);
