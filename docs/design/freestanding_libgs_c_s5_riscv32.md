# libgs_c S5: 32-битный freestanding на RISC-V32

Дата: 2026-11-30.
Статус: **riscv32-none заморожен 2026-11-30**. Первый рубеж S5 -
bare-core `riscv32-none` под qemu-system-riscv32 `virt` - реализован и
принят (7 PASS). Подключённая плата оказалась ESP32 (Xtensa), а не
ESP32-C3; дальнейшая 32-битная работа переориентирована на S6
(`docs/design/freestanding_libgs_c_s6_xtensa.md`). Цель `riscv32-none`
остаётся в таблице и коде, но исключается из сборки по умолчанию;
`riscv32-linux` в S5 не входит. `math/sqrt_soft.c` переиспользуется S6.
Связанные документы: `docs/design/freestanding_libgs_c.md`,
`docs/design/freestanding_libgs_c_s4_aarch64.md`,
`docs/superpowers/plans/2026-11-28-libgs_c-s4-aarch64.md`.

## 1. Зачем

S4 закрыл 64-битные Linux-цели и bare-скелет `aarch64-none`. Следующий
приоритет - 32-битный freestanding: проверить модель данных libgs_c и
Goose на 32-битных указателях и `size_t`, а затем получить работающий
bare-скелет на ESP32-C3 (RV32IMC, 32-bit RISC-V).

Уже измерено на 2026-11-30:

- `goose -o min.c min.goose` и `goose -o sieve.c samples/07_sieve.goose`
  компилируются `clang --target=riscv32-unknown-elf -march=rv32imac
  -mabi=ilp32` в ELF32 RISC-V без ошибок (`/tmp/opencode/rv32spike`);
- `runtime.c` (`goose --emit-runtime`) для RV32 падает только на
  per-arch заголовках libgs_c: `setjmp.h`, `fcntl.h`, `sys/stat.h`,
  `getentropy`; сам сгенерированный код программы 32-битную компиляцию
  проходит;
- `clang 20.1.8` умеет target `riscv32`; `qemu-system-riscv32 10.1`
  имеет машины `virt`, `sifive_e`, `sifive_u`, но **не** `esp32c3`;
- `riscv32-esp-elf-gcc`, ESP-IDF и `esptool` не установлены.

## 2. Цели

- Добавить цель `riscv32-none`: bare-подмножество libgs_c (core/strings,
  core/builtins, core/qsort, **math/sqrt_soft.c**, core/errno_bare),
  `crt0.S`, `link.ld`, `libgs_c.a`, `crt0.o`, `libgs_c.sym`, `link.ld`.
- Собрать `t_bare32.c` (memcpy/strlen/qsort/биты sqrt/запись в память)
  и прогнать под `qemu-system-riscv32 -machine virt` с выходом через
  `sifive_test`; запуск не требует платы.
- Добавить цель `esp32c3-none`: тот же core-набор, `crt0.S`/`link.ld`
  под SRAM ESP32-C3, GPIO MMIO и задержку; прошить и получить видимый
  blink на ESP32-C3.
- Сохранить x86-64/aarch64-приёмки без изменений.

## 3. Не-цели

- Полная POSIX/Linux-поверхность на RV32: syscalls, pthread, сигналы,
  файлы, stdio, malloc, `riscv32-linux` - отдельная волна, не S5.
- Goose-runtime и goose-приложения на bare: S4 уже зафиксировал, что
  bare-цель не принимает goose-программы; для 32-битного runtime нужен
  отдельный дизайн.
- Wi-Fi/BLE, USB, прерывания, MMU, UART-драйвер, полноценный загрузчик.
- ESP32 (Xtensa LX6) и ESP32-S3; только RISC-V32 ESP32-C3.
- Аппаратная FPU: ESP32-C3 - RV32IMC без FPU, `sqrt`/`sqrtf` в
  bare-наборе должны быть software или исключены из набора.

## 4. Ограничения и факты

- C-бэкенд Goose документирован как 64-bit little-endian; 32-битные
  `size_t`/указатели - главный риск, а не плата. Spike обязан измерить,
  какие 64-битные допущения реально ломаются в core-наборе.
- `math/core.c` сейчас имеет ветки `__aarch64__` (fsqrt) и `__x86_64__`
  (sqrtsd/sqrtss) с `#error` для остальных. Для RV32 он **не входит** в
  bare-набор: его `floor`/`ceil`/`fmod`/`fma` и т.п. на RV32IMC без FPU
  тянут soft-float libgcc-хелперы. Вместо него добавляется
  `math/sqrt_soft.c` только с `sqrt`/`sqrtf` на битовой арифметике;
  остальная математика в S5 не нужна.
