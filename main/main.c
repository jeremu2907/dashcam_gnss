#include <stdio.h>

#include "components/info/include/info.h"
#include "components/nmea_feed/include/nmea_feed.h"
#include "components/nmea_feed/include/gps_data.h"
#include "components/nmea_feed/include/usb_gps.h"
#include "components/sd_card_iface/include/sd_card_iface.h"
#include "components/file_manager/include/file_manager.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#define SD_STACK_SIZE 1024 * 8
#define NMEA_STACK_SIZE 1024 * 8 
#define USB_GPS_STACK_SIZE 1024 * 4

void app_main(void)
{
    get_info();

    xTaskCreate(task_parse_nmea, "nmea", NMEA_STACK_SIZE, NULL, 1, NULL);
    xTaskCreate(task_usb_gps, "usb_gps", USB_GPS_STACK_SIZE, NULL, 10, NULL);
    xTaskCreate(task_file_manager, "file_manager", 1024, NULL, 1, NULL);
    xTaskCreate(task_sd_card, "sd_card", SD_STACK_SIZE, NULL, 1, NULL);
}
