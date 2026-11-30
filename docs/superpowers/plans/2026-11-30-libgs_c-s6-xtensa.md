# libgs_c S6: 32-bit freestanding on ESP32 (Xtensa LX6) - implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add `esp32-none`, a 32-bit freestanding core for the ESP32-D0WD-V3 board, build a GPIO2 blink image with `xtensa-esp32-elf-gcc`, flash it with `esptool`, and keep x86-64/aarch64 (and the frozen riscv32 target) unchanged.

**Architecture:** Reuse the S5 core subset and `math/sqrt_soft.c`; replace the RISC-V arch layer with an Xtensa `crt0.S`/`link.ld` and `-mabi=call0` (no windowed ABI, no ESP-IDF runtime). The board's ROM loader consumes an `esptool elf2image` application image; qemu has no ESP32 machine, so the gate is static plus a hardware blink.

**Tech Stack:** C11, Xtensa asm, CMake, Python harness, ESP-IDF `xtensa-esp32-elf-gcc` 16.2.0, `esptool` 5.7.0, ESP32-D0WD-V3 DevKitV1 (GPIO2).

**Spec:** `docs/design/freestanding_libgs_c_s6_xtensa.md`

## Global Constraints

- Branch `freestanding-libc`; base `89db871f`; one commit per task.
- `src/targets.json` is the single source; generated views only via `scripts/gen_targets.py`.
- `esp32-none`: `arch: xtensa`, `os: none`, `default_cc: xtensa-esp32-elf-gcc`, `cflags/program_cflags` = common freestanding set + `-mabi=call0 -mlongcalls`, **without** `-mno-outline-atomics`, `-fcf-protection=none`, RV32-only flags; `crt0: -Wl,-T,link.ld`, `crt0_src: arch/xtensa/crt0.S`, `lib_sources` = `core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/sqrt_soft.c`, `core/errno_bare.c`; `qemu: ""`, `machine: "Xtensa"`, `elf_machine: "0x5e"`, `pending_sources: []`.
- `riscv32-none` is **frozen**: keep its target table and CMake branch, but remove it from the default `GS_EXTRA_TARGETS` and its unconditional append; it builds only when explicitly named. Do not delete its sources or historical reports.
- Xtensa: call0 ABI only; no windowed-register code, no ESP-IDF/FreeRTOS, no ROM calls. `xtensa-esp32-elf-nm -u` of the final image must be empty; no `__udivdi3`, `__umoddi3`, `__multi3`, soft-float helpers.
- ESP32 map: flash-mapped `.text` at `0x400D0020`, DRAM `.data`/`.bss` at `0x3FFB0000`, 64 KiB stack; exact image offset/header is fixed by Task 4 before Task 5.
- GPIO2 is the LED; `GS_LED_ACTIVE_LOW` defaults to active low and is confirmed on hardware.
- No new program fixture: `t_bare32` is the bare fixture. x86 134, aarch64-linux 134, aarch64-none 6, frozen riscv32 7 PASS when explicitly built.
- Code comments English; documents Russian; ASCII + Cyrillic only.

## Review Focus

- 32-bit Xtensa `size_t`/pointer assumptions in generated C and the core; a 64-bit cast that only fails on Xtensa.
- call0 ABI vs the toolchain's default windowed ABI; a stray `-mabi` mismatch corrupts the stack silently.
- ROM/image header/flash offset for ESP32; a wrong image may boot the ROM console instead of the blink.
- GPIO2 active level; a wrong level looks like a dead LED.
- x86/aarch64/frozen-riscv32 regressions from shared `strings.c`/`math/sqrt_soft.c`.

---

### Task 1: Xtensa call0 data-model spike

**Files:** none (report only; probes in `/tmp/opencode`).

**Interfaces:**
- Consumes: `build/goose`, `xtensa-esp32-elf-gcc`, `src/libgs_c/core/*`, `math/sqrt_soft.c`.
- Produces: `.superpowers/sdd/2026-11-30-libgs_c-s6-xtensa/task-1-report.md`.

- [ ] **Step 1:** `source ~/esp-idf/export.sh`; confirm `xtensa-esp32-elf-gcc 16.2.0`, `-dumpmachine` `xtensa-esp32-elf`, `esptool 5.7.0`.
- [ ] **Step 2:** compile `min.c`/`sieve.c` with `-mabi=call0 -mlongcalls -ffreestanding -fno-builtin -nostdinc ...`; record ELF32 Xtensa and undefined symbols.
- [ ] **Step 3:** compile the five core files with the same flags; list errors/helpers (`__udivdi3`, `__umoddi3`, `__multi3`, soft-float).
- [ ] **Step 4:** report the call0/windowed decision, pointer/size_t findings, and whether the core is helper-free. No commit.

---

### Task 2: `esp32-none` target, core archive, freeze riscv32

**Files:**
- Modify `src/targets.json` (add `esp32-none`)
- Modify `scripts/gen_targets.py` (`HOST_ARCH_PATTERNS["xtensa"]`)
- Create `src/libgs_c/arch/xtensa/crt0.S`, `src/libgs_c/arch/xtensa/link.ld`
- Modify `src/libgs_c/CMakeLists.txt` (`GS_XTENSA_CC`, dispatch, freeze riscv32 default)
- Modify `test/freestanding/targets_test.py` (five targets, Xtensa rules, frozen riscv note)
- Generated views

