#include "mp4.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define INDEX_START 512U
#define KEYFRAME (1u << 31)
#define START_CODE "\0\0\0\1"
static const uint8_t ftyp[] = {
    0,0,0,32, 'f','t','y','p', 'i','s','o','m', 0,0,2,0,
    'i','s','o','m', 'i','s','o','2', 'a','v','c','1', 'm','p','4','1'
};

// New clips have our marker in the leading free box. Recognize older
// recordings by their exact brands, media box and first H.264 IDR slice.
bool mp4_is_recording(const char *path)
{
    uint8_t header[sizeof(ftyp) + 13];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, header, sizeof(header));
    close(fd);
    if (n != sizeof(header) || memcmp(header, ftyp, sizeof(ftyp))) return false;
    if (!memcmp(header + sizeof(ftyp) + 4, "freeGNSS1", 9)) return true;
    return !memcmp(header + sizeof(ftyp) + 4, "mdat", 4) &&
           (header[sizeof(ftyp) + 12] & 31) == 5;
}

static void put32(uint8_t *dst, uint32_t n)
{
    dst[0] = n >> 24;
    dst[1] = n >> 16;
    dst[2] = n >> 8;
    dst[3] = n;
}

static bool write_all(mp4_t *m, const uint8_t *data, size_t size)
{
    bool retried = false;
    while (size)
    {
        ssize_t n = write(m->fd, data, size);
        if (n <= 0)
        {
            int error = n == 0 ? EIO : errno;
            if (error == EINTR) continue;
            // Resume at the first unwritten byte. Replaying mp4_frame would
            // duplicate a partial write and parse a length-prefixed NAL twice.
            if (error == ENOSPC && !retried && m->reclaim && m->reclaim(m->ctx))
            {
                retried = true;
                continue;
            }
            errno = error;
            return false;
        }
        data += n;
        size -= n;
    }
    return true;
}

bool mp4_begin(mp4_t *m, int fd, uint32_t *samples, uint32_t capacity,
               bool (*reclaim)(void *), void *ctx)
{
    *m = (mp4_t){.fd = fd, .samples = samples, .capacity = capacity, .reclaim = reclaim, .ctx = ctx};
    if (!samples || !capacity || capacity > (UINT32_MAX - 4096) / 16) return false;
    // [ftyp][free][index A][index B][mdat to EOF]. The size of the leading
    // free box selects which complete index a player sees.
    m->slot_size = (1024 + 8 * capacity + 511) & ~511U;
    m->media_offset = INDEX_START + 2 * m->slot_size;
    uint8_t *header = calloc(1, m->media_offset + 8);
    if (!header) return false;
    memcpy(header, ftyp, sizeof(ftyp));
    put32(header + sizeof(ftyp), m->media_offset - sizeof(ftyp));
    memcpy(header + sizeof(ftyp) + 4, "freeGNSS1", 9);
    memcpy(header + m->media_offset + 4, "mdat", 4);
    bool ok = write_all(m, header, m->media_offset + 8);
    free(header);
    return ok;
}

// ESP H.264 emits SPS + PPS + one IDR slice, or a single P slice.
// Only scan the short parameter sets, never the entire compressed picture.
static bool parameter(uint8_t **packet, uint32_t *size, uint8_t type, uint8_t *dst, uint16_t *len)
{
    const uint8_t *p = *packet;
    if (*size < 10 || memcmp(p, START_CODE, 4) || (p[4] & 31) != type) return false;
    uint32_t end = 5;
    while (end + 4 <= *size && end <= 4 + 128 && memcmp(p + end, START_CODE, 4)) end++;
    if (end + 4 > *size || end > 4 + 128) return false;
    if (*len && (*len != end - 4 || memcmp(dst, p + 4, *len))) return false;
    *len = end - 4;
    memcpy(dst, p + 4, *len);
    *packet += end;
    *size -= end;
    return true;
}

