# libgs_c: the freestanding C library and crt0 that generated goose
# programs link instead of the system libc. Linux x86-64 only; the
# parent CMakeLists.txt adds this directory just on that host.

enable_language(ASM)

# The artifacts live under build/libgs_c/<target>/ (design, 4.2). The parent
# CMakeLists.txt adds this directory only on hosts that build the library;
# cmake/targets.cmake names that host's target in GS_HOST_TARGET.
if(NOT GS_HOST_TARGET)
    message(FATAL_ERROR
        "GS_HOST_TARGET is empty: cmake/targets.cmake names no target for this host")
endif()
set(GS_LIBC_OUT "${CMAKE_BINARY_DIR}/libgs_c/${GS_HOST_TARGET}")
file(MAKE_DIRECTORY "${GS_LIBC_OUT}")

# stddef.h, stdarg.h and the other compiler headers are not copied into
# libgs_c (design, 5.1): with -nostdinc they come from the internal
# include directory of the compiler that builds the library.
execute_process(
    COMMAND ${CMAKE_C_COMPILER} -print-file-name=include
    OUTPUT_VARIABLE GS_CC_INCLUDE
    OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT IS_DIRECTORY "${GS_CC_INCLUDE}")
    message(FATAL_ERROR
        "cannot locate the internal include directory of ${CMAKE_C_COMPILER}")
endif()

# The compiler's own include directory is implicit to CMake, which drops
# it from include directories; -nostdinc still needs it, so both -isystem
# flags go into one SHELL option: CMake also deduplicates separate
# -isystem entries in a compile-options list.
set(GS_C_INCLUDE_FLAGS
    -nostdinc
    -isystem ${GS_CC_INCLUDE}
    -isystem ${CMAKE_CURRENT_SOURCE_DIR}/include)
string(REPLACE ";" " " GS_C_INCLUDE_LINE "${GS_C_INCLUDE_FLAGS}")

# Global Constraints: one flag set for the library, the runtime and the
# programs built in the freestanding profile.
set(GS_C_CFLAGS
    -std=c11
    -ffreestanding
    -fno-builtin
    -fno-stack-protector
    -U_FORTIFY_SOURCE
    -fno-pic
    -fno-pie
    -fno-asynchronous-unwind-tables
    -fno-unwind-tables
    -fcf-protection=none
    -fno-ident
    -ftls-model=local-exec
    -ffunction-sections
    -fdata-sections
    -ffp-contract=off
    -Wall
    -Wextra)

# The host archive is built from the target profile itself: the same
# GS_TARGET_<stem>_LIB_SOURCES that cmake/targets.cmake generates from
# src/targets.json, so the library build and the profiles can never list
# different sources (targets_test.py pins that no literal list returns).
string(TOUPPER "${GS_HOST_TARGET}" GS_HOST_STEM)
string(REPLACE "-" "_" GS_HOST_STEM "${GS_HOST_STEM}")
add_library(libgs_c STATIC ${GS_TARGET_${GS_HOST_STEM}_LIB_SOURCES})
# The target is libgs_c, the archive is libgs_c.a in the target directory
# under the build directory. The `$<0:>` suffix pins that directory even on
# a multi-config generator, which would otherwise append the configuration
# subdirectory to a set output directory: the layout is
# build/libgs_c/<target>/ on every generator, which is what FindGsLibc and
# scripts/package_release.py look for. crt0.o and the manifest are written
# by custom commands to absolute paths, so no generator appends a config
# directory to them.
set_target_properties(libgs_c PROPERTIES
    OUTPUT_NAME gs_c
    ARCHIVE_OUTPUT_DIRECTORY "${GS_LIBC_OUT}/$<0:>")
# -nostdinc first, then the compiler headers and ours.
target_compile_options(libgs_c PRIVATE
    "SHELL:${GS_C_INCLUDE_LINE}"
    ${GS_C_CFLAGS})
