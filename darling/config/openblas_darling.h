/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/*
 * The configuration of OpenBLAS in Darling, the first thing every object of it includes. It replaces the -D options
 * of OpenBLAS's own build. One header serves all architectures, as the objects are compiled for several at once.
 */
#ifndef OPENBLAS_DARLING_H
#define OPENBLAS_DARLING_H

#define HAVE_C11

/* A kernel set for each CPU type, chosen at load time (src/cpu.c), also where there is only one */
#define DYNAMIC_ARCH
#define DYNAMIC_LIST

#define BUILD_SINGLE 1
#define BUILD_DOUBLE 1
#define BUILD_COMPLEX 1
#define BUILD_COMPLEX16 1
#define NO_LAPACKE

/* Work is handed to exec_blas() (src/threads.c) */
#define SMP_SERVER
#define MAX_CPU_NUMBER 64
#define MAX_PARALLEL_NUMBER 1
/* The work items of a level 3 routine do not wait for each other in this mode */
#define USE_SIMPLE_THREADED_LEVEL3
#define NO_AFFINITY
#define NO_WARMUP

/* Level 2 routines take a buffer of up to this size from the stack */
#define MAX_STACK_ALLOC 2048

/* Complex functions with a Fortran name store their result through an additional first argument */
#define RETURN_BY_STACK

/* A wrong argument: reported the way Accelerate does (the library that OpenBLAS is built into has this function) */
#define xerbla_ openblas_darling_argument_error

#if defined(__x86_64__) || defined(__aarch64__)
#define SMALL_MATRIX_OPT
#elif defined(__i386__)
#define NO_AVX
#endif

#endif
