# libgs_c S6: 32-bit freestanding on ESP32 (Xtensa LX6) - implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add `esp32-none`, a 32-bit freestanding core for the ESP32-D0WD-V3 board, build a GPIO2 blink image with `xtensa-esp32-elf-gcc`, flash it with `esptool`, and keep x86-64/aarch64 (and the frozen riscv32 target) unchanged.

**Architecture:** Reuse the S5 core subset and `math/sqrt_soft.c`; replace the RISC-V arch layer with an Xtensa `crt0.S`/`link.ld` and `-mabi=call0` (no windowed ABI, no ESP-IDF runtime). The board's ROM loader consumes an `esptool elf2image` application image; qemu has no ESP32 machine, so the gate is static plus a hardware blink.

**Tech Stack:** C11, Xtensa asm, CMake, Python harness, ESP-IDF `xtensa-esp32-elf-gcc` 16.2.0, `esptool` 5.7.0, ESP32-D0WD-V3 DevKitV1 (GPIO2).

**Spec:** `docs/design/freestanding_libgs_c_s6_xtensa.md`

## Global Constraints

- Branch `freestanding-libc`; base `89db871f`; one commit per task.
- `src/targets.json` is the single source; generated views only via `scripts/gen_targets.py`.
- `esp32-none`: `arch: xtensa`, `os: none`, `default_cc: xtensa-esp32-elf-gcc`, `cflags/program_cflags` = common freestanding set + `-mabi=call0 -mlongcalls -mtext-section-literals`, **without** `-mno-outline-atomics`, `-fcf-protection=none`, RV32-only flags; `crt0: -Wl,-T,link.ld`, `crt0_src: arch/xtensa/crt0.S`, `lib_sources` = `core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/sqrt_soft.c`, `core/errno_bare.c`; `qemu: ""`, `machine: "Xtensa"`, `elf_machine: "0x5e"`, `pending_sources: []`.
- `riscv32-none` is **frozen**: keep its target table and CMake branch, but remove it from the default `GS_EXTRA_TARGETS` and its unconditional append; it builds only when explicitly named. Do not delete its sources or historical reports.
- Xtensa: call0 ABI only; no windowed-register code, no ESP-IDF/FreeRTOS, no ROM calls. `-mabi=call0 -mlongcalls -mtext-section-literals`; `link.ld` must put `.literal` before `.text` (otherwise `l32r: literal placed after use`). `xtensa-esp-elf-nm -u` (alias `xtensa-esp32-elf-nm`) of the final image must be empty; no `__udivdi3`, `__umoddi3`, `__multi3`, soft-float helpers. `sqrt_soft.c` uses `rfr`; `crt0` must enable the LX6 FPU coprocessor (CPENABLE) or the first sqrt faults.
- ESP32 map: flash-mapped `.literal` + `.text` at `0x400D0020` (RX), `.rodata` at `0x3F400020` in DROM (R; IROM takes only aligned 32-bit access, so `l8ui` string reads must go through the data bus), DRAM `.data`/`.bss` at `0x3FFB0000`, 64 KiB stack. The ROM loads at `BOOTLOADER_FLASH_OFFSET 0x1000`; a two-stage bootloader (ESP-IDF or minimal second stage) is required for an app at `0x10000`. Task 4 verifies the DROM mapping with a byte read on the board, owns `crt0.S`/`link.ld`/map fixes, and has its own commit; Task 5 waits for its report.
- GPIO2 is the LED; `GS_LED_ACTIVE_LOW` is a build-time constant, default 0 (active high) because the DOIT DevKit V1 wires GPIO2 -> 1k -> LED -> GND; Task 4 records the board's level and the evidence. The blink period is a fixed constant, and a failure is shown as a faster blink pattern.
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

