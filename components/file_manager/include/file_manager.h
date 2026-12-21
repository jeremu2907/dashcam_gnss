#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SD_MOUNT_PATH "/sdcard"
#define CSV_EXTENSION ".csv"
#define VIDEO_EXTENSION ".mp4"
#define RECORDING_SECONDS (3 * 60)
#define DEFAULT_PREFIX "/yymmdd_sssss"
#define DEFAULT_PREFIX_LEN sizeof(DEFAULT_PREFIX)

#define CSV_PATH_SIZE \
    (sizeof(SD_MOUNT_PATH) + sizeof(DEFAULT_PREFIX) + sizeof(CSV_EXTENSION) - 2)
#define VIDEO_PATH_SIZE \
    sizeof(SD_MOUNT_PATH "/DC00000000_000000_00000" VIDEO_EXTENSION)

char* get_sd_mount_path();

bool get_current_csv_file_full_path(char *path, size_t path_size);

bool make_video_path(char *path, size_t path_size, uint32_t number);

void set_current_file_prefix(char* prefix);

void task_file_manager(void* pvParameter);