bool mp4_frame(mp4_t *m, uint8_t *packet, uint32_t size)
{
    // Validation failures must be distinguishable from a full or failing card.
    if (m->count >= m->capacity) { errno = EOVERFLOW; return false; }
    errno = EINVAL;
    if (size < 5) return false;
    if ((packet[4] & 31) == 7 &&
        (!parameter(&packet, &size, 7, m->sps, &m->sps_len) ||
         !parameter(&packet, &size, 8, m->pps, &m->pps_len))) return false;
    if (size < 5 || memcmp(packet, START_CODE, 4) || m->sps_len < 4 || !m->pps_len) return false;
    uint8_t type = packet[4] & 31;
    if (type != 5 && (type != 1 || !m->count)) return false;
    if (size >= KEYFRAME || size > UINT32_MAX - 8 - m->bytes) return false;

    errno = 0;
    put32(packet, size - 4);
    if (!write_all(m, packet, size)) return false;
    m->samples[m->count++] = size | (type == 5 ? KEYFRAME : 0);
    m->bytes += size;
    return true;
}

// Build a complete index for the frames written so far.
typedef struct
{
    uint8_t *data;
    uint32_t pos, capacity;
    bool failed;
} boxes_t;

static void append(boxes_t *b, const void *src, uint32_t n)
{
    if (n > b->capacity - b->pos)
    {
        b->failed = true;
        return;
    }
    if (src) memcpy(b->data + b->pos, src, n);
    b->pos += n; // The buffer is zero-filled.
}

static void number(boxes_t *b, uint32_t value)
{
    uint8_t bytes[4];
    put32(bytes, value);
    append(b, bytes, 4);
}

static uint32_t box(boxes_t *b, const char *type)
{
    uint32_t start = b->pos;
    number(b, 0);
    append(b, type, 4);
    return start;
}

static void end_box(boxes_t *b, uint32_t start)
{
    if (!b->failed) put32(b->data + start, b->pos - start);
}

static void matrix(boxes_t *b)
{
    number(b, 0x10000);
    append(b, NULL, 12);
    number(b, 0x10000);
    append(b, NULL, 12);
    number(b, 0x40000000);
}

static void sample_description(boxes_t *b, const mp4_t *m, uint16_t width, uint16_t height)
{
    uint32_t stsd = box(b, "stsd");
    number(b, 0);
    number(b, 1);
    uint32_t avc1 = box(b, "avc1");
    number(b, 0);
    number(b, 1); // self-contained data reference
    append(b, NULL, 16);
    number(b, ((uint32_t)width << 16) | height);
    number(b, 72 << 16);
    number(b, 72 << 16);
    number(b, 0);
    const uint8_t frame_count[] = {0, 1};
    append(b, frame_count, 2);
    append(b, NULL, 32);
    number(b, 0x0018ffff);
    uint32_t avcc = box(b, "avcC");
    const uint8_t config[] = {1, m->sps[1], m->sps[2], m->sps[3], 0xff, 0xe1,
                              0, (uint8_t)m->sps_len};
    append(b, config, sizeof(config));
    append(b, m->sps, m->sps_len);
    const uint8_t pps[] = {1, 0, (uint8_t)m->pps_len};
    append(b, pps, sizeof(pps));
    append(b, m->pps, m->pps_len);
    end_box(b, avcc);
    end_box(b, avc1);
    end_box(b, stsd);
}

static void sample_table(boxes_t *b, const mp4_t *m, uint16_t width, uint16_t height, uint32_t seconds)
{
    uint32_t stbl = box(b, "stbl");
    sample_description(b, m, width, height);
    uint32_t stts = box(b, "stts");
    number(b, 0);
    number(b, 1);
    number(b, m->count);
    number(b, seconds);
    end_box(b, stts);
    uint32_t stsc = box(b, "stsc");
    number(b, 0);
    number(b, 1);
    number(b, 1);
    number(b, m->count); // One contiguous chunk for the entire track.
    number(b, 1);
    end_box(b, stsc);
    uint32_t stco = box(b, "stco");
    number(b, 0);
    number(b, 1);
    number(b, m->media_offset + 8);
    end_box(b, stco);
    uint32_t stsz = box(b, "stsz");
    number(b, 0);
    number(b, 0);
    number(b, m->count);
    uint32_t keys = 0;
    for (uint32_t i = 0; i < m->count; i++)
    {
        number(b, m->samples[i] & ~KEYFRAME);
        if (m->samples[i] & KEYFRAME) keys++;
    }
    end_box(b, stsz);
    uint32_t stss = box(b, "stss");
    number(b, 0);
    number(b, keys);
    for (uint32_t i = 0; i < m->count; i++)
        if (m->samples[i] & KEYFRAME) number(b, i + 1);
    end_box(b, stss);
    end_box(b, stbl);
}