- RV32IMC имеет 32-битные `mul`/`div`; 64-битные деления могут потянуть
  `__udivdi3`/`__umodti3` из libgcc. Приёмка должна проверять `nm -u`
  бинаря и отсутствие libgcc-хелперов, включая soft-float
  (`__adddf3`, `__mulsf3`, `__divdf3`, `__floatdidf`, `__truncdfsf2` и
  т.п.); core-набор не должен их требовать.
- `qemu-system-riscv32` не эмулирует ESP32-C3; для платы нужен
  ESP-IDF RISC-V toolchain (`riscv32-esp-elf-gcc`) и `esptool`.
- ESP32-C3: RV32IMC, 160 MHz, 400 KB SRAM, 384 KB ROM, GPIO matrix.
  Точная плата и LED-пин не зафиксированы; типовой DevKitM-1/SuperMini
  использует GPIO8 (active low). Пин должен быть параметром сборки.
- Загрузка bare-образа на C3 требует корректного image header/смещения
  flash; это отдельный риск, который снимается spike до полной приёмки.
- Все существующие гейты x86/aarch64/bare должны остаться зелёными;
  `check.py` не должен требовать qemu-riscv32 для старых целей.

## 5. Архитектура

### 5.1 Таблица целей

Добавить в `src/targets.json`:

- `riscv32-none`: `arch: riscv32`, `os: none`, `default_cc:
  riscv32-esp-elf-gcc`, `cflags/program_cflags: -march=rv32imc
  -mabi=ilp32 -ffreestanding ...`, `crt0: -Wl,-T,link.ld`, `lib_sources` -
  core-набор с `math/sqrt_soft.c` (без `math/core.c`),
  `qemu: qemu-system-riscv32`, `elf_machine: 0xf3` (EM_RISCV по ELF
  RISC-V Supplement, 243);
- `esp32c3-none`: тот же core-набор и `elf_machine`, но свой
  `crt0_src`/`link.ld` и `qemu` пустой (запуск только на железе).

`aarch64-none` остаётся без изменений; драйвер `--target` по-прежнему
отвергает bare-цели.

### 5.2 Артефакты и память

- `riscv32-none`: `arch/riscv32/crt0.S`, `arch/riscv32/link.ld`;
  qemu `virt` RAM с `0x80000000`, стек 64 KiB, `sifive_test` по
  `0x100000` для выхода, UART `0x10000000` только для отладочной
  печати. Без RWX, `Entry == _start`.
- `esp32c3-none`: `arch/esp32c3/crt0.S`, `arch/esp32c3/link.ld`;
  точные адреса SRAM/GPIO и формат загрузки **фиксирует Task 4 spike до
  Task 5**; известные базы - data SRAM `0x3FC80000`, GPIO
  `0x60004000`; стек 64 KiB, GPIO MMIO (`GPIO_OUT_W1TS/W1TC`,
  `GPIO_ENABLE`), простой busy-loop delay. `crt0` копирует `.data`,
  обнуляет `.bss`, ставит стек, зовёт `main`.
- `t_bare32.c`: проверяет `memcpy`, `strlen`, `qsort`, битовые паттерны
  `sqrt`/`sqrtf` от `math/sqrt_soft.c` и запись в `.data`/`.bss`; для
  qemu завершает через `sifive_test`; для C3 - blink-цикл.

### 5.3 Сборка и инструменты

- `riscv32-none`: ESP-IDF `riscv32-esp-elf-gcc` с
  `-march=rv32imc -mabi=ilp32`, `-nostdlib`; для приёмки -
  `qemu-system-riscv32 10.1`. Если используется clang, линкер задаётся
  явно (`--ld-path=<...>/ld.lld`), иначе clang 20 не находит `ld.lld`.
- `esp32c3-none`: тот же ESP-IDF toolchain + `esptool`; установка
  разрешена 2026-11-30.
- `scripts/gen_targets.py` порождает три представления; в
  `HOST_ARCH_PATTERNS` добавляется `riscv32` (иначе генератор отвергает
  цель), в `src/libgs_c/CMakeLists.txt` - ветка `GS_RISCV32_CC` и
  dispatch для обеих RV32-целей. `check.py` получает
  `--target riscv32-none` с bare-секцией и qemu-запуском;
  `esp32c3-none` - статические проверки и hardware-шаг.

