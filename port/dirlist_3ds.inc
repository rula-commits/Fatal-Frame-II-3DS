/* A directory of the SD card through the 3DS's own file service.  No <3ds.h>:
 * its names clash with the game's, so port/dirlist_3ds.cpp does the reading. */
extern "C" void PortListDir(const char *path, void (*each)(void *, const char *, int, unsigned long long),
                            void *to);
std::vector<Entry> List(const std::filesystem::path &dir)
{
    std::vector<Entry> all;
    PortListDir(dir.string().c_str(), [](void *to, const char *name, int is_dir, unsigned long long size) {
        ((std::vector<Entry> *)to)->push_back({name, is_dir != 0, size});
    }, &all);
    return all;
}
extern "C" int PortRemoveDir(const char *path);
bool RemoveDir(const std::filesystem::path &dir) { return PortRemoveDir(dir.string().c_str()) != 0; }
