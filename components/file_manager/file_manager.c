#include "file_manager.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_log.h"
#include "gps_log.h"
#include "nmea_feed.h"

#define TAG "files"
#define CSV_BATCH_SIZE 6
#define CSV_ROW "%.3f,%.6f,%.6f,%.3f,%.3f,%d,%d,%d\n"

// The SD task publishes one suffix for both filenames. Video can start before GPS.
static char s_suffix[sizeof("_YYMMDD_SSSSS")];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

bool make_video_path(char *path, size_t size, uint32_t number)
{
    char suffix[sizeof(s_suffix)];
    pthread_mutex_lock(&s_lock);
    memcpy(suffix, s_suffix, sizeof(suffix));
    pthread_mutex_unlock(&s_lock);
    int n = snprintf(path, size, SD_MOUNT_PATH "/DC%08lu%s" VIDEO_EXTENSION,
                     (unsigned long)number, suffix);
    return n > 0 && (size_t)n < size;
}

static void update_timestamp(void)
{
    static GpsData last;
    GpsData gps;
    if (!get_gps_data(&gps) || gps.day <= 0 || gps.month <= 0 || gps.year < 0 ||
        !(gps.utc >= 0 && gps.utc < 86400)) return;
    if (gps.day == last.day && gps.month == last.month && gps.year == last.year &&
        gps.utc - last.utc < RECORDING_SECONDS) return;

    char suffix[sizeof(s_suffix)];
    int n = snprintf(suffix, sizeof(suffix), "_%02d%02d%02d_%05d",
                     gps.year, gps.month, gps.day, (int)gps.utc);
    if (n != (int)sizeof(suffix) - 1) return;
    pthread_mutex_lock(&s_lock);
    memcpy(s_suffix, suffix, sizeof(s_suffix));
    pthread_mutex_unlock(&s_lock);
    last = gps;
}

void write_gps_log(QueueHandle_t queue)
{
    update_timestamp();
    unsigned count = uxQueueMessagesWaiting(queue);
    if (count < CSV_BATCH_SIZE || !s_suffix[0]) return;

    char path[sizeof(SD_MOUNT_PATH "/YYMMDD_SSSSS.csv")];
    snprintf(path, sizeof(path), SD_MOUNT_PATH "/%s.csv", s_suffix + 1);
    FILE *file = fopen(path, "a");
    if (!file)
    {
        ESP_LOGW(TAG, "Could not open %s", path);
        return;
    }
    // Drain only this batch. New fixes can arrive while the SD card is busy.
    GpsData g;
    while (count-- && xQueueReceive(queue, &g, 0))
    {
        if (fprintf(file, CSV_ROW,
                    g.utc, g.lat, g.lon, g.speed, g.heading, g.day, g.month, g.year) < 0)
        {
            ESP_LOGW(TAG, "Could not write %s", path);
            break;
        }
    }
    if (fclose(file)) ESP_LOGW(TAG, "Could not close %s", path);
}

// Logs have no header. Recreate a row using the writer's format and the date
// from the filename. A timestamp-like name by itself is insufficient.
static bool gps_row(const char *line, int date)
{
    double fields[5];
    const char *p = line;
    for (int i = 0; i < 5; ++i)
    {
        char *end;
        fields[i] = strtod(p, &end);
        if (end == p || *end != ',') return false;
        p = end + 1;
    }
    if (!(fields[0] >= 0 && fields[0] < 86400 && fabs(fields[1]) <= 90 &&
          fabs(fields[2]) <= 180)) return false;

    char expected[128];
    int n = snprintf(expected, sizeof(expected), CSV_ROW, fields[0], fields[1], fields[2],
                     fields[3], fields[4], date % 100, date / 100 % 100, date / 10000);
    return n > 0 && (size_t)n < sizeof(expected) && !strcmp(line, expected);
}

bool remove_gps_log(const char *name)
{
    if (strlen(name) != GPS_LOG_NAME_SIZE - 1 || strspn(name, "0123456789") != 6 ||
        name[6] != '_' || strspn(name + 7, "0123456789") != 5 ||
        strcasecmp(name + GPS_STAMP_LEN, ".csv") || atoi(name + 7) >= 86400) return false;

    int date = atoi(name);
    int day = date % 100, month = date / 100 % 100;
    if (!day || day > 31 || !month || month > 12) return false;

    char path[sizeof(SD_MOUNT_PATH) + GPS_LOG_NAME_SIZE];
    snprintf(path, sizeof(path), SD_MOUNT_PATH "/%s", name);
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) return false;

    // The SD task publishes a new suffix only after closing the previous log.
    // Serialize against that change so the current file cannot become a target.
    pthread_mutex_lock(&s_lock);
    bool removed = false;
    if (strncmp(s_suffix + 1, name, GPS_STAMP_LEN))
    {
        FILE *file = fopen(path, "r");
        if (file)
        {
            // The first batch may straddle midnight.
            bool valid = false;
            char line[128];
            for (int i = 0; i < CSV_BATCH_SIZE && !valid && fgets(line, sizeof(line), file); ++i)
                valid = gps_row(line, date);
            if (!fclose(file) && valid) removed = unlink(path) == 0;
        }
    }
    pthread_mutex_unlock(&s_lock);
    if (removed) ESP_LOGI(TAG, "Reclaimed %s", path);
    return removed;
}
