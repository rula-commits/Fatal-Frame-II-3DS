/* The few Vita kernel calls the shared code makes, for 3DS. */
#pragma once
#include <stdint.h>
typedef int SceUID;
typedef unsigned int SceSize, SceUInt;
typedef int (*SceKernelThreadEntry)(SceSize args, void *argp);
#define SCE_KERNEL_CPU_MASK_USER_0 0x10000
#define SCE_KERNEL_CPU_MASK_USER_1 0x20000
#define SCE_KERNEL_CPU_MASK_USER_2 0x40000
#ifdef __cplusplus
extern "C" {
#endif
SceUID sceKernelCreateSema(const char *name, SceUInt attr, int init, int max, const void *opt);
int sceKernelSignalSema(SceUID id, int n);
int sceKernelWaitSema(SceUID id, int n, SceUInt *timeout);
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int prio, SceSize stack, SceUInt attr, int affinity, const void *opt);
int sceKernelStartThread(SceUID id, SceSize len, void *argp);
int sceKernelDelayThread(SceUInt us);
int sceKernelExitProcess(int rc);
uint64_t sceKernelGetProcessTimeWide(void);
#ifdef __cplusplus
}
#endif
