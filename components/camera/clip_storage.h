#pragma once

#include <stdint.h>
#include "file_manager.h"

// The increasing number orders recordings even when the GPS clock is unavailable.
typedef struct
{
    char path[VIDEO_PATH_SIZE];
    uint32_t number;
    uint64_t budget;
} clip_storage_t;

int clip_open(clip_storage_t *sd);
bool clip_reserve(clip_storage_t *sd, uint32_t bytes);
bool clip_reclaim(void *ctx);
