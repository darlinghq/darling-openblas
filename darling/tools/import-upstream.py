#!/usr/bin/env python3
# Copyright (C) 2026 Lubos Dolezel
# SPDX-License-Identifier: BSD-3-Clause
"""Regenerates darling/lists and darling/config/kernel from OpenBLAS's own build description.

Run it by hand after moving the fork to another OpenBLAS release, never as part of a build:

    darling/tools/import-upstream.py [--work DIR]

It needs cmake, ninja, clang and python3. OpenBLAS's CMake files are configured (not built) for each
architecture in a copy of the source tree, and the compile commands that result are written down as plain
lists. Nothing is run for the target: with a named TARGET, OpenBLAS takes the cache sizes and features from a
table instead of probing the machine.

Lists (tab separated, '#' starts a comment):
  blas-common.txt            object, source, definitions: the interface and the drivers, the same everywhere
  kernel-<arch>-<CORE>.txt   the same for the kernels of one CPU type; '# flags:' has the compiler options
  lapack.txt                 the files of the reference LAPACK, in C, that the names in lapack-names.txt need
  blas-interface.txt         the Fortran routines of the two: name, what it returns, number of arguments and, for
  lapack-interface.txt       LAPACK, which interfaces have it (see lapack-names.txt), or '-' for an internal routine

Written by hand:
  blas-names.txt             the routines of the BLAS that are needed
  lapack-names.txt           the routines of LAPACK that are needed: name, interfaces (old, new)
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DARLING = os.path.dirname(HERE)
ROOT = os.path.dirname(DARLING)

# arch: (clang target, CMake processor, extra options, TARGET and DYNAMIC_LIST of the configure run, [CPU types to take])
ARCHS = {
    "x86_64": ("x86_64-apple-macos10.15", "x86_64", [], "PRESCOTT", None,
               ["CORE2", "SANDYBRIDGE", "HASWELL", "ZEN", "SKYLAKEX"]),
    "i386": ("i386-apple-macos10.13", "i386", ["-DBINARY=32"], "PRESCOTT", None, ["PRESCOTT", "NEHALEM"]),
    # OpenBLAS adds ARMV8 to the list by itself and fails when it is named
    "arm64": ("arm64-apple-macos11.0", "arm64", [], "ARMV8", "CORTEXA53", ["ARMV8"]),
    # The C kernels do not depend on the CPU: their list comes from OpenBLAS's GENERIC x86_64 target and is
    # used for PowerPC, which OpenBLAS has no C-only target for. Its config header is written by hand.
    "generic": ("x86_64-apple-macos10.15", "x86_64", [], "PRESCOTT", None, ["GENERIC"]),
}

# Names a wrapper always defines, which follow from the name of the object
IMPLIED = ("ASMNAME", "ASMFNAME", "NAME", "CNAME", "CHAR_NAME", "CHAR_CNAME")

# Options of OpenBLAS's compile lines that are about the CPU type
FLAG = re.compile(r"^-(m(avx|sse|ssse|fma|arch=|cpu=|tune=|no-)|ffp-contract).*$")


# The sizes (M, N) of the blocks that the matrix kernels work on, as param.h has them: for these CPUs in 32-bit mode, and
# for the C kernels. cmake/prebuild.cmake only knows those of x86_64, and so picks packing routines that do not match.
UNROLL = {
    "i386": {"SGEMM": (4, 4), "DGEMM": (2, 4), "CGEMM": (2, 2), "ZGEMM": (1, 2)},
    "generic": {"SGEMM": (2, 2), "DGEMM": (2, 2), "CGEMM": (2, 2), "ZGEMM": (2, 2)},
}


def set_unroll(work, arch):
    relative = os.path.join("cmake", "prebuild.cmake")
    with open(os.path.join(ROOT, relative)) as source:
        text = source.read()
    for routine, sizes in UNROLL.get(arch, {}).items():
        for letter, size in zip("MN", sizes):
            text = re.sub(r"set\(%s_UNROLL_%s \d+\)" % (routine, letter),
                          "set(%s_UNROLL_%s %d)" % (routine, letter, size), text)
    with open(os.path.join(work, "src", relative), "w") as out:
        out.write(text)


def configure(work, arch):
    set_unroll(work, arch)
    triple, processor, extra, target, dynamic, cores = ARCHS[arch]
    build = os.path.join(work, "build-" + arch)
    command = [
        "cmake", "-G", "Ninja", os.path.join(work, "src"), "-B", build,
        "-DCMAKE_SYSTEM_NAME=Darwin", "-DCMAKE_SYSTEM_PROCESSOR=" + processor,
        "-DCMAKE_C_COMPILER=clang", "-DCMAKE_ASM_COMPILER=clang",
        "-DCMAKE_C_COMPILER_TARGET=" + triple, "-DCMAKE_ASM_COMPILER_TARGET=" + triple,
        "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DTARGET=" + target, "-DDYNAMIC_ARCH=1", "-DDYNAMIC_LIST=" + (dynamic or ";".join(cores)),
        "-DNOFORTRAN=1", "-DC_LAPACK=1", "-DUSE_THREAD=1", "-DNUM_THREADS=64", "-DUSE_SIMPLE_THREADED_LEVEL3=1",
        "-DNO_AFFINITY=1", "-DNO_WARMUP=1", "-DBUILD_WITHOUT_LAPACKE=ON", "-DBUILD_TESTING=OFF",
        "-DBUILD_BFLOAT16=OFF", "-DBUILD_STATIC_LIBS=ON", "-DBUILD_SHARED_LIBS=OFF"] + extra
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if result.returncode:
        sys.exit("configuring OpenBLAS for %s failed:\n%s" % (arch, result.stdout[-4000:]))
    with open(os.path.join(build, "compile_commands.json")) as commands:
        return build, json.load(commands)


def parse_wrapper(path, work, suffix):
    """A file written by GenerateNamedObjects(): definitions and one #include of the real source."""
    defines, source = [], None
    with open(path) as wrapper:
        for line in wrapper.read().splitlines():
            match = re.match(r"#define (\S+)\s*(.*)$", line)
            if match:
                name, value = match[1], match[2].strip()
                if name in IMPLIED:
                    continue
                if suffix:
                    value = value.replace(suffix, "@")
                defines.append(name + "=" + value if value else name)
                continue
            match = re.match(r'#include "(.*)"$', line)
            if match:
                source = os.path.relpath(os.path.realpath(match[1]), os.path.realpath(os.path.join(work, "src")))
    if not source:
        sys.exit("no source in " + path)
    return source, defines


