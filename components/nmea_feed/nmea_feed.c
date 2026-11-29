#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"

#include "gps_data.h"
#include "nmea_feed.h"
#include "nmea_helper.h"
#include "utils/include/string_utils.h"
#include "sd_card_iface/include/sd_card_iface.h"

#define TAG "nmea_feed"
#define CHECKSUM_SPLIT_FIELDS 2
#define MAX_NMEA_FIELDS 32
#define GPS_CSV_ROW_MAX_LENGTH 256
#define NMEA_QUEUE_RECV_TIMEOUT_MS 500
#define NMEA_QUEUE_SIZE 50

static QueueHandle_t nmea_queue;

void task_nmea_processor(void *pvParameters)
{
    nmea_queue = xQueueCreate(NMEA_QUEUE_SIZE, sizeof(char *));

    const TickType_t xDelay = NMEA_QUEUE_RECV_TIMEOUT_MS / portTICK_PERIOD_MS;

    GpsData *gps_data = (GpsData *)pvParameters;

    char **sentence_checksum_buff = calloc(CHECKSUM_SPLIT_FIELDS, sizeof(char *));
    char **tokens_buff = calloc(MAX_NMEA_FIELDS, sizeof(char *));

    while (true)
    {
        char *nmea;
        if (xQueueReceive(nmea_queue, &nmea, xDelay) == errQUEUE_EMPTY)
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
            size_t tokens_size = count_char(',', nmea_fields_str) + 1;

            if (split(',', nmea_fields_str, tokens_buff, tokens_size) != 0)
            {
                continue;
            }

            if (is_gga)
            {
                parse_gga(tokens_buff, tokens_size, gps_data);
            }
            else if (is_rmc)
            {
                parse_rmc(tokens_buff, tokens_size, gps_data);
            }
            // log_info_gps_data(gps_data);

            char *gps_data_str = calloc(GPS_CSV_ROW_MAX_LENGTH, sizeof(char));
            gps_data_to_string(gps_data, gps_data_str, GPS_CSV_ROW_MAX_LENGTH);
            enqueue_gps_str_to_csv(gps_data_str);
        }

        free(nmea);
    }

    free(sentence_checksum_buff);
    free(tokens_buff);

    vTaskDelete(NULL);
}

void push_nmea_to_queue(const char *nmea, size_t size)
{
    char *s = malloc(size + 1);
    if (s == NULL)
    {
        ESP_LOGW(TAG, "Could not allocate NMEA buffer");
        return;
    }

    memcpy(s, nmea, size);
    s[size] = '\0';

    if (xQueueSendToBack(nmea_queue, &s, 0) != pdPASS)
    {
        free(s);
        ESP_LOGW(TAG, "NMEA queue is full");
    }
}