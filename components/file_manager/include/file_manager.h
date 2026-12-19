#pragma once

#include <stdbool.h>
#include <stddef.h>

#define SD_MOUNT_PATH "/sdcard"
#define CSV_EXTENSION ".csv"
#define VIDEO_EXTENSION ".mp4"
#define RECORDING_SECONDS (3 * 60)
#define DEFAULT_PREFIX "/yymmdd_sssss"
#define DEFAULT_PREFIX_LEN sizeof(DEFAULT_PREFIX)

#define CSV_PATH_SIZE \
    (sizeof(SD_MOUNT_PATH) + sizeof(DEFAULT_PREFIX) + sizeof(CSV_EXTENSION) - 2)
#define VIDEO_PATH_SIZE \
    (sizeof(SD_MOUNT_PATH) + sizeof(DEFAULT_PREFIX) + sizeof(VIDEO_EXTENSION) - 2)

char* get_sd_mount_path();

bool get_current_csv_file_full_path(char *path, size_t path_size);

bool get_current_video_file_full_path(char *path, size_t path_size);

void set_current_file_prefix(char* prefix);

void task_file_manager(void* pvParameter);
