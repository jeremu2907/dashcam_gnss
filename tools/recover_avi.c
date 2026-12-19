// Recover finalized H.264 AVIs from the previous dashcam firmware without transcoding.
// cc -O2 -Icomponents/camera tools/recover_avi.c components/camera/mp4.c -o build/recover_avi
// build/recover_avi recording.avi recovered.mp4
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mp4.h"

static uint32_t le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

int main(int argc, char **argv)
{
    if (argc != 3)
    {
        fprintf(stderr, "Usage: %s input.avi output.mp4\n", argv[0]);
        return 1;
    }
    FILE *in = fopen(argv[1], "rb");
    if (!in)
    {
        perror(argv[1]);
        return 1;
    }
    uint8_t header[224];
    if (fread(header, 1, sizeof(header), in) != sizeof(header) ||
        memcmp(header, "RIFF", 4) || memcmp(header + 8, "AVI ", 4) ||
        memcmp(header + 112, "H264", 4) || memcmp(header + 220, "movi", 4))
    {
        fprintf(stderr, "Expected a dashcam H.264 AVI with a complete header.\n");
        return 1;
    }
    uint32_t count = le32(header + 48), seconds = le32(header + 128);
    uint32_t width = le32(header + 64), height = le32(header + 68);
    if (!count || count > 100000 || !seconds || count != le32(header + 132) ||
        !width || width > 65535 || !height || height > 65535)
    {
        fprintf(stderr, "Missing or invalid recording metadata.\n");
        return 1;
    }
    int fd = open(argv[2], O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
    {
        perror(argv[2]);
        return 1;
    }
    mp4_t m = {0};
    uint32_t *samples = calloc(count, sizeof(*samples));
    uint8_t *data = malloc(1024 * 1024);
    bool ok = data && mp4_begin(&m, fd, samples, count);
    while (ok && m.count < count)
    {
        uint8_t chunk[8];
        ok = fread(chunk, 1, 8, in) == 8 && !memcmp(chunk, "00dc", 4);
        if (!ok) break;
        uint32_t size = le32(chunk + 4);
        ok = size <= 1024 * 1024 && fread(data, 1, size, in) == size &&
             (!(size & 1) || getc(in) != EOF) && mp4_frame(&m, data, size);
    }
    ok = ok && mp4_finish(&m, width, height, seconds) && fsync(fd) == 0;
    if (close(fd) != 0) ok = false;
    free(samples);
    free(data);
    fclose(in);
    if (!ok)
    {
        fprintf(stderr, "Failed after %u frames. Output is incomplete.\n", m.count);
        return 1;
    }
    printf("Converted %u frames at %ux%u, %u seconds.\n", count, width, height, seconds);
    return 0;
}
