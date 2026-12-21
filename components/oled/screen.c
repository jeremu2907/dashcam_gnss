#include "screen.h"

#include <string.h>
#include "camera.h"
#include "dashcam_text.h"
#include "nmea_feed.h"

screen_t screen_status(void)
{
    screen_t status = {.recording = camera_is_recording()};
    GpsData gps;
    if (get_gps_data(&gps))
        format_heading(status.detail, gps.heading);
    else
        strcpy(status.detail, "No Gps");
    return status;
}

// Each byte holds eight vertical pixels, least significant bit at the top.
static void draw_line(uint8_t pixels[OLED_PAGES][OLED_WIDTH], const char *text, int center, int scale)
{
    int length = strlen(text);
    int width = (length * 6 - 1) * scale;
    if (!length || width > OLED_WIDTH) return;
    int x = (OLED_WIDTH - width) / 2;
    int top = center - 7 * scale / 2;
    for (int i = 0; i < length; ++i, x += 6 * scale)
    {
        unsigned char ch = text[i];
        if (ch >= 128) continue;
        for (int row = 0; row < 7 * scale; ++row)
        {
            int y = top + row;
            uint8_t bits = dashcam_font[ch][row / scale];
            for (int col = 0; col < 5 * scale; ++col)
                if (bits & (16 >> (col / scale)))
                    pixels[y / 8][x + col] |= 1 << (y % 8);
        }
    }
}

void screen_render(const screen_t *status, uint8_t pixels[OLED_PAGES][OLED_WIDTH])
{
    memset(pixels, 0, OLED_PAGES * OLED_WIDTH);
    draw_line(pixels, status->recording ? "recording" : "stopped", 8, 2);
    draw_line(pixels, status->detail, (OLED_HEIGHT + 16) / 2, OLED_HEIGHT == 64 ? 3 : 2);
}
