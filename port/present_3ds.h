/* Putting finished pictures on the top screen at an even beat, with an optional
 * half-and-half mix between one picture and the next.  AGPL-3.0, like MioPan. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
void  PresentInit(void);
int   PresentCore(void);            /* where the mixing runs: 2 or 0 */
void *PresentTake(int wide);        /* where the chip is to put the next picture, 800 or 400 wide */
void  PresentDrawn(void);           /* it is there */
/* All the time PresentTake() has waited for the screen, system ticks / 64; wraps. */
unsigned PresentWaited(void);
unsigned PresentStalls(unsigned what[7]); /* how often a picture waited a quarter second for the screen, and the last one's state */
void  PresentVBlank(void);          /* once a screen refresh */
void  PresentSetBeat(int refreshes); /* how long each picture stays */
void  PresentSetBlend(int on);
/* The newest finished picture: rows of 240 dots (blue, green, red), from the
 * bottom of the screen up, one for each of 800 or 400 columns from the left. */
const unsigned char *PresentLast(int *columns);
void  PresentStop(void);
#ifdef __cplusplus
}
#endif
