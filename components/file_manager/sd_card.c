#include "sd_card.h"

#include <stdio.h>
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/task.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

#include "file_manager.h"
#include "gps_data.h"
#include "gps_log.h"

#define TAG "sd_card"

static QueueHandle_t s_gps_log;

static bool mount_card(void)
{
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = GPIO_NUM_43;
    slot.cmd = GPIO_NUM_44;
    slot.d0 = GPIO_NUM_39;
    slot.d1 = GPIO_NUM_40;
    slot.d2 = GPIO_NUM_41;
    slot.d3 = GPIO_NUM_42;
    sd_pwr_ctrl_ldo_config_t ldo_config = {
        .ldo_chan_id = 4,
    };
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0; // Slot 1 connects to the onboard Wi-Fi chip.
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    // Batch up to 32 KiB for MP4 writes that start between sectors.
    host.unaligned_multi_block_rw_max_chunk_size = 64;
    sd_pwr_ctrl_handle_t pwr_handle = NULL;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr_handle));
    host.pwr_ctrl_handle = pwr_handle;

    esp_vfs_fat_mount_config_t mount = {
        .max_files = 4, // CSV, video, directory and oldest-clip check
    };
    sdmmc_card_t *card = NULL;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT_PATH, &host, &slot, &mount, &card);
    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "SD mount failed (%s), starting live stream only", esp_err_to_name(err));
        sd_pwr_ctrl_del_on_chip_ldo(pwr_handle);
        return false;
    }
    sdmmc_card_print_info(stdout, card);
    return true;
}

static void task_sd_card(void *caller)
{
    if (mount_card())
    {
        s_gps_log = xQueueCreate(64, sizeof(GpsData));
        ESP_ERROR_CHECK(s_gps_log ? ESP_OK : ESP_ERR_NO_MEM);
    }
    xTaskNotifyGive((TaskHandle_t)caller);
    while (s_gps_log)
    {
        write_gps_log(s_gps_log);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelete(NULL);
}

QueueHandle_t start_sd_card(void)
{
    if (xTaskCreate(task_sd_card, "sd_card", 8192, xTaskGetCurrentTaskHandle(), 1, NULL) != pdPASS)
    {
        ESP_LOGE(TAG, "Could not start SD card task");
        return NULL;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    return s_gps_log;
}
