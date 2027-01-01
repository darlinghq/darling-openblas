/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* Chooses the kernels for the CPU when the library is loaded, in place of driver/others/dynamic*.c. */

#include "openblas_darling.h"
#include "common.h"

#include <string.h>

#include "darling_runtime.h"

gotoblas_t *gotoblas;

#if defined(__x86_64__) || defined(__i386__)

enum
{
	HAS_SSSE3 = 1,
	HAS_SSE42 = 2,
	HAS_AVX = 4,
	HAS_AVX2_FMA = 8,
	HAS_AVX512 = 16,
	IS_AMD = 32,
};

static void read_cpuid(unsigned leaf, unsigned *eax, unsigned *ebx, unsigned *ecx, unsigned *edx)
{
#ifdef __i386__
	/* ebx may be in use as the base register of position independent code */
	__asm__("xchgl %%ebx, %1\n\tcpuid\n\txchgl %%ebx, %1" : "=a"(*eax), "=&r"(*ebx), "=c"(*ecx), "=d"(*edx) : "a"(leaf), "c"(0));
#else
	__asm__("cpuid" : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx) : "a"(leaf), "c"(0));
#endif
}

#ifdef __i386__
/* declared in common_x86.h; common_x86_64.h has an inline function */
void cpuid(int leaf, int *eax, int *ebx, int *ecx, int *edx)
{
	read_cpuid(leaf, (unsigned *)eax, (unsigned *)ebx, (unsigned *)ecx, (unsigned *)edx);
}
#endif

static int cpu_features(void)
{
	static int known = -1;
	unsigned eax, ebx, ecx, edx, max;
	int features = 0;
	unsigned state = 0;
	/* ebx, ecx and edx of leaf 0 in the order in which they make up the name */
	char vendor[13] = "";

	if (known >= 0)
		return known;

	read_cpuid(0, &max, &ebx, &ecx, &edx);
	memcpy(vendor, &ebx, 4);
	memcpy(vendor + 4, &edx, 4);
	memcpy(vendor + 8, &ecx, 4);
	if (!strcmp(vendor, "AuthenticAMD") || !strcmp(vendor, "HygonGenuine"))
		features |= IS_AMD;

	read_cpuid(1, &eax, &ebx, &ecx, &edx);
	if (ecx & (1u << 9))
		features |= HAS_SSSE3;
	if (ecx & (1u << 20))
		features |= HAS_SSE42;
	/* The wider registers also need an operating system that saves them (OSXSAVE, and the state mask in XCR0) */
	if (ecx & (1u << 27))
		__asm__("xgetbv" : "=a"(state), "=d"(edx) : "c"(0));
	if ((ecx & (1u << 28)) && (state & 0x6) == 0x6)
	{
		const int has_fma = (ecx & (1u << 12)) != 0;
		features |= HAS_AVX;
		if (max >= 7)
		{
			/* F, DQ, CD, BW and VL */
			const unsigned skylake = 1u << 16 | 1u << 17 | 1u << 28 | 1u << 30 | 1u << 31;
			read_cpuid(7, &eax, &ebx, &ecx, &edx);
			if ((ebx & (1u << 5)) && has_fma)
			{
				features |= HAS_AVX2_FMA;
				if ((ebx & skylake) == skylake && (state & 0xe6) == 0xe6)
					features |= HAS_AVX512;
			}
		}
	}
	known = features;
	return features;
}

/* Called by the kernel sets to see whether a faster direct path can be used */
int support_avx512(void)
{
	return (cpu_features() & HAS_AVX512) != 0;
}

#endif

extern gotoblas_t gotoblas_CORE2, gotoblas_SANDYBRIDGE, gotoblas_HASWELL, gotoblas_ZEN, gotoblas_SKYLAKEX,
	gotoblas_PRESCOTT, gotoblas_NEHALEM, gotoblas_ARMV8, gotoblas_GENERIC;

/* The kernel sets, the best first. A set is used on every CPU that has what it needs. */
static const struct cpu_type
{
	const char *name;
	gotoblas_t *kernels;
	int needs, prefers;
} cpu_types[] = {
#if defined(__x86_64__)
	{ "SKYLAKEX", &gotoblas_SKYLAKEX, HAS_AVX512 },
	{ "ZEN", &gotoblas_ZEN, HAS_AVX2_FMA, IS_AMD },
	{ "HASWELL", &gotoblas_HASWELL, HAS_AVX2_FMA },
	{ "SANDYBRIDGE", &gotoblas_SANDYBRIDGE, HAS_AVX },
	{ "CORE2", &gotoblas_CORE2, 0 },
#elif defined(__i386__)
	{ "NEHALEM", &gotoblas_NEHALEM, HAS_SSSE3 | HAS_SSE42 },
	{ "PRESCOTT", &gotoblas_PRESCOTT, 0 },
#elif defined(__aarch64__)
	{ "ARMV8", &gotoblas_ARMV8, 0 },
#else
	{ "GENERIC", &gotoblas_GENERIC, 0 },
#endif
};

#define CPU_TYPES (sizeof(cpu_types) / sizeof(cpu_types[0]))

static int features(void)
{
#if defined(__x86_64__) || defined(__i386__)
	return cpu_features();
#else
	return 0;
#endif
}

static const struct cpu_type *used;

static void use(const struct cpu_type *type)
{
	used = type;
	gotoblas = type->kernels;
	/* sets the block sizes, from the cache sizes on some CPUs */
	gotoblas->init();
}

/* Some interface functions have special cases for certain CPUs, by the lower case name. None of ours is among them. */
char *gotoblas_corename(void)
{
	return (char *)used->name;
}

__attribute__((visibility("hidden"), used))
int openblas_darling_select_cpu(const char *name)
{
	for (size_t i = 0; i < CPU_TYPES; i++)
	{
		if (!strcmp(cpu_types[i].name, name) && !(cpu_types[i].needs & ~features()))
		{
			use(&cpu_types[i]);
			return 0;
		}
	}
	return -1;
}

__attribute__((constructor))
static void openblas_darling_init(void)
{
	for (size_t i = 0; i < CPU_TYPES; i++)
	{
		if (!((cpu_types[i].needs | cpu_types[i].prefers) & ~features()))
		{
			use(&cpu_types[i]);
			break;
		}
	}
	openblas_darling_threads_init();
}
