/* Reads a directory of the SD card for game/.../sdk/libmc.cpp.  AGPL-3.0. */
#include <3ds.h>
#include <string.h>

/* "sdmc:/a//b/" -> "/a/b" */
static void CleanPath(char *clean, size_t size, const char *path)
{
    const char *in = strncmp(path, "sdmc:", 5) == 0 ? path + 5 : path;
    size_t n = 0;
    if (*in != '/') clean[n++] = '/';
    for (; *in && n < size - 1; in++)
        if (!(*in == '/' && n && clean[n - 1] == '/')) clean[n++] = *in;
    while (n > 1 && clean[n - 1] == '/') n--;
    clean[n] = 0;
}

/* std::filesystem::remove() says yes to a folder here and leaves it. */
extern "C" int PortRemoveDir(const char *path)
{
    char clean[512];
    CleanPath(clean, sizeof clean, path);
    FS_Archive sd;
    if (R_FAILED(FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) return 0;
    const Result r = FSUSER_DeleteDirectory(sd, fsMakePath(PATH_ASCII, clean));
    FSUSER_CloseArchive(sd);
    return R_SUCCEEDED(r);
}

extern "C" void PortListDir(const char *path,
                            void (*each)(void *, const char *, int, unsigned long long), void *to)
{
    char clean[512];
    CleanPath(clean, sizeof clean, path);

    FS_Archive sd;
    Handle dir;
    if (R_FAILED(FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) return;
    if (R_SUCCEEDED(FSUSER_OpenDirectory(&dir, sd, fsMakePath(PATH_ASCII, clean)))) {
        static FS_DirectoryEntry entry; /* one thread at a time asks: the game's */
        u32 got = 0;
        while (R_SUCCEEDED(FSDIR_Read(dir, &got, 1, &entry)) && got == 1) {
            char name[256];
            const ssize_t len = utf16_to_utf8((u8 *)name, entry.name, sizeof name - 1);
            if (len <= 0 || len >= (ssize_t)sizeof name) continue;
            name[len] = 0;
            each(to, name, (entry.attributes & FS_ATTRIBUTE_DIRECTORY) != 0, entry.fileSize);
        }
        FSDIR_Close(dir);
    }
    FSUSER_CloseArchive(sd);
}
