#pragma once

#define SD_MOUNT_PATH "/sdcard"
#define CSV_EXTENSION ".csv"
#define DEFAULT_PREFIX "/yymmdd_sssss"
#define DEFAULT_PREFIX_LEN sizeof(DEFAULT_PREFIX)

#define CSV_PATH_SIZE \
    (sizeof(SD_MOUNT_PATH) + sizeof(DEFAULT_PREFIX) + sizeof(CSV_EXTENSION) - 2)

char* get_sd_mount_path();

bool get_current_csv_file_full_path(char *path, size_t path_size);

void set_current_file_prefix(char* prefix);

void task_file_manager(void* pvParameter);
