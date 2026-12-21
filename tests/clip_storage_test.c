#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "clip_storage.h"
#include "mp4.h"
#include "nmea_feed.h"
#include "gps_log.h"

static const char *expect_deleted;
static bool full;

static GpsData fix;

bool get_gps_data(GpsData *data)
{
    *data = fix;
    return fix.day != 0;
}

unsigned uxQueueMessagesWaiting(QueueHandle_t queue) { return *(unsigned *)queue; }

int xQueueReceive(QueueHandle_t queue, void *data, unsigned wait)
{
    assert(wait == 0 && *(unsigned *)queue);
    --*(unsigned *)queue;
    *(GpsData *)data = fix;
    return 1;
}

static void create_csv(const char *name, const char *row)
{
    FILE *file = fopen(name, "wx");
    assert(file && fputs(row, file) >= 0 && !fclose(file));
}

static const char row[] = "12345.000,30.100000,-97.200000,10.000,90.000,19,12,26\n";

int esp_vfs_fat_info(const char *path, uint64_t *total, uint64_t *available)
{
    assert(!strcmp(path, "."));
    *total = 64000000;
    *available = full && (!expect_deleted || !access(expect_deleted, F_OK)) ? 0 : *total;
    return 0;
}

static void create_clip(const char *name)
{
    int fd = open(name, O_CREAT | O_EXCL | O_WRONLY, 0600);
    uint32_t samples[64];
    mp4_t mp4;
    assert(fd >= 0 && mp4_begin(&mp4, fd, samples, 64, NULL, NULL));
    close(fd);
}

int main(void)
{
    assert(!strcmp(SD_MOUNT_PATH, ".")); // Run via tests/run.sh in a temporary directory.
    char tmp[] = "/tmp/dashcam-storage-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    const char *old = "dc00000002_261219_12345.MP4";
    const char *newer = "DC00000003.mp4";
    create_clip(newer);
    create_clip(old);
    const char *paired = "261219_12345.CSV";
    create_csv(paired, row);
    create_csv("261219_00001.csv", "unrelated,spreadsheet\n");
    create_csv("261218_00000.csv", row); // date doesn't match
    create_csv("other.csv", row);
    create_clip("other.mp4"); // same muxer but not a clip name
    create_clip("DC00000001.csv");
    FILE *unrelated = fopen("DC00000001.mp4", "wb");
    assert(unrelated);
    fputs("not a dashcam recording", unrelated);
    fclose(unrelated);

    clip_storage_t sd = {0};
    int fd = clip_open(&sd);
    assert(fd >= 0 && !strcmp(sd.path, "./DC00000004.mp4"));
    uint32_t samples[64];
    mp4_t mp4;
    assert(mp4_begin(&mp4, fd, samples, 64, NULL, NULL));
    assert(!access(paired, F_OK));
    full = true;
    expect_deleted = old;
    // Simulate other writers consuming space right after the initial query.
    // The next check must happen within 8 MiB even with a large cached count.
    for (int i = 0; i < 16 && !access(old, F_OK); ++i)
        assert(clip_reserve(&sd, 512 * 1024));
    assert(access(old, F_OK) && !access(newer, F_OK));
    assert(access(paired, F_OK));
    // A write may report ENOSPC even when free space is overestimated.
    full = false;
    assert(sd.budget && clip_reclaim(&sd) && !sd.budget);
    assert(access(newer, F_OK) && !access(sd.path, F_OK));

    // Both legacy and numbered videos use the same log until the last one is gone.
    const char *legacy = "261219_12345.mp4";
    create_clip(legacy);
    create_clip(old);
    create_csv(paired, row);
    assert(clip_reclaim(&sd) && access(legacy, F_OK));
    assert(!access(paired, F_OK) && !access(old, F_OK));
    assert(clip_reclaim(&sd) && access(paired, F_OK) && access(old, F_OK));

    // GPS can acquire a fix after the video starts. The active CSV then has no MP4 name match.
    fix = (GpsData){.day=19, .month=12, .year=26, .utc=10, .lat=30, .lon=-97};
    unsigned pending = 6;
    write_gps_log(&pending);
    const char *active = "261219_00010.csv";
    assert(!pending && !access(active, F_OK));
    create_clip(newer);
    create_csv("261219_00120.csv", row);
    create_csv("261219_00110.csv", row);
    full = true;
    expect_deleted = "261219_00110.csv";
    assert(clip_reserve(&sd, 1024) && access(expect_deleted, F_OK));
    assert(!access(active, F_OK) && !access("261219_00120.csv", F_OK) && !access(newer, F_OK));
    assert(!unlink(newer));
    sd.budget = 0;
    expect_deleted = "261219_00120.csv";
    assert(clip_reserve(&sd, 1024) && access(expect_deleted, F_OK));
    assert(!clip_reclaim(&sd) && !access(active, F_OK));
    fix.utc += RECORDING_SECONDS;
    write_gps_log(&pending);
    assert(clip_reclaim(&sd) && access(active, F_OK));

    // If deleting a file doesn't increase free space, don't keep deleting.
    full = true;
    expect_deleted = NULL;
    create_clip(old);
    create_clip(newer);
    assert(!clip_reserve(&sd, 1024));
    assert(access(old, F_OK) && !access(newer, F_OK));
    assert(!unlink(newer));
    assert(!clip_reserve(&sd, 1024));
    assert(!unlink("261219_00001.csv"));
    assert(!unlink("261218_00000.csv"));
    assert(!unlink("other.csv"));
    close(fd);
    assert(!unlink(sd.path));
    assert(!unlink("other.mp4"));
    assert(!unlink("DC00000001.csv"));
    assert(!unlink("DC00000001.mp4"));
    assert(!chdir("/") && !rmdir(tmp));
    puts("Paired, shared, orphan, active and unrelated file checks passed");
}
