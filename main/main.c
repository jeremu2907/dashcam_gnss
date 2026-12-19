#include <stdio.h>

#include "components/info/include/info.h"
#include "components/nmea_feed/include/nmea_feed.h"
#include "components/nmea_feed/include/gps_data.h"
#include "components/nmea_feed/include/usb_gps.h"
#include "components/sd_card_iface/include/sd_card_iface.h"
#include "components/file_manager/include/file_manager.h"
#include "components/camera/include/camera.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#define SD_STACK_SIZE 1024 * 8
#define NMEA_STACK_SIZE 1024 * 8 
#define USB_GPS_STACK_SIZE 1024 * 4
#define CAMERA_STACK_SIZE 1024 * 8

void app_main(void)
{
    get_info();

    if (xTaskCreate(task_sd_card, "sd_card", SD_STACK_SIZE, xTaskGetCurrentTaskHandle(), 1, NULL) != pdPASS)
    {
        ESP_LOGE("main", "Could not start SD card task");
        return;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    xTaskCreate(task_parse_nmea, "nmea", NMEA_STACK_SIZE, NULL, 1, NULL);
    xTaskCreate(task_usb_gps, "usb_gps", USB_GPS_STACK_SIZE, NULL, 10, NULL);
    xTaskCreate(task_file_manager, "file_manager", 4096, NULL, 1, NULL);
    xTaskCreate(task_camera, "camera", CAMERA_STACK_SIZE, NULL, 4, NULL);
}
