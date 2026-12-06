# libgs_c S5: 32-bit freestanding on RISC-V32 - implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a 32-bit freestanding core target (`riscv32-none`) that runs under `qemu-system-riscv32` and an ESP32-C3 bare target (`esp32c3-none`) that blinks GPIO2, without changing the x86-64 or aarch64 targets.

> **Статус:** исполнен 2026-11-30; отчёты в `.superpowers/sdd/2026-11-30-libgs_c-s5-riscv32/`; закрыт особенным образом: riscv32-none заморожен, esp32c3-none заменён планом S6. Чекбоксы шагов не отмечены задним числом - фактическое состояние см. в отчётах задач.

**Architecture:** The S4 target table and bare CMake path are reused. A new `riscv32-none` profile builds the five-source core subset with the ESP-IDF `riscv32-esp-elf-gcc` toolchain, a qemu-virt `crt0.S`/`link.ld` and a software `sqrt`; `esp32c3-none` uses the same core with a C3 memory map and GPIO2 blink. The qemu target is the first gate; the C3 target is hardware-validated.

**Tech Stack:** C11, RISC-V32 asm, CMake, Python harness, `riscv32-esp-elf-gcc`, `qemu-system-riscv32` 10.1, `esptool`, ESP32-C3 DevKitV1.

**Spec:** `docs/design/freestanding_libgs_c_s5_riscv32.md`

## Global Constraints

- Branch `freestanding-libc`; base `4d2ca8f0`; one commit per task.
- `src/targets.json` is the single source; `src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py` are generated only by `scripts/gen_targets.py`.
- Targets: `riscv32-none` (qemu `virt`, `qemu-system-riscv32`) and `esp32c3-none` (hardware, no qemu); both `os: none`, `arch: riscv32`, `elf_machine: 0xf3`, `machine: "RISC-V"`.
- Bare core sources only: `core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/sqrt_soft.c`, `core/errno_bare.c`. `math/core.c` is **not** in the RV32 bare set: its float functions pull soft-float libgcc helpers on RV32IMC.
- Toolchain: `riscv32-esp-elf-gcc` from ESP-IDF; `-march=rv32imc -mabi=ilp32`; no FPU and no libgcc helper. `nm -u` of the bare binary must be empty; `__udivdi3`, `__umodti3`, `__multi3`, `__adddf3`, `__mulsf3`, `__divdf3`, `__floatdidf`, `__truncdfsf2` and the other soft-float helpers are forbidden. If clang is used instead of the ESP-IDF gcc, `ld.lld` must be passed explicitly via `--ld-path`.
- `t_bare32.c` is a bare fixture, not one of the 13 program fixtures; x86/aarch64 fixture counts and PASS lists stay unchanged.
- qemu `virt`: RAM at `0x80000000`, stack 64 KiB, `sifive_test` at `0x100000` for exit, UART at `0x10000000` for `ok bare32`.
- ESP32-C3 DevKitV1: LED GPIO2, active low by default; `GS_LED_ACTIVE_LOW` may be overridden at build time. GPIO MMIO uses the C3 register map; no ESP-IDF/FreeRTOS in the image.
- Code comments English; documents Russian; ASCII + Cyrillic only.
- x86-64 `check.py` 134 PASS, aarch64-linux 134 PASS, aarch64-none 6 PASS remain green.

## Review Focus

- 32-bit `size_t`/pointer assumptions in Goose-generated C and the libgs_c core; a 64-bit cast that only fails on RV32.
- libgcc soft-float/64-bit helper leakage on a no-FPU target; `nm -u` and the link are the evidence.
- qemu-virt memory map and `sifive_test` exit vs ESP32-C3 SRAM map; a wrong map must fail loudly, not run blindly.
- ESP32-C3 image header/flash offset and GPIO2 active level; a wrong pin or level looks like a dead board.
- x86/aarch64 regressions from the shared `strings.c`/`math/core.c` edits.

---

### Task 1: Toolchain and 32-bit data-model spike

**Files:** none (report only). The spike may write `/tmp/opencode` probes.

