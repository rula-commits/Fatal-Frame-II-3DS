/* A second core that does the drawing: the game thread hands over calls (a
 * function and a copy of what it needs), in order, and carries on.  Switched
 * off, or with no core to spare, each call runs at once where it is made.
 * One thread hands over, one runs.  AGPL-3.0, like MioPan. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef void (*DrawFn)(void *what);

/* 1: the other core runs; 0: there is none to be had; -1: asked before. */
int      DrawCoreStart(void);
void     DrawCoreStop(void);   /* finishes what was handed over, ends the thread */
int      DrawCoreOn(void);
void     DrawCoreSetOn(int on);
/* Room for `bytes` that fn will be given.  Fill it, then DrawCoreSend(). */
void    *DrawCoreAlloc(DrawFn fn, uint32_t bytes);
void     DrawCoreSend(int urgent); /* urgent: wake the other core now */
/* A mark for all sent so far, and the wait until it has all run. */
uint32_t DrawCoreMark(void);
void     DrawCoreWait(uint32_t mark);
void     DrawCoreDrain(void);
/* Something to look at between any two calls: work that must not queue. */
void     DrawCoreBetween(void (*fn)(void));
/* The same wait, for when it should be nearly over: looks often. */
void     DrawCoreFence(uint32_t mark);
/* Since the last call, in system ticks / 64: the time the other core spent
 * running calls, and the time the sending thread waited for it. */
/* All the waiting of the sending thread so far, system ticks / 64; wraps. */
uint32_t DrawCoreWaited(void);
uint32_t DrawCoreBusy(void); /* and all the other core's running of calls; wraps */
void DrawCoreIdled(uint32_t ticks64);
uint32_t DrawCoreRunning(uint32_t *left); /* what it is at, and how many words wait */
void     DrawCoreTakeStats(uint32_t *busy, uint32_t *waited);

#ifdef __cplusplus
}
#endif
