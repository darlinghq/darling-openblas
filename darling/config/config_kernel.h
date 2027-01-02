/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* config.h for the objects of one CPU type. KERNEL_CONFIG is the file of that type. */
#include "config.h"
#include KERNEL_CONFIG

#ifdef PRESCOTT
/* The kernels know this CPU by the name of its family only, which the configuration of OpenBLAS does not define.
   They then lack the prefetch instruction. */
#define PENTIUM4
#endif
