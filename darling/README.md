# OpenBLAS in Darling

Darling's Accelerate framework builds its `libBLAS.dylib` and `libLAPACK.dylib` from this repository. Everything that is
needed for that is in this directory; the files of OpenBLAS stay as they are, with few exceptions (`git diff
<release>.. -- . ':!darling'` lists them).

Darling's build does not run OpenBLAS's own one. That would run a program to look at the CPU, and compile each object for
one architecture. Instead there are

- `lists/`, which say how each object is made: its name, the source file, the definitions, and compiler options,
- `config/`, the configuration header and one header for each CPU type,
- `sources.cmake`, functions that turn the lists into files that Darling's CMake functions can compile for several
  architectures at once, and that make the exported names,
- `src/`, which replaces `driver/others`: choosing the kernels for the CPU, threads (on libdispatch), and buffers.

LAPACK is the reference implementation in C (`lapack-netlib/SRC/*.c`), so no Fortran compiler is needed. OpenBLAS's own
versions of a few LAPACK routines are not used: LAPACK only calls the public functions of the BLAS, and is a library of
its own.

## CPU types

| architecture | kernels |
| --- | --- |
| x86_64 | `CORE2` (SSSE3, every 64-bit Mac), `SANDYBRIDGE` (AVX), `HASWELL` and `ZEN` (AVX2, FMA), `SKYLAKEX` (AVX-512) |
| i386 | `PRESCOTT` (SSE3, every Intel Mac), `NEHALEM` (SSE4.2) |
| arm64 | `ARMV8` |
| ppc | `GENERIC`, the C kernels |

To add one, add it to `ARCHS` in `tools/import-upstream.py`, to `sources.cmake` and to the table in `src/cpu.c`.

## Updating OpenBLAS

1. Merge the new release into the `darling` branch.
2. Run `tools/import-upstream.py`. It configures a copy of the sources with OpenBLAS's CMake files, for each architecture
   and CPU type, and writes `lists/` and `config/kernel/` from the outcome. It needs clang, CMake and Ninja, and compiles
   nothing for the target.
3. Look at the differences, and at new settings in `cmake/system.cmake` and `driver/others/`, which are not taken over.
4. Build Darling and run the tests whose names start with `accelerate_`.

`lists/blas-names.txt` and `lists/lapack-names.txt` are written by hand: the routines that Accelerate has.
