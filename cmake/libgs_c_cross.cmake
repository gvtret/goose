# Cross assembly of the libgs_c artifacts (design, 4.2). One CMake
# project carries one CMAKE_C_COMPILER, so a non-host target cannot be
# another add_library(): its archive, crt0.o and manifest are built by
# custom commands that run the target's own compiler from
# cmake/targets.cmake. The host target keeps add_library(libgs_c STATIC
# ...) in src/libgs_c/CMakeLists.txt, where $<TARGET_FILE:libgs_c> feeds
# libgs_c-sym-check and `cmake --build --target libgs_c` keeps working.

# The aarch64-linux port's stage list: the sources that compile for
# aarch64 as they are. Task 4 started it with the arch-neutral core
# files; task 7 added the syscall ABI (`arch/aarch64/syscall.S`) and the
# C side of the entry point (`core/start.c`) with the syscalls a program
# needs to print and exit (`core/errno.c`, `os/linux/syscalls.c`,
# `os/linux/file.c`, `os/linux/process.c`); task 8 added the thread
# port: TLS variant 1 (`thread/tls.c`) and the clone bootstrap
# (`arch/aarch64/thread_start.S`) with everything that reaches it
# (`thread/pthread.c`, `thread/sync.c`, `thread/deferred.c`,
# `thread/stackattr.c`, `os/linux/mman.c`, `os/linux/time.c`,
# `stdio/file.c`, `core/malloc.c` - the last two because `exit` flushes
# and the flush buffers through malloc, and time because the timed
# condwait in t_sync reads the clock). With them `__gs_tls_init` and
# `fflush` are archive symbols and the five thread fixtures - t_hello,
# t_tls, t_thread, t_sync, t_stackattr - run under qemu, as do t_mem,
# t_file and t_stdio on the way. Task 9 added the signal and math
# port: `os/linux/signal.c` (one kernel struct, but arm64 keeps the
# restorer slot null and never sets SA_RESTORER), `arch/aarch64/setjmp.S`
# (the 22-slot glibc/musl context) and `math/core.c` (fsqrt for
# sqrt/sqrtf) - with them t_signal and t_math run under qemu too. Task 10
# completed the list to the target's full lib_sources: a program's
# runtime object references fprintf through gs_panic, so `stdio/printf.c`
# has to be in the archive, `t_app_math` needs the transcendental musl
# set, and the rest (dir, dlfcn, env) is arch-neutral C that compiles as
# it is. Nothing waits now, so this equals
# GS_TARGET_AARCH64_LINUX_LIB_SOURCES: libc_discover_test.py checks that
# equality, while gs_check_target_sources only requires every listed
# source to be in lib_sources (run by the CMakeLists before the compiler
# lookup, so a machine without the cross gcc enforces it too). The test
# libc_discover_test.py parses this one line, so it stays a single literal.
set(GS_AARCH64_STAGE_SOURCES "arch/aarch64/setjmp.S;arch/aarch64/syscall.S;arch/aarch64/thread_start.S;arch/aarch64/fork.S;core/start.c;core/builtins.c;core/errno.c;core/malloc.c;core/qsort.c;core/strings.c;math/core.c;math/musl/__cos.c;math/musl/__cosdf.c;math/musl/__expo2.c;math/musl/__expo2f.c;math/musl/__math_divzero.c;math/musl/__math_divzerof.c;math/musl/__math_invalid.c;math/musl/__math_invalidf.c;math/musl/__math_oflow.c;math/musl/__math_oflowf.c;math/musl/__math_uflow.c;math/musl/__math_uflowf.c;math/musl/__math_xflow.c;math/musl/__math_xflowf.c;math/musl/__rem_pio2.c;math/musl/__rem_pio2_large.c;math/musl/__rem_pio2f.c;math/musl/__sin.c;math/musl/__sindf.c;math/musl/__tan.c;math/musl/__tandf.c;math/musl/acos.c;math/musl/acosf.c;math/musl/asin.c;math/musl/asinf.c;math/musl/atan.c;math/musl/atan2.c;math/musl/atan2f.c;math/musl/atanf.c;math/musl/cbrt.c;math/musl/cbrtf.c;math/musl/cos.c;math/musl/cosf.c;math/musl/cosh.c;math/musl/coshf.c;math/musl/exp.c;math/musl/exp2.c;math/musl/exp2f.c;math/musl/exp2f_data.c;math/musl/exp_data.c;math/musl/expf.c;math/musl/expm1.c;math/musl/expm1f.c;math/musl/hypot.c;math/musl/hypotf.c;math/musl/log.c;math/musl/log10.c;math/musl/log10f.c;math/musl/log1p.c;math/musl/log1pf.c;math/musl/log2.c;math/musl/log2_data.c;math/musl/log2f.c;math/musl/log2f_data.c;math/musl/log_data.c;math/musl/logf.c;math/musl/logf_data.c;math/musl/pow.c;math/musl/pow_data.c;math/musl/powf.c;math/musl/powf_data.c;math/musl/scalbn.c;math/musl/scalbnf.c;math/musl/sin.c;math/musl/sinf.c;math/musl/sinh.c;math/musl/sinhf.c;math/musl/tan.c;math/musl/tanf.c;math/musl/tanh.c;math/musl/tanhf.c;os/linux/dir.c;os/linux/dlfcn.c;os/linux/env.c;os/linux/file.c;os/linux/net.c;os/linux/termios.c;os/linux/resolver.c;os/linux/process.c;os/linux/sem.c;os/linux/signal.c;os/linux/time.c;os/linux/mman.c;stdio/file.c;stdio/printf.c;os/linux/syscalls.c;thread/deferred.c;thread/pthread.c;thread/stackattr.c;thread/sync.c;thread/tls.c")

