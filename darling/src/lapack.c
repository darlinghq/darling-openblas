/*
 * Copyright (C) 2026 Lubos Dolezel
 * SPDX-License-Identifier: BSD-3-Clause
 */

/*
 * LAPACK routines that OpenBLAS has no usable C source for. They are declared as in the sources translated from
 * Fortran, which darling/tools/import-upstream.py also reads this file as.
 */

typedef int integer;
typedef int logical;
typedef float real;
typedef double doublereal;
typedef struct { real r, i; } complex;
typedef struct { doublereal r, i; } doublecomplex;

extern logical lsame_(char *, char *);

/* Whether the first N letters of two strings are the same, regardless of case. The translated source takes the
   lengths that Fortran passes along for zero and always says no. The strings end with a zero here. */
logical lsamen_(integer *n, char *ca, char *cb)
{
	integer i;
	for (i = 0; i < *n; i++)
	{
		if (!ca[i] || !cb[i] || !lsame_(ca + i, cb + i))
			return 0;
	}
	return 1;
}

/*
 * The letter for a BLAST-forum transposition code: N, T or C for 111, 112 or 113, otherwise X. The callers in the
 * translated sources leave out the length of the result, which is part of the public interface, and get a function of
 * their own.
 */
void openblas_darling_chla_transtype(char *result, integer *trans)
{
	*result = *trans == 111 ? 'N' : *trans == 112 ? 'T' : *trans == 113 ? 'C' : 'X';
}

#undef chla_transtype_
#define chla_transtype_ chla_transtype$NEWLAPACK
/* Character */ void chla_transtype_(char *result, integer length, integer *trans)
{
	openblas_darling_chla_transtype(result, trans);
}

/*
 * LAPACK 3.2 had xLARFP, which makes an elementary reflector whose beta is not negative. Release 3.2.2 replaced it
 * with xLARFGP, which has the same arguments and result.
 */
extern void slarfgp_(integer *, real *, real *, integer *, real *);
extern void dlarfgp_(integer *, doublereal *, doublereal *, integer *, doublereal *);
extern void clarfgp_(integer *, complex *, complex *, integer *, complex *);
extern void zlarfgp_(integer *, doublecomplex *, doublecomplex *, integer *, doublecomplex *);

/* Subroutine */ void slarfp_(integer *n, real *alpha, real *x, integer *incx, real *tau)
{
	slarfgp_(n, alpha, x, incx, tau);
}

/* Subroutine */ void dlarfp_(integer *n, doublereal *alpha, doublereal *x, integer *incx, doublereal *tau)
{
	dlarfgp_(n, alpha, x, incx, tau);
}

/* Subroutine */ void clarfp_(integer *n, complex *alpha, complex *x, integer *incx, complex *tau)
{
	clarfgp_(n, alpha, x, incx, tau);
}

/* Subroutine */ void zlarfp_(integer *n, doublecomplex *alpha, doublecomplex *x, integer *incx, doublecomplex *tau)
{
	zlarfgp_(n, alpha, x, incx, tau);
}