**Interfaces:**
- Consumes: `build/goose`, `src/libgs_c/core/*`, `src/libgs_c/math/core.c`.
- Produces: a short report at `.superpowers/sdd/2026-11-30-libgs_c-s5-riscv32/task-1-report.md` with the measured blockers.

- [ ] **Step 1: Install the toolchain.** Install ESP-IDF's RISC-V GCC and `esptool` (user approved); confirm `riscv32-esp-elf-gcc -dumpmachine` and `riscv32-esp-elf-gcc --version`; confirm `qemu-system-riscv32 --version` is at least 10.1. If a clang probe is used, locate `ld.lld` and pass `--ld-path=<path>`; clang 20 does not find it on PATH.
- [ ] **Step 2: Compile the generated C.** Generate `min.c` and `sieve.c` with `build/goose -o`; compile both with `riscv32-esp-elf-gcc -march=rv32imc -mabi=ilp32 -ffreestanding -nostdlib -c`; record exact failures.
- [ ] **Step 3: Compile the core subset.** Compile the five core sources (with `math/sqrt_soft.c`, not `math/core.c`) with the RV32 flags and libgs_c headers; list every error and every undefined symbol (`__adddf3`, `__mulsf3`, `__divdf3`, `__floatdidf`, `__truncdfsf2`, `__udivdi3`, etc.). Confirm `math/core.c` is excluded from the bare list.
- [ ] **Step 4: Report.** Record 64-bit assumptions, helper symbols, the chosen sqrt bit algorithm, and whether the bare link is free of libgcc. No commit.

---

### Task 2: `riscv32-none` target and core archive

**Files:**
- Modify `src/targets.json` (add `riscv32-none`)
- Modify `scripts/gen_targets.py` (`HOST_ARCH_PATTERNS["riscv32"]`)
- Create `src/libgs_c/arch/riscv32/crt0.S`, `src/libgs_c/arch/riscv32/link.ld`
- Create `src/libgs_c/math/sqrt_soft.c` (software `sqrt`/`sqrtf` only)
- Modify `src/libgs_c/CMakeLists.txt` (`GS_RISCV32_CC`, dispatch)
- Modify `cmake/libgs_c_cross.cmake` only if the generic compiler/link.ld copy needs a target-neutral fix
- Modify `test/freestanding/targets_test.py` (four targets)
- Generated: `src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py`

**Interfaces:**
- Consumes: `gs_build_libc_for_target`, `targets.libc_dir`, `core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/sqrt_soft.c`, `core/errno_bare.c`.
- Produces: `build/libgs_c/riscv32-none/{libgs_c.a,crt0.o,libgs_c.sym,link.ld}`; a target whose `crt0` is `-Wl,-T,link.ld`, `crt0_src` is `arch/riscv32/crt0.S`, `lib_sources` is the five core files with `math/sqrt_soft.c`, `qemu` is `qemu-system-riscv32`, `elf_machine` is `0xf3`.

- [ ] **Step 1: Write the failing target check.** Extend `test/freestanding/targets_test.py` to require four targets and the RV32 flags/`elf_machine`/`qemu`/`crt0` values; run it and see it fail.
- [ ] **Step 2: Add the JSON profile and generator support.** `cflags` and `program_cflags` carry `-march=rv32imc -mabi=ilp32` plus the common freestanding flags, **without** `-mno-outline-atomics` and without `-fcf-protection=none`; `default_cc` is `riscv32-esp-elf-gcc`; `pending_sources` is empty; `lib_sources` is the five core files with `math/sqrt_soft.c` and **without `math/core.c`**. Add `"riscv32": "^(riscv32|rv32)$"` to `HOST_ARCH_PATTERNS`; run `python3 scripts/gen_targets.py --check` and `targets_test.py`.
- [ ] **Step 3: Add `crt0.S` and `link.ld`.** `_start` sets SP from `_stack_top` (16-byte aligned), copies `.data` LMA->VMA, zeroes `.bss`, calls `main`, then writes `0x5555` to `0x100000` (`sifive_test`) and loops in `wfi`; `link.ld` has `ENTRY(_start)`, RX/RW segments, no RWX, 64 KiB stack, and the qemu-virt map.
- [ ] **Step 4: Implement `math/sqrt_soft.c`.** Provide `double sqrt(double)` and `float sqrtf(float)` using only integer/bit operations over the IEEE-754 representation; no floating-point operators, no libm, no libgcc helpers. Add `_Static_assert`/bit tests in Task 3's fixture for exact bit patterns. Leave `math/core.c` untouched for x86/aarch64.
- [ ] **Step 5: Build the archive and CMake dispatch.** Add `GS_RISCV32_CC` and a `riscv32-none` branch to `src/libgs_c/CMakeLists.txt` (the current `else()` is a `FATAL_ERROR`); run `cmake --build build -j8` and verify the archive members, `crt0.o` `e_machine`, `link.ld`, and empty `nm -u` for the archive consumer.
- [ ] **Step 6: Commit.** `libc: add the riscv32 bare core` (subject <= 72, body <= 2 sentences).

