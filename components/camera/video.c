#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_h264_enc_single_hw.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "camera.h"
#include "clip_storage.h"
#include "video.h"
#include "gps_overlay.h"
#include "mp4.h"

#define TAG "video"
#define BITRATE 14000000
#define MAX_FRAMES ((SENSOR_FPS + 2) * RECORDING_SECONDS)
#define INDEX_INTERVAL_SECONDS 10
#define PACKETS 8
#define PACKET_SIZE (768 * 1024)

typedef struct
{
    uint8_t *data;
    uint32_t size;
    int64_t time_us;
    bool first;
} packet_t;

typedef struct
{
    QueueHandle_t free, ready;
    SemaphoreHandle_t done;
    uint32_t *samples;
} writer_t;

typedef struct
{
    mp4_t mp4;
    clip_storage_t sd;
    int64_t start_us;
    uint32_t next_save;
} clip_t;

static bool finish_clip(clip_t *clip, int64_t end_us)
{
    mp4_t *m = &clip->mp4;
    if (m->fd < 0) return true;
    uint32_t seconds = (end_us - clip->start_us + 500000) / 1000000;
    if (!seconds) seconds = 1;
    uint32_t size = mp4_save(m, SENSOR_WIDTH, SENSOR_HEIGHT, seconds);
    int result = close(m->fd);
    m->fd = -1;
    struct stat st;
    if (result || !size || stat(clip->sd.path, &st) || st.st_size != size)
    {
        ESP_LOGE(TAG, "Incomplete video %s after %" PRIu32 " frames", clip->sd.path, m->count);
        return false;
    }
    ESP_LOGI(TAG, "Saved %s (%" PRIu32 " bytes, %" PRIu32 " frames, %.2f fps)",
             clip->sd.path, size, m->count, (double)m->count / seconds);
    return true;
}

static bool start_clip(clip_t *clip, uint32_t *samples, int64_t now)
{
    if (!finish_clip(clip, now)) return false;

    int fd = clip_open(&clip->sd);
    if (fd < 0)
    {
        ESP_LOGE(TAG, "Could not create %s, errno=%d", clip->sd.path, errno);
        return false;
    }
    if (!mp4_begin(&clip->mp4, fd, samples, MAX_FRAMES, clip_reclaim, &clip->sd))
    {
        ESP_LOGE(TAG, "Could not start %s, errno=%d", clip->sd.path, errno);
        close(fd);
        clip->mp4.fd = -1;
        return false;
    }
    clip->start_us = now;
    clip->next_save = 1; // Publish the first playable index after one second.
    ESP_LOGI(TAG, "Recording %s", clip->sd.path);
    return true;
}

static bool write_packet(clip_t *clip, uint32_t *samples, const packet_t *packet)
{
    if (packet->first && !start_clip(clip, samples, packet->time_us)) return false;
    if (!clip_reserve(&clip->sd, packet->size))
    {
        ESP_LOGW(TAG, "SD card nearly full, saving the last clip");
        finish_clip(clip, packet->time_us);
        return false;
    }
    if (!mp4_frame(&clip->mp4, packet->data, packet->size))
    {
        ESP_LOGE(TAG, "MP4 write failed for %s at frame %" PRIu32 " (%" PRIu32 " bytes, errno=%d)",
                 clip->sd.path, clip->mp4.count, packet->size, errno);
        return false;
    }
    uint32_t seconds = (packet->time_us - clip->start_us) / 1000000;
    if (seconds < clip->next_save) return true;
    if (!mp4_save(&clip->mp4, SENSOR_WIDTH, SENSOR_HEIGHT, seconds))
    {
        ESP_LOGE(TAG, "Could not save index for %s, errno=%d", clip->sd.path, errno);
        return false;
    }
    clip->next_save = (seconds / INDEX_INTERVAL_SECONDS + 1) * INDEX_INTERVAL_SECONDS;
    return true;
}

// Capture can be running before the SD card accepts the first frame.
static atomic_bool s_recording;

bool camera_is_recording(void)
{
    return atomic_load(&s_recording);
}

// The writer owns the MP4 file. Capture can queue the next clip during fsync.
static void write_video(void *arg)
{
    writer_t *w = arg;
    clip_t clip = {.mp4.fd = -1};
    packet_t packet = {0};
    // A NULL buffer tells capture to stop. Drain queued packets until it acknowledges.
    bool ok = true;
    while (xQueueReceive(w->ready, &packet, portMAX_DELAY) && packet.data)
    {
        if (ok)
        {
            ok = write_packet(&clip, w->samples, &packet);
            if (packet.first || !ok) atomic_store(&s_recording, ok);
        }
        uint8_t *data = ok ? packet.data : NULL;
        xQueueSend(w->free, &data, portMAX_DELAY);
    }
    atomic_store(&s_recording, false);
    if (ok) finish_clip(&clip, packet.time_us);
    else if (clip.mp4.fd >= 0) close(clip.mp4.fd);
    xSemaphoreGive(w->done);
    vTaskDelete(NULL);
}

