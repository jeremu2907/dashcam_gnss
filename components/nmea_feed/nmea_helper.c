#include "nmea_helper.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

bool nmea_append(NmeaReader *reader, char byte)
{
    if (byte == '$') reader->length = 0;
    else if (!reader->length) return false;
    else if (byte == '\r' || byte == '\n')
    {
        reader->line[reader->length] = '\0';
        reader->length = 0;
        return true;
    }
    if (reader->length == sizeof(reader->line) - 1 || !byte)
    {
        reader->length = 0;
        return false;
    }
    reader->line[reader->length++] = byte;
    return false;
}

static int digits(const char *s, int count)
{
    int n = 0;
    while (count--)
    {
        if (*s < '0' || *s > '9') return -1;
        n = n * 10 + (*s++ - '0');
    }
    return n;
}

static float decimal(const char *s)
{
    if (!*s || s[strspn(s, "0123456789.")]) return NAN;
    char *end;
    float n = strtof(s, &end);
    return *end || !isfinite(n) ? NAN : n;
}

static float coordinate(const char *value, const char *dir, bool latitude)
{
    size_t width = latitude ? 2 : 3;
    int limit = latitude ? 90 : 180;
    if (strlen(value) < width + 2 || strlen(dir) != 1) return NAN;
    int degrees = digits(value, width);
    float minutes = decimal(value + width);
    if (degrees < 0 || degrees > limit || minutes >= 60 || (degrees == limit && minutes != 0)) return NAN;
    float angle = degrees + minutes / 60.0f;
    if (*dir == (latitude ? 'N' : 'E')) return angle;
    if (*dir == (latitude ? 'S' : 'W')) return -angle;
    return NAN;
}

bool nmea_update(GpsFix *fix, char *line, int64_t now_us)
{
    if (line[0] != '$' || strlen(line) < 10 || line[6] != ',') return false;
    bool rmc = !memcmp(line + 3, "RMC", 3);
    if (!rmc && memcmp(line + 3, "GGA", 3)) return false;

    char *star = strchr(line, '*');
    if (!star || strlen(star + 1) != 2 || strspn(star + 1, "0123456789ABCDEFabcdef") != 2) return false;
    uint8_t sum = 0;
    for (char *p = line + 1; p < star; p++) sum ^= *p;
    if (sum != strtoul(star + 1, NULL, 16)) return false;
    *star = '\0';

    char *field[10];
    size_t count = 0;
    while (line && count < 10) field[count++] = strsep(&line, ",");
    if (count < (rmc ? 10 : 7)) return false;
    bool valid = rmc ? !strcmp(field[2], "A") :
                 (field[6][0] >= '1' && field[6][0] <= '5' && !field[6][1]);
    if (!valid)
    {
        *fix = (GpsFix){0};
        return true;
    }

    if (strlen(field[1]) < 6) return false;
    int h = digits(field[1], 2), m = digits(field[1] + 2, 2);
    float s = decimal(field[1] + 4);
    int lat = rmc ? 3 : 2;
    float latitude = coordinate(field[lat], field[lat + 1], true);
    float longitude = coordinate(field[lat + 2], field[lat + 3], false);
    if (h < 0 || h > 23 || m < 0 || m > 59 || !(s < 60) ||
        !isfinite(latitude) || !isfinite(longitude)) return false;

    GpsData *g = &fix->data;
    float utc = h * 3600 + m * 60 + s;
    // GGA has no speed or date. Never carry them past midnight or across a dropout.
    if (rmc || !fix->rmc_us || now_us - fix->rmc_us >= GPS_TIMEOUT_US || utc < g->utc)
    {
        *g = (GpsData){.speed = NAN, .heading = NAN};
        fix->rmc_us = 0;
    }
    g->utc = utc;
    g->lat = latitude;
    g->lon = longitude;
    fix->position_us = now_us;
    if (rmc)
    {
        fix->rmc_us = now_us;
        g->speed = decimal(field[7]);
        g->heading = decimal(field[8]);
        const char *date = field[9];
        if (strlen(date) == 6 && strspn(date, "0123456789") == 6)
        {
            int day = digits(date, 2), month = digits(date + 2, 2);
            if (day >= 1 && day <= 31 && month >= 1 && month <= 12)
            {
                g->day = day;
                g->month = month;
                g->year = digits(date + 4, 2);
            }
        }
    }
    return true;
}

bool nmea_current(const GpsFix *fix, int64_t now_us, GpsData *data)
{
    if (!fix->position_us || now_us - fix->position_us >= GPS_TIMEOUT_US) return false;
    *data = fix->data;
    if (!fix->rmc_us || now_us - fix->rmc_us >= GPS_TIMEOUT_US)
    {
        data->speed = data->heading = NAN;
        data->day = data->month = data->year = 0;
    }
    return true;
}