- [x] **Step 1:** `source ~/esp-idf/export.sh`; confirm `xtensa-esp32-elf-gcc 16.2.0`, **`-dumpmachine` `xtensa-esp-elf`** (not `xtensa-esp32-elf`), `xtensa-esp-elf-{ar,ranlib,nm}` present, `esptool 5.7.0`, `xtensa-esp32-elf-objdump` (not `llvm-objdump`, which crashes on Xtensa).
- [x] **Step 2:** compile `min.c`/`sieve.c` with `-mabi=call0 -mlongcalls -ffreestanding -fno-builtin -nostdinc ...`; record ELF32 Xtensa and undefined symbols.
- [x] **Step 3:** compile the five core files with the same flags; list errors/helpers (`__udivdi3`, `__umoddi3`, `__multi3`, soft-float).
- [x] **Step 4:** report the call0/windowed decision, pointer/size_t findings, whether the core is helper-free, the `rfr`/CPENABLE need, and a `crt0.S + main` literal-pool link probe with and without `-mtext-section-literals`/`.literal`. No commit.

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

- [x] **Step 1: RED.** Extend `targets_test.py` to expect five targets and Xtensa values; run and see it fail.
- [x] **Step 2: JSON/generator.** Add `esp32-none` with `-mabi=call0 -mlongcalls -mtext-section-literals`, core sources, no RV32 flags; add `HOST_ARCH_PATTERNS["xtensa"] = "^xtensa"`; regenerate.
- [x] **Step 3: crt0/link.ld.** `_start` in call0: `rsil a2, 15`, SP from `_stack_top` 16-aligned, copy `.data` LMA->VMA, zero `.bss`, enable CPENABLE, `call0 main`, park loop; `link.ld` flash-mapped `.literal` then `.text` at `0x400D0020` (RX), `.rodata` at `0x3F400020` in DROM (R), DRAM `0x3FFB0000` (RW), no RWX, 64 KiB stack, symbols. `.literal` is mandatory with `-mtext-section-literals`; no ROM calls, no `syscall`.
- [x] **Step 4: CMake.** Add `GS_XTENSA_CC`/dispatch; remove `riscv32-none` from the default `GS_EXTRA_TARGETS`, remove its unconditional append, and clear an existing cache entry (`list(REMOVE_ITEM)` + `set(... CACHE ... FORCE)` or documented `build-riscv32` configure); keep the explicit branch; config without `xtensa-esp32-elf-gcc` skips cleanly.
- [x] **Step 5: Build.** `cmake -B build -DGS_EXTRA_TARGETS="aarch64-linux;aarch64-none;esp32-none"` (explicit riscv target only if asked); `cmake --build build -j8`; verify archive, `crt0.o` `e_machine 0x5e`, `link.ld`, `nm -u` of a probe. `crt0.S` uses the literal-pool pattern: `j .Lbody; .literal_position; .literal .Lstack, _stack_top; .Lbody: l32r a1, .Lstack; call0 main; j 1b`; `_start` need not be the first byte, only `e_entry`.
- [x] **Step 6: Commit.** `libc: add the esp32 xtensa bare target`.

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

- [x] **Step 1: Fixture.** On `__XTENSA__` (no `GS_BARE_QEMU`), configure GPIO2 (enable/output) and toggle with a fixed constant busy-loop period; `GS_LED_ACTIVE_LOW` is a build-time macro, default 0; on failure blink a distinct fast pattern; keep the qemu UART/sifive_test branch for `riscv32-none`; no strdup/malloc/stdio.
- [x] **Step 2: check.py.** Key bare fixtures by target name: `esp32-none -> t_bare32`. `bare_tools` requires `xtensa-esp32-elf-objdump` **instead of** `llvm-objdump` when `arch == "xtensa"`; `dis_for(spec)` selects it for Xtensa, `objdump` for x86, `llvm-objdump` otherwise; require Machine Xtensa, Entry `_start`, `.data`/`.bss`, no RWX, `call0 main`, `l8ui`/`s8i` copy, `s8i` zero, no `syscall`, no soft-float/libgcc helpers, empty `nm -u`. No qemu step for `esp32-none`.
- [x] **Step 3: RED/GREEN.** `check.py --target esp32-none` fails before the branch and passes after; `t_bare32` static ELF32 Xtensa.
- [x] **Step 4: Regression.** x86/aarch64/bare/riscv32 (explicit) and `t_bare32` qemu RISC-V.
- [x] **Step 5: Commit.** `test: accept the esp32 bare target`.

