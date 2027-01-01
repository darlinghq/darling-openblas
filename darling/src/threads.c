/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/*
 * Runs the work items of a routine on several threads, in place of OpenBLAS's own thread pool
 * (driver/others/blas_server.c).
 *
 * The items go to dispatch_apply_f(). No thread belongs to this library: nothing is started before the first large
 * operation, no thread waits for work in a loop, and the number of threads that run at a time follows what the
 * rest of the process is doing. This works because no item waits for another one (USE_SIMPLE_THREADED_LEVEL3), so
 * that they can also run one after the other on the calling thread. That is what happens
 *  - on PowerPC, whose last system was older than libdispatch,
 *  - in a child process of fork(), where libdispatch cannot be used,
 *  - on a thread with a real-time policy, which must not wait for threads of a lower priority,
 *  - when VECLIB_MAXIMUM_THREADS is 1, or the thread has asked for it (BLASSetThreading()).
 */

#include "openblas_darling.h"
#include "common.h"

#ifndef __ppc__
#include <dispatch/dispatch.h>
#endif
#include <mach/mach.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

#include "darling_runtime.h"

/* What the routines divide their work by: 1 makes them skip everything that has to do with threads */
_Atomic int blas_cpu_number = 1;
int blas_num_threads = 1;
int blas_server_avail = 1;

static pid_t loaded_in;
/* not NULL on a thread that asked for operations without others */
static pthread_key_t single_threaded;

/* The documented limit of Accelerate */
static int maximum_threads(void)
{
	const char *value = getenv("VECLIB_MAXIMUM_THREADS");
	if (value)
	{
		long limit = strtol(value, NULL, 10);
		if (limit > 0 && limit < MAX_CPU_NUMBER)
			return (int)limit;
	}
	return MAX_CPU_NUMBER;
}

int get_num_procs(void)
{
	static _Atomic int count;
	int result = count;
	if (!result)
	{
		long online = sysconf(_SC_NPROCESSORS_ONLN);
		result = online < 1 ? 1 : online > MAX_CPU_NUMBER ? MAX_CPU_NUMBER : (int)online;
		count = result;
	}
	return result;
}

void openblas_darling_threads_init(void)
{
	int limit = maximum_threads();
	int count = get_num_procs();

#ifdef __ppc__
	count = 1;
#endif
	loaded_in = getpid();
	pthread_key_create(&single_threaded, NULL);
	if (count > limit)
		count = limit;
	blas_num_threads = count;
	blas_cpu_number = count;
}

void openblas_darling_set_single_threaded(int single)
{
	pthread_setspecific(single_threaded, single ? &single_threaded : NULL);
}

int openblas_darling_is_single_threaded(void)
{
	return pthread_getspecific(single_threaded) != NULL;
}

static int is_realtime_thread(void)
{
	thread_time_constraint_policy_data_t policy;
	mach_msg_type_number_t count = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
	boolean_t is_default = FALSE;

	if (thread_policy_get(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
			(thread_policy_t)&policy, &count, &is_default) != KERN_SUCCESS)
		return 0;
	return !is_default;
}

#define CALL(type, ...) \
	((void (*)(BLASLONG, BLASLONG, BLASLONG, __VA_ARGS__, void *, BLASLONG, void *, BLASLONG, void *, BLASLONG, \
		void *))routine)

/* The level 1 kernels, which take their arguments one by one (blas_level1_thread()) */
static void call_level1_kernel(void *routine, int mode, blas_arg_t *args, void *buffer)
{
	const int is_double = (mode & BLAS_PREC) == BLAS_DOUBLE;

	if (mode & BLAS_COMPLEX)
	{
		if (is_double)
		{
			const double *alpha = args->alpha;
			CALL(double, double, double)(args->m, args->n, args->k, alpha[0], alpha[1], args->a, args->lda,
				args->b, args->ldb, args->c, args->ldc, buffer);
		}
		else
		{
			const float *alpha = args->alpha;
			CALL(float, float, float)(args->m, args->n, args->k, alpha[0], alpha[1], args->a, args->lda,
				args->b, args->ldb, args->c, args->ldc, buffer);
		}
	}
	else if (is_double)
		CALL(double, double)(args->m, args->n, args->k, *(const double *)args->alpha, args->a, args->lda,
			args->b, args->ldb, args->c, args->ldc, buffer);
	else
		CALL(float, float)(args->m, args->n, args->k, *(const float *)args->alpha, args->a, args->lda,
			args->b, args->ldb, args->c, args->ldc, buffer);
}

/* The two packing buffers of a level 3 kernel, placed in one block as in the interface functions */
static void *second_buffer(void *first, int mode)
{
	BLASLONG size;

	if (mode & BLAS_COMPLEX)
		size = (mode & BLAS_PREC) == BLAS_DOUBLE ? ZGEMM_P * ZGEMM_Q * 2 * (BLASLONG)sizeof(double)
			: CGEMM_P * CGEMM_Q * 2 * (BLASLONG)sizeof(float);
	else
		size = (mode & BLAS_PREC) == BLAS_DOUBLE ? DGEMM_P * DGEMM_Q * (BLASLONG)sizeof(double)
			: SGEMM_P * SGEMM_Q * (BLASLONG)sizeof(float);
	return (char *)first + ((size + GEMM_ALIGN) & ~(BLASLONG)GEMM_ALIGN) + GEMM_OFFSET_B;
}

static void run_item(blas_queue_t *item)
{
	void *buffer = NULL;
	void *sa = item->sa, *sb = item->sb;

	if (item->mode & BLAS_PTHREAD)
	{
		((void (*)(void *))item->routine)(item->args);
		return;
	}
	if (!sa || !sb)
		buffer = blas_memory_alloc(2);
	if (!sa)
		sa = (char *)buffer + GEMM_OFFSET_A;
	if (!sb)
		sb = second_buffer(sa, item->mode);

	if (item->mode & BLAS_LEGACY)
		call_level1_kernel(item->routine, item->mode, item->args, sb);
	else
		((int (*)(blas_arg_t *, void *, void *, void *, void *, BLASLONG))item->routine)(item->args, item->range_m,
			item->range_n, sa, sb, item->position);

	if (buffer)
		blas_memory_free(buffer);
}

struct work
{
	blas_queue_t **items;
	size_t count, threads;
};

/* Every thread takes each threads-th item, so that no more than that many run at a time */
static void run_share(void *context, size_t index)
{
	const struct work *work = context;
	for (size_t i = index; i < work->count; i += work->threads)
		run_item(work->items[i]);
}

int exec_blas(BLASLONG count, blas_queue_t *queue)
{
	blas_queue_t *items[MAX_CPU_NUMBER];
	struct work work = { items, 0, 0 };

	for (; queue && (BLASLONG)work.count < count; queue = queue->next)
	{
		queue->position = work.count;
		items[work.count++] = queue;
	}
	if (!work.count)
		return 0;

	/* The variable is read again, as a program may set it itself before its first call */
	work.threads = maximum_threads();
	if (work.threads > work.count)
		work.threads = work.count;
	if (work.threads > 1 && (openblas_darling_is_single_threaded() || getpid() != loaded_in || is_realtime_thread()))
		work.threads = 1;

#ifndef __ppc__
	if (work.threads > 1)
	{
		dispatch_apply_f(work.threads, DISPATCH_APPLY_AUTO, &work, run_share);
		return 0;
	}
#endif
	work.threads = 1;
	run_share(&work, 0);
	return 0;
}
