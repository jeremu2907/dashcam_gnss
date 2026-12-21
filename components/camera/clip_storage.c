#include "clip_storage.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "mp4.h"

#define TAG "clips"
#define MIB (1024ULL * 1024)
#define RESERVE_BYTES (32 * MIB) // Keep room for concurrent writes and FAT allocation.
#define CHECK_INTERVAL (8 * MIB)

static bool timestamp_name(const char *name, const char *extension)
{
    return strlen(name) == 16 && strspn(name, "0123456789") == 6 &&
           name[6] == '_' && strspn(name + 7, "0123456789") == 5 &&
           !strcasecmp(name + GPS_STAMP_LEN, extension);
}

static uint32_t clip_number(const char *name)
{
    if (strncasecmp(name, "DC", 2) || strspn(name + 2, "0123456789") != 8) return 0;
    if (strcasecmp(name + 10, VIDEO_EXTENSION) &&
        !(name[10] == '_' && timestamp_name(name + 11, VIDEO_EXTENSION))) return 0;
    return strtoul(name + 2, NULL, 10);
}

typedef struct
{
    char name[GPS_LOG_NAME_SIZE];
    unsigned references;
} gps_log_t;

static int compare_stamp(const void *a, const void *b)
{
    return memcmp(a, b, GPS_STAMP_LEN);
}

// Only build this index when space is low. The directory may list a CSV
// before or after its video, and multiple videos may share a GPS timestamp.
static gps_log_t *list_logs(size_t *count)
{
    DIR *dir = opendir(SD_MOUNT_PATH);
    if (!dir) return NULL;
    gps_log_t *logs = NULL;
    size_t capacity = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)))
    {
        if (!timestamp_name(entry->d_name, ".csv")) continue;
        if (*count == capacity)
        {
            capacity = capacity ? capacity * 2 : 32;
            gps_log_t *more = realloc(logs, capacity * sizeof(*logs));
            if (!more) break; // Other logs can wait until the next cleanup.
            logs = more;
        }
        gps_log_t *log = &logs[(*count)++];
        strcpy(log->name, entry->d_name);
        log->references = 0;
    }
    closedir(dir);
    if (*count) qsort(logs, *count, sizeof(*logs), compare_stamp);
    return logs;
}

static gps_log_t *matching_log(gps_log_t *logs, size_t count, const char *name)
{
    if (!count) return NULL;
    if (!strncasecmp(name, "DC", 2))
    {
        if (name[10] != '_') return NULL;
        name += 11;
    }
    return bsearch(name, logs, count, sizeof(*logs), compare_stamp);
}

// Scan once on boot for the next sequence number. During cleanup, count all
// timestamp references, including the active clip and unreadable recordings.
static bool scan(clip_storage_t *sd, gps_log_t *logs, size_t count, char *oldest)
{
    DIR *dir = opendir(SD_MOUNT_PATH);
    if (!dir)
    {
        ESP_LOGE(TAG, "Cannot scan SD directory, errno=%d", errno);
        return false;
    }
    for (;;)
    {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) break;
        const char *name = entry->d_name;
        uint32_t number = clip_number(name);
        if (!oldest)
        {
            if (number > sd->number) sd->number = number;
            continue;
        }
        if (!number && !timestamp_name(name, VIDEO_EXTENSION)) continue;
        gps_log_t *log = matching_log(logs, count, name);
        if (log) log->references++;
        char path[VIDEO_PATH_SIZE];
        int n = snprintf(path, sizeof(path), SD_MOUNT_PATH "/%s", name);
        if (n < 0 || (size_t)n >= sizeof(path) || !strcasecmp(path, sd->path)) continue;
        if (oldest[0] && strcasecmp(path, oldest) >= 0) continue;
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || !mp4_is_recording(path)) continue;
        strcpy(oldest, path);
    }
    bool complete = errno == 0;
    closedir(dir);
    return complete;
}

static bool reclaim_space(clip_storage_t *sd, bool write_failed)
{
    size_t count = 0;
    gps_log_t *logs = list_logs(&count);
    char oldest[VIDEO_PATH_SIZE] = "";
    bool removed = false;
    if (!scan(sd, logs, count, oldest)) goto done;

    // Prefer an orphan before sacrificing footage. For an interrupted write,
    // prefer a full clip so the single retry can fit the rest of the frame.
    if (!write_failed || !oldest[0])
    {
        for (size_t i = 0; i < count; ++i)
        {
            if (!logs[i].references && remove_gps_log(logs[i].name))
            {
                removed = true;
                goto done;
            }
        }
    }
    if (!oldest[0])
    {
        ESP_LOGW(TAG, "No older dashcam files to remove");
        goto done;
    }
    if (unlink(oldest))
    {
        ESP_LOGE(TAG, "Cannot remove %s, errno=%d", oldest, errno);
        goto done;
    }
    removed = true;
    ESP_LOGI(TAG, "Reclaimed %s", oldest);
    gps_log_t *paired = matching_log(logs, count, oldest + sizeof(SD_MOUNT_PATH));
    if (paired && paired->references == 1) remove_gps_log(paired->name);
done:
    free(logs);
    return removed;
}

// A real ENOSPC can arrive before FatFs's free-space estimate reaches zero.
// Reclaim just one verified, closed recording for the failed write.
bool clip_reclaim(void *ctx)
{
    clip_storage_t *sd = ctx;
    ESP_LOGW(TAG, "SD full during write to %s, reclaiming space", sd->path);
    sd->budget = 0;
    return reclaim_space(sd, true);
}

bool clip_reserve(clip_storage_t *sd, uint32_t bytes)
{
    uint64_t previous = 0;
    while (sd->budget < bytes)
    {
        uint64_t total, available;
        if (esp_vfs_fat_info(SD_MOUNT_PATH, &total, &available) != ESP_OK)
        {
            ESP_LOGE(TAG, "Could not query free space");
            return false;
        }
        if (!sd->path[0] || previous || available < RESERVE_BYTES + bytes)
            ESP_LOGI(TAG, "SD free: %" PRIu64 " KiB", available / 1024);
        if (available > total || total < RESERVE_BYTES + bytes || available < previous)
        {
            ESP_LOGE(TAG, "Invalid or unchanged free space after cleanup");
            return false;
        }
        if (available >= RESERVE_BYTES + bytes)
        {
            sd->budget = available - RESERVE_BYTES;
            if (sd->budget > CHECK_INTERVAL) sd->budget = CHECK_INTERVAL;
            break;
        }
        previous = available + 1;
        if (!reclaim_space(sd, false)) return false;
    }
    sd->budget -= bytes;
    return true;
}

int clip_open(clip_storage_t *sd)
{
    if (!sd->number && !scan(sd, NULL, 0, NULL)) return -1;
    sd->path[0] = 0; // The previous file is closed and can now be reclaimed.
    sd->budget = 0;
    if (!clip_reserve(sd, 160 * 1024))
    {
        errno = ENOSPC;
        return -1;
    }
    while (sd->number < 99999999)
    {
        if (!make_video_path(sd->path, sizeof(sd->path), ++sd->number)) return -1;
        int fd = open(sd->path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0 && errno == ENOSPC && clip_reclaim(sd))
            fd = open(sd->path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    errno = EEXIST;
    return -1;
}