---

### Task 4: ESP32 image map, bootloader and flash

**Files:**
- Modify `src/libgs_c/arch/xtensa/crt0.S`, `src/libgs_c/arch/xtensa/link.ld` if the measured image requires it
- Modify `src/targets.json`/`cmake` only if the map needs a target field
- Report: `.superpowers/sdd/2026-11-30-libgs_c-s6-xtensa/task-4-report.md`

**Interfaces:**
- Consumes: Task 2 archive, Task 3 fixture.
- Produces: a measured ESP32 map, a chosen two-stage load strategy, exact `esptool write_flash` offsets, GPIO2 level, and a commit for any map/script fix.

- [x] **Step 1: Build a raw image.** Use the call0 `crt0`/`link.ld`; convert with `esptool elf2image`; inspect with `esptool image-info`.
- [x] **Step 2: Choose the load strategy.** ROM loads `BOOTLOADER_FLASH_OFFSET 0x1000`; a raw app at `0x10000` is not started by ROM. Use the ESP-IDF bootloader at `0x1000` + partition table at `0x8000` + app at `0x10000`, or write a minimal second stage; document the prerequisite bootloader build/binary and the exact `write_flash` offsets in the report. The IDF 6.3 bootloader also requires `esp_app_desc_t` (magic `0xABCD5432`) at the first bytes of the app's DROM segment; `crt0.S` emits it and `link.ld` places it first in `.rodata`.
- [x] **Step 3: Flash and observe.** Flash `/dev/ttyUSB0` (ESP32-D0WD-V3); reset; confirm GPIO2 responds and record the active level with its evidence (board schematic, pinout references, or a probe). Rebuild with `-DGS_LED_ACTIVE_LOW=<measured>` if it differs from the default; keep the measured value as the committed default in `t_bare32.c`. If the ROM console appears, adjust the image/offset and repeat.
- [x] **Step 4: Commit.** Commit the measured `GS_LED_ACTIVE_LOW` default with any `crt0.S`/`link.ld`/map fix as `libc: fix the esp32 image map` (subject <=72, body <=2 sentences); Task 5 is blocked until this commit exists. No commit if the measured map equals Task 2's and the default is already active low.

---

### Task 5: docs, CI and final regression

**Files:**
- Modify `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`
- Modify `docs/design/freestanding_libgs_c.md`, `docs/design/freestanding_libgs_c_s6_xtensa.md`
- `.github/workflows/ci.yml`: do not add an `esp32-none` step unless a job installs the Xtensa toolchain; record the local/hardware gate and keep `targets_test.py`/`gen_targets.py --check` in CI
- No library behavior change

**Interfaces:**
- Consumes: all previous tasks.
- Produces: docs with the Xtensa target, GPIO2, flash command, frozen riscv32 status; final gates.

- [x] **Step 1: Docs.** Name `esp32-none`, call0, core subset, GPIO2, image/flash, no qemu; mark `riscv32-none` frozen with its 7 PASS history.
- [x] **Step 2: Final gates.** `cmake --build`; x86 134; aarch64-linux 134; aarch64-none 6; `esp32-none` static PASS; explicit riscv32 build in a separate build dir (`cmake -B build-riscv32 -DGS_EXTRA_TARGETS="riscv32-none"`) -> 7 PASS; `targets_test.py`, `libc_discover_test.py`, `harness_target_test.py`, `gen_targets.py --check`, `git diff --check`.
- [x] **Step 3: Commit.** `docs: record the esp32 xtensa target`.
- [x] **Step 4: Report.** Toolchain versions, image/flash command, GPIO2 level, measured sizes, limitations.
