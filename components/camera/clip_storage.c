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

static bool timestamp_name(const char *name)
{
    return strlen(name) == 16 && strspn(name, "0123456789") == 6 &&
           name[6] == '_' && strspn(name + 7, "0123456789") == 5 &&
           !strcasecmp(name + 12, VIDEO_EXTENSION);
}

static uint32_t clip_number(const char *name)
{
    if (strncasecmp(name, "DC", 2) || strspn(name + 2, "0123456789") != 8) return 0;
    if (strcasecmp(name + 10, VIDEO_EXTENSION) &&
        !(name[10] == '_' && timestamp_name(name + 11))) return 0;
    return strtoul(name + 2, NULL, 10);
}

// Scan once on boot for the next sequence number. Only examine file contents
// when space is low. Legacy timestamp/number-only recordings predate DC files.
static bool scan(clip_storage_t *sd, bool reclaim)
{
    DIR *dir = opendir(get_sd_mount_path());
    if (!dir)
    {
        ESP_LOGE(TAG, "Cannot scan SD directory, errno=%d", errno);
        return false;
    }
    char oldest[VIDEO_PATH_SIZE] = "";
    struct dirent *entry;
    while ((entry = readdir(dir)))
    {
        const char *name = entry->d_name;
        uint32_t number = clip_number(name);
        if (!reclaim)
        {
            if (number > sd->number) sd->number = number;
            continue;
        }
        if (!number && !timestamp_name(name)) continue;
        char path[VIDEO_PATH_SIZE];
        int n = snprintf(path, sizeof(path), "%s/%s", get_sd_mount_path(), name);
        if (n < 0 || (size_t)n >= sizeof(path) || !strcasecmp(path, sd->path)) continue;
        if (oldest[0] && strcasecmp(path, oldest) >= 0) continue;
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || !mp4_is_recording(path)) continue;
        strcpy(oldest, path);
    }
    closedir(dir);
    if (!reclaim) return true;
    if (!oldest[0])
    {
        ESP_LOGW(TAG, "No older dashcam clip to remove");
        return false;
    }
    if (unlink(oldest))
    {
        ESP_LOGE(TAG, "Cannot remove %s, errno=%d", oldest, errno);
        return false;
    }
    ESP_LOGI(TAG, "Reclaimed %s", oldest);
    return true;
}

// A real ENOSPC can arrive before FatFs's free-space estimate reaches zero.
// Reclaim just one verified, closed recording for the failed write.
bool clip_reclaim(void *ctx)
{
    clip_storage_t *sd = ctx;
    ESP_LOGW(TAG, "SD full during write to %s, reclaiming oldest clip", sd->path);
    sd->budget = 0;
    return scan(sd, true);
}

bool clip_reserve(clip_storage_t *sd, uint32_t bytes)
{
    uint64_t previous = 0;
    while (sd->budget < bytes)
    {
        uint64_t total, available;
        if (esp_vfs_fat_info(get_sd_mount_path(), &total, &available) != ESP_OK)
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
        if (!scan(sd, true)) return false;
    }
    sd->budget -= bytes;
    return true;
}

int clip_open(clip_storage_t *sd)
{
    if (!sd->number && !scan(sd, false)) return -1;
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
