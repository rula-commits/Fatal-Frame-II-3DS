/* SDL's timed wait on this machine wakes every tenth of a millisecond to look; this one
 * sleeps until it is signalled or the time is over.  It takes the place of SDL's
 * (--wrap in port/link_lto.sh).  AGPL-3.0, like MioPan. */
#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct { LightSemaphore semaphore; } Sem; /* as in SDL_syssem.c of the n3ds */

static void Waiting(LightSemaphore *s, int by)
{
    __atomic_add_fetch(&s->num_threads_acq, (s16)by, __ATOMIC_SEQ_CST);
}

bool __wrap_SDL_WaitSemaphoreTimeoutNS(void *sem, int64_t ns)
{
    if (sem == NULL) return true;
    LightSemaphore *const s = &((Sem *)sem)->semaphore;
    if (ns < 0)
    {
        LightSemaphore_Acquire(s, 1);
        return true;
    }
    if (LightSemaphore_TryAcquire(s, 1) == 0) return true;
    if (ns == 0)
    {
        svcSleepThread(1); /* as SDL does: loops around this must let others run */
        return false;
    }
    const s64 until = (s64)svcGetSystemTick() + (s64)((double)ns * (SYSCLOCK_ARM11 / 1e9));
    for (;;)
    {
        const s64 left = until - (s64)svcGetSystemTick();
        if (left <= 0) return LightSemaphore_TryAcquire(s, 1) == 0;
        Waiting(s, 1); /* so that the signal is sent */
        syncArbitrateAddressWithTimeout(&s->current_count, ARBITRATION_WAIT_IF_LESS_THAN_TIMEOUT, 1,
                                        (s64)((double)left * (1e9 / SYSCLOCK_ARM11)) + 1000);
        Waiting(s, -1);
        if (LightSemaphore_TryAcquire(s, 1) == 0) return true;
    }
}