## 6. План задач (черновик)

1. **32-битный data-model spike.** Скомпилировать `min.c`, `sieve.c` и
   core-набор libgs_c для `riscv32-unknown-elf`; зафиксировать ошибки,
   размеры `size_t`/указателей/`long`, 64-битные деления и helper-
   символы. Выход: отчёт, без коммита.
2. **`riscv32-none` target + core libc.** Добавить профиль, arch/crt0/
   link.ld, `math/sqrt_soft.c` (без `math/core.c`), `t_bare32`; собрать
   `build/libgs_c/riscv32-none/`; расширить `HOST_ARCH_PATTERNS` и
   CMake dispatch.
3. **qemu-приёмка.** `t_bare32` под `qemu-system-riscv32 -machine virt`,
   `sifive_test` exit; статические проверки ELF32/entry/no-RWX/
   no-libgcc; `check.py --target riscv32-none`.
4. **ESP32-C3 toolchain и image spike.** Поставить ESP-IDF RISC-V
   toolchain и esptool; собрать минимальный образ, прошить, увидеть
   UART/GPIO-сигнал; зафиксировать адреса SRAM/GPIO, image header и
   offset. Task 5 не начинается, пока этот отчёт не закрыт.
5. **`esp32c3-none` blink.** GPIO MMIO, delay, LED-пин, `t_bare32`
   blink-режим; прошить, проверить визуально/логическим анализатором.
6. **Регрессия и документы.** x86/aarch64/bare гейты; `gen_targets.py
   --check`; `docs/command_line.md`/`testing.md`/design-статус;
   финальный прогон.

## 7. Приёмка S5

- `riscv32-none`: `t_bare32` под qemu-system-riscv32 печатает/завершает
  `ok bare32` (или exit 0 через `sifive_test`); ELF32, `EM_RISCV=0xf3`,
  Entry `_start`, `.data`/`.bss`, нет RWX, `nm -u` пуст, нет
  `__aarch64_*`/`__udivti3`/`__umodti3`/`__multi3`.
- `esp32c3-none`: образ прошит, LED мигает с заданным периодом; GPIO-пин
  и active level задокументированы; повторная прошивка воспроизводима.
- x86-64 `check.py` 134 PASS, aarch64-linux 134 PASS, aarch64-none 6 PASS
  без изменений; `gen_targets.py --check` rc=0.
- В отчёте - фактические размеры, карта памяти, версии toolchain и
  ограничения (FPU, libgcc, image header).

## 8. Риски и решения

| Риск | Решение |
|---|---|
| 32-битные указатели ломают C-бэкенд | spike до плана; ограничить core-набор; при необходимости - отдельная правка модели данных |
| Нет FPU на C3 | software sqrt или исключить math из bare-набора с явной фиксацией |
| libgcc-хелперы 64-битных делений | `nm -u`/стоп-лист; не использовать 64-битное деление в core |
| ESP32-C3 image header/flash | отдельный spike с esptool; при неудаче - ESP-IDF app-обёртка, но тогда это не чистый freestanding |
| Нет `esp32c3` машины в qemu | qemu `virt` только для core; C3 - только железо |
| Плата/пин неизвестны | параметр сборки; начать с GPIO8 active low, подтвердить на плате |

## 9. Решения 2026-11-30

1. Первый рубеж - bare-core `riscv32-none` под qemu-system-riscv32
   `virt`, затем ESP32-C3.
2. ESP-IDF RISC-V toolchain и `esptool` устанавливать разрешено.
3. Плата - ESP32-C3 DevKitV1; LED на GPIO2. Active level уточняется на
   железе и задаётся макросом `GS_LED_ACTIVE_LOW` (по умолчанию active
   low).
4. `math/core.c` в RV32 bare-набор **не входит** (он тянет soft-float
   helpers); вместо него `math/sqrt_soft.c` с битовыми `sqrt`/`sqrtf`.
5. `riscv32-linux` (полный POSIX) в S5 не входит; отдельная волна после
   bare-core.
6. Toolchain - `riscv32-esp-elf-gcc` из ESP-IDF; `ld.lld` требуется только
   при сборке через clang и задаётся явным `--ld-path`.
7. ESP32-C3 memory map и image header фиксируются Task 4 до Task 5.
8. 2026-11-30: `riscv32-none` заморожен, потому что подключённая плата -
   ESP32-D0WD-V3 (Xtensa), а не C3. S6 ведёт Xtensa-цель; qemu-приёмка
   riscv32 остаётся историческим результатом.
