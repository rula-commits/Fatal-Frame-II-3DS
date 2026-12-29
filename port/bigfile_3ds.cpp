/* IMG_BD.BIN is past 2 GB and newlib's off_t is 32-bit, so read it through the
 * 3DS file service, whose offsets are 64-bit.  AGPL-3.0, like MioPan. */
#include <3ds.h>
#include <string.h>
#include <SDL3/SDL.h>

static_assert(sizeof(off_t) == 4, "if off_t grows, this file is not needed");

namespace
{
struct BigFile { Handle handle; u64 size; u64 pos; };

/* Opened once and kept: the game reopens the archive for every read.  Two: this
 * game's own, and the Japanese disc's in japan/. */
struct Kept { Handle handle; u64 size; char path[512]; } g_kept[2];
LightLock g_lock = 1;

Sint64 Size(void *u) { return (Sint64)((BigFile *)u)->size; }

Sint64 Seek(void *u, Sint64 offset, SDL_IOWhence whence)
{
    BigFile *f = (BigFile *)u;
    Sint64 from = whence == SDL_IO_SEEK_CUR ? (Sint64)f->pos
                : whence == SDL_IO_SEEK_END ? (Sint64)f->size : 0;
    if (from + offset < 0) { SDL_SetError("seek before the start"); return -1; }
    f->pos = (u64)(from + offset);
    return (Sint64)f->pos;
}

size_t Read(void *u, void *ptr, size_t size, SDL_IOStatus *status)
{
    BigFile *f = (BigFile *)u;
    u32 got = 0;
    if (R_FAILED(FSFILE_Read(f->handle, &got, f->pos, ptr, (u32)size))) {
        SDL_SetError("SD card read failed");
        if (status) *status = SDL_IO_STATUS_ERROR;
        return 0;
    }
    f->pos += got;
    if (!got && status) *status = SDL_IO_STATUS_EOF;
    return got;
}

bool Close(void *u) { SDL_free(u); return true; }

bool IsArchive(const char *path)
{
    const char *slash = strrchr(path, '/');
    const size_t n = strlen(path);
    return SDL_strcasecmp(slash ? slash + 1 : path, "IMG_BD.BIN") == 0 ||
           (n > 4 && SDL_strcasecmp(path + n - 4, ".iso") == 0);
}
}

extern "C" SDL_IOStream *__real_SDL_IOFromFile(const char *path, const char *mode);

extern "C" SDL_IOStream *__wrap_SDL_IOFromFile(const char *path, const char *mode)
{
    if (!path || !mode || strcmp(mode, "rb") != 0 || !IsArchive(path))
        return __real_SDL_IOFromFile(path, mode);

    /* "sdmc:/a//b" -> "/a/b" */
    const char *in = strncmp(path, "sdmc:", 5) == 0 ? path + 5 : path;
    char clean[512];
    size_t n = 0;
    if (*in != '/') clean[n++] = '/';
    for (; *in && n < sizeof clean - 1; in++)
        if (!(*in == '/' && n && clean[n - 1] == '/')) clean[n++] = *in;
    clean[n] = 0;

    LightLock_Lock(&g_lock);
    Kept *k = NULL;
    for (Kept &c : g_kept) {
        if (!c.handle) { if (!k) k = &c; }
        else if (strcmp(c.path, clean) == 0) { k = &c; break; }
    }
    if (k && !k->handle) {
        Handle h = 0;
        u64 size = 0;
        if (R_SUCCEEDED(FSUSER_OpenFileDirectly(&h, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""),
                                                fsMakePath(PATH_ASCII, clean), FS_OPEN_READ, 0))) {
            if (R_SUCCEEDED(FSFILE_GetSize(h, &size))) {
                k->size = size;
                strcpy(k->path, clean);
                k->handle = h;
            }
            else FSFILE_Close(h);
        }
    }
    const Kept kept = k ? Kept{k->handle, k->size, ""} : Kept{};
    LightLock_Unlock(&g_lock);
    if (!kept.handle) { SDL_SetError("cannot open %s", path); return NULL; }

    BigFile *f = (BigFile *)SDL_calloc(1, sizeof *f);
    if (!f) return NULL;
    f->handle = kept.handle;
    f->size = kept.size;
    SDL_IOStreamInterface io;
    SDL_INIT_INTERFACE(&io);
    io.size = Size;
    io.seek = Seek;
    io.read = Read;
    io.close = Close;
    SDL_IOStream *stream = SDL_OpenIO(&io, f);
    if (!stream) SDL_free(f);
    return stream;
}