# internal.h is private to libgs_c, so its directory is not a public
# include directory: the compiler gets it as a plain -I.
target_include_directories(libgs_c PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# The vendored musl sources include "<features.h>" (the local shim that
# defines hidden) and "libm.h" by name; -I makes the angle include find
# the shim before any compiler header directory.
target_include_directories(libgs_c PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/math/musl")

# crt0.o is built only from the target's crt0_src: __gs_start_c and
# environ must live in libgs_c.a so that the manifest lists them.
set(GS_CRT0 "${GS_LIBC_OUT}/crt0.o")
add_custom_command(
    OUTPUT "${GS_CRT0}"
    COMMAND ${CMAKE_C_COMPILER} ${GS_C_INCLUDE_FLAGS} ${GS_C_CFLAGS}
            -c "${CMAKE_CURRENT_SOURCE_DIR}/${GS_TARGET_${GS_HOST_STEM}_CRT0_SRC}"
            -o "${GS_CRT0}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${GS_TARGET_${GS_HOST_STEM}_CRT0_SRC}" "${CMAKE_C_COMPILER}"
    COMMENT "Building crt0.o")
add_custom_target(libgs_c-crt0 ALL DEPENDS "${GS_CRT0}")

# libgs_c.sym lists the public symbols of the archive; only
# test/freestanding/check.py reads the manifest. The pipeline needs a
# shell: CMake does not run pipes itself. The generation is a POST_BUILD
# step of the archive itself: any build that rewrites libgs_c.a - the
# default full build and a targeted
# `cmake --build build --target libgs_c` alike - refreshes the manifest
# right after the archive, so the manifest can never lag a fresh library
# (the former ALL custom target did not run on targeted builds).
add_custom_command(TARGET libgs_c POST_BUILD
    COMMAND sh -c "nm -g --defined-only $<TARGET_FILE:libgs_c> | awk 'NF==3 && $2 ~ /^[A-Za-z]$/ {print $3}' | sort -u > ${GS_LIBC_OUT}/libgs_c.sym"
    VERBATIM
    COMMENT "Writing libgs_c.sym")

# Nothing regenerates the manifest when the archive is up to date and the
# file was deleted by hand, so an ALL target runs the check script on
# every build and fails with the recovery command on a missing or stale
# manifest (equal timestamps pass). A dependency, not a POST_BUILD hook:
# the check must also run when the archive itself was not rebuilt.
add_custom_target(libgs_c-sym-check ALL
    COMMAND ${CMAKE_COMMAND}
        -DSYM=${GS_LIBC_OUT}/libgs_c.sym
        -DARCHIVE=$<TARGET_FILE:libgs_c>
        -P "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/libgs_c_sym_check.cmake"
    VERBATIM
    COMMENT "Checking libgs_c.sym")
add_dependencies(libgs_c-sym-check libgs_c)

# Non-host targets: cmake/libgs_c_cross.cmake assembles their archives,
# crt0.o and manifests with each target's own compiler through custom
# commands (one project, one CMAKE_C_COMPILER, so no add_library for
# them). GS_EXTRA_TARGETS names the targets to add; a target whose
# compiler is not installed is skipped with a status line and stays out
# of ALL, leaving the host build untouched. The source-list invariants
# run before that lookup, so even an image without the cross gcc refuses
# a stage list that left the target's profile.
include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/libgs_c_cross.cmake")

set(GS_EXTRA_TARGETS "aarch64-linux;aarch64-none;esp32-none" CACHE STRING
    "Non-host targets whose libgs_c artifacts this build assembles")
# A build tree configured before the bare target existed keeps its old
# cache value even though the default above now names it. The bare
# acceptance is a mandatory CI gate, so make the target unconditional
# instead of letting a stale cache silently drop it.
list(FIND GS_EXTRA_TARGETS "aarch64-none" gs_bare_target_index)
if(gs_bare_target_index EQUAL -1)
    list(APPEND GS_EXTRA_TARGETS "aarch64-none")
endif()
# riscv32-none is frozen (design, section 8): it stays a target table
# entry and keeps the branch below, but the default build no longer
# assembles it. A tree configured before S6 still holds the old default
# in its cache, so migrate exactly that value; an explicit
# -DGS_EXTRA_TARGETS="riscv32-none" is left alone and still builds it.
if(GS_EXTRA_TARGETS STREQUAL "aarch64-linux;aarch64-none;riscv32-none")
    list(REMOVE_ITEM GS_EXTRA_TARGETS "riscv32-none")
    list(APPEND GS_EXTRA_TARGETS "esp32-none")
    set(GS_EXTRA_TARGETS "${GS_EXTRA_TARGETS}" CACHE STRING
        "Non-host targets whose libgs_c artifacts this build assembles"
        FORCE)
endif()
set(GS_AARCH64_CC "aarch64-linux-gnu-gcc" CACHE STRING
    "The compiler program for the aarch64 targets")
find_program(GS_AARCH64_CC_PROGRAM "${GS_AARCH64_CC}")
# riscv32-none builds with the ESP-IDF RISC-V gcc
# (riscv32-esp-elf-gcc), whose -dumpmachine is riscv32-esp-elf; the
# cross rule checks the arch prefix only for os "none".
set(GS_RISCV32_CC "riscv32-esp-elf-gcc" CACHE STRING
    "The compiler program for the riscv32-none target")
find_program(GS_RISCV32_CC_PROGRAM "${GS_RISCV32_CC}")
# esp32-none builds with the ESP-IDF Xtensa gcc
# (xtensa-esp32-elf-gcc), whose -dumpmachine is xtensa-esp-elf; the
# cross rule checks the arch prefix only for os "none".
set(GS_XTENSA_CC "xtensa-esp32-elf-gcc" CACHE STRING
    "The compiler program for the esp32-none target")
find_program(GS_XTENSA_CC_PROGRAM "${GS_XTENSA_CC}")
# x86_64-windows builds with the mingw-w64 gcc; the cross rule matches
# its triple by "mingw32", the spelling mingw uses for windows.
set(GS_MINGW_CC "x86_64-w64-mingw32-gcc" CACHE STRING
    "The compiler program for the x86_64-windows target")
find_program(GS_MINGW_CC_PROGRAM "${GS_MINGW_CC}")

foreach(gs_extra ${GS_EXTRA_TARGETS})
    if(gs_extra STREQUAL GS_HOST_TARGET)
        # The host target's archive is the add_library() above.
        continue()
    endif()
    if(gs_extra STREQUAL "aarch64-linux")
        gs_check_target_sources("${gs_extra}" "${GS_AARCH64_STAGE_SOURCES}")
        if(NOT GS_AARCH64_CC_PROGRAM)
            message(STATUS "aarch64-linux skipped: no ${GS_AARCH64_CC}")
            continue()
        endif()
        gs_build_libc_for_target("${gs_extra}" "${GS_AARCH64_CC_PROGRAM}"
            "${GS_AARCH64_STAGE_SOURCES}"
            "${CMAKE_BINARY_DIR}/libgs_c/${gs_extra}")
    elseif(gs_extra STREQUAL "aarch64-none")
        # The bare target builds its own core subset, not the Linux
        # stage list: no syscalls, no threads, no stdio, and errno is a
        # static int (core/errno_bare.c). Its crt0 pairs with the
        # link.ld beside it, which the generic cross rule copies out.
        gs_check_target_sources("${gs_extra}"
            "${GS_TARGET_AARCH64_NONE_LIB_SOURCES}")
        if(NOT GS_AARCH64_CC_PROGRAM)
            message(STATUS "aarch64-none skipped: no ${GS_AARCH64_CC}")
            continue()
        endif()
        gs_build_libc_for_target("${gs_extra}" "${GS_AARCH64_CC_PROGRAM}"
            "${GS_TARGET_AARCH64_NONE_LIB_SOURCES}"
            "${CMAKE_BINARY_DIR}/libgs_c/${gs_extra}")
    elseif(gs_extra STREQUAL "riscv32-none")
        # RV32IMC bare core: the same five-source subset with
        # math/sqrt_soft.c instead of math/core.c, which pulls soft-float
        # libgcc helpers on a machine without an FPU. The link.ld beside
        # crt0.S is the qemu-virt map (arch/riscv32).
        gs_check_target_sources("${gs_extra}"
            "${GS_TARGET_RISCV32_NONE_LIB_SOURCES}")
        if(NOT GS_RISCV32_CC_PROGRAM)
            message(STATUS "riscv32-none skipped: no ${GS_RISCV32_CC}")
            continue()
        endif()
        gs_build_libc_for_target("${gs_extra}" "${GS_RISCV32_CC_PROGRAM}"
            "${GS_TARGET_RISCV32_NONE_LIB_SOURCES}"
            "${CMAKE_BINARY_DIR}/libgs_c/${gs_extra}")
    elseif(gs_extra STREQUAL "esp32-none")
        # Xtensa LX6 bare core: the same five-source subset, with the
        # software sqrt because the LX6 FPU is single-precision and rfr
        # needs CP0, which crt0 enables before main. The link.ld beside
        # crt0.S is the provisional ESP32 map (IROM 0x400D0020, DROM
        # 0x3F400020 for .rodata, DRAM 0x3FFB0000); Task 4 measures it
        # and owns corrections.
        gs_check_target_sources("${gs_extra}"
            "${GS_TARGET_ESP32_NONE_LIB_SOURCES}")
        if(NOT GS_XTENSA_CC_PROGRAM)
            message(STATUS "esp32-none skipped: no ${GS_XTENSA_CC}")
            continue()
        endif()
        gs_build_libc_for_target("${gs_extra}" "${GS_XTENSA_CC_PROGRAM}"
            "${GS_TARGET_ESP32_NONE_LIB_SOURCES}"
            "${CMAKE_BINARY_DIR}/libgs_c/${gs_extra}")
    elseif(gs_extra STREQUAL "x86_64-windows")
        # The windows PE target builds the full lib_sources of its
        # profile: at S8 Task 2 that is the windows glue alone (the
        # argv builder, the exit, the emutls provider); the layer
        # tasks grow the list in src/targets.json. Skipped cleanly
        # without mingw, like every other cross target.
        gs_check_target_sources("${gs_extra}"
            "${GS_TARGET_X86_64_WINDOWS_LIB_SOURCES}")
        if(NOT GS_MINGW_CC_PROGRAM)
            message(STATUS "x86_64-windows skipped: no ${GS_MINGW_CC}")
            continue()
        endif()
        gs_build_libc_for_target("${gs_extra}" "${GS_MINGW_CC_PROGRAM}"
            "${GS_TARGET_X86_64_WINDOWS_LIB_SOURCES}"
            "${CMAKE_BINARY_DIR}/libgs_c/${gs_extra}")
        gs_probe_windows_link("${GS_MINGW_CC_PROGRAM}"
            "${CMAKE_BINARY_DIR}/libgs_c/${gs_extra}")
    else()
        message(FATAL_ERROR
            "GS_EXTRA_TARGETS names ${gs_extra}, which has no cross recipe "
            "yet: the bare-metal port adds it")
    endif()
endforeach()
