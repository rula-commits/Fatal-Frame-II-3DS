/* ETC1, four bits a texel, for solid pictures; see etc1_3ds.cpp. */
#pragma once
#include <stdint.h>

/* Bytes of a w x h picture (both multiples of 8) without smaller copies. */
static inline uint32_t Etc1Bytes(int w, int h) { return (uint32_t)w * (uint32_t)h / 2; }

/* What a picture lost, for the decision to keep it or not. */
struct Etc1Loss
{
    uint64_t square;   /* squared differences, all three colours, this picture */
    uint32_t texels;
    uint32_t tint;     /* blocks whose mean colour moved by more than 4 in any colour */
    uint32_t soft;     /* blocks that were nearly even */
    uint32_t soft_bad; /* of those, the ones that are visibly uneven now */
    uint32_t blocks;
};

/* Texels as GfxTexCreate() has them (red in the low byte), rows from the first, into
 * the chip's order: tiles of 8x8, four blocks each.  tries: 0 quick, 1 or more also
 * looks at neighbouring base colours.  loss is added to and may be null. */
void Etc1Encode(uint8_t *out, const uint32_t *rgba, int w, int h, int tries, Etc1Loss *loss);

/* Would the eye miss something? */
bool Etc1Good(const Etc1Loss &loss);
