/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* What OpenBLAS's getarch would write: the target. The CPU types are in kernel/, included by config_kernel.h. */
#define OS_DARWIN 1
#if defined(__clang__)
#define C_Clang 1
#else
#define C_GCC 1
#endif
#if defined(__x86_64__)
#define ARCH_X86_64 1
#define __64BIT__ 1
#elif defined(__i386__)
#define ARCH_X86 1
#define __32BIT__ 1
#elif defined(__aarch64__)
#define ARCH_ARM64 1
#define __64BIT__ 1
#elif defined(__ppc__) || defined(__POWERPC__)
#define ARCH_POWER 1
#define __32BIT__ 1
#else
#error This architecture has no OpenBLAS configuration
#endif
#define FUNDERSCORE _
#define BUNDERSCORE _
#define NEEDBUNDERSCORE 1

#define NUM_CORES MAX_CPU_NUMBER
#define GEMM_MULTITHREAD_THRESHOLD 4

#ifndef BUILD_KERNEL
/* The code that is common to all CPU types takes the parameters that depend on them from the kernel table. What is
   left are the sizes it assumes without one. */
#if defined(__x86_64__)
#include "kernel/x86_64-CORE2.h"
#elif defined(__i386__)
#include "kernel/i386-PRESCOTT.h"
#elif defined(__aarch64__)
#include "kernel/arm64-ARMV8.h"
#else
#include "kernel/ppc-GENERIC.h"
#endif
#endif
