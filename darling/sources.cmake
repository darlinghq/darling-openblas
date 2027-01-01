# Copyright (C) 2026 Lubos Dolezel
# SPDX-License-Identifier: BSD-3-Clause
#
# The sources of OpenBLAS as Darling builds them. OpenBLAS makes most of its objects by compiling the same file
# several times with other definitions. The lists in lists/ say which; for each of their lines a small file with the
# definitions and an #include is written to the build directory, which any compiler setup can take as a source.
#
#   openblas_blas_sources(<out-var> <arch>...)        the BLAS for the given slices (x86_64, i386, arm64), for one
#                                                     compile with several -arch options
#   openblas_blas_sources(<out-var> ppc)              the same for 32-bit PowerPC, which has a compiler of its own
#   openblas_lapack_sources(<out-var>)                the reference LAPACK in C
#   openblas_link_interface(<options-var> <files-var> <BLAS|LAPACK> [SYMBOLS <name>...] [ALIASES <line>...])
#                                                     the linker options, and the files they read, that give the
#                                                     library its exported names, and the symbols and aliases (two
#                                                     symbols, the existing one first) given here
#
# The names. Accelerate has every Fortran routine in two interfaces:
#  - the one of CLAPACK, as dgesv_, dgesv, DGESV_ and DGESV: a subroutine returns int (0), a REAL function double,
#  - the one of ACCELERATE_NEW_LAPACK, as dgesv$NEWLAPACK: a subroutine returns nothing, a REAL function float.
# The sources have the types of the second one, so they are compiled under those names, and a generated file has a
# function of the first interface for each routine whose type differs.
#
# The calling directory includes OPENBLAS_INCLUDE_DIRECTORIES before others: OpenBLAS's headers have names like
# common.h and config.h.

set(OPENBLAS_DARLING_DIR "${CMAKE_CURRENT_LIST_DIR}")
get_filename_component(OPENBLAS_DIR "${CMAKE_CURRENT_LIST_DIR}" DIRECTORY)

set(OPENBLAS_INCLUDE_DIRECTORIES "${OPENBLAS_DARLING_DIR}/config" "${OPENBLAS_DARLING_DIR}/src" "${OPENBLAS_DIR}")

set(OPENBLAS_KERNELS_x86_64 CORE2 SANDYBRIDGE HASWELL ZEN SKYLAKEX)
set(OPENBLAS_KERNELS_i386 PRESCOTT NEHALEM)
set(OPENBLAS_KERNELS_arm64 ARMV8)
set(OPENBLAS_KERNELS_ppc GENERIC)
set(OPENBLAS_MACRO_x86_64 __x86_64__)
set(OPENBLAS_MACRO_i386 __i386__)
set(OPENBLAS_MACRO_arm64 __aarch64__)
set(OPENBLAS_MACRO_ppc __ppc__)

# Not debugged in practice, and the debugging information would be several times the size of the code
set(OPENBLAS_COMPILE_FLAGS "-w -g0")

# Writes the file only when that changes it, so that a new configure does not rebuild everything
function(_openblas_write path content)
	if (EXISTS "${path}")
		file(READ "${path}" old)
		if (old STREQUAL content)
			return()
		endif ()
	endif ()
	file(WRITE "${path}" "${content}")
endfunction()

# _openblas_list(<out-var> <file>): the lines of a list, without the comments
function(_openblas_list out file)
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OPENBLAS_DARLING_DIR}/lists/${file}")
	file(STRINGS "${OPENBLAS_DARLING_DIR}/lists/${file}" lines REGEX "^[^#]")
	set(${out} "${lines}" PARENT_SCOPE)
endfunction()

