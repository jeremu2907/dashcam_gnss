#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "gps_data.h"

#define GPS_TIMEOUT_US 3000000
#define NMEA_LINE_SIZE 128

typedef struct
{
    char line[NMEA_LINE_SIZE];
    size_t length;
} NmeaReader;

typedef struct
{
    GpsData data;
    int64_t position_us;
    int64_t rmc_us;
} GpsFix;

// USB transfers can split a sentence or contain several sentences.
bool nmea_append(NmeaReader *reader, char byte);
// Parses a complete sentence in place. Returns false for unrelated or corrupt data.
bool nmea_update(GpsFix *fix, char *line, int64_t now_us);
bool nmea_current(const GpsFix *fix, int64_t now_us, GpsData *data);
