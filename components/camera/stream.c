#include "video.h"
#include "gps_overlay.h"
#include <stdio.h>
#include <stdlib.h>
#include "driver/jpeg_encode.h"
#include "esp_check.h"
#include "esp_http_server.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

// Change this passphrase and reflash to update the dashcam hotspot.
#define DASHCAM_WIFI_PASSWORD "saminamina"
_Static_assert(sizeof(DASHCAM_WIFI_PASSWORD) >= 9 && sizeof(DASHCAM_WIFI_PASSWORD) <= 64,
               "WPA2 passphrase must be 8 to 63 bytes");

#define TAG "stream"
#define WIDTH 640
#define HEIGHT 480
#define RAW_SIZE (WIDTH * HEIGHT * 2)

static esp_err_t start_wifi(void)
{
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "NVS init");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "Network init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "Event loop");
    if (!esp_netif_create_default_wifi_ap()) return ESP_ERR_NO_MEM;

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "Wi-Fi init");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "Wi-Fi storage");
    wifi_config_t cfg = {
        .ap = {
            .ssid = "GNSS-Dashcam",
            .password = DASHCAM_WIFI_PASSWORD,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .channel = 6,
            .max_connection = 4,
        },
    };

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "AP mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &cfg), TAG, "AP settings");
    return esp_wifi_start();
}

static esp_err_t index_page(httpd_req_t *req)
{
    static const char page[] =
        "<!doctype html><html lang=en><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>GNSS Dashcam</title>"
        "<style>body{margin:0;background:#000;color:white}img{display:block;width:100%;height:100dvh;object-fit:contain}</style>"
        "<img src=/stream alt='Connecting to camera' onerror='setTimeout(()=>this.src=this.src,1500)'></html>";
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, sizeof(page) - 1);
}

// P4 revision 1 cannot encode JPEG directly from packed UYY/VYY.
// Sample the entire sensor window and repack pairs as UYVY for the JPEG engine.
static void downsample(const uint8_t *src, uint8_t *dst)
{
    const int stride = SENSOR_WIDTH * 3 / 2;
    for (int y = 0; y < HEIGHT; y++)
    {
        int pair = (2 * y + 1) * (SENSOR_HEIGHT / 2) / (2 * HEIGHT);
        const uint8_t *line = src + pair * 2 * stride;
        for (int x = 0; x < WIDTH; x += 2)
        {
            int col = (x + 1) * (SENSOR_WIDTH / 2) / WIDTH - 1;
            const uint8_t *p = line + 3 * col;
            dst[0] = p[0];
            dst[1] = (p[1] + p[2] + 1) / 2;
            dst[2] = p[stride];
            dst[3] = (p[4] + p[5] + 1) / 2;
            dst += 4;
        }
    }
}

static esp_err_t mjpeg(httpd_req_t *req)
{
    capture_t *c = req->user_ctx;
    const jpeg_encode_engine_cfg_t engine = {.timeout_ms = 500};
    const jpeg_encode_cfg_t config = {
        .width = WIDTH, .height = HEIGHT, .image_quality = 78,
        .src_type = JPEG_ENCODE_IN_FORMAT_YUV422, .sub_sample = JPEG_DOWN_SAMPLING_YUV422,
    };
    jpeg_encoder_handle_t encoder = NULL;
    esp_err_t err = jpeg_new_encoder_engine(&engine, &encoder);
    if (err != ESP_OK) return httpd_resp_send_500(req);
    size_t raw_size, capacity;
    jpeg_encode_memory_alloc_cfg_t mem = {.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER};
    uint8_t *raw = jpeg_alloc_encoder_mem(RAW_SIZE, &mem, &raw_size);
    mem.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER;
    uint8_t *jpg = jpeg_alloc_encoder_mem(RAW_SIZE, &mem, &capacity);
    if (!raw || !jpg)
    {
        err = httpd_resp_send_500(req);
        goto done;
    }

    httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=frame");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    ESP_LOGI(TAG, "Viewer connected");
    while (true)
    {
        TickType_t start = xTaskGetTickCount();
        uint8_t *frame;
        atomic_store(&c->stream_requested, true);
        if (!xQueueReceive(c->stream, &frame, pdMS_TO_TICKS(1500)))
        {
            atomic_store(&c->stream_requested, false);
            err = ESP_ERR_TIMEOUT;
            break;
        }
        gps_overlay(frame, SENSOR_WIDTH, SENSOR_HEIGHT);
        downsample(frame, raw);
        xQueueSend(c->available, &frame, portMAX_DELAY);
        uint32_t size = 0;
        err = jpeg_encoder_process(encoder, &config, raw, raw_size, jpg, capacity, &size);
        if (err != ESP_OK) break;
        if (!size)
        {
            err = ESP_FAIL;
            break;
        }

        char header[96];
        int n = snprintf(header, sizeof(header),
                         "\r\n--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %lu\r\n\r\n", (unsigned long)size);
        err = httpd_resp_send_chunk(req, header, n);
        if (err == ESP_OK) err = httpd_resp_send_chunk(req, (const char *)jpg, size);
        if (err != ESP_OK) break;
        // Limit the share of frames used by a viewer while the card is recording.
        if (atomic_load(&c->recording)) xTaskDelayUntil(&start, pdMS_TO_TICKS(100));
    }
    ESP_LOGI(TAG, "Viewer disconnected");
done:
    free(raw);
    free(jpg);
    jpeg_del_encoder_engine(encoder);
    return err;
}

esp_err_t stream_start(capture_t *capture)
{
    ESP_RETURN_ON_ERROR(start_wifi(), TAG, "Wi-Fi unavailable");
    capture->stream = xQueueCreate(1, sizeof(void *));
    if (!capture->stream) return ESP_ERR_NO_MEM;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.task_priority = 3;
    cfg.send_wait_timeout = 2;
    cfg.lru_purge_enable = true;
    httpd_handle_t server = NULL;
    const httpd_uri_t index = {.uri = "/", .method = HTTP_GET, .handler = index_page};
    const httpd_uri_t video = {.uri = "/stream", .method = HTTP_GET, .handler = mjpeg, .user_ctx = capture};
    esp_err_t err = httpd_start(&server, &cfg);
    if (err == ESP_OK) err = httpd_register_uri_handler(server, &index);
    if (err == ESP_OK) err = httpd_register_uri_handler(server, &video);
    if (err != ESP_OK)
    {
        if (server) httpd_stop(server);
        vQueueDelete(capture->stream);
        capture->stream = NULL;
        ESP_LOGE(TAG, "HTTP server failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "GNSS-Dashcam ready at http://192.168.4.1/");
    return ESP_OK;
}