# _openblas_object(<out-var> <directory> <line> <suffix> <prologue> <epilogue> <flags>): the file for a line of a list
function(_openblas_object out dir line suffix prologue epilogue flags)
	string(REPLACE "\t" ";" fields "${line};;;")
	list(GET fields 0 name)
	list(GET fields 1 source)
	list(GET fields 2 definitions)
	list(GET fields 3 extra_flags)
	get_filename_component(extension "${source}" EXT)
	set(symbol "${name}${suffix}")

	set(fortran "${symbol}_")
	if (source MATCHES "^interface/" AND name IN_LIST OPENBLAS_BLAS_ROUTINES)
		set(fortran "${name}$NEWLAPACK")
	endif ()
	set(text "${prologue}")
	string(APPEND text "#define ASMNAME _${symbol}\n#define ASMFNAME _${symbol}_\n#define NAME ${fortran}\n#define CNAME ${symbol}\n"
		"#define CHAR_NAME \"${symbol}_\"\n#define CHAR_CNAME \"${symbol}\"\n")
	string(REPLACE " " ";" definitions "${definitions}")
	foreach (definition IN LISTS definitions)
		string(REPLACE "@" "${suffix}" definition "${definition}")
		string(REGEX REPLACE "=" " " definition "${definition}")
		string(APPEND text "#define ${definition}\n")
	endforeach ()
	if ("CBLAS" IN_LIST definitions AND NOT name MATCHES "^cblas_[sd]gemv$")
		# OpenBLAS has a fourth transposition, conjugation alone.
		#
		# QUIRK: in Accelerate that value (114) is a wrong argument, but cblas_sgemv() and cblas_dgemv() take it as
		# no transposition. Not documented. Evidence: black-box observation on macOS 26.7.3 (tier 2).
		# Test: testWrongArguments() in tests/src/accelerate_blas_interface.c of Darling
		string(APPEND text "#include \"cblas.h\"\n#define CblasConjNoTrans ((enum CBLAS_TRANSPOSE)-1)\n")
	endif ()
	string(APPEND text "#include \"${source}\"\n${epilogue}")

	set(path "${dir}/${name}${extension}")
	_openblas_write("${path}" "${text}")
	if (extra_flags)
		string(APPEND flags " ${extra_flags}")
	endif ()
	# The dependencies the compiler writes for several slices at once are those of the last one only
	set_source_files_properties("${path}" PROPERTIES
		COMPILE_FLAGS "${OPENBLAS_COMPILE_FLAGS} ${flags}"
		PPC_COMPILE_FLAGS "-g0"
		OBJECT_DEPENDS "${OPENBLAS_DIR}/${source}")
	set(${out} "${path}" PARENT_SCOPE)
endfunction()

# The table of a kernel set. OpenBLAS keeps it as a template with the letters TS in place of the name of the set.
function(_openblas_table out dir arch core prologue epilogue flags)
	set(header "")
	foreach (part IN ITEMS common_level1.h common_level2.h common_level3.h common_lapack.h)
		file(READ "${OPENBLAS_DIR}/${part}" text)
		# the prototypes, with the name of the set after each function name
		string(REGEX REPLACE " *\\(" "_${core}(" text "${text}")
		string(APPEND header "${text}\n")
	endforeach ()
	_openblas_write("${dir}/kernel_${core}.h" "${header}")

	file(READ "${OPENBLAS_DIR}/kernel/setparam-ref.c" text)
	string(REPLACE "#include \"kernelTS.h\"" "#include \"${dir}/kernel_${core}.h\"" text "${text}")
	string(REPLACE "TS" "_${core}" text "${text}")
	_openblas_write("${dir}/setparam.c" "${prologue}${text}\n${epilogue}")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OPENBLAS_DIR}/kernel/setparam-ref.c")
	set_source_files_properties("${dir}/setparam.c" PROPERTIES
		COMPILE_FLAGS "${OPENBLAS_COMPILE_FLAGS} ${flags}" PPC_COMPILE_FLAGS "-g0")
	set(${out} "${dir}/setparam.c" PARENT_SCOPE)
endfunction()

