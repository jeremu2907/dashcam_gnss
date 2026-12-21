#pragma once

typedef struct
{
    float utc, lat, lon;
    float speed, heading; // Knots and degrees true
    short day, month, year;
} GpsData;
