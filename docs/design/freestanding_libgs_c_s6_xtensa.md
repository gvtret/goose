# libgs_c S6: 32-bit freestanding на ESP32 (Xtensa LX6)

Дата: 2026-11-30.
Статус: предложение, требуется правка S5-плана и подтверждение.
Связанные документы: `docs/design/freestanding_libgs_c_s5_riscv32.md`,
`docs/design/freestanding_libgs_c.md`.

## 1. Зачем и что изменилось

S5 был спроектирован под ESP32-C3 (RV32IMC). Фактически подключённая плата -
**ESP32 DevKitV1 (ESP32-D0WD-V3, Xtensa LX6, 240 MHz, 520 KB SRAM)**.
Пользователь выбрал вариант «переориентировать на ESP32 Xtensa».

Уже измерено 2026-11-30:

- `xtensa-esp32-elf-gcc` 16.2.0 установлен из ESP-IDF; `-dumpmachine` ->
  `xtensa-esp32-elf`; `esptool 5.7.0` видит плату на `/dev/ttyUSB0`;
- `goose -o min.c` и `sieve.c` компилируются `xtensa-esp32-elf-gcc -mlongcalls
  -ffreestanding -fno-builtin ... -c` в ELF32 Xtensa. Это подтверждает
  32-битную компиляцию сгенерированного C; остаётся runtime/libc.
- `qemu-system-xtensa -machine help` не содержит ESP32; есть `virt`, `sim`,
  `kc705`, `lx200`, `lx60`, `ml605` - только dc232b/de212, не LX6.
  Поэтому приёмка ESP32 - на железе; qemu может проверить лишь общий
  Xtensa-код, не ESP32.

## 2. Цели

- Цель `esp32-none` (Xtensa LX6 bare): core-подмножество libgs_c
  (`core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/sqrt_soft.c`,
  `core/errno_bare.c`), `crt0.S`, `link.ld`, GPIO2 blink.
- `esptool` image/flash: прошить, увидеть blink GPIO2 (active level
  уточняется), зафиксировать команды.
- Сохранить x86-64/aarch64/riscv32-none гейты без изменений.

## 3. Не-цели

- ESP32-C3/RV32 (S5 остаётся как отдельная цель, но железо не проверено).
- Wi-Fi/BT, FreeRTOS/ESP-IDF runtime, UART-драйвер, прерывания, MMU.
- Goose runtime/приложения на bare; S5-правило сохраняется.
- Xtensa windowed ABI (ESP32 windowed registers), если он ломает
  freestanding-стек; это отдельный риск.

## 4. Ограничения и риски

- ESP32 - 32-битный Xtensa LX6; C-бэкенд Goose документирован как 64-bit.
  `xtensa-esp32-elf-gcc` компилирует сгенерированный C, но нужно проверить
  `size_t`/указатели, `__int128`, `__udivdi3`, soft-float helpers.
- ESP32 имеет FPU? LX6 имеет single-precision FPU; double - software.
  `math/sqrt_soft.c` (bit-only) подходит; `math/core.c` не входит.
- Окно регистров Xtensa (`windowed` ABI) и `-mlongcalls`; нужно выбрать
  ABI и проверить `crt0`/`link.ld`.
- ESP32 image header/flash offset: `esptool elf2image` + `write_flash`;
  bootloader/ROM constraints надо измерить.
- qemu не эмулирует ESP32; аппаратная приёмка обязательна.
- GPIO2 DevKitV1: active level уточнить; возможно, LED active high/low.
- FreeRTOS/ESP-IDF не используются; ROM-функции не вызываются.

## 5. Архитектура

- `src/targets.json`: `esp32-none`, `arch: xtensa`, `os: none`,
  `default_cc: xtensa-esp32-elf-gcc`, `cflags/program_cflags`:
  `-mlongcalls -ffreestanding ...` (без aarch64/x86/riscv-only flags),
  `crt0: -Wl,-T,link.ld`, `crt0_src: arch/xtensa/crt0.S`,
  `lib_sources` - 5 core files, `qemu: ""`, `machine: "Xtensa"`,
  `elf_machine: 0x5e` (EM_XTENSA 94), `pending_sources: []`.
- `scripts/gen_targets.py`: `HOST_ARCH_PATTERNS["xtensa"]` (например
  `^(xtensa|xtensa-esp32)$`); `targets_test.py` пять целей.
- `src/libgs_c/CMakeLists.txt`: `GS_XTENSA_CC` + dispatch.
- `arch/xtensa/crt0.S`: `_start` из ROM? ESP32 reset vector/ROM bootloader;
  stack, `.data` copy, `.bss` zero, `main`, `wfi`.
- `link.ld`: ESP32 DRAM/IRAM map (из ESP-IDF `esp32` ld), RX/RW, no RWX,
  64K stack.
- `t_bare32`/`t_blink32.c`: GPIO2 enable/output toggles; `GS_BARE_QEMU`
  not used; UART0 `0x3FF40000` for debug.
- `check.py --target esp32-none`: static ELF32 Xtensa, Entry, sections,
  no RWX, empty `nm -u`; no qemu; hardware step manual.
- `package_release`/docs update; `riscv32-none` stays.

## 6. План задач (черновик)

1. Data-model spike: compile `min.c`/`sieve.c` and core subset with
   `xtensa-esp32-elf-gcc`; record 64-bit/soft-float/windowed-ABI blockers.
2. `esp32-none` target + core archive + `crt0.S`/`link.ld` + CMake dispatch.
3. Image/flash spike: `esptool elf2image`, flash offsets, boot/reset, GPIO2.
4. `t_blink32` + static gate + hardware blink.
5. Docs/regression x86/aarch64/riscv32.

## 7. Приёмка

- `xtensa-esp32-elf-nm -u` of the final image empty; no `__udivdi3`,
  `__umoddi3`, `__multi3`, soft-float helpers.
- `esptool` image header/offset documented; flash reproducible.
- GPIO2 blinks at a fixed period; active level documented.
- x86 134 PASS, aarch64-linux 134 PASS, aarch64-none 6 PASS,
  riscv32-none 7 PASS unchanged.

## 8. Открытые вопросы

1. Оставляем ли `riscv32-none` в S5/репозитории как отдельную цель или
   замораживаем? (Рекомендация: оставить; qemu-приёмка уже зелёная.)
2. Какой ABI Xtensa: windowed или call0? ESP-IDF использует windowed;
   call0 проще для freestanding, но несовместим с кодом IDF.
3. GPIO2 active level: подтвердить на плате.
4. Нужно ли переносить S5-план в S6 или создать отдельный план с
   переиспользованием core/sqrt.