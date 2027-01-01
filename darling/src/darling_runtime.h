/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef DARLING_RUNTIME_H
#define DARLING_RUNTIME_H

void openblas_darling_threads_init(void);

/* Whether operations started by the calling thread stay on it */
void openblas_darling_set_single_threaded(int single);
int openblas_darling_is_single_threaded(void);

/* Makes the kernels of a CPU type the ones in use: 0, or -1 for a type that this library does not have or that the
   CPU cannot run. Only for the time before the first call of a routine; tests use it to try each kernel set. */
int openblas_darling_select_cpu(const char *name);

#endif
