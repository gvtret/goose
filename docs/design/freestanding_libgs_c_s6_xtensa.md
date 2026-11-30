# libgs_c S6: 32-bit freestanding на ESP32 (Xtensa LX6)

Дата: 2026-11-30.
Статус: выполнено 2026-11-30. Плата ESP32-D0WD-V3, IDF 6.3
bootloader + esptool; UART `ok bare32`, LED GPIO2 мигает. Отчёты Task 1-4 -
в `.superpowers/sdd/2026-11-30-libgs_c-s6-xtensa/`.
Связанные документы: `docs/design/freestanding_libgs_c_s5_riscv32.md`,
`docs/design/freestanding_libgs_c.md`.

## 1. Зачем и что изменилось

S5 был спроектирован под ESP32-C3 (RV32IMC). Фактически подключённая плата -
**ESP32 DevKitV1 (ESP32-D0WD-V3, Xtensa LX6, 240 MHz, 520 KB SRAM)**.
Пользователь выбрал вариант «переориентировать на ESP32 Xtensa».

Уже измерено 2026-11-30:

- `xtensa-esp32-elf-gcc` 16.2.0 установлен из ESP-IDF; его
  `-dumpmachine` -> **`xtensa-esp-elf`** (не `xtensa-esp32-elf`), поэтому
  CMake-инструменты берутся как `xtensa-esp-elf-{ar,ranlib,nm}`; алиасы
  `xtensa-esp32-elf-*` тоже есть. Дизассемблер - `xtensa-esp32-elf-objdump`,
  не `llvm-objdump`: LLVM 20.1.8 декодирует Xtensa частично (короткие и
  расширенные коды - `<unknown>`, у ветвлений нет имён символов), поэтому
  якоря гейта `call0 <main>`, `rsil`, `s8i a0` по нему не читаются. `esptool 5.7.0` видит плату
  на `/dev/ttyUSB0`;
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
- Окно регистров Xtensa (`windowed` ABI) не используется: call0 + `-mlongcalls`
  + `-mtext-section-literals`; `link.ld` обязан содержать `.literal` перед
  `.text`, иначе `l32r: literal placed after use`. `sqrt_soft.c` использует
  `rfr`; LX6 FPU CP0 должен быть включён в `crt0` (CPENABLE), иначе первый
  sqrt даст coprocessor exception.
- ESP32 image header/flash offset: `esptool elf2image` + `write_flash`;
  bootloader/ROM constraints надо измерить.
- qemu не эмулирует ESP32; аппаратная приёмка обязательна.
- GPIO2 DevKitV1: blue LED подключён `GPIO2 -> 1k -> LED -> GND`, active high по схеме DOIT и pinout-таблицам deepbluembedded/circuitstate/mokxi; `GS_LED_ACTIVE_LOW` - build-time константа (default 0). Это reference-derived, не инструментальное измерение: симметричный blink при любой полярности выглядит одинаково, меняется только фаза.
- FreeRTOS/ESP-IDF не используются; ROM-функции не вызываются.

## 5. Архитектура

- `src/targets.json`: `esp32-none`, `arch: xtensa`, `os: none`,
  `default_cc: xtensa-esp32-elf-gcc`, `cflags/program_cflags`:
  `-mabi=call0 -mlongcalls -mtext-section-literals -ffreestanding ...`
  (без aarch64/x86/riscv-only flags),
  `crt0: -Wl,-T,link.ld`, `crt0_src: arch/xtensa/crt0.S`,
  `lib_sources` - 5 core files, `qemu: ""`, `machine: "Xtensa"`,
  `elf_machine: 0x5e` (EM_XTENSA 94), `pending_sources: []`.
- `scripts/gen_targets.py`: `HOST_ARCH_PATTERNS["xtensa"] = "^xtensa"`
  (triple `xtensa-esp-elf`/`xtensa-esp32-elf` both start with it);
  `targets_test.py` пять целей.
- `src/libgs_c/CMakeLists.txt`: `GS_XTENSA_CC` + dispatch.
- `arch/xtensa/crt0.S`: call0-паттерн с literal pool:
  `j .Lbody; .literal_position; .literal .Lstack, _stack_top; .Lbody: l32r a1, .Lstack`; далее `rsil a2, 15`, stack, `.data` copy, `.bss` zero, CPENABLE+`rsync`, `call0 main`, парк `j 5b`. `_start` не обязан быть первым байтом; важен `e_entry`; CPENABLE строго до первого `rfr` в `sqrt_soft`.
