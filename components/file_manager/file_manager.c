#include <string.h>
#include <stdio.h>

#include "file_manager.h"

static char s_prefix[] = DEFAULT_PREFIX;

char* get_sd_mount_path()
{
    return SD_MOUNT_PATH;
}

bool get_current_csv_file_full_path(char *path, size_t path_size)
{
    int written = snprintf(path, path_size, "%s%s%s",
                           SD_MOUNT_PATH, s_prefix, CSV_EXTENSION);

    return written >= 0 && (size_t)written < path_size;
}

void set_current_file_prefix(char* prefix)
{
    strncpy(s_prefix, prefix, sizeof(s_prefix));
}
