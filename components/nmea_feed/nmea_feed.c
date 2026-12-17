#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"

#include "gps_data.h"
#include "nmea_feed.h"
#include "nmea_helper.h"
#include "utils/include/string_utils.h"
#include "sd_card_iface/include/sd_card_iface.h"
#include "info/include/info.h"

#define TAG "nmea_feed"
#define CHECKSUM_SPLIT_FIELDS 2
#define MAX_NMEA_FIELDS 32
#define GPS_CSV_ROW_MAX_LENGTH 256
#define NMEA_QUEUE_RECV_TIMEOUT_MS 500
#define NMEA_QUEUE_SIZE 50

static QueueHandle_t s_nmea_queue;

static SemaphoreHandle_t s_gps_data_mtx;
static GpsData s_gps_data;
bool s_gps_data_init = false;

const int GPS_DATA_MUTEX_TIMEOUT = 5000 / portTICK_PERIOD_MS;

void task_parse_nmea(void *pvParameters)
{
    s_gps_data_mtx = xSemaphoreCreateMutex();
    s_nmea_queue = xQueueCreate(NMEA_QUEUE_SIZE, sizeof(char *));

    if (xSemaphoreTake(s_gps_data_mtx, portMAX_DELAY) == pdTRUE)
    {
        s_gps_data = create_gps_data();
        s_gps_data_init = true;
        xSemaphoreGive(s_gps_data_mtx);
    }

    const TickType_t xDelay = NMEA_QUEUE_RECV_TIMEOUT_MS / portTICK_PERIOD_MS;

    char **sentence_checksum_buff = calloc(CHECKSUM_SPLIT_FIELDS, sizeof(char *));
    init_string_array(sentence_checksum_buff, CHECKSUM_SPLIT_FIELDS, 256);
    char **tokens_buff = calloc(MAX_NMEA_FIELDS, sizeof(char *));
    init_string_array(tokens_buff, MAX_NMEA_FIELDS, 64);

    while (true)
    {
        char *nmea;
        if (xQueueReceive(s_nmea_queue, &nmea, xDelay) == errQUEUE_EMPTY)
        {
            continue;
        }

        const bool is_gga = is_nmea_gga(nmea);
        const bool is_rmc = is_nmea_rmc(nmea);
        if (is_gga || is_rmc)
        {
            if (split('*', nmea, sentence_checksum_buff, CHECKSUM_SPLIT_FIELDS) != 0)
            {
                continue;
            }
            ESP_LOGI(TAG, "\nSentence: %s\nChecksum: %s", sentence_checksum_buff[0], sentence_checksum_buff[CHECKSUM_SPLIT_FIELDS - 1]);

            const char *nmea_fields_str = sentence_checksum_buff[0];
            size_t num_tokens = count_char(',', nmea_fields_str) + 1;

            if (split(',', nmea_fields_str, tokens_buff, num_tokens) != 0)
            {
                continue;
            }

            if (xSemaphoreTake(s_gps_data_mtx, GPS_DATA_MUTEX_TIMEOUT) == pdTRUE)
            {
                if (is_gga)
                {
                    parse_gga(tokens_buff, num_tokens, &s_gps_data);
                }
                else if (is_rmc)
                {
                    parse_rmc(tokens_buff, num_tokens, &s_gps_data);
                }

                char *gps_data_str = calloc(GPS_CSV_ROW_MAX_LENGTH, sizeof(char));
                gps_data_to_string(&s_gps_data, gps_data_str, GPS_CSV_ROW_MAX_LENGTH);
                log_info_gps_data(&s_gps_data);
                xSemaphoreGive(s_gps_data_mtx);
                enqueue_gps_str_to_csv(gps_data_str);
            }
            else
            {
                ESP_LOGW(TAG, "Could not take semaphore, skipping NMEA...");
            }

            get_info();
        }

        free(nmea);
    }

    free_string_array(sentence_checksum_buff, CHECKSUM_SPLIT_FIELDS);
    free_string_array(tokens_buff, MAX_NMEA_FIELDS);

    free(sentence_checksum_buff);
    free(tokens_buff);

    vTaskDelete(NULL);
}

void push_nmea_to_queue(const char *nmea, size_t size)
{
    if (s_nmea_queue == NULL)
    {
        ESP_LOGW(TAG, "s_nmea_queue is NULL");
        return;
    }

    char *s = malloc(size + 1);
    if (s == NULL)
    {
        ESP_LOGW(TAG, "Could not allocate NMEA buffer");
        return;
    }

    memcpy(s, nmea, size);
    s[size] = '\0';

    if (xQueueSendToBack(s_nmea_queue, &s, 0) != pdPASS)
    {
        free(s);
        ESP_LOGW(TAG, "NMEA queue is full");
    }
}

bool get_gps_data(GpsData* gps_data)
{
    if (!s_gps_data_init)
    {
        ESP_LOGW(TAG, "gps has not init yet");
        return false;
    }

    if (xSemaphoreTake(s_gps_data_mtx, portMAX_DELAY) == pdTRUE)
    {
        *gps_data = s_gps_data;
        xSemaphoreGive(s_gps_data_mtx);
    }

    return true;
}