function(openblas_blas_sources out)
	set(base "${CMAKE_CURRENT_BINARY_DIR}/openblas")
	set(sources "")

	_openblas_old_interface(path blas-interface.txt)
	list(APPEND sources "${path}")
	set(own threads.c memory.c cpu.c)
	list(TRANSFORM own PREPEND "${OPENBLAS_DARLING_DIR}/src/")
	list(APPEND sources ${own})

	_openblas_list(interface blas-interface.txt)
	list(TRANSFORM interface REPLACE "\t.*" "" OUTPUT_VARIABLE OPENBLAS_BLAS_ROUTINES)
	_openblas_list(lines blas-common.txt)
	# built by OpenBLAS in a way of its own
	list(APPEND lines "blas_l1_thread\tdriver/others/blas_l1_thread.c" "divtable\tdriver/others/divtable.c")
	foreach (line IN LISTS lines)
		_openblas_object(path "${base}/common" "${line}" "" "#include \"openblas_darling.h\"\n" "" "")
		list(APPEND sources "${path}")
	endforeach ()

	foreach (arch IN LISTS ARGN)
		set(list_arch ${arch})
		if (arch STREQUAL "ppc")
			set(list_arch generic)
		endif ()
		foreach (core IN LISTS OPENBLAS_KERNELS_${arch})
			set(list "kernel-${list_arch}-${core}.txt")
			file(STRINGS "${OPENBLAS_DARLING_DIR}/lists/${list}" flags REGEX "^# flags:")
			string(REGEX REPLACE "^# flags: *" "" flags "${flags}")
			if (arch STREQUAL "ppc")
				# the list of the C kernels was made on another architecture
				set(flags "")
			else ()
				# an option of one slice only, as the same command compiles the others
				string(REGEX REPLACE "(^| )-" "\\1-Xarch_${arch} -" flags "${flags}")
			endif ()
			set(prologue "#if defined(${OPENBLAS_MACRO_${arch}})\n#include \"openblas_darling.h\"\n#define BUILD_KERNEL\n")
			string(APPEND prologue "#define KERNEL_CONFIG \"kernel/${arch}-${core}.h\"\n#define TABLE_NAME gotoblas_${core}\n#define TS _${core}\n")
			_openblas_list(lines "${list}")
			foreach (line IN LISTS lines)
				if (line MATCHES "^setparam\t")
					string(REPLACE "#define TS _${core}\n" "" table_prologue "${prologue}")
					_openblas_table(path "${base}/${arch}-${core}" ${arch} ${core} "${table_prologue}" "#endif\n" "${flags}")
				else ()
					if (NOT arch STREQUAL "ppc")
						string(REGEX REPLACE "\t-([^\t]*)$" "\t-Xarch_${arch} -\\1" line "${line}")
					endif ()
					_openblas_object(path "${base}/${arch}-${core}" "${line}" "_${core}" "${prologue}" "#endif\n" "${flags}")
				endif ()
				list(APPEND sources "${path}")
			endforeach ()
		endforeach ()
	endforeach ()
	set(${out} "${sources}" PARENT_SCOPE)
endfunction()

# _openblas_old_interface(<out-var> <list>): the functions of the CLAPACK interface that differ from the new one
function(_openblas_old_interface out list)
	_openblas_list(lines "${list}")
	set(text "/* Made from darling/lists/${list} by darling/sources.cmake */\n\n")
	foreach (line IN LISTS lines)
		string(REPLACE "\t" ";" fields "${line}")
		list(GET fields 0 name)
		list(GET fields 1 kind)
		list(GET fields 2 count)
		if (NOT kind MATCHES "^(subroutine|real)$" OR line MATCHES "\t(-|new)$")
			continue ()
		endif ()
		set(types "void")
		set(parameters "void")
		set(arguments "")
		if (count GREATER 0)
			set(types "")
			set(parameters "")
			foreach (i RANGE 1 ${count})
				list(APPEND types "void *")
				list(APPEND parameters "void *a${i}")
				list(APPEND arguments "a${i}")
			endforeach ()
			string(REPLACE ";" ", " types "${types}")
			string(REPLACE ";" ", " parameters "${parameters}")
			string(REPLACE ";" ", " arguments "${arguments}")
		endif ()
		if (kind STREQUAL "real")
			string(APPEND text "float ${name}$NEWLAPACK(${types});\ndouble ${name}_(${parameters}) { return ${name}$NEWLAPACK(${arguments}); }\n")
		else ()
			string(APPEND text "void ${name}$NEWLAPACK(${types});\nint ${name}_(${parameters}) { ${name}$NEWLAPACK(${arguments}); return 0; }\n")
		endif ()
	endforeach ()
	get_filename_component(file "${list}" NAME_WE)
	set(path "${CMAKE_CURRENT_BINARY_DIR}/openblas/${file}-old.c")
	_openblas_write("${path}" "${text}")
	set_source_files_properties("${path}" PROPERTIES COMPILE_FLAGS "${OPENBLAS_COMPILE_FLAGS}" PPC_COMPILE_FLAGS "-g0")
	set(${out} "${path}" PARENT_SCOPE)
endfunction()

