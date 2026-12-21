#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef SD_MOUNT_PATH
#define SD_MOUNT_PATH "/sdcard"
#endif
#define VIDEO_EXTENSION ".mp4"
#define GPS_STAMP_LEN 12 // YYMMDD_SSSSS
#define GPS_LOG_NAME_SIZE sizeof("YYMMDD_SSSSS.csv")
#define RECORDING_SECONDS 180
#define VIDEO_PATH_SIZE sizeof(SD_MOUNT_PATH "/DC00000000_000000_00000" VIDEO_EXTENSION)

bool make_video_path(char *path, size_t size, uint32_t number);
// Only removes an inactive, verified dashcam CSV in the SD root.
bool remove_gps_log(const char *name);
