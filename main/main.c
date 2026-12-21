#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_timer.h"

#include "camera.h"
#include "nmea_feed.h"
#include "oled.h"
#include "sd_card.h"
#include "usb_gps.h"

void app_main(void)
{
    ESP_LOGI("main", "PSRAM %u bytes, free heap %u bytes, uptime %lld s, tick rate %u Hz",
             esp_psram_get_size(), heap_caps_get_free_size(MALLOC_CAP_8BIT),
             esp_timer_get_time() / 1000000LL, CONFIG_FREERTOS_HZ);

    static bool sd_ready;
    QueueHandle_t gps_log = start_sd_card();
    sd_ready = gps_log != NULL;
    xTaskCreate(task_parse_nmea, "nmea", 8192, gps_log, 1, NULL);
    xTaskCreate(task_usb_gps, "usb_gps", 4096, NULL, 10, NULL);
    xTaskCreate(task_camera, "camera", 8192, &sd_ready, 4, NULL);
    oled_start();
}
