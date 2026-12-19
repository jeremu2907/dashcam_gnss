#include "gps_overlay.h"
#include "nmea_feed.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// Five bits per row. Each dot covers 4x4 sensor pixels, about 2x2 in the browser.
static const uint8_t glyphs['X' + 1][7] = {
    ['0'] = {14,17,19,21,25,17,14}, ['1'] = {4,12,4,4,4,4,14},
    ['2'] = {14,17,1,2,4,8,31},     ['3'] = {30,1,1,14,1,1,30},
    ['4'] = {2,6,10,18,31,2,2},     ['5'] = {31,16,16,30,1,1,30},
    ['6'] = {14,16,16,30,17,17,14}, ['7'] = {31,1,2,4,8,8,8},
    ['8'] = {14,17,17,14,17,17,14}, ['9'] = {14,17,17,15,1,1,14},
    ['C'] = {15,16,16,16,16,16,15}, ['E'] = {31,16,16,30,16,16,31},
    ['F'] = {31,16,16,30,16,16,16}, ['G'] = {14,17,16,23,17,17,14},
    ['H'] = {17,17,17,31,17,17,17}, ['I'] = {14,4,4,4,4,4,14},
    ['M'] = {17,27,21,21,17,17,17}, ['N'] = {17,25,21,19,17,17,17},
    ['O'] = {14,17,17,17,17,17,14}, ['P'] = {30,17,17,30,16,16,16},
    ['S'] = {15,16,16,14,1,1,30},   ['T'] = {31,4,4,4,4,4,4},
    ['U'] = {17,17,17,17,17,17,14}, ['W'] = {17,17,17,21,21,27,17},
    ['X'] = {17,17,10,4,10,17,17},  ['-'] = {0,0,0,31,0,0,0},
    [':'] = {0,4,4,0,4,4,0},        ['.'] = {0,0,0,0,0,6,6},
    ['@'] = {6,9,9,6,0,0,0}, // degree symbol
};

enum { CELL = 24, LINE = 36, MARGIN = 16 };

static void draw_line(uint8_t *frame, int width, int x, int y, const char *text)
{
    int pixels = strlen(text) * CELL + 8;
    if (x < 0 || y < 0 || x + pixels > width) return;
    int stride = width * 3 / 2;
    uint8_t *row = frame + y * stride + x * 3 / 2;
    for (int r = 0; r < 9; r++, row += 4 * stride)
    {
        // Neutral chroma on both odd and even rows makes a monochrome label.
        for (int i = 0; i < pixels * 3 / 2; i += 3)
        {
            row[i] = 128;
            row[i + 1] = row[i + 2] = 24;
        }
        if (r > 0 && r < 8)
        {
            for (int i = 0; text[i]; i++)
            {
                unsigned char ch = text[i];
                if (ch >= sizeof(glyphs) / sizeof(glyphs[0])) continue;
                int bits = glyphs[ch][r - 1];
                uint8_t *p = row + 9 + i * CELL * 3 / 2;
                for (int bit = 16; bit; bit >>= 1, p += 6)
                {
                    if (bits & bit) p[1] = p[2] = p[4] = p[5] = 235;
                }
            }
        }
        for (int i = 1; i < 4; i++) memcpy(row + i * stride, row, pixels * 3 / 2);
    }
}

static const char *compass(float heading)
{
    static const char *const points[] = {
        "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
        "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"
    };
    return points[(int)((heading + 11.25f) / 22.5f) % 16];
}

void gps_overlay(uint8_t *frame, int width, int height)
{
    GpsData gps;
    int bottom = height - MARGIN - LINE;
    if (!get_gps_data(&gps))
    {
        draw_line(frame, width, MARGIN, bottom, "GPS NO FIX");
        return;
    }

    char line[40];
    if (gps.speed >= 0 && gps.speed * 1.15077945f < 999.5f)
        snprintf(line, sizeof(line), "%3d MPH ", (int)(gps.speed * 1.15077945f + 0.5f));
    else
        strcpy(line, " -- MPH ");
    draw_line(frame, width, MARGIN, bottom - LINE, line);

    if (gps.heading >= 0 && gps.heading <= 360)
        snprintf(line, sizeof(line), "%03d@ %-3s", (int)(gps.heading + 0.5f) % 360, compass(gps.heading));
    else
        strcpy(line, "---@ ---");
    draw_line(frame, width, MARGIN, bottom, line);

    int right = width - MARGIN - 23 * CELL - 8;
    snprintf(line, sizeof(line), "%9.5f%c %10.5f%c ", fabsf(gps.lat), gps.lat < 0 ? 'S' : 'N',
             fabsf(gps.lon), gps.lon < 0 ? 'W' : 'E');
    draw_line(frame, width, right, bottom - LINE, line);

    char date[24] = "----------";
    if (gps.day) snprintf(date, sizeof(date), "%04d-%02d-%02d",
                          (gps.year >= 80 ? 1900 : 2000) + gps.year, gps.month, gps.day);
    int t = (int)gps.utc;
    snprintf(line, sizeof(line), "%s %02d:%02d:%02d UTC", date, t / 3600, t / 60 % 60, t % 60);
    draw_line(frame, width, right, bottom, line);
}