def write(name, header, lines):
    with open(os.path.join(DARLING, "lists", name), "w") as out:
        out.write("# Written by darling/tools/import-upstream.py\n")
        for line in header:
            out.write("# " + line + "\n")
        for line in lines:
            out.write(line + "\n")
    print("%-28s %5d" % (name, len(lines)))


def names(path):
    with open(os.path.join(DARLING, "lists", path)) as lines:
        return [line.split("#")[0].strip() for line in lines if line.split("#")[0].strip()]


def blas_common(work, build, commands):
    wanted = set(names("blas-names.txt"))
    objects = {}
    for entry in commands:
        relative = os.path.relpath(entry["file"], build)
        match = re.match(r"(interface|driver/level2|driver/level3|driver/others|kernel)/CMakeFiles/(\w+)\.c$", relative)
        if not match:
            continue
        group, name = match[1], match[2]
        if group == "interface" and re.sub(r"^cblas_", "", name) not in wanted:
            continue
        # no callers: the 3M variants and the batch interface are not part of Accelerate
        if re.search(r"gemm3m|gemm_batch", name):
            continue
        # OpenBLAS's configuration queries
        if group == "driver/others" and name.startswith("openblas_"):
            continue
        if group == "kernel" and "-DTS=" in entry["command"]:
            continue
        source, defines = parse_wrapper(entry["file"], work, None)
        objects[name] = "\t".join([name, source, " ".join(defines)])
    return objects


def check_packing(core, objects):
    """The routines that pack triangular and symmetric matrices have to make the same blocks as those of xGEMM."""
    def size(name):
        match = re.search(r"copy_(\d+)\w*\.[cS]$", objects[name][1])
        return match and match[1]
    for letter in "sdcz":
        outer = letter + "gemm_oncopy"
        inner = letter + "gemm_incopy" if letter + "gemm_incopy" in objects else outer
        for gemm, side in (outer, "o"), (inner, "i"):
            for other in "symm_%sutcopy", "symm_%sltcopy", "trmm_%sunncopy", "trsm_%sunncopy":
                name = letter + other % side
                if name in objects and size(gemm) and size(name) != size(gemm):
                    sys.exit("%s: %s is %s, but %s is %s" % (core, name, objects[name][1], gemm, objects[gemm][1]))


