#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "file_manager.h"
#include "gps_log.h"
#include "nmea_feed.h"

static GpsData fix;

bool get_gps_data(GpsData *data)
{
    *data = fix;
    return fix.day != 0;
}

unsigned uxQueueMessagesWaiting(QueueHandle_t queue)
{
    return *(unsigned *)queue;
}

int xQueueReceive(QueueHandle_t queue, void *data, unsigned wait)
{
    unsigned *pending = queue;
    assert(!wait && *pending);
    (*pending)--;
    *(GpsData *)data = fix;
    return 1;
}

static void check_path(const char *expected)
{
    char path[VIDEO_PATH_SIZE];
    assert(make_video_path(path, sizeof(path), 42) && !strcmp(path, expected));
    assert(!make_video_path(path, 5, 42));
}

int main(void)
{
    assert(!strcmp(SD_MOUNT_PATH, ".")); // Run via tests/run.sh in a temporary directory.
    char tmp[] = "/tmp/dashcam-files-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    unsigned pending = 0;
    write_gps_log(&pending);
    check_path("./DC00000042.mp4");

    fix = (GpsData){.day = 20, .month = 12, .year = 26, .utc = 1.25f,
                    .lat = 30.5f, .lon = -97.5f, .speed = 10, .heading = 90};
    pending = 5;
    write_gps_log(&pending);
    assert(pending == 5);
    check_path("./DC00000042_261220_00001.mp4");
    pending++;
    write_gps_log(&pending);
    assert(!pending);
    const char *csv = "261220_00001.csv";
    FILE *f = fopen(csv, "r");
    assert(f);
    char line[128];
    for (int i = 0; i < 6; ++i)
    {
        assert(fgets(line, sizeof(line), f));
        assert(!strcmp(line, "1.250,30.500000,-97.500000,10.000,90.000,20,12,26\n"));
    }
    assert(fgetc(f) == EOF && !fclose(f) && !unlink(csv));

    fix.utc += 179;
    write_gps_log(&pending);
    check_path("./DC00000042_261220_00001.mp4");
    fix.utc++;
    write_gps_log(&pending);
    check_path("./DC00000042_261220_00181.mp4");
    fix.day++;
    fix.utc = 0;
    write_gps_log(&pending);
    fix.day = 0;
    write_gps_log(&pending);
    check_path("./DC00000042_261221_00000.mp4");
    assert(!chdir("/") && !rmdir(tmp));
    puts("GPS CSV format, batching, timestamps, midnight and fix loss passed");
}
