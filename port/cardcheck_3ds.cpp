/* Test 1f: does the SD card give back the bytes that are in the file?  AGPL-3.0, like MioPan. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

void VitaLog(const char *fmt, ...);

#define DATA_DIR "sdmc:/fatalframe2/"

/* The file that unpacked wrong in test 1e: ch000_mio.anm. */
#define BAD_OFFSET (1048816ull * 2048)
#define BAD_SIZE   1105984u

/* How many bytes one compressed block unpacks to (the game's LZSS, lengths only). */
static unsigned int BlockLength(const unsigned char *p, unsigned int n)
{
    unsigned int i = 0, out = 0, flags = 0;
    for (;;) {
        flags >>= 1;
        if (!(flags & 0x100)) {
            if (i >= n) break;
            flags = p[i++] | 0xff00u;
        }
        if (flags & 1) {
            if (i >= n) break;
            i++; out++;
        } else {
            if (i + 1 >= n) break;
            out += (p[i + 1] & 15u) + 3; i += 2;
        }
    }
    return out;
}

/* Number of blocks of a packed game file that do not unpack to their length;
 * -1 if even the header is wrong.  list (may be NULL) gets their numbers. */
int PortBadBlocks(const void *file, unsigned int bytes, char *list, size_t list_size)
{
    const unsigned char *d = (const unsigned char *)file;
    if (list) list[0] = 0;
    if (bytes < 32) return -1;
    int h[6];
    memcpy(h, d, sizeof h); /* size, ext, div_size, div_num, data_offset, div_p */
    const int size = h[0], div_size = h[2], div_num = h[3], data = h[4], divp = h[5];
    if (size <= 0 || div_size <= 0 || div_size > 0x100000 || div_num <= 0 || div_num > 4096 ||
        data <= 0 || divp <= 0 || (unsigned)divp + 4u * (unsigned)div_num > bytes || (unsigned)data >= bytes ||
        (unsigned long long)(div_num - 1) * (unsigned)div_size >= (unsigned)size)
        return -1;
    unsigned int pos = (unsigned)data;
    int bad = 0;
    for (int b = 0; b < div_num; b++) {
        short type; unsigned short packed;
        memcpy(&type, d + divp + 4 * b, 2);
        memcpy(&packed, d + divp + 4 * b + 2, 2);
        if (pos + packed > bytes) return -1;
        if (type == 1) {
            const unsigned int want = b == div_num - 1 ? (unsigned)(size - b * div_size) : (unsigned)div_size;
            const unsigned int got = BlockLength(d + pos, packed);
            if (got != want) {
                bad++;
                if (list && strlen(list) + 8 < list_size) sprintf(list + strlen(list), " %d", b);
            }
        }
        pos += (packed + 15u) & ~15u;
    }
    return bad;
}

static bool ReadAt(u64 offset, unsigned char *into, unsigned int bytes, unsigned int chunk)
{
    SDL_IOStream *io = SDL_IOFromFile(DATA_DIR "IMG_BD.BIN", "rb");
    if (!io) return false;
    bool ok = SDL_SeekIO(io, (Sint64)offset, SDL_IO_SEEK_SET) == (Sint64)offset;
    for (unsigned int done = 0; ok && done < bytes;) {
        const unsigned int ask = bytes - done < chunk ? bytes - done : chunk;
        const size_t got = SDL_ReadIO(io, into + done, ask);
        if (!got) ok = false;
        done += (unsigned int)got;
    }
    SDL_CloseIO(io);
    return ok;
}

struct Tally { int reads, differ, failed, badblocks; };

/* Reads the same part of the archive again and again and compares with first. */
static Tally Again(const char *name, u64 offset, const unsigned char *first, unsigned char *buf,
                   int times, unsigned int chunk, bool packed)
{
    Tally t = { 0, 0, 0, 0 };
    static int shown;
    for (int n = 0; n < times; n++) {
        memset(buf, 0xA5, BAD_SIZE);
        if (!ReadAt(offset, buf, BAD_SIZE, chunk)) { t.failed++; continue; }
        t.reads++;
        unsigned int count = 0, at = 0, bits = 0;
        for (unsigned int i = 0; i < BAD_SIZE; i++) {
            if (buf[i] == first[i]) continue;
            if (!count++) at = i;
            bits |= buf[i] ^ first[i];
            if (shown < 24) { shown++; VitaLog("[card]  +%x %02x, first read %02x", i, buf[i], first[i]); }
        }
        if (count) {
            t.differ++;
            VitaLog("[card] %s #%d: %u bytes differ", name, n + 1, count);
            VitaLog("[card]  from +%x, bits %02x", at, bits);
        }
        if (packed) {
            char list[160];
            const int bad = PortBadBlocks(buf, BAD_SIZE, list, sizeof list);
            if (bad) { t.badblocks++; VitaLog("[card] %s #%d bad blocks:%s", name, n + 1, bad < 0 ? " header" : list); }
        }
    }
    VitaLog("[card] %s: %d/%d differ, %d/%d bad", name, t.differ, t.reads, t.badblocks, t.reads);
    if (t.failed) VitaLog("[card] %s: %d reads FAILED", name, t.failed);
    return t;
}

static void Fill(unsigned int *w, unsigned int words, unsigned int seed)
{
    unsigned int x = seed * 2654435761u + 1;
    for (unsigned int i = 0; i < words; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; w[i] = x; }
}