def kernels(work, build, commands, arch, core):
    suffix = "_" + core
    objects, flags = {}, {}
    for entry in commands:
        if not re.search(r"-DTS=%s\b" % suffix, entry["command"]):
            continue
        base, extension = os.path.splitext(os.path.basename(entry["file"]))
        name = base[:-len(suffix)] if base.endswith(suffix) else base
        # the 3M variants of complex multiplication are not used (USE_GEMM3M is not defined)
        if re.search(r"(gemm|symm|hemm)3m", name):
            continue
        if name == "setparam":
            # made from the source by replacing text, see _openblas_table() in sources.cmake
            source, defines = "kernel/setparam-ref.c", []
        else:
            source, defines = parse_wrapper(entry["file"], work, suffix)
            # the sum of products in double precision: this one adds up blocks of 32 in single precision
            if source == "kernel/x86_64/sdot.c" and "DSDOT" in defines:
                source = "kernel/generic/dot.c"
        if arch == "generic":
            # only the tables of x86_64 have these
            if re.search(r"sgemm_direct|gemm_small", name):
                continue
            source = re.sub(r"^kernel/x86_64/(omatcopy_[rc]t\.c)$", r"kernel/arm/\1", source)
            if "x86" in source:
                sys.exit("%s is made from %s, which is not portable" % (name, source))
        objects[name] = [name, source, " ".join(defines)]
        flags[name] = [f for f in entry["command"].split(" -DTS=")[1].split(" -o ")[0].split() if FLAG.match(f)]
    check_packing(core, objects)
    common = min(flags.values(), key=len)
    lines = []
    for name in sorted(objects):
        extra = [f for f in flags[name] if f not in common]
        lines.append("\t".join(objects[name] + ([" ".join(extra)] if extra else [])))
    write("kernel-%s-%s.txt" % (arch, core), ["flags: " + " ".join(common)], lines)


def kernel_config(build, arch, core):
    with open(os.path.join(build, "kernel_config", core, "config_kernel.h")) as config:
        text = config.read()
    # what depends on the compiler or on the operating system is in darling/config/config.h
    text = re.sub(r"(?m)^#define (OS_DARWIN|ARCH_\w+|C_\w+|__64BIT__|FUNDERSCORE|BUNDERSCORE|NEEDBUNDERSCORE|NUM_CORES)\b.*\n",
                  "", text)
    seen, lines = set(), []
    for line in text.splitlines():
        if line.strip() and line.strip() not in seen:
            seen.add(line.strip())
            lines.append(line.rstrip())
    target = os.path.join(DARLING, "config", "kernel")
    os.makedirs(target, exist_ok=True)
    with open(os.path.join(target, "%s-%s.h" % (arch, core)), "w") as out:
        out.write("/* Written by darling/tools/import-upstream.py */\n" + "\n".join(lines) + "\n")


KINDS = {"real": "real", "doublereal": "double", "integer": "integer", "logical": "integer"}


def c_definitions(text):
    """The Fortran routines that a C file translated from Fortran defines: name, kind, number of arguments."""
    # the definitions start at the beginning of a line; the declarations are indented
    for match in re.finditer(r"(?m)^(/\*[^*\n]*\*/ *\w+|[a-z]+) +(\w+)_\(", text):
        kind, name = match[1], match[2]
        depth, commas, position = 1, 0, match.end()
        while depth:
            letter = text[position]
            depth += (letter == "(") - (letter == ")")
            commas += letter == "," and depth == 1
            position += 1
        if not re.match(r"\s*\{", text[position:]):
            continue
        arguments = text[match.end():position - 1].strip()
        count = commas + 1 if arguments and arguments != "void" else 0
        if "Complex" in kind:
            yield name, "complex", count
        elif "Subroutine" in kind or "Character" in kind:
            yield name, "subroutine", count
        elif kind in KINDS:
            yield name, KINDS[kind], count


