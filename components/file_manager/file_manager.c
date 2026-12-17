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

const int UTC_DELTA_S = 3 * 60; // 3 minutes
const int TASK_TICK_DELAY = 1000 / portTICK_PERIOD_MS;

char *get_sd_mount_path()
{
    return SD_MOUNT_PATH;
}

bool get_current_csv_file_full_path(char *path, size_t path_size)
{
    int written = snprintf(path, path_size, "%s%s%s",
                           SD_MOUNT_PATH, s_prefix, CSV_EXTENSION);

    return written >= 0 && (size_t)written < path_size && s_gps_data_init;
}

void set_current_file_prefix(char *prefix)
{
    strncpy(s_prefix, prefix, sizeof(s_prefix));
}

void task_file_manager(void *pvParameter)
{
    GpsData gps_data_temp;
    while (true)
    {
        if (!s_gps_data_init)
        {
            if (!get_gps_data(&s_gps_data))
            {
                goto task_delay;
            }
            else
            {
                gps_data_temp = s_gps_data;
                s_gps_data_init = true;
                goto create_prefix;
            }
        }
        else
        {
            if (get_gps_data(&gps_data_temp))
            {
                float utc_delta = gps_data_temp.utc - s_gps_data.utc;
                bool new_day = gps_data_temp.day - s_gps_data.day > 0;
                bool new_month = gps_data_temp.month - s_gps_data.month > 0;
                bool new_year = gps_data_temp.year - s_gps_data.year > 0;

                if ((utc_delta < 0 && (new_day || new_month || new_year)) ||
                    utc_delta > UTC_DELTA_S)
                {
                create_prefix:
                    char prefix[DEFAULT_PREFIX_LEN];
                    size_t len = snprintf(prefix,
                                          sizeof(prefix),
                                          "/%02d%02d%02d_%05d",
                                          gps_data_temp.year % 100,
                                          gps_data_temp.month % 100,
                                          gps_data_temp.day % 100,
                                          (int)gps_data_temp.utc);
                    if(len == DEFAULT_PREFIX_LEN - 1)
                    {
                        set_current_file_prefix(prefix);
                    }

                    s_gps_data = gps_data_temp;
                }
            }
        }

    task_delay:
        vTaskDelay(TASK_TICK_DELAY);
    }
    vTaskDelete(NULL);
}