uint32_t mp4_save(mp4_t *m, uint16_t width, uint16_t height, uint32_t seconds)
{
    if (!m->count || !seconds || m->count > UINT32_MAX / seconds ||
        m->count > (UINT32_MAX - 1024) / 8) return 0;
    boxes_t b = {.capacity = 1024 + 8 * m->count};
    b.data = calloc(1, b.capacity);
    if (!b.data) return 0;
    // Timescale = sample count, duration of each sample = recording seconds.
    uint32_t duration = m->count * seconds;
    uint32_t moov = box(&b, "moov");
    uint32_t mvhd = box(&b, "mvhd");
    append(&b, NULL, 12);
    number(&b, m->count);
    number(&b, duration);
    number(&b, 0x10000);
    number(&b, 0x01000000);
    append(&b, NULL, 8);
    matrix(&b);
    append(&b, NULL, 24);
    number(&b, 2);
    end_box(&b, mvhd);
    uint32_t trak = box(&b, "trak");
    uint32_t tkhd = box(&b, "tkhd");
    number(&b, 7);
    append(&b, NULL, 8);
    number(&b, 1);
    number(&b, 0);
    number(&b, duration);
    append(&b, NULL, 16);
    matrix(&b);
    number(&b, (uint32_t)width << 16);
    number(&b, (uint32_t)height << 16);
    end_box(&b, tkhd);
    uint32_t mdia = box(&b, "mdia");
    uint32_t mdhd = box(&b, "mdhd");
    append(&b, NULL, 12);
    number(&b, m->count);
    number(&b, duration);
    number(&b, 0x55c40000); // und
    end_box(&b, mdhd);
    uint32_t hdlr = box(&b, "hdlr");
    append(&b, NULL, 8);
    append(&b, "vide", 4);
    append(&b, NULL, 13);
    end_box(&b, hdlr);
    uint32_t minf = box(&b, "minf");
    uint32_t vmhd = box(&b, "vmhd");
    number(&b, 1);
    append(&b, NULL, 8);
    end_box(&b, vmhd);
    uint32_t dinf = box(&b, "dinf");
    uint32_t dref = box(&b, "dref");
    number(&b, 0);
    number(&b, 1);
    uint32_t url = box(&b, "url ");
    number(&b, 1);
    end_box(&b, url);
    end_box(&b, dref);
    end_box(&b, dinf);
    sample_table(&b, m, width, height, seconds);
    end_box(&b, minf);
    end_box(&b, mdia);
    end_box(&b, trak);
    end_box(&b, moov);

    // Publish only after both the media and the inactive index are on disk.
    // A trailing free box skips all remaining space up to mdat.
    uint32_t offset = INDEX_START + (m->second_slot ? m->slot_size : 0);
    number(&b, m->media_offset - offset - b.pos);
    append(&b, "free", 4);
    uint8_t selector[4];
    put32(selector, offset - sizeof(ftyp));
    uint64_t size = m->media_offset + 8ULL + m->bytes;
    bool ok = !b.failed && b.pos <= m->slot_size && size <= UINT32_MAX &&
              lseek(m->fd, offset, SEEK_SET) == offset && write_all(m, b.data, b.pos) &&
              fsync(m->fd) == 0 &&
              lseek(m->fd, sizeof(ftyp), SEEK_SET) == sizeof(ftyp) &&
              write_all(m, selector, sizeof(selector)) && fsync(m->fd) == 0 &&
              lseek(m->fd, (off_t)size, SEEK_SET) == (off_t)size;
    free(b.data);
    if (ok) m->second_slot = !m->second_slot;
    return ok ? (uint32_t)size : 0;
}
