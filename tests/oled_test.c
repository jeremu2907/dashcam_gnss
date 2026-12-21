#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "camera.h"
#include "dashcam_text.h"
#include "nmea_feed.h"
#include "screen.h"

static bool writing, fixed;
static float course;

bool camera_is_recording(void) { return writing; }

bool get_gps_data(GpsData *data)
{
    data->heading = course;
    return fixed;
}

static uint8_t pixels[OLED_PAGES][OLED_WIDTH];

static void verify(const char *detail)
{
    screen_t status = screen_status();
    assert(status.recording == writing && !strcmp(status.detail, detail));
    screen_render(&status, pixels);
    bool top = false, bottom = false;
    for (int page = 0; page < OLED_PAGES; ++page)
    {
        for (int x = 0; x < OLED_WIDTH; ++x)
        {
            if (!pixels[page][x]) continue;
            assert(x > 0 && x < OLED_WIDTH - 1);
            if (page < 2) top = true;
            else bottom = true;
        }
    }
    assert(top && bottom == (detail[0] != 0));
}

int main(void)
{
    for (const char *p = "recordingstoppedNoGps0123456789@NESW"; *p; ++p)
        assert(memcmp(dashcam_font[(unsigned)*p], (uint8_t[7]){0}, 7));

    verify("No Gps");
    uint8_t stopped[2][OLED_WIDTH];
    memcpy(stopped, pixels, sizeof(stopped));
    writing = true;
    verify("No Gps");
    assert(memcmp(stopped, pixels, sizeof(stopped)));
    fixed = true;
    course = 29.42f;
    verify("029@ NE");
    course = 359.9f;
    verify("000@ N");
    course = 225;
    verify("225@ SW");
    course = NAN;
    verify("");
    fixed = writing = false;
    verify("No Gps");
    assert(!memcmp(stopped, pixels, sizeof(stopped)));
    puts("OLED status, GPS loss, heading and text bounds passed");
}
