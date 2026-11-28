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

add_library(libgs_c STATIC
    arch/x86_64/setjmp.S
    arch/x86_64/sigreturn.S
    arch/x86_64/start.c
    arch/x86_64/syscall.S
    arch/x86_64/thread_start.S
    core/builtins.c
    core/errno.c
    core/malloc.c
    core/qsort.c
    core/strings.c
    math/core.c
    math/musl/__cos.c
    math/musl/__cosdf.c
    math/musl/__expo2.c
    math/musl/__expo2f.c
    math/musl/__math_divzero.c
    math/musl/__math_divzerof.c
    math/musl/__math_invalid.c
    math/musl/__math_invalidf.c
    math/musl/__math_oflow.c
    math/musl/__math_oflowf.c
    math/musl/__math_uflow.c
    math/musl/__math_uflowf.c
    math/musl/__math_xflow.c
    math/musl/__math_xflowf.c
    math/musl/__rem_pio2.c
    math/musl/__rem_pio2_large.c
    math/musl/__rem_pio2f.c
    math/musl/__sin.c
    math/musl/__sindf.c
    math/musl/__tan.c
    math/musl/__tandf.c
    math/musl/acos.c
    math/musl/acosf.c
    math/musl/asin.c
    math/musl/asinf.c
    math/musl/atan.c
    math/musl/atan2.c
    math/musl/atan2f.c
    math/musl/atanf.c
    math/musl/cbrt.c
    math/musl/cbrtf.c
    math/musl/cos.c
    math/musl/cosf.c
    math/musl/cosh.c
    math/musl/coshf.c
    math/musl/exp.c
    math/musl/exp2.c
    math/musl/exp2f.c
    math/musl/exp2f_data.c
    math/musl/exp_data.c
    math/musl/expf.c
    math/musl/expm1.c
    math/musl/expm1f.c
    math/musl/hypot.c
    math/musl/hypotf.c
    math/musl/log.c
    math/musl/log10.c
    math/musl/log10f.c
    math/musl/log1p.c
    math/musl/log1pf.c
    math/musl/log2.c
    math/musl/log2_data.c
    math/musl/log2f.c
    math/musl/log2f_data.c
    math/musl/log_data.c
    math/musl/logf.c
    math/musl/logf_data.c
    math/musl/pow.c
    math/musl/pow_data.c
    math/musl/powf.c
    math/musl/powf_data.c
    math/musl/scalbn.c
    math/musl/scalbnf.c
    math/musl/sin.c
    math/musl/sinf.c
    math/musl/sinh.c
    math/musl/sinhf.c
    math/musl/tan.c
    math/musl/tanf.c
    math/musl/tanh.c
    math/musl/tanhf.c
    os/linux/dir.c
    os/linux/dlfcn.c
    os/linux/env.c
    os/linux/file.c
    os/linux/process.c
    os/linux/signal.c
    os/linux/time.c
    os/linux/mman.c
    stdio/file.c
    stdio/printf.c
    os/linux/syscalls.c
    thread/deferred.c
    thread/pthread.c
    thread/stackattr.c
    thread/sync.c
    thread/tls.c)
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

# crt0.o is built only from crt0.S: __gs_start_c and environ must live in
# libgs_c.a so that the manifest lists them.
set(GS_CRT0 "${GS_LIBC_OUT}/crt0.o")
add_custom_command(
    OUTPUT "${GS_CRT0}"
    COMMAND ${CMAKE_C_COMPILER} ${GS_C_INCLUDE_FLAGS} ${GS_C_CFLAGS}
            -c "${CMAKE_CURRENT_SOURCE_DIR}/arch/x86_64/crt0.S"
            -o "${GS_CRT0}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/arch/x86_64/crt0.S" "${CMAKE_C_COMPILER}"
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
