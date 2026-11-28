# Cross assembly of the libgs_c artifacts (design, 4.2). One CMake
# project carries one CMAKE_C_COMPILER, so a non-host target cannot be
# another add_library(): its archive, crt0.o and manifest are built by
# custom commands that run the target's own compiler from
# cmake/targets.cmake. The host target keeps add_library(libgs_c STATIC
# ...) in src/libgs_c/CMakeLists.txt, where $<TARGET_FILE:libgs_c> feeds
# libgs_c-sym-check and `cmake --build --target libgs_c` keeps working.

# The first stage of the aarch64-linux port: the arch-neutral core files
# that compile for aarch64 as they are. The port tasks 7-9 grow this
# list to GS_TARGET_AARCH64_LINUX_LIB_SOURCES; task 11 checks the
# equality, so until then gs_build_libc_for_target only requires the
# stage list to stay a subset of the target's lib_sources. The test
# libc_discover_test.py parses this one line, so it stays a single
# literal.
set(GS_AARCH64_STAGE_SOURCES "core/strings.c;core/qsort.c;core/builtins.c")

# gs_build_libc_for_target(<target> <cc> <src-list> <out-dir>):
# assembles <out-dir>/libgs_c.a, <out-dir>/crt0.o and
# <out-dir>/libgs_c.sym with <cc>. <src-list> holds paths relative to
# src/libgs_c, in the shape cmake/targets.cmake lists lib_sources, and
# must be a subset of the target's lib_sources and present in the tree
# (checked at configure: an unserved source would silently widen or
# narrow what the target archive claims). Objects are named
# `<dir>_<base>.o`: `ar` stores base names only, so os/linux/file.c and
# stdio/file.c would otherwise collide as file.c.o inside one archive.
# The compile line mirrors the host build: the target's own cflags plus
# -nostdinc, the compiler's internal headers, libgs_c's public headers
# and the two private include directories. The archive tools come from
# the same triplet prefix as a *-gcc name; a bare cc name keeps the
# host tools, which is what the host would get anyway.
function(gs_build_libc_for_target target cc sources out_dir)
    string(TOUPPER "${target}" stem)
    string(REPLACE "-" "_" stem "${stem}")
    foreach(field CFLAGS CRT0_SRC LIB_SOURCES)
        if(NOT DEFINED GS_TARGET_${stem}_${field})
            message(FATAL_ERROR
                "target ${target}: no GS_TARGET_${stem}_${field}; is "
                "cmake/targets.cmake included?")
        endif()
    endforeach()
    foreach(src ${sources})
        if(NOT src IN_LIST GS_TARGET_${stem}_LIB_SOURCES)
            message(FATAL_ERROR
                "the ${target} source list names ${src}, which is not in "
                "GS_TARGET_${stem}_LIB_SOURCES")
        endif()
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${src}")
            message(FATAL_ERROR
                "the ${target} source list names ${src}, which is not in "
                "src/libgs_c yet")
        endif()
    endforeach()

    execute_process(
        COMMAND ${cc} -print-file-name=include
        OUTPUT_VARIABLE gs_cross_cc_include
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT IS_DIRECTORY "${gs_cross_cc_include}")
        message(FATAL_ERROR
            "cannot locate the internal include directory of ${cc}")
    endif()
    # The host build's include set (src/libgs_c/CMakeLists.txt):
    # -nostdinc, the compiler headers, the public headers, then the two
    # private directories - internal.h at the root and the musl shim
    # that the vendored math files pull in once they join a stage list.
    set(gs_cross_include_flags
        -nostdinc
        -isystem ${gs_cross_cc_include}
        -isystem ${CMAKE_CURRENT_SOURCE_DIR}/include
        -I${CMAKE_CURRENT_SOURCE_DIR}
        -I${CMAKE_CURRENT_SOURCE_DIR}/math/musl)

    if("${cc}" MATCHES "^(.*)-gcc$")
        set(gs_cross_tools "${CMAKE_MATCH_1}-")
    else()
        set(gs_cross_tools "")
    endif()

    file(MAKE_DIRECTORY "${out_dir}")
    set(gs_cross_objs "")
    foreach(src ${sources})
        string(REPLACE "/" "_" gs_cross_obj "${src}.o")
        set(gs_cross_obj_path "${out_dir}/${gs_cross_obj}")
        add_custom_command(
            OUTPUT "${gs_cross_obj_path}"
            COMMAND ${cc} ${gs_cross_include_flags}
                    ${GS_TARGET_${stem}_CFLAGS}
                    -c "${CMAKE_CURRENT_SOURCE_DIR}/${src}"
                    -o "${gs_cross_obj_path}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${src}" "${cc}"
            COMMENT "Building ${gs_cross_obj} for ${target}")
        list(APPEND gs_cross_objs "${gs_cross_obj_path}")
    endforeach()

    set(gs_cross_crt0 "${out_dir}/crt0.o")
    set(gs_cross_crt0_src "${CMAKE_CURRENT_SOURCE_DIR}/${GS_TARGET_${stem}_CRT0_SRC}")
    if(NOT EXISTS "${gs_cross_crt0_src}")
        message(FATAL_ERROR
            "target ${target}: crt0_src ${GS_TARGET_${stem}_CRT0_SRC} is "
            "not in src/libgs_c yet")
    endif()
    add_custom_command(
        OUTPUT "${gs_cross_crt0}"
        COMMAND ${cc} ${gs_cross_include_flags}
                ${GS_TARGET_${stem}_CFLAGS}
                -c "${gs_cross_crt0_src}" -o "${gs_cross_crt0}"
        DEPENDS "${gs_cross_crt0_src}" "${cc}"
        COMMENT "Building ${target} crt0.o")

    set(gs_cross_archive "${out_dir}/libgs_c.a")
    add_custom_command(
        OUTPUT "${gs_cross_archive}"
        # qc appends to an existing archive, so a rebuild must start
        # from nothing; ranlib then writes the symbol index.
        COMMAND ${CMAKE_COMMAND} -E rm -f "${gs_cross_archive}"
        COMMAND ${gs_cross_tools}ar qc "${gs_cross_archive}" ${gs_cross_objs}
        COMMAND ${gs_cross_tools}ranlib "${gs_cross_archive}"
        DEPENDS ${gs_cross_objs}
        COMMENT "Archiving ${target} libgs_c.a")

    # The same manifest pipeline as the host's POST_BUILD step: public
    # defined symbols, one per line, sorted, unique.
    set(gs_cross_sym "${out_dir}/libgs_c.sym")
    add_custom_command(
        OUTPUT "${gs_cross_sym}"
        COMMAND sh -c "${gs_cross_tools}nm -g --defined-only ${gs_cross_archive} | awk 'NF==3 && $2 ~ /^[A-Za-z]$/ {print $3}' | sort -u > ${gs_cross_sym}"
        VERBATIM
        DEPENDS "${gs_cross_archive}"
        COMMENT "Writing ${target} libgs_c.sym")

    add_custom_target(libgs_c-${target} ALL
        DEPENDS "${gs_cross_archive}" "${gs_cross_crt0}" "${gs_cross_sym}")
endfunction()