# gs_check_target_sources(<target> <src-list>): the src-list is a subset
# of the target profile's lib_sources and present in src/libgs_c. A
# source outside lib_sources would silently widen what the target
# archive claims to be; an unserved path would fail the build with a
# compiler error instead of a configure message.
function(gs_check_target_sources target sources)
    string(TOUPPER "${target}" stem)
    string(REPLACE "-" "_" stem "${stem}")
    if(NOT DEFINED GS_TARGET_${stem}_LIB_SOURCES)
        message(FATAL_ERROR
            "target ${target}: no GS_TARGET_${stem}_LIB_SOURCES; is "
            "cmake/targets.cmake included?")
    endif()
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
endfunction()

# gs_build_libc_for_target(<target> <cc> <src-list> <out-dir>):
# assembles <out-dir>/libgs_c.a, <out-dir>/crt0.o and
# <out-dir>/libgs_c.sym with <cc>. <src-list> holds paths relative to
# src/libgs_c, in the shape cmake/targets.cmake lists lib_sources.
# Objects are named `<dir>_<base>.o`: `ar` stores base names only, so
# os/linux/file.c and stdio/file.c would otherwise collide as file.c.o
# inside one archive. The compile line mirrors the host build: the
# target's own cflags plus -nostdinc, the compiler's internal headers,
# libgs_c's public headers and the two private include directories.
#
# The toolchain contract (review I3): this scheme expects a
# triplet-prefixed cross gcc, and it checks that at configure. <cc>
# must answer <cc> -dumpmachine with the target's arch and os (clang
# without --target compiles host objects and only warns on foreign
# flags - a green build of the wrong architecture is exactly what this
# scheme must not produce), and the archive tools are found under the
# same triple, <triple>-ar/-ranlib/-nm. No tool, no configure.
#
# Headers reach the rules through the compiler: every object carries a
# depfile (-MD -MF), so editing libgs_c/include/string.h rebuilds the
# aarch64 core_strings.c.o the way add_library's own dependency scan
# does for the host. The DEPFILE keyword is consumed by the Ninja and
# the Makefile generators (CMake >= 3.20, this project requires 3.27),
# ignored by the IDE generators: the price of the custom-command
# scheme there, and on every generator the one constraint that a
# DEPFILE cannot be combined with IMPLICIT_DEPENDS, is a per-object .d
# file beside the object.
function(gs_build_libc_for_target target cc sources out_dir)
    string(TOUPPER "${target}" stem)
    string(REPLACE "-" "_" stem "${stem}")
    foreach(field ARCH OS CFLAGS CRT0_SRC)
        if(NOT DEFINED GS_TARGET_${stem}_${field})
            message(FATAL_ERROR
                "target ${target}: no GS_TARGET_${stem}_${field}; is "
                "cmake/targets.cmake included?")
        endif()
    endforeach()
    gs_check_target_sources("${target}" "${sources}")

    # The compiler must name the target's machine. An empty or failing
    # -dumpmachine (a stub, a non-gcc driver) is refused too: the whole
    # contract is built on that triple.
    execute_process(
        COMMAND ${cc} -dumpmachine
        OUTPUT_VARIABLE gs_cross_triple
        ERROR_VARIABLE gs_cross_dump_err
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE gs_cross_dump_rc)
    string(TOLOWER "${gs_cross_triple}" gs_cross_triple_lower)
    if(NOT gs_cross_dump_rc EQUAL 0 OR gs_cross_triple STREQUAL "")
        message(FATAL_ERROR
            "target ${target}: ${cc} -dumpmachine returned "
            "${gs_cross_dump_rc}; the cross scheme builds with a "
            "triplet-prefixed cross gcc only (clang is not one: it "
            "compiles host objects without --target)")
    endif()
    # The os token the toolchain triple carries: mingw spells windows
    # as "mingw32" (x86_64-w64-mingw32), every other os matches by its
    # own name.
    set(gs_os_token "${GS_TARGET_${stem}_OS}")
    if(gs_os_token STREQUAL "windows")
        set(gs_os_token "mingw32")
    endif()
    if(NOT gs_cross_triple_lower MATCHES "^${GS_TARGET_${stem}_ARCH}"
            OR (NOT GS_TARGET_${stem}_OS STREQUAL "none"
                AND NOT gs_cross_triple_lower MATCHES "${gs_os_token}"))
        message(FATAL_ERROR
            "target ${target}: ${cc} targets ${gs_cross_triple}, not the "
            "${GS_TARGET_${stem}_ARCH} ${GS_TARGET_${stem}_OS} machine of "
            "the target; the cross scheme builds with a triplet-prefixed "
            "cross gcc only (clang is not one). A bare target (os none) "
            "has no OS in any toolchain triple: its arch is the check")
    endif()
    foreach(gs_tool AR RANLIB NM)
        string(TOLOWER "${gs_tool}" gs_tool_lower)
        find_program(GS_TOOL_${stem}_${gs_tool}
                     "${gs_cross_triple}-${gs_tool_lower}")
        if(NOT GS_TOOL_${stem}_${gs_tool})
            message(FATAL_ERROR
                "target ${target}: ${gs_cross_triple}-${gs_tool_lower} is "
                "not installed; the cross gcc's own binutils archive and "
                "read the foreign objects (host tools are not used)")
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
    # mingw-w64's internal freestanding headers are shims: stddef.h,
    # stdarg.h and stdint.h end in #include_next and are completed by
    # the sysroot copy (the compiler's own search list names it after
    # include-fixed). The Linux and aarch64 compilers carry
    # self-contained headers and add nothing here. The sysroot sits
    # after our public include dir, so our headers keep shadowing the
    # mingw ones (stdio.h and the rest) while the include_next chain
    # still reaches the sysroot stddef.h.
    set(gs_cross_sysroot_include "")
    if(EXISTS "${gs_cross_cc_include}/stddef.h")
        file(READ "${gs_cross_cc_include}/stddef.h" gs_cross_stddef)
        if(gs_cross_stddef MATCHES "#include_next")
            execute_process(
                COMMAND ${cc} -xc -E -v -
                INPUT_FILE "/dev/null"
                OUTPUT_VARIABLE gs_cross_search_out
                ERROR_VARIABLE gs_cross_search_err)
            string(REPLACE "\n" ";" gs_cross_search_lines
                "${gs_cross_search_err}")
            set(gs_cross_in_search 0)
            foreach(gs_cross_line ${gs_cross_search_lines})
                if(gs_cross_line MATCHES "#include <...> search starts here:")
                    set(gs_cross_in_search 1)
                elseif(gs_cross_line MATCHES "End of search list")
                    set(gs_cross_in_search 0)
                elseif(gs_cross_in_search)
                    string(STRIP "${gs_cross_line}" gs_cross_dir)
                    if(NOT gs_cross_dir STREQUAL gs_cross_cc_include
                            AND NOT gs_cross_dir MATCHES "include-fixed/?$")
                        set(gs_cross_sysroot_include "${gs_cross_dir}")
                        break()
                    endif()
                endif()
            endforeach()
        endif()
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
    if(gs_cross_sysroot_include)
        list(INSERT gs_cross_include_flags 3
            -isystem ${gs_cross_sysroot_include})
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
                    -MD -MF "${gs_cross_obj_path}.d" -MT "${gs_cross_obj_path}"
                    -c "${CMAKE_CURRENT_SOURCE_DIR}/${src}"
                    -o "${gs_cross_obj_path}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${src}" "${cc}"
            DEPFILE "${gs_cross_obj_path}.d"
            VERBATIM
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
                -MD -MF "${gs_cross_crt0}.d" -MT "${gs_cross_crt0}"
                -c "${gs_cross_crt0_src}" -o "${gs_cross_crt0}"
        DEPENDS "${gs_cross_crt0_src}" "${cc}"
        DEPFILE "${gs_cross_crt0}.d"
        VERBATIM
        COMMENT "Building ${target} crt0.o")

    set(gs_cross_archive "${out_dir}/libgs_c.a")
    add_custom_command(
        OUTPUT "${gs_cross_archive}"
        # qc appends to an existing archive, so a rebuild must start
        # from nothing; ranlib then writes the symbol index.
        COMMAND ${CMAKE_COMMAND} -E rm -f "${gs_cross_archive}"
        COMMAND ${GS_TOOL_${stem}_AR} qc "${gs_cross_archive}" ${gs_cross_objs}
        COMMAND ${GS_TOOL_${stem}_RANLIB} "${gs_cross_archive}"
        DEPENDS ${gs_cross_objs}
        VERBATIM
        COMMENT "Archiving ${target} libgs_c.a")

    # The same manifest pipeline as the host's POST_BUILD step: public
    # defined symbols, one per line, sorted, unique. The shell option
    # matters: a bare pipeline returns the status of the last command,
    # so a missing nm would leave an empty manifest and a green build
    # (dash has carried `set -o pipefail` since 0.5.12; on an older
    # shell the rule fails loudly instead).
    set(gs_cross_sym "${out_dir}/libgs_c.sym")
    add_custom_command(
        OUTPUT "${gs_cross_sym}"
        COMMAND sh -c "set -o pipefail; ${GS_TOOL_${stem}_NM} -g --defined-only \"${gs_cross_archive}\" | awk 'NF==3 && $2 ~ /^[A-Za-z]$/ {print $3}' | sort -u > \"${gs_cross_sym}\""
        VERBATIM
        DEPENDS "${gs_cross_archive}"
        COMMENT "Writing ${target} libgs_c.sym")

    # A bare target pairs its crt0 with a linker script in the same
    # directory; the harness links fixtures with <out_dir>/link.ld, so
    # the script has to sit beside crt0.o too. The rule is the file's
    # existence next to crt0_src, never the target's name: a Linux target
    # ships no script and keeps exactly the artifacts it had before.
    set(gs_cross_target_deps "${gs_cross_archive}" "${gs_cross_crt0}"
        "${gs_cross_sym}")
    get_filename_component(gs_cross_crt0_dir "${gs_cross_crt0_src}" DIRECTORY)
    set(gs_cross_linker_src "${gs_cross_crt0_dir}/link.ld")
    if(EXISTS "${gs_cross_linker_src}")
        set(gs_cross_linker "${out_dir}/link.ld")
        add_custom_command(
            OUTPUT "${gs_cross_linker}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${gs_cross_linker_src}" "${gs_cross_linker}"
            DEPENDS "${gs_cross_linker_src}"
            VERBATIM
            COMMENT "Copying ${target} link.ld")
        list(APPEND gs_cross_target_deps "${gs_cross_linker}")
    endif()

    add_custom_target(libgs_c-${target} ALL
        DEPENDS ${gs_cross_target_deps})
