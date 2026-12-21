#include <string.h>
#include <stdio.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "file_manager.h"
#include "nmea_feed/include/nmea_feed.h"
#include "nmea_feed/include/gps_data.h"

#define TAG "file_manager"

static char s_prefix[] = DEFAULT_PREFIX;
static GpsData s_gps_data;
static bool s_gps_data_init = false;

static portMUX_TYPE s_prefix_lock = portMUX_INITIALIZER_UNLOCKED;
const int TASK_TICK_DELAY = 1000 / portTICK_PERIOD_MS;

char *get_sd_mount_path()
{
    return SD_MOUNT_PATH;
}

static bool get_current_path(char *path, size_t path_size, const char *extension)
{
    char prefix[DEFAULT_PREFIX_LEN];
    portENTER_CRITICAL(&s_prefix_lock);
    bool ready = s_gps_data_init;
    memcpy(prefix, s_prefix, sizeof(prefix));
    portEXIT_CRITICAL(&s_prefix_lock);
    int written = snprintf(path, path_size, "%s%s%s", SD_MOUNT_PATH, prefix, extension);
    return ready && written >= 0 && (size_t)written < path_size;
}

bool get_current_csv_file_full_path(char *path, size_t path_size)
{
    return get_current_path(path, path_size, CSV_EXTENSION);
}

bool make_video_path(char *path, size_t path_size, uint32_t number)
{
    char stamp[DEFAULT_PREFIX_LEN] = "";
    portENTER_CRITICAL(&s_prefix_lock);
    if (s_gps_data_init) memcpy(stamp, s_prefix, sizeof(stamp));
    portEXIT_CRITICAL(&s_prefix_lock);
    if (stamp[0]) stamp[0] = '_';
    int n = snprintf(path, path_size, SD_MOUNT_PATH "/DC%08lu%s" VIDEO_EXTENSION,
                     (unsigned long)number, stamp);
    return n > 0 && (size_t)n < path_size;
}

void set_current_file_prefix(char *prefix)
{
    portENTER_CRITICAL(&s_prefix_lock);
    strlcpy(s_prefix, prefix, sizeof(s_prefix));
    s_gps_data_init = true;
    portEXIT_CRITICAL(&s_prefix_lock);
}

void task_file_manager(void *pvParameter)
{
    GpsData gps_data_temp;
    while (true)
    {
        if (get_gps_data(&gps_data_temp) && gps_data_temp.day > 0 &&
            gps_data_temp.month > 0 && gps_data_temp.year >= 0 &&
            gps_data_temp.utc >= 0 && gps_data_temp.utc < 86400)
        {
            if (!s_gps_data_init || gps_data_temp.day != s_gps_data.day ||
                gps_data_temp.month != s_gps_data.month || gps_data_temp.year != s_gps_data.year ||
                gps_data_temp.utc - s_gps_data.utc >= RECORDING_SECONDS)
            {
                char prefix[DEFAULT_PREFIX_LEN];
                int len = snprintf(prefix, sizeof(prefix), "/%02d%02d%02d_%05d",
                                   gps_data_temp.year % 100, gps_data_temp.month,
                                   gps_data_temp.day, (int)gps_data_temp.utc);
                if (len == DEFAULT_PREFIX_LEN - 1)
                {
                    set_current_file_prefix(prefix);
                    s_gps_data = gps_data_temp;
                }
            }
        }

        vTaskDelay(TASK_TICK_DELAY);
    }
    vTaskDelete(NULL);
}
