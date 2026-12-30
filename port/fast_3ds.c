/* Faster stand-ins for library routines the profile put high. */
#include <stddef.h>
#include <stdint.h>

/* The GS emulation compares every picture the game re-sends; the library's
 * routine goes a byte at a time when either side is not on a word. */
int __wrap_memcmp(const void *va, const void *vb, size_t n)
{
    const uint8_t *a = va, *b = vb;
    while (n >= 16) {
        uint32_t x[4], y[4];
        __builtin_memcpy(x, a, 16);
        __builtin_memcpy(y, b, 16);
        __builtin_prefetch(a + 96);
        __builtin_prefetch(b + 96);
        if (((x[0] ^ y[0]) | (x[1] ^ y[1]) | (x[2] ^ y[2]) | (x[3] ^ y[3])) != 0) break;
        a += 16;
        b += 16;
        n -= 16;
    }
    for (; n != 0; n--, a++, b++)
        if (*a != *b) return *a - *b;
    return 0;
}