def blas_interface():
    """The argument counts, from the reference BLAS in Fortran."""
    base = os.path.join(ROOT, "lapack-netlib", "BLAS", "SRC")
    lines = []
    for name in sorted(set(names("blas-names.txt"))):
        path = next((p for p in (os.path.join(base, name + e) for e in (".f", ".f90")) if os.path.exists(p)), None)
        if not path:
            continue
        with open(path) as source:
            text = "\n".join(l for l in source.read().splitlines() if not re.match(r"[*!cC]", l))
        text = re.sub(r"&?\n {5}[^ 0]|&\s*\n", " ", text)
        match = re.search(r"(?im)^\s*(.*?)\b(subroutine|function)\s+%s\s*\(([^)]*)\)" % name, text)
        if not match:
            sys.exit("no definition of %s in %s" % (name, path))
        kind = "subroutine"
        if match[2].lower() == "function":
            kind = match[1].strip().lower()
            if not kind or kind == "real(wp)":
                kind = "real" if name.startswith("s") else "double"
            kind = "complex" if "complex" in kind else {"double precision": "double"}.get(kind, kind)
        count = match[3].count(",") + 1 + (kind == "complex")
        lines.append("%s\t%s\t%d" % (name, kind, count))
    write("blas-interface.txt", [], lines)


def lapack():
    """The C files of the reference LAPACK which define the names, and the files those need."""
    base = os.path.join(ROOT, "lapack-netlib")
    files = {}
    for directory in ("SRC", "SRC/DEPRECATED", "INSTALL"):
        for name in sorted(os.listdir(os.path.join(base, directory))):
            if name.endswith(".c"):
                path = "lapack-netlib/%s/%s" % (directory, name)
                with open(os.path.join(ROOT, path), errors="replace") as source:
                    text = source.read()
                for function, kind, count in c_definitions(text):
                    files.setdefault(function, (path, text, kind, count))
    # in darling/src/lapack.c
    with open(os.path.join(DARLING, "src", "lapack.c")) as source:
        text = source.read()
    for function, kind, count in c_definitions(text):
        files[function] = (None, text, kind, count)

    # a library below LAPACK has these
    blas = set(names("blas-names.txt")) | {"lsame", "xerbla", "xerbla_array"}
    interfaces = dict(line.split(None, 1) for line in names("lapack-names.txt"))
    wanted, done, missing = list(interfaces), {}, []
    while wanted:
        name = wanted.pop()
        if name in done or name in blas:
            continue
        if name not in files:
            missing.append(name)
            continue
        done[name] = files[name]
        wanted += [n for n in re.findall(r"\b([a-z]\w*)_\(", files[name][1]) if n in files]
    print("LAPACK names without a source:", " ".join(sorted(missing)))
    write("lapack.txt", [], sorted({entry[0] for entry in done.values() if entry[0]}))
    write("lapack-interface.txt", [], ["%s\t%s\t%d\t%s" % (name, done[name][2], done[name][3], interfaces.get(name, "-"))
                                       for name in sorted(done)])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", help="keep the configured trees in this directory")
    parser.add_argument("--names-only", action="store_true", help="only the lists that the *-names.txt files decide")
    options = parser.parse_args()
    blas_interface()
    lapack()
    if options.names_only:
        return
    work = options.work or tempfile.mkdtemp(prefix="openblas-import-")
    try:
        shutil.copytree(ROOT, os.path.join(work, "src"), ignore=shutil.ignore_patterns(".git", "darling"), dirs_exist_ok=True)
        generic = os.path.join(work, "src", "kernel", "x86_64", "KERNEL.")
        if not os.path.exists(generic + "GENERIC"):
            shutil.copy(generic + "generic", generic + "GENERIC")
        common = None
        for arch, settings in ARCHS.items():
            build, commands = configure(work, arch)
            for core in settings[5]:
                kernels(work, build, commands, arch, core)
                if arch != "generic":
                    kernel_config(build, arch, core)
            objects = blas_common(work, build, commands)
            if common is None:
                common = objects
            elif common != objects:
                for name in sorted(set(common.items()) ^ set(objects.items())):
                    print("differs on %s: %s" % (arch, name[1]))
        write("blas-common.txt", [], [common[name] for name in sorted(common)])
    finally:
        if not options.work:
            shutil.rmtree(work)


if __name__ == "__main__":
    main()
