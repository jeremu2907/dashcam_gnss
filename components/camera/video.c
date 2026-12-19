#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_h264_enc_single_hw.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "file_manager.h"
#include "video.h"
#include "mp4.h"

#define TAG "video"
#define BITRATE 14000000
#define MAX_FRAMES ((SENSOR_FPS + 2) * RECORDING_SECONDS)
#define PACKETS 8
#define PACKET_SIZE (768 * 1024)

static int open_video(char path[VIDEO_PATH_SIZE])
{
    for (int i = 0; i < 50; i++)
    {
        if (get_current_video_file_full_path(path, VIDEO_PATH_SIZE))
        {
            int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
            if (fd >= 0 || errno != EEXIST)
            {
                return fd;
            }
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    ESP_LOGW(TAG, "No unique GPS timestamp, using a numbered video");
    for (int i = 1; i <= 99999; i++)
    {
        snprintf(path, VIDEO_PATH_SIZE, "%s/000000_%05d" VIDEO_EXTENSION, get_sd_mount_path(), i);
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd >= 0 || errno != EEXIST)
        {
            return fd;
        }
    }
    return -1;
}

// Keep SD latency off the capture path. Each encoded buffer belongs to either
// the encoder, the writer, or the free queue until the writer drains on stop.
typedef struct
{
    mp4_t mp4;
    QueueHandle_t free, ready;
    SemaphoreHandle_t done;
    bool failed;
} writer_t;

static void write_video(void *arg)
{
    writer_t *w = arg;
    esp_h264_enc_out_frame_t packet;
    while (xQueueReceive(w->ready, &packet, portMAX_DELAY) && packet.length)
    {
        uint8_t *data = packet.raw_data.buffer;
        if (!w->failed && !mp4_frame(&w->mp4, data, packet.length))
        {
            ESP_LOGE(TAG, "MP4 write failed at frame %" PRIu32, w->mp4.count);
            w->failed = true;
        }
        if (w->failed) data = NULL;
        xQueueSend(w->free, &data, portMAX_DELAY);
    }
    xSemaphoreGive(w->done);
    vTaskDelete(NULL);
}

void record_video(capture_t *capture)
{
    char path[VIDEO_PATH_SIZE];
    int fd = open_video(path);
    if (fd < 0)
    {
        ESP_LOGE(TAG, "Could not create %s, errno=%d", path, errno);
        return;
    }

    const esp_h264_enc_cfg_hw_t config = {
        .pic_type = ESP_H264_RAW_FMT_O_UYY_E_VYY,
        .res = {.width = SENSOR_WIDTH, .height = SENSOR_HEIGHT},
        .fps = SENSOR_FPS, .gop = SENSOR_FPS,
        .rc = {.bitrate = BITRATE, .qp_min = 12, .qp_max = 40},
    };
    esp_h264_enc_handle_t encoder = NULL;
    writer_t writer = {
        .free = xQueueCreate(PACKETS, sizeof(uint8_t *)),
        .ready = xQueueCreate(PACKETS, sizeof(esp_h264_enc_out_frame_t)),
        .done = xSemaphoreCreateBinary(),
    };
    uint32_t *samples = heap_caps_malloc(MAX_FRAMES * sizeof(*samples), MALLOC_CAP_SPIRAM);
    uint8_t *packets = heap_caps_malloc(PACKETS * PACKET_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_CACHE_ALIGNED);
    uint32_t file_size = 0;
    bool opened = false;
    if (!packets || !samples || !writer.free || !writer.ready || !writer.done ||
        esp_h264_enc_hw_new(&config, &encoder) != ESP_H264_ERR_OK ||
        esp_h264_enc_open(encoder) != ESP_H264_ERR_OK)
    {
        ESP_LOGE(TAG, "H.264 setup failed");
        goto cleanup;
    }
    opened = true;
    for (int i = 0; i < PACKETS; i++)
    {
        uint8_t *data = packets + i * PACKET_SIZE;
        xQueueSend(writer.free, &data, 0);
    }
    if (!mp4_begin(&writer.mp4, fd, samples, MAX_FRAMES) ||
        xTaskCreate(write_video, "mp4", 6144, &writer, 2, NULL) != pdPASS)
    {
        goto cleanup;
    }

    // Discard frames queued while waiting for GPS and opening the file.
    uint8_t *buffer;
    while (xQueueReceive(capture->frames, &buffer, 0))
    {
        xQueueSend(capture->available, &buffer, 0);
    }
    ESP_LOGI(TAG, "Recording %s at %dx%d H.264, target %d fps, %d bps",
             path, SENSOR_WIDTH, SENSOR_HEIGHT, SENSOR_FPS, BITRATE);
    const uint32_t initial_drops = capture->dropped;
    int64_t start = esp_timer_get_time();
    uint32_t encoded = 0, next_log = 10;
    const int64_t end = start + RECORDING_SECONDS * 1000000LL;
    while (esp_timer_get_time() < end)
    {
        esp_h264_enc_in_frame_t in = {.raw_data.len = BUFFER_SIZE};
        esp_h264_enc_out_frame_t out = {.raw_data.len = PACKET_SIZE};
        if (encoded >= MAX_FRAMES || !xQueueReceive(writer.free, &out.raw_data.buffer, pdMS_TO_TICKS(2000)) ||
            !out.raw_data.buffer || !xQueueReceive(capture->frames, &in.raw_data.buffer, pdMS_TO_TICKS(2000)))
        {
            ESP_LOGE(TAG, "Frame limit or camera/SD timeout");
            break;
        }
        esp_h264_err_t ret = esp_h264_enc_process(encoder, &in, &out);
        xQueueSend(capture->available, &in.raw_data.buffer, 0);
        if (ret != ESP_H264_ERR_OK || !out.length)
        {
            ESP_LOGE(TAG, "H.264 encode failed (%d)", ret);
            break;
        }
        xQueueSend(writer.ready, &out, portMAX_DELAY);
        encoded++;
        int64_t elapsed = esp_timer_get_time() - start;
        if (elapsed >= next_log * 1000000LL)
        {
            ESP_LOGI(TAG, "%" PRIu32 " frames, %.2f fps", encoded, encoded * 1e6 / elapsed);
            next_log += 30;
        }
    }

    bool complete = esp_timer_get_time() >= end;
    ESP_LOGI(TAG, "Capture buffers exhausted for %" PRIu32 " frames during recording",
             capture->dropped - initial_drops);
    esp_h264_enc_out_frame_t stop = {0};
    xQueueSend(writer.ready, &stop, portMAX_DELAY);
    xSemaphoreTake(writer.done, portMAX_DELAY);
    if (complete && !writer.failed && writer.mp4.count == encoded)
    {
        file_size = mp4_finish(&writer.mp4, SENSOR_WIDTH, SENSOR_HEIGHT, RECORDING_SECONDS);
        if (fsync(fd) != 0) file_size = 0;
    }
cleanup:
    if (opened) esp_h264_enc_close(encoder);
    if (encoder) esp_h264_enc_del(encoder);
    if (writer.free) vQueueDelete(writer.free);
    if (writer.ready) vQueueDelete(writer.ready);
    if (writer.done) vSemaphoreDelete(writer.done);
    free(samples);
    free(packets);
    struct stat st;
    if (close(fd) == 0 && file_size && stat(path, &st) == 0 && st.st_size == file_size)
    {
        ESP_LOGI(TAG, "Saved %s (%ld bytes, %" PRIu32 " frames, %.2f fps)",
                 path, (long)st.st_size, writer.mp4.count, (double)writer.mp4.count / RECORDING_SECONDS);
    }
    else
    {
        ESP_LOGE(TAG, "Incomplete video %s after %" PRIu32 " frames", path, writer.mp4.count);
    }
}
