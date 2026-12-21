// cc -Itests/stubs -Icomponents/file_manager/include -Icomponents/camera tests/clip_storage_test.c components/camera/{clip_storage,mp4}.c -o /tmp/clip-test && /tmp/clip-test
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "clip_storage.h"
#include "mp4.h"

static const char *expect_deleted;
static bool full;

char *get_sd_mount_path(void) { return "."; }

bool make_video_path(char *path, size_t len, uint32_t number)
{
    return (size_t)snprintf(path, len, "./DC%08u.mp4", number) < len;
}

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
    char tmp[] = "/tmp/dashcam-storage-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    const char *old = "dc00000002_261219_12345.MP4";
    const char *newer = "DC00000003.mp4";
    create_clip(newer);
    create_clip(old);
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
    full = true;
    expect_deleted = old;
    // Simulate other writers consuming space right after the initial query.
    // The next check must happen within 8 MiB even with a large cached count.
    for (int i = 0; i < 16 && !access(old, F_OK); ++i)
        assert(clip_reserve(&sd, 512 * 1024));
    assert(access(old, F_OK) && !access(newer, F_OK));
    // A write may report ENOSPC even when free space is overestimated.
    full = false;
    assert(sd.budget && clip_reclaim(&sd) && !sd.budget);
    assert(access(newer, F_OK) && !access(sd.path, F_OK));

    // If deleting a file doesn't increase free space, don't keep deleting.
    full = true;
    expect_deleted = NULL;
    create_clip(old);
    create_clip(newer);
    assert(!clip_reserve(&sd, 1024));
    assert(access(old, F_OK) && !access(newer, F_OK));
    assert(!unlink(newer));
    assert(!clip_reserve(&sd, 1024));
    close(fd);
    assert(!unlink(sd.path));
    assert(!unlink("other.mp4"));
    assert(!unlink("DC00000001.csv"));
    assert(!unlink("DC00000001.mp4"));
    assert(!chdir("/") && !rmdir(tmp));
    puts("Oldest-first cleanup and active/unrelated file protection passed");
}
