/* The fourth core, beside the sound mixer: it shapes and packs the moving bodies.
 * A list of jobs, done strictly in order by one thread, so a job may use what the
 * one before it made.  The game's thread alone puts jobs in.  AGPL-3.0, like MioPan. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SHAPE_ROOM 224 /* bytes a job may have */
int   ShapeCoreStart(void); /* 1 when there is one */
void  ShapeCoreStop(void);
int   ShapeCoreOn(void);
void  ShapeCoreSetOn(int on);
/* Room for a job's data.  from..to: the memory of the model it is read from, or 0, 0. */
void *ShapeAlloc(void (*fn)(void *), uintptr_t from, uintptr_t to);
void  ShapeSend(void);
/* What was written for the chip in there, out of that core's own cache. */
void  ShapeFlush(const void *p, uint32_t bytes);
/* What it does when no job is left: idle() does one piece, or says 0. */
void  ShapeCoreIdle(int (*idle)(void));
void  ShapeNudge(void);               /* there is something for idle() */
int   ShapeReached(uint32_t mark);
uint32_t ShapeMark(void);             /* all sent so far; from the game's thread */
void  ShapeWaitMark(uint32_t mark);   /* from any thread */
void  ShapeWait(void);                /* until all are done */
void  ShapeWaitFor(const void *p);    /* until none that is left reads the model p lies in */
/* Since the start, system ticks / 64: at work, and waited for by the game's thread. */
uint32_t ShapeBusy(void), ShapeWaited(void);
#ifdef __cplusplus
}
#endif
