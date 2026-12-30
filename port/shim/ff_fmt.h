/* For FFmpeg alone: the C library here leaves out the 64-bit print formats. */
#pragma once
#ifndef __ASSEMBLER__
#include <inttypes.h>
#ifndef PRId64
#define PRId64 "lld"
#define PRIi64 "lli"
#define PRIu64 "llu"
#define PRIx64 "llx"
#define PRIX64 "llX"
#define SCNd64 "lld"
#endif
#endif