static unsigned int Wrong(const unsigned int *w, unsigned int words, unsigned int seed, unsigned int *bits)
{
    unsigned int x = seed * 2654435761u + 1, count = 0;
    for (unsigned int i = 0; i < words; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        if (w[i] != x) { count++; *bits |= w[i] ^ x; }
    }
    return count;
}

/* Writes 16 MB of known data to the card and reads it back twice. */
static int WriteTest(unsigned int *buf, unsigned int chunk)
{
    const char *path = DATA_DIR "cardtest.bin";
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    if (!io) { VitaLog("[card] cannot create the test file"); return -1; }
    bool ok = true;
    for (int c = 0; ok && c < 16; c++) {
        Fill(buf, chunk / 4, c);
        ok = SDL_WriteIO(io, buf, chunk) == chunk;
    }
    if (!SDL_CloseIO(io) || !ok) { VitaLog("[card] writing the test file FAILED"); remove(path); return -1; }
    int wrong = 0;
    for (int pass = 0; pass < 2; pass++) {
        io = SDL_IOFromFile(path, "rb");
        unsigned int count = 0, bits = 0;
        for (int c = 0; io && c < 16; c++) {
            unsigned int done = 0;
            while (done < chunk) {
                const size_t got = SDL_ReadIO(io, (char *)buf + done, chunk - done);
                if (!got) break;
                done += (unsigned int)got;
            }
            if (done < chunk) { count += 1; break; }
            count += Wrong(buf, chunk / 4, c, &bits);
        }
        if (!io) count = 1; else SDL_CloseIO(io);
        VitaLog("[card] read back %d: %u wrong words", pass + 1, count);
        if (count) VitaLog("[card]  wrong bits %08x", bits);
        wrong += (int)count;
    }
    remove(path);
    return wrong;
}

void PortCardCheck(void)
{
    VitaLog("[card] SD CARD CHECK, please wait");
    unsigned char *first = (unsigned char *)malloc(BAD_SIZE);
    unsigned char *buf = (unsigned char *)malloc(BAD_SIZE);
    if (!first || !buf) { VitaLog("[card] no memory, skipped"); free(first); free(buf); return; }

    int differ = 0, bad = 0, failed = 0, reads = 0;
    auto add = [&](Tally t) { differ += t.differ; bad += t.badblocks; failed += t.failed; reads += t.reads; };

    VitaLog("[card] 1/4 the file that failed");
    if (ReadAt(BAD_OFFSET, first, BAD_SIZE, BAD_SIZE)) {
        char list[160];
        const int n = PortBadBlocks(first, BAD_SIZE, list, sizeof list);
        if (n) { bad++; VitaLog("[card] first read bad blocks:%s", n < 0 ? " header" : list); }
        add(Again("normal", BAD_OFFSET, first, buf, 7, BAD_SIZE, true));
        add(Again("4K steps", BAD_OFFSET, first, buf, 3, 4096, true));
        unsigned char *linear = (unsigned char *)linearAlloc(BAD_SIZE);
        if (linear) { add(Again("linear mem", BAD_OFFSET, first, linear, 3, BAD_SIZE, true)); linearFree(linear); }
        osSetSpeedupEnable(false);
        add(Again("slow clock", BAD_OFFSET, first, buf, 3, BAD_SIZE, true));
        osSetSpeedupEnable(true);
    } else { failed++; VitaLog("[card] could not read it"); }

    VitaLog("[card] 2/4 other places in the file");
    static const u64 other[] = { 0x10000000ull, 0x7ff00000ull, 0x88000000ull };
    for (int k = 0; k < 3; k++) {
        char name[24];
        snprintf(name, sizeof name, "at %u MB", (unsigned)(other[k] >> 20));
        if (ReadAt(other[k], first, BAD_SIZE, BAD_SIZE)) add(Again(name, other[k], first, buf, 3, BAD_SIZE, false));
        else VitaLog("[card] %s: could not read", name);
    }

    free(first);
    free(buf);

    const unsigned int chunk = 1u << 20;
    unsigned int *big = (unsigned int *)malloc(chunk);
    VitaLog("[card] 3/4 write 16 MB, read it back");
    const int written = big ? WriteTest(big, chunk) : -1;
    free(big);

    VitaLog("[card] 4/4 memory");
    unsigned int ramwrong = 0, rambits = 0;
    const unsigned int ram = 12u << 20;
    unsigned int *m = (unsigned int *)malloc(ram);
    if (m) {
        for (unsigned int pass = 0; pass < 4; pass++) {
            Fill(m, ram / 4, 100 + pass);
            svcSleepThread(200000000ll);
            ramwrong += Wrong(m, ram / 4, 100 + pass, &rambits);
        }
        free(m);
        VitaLog("[card] memory: %u wrong words", ramwrong);
    } else VitaLog("[card] memory test skipped");

    VitaLog("[card] RESULT:");
    if (ramwrong) VitaLog("[card]  MEMORY ERRORS");
    if (failed) VitaLog("[card]  READS FAIL");
    if (differ) VitaLog("[card]  SAME FILE, DIFFERENT BYTES");
    if (written > 0) VitaLog("[card]  CARD RETURNS WRONG DATA");
    if (bad && !differ) VitaLog("[card]  FILE ON CARD IS DAMAGED");
    if (bad && differ) VitaLog("[card]  unpack fails in %d of %d reads", bad, reads + 1);
    if (!ramwrong && !failed && !differ && written == 0 && !bad) VitaLog("[card]  all clean");
}
