// cc tests/mp4_write_test.c -o /tmp/mp4-write-test && /tmp/mp4-write-test
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

static int fault, partial, attempts;

static ssize_t test_write(int fd, const void *data, size_t size)
{
    if (partial)
    {
        partial = 0;
        return write(fd, data, 2);
    }
    if (!fault) return write(fd, data, size);
    errno = fault;
    return -1;
}

#define write test_write
#include "../components/camera/mp4.c"
#undef write

static bool reclaim(void *ctx)
{
    attempts++;
    if (*(bool *)ctx) fault = 0;
    return true;
}

int main(void)
{
    FILE *file = tmpfile();
    assert(file);
    int fd = fileno(file);
    mp4_t m;
    uint32_t samples[10];
    bool space_freed = true;
    assert(mp4_begin(&m, fd, samples, 10, reclaim, &space_freed));
    uint8_t idr[] = {0,0,0,1, 0x67,66,0,30,2,3, 0,0,0,1, 0x68,1, 0,0,0,1, 0x65,1,2};
    uint8_t expected[] = {0,0,0,3, 0x65,1,2}, actual[sizeof(expected)];
    off_t start = lseek(fd, 0, SEEK_CUR);
    partial = 1;
    fault = ENOSPC;
    assert(mp4_frame(&m, idr, sizeof(idr)) && attempts == 1);
    assert(m.count == 1 && m.bytes == sizeof(expected));
    assert(lseek(fd, 0, SEEK_CUR) == start + (off_t)sizeof(expected));
    assert(pread(fd, actual, sizeof(actual), start) == sizeof(actual));
    assert(!memcmp(actual, expected, sizeof(actual)));
    assert(mp4_save(&m, 1296, 972, 1));

    attempts = 0;
    fault = EIO;
    uint8_t frame[] = {0,0,0,1, 0x41,1,2};
    assert(!mp4_frame(&m, frame, sizeof(frame)) && errno == EIO && !attempts);
    assert(!mp4_frame(&m, frame, 2) && errno == EINVAL && !attempts);
    fault = ENOSPC;
    space_freed = false;
    uint8_t next[] = {0,0,0,1, 0x41,1,2};
    assert(!mp4_frame(&m, next, sizeof(next)) && errno == ENOSPC);
    assert(attempts == 1 && m.count == 1 && m.bytes == sizeof(expected));
    fclose(file);
    puts("Partial write recovery, retry limit and error classification passed");
}