---

### Task 3: `t_bare32` and qemu-virt acceptance

**Files:**
- Create `test/freestanding/t_bare32.c`
- Modify `test/freestanding/run.py` (`--target riscv32-none` bare build; no execution)
- Modify `test/freestanding/check.py` (bare section runs `qemu-system-riscv32 -machine virt -bios none -kernel ...` and checks `ok bare32`/exit)
- Modify `test/freestanding/harness_target_test.py` only if a new target-table case is needed
- CI provisioning is Task 6: do not add a `riscv32-none` step that would run without the ESP-IDF toolchain (a red step is worse than no step)

**Interfaces:**
- Consumes: Task 2 artifacts; `run.py` `build()` bare path; `check.py` `bare_check`.
- Produces: `t_bare32` static ELF32, `ok bare32` under qemu, `check.py --target riscv32-none` PASS.

- [ ] **Step 1: Write the failing fixture.** `t_bare32.c` checks `memcpy`, `strlen`, `qsort`, a `.data` seed, `.bss` zero (and must not call `strdup`: it is the only core symbol that pulls `malloc`) and the exact bit patterns of `sqrt(4.0)`/`sqrtf(4.0f)` from `math/sqrt_soft.c` (plus a non-perfect-square with a fixed expected pattern); on `GS_BARE_QEMU` it writes `ok bare32\n` to UART `0x10000000` and writes `0x5555` to `0x100000`; otherwise it drives GPIO2. Run `run.py --fixture t_bare32 --target riscv32-none --check-elf` and see the target/artifact failure.
- [ ] **Step 2: Teach the harness.** `bare_tools` adds `qemu-system-riscv32` when the target's qemu is set; `bare_check` runs the qemu command with `-nographic`, captures stdout, and requires `ok bare32` and exit 0. Extend the bare helper stop-list with the soft-float names (`__adddf3`, `__addsf3`, `__divdf3`, `__eqdf2`, `__extendsfdf2`, `__fixdfdi`, `__floatdidf`, `__gedf2`, `__gtdf2`, `__gtsf2`, `__ledf2`, `__ltdf2`, `__ltsf2`, `__muldf3`, `__mulsf3`, `__subdf3`, `__truncdfsf2`, `__divdi3`, `__moddi3`) so an FPU-less target cannot quietly link libgcc. The static checks still cover ELF32, Entry `_start`, `.data`/`.bss`, no RWX, empty `nm -u`.
- [ ] **Step 3: Run the gate.** `python3 test/freestanding/check.py --target riscv32-none`; expected rc 0 and `PASS freestanding acceptance`.
- [ ] **Step 4: Regression.** x86/aarch64/bare gates unchanged; `targets_test.py`, `libc_discover_test.py`, `harness_target_test.py`.
- [ ] **Step 5: Commit.** `test: accept the riscv32 bare core under qemu`.

---

### Task 4: ESP32-C3 toolchain and image spike

**Files:** none (report only; probes in `/tmp/opencode`).

**Interfaces:**
- Consumes: Task 2 archive, Task 3 `t_bare32`.
- Produces: a report with the exact flash command, image header/offset, GPIO2 active level, and toolchain versions.

