#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nmea_feed.h"
#include "nmea_helper.h"
#include "sd_card_iface/include/sd_card_iface.h"

#define TAG "nmea_feed"
#define GPS_CSV_ROW_MAX_LENGTH 256

static QueueHandle_t s_sentences;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static GpsFix s_fix;

void task_parse_nmea(void *pvParameters)
{
    const bool save_csv = *(const bool *)pvParameters;
    NmeaReader reader = {0};
    s_sentences = xQueueCreate(16, sizeof(reader.line));
    ESP_ERROR_CHECK(s_sentences ? ESP_OK : ESP_ERR_NO_MEM);

    GpsFix fix = {0};
    bool locked = false;
    while (xQueueReceive(s_sentences, reader.line, portMAX_DELAY))
    {
        if (!nmea_update(&fix, reader.line, esp_timer_get_time())) continue;
        // Publish only the snapshot. Parsing, logging and SD writes stay off the camera path.
        portENTER_CRITICAL(&s_lock);
        s_fix = fix;
        portEXIT_CRITICAL(&s_lock);

        bool valid = fix.position_us != 0;
        if (valid != locked)
        {
            ESP_LOGI(TAG, "GPS fix %s", valid ? "acquired" : "lost");
            locked = valid;
        }
        if (valid && save_csv && fix.data.day)
        {
            char *row = malloc(GPS_CSV_ROW_MAX_LENGTH);
            if (!row) continue;
            gps_data_to_string(&fix.data, row, GPS_CSV_ROW_MAX_LENGTH);
            enqueue_gps_str_to_csv(row);
        }
    }
    vTaskDelete(NULL);
}

void push_nmea_to_queue(const char *data, size_t size)
{
    static NmeaReader reader;
    if (!s_sentences) return;
    for (size_t i = 0; i < size; i++)
    {
        if (nmea_append(&reader, data[i]) && !xQueueSend(s_sentences, reader.line, 0))
        {
            ESP_LOGW(TAG, "NMEA queue full");
        }
    }
}

bool get_gps_data(GpsData *data)
{
    portENTER_CRITICAL(&s_lock);
    GpsFix fix = s_fix;
    portEXIT_CRITICAL(&s_lock);
    return nmea_current(&fix, esp_timer_get_time(), data);
}
