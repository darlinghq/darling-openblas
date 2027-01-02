/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/*
 * The work buffers of the level 2 and level 3 routines, in place of driver/others/memory.c.
 *
 * All have the same size, which is a limit that most operations stay far below: the memory is only reserved, and
 * the pages an operation touches are what it costs. A buffer is kept for the next call when it is released. There
 * is no lock that a fork() on another thread could leave behind taken: what such a thread was using stays marked
 * as used in the child, which maps other buffers.
 */

#include "openblas_darling.h"
#include "common.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <sys/mman.h>

#define KEPT_BUFFERS (MAX_CPU_NUMBER + 16)
/* some kernels read a little beyond the end */
#define MAPPED_SIZE ((size_t)BUFFER_SIZE + 65536)

static struct
{
	atomic_flag used;
	_Atomic(void *) address;
} buffers[KEPT_BUFFERS];

static void *map_buffer(void)
{
	void *buffer = mmap(NULL, MAPPED_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
	/* none of the callers can report an error */
	if (buffer == MAP_FAILED)
		abort();
	return buffer;
}

void *blas_memory_alloc(int unused)
{
	(void)unused;
	for (int i = 0; i < KEPT_BUFFERS; i++)
	{
		if (atomic_flag_test_and_set_explicit(&buffers[i].used, memory_order_acquire))
			continue;
		void *buffer = atomic_load_explicit(&buffers[i].address, memory_order_relaxed);
		if (!buffer)
		{
			buffer = map_buffer();
			atomic_store_explicit(&buffers[i].address, buffer, memory_order_relaxed);
		}
		return buffer;
	}
	return map_buffer();
}

void blas_memory_free(void *buffer)
{
	for (int i = 0; i < KEPT_BUFFERS; i++)
	{
		if (atomic_load_explicit(&buffers[i].address, memory_order_relaxed) == buffer)
		{
			atomic_flag_clear_explicit(&buffers[i].used, memory_order_release);
			return;
		}
	}
	munmap(buffer, MAPPED_SIZE);
}