endfunction()

# gs_probe_windows_link(<cc> <out-dir>): the Task 1 link recipe, proven
# at build time (plan Task 2: the archive and crt0.o are verified by
# ar/nm, and the link recipe - direct DLL linking against the Wine
# DLLs - by an actual link). Links the probe program with the target's
# program link flags, the freshly built crt0.o and archive, and the
# import DLLs named by the target's profile. The DLL directory comes
# from $GS_WIN_DLL_DIR (design S8 4.15), defaulting to this
# environment's Wine path; without the DLLs the probe is skipped with
# a STATUS line - the archive itself still builds.
function(gs_probe_windows_link cc out_dir)
    set(gs_win_dll_dir "$ENV{GS_WIN_DLL_DIR}")
    if(NOT gs_win_dll_dir)
        set(gs_win_dll_dir "/usr/lib/x86_64-linux-gnu/wine/x86_64-windows")
    endif()
    set(gs_win_dlls "")
    foreach(gs_dll ${GS_TARGET_X86_64_WINDOWS_IMPORT_DLLS})
        if(NOT EXISTS "${gs_win_dll_dir}/${gs_dll}")
            message(STATUS
                "x86_64-windows link probe skipped: no "
                "${gs_win_dll_dir}/${gs_dll}; point GS_WIN_DLL_DIR at "
                "the Wine DLL directory")
            return()
        endif()
        list(APPEND gs_win_dlls "${gs_win_dll_dir}/${gs_dll}")
    endforeach()
    set(gs_win_probe "${out_dir}/link_probe.exe")
    add_custom_command(
        OUTPUT "${gs_win_probe}"
        COMMAND ${cc} ${GS_TARGET_X86_64_WINDOWS_PROGRAM_LINK}
                "${CMAKE_CURRENT_SOURCE_DIR}/arch/x86_64_windows/link_probe.c"
                "${out_dir}/crt0.o" "${out_dir}/libgs_c.a"
                ${gs_win_dlls}
                -o "${gs_win_probe}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/arch/x86_64_windows/link_probe.c"
                "${out_dir}/crt0.o" "${out_dir}/libgs_c.a"
        VERBATIM
        COMMENT "Linking the x86_64-windows link probe")
    add_custom_target(libgs_c-x86_64-windows-probe ALL
        DEPENDS "${gs_win_probe}")
endfunction()
