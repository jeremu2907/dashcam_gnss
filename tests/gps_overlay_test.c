// Host test, run from the repository root with
// cc -Icomponents/camera -Icomponents/nmea_feed/include tests/gps_overlay_test.c components/nmea_feed/nmea_helper.c -o /tmp/gps-test && /tmp/gps-test
#include <assert.h>
#include "nmea_helper.h"
#include "nmea_sentences.h"
#include "gps_overlay.c"

static GpsFix fix;
static int64_t now = 1000000;

bool get_gps_data(GpsData *gps)
{
    return nmea_current(&fix, now, gps);
}

static bool sentence(const char *input)
{
    char line[128];
    assert(strlen(input) < sizeof(line));
    return nmea_update(&fix, strcpy(line, input), now);
}

int main(void)
{
    static const char *const directions[] = {
        "N", "NE", "E", "SE", "S", "SW", "W", "NW"
    };
    for (int i = 0; i < 8; i++) assert(!strcmp(compass(i * 45.0f), directions[i]));
    assert(!strcmp(compass(22.5f), "NE"));
    assert(!strcmp(compass(112.5f), "SE"));
    assert(!strcmp(compass(337.49f), "NW"));
    assert(!strcmp(compass(337.5f), "N"));
    assert(!strcmp(compass(360), "N"));

    GpsData gps;
    assert(!get_gps_data(&gps));
    size_t updates = 0;
    for (size_t i = 0; i < sizeof(nmea_sentences) / sizeof(nmea_sentences[0]); i++)
    {
        if (sentence(nmea_sentences[i])) updates++;
    }
    assert(updates > 100);
    assert(sentence(nmea_sentences[8])); // RMC with speed, course, date and position
    assert(sentence(nmea_sentences[10])); // corresponding GGA
    assert(get_gps_data(&gps));
    assert(gps.lat > 0 && gps.lon < 0 && gps.utc == 60813 && gps.heading == 29.42f);

    enum { W = 1296, H = 972 };
    static uint8_t frame[W * H * 3 / 2], expected[sizeof(frame)];
    gps_overlay(frame, W, H);
    draw_line(expected, W, 16, 884, " 36 MPH ");
    draw_line(expected, W, 16, 920, "029@ NE ");
    draw_line(expected, W, 720, 884, " 30.29030N   97.72229W ");
    draw_line(expected, W, 720, 920, "2026-05-28 16:53:33 UTC");
    assert(!memcmp(expected, frame, sizeof(frame)));

    assert(!sentence("$GPRMC,,V,,,,,,,,,,N*00")); // bad checksum
    assert(get_gps_data(&gps));
    now += GPS_TIMEOUT_US;
    assert(!get_gps_data(&gps));
    assert(sentence(nmea_sentences[10]));
    assert(get_gps_data(&gps) && isnan(gps.speed) && isnan(gps.heading));
    assert(sentence("$GPRMC,,V,,,,,,,,,,N*53"));
    assert(!get_gps_data(&gps));
    printf("Passed %zu GPS updates, compass, overlay and fix expiry\n", updates);
}