**Interfaces:**
- Consumes: Task 1 findings, `math/sqrt_soft.c`.
- Produces: `build/libgs_c/esp32-none/{libgs_c.a,crt0.o,libgs_c.sym,link.ld}`; target with `crt0_src arch/xtensa/crt0.S`, `qemu ""`, `elf_machine 0x5e`.

- [ ] **Step 1: RED.** Extend `targets_test.py` to expect five targets and Xtensa values; run and see it fail.
- [ ] **Step 2: JSON/generator.** Add `esp32-none` with `-mabi=call0 -mlongcalls`, core sources, no RV32 flags; add `HOST_ARCH_PATTERNS["xtensa"] = "^(xtensa|xtensa-esp32)$"`; regenerate.
- [ ] **Step 3: crt0/link.ld.** `_start` in call0: SP from `_stack_top` 16-aligned, copy `.data` LMA->VMA, zero `.bss`, `call0 main`, `wfi` loop; `link.ld` flash-mapped text `0x400D0020`, DRAM `0x3FFB0000`, RX/RW no RWX, 64 KiB stack, symbols. No ROM calls, no `syscall`.
- [ ] **Step 4: CMake.** Add `GS_XTENSA_CC`/dispatch; remove `riscv32-none` from `GS_EXTRA_TARGETS` default and its unconditional append (keep the explicit branch); config without `xtensa-esp32-elf-gcc` skips cleanly.
- [ ] **Step 5: Build.** `cmake -B build -DGS_EXTRA_TARGETS="aarch64-linux;aarch64-none;esp32-none"` (explicit riscv target only if asked); `cmake --build build -j8`; verify archive, `crt0.o` `e_machine 0x5e`, `link.ld`, `nm -u` of a probe.
- [ ] **Step 6: Commit.** `libc: add the esp32 xtensa bare target`.

---

### Task 3: `t_bare32` GPIO2 path and static gate

**Files:**
- Modify `test/freestanding/t_bare32.c` (GPIO2 path for `__XTENSA__`)
- Modify `test/freestanding/check.py` (`BARE_FIXTURES["esp32-none"]`, Xtensa static branch, objdump tool)
- Modify `test/freestanding/run.py` only if the bare path needs an Xtensa branch
- Modify `test/freestanding/harness_target_test.py` only if a table case is needed

**Interfaces:**
- Consumes: Task 2 artifacts.
- Produces: static `esp32-none` PASS, `t_bare32` blink code, no qemu.

- [ ] **Step 1: Fixture.** On `__XTENSA__` (no `GS_BARE_QEMU`), configure GPIO2 (enable/output) and toggle with a busy-loop delay; keep the qemu UART/sifive_test branch for `riscv32-none`; return distinct failure codes. No strdup/malloc/stdio.
- [ ] **Step 2: check.py.** Key bare fixtures by target name: `esp32-none -> t_bare32`. For `arch == "xtensa"`, use `xtensa-esp32-elf-objdump`; require Machine Xtensa, Entry `_start`, `.data`/`.bss`, no RWX, `call0 main`, `l8ui`/`s8i` copy, `s8i` zero, no `syscall`, no soft-float/libgcc helpers, empty `nm -u`. No qemu step for `esp32-none`.
- [ ] **Step 3: RED/GREEN.** `check.py --target esp32-none` fails before the branch and passes after; `t_bare32` static ELF32 Xtensa.
- [ ] **Step 4: Regression.** x86/aarch64/bare/riscv32 (explicit) and `t_bare32` qemu RISC-V.
- [ ] **Step 5: Commit.** `test: accept the esp32 bare target`.

---

### Task 4: ESP32 image/flash spike

**Files:** none (report only; probes in `/tmp/opencode`).

**Interfaces:**
- Consumes: Task 2 archive, Task 3 fixture.
- Produces: `.superpowers/sdd/2026-11-30-libgs_c-s6-xtensa/task-4-report.md` with exact `esptool` command, image offset/header, GPIO2 level.

- [ ] **Step 1:** build a raw image with the call0 `crt0`/`link.ld`; convert with `esptool elf2image`; inspect with `esptool image-info`.
- [ ] **Step 2:** flash `/dev/ttyUSB0` (ESP32-D0WD-V3), reset; observe GPIO2; if the ROM console appears, adjust image offset/header.
- [ ] **Step 3:** record the exact command, offset, active level, and any ROM/bootloader constraint. No commit.

---

### Task 5: docs, CI and final regression

**Files:**
- Modify `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`
- Modify `docs/design/freestanding_libgs_c.md`, `docs/design/freestanding_libgs_c_s6_xtensa.md`
- Modify `.github/workflows/ci.yml` only if an Xtensa toolchain job is added; otherwise record the omitted job
- No library behavior change

**Interfaces:**
- Consumes: all previous tasks.
- Produces: docs with the Xtensa target, GPIO2, flash command, frozen riscv32 status; final gates.

- [ ] **Step 1: Docs.** Name `esp32-none`, call0, core subset, GPIO2, image/flash, no qemu; mark `riscv32-none` frozen with its 7 PASS history.
- [ ] **Step 2: Final gates.** `cmake --build`; x86 134; aarch64-linux 134; aarch64-none 6; `esp32-none` static PASS; explicit riscv32 7 PASS (if built); `targets_test.py`, `libc_discover_test.py`, `harness_target_test.py`, `gen_targets.py --check`, `git diff --check`.
- [ ] **Step 3: Commit.** `docs: record the esp32 xtensa target`.
- [ ] **Step 4: Report.** Toolchain versions, image/flash command, GPIO2 level, measured sizes, limitations.
