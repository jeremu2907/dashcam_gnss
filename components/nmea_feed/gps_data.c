#include <stdio.h>

#include "esp_log.h"

#include "gps_data.h"

#define TAG "gps_data"

void log_info_gps_data(const GpsData *g)
{
    ESP_LOGI(TAG, "\n\
        utc: %11.3f s\n\
        lat: %11.6f deg\n\
        lon: %11.6f deg\n\
        spd: %11.3f kts\n\
        hea: %11.3f deg T\n\
         dd: %11d\n\
         mm: %11d\n\
         yy: %11d\n\
        ",
        g->utc,
        g->lat,
        g->lon,
        g->speed,
        g->heading,
        g->day,
        g->month,
        g->year
    );
}

int gps_data_to_string(const GpsData *g, char *buf, size_t buf_size)
{
    return snprintf(buf, buf_size,
                    "%.3f,%.6f,%.6f,%.3f,%.3f,%d,%d,%d",
                    g->utc, g->lat, g->lon, g->speed, g->heading,
                    g->day, g->month, g->year);
}