/* libctru's graphics-memory allocator has no lock, and two cores use it here.
 * Linked with --wrap for each of these. */
#include <3ds.h>
#include <stddef.h>

void *__real_linearAlloc(size_t size);
void *__real_linearMemAlign(size_t size, size_t alignment);
void  __real_linearFree(void *mem);
u32   __real_linearSpaceFree(void);

static RecursiveLock s_lock = { 1, 0, 0 };

void *__wrap_linearAlloc(size_t size)
{
    RecursiveLock_Lock(&s_lock);
    void *p = __real_linearAlloc(size);
    RecursiveLock_Unlock(&s_lock);
    return p;
}

void *__wrap_linearMemAlign(size_t size, size_t alignment)
{
    RecursiveLock_Lock(&s_lock);
    void *p = __real_linearMemAlign(size, alignment);
    RecursiveLock_Unlock(&s_lock);
    return p;
}

void __wrap_linearFree(void *mem)
{
    RecursiveLock_Lock(&s_lock);
    __real_linearFree(mem);
    RecursiveLock_Unlock(&s_lock);
}

u32 __wrap_linearSpaceFree(void)
{
    RecursiveLock_Lock(&s_lock);
    u32 n = __real_linearSpaceFree();
    RecursiveLock_Unlock(&s_lock);
    return n;
}
