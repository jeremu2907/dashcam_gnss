#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nmea_feed.h"
#include "nmea_helper.h"

#define TAG "nmea_feed"

static QueueHandle_t s_sentences;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static GpsFix s_fix;

void task_parse_nmea(void *pvParameters)
{
    QueueHandle_t gps_log = pvParameters;
    char line[NMEA_LINE_SIZE];
    s_sentences = xQueueCreate(16, sizeof(line));
    ESP_ERROR_CHECK(s_sentences ? ESP_OK : ESP_ERR_NO_MEM);

    GpsFix fix = {0};
    bool locked = false;
    while (xQueueReceive(s_sentences, line, portMAX_DELAY))
    {
        if (!nmea_update(&fix, line, esp_timer_get_time())) continue;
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
        if (valid && gps_log && fix.data.day && !xQueueSend(gps_log, &fix.data, 0))
        {
            ESP_LOGW(TAG, "GPS log queue full");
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