- [ ] **Step 1: Build a raw image.** Link `t_bare32` for the C3 memory map with the C3 `crt0.S`/`link.ld` (Task 5 files may be prototyped in `/tmp`), convert with `esptool elf2image` or the ESP-IDF image tool, and inspect the header/checksum.
- [ ] **Step 2: Flash and observe.** Put the board in download mode; flash; reset; confirm the LED on GPIO2 responds to the delay loop; measure the active level.
- [ ] **Step 3: Report.** Record the exact command, flash offset, GPIO register writes, active level, and any ROM/bootloader constraint. No commit.

---

### Task 5: `esp32c3-none` target and blink

**Files:**
- Modify `src/targets.json` (add `esp32c3-none`)
- Create `src/libgs_c/arch/esp32c3/crt0.S`, `src/libgs_c/arch/esp32c3/link.ld`
- Modify `test/freestanding/t_bare32.c` (GPIO2 path, `GS_LED_ACTIVE_LOW`)
- Modify `src/libgs_c/CMakeLists.txt`, `cmake/libgs_c_cross.cmake` if needed
- Generated views

**Interfaces:**
- Consumes: Task 2 core, Task 3 fixture, Task 4 flash recipe.
- Produces: `build/libgs_c/esp32c3-none/{libgs_c.a,crt0.o,libgs_c.sym,link.ld}`, a flashable blink image, `check.py --target esp32c3-none` static PASS.

- [ ] **Step 1: Add the target.** `crt0_src: arch/esp32c3/crt0.S`, `crt0: -Wl,-T,link.ld`, `qemu: ""`, same five core sources (`math/sqrt_soft.c`, no `math/core.c`) and RV32 flags; regenerate. Add `"riscv32"` to `HOST_ARCH_PATTERNS` if Task 2 did not (same requirement).
- [ ] **Step 2: Add the C3 map.** Use the exact map from Task 4 (data SRAM base, GPIO base, flash offset); `link.ld` places code/data in C3 SRAM, stack 64 KiB, no RWX; `crt0.S` sets SP, copies `.data`, zeroes `.bss`, calls `main`, then `wfi`.
- [ ] **Step 3: Blink.** `t_bare32.c` on `!GS_BARE_QEMU` writes GPIO2 enable/output registers and toggles with a busy-loop delay; `GS_LED_ACTIVE_LOW` defaults to active low.
- [ ] **Step 4: Static gate.** `check.py --target esp32c3-none` verifies ELF32/RISC-V, Entry, sections, no RWX, empty `nm -u`, no libgcc helpers; no execution.
- [ ] **Step 5: Hardware.** Build, convert/flash, reset; confirm the visible blink; record the command and pin.
- [ ] **Step 6: Commit.** `libc: add the esp32c3 bare target` (or a docs/bare split if the image tooling is a separate commit).

---

### Task 6: Documentation, CI and final regression

**Files:**
- Modify `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`
- Modify `docs/design/freestanding_libgs_c.md`, `docs/design/freestanding_libgs_c_s5_riscv32.md`
- Modify `.github/workflows/ci.yml`: add a dedicated riscv32 job with the ESP-IDF `riscv32-esp-elf` toolchain and qemu-system, or record the omission explicitly; no `continue-on-error`
- No library behavior change expected

**Interfaces:**
- Consumes: all previous tasks.
- Produces: docs that name the two targets and their limits; final gates and benchmark record.

- [ ] **Step 1: Docs.** Describe `riscv32-none`, `esp32c3-none`, qemu-virt, GPIO2, no FPU/soft sqrt, image/flash, and the fact that Goose apps are not accepted on bare.
- [ ] **Step 2: Final gates.** `cmake --build build -j8`; x86 134 PASS; aarch64-linux 134 PASS; aarch64-none 6 PASS; `riscv32-none` qemu PASS; `esp32c3-none` static PASS; `targets_test.py`, `libc_discover_test.py`, `harness_target_test.py`, `gen_targets.py --check`, `git diff --check`.
- [ ] **Step 3: Commit.** `docs: record the riscv32 and esp32c3 targets` (subject <= 72, body <= 2 sentences).
- [ ] **Step 4: Report.** Final summary with toolchain versions, qemu command, flash command, GPIO2 level, measured sizes, and remaining limitations (image header, no FPU, no POSIX).
