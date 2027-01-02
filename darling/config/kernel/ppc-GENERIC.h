/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* 32-bit PowerPC with the C kernels. Cache sizes of a PowerPC G3/G4. */
#define GENERIC
#define CORE_GENERIC
#define CHAR_CORENAME "GENERIC"
#define L1_DATA_SIZE 32768
#define L1_DATA_LINESIZE 32
#define L2_SIZE 262144
#define L2_LINESIZE 32
#define L2_ASSOCIATIVE 8
#define DTB_DEFAULT_ENTRIES 128
#define DTB_SIZE 4096
