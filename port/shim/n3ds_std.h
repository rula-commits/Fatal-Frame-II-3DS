/* std::mutex for a libstdc++ built without threads, on libctru's LightLock. */
#pragma once
#ifdef __cplusplus
#include <mutex>
#include <stdint.h>
#ifndef _GLIBCXX_HAS_GTHREADS
extern "C" { void LightLock_Lock(long *); int LightLock_TryLock(long *); void LightLock_Unlock(long *); }
namespace std {
class mutex {
    long l = 1;
public:
    constexpr mutex() noexcept = default;
    mutex(const mutex &) = delete;
    void lock() { LightLock_Lock(&l); }
    bool try_lock() { return LightLock_TryLock(&l) == 0; }
    void unlock() { LightLock_Unlock(&l); }
};
}
#endif
#endif
