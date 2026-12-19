#include <stdlib.h>
#include <inttypes.h>
#include "camera.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_heap_caps.h"

#include "esp_err.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_types.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_ldo_regulator.h"
#include "driver/isp.h"
#include "esp_log.h"

#include "sensor_init.h"
#include "video.h"

#define TAG "task_camera"

#define FRAME_BUFFERS 5
#define MIPI_PHY_LDO_CHANNEL 3
#define MIPI_PHY_LDO_VOLTAGE_MV 2500

static volatile uint32_t s_csi_error_flags;

// The driver's default backup is only FRAME_SIZE bytes, which is not cache
// aligned at 1296x972. Always supply a padded buffer, even during SD stalls.
static bool next_buffer(esp_cam_ctlr_handle_t handle, esp_cam_ctlr_trans_t *trans, void *user_data)
{
    capture_t *capture = user_data;
    if (xQueueReceiveFromISR(capture->available, &trans->buffer, NULL) != pdTRUE)
    {
        trans->buffer = capture->discard;
    }
    trans->buflen = BUFFER_SIZE;
    trans->received_size = BUFFER_SIZE;
    return false;
}

static bool on_trans_finished(esp_cam_ctlr_handle_t handle, esp_cam_ctlr_trans_t *trans, void *user_data)
{
    capture_t *capture = user_data;
    BaseType_t woken = pdFALSE;
    bool recording = atomic_load(&capture->recording);
    if (trans->buffer == capture->discard)
    {
        capture->dropped++;
    }
    else
    {
        // Only divert a frame when the browser is ready for it.
        bool sent = atomic_exchange(&capture->stream_requested, false) &&
                    xQueueSendFromISR(capture->stream, &trans->buffer, &woken) == pdTRUE;
        if (!sent)
        {
            xQueueSendFromISR(recording ? capture->frames : capture->available, &trans->buffer, &woken);
        }
    }
    return woken == pdTRUE;
}

static bool on_error(esp_cam_ctlr_handle_t handle, const esp_cam_ctlr_error_event_data_t *edata, void *user_data)
{
    s_csi_error_flags |= edata->csi_host_err_evts;
    return false;
}

void task_camera(void *pvParameters)
{
    esp_ldo_channel_handle_t mipi_phy_ldo = NULL;
    esp_ldo_channel_config_t ldo_config = {
        .chan_id = MIPI_PHY_LDO_CHANNEL,
        .voltage_mv = MIPI_PHY_LDO_VOLTAGE_MV,
    };
    ESP_ERROR_CHECK(esp_ldo_acquire_channel(&ldo_config, &mipi_phy_ldo));

    sensor_handle_t sensor = {0};
    sensor_init(&sensor);
    const esp_cam_sensor_format_t *format = sensor.device->cur_format;

    esp_cam_ctlr_csi_config_t csi_config = {
        .ctlr_id = 0,
        .h_res = SENSOR_WIDTH,
        .v_res = SENSOR_HEIGHT,
        .lane_bit_rate_mbps = format->mipi_info.mipi_clk / 1000000,
        // The ISP converts RAW10 to H.264-ready YUV420 before the CSI DMA bridge.
        .input_data_color_type = CAM_CTLR_COLOR_YUV420,
        .output_data_color_type = CAM_CTLR_COLOR_YUV420,
        .data_lane_num = format->mipi_info.lane_num,
        .queue_items = 1,
        .bk_buffer_dis = true,
    };

    esp_cam_ctlr_handle_t handle = NULL;
    ESP_ERROR_CHECK(esp_cam_new_csi_ctlr(&csi_config, &handle));

    esp_cam_ctlr_evt_cbs_t cbs = {
        .on_get_new_trans = next_buffer,
        .on_trans_finished = on_trans_finished,
        .on_error = on_error,
    };

    capture_t capture = {
        .available = xQueueCreate(FRAME_BUFFERS, sizeof(void *)),
        .frames = xQueueCreate(FRAME_BUFFERS, sizeof(void *)),
    };
    ESP_ERROR_CHECK(capture.available && capture.frames ? ESP_OK : ESP_ERR_NO_MEM);
    void *buffers[FRAME_BUFFERS + 1];
    for (int i = 0; i <= FRAME_BUFFERS; i++)
    {
        buffers[i] = heap_caps_calloc(1, BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_CACHE_ALIGNED);
        ESP_ERROR_CHECK(buffers[i] ? ESP_OK : ESP_ERR_NO_MEM);
        if (i < FRAME_BUFFERS)
        {
            xQueueSend(capture.available, &buffers[i], 0);
        }
    }
    capture.discard = buffers[FRAME_BUFFERS];
    ESP_ERROR_CHECK(esp_cam_ctlr_register_event_callbacks(handle, &cbs, &capture));

    isp_proc_handle_t isp_handle = NULL;
    esp_isp_processor_cfg_t isp_config = {
        .clk_hz = 120 * 1000 * 1000,
        .input_data_source = ISP_INPUT_DATA_SOURCE_CSI,
        .input_data_color_type = ISP_COLOR_RAW10,
        .output_data_color_type = ISP_COLOR_YUV420,
        .yuv_range = ISP_COLOR_RANGE_LIMIT,
        .yuv_std = ISP_YUV_CONV_STD_BT601,
        .bayer_order = COLOR_RAW_ELEMENT_ORDER_GBRG,
        .has_line_start_packet = format->mipi_info.line_sync_en,
        .has_line_end_packet = format->mipi_info.line_sync_en,
        .h_res = SENSOR_WIDTH,
        .v_res = SENSOR_HEIGHT,
    };
    ESP_ERROR_CHECK(esp_isp_new_processor(&isp_config, &isp_handle));
    ESP_ERROR_CHECK(esp_isp_enable(isp_handle));

    bool serving = stream_start(&capture) == ESP_OK;

    // Start the sensor only once the ISP and DMA receiver are ready.
    ESP_ERROR_CHECK(esp_cam_ctlr_enable(handle));
    ESP_ERROR_CHECK(esp_cam_ctlr_start(handle));
    sensor_set_stream(&sensor, true);

    const bool sd_ready = *(const bool *)pvParameters;
    if (sd_ready)
    {
        record_video(&capture);
        ESP_LOGI(TAG, "Recording finished, CSI errors=0x%08" PRIx32, s_csi_error_flags);
    }
    // Keep the capture state alive for HTTP after the SD recording ends.
    if (serving) vTaskSuspend(NULL);

    sensor_set_stream(&sensor, false);
    ESP_ERROR_CHECK(esp_cam_ctlr_stop(handle));
    ESP_ERROR_CHECK(esp_cam_ctlr_disable(handle));
    ESP_ERROR_CHECK(esp_cam_ctlr_del(handle));
    ESP_ERROR_CHECK(esp_isp_disable(isp_handle));
    ESP_ERROR_CHECK(esp_isp_del_processor(isp_handle));
    sensor_deinit(&sensor);
    ESP_ERROR_CHECK(esp_ldo_release_channel(mipi_phy_ldo));
    vQueueDelete(capture.frames);
    vQueueDelete(capture.available);
    for (int i = 0; i <= FRAME_BUFFERS; i++)
    {
        free(buffers[i]);
    }
    ESP_LOGI(TAG, "Camera stopped, CSI errors=0x%08" PRIx32, s_csi_error_flags);

    vTaskDelete(NULL);
}
