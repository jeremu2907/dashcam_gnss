#pragma once

#include <stdbool.h>
#include <stdint.h>

// One single-slice, no-B-frame H.264 stream from the ESP32-P4 encoder.
typedef struct
{
    int fd;
    bool (*reclaim)(void *ctx);
    void *ctx;
    uint32_t slot_size, media_offset;
    bool second_slot;
    uint32_t *samples; // Caller-owned, one entry per frame
    uint32_t capacity, count, bytes;
    uint8_t sps[128], pps[128];
    uint16_t sps_len, pps_len;
} mp4_t;

bool mp4_is_recording(const char *path);
bool mp4_begin(mp4_t *mp4, int fd, uint32_t *samples, uint32_t capacity,
               bool (*reclaim)(void *), void *ctx);
// Replaces the slice's Annex B start code in place with an MP4 length.
bool mp4_frame(mp4_t *mp4, uint8_t *packet, uint32_t size);
// Publish the sample index and resume appending. Returns file size or zero on failure.
uint32_t mp4_save(mp4_t *mp4, uint16_t width, uint16_t height, uint32_t seconds);