function(openblas_lapack_sources out)
	# the new names
	set(names "")
	foreach (list IN ITEMS blas-interface.txt lapack-interface.txt)
		_openblas_list(lines ${list})
		foreach (line IN LISTS lines)
			if (NOT line MATCHES "\t-$")
				string(REGEX REPLACE "\t.*" "" name "${line}")
				string(APPEND names "#define ${name}_ ${name}$NEWLAPACK\n")
			endif ()
		endforeach ()
	endforeach ()
	string(REPLACE "chla_transtype_ chla_transtype$NEWLAPACK" "chla_transtype_ openblas_darling_chla_transtype" names "${names}")
	set(header "${CMAKE_CURRENT_BINARY_DIR}/openblas/lapack_names.h")
	_openblas_write("${header}" "/* Made from darling/lists by darling/sources.cmake */\n${names}")

	_openblas_list(sources lapack.txt)
	list(TRANSFORM sources PREPEND "${OPENBLAS_DIR}/")
	list(APPEND sources "${OPENBLAS_DARLING_DIR}/src/lapack.c")
	set_source_files_properties(${sources} PROPERTIES
		COMPILE_FLAGS "${OPENBLAS_COMPILE_FLAGS} -include ${header}"
		PPC_COMPILE_FLAGS "-g0 -include ${header}"
		OBJECT_DEPENDS "${header}")
	_openblas_old_interface(path lapack-interface.txt)
	list(APPEND sources "${path}")
	set(${out} "${sources}" PARENT_SCOPE)
endfunction()

function(openblas_link_interface options files library)
	cmake_parse_arguments(I "" "" "SYMBOLS;ALIASES" ${ARGN})
	set(aliases "")
	set(exports "")
	foreach (symbol IN LISTS I_SYMBOLS)
		string(APPEND exports "_${symbol}\n")
	endforeach ()
	foreach (line IN LISTS I_ALIASES)
		string(APPEND aliases "${line}\n")
	endforeach ()
	if (library STREQUAL "BLAS")
		_openblas_list(names blas-names.txt)
		foreach (name IN LISTS names)
			if (name MATCHES "^.axpby$")
				# the catlas_ functions are the other form of these
				string(APPEND aliases "_${name}_ _${name}$NEWLAPACK\n")
			elseif (NOT name MATCHES "^.dot[cu]$")
				string(APPEND exports "_cblas_${name}\n")
				string(APPEND aliases "_cblas_${name} _cblas_${name}$NEWLAPACK\n")
			endif ()
		endforeach ()
		_openblas_list(lines blas-interface.txt)
	else ()
		_openblas_list(lines lapack-interface.txt)
	endif ()
	foreach (line IN LISTS lines)
		string(REPLACE "\t" ";" fields "${line}")
		list(GET fields 0 name)
		list(GET fields 1 kind)
		if (line MATCHES "\t-$")
			continue ()
		endif ()
		string(APPEND exports "_${name}$NEWLAPACK\n")
		if (line MATCHES "\tnew$")
			continue ()
		endif ()
		if (name STREQUAL "chla_transtype")
			# CLAPACK gave names that have an underscore already two more
			string(APPEND aliases "_${name}_ _${name}__\n_${name}_ _CHLA_TRANSTYPE__\n")
			continue ()
		endif ()
		string(TOUPPER "${name}" upper)
		if (kind MATCHES "^(subroutine|real)$")
			set(target "_${name}_")
			string(APPEND exports "_${name}_\n")
		else ()
			set(target "_${name}$NEWLAPACK")
			string(APPEND aliases "${target} _${name}_\n")
		endif ()
		string(APPEND aliases "${target} _${name}\n${target} _${upper}\n${target} _${upper}_\n")
	endforeach ()
	string(REGEX REPLACE "(^|\n)[^ \n]+ " "\\1" alias_names "${aliases}")
	set(dir "${CMAKE_CURRENT_BINARY_DIR}/openblas")
	_openblas_write("${dir}/aliases.txt" "${aliases}")
	_openblas_write("${dir}/exports.txt" "${exports}${alias_names}")
	set(${options} -alias_list "${dir}/aliases.txt" -exported_symbols_list "${dir}/exports.txt" PARENT_SCOPE)
	set(${files} "${dir}/aliases.txt" "${dir}/exports.txt" PARENT_SCOPE)
endfunction()