- `link.ld`: ESP32 flash-mapped `.literal` затем `.text` at `0x400D0020`
  (RX), `.rodata` в DROM at `0x3F400020` (R), DRAM `.data`/`.bss` at
  `0x3FFB0000` (RW), no RWX, 64K stack. `.rodata` не в IROM: на ESP32
  instruction memory допускает только выровненный 32-битный доступ, а
  строковые литералы и байтовые таблицы читаются `l8ui` через data bus,
  поэтому ESP-IDF держит rodata в `drom0_0_seg`. `.literal` обязателен: с
  `-mlongcalls`/`-mtext-section-literals` литералы попадают в `.literal`,
  и скрипт без него падает с `l32r: literal placed after use`.
  Первые 256 байт DROM - `esp_app_desc_t` (`magic_word 0xABCD5432`,
  `mmu_page_size 16`, DIO): IDF 6.3 bootloader отвергает образ, если
  первый сегмент короче дескриптора (измерено на плате 2026-11-30).
- `t_bare32`: GPIO2 enable/output toggles (GPIO `0x3FF44000`);
  `GS_BARE_QEMU` not used; UART0 `0x3FF40000` for the `ok bare32`
  report. TLS не поддерживается: `.tdata/.tbss` дают ошибку линковки.
- `check.py --target esp32-none`: static ELF32 Xtensa, Entry, sections,
  no RWX, empty `nm -u`; `dis_for(spec)` выбирает `xtensa-esp32-elf-objdump`;
  no qemu; hardware step manual.
- `package_release`/docs update; `riscv32-none` stays.

## 6. План задач (черновик)

1. Xtensa call0 data-model spike: `min.c`/`sieve.c`, core subset,
   `rfr`/CPENABLE, literal-pool link probe.
2. `esp32-none` target + core archive + CMake dispatch (map/script may be
   temporary).
3. `t_bare32` GPIO2 + static gate (`dis_for`/xtensa objdump), no qemu.
4. Image/map/bootloader: `esptool elf2image`, `write_flash`, ROM/bootloader,
   GPIO2; this task owns `crt0.S`/`link.ld`/map fixes and commits them.
5. Docs/CI/regression x86/aarch64/riscv32-frozen.

## 7. Приёмка

- `xtensa-esp-elf-nm` (алиас `xtensa-esp32-elf-nm`) `-u` of the final image empty; no `__udivdi3`,
  `__umoddi3`, `__multi3`, soft-float helpers.
- `esptool` image header/offset documented; flash reproducible.
  Измерено: IROM `0x400D0020` (RX), DROM `0x3F400020` (R, первые 256
  байт - `esp_app_desc_t` с magic `0xABCD5432`), DRAM `0x3FFB0000` (RW);
  IDF bootloader `0x1000`, partition table `0x8000`, app `0x10000`.
- GPIO2 blinks at a fixed period; active level documented as
  reference-derived: DOIT DevKit V1 `GPIO2 -> 1k -> LED -> GND`, active
  high (`GS_LED_ACTIVE_LOW 0`); a symmetric blink does not distinguish
  the level, only the phase.
- Сборка: `xtensa-esp32-elf-gcc` 16.2.0, `esptool` 5.7.0; образ
  принимается bootloader'ом, UART `ok bare32` после всех контрактов
  фикстуры, без перезагрузок.
- x86 134 PASS, aarch64-linux 134 PASS, aarch64-none 6 PASS,
  riscv32-none 7 PASS, `esp32-none` 6 PASS.

## 8. Решения 2026-11-30

1. `riscv32-none` остаётся в таблице и коде, но замораживается:
   исключается из default `GS_EXTRA_TARGETS`, собирается только явной
   конфигурацией.
2. ABI - call0 (`-mabi=call0 -mlongcalls -mtext-section-literals`).
3. GPIO2 active level подтверждается на плате в Task 4; по умолчанию
   active high (DOIT DevKit V1, GPIO2 -> 1k -> LED -> GND).
4. План S6 отдельный, core/sqrt переиспользуется.
5. `riscv32-none 7 PASS` - только при явной сборке, не в дефолтном CI.
6. IDF 6.3 bootloader требует `esp_app_desc_t` в первых байтах DROM:
   `crt0.S` эмитит дескриптор в `.app_desc`, `link.ld` ставит его первым
   в `.rodata`; без него bootloader отвечает "too short for app
   description" и образ не загружается.