static void encode_frames(capture_t *capture, writer_t *writer, esp_h264_enc_handle_t encoder,
                          esp_h264_enc_param_hw_handle_t params)
{
    atomic_store(&capture->recording, true);
    ESP_LOGI(TAG, "Continuous H.264 recording at %dx%d, %d seconds per clip",
             SENSOR_WIDTH, SENSOR_HEIGHT, RECORDING_SECONDS);
    int64_t start = 0;
    uint32_t encoded = 0, next_log = 10;
    while (true)
    {
        esp_h264_enc_in_frame_t in = {.raw_data.len = BUFFER_SIZE};
        esp_h264_enc_out_frame_t out = {.raw_data.len = PACKET_SIZE};
        if (!xQueueReceive(writer->free, &out.raw_data.buffer, portMAX_DELAY) ||
            !out.raw_data.buffer || !xQueueReceive(capture->frames, &in.raw_data.buffer, portMAX_DELAY))
        {
            ESP_LOGE(TAG, "SD writer stopped");
            break;
        }
        int64_t now = esp_timer_get_time();
        if (encoded >= MAX_FRAMES || now - start >= RECORDING_SECONDS * 1000000LL)
        {
            encoded = 0;
            next_log = 10;
        }
        // Each MP4 must start with fresh SPS/PPS and an independently decodable IDR.
        bool first = encoded == 0;
        if (first) start = now;
        gps_overlay(in.raw_data.buffer, SENSOR_WIDTH, SENSOR_HEIGHT);
        esp_h264_err_t ret = first ? esp_h264_enc_force_idr(&params->base) : ESP_H264_ERR_OK;
        if (ret == ESP_H264_ERR_OK) ret = esp_h264_enc_process(encoder, &in, &out);
        xQueueSend(capture->available, &in.raw_data.buffer, 0);
        if (ret != ESP_H264_ERR_OK || !out.length || (first && out.frame_type != ESP_H264_FRAME_TYPE_IDR))
        {
            // The encoder resets to an IDR after an error. Retry on the next frame.
            ESP_LOGE(TAG, "H.264 encode failed (%d)", ret);
            xQueueSend(writer->free, &out.raw_data.buffer, portMAX_DELAY);
            continue;
        }
        packet_t packet = {.data = out.raw_data.buffer, .size = out.length, .time_us = now, .first = first};
        xQueueSend(writer->ready, &packet, portMAX_DELAY);
        encoded++;
        int64_t elapsed = now - start;
        if (elapsed >= next_log * 1000000LL)
        {
            ESP_LOGI(TAG, "%" PRIu32 " frames, %.2f fps", encoded, encoded * 1e6 / elapsed);
            next_log += 30;
        }
    }

    atomic_store(&capture->recording, false);
}

void record_video(capture_t *capture)
{
    const esp_h264_enc_cfg_hw_t config = {
        .pic_type = ESP_H264_RAW_FMT_O_UYY_E_VYY,
        .res = {.width = SENSOR_WIDTH, .height = SENSOR_HEIGHT},
        .fps = SENSOR_FPS, .gop = SENSOR_FPS,
        .rc = {.bitrate = BITRATE, .qp_min = 12, .qp_max = 40},
    };
    esp_h264_enc_handle_t encoder = NULL;
    esp_h264_enc_param_hw_handle_t params = NULL;
    writer_t writer = {
        .free = xQueueCreate(PACKETS, sizeof(uint8_t *)),
        .ready = xQueueCreate(PACKETS, sizeof(packet_t)),
        .done = xSemaphoreCreateBinary(),
        .samples = heap_caps_malloc(MAX_FRAMES * sizeof(uint32_t), MALLOC_CAP_SPIRAM),
    };
    uint8_t *packets = heap_caps_malloc(PACKETS * PACKET_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_CACHE_ALIGNED);
    bool opened = false;
    if (!packets || !writer.samples || !writer.free || !writer.ready || !writer.done ||
        esp_h264_enc_hw_new(&config, &encoder) != ESP_H264_ERR_OK ||
        esp_h264_enc_hw_get_param_hd(encoder, &params) != ESP_H264_ERR_OK ||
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
    if (xTaskCreate(write_video, "mp4", 6144, &writer, 2, NULL) != pdPASS)
    {
        ESP_LOGE(TAG, "Could not start MP4 writer");
        goto cleanup;
    }

    encode_frames(capture, &writer, encoder, params);
    packet_t stop = {.time_us = esp_timer_get_time()};
    xQueueSend(writer.ready, &stop, portMAX_DELAY);
    xSemaphoreTake(writer.done, portMAX_DELAY);
cleanup:
    if (opened) esp_h264_enc_close(encoder);
    if (encoder) esp_h264_enc_del(encoder);
    if (writer.free) vQueueDelete(writer.free);
    if (writer.ready) vQueueDelete(writer.ready);
    if (writer.done) vSemaphoreDelete(writer.done);
    free(writer.samples);
    free(packets);
}
