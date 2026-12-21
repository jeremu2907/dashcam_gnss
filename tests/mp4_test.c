// cc -Icomponents/camera tests/mp4_test.c components/camera/mp4.c -o /tmp/mp4-test && /tmp/mp4-test
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "mp4.h"

static uint32_t read32(int fd, off_t offset)
{
    uint8_t b[4];
    assert(pread(fd, b, sizeof(b), offset) == sizeof(b));
    return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
}

static void check_type(int fd, off_t offset, const char *type)
{
    char actual[4];
    assert(pread(fd, actual, 4, offset + 4) == 4);
    assert(!memcmp(actual, type, 4));
}

// Walk the visible boxes as a reader would, including while more data is appended.
static off_t check_index(int fd, uint32_t frames)
{
    check_type(fd, 0, "ftyp");
    off_t selector = read32(fd, 0);
    check_type(fd, selector, "free");
    off_t index = selector + read32(fd, selector);
    check_type(fd, index, "moov");
    check_type(fd, index + 8, "mvhd");
    assert(read32(fd, index + 28) == frames);
    off_t padding = index + read32(fd, index);
    check_type(fd, padding, "free");
    off_t media = padding + read32(fd, padding);
    check_type(fd, media, "mdat");
    assert(read32(fd, media) == 0); // media extends to EOF
    assert(read32(fd, media + 8) == 3);
    return index;
}

int main(void)
{
    char path[] = "/tmp/dashcam-test-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0 && !mp4_is_recording(path));
    uint32_t samples[64];
    mp4_t m;
    off_t last_index = -1;
    for (int clip = 0; clip < 2; clip++)
    {
        assert(mp4_begin(&m, fd, samples, 64, NULL, NULL));
        assert(mp4_is_recording(path));
        uint8_t p[] = {0,0,0,1, 0x41,1,2};
        assert(!mp4_frame(&m, p, sizeof(p))); // must start with a keyframe
        uint8_t idr[] = {0,0,0,1, 0x67,66,0,30,2,3, 0,0,0,1, 0x68,1, 0,0,0,1, 0x65,1,2};
        assert(mp4_frame(&m, idr, sizeof(idr)));
        for (int i = 1; i <= 32; i++)
        {
            if (i > 1)
            {
                uint8_t frame[] = {0,0,0,1, 0x41,1,2};
                assert(mp4_frame(&m, frame, sizeof(frame)));
                assert(check_index(fd, i - 1) == last_index);
            }
            off_t end = lseek(fd, 0, SEEK_CUR);
            assert(mp4_save(&m, 1296, 972, i) == end);
            assert(lseek(fd, 0, SEEK_CUR) == end);
            off_t index = check_index(fd, i);
            assert(index != last_index);
            last_index = index;
        }
        assert(!ftruncate(fd, 0) && lseek(fd, 0, SEEK_SET) == 0);
    }
    close(fd);
    unlink(path);
    puts("MP4 index switching, append position and clip restart passed");
}
