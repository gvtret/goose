# libgs_c S4: профили цели, aarch64-linux и bare-metal скелет

Дата: 2026-11-27.
Статус: проект на согласование; вопросы builder-check закрыты проб 2026-11-28
(TLS-смещения aarch64, qemu/strace/ulimit, кросс-компилятор, bare-линковка).
Связанные документы: `docs/design/freestanding_libgs_c.md` (дизайн v1),
`docs/design/freestanding_libgs_c_s3_remainder.md` (S3), `docs/superpowers/plans/2026-11-26-libgs_c-minor-hardening.md` (последняя волна).

## 1. Зачем

`libgs_c` и профиль `--freestanding` сейчас жёстко x86-64: arch-слой в
`src/libgs_c/arch/x86_64`, таблица syscall-номеров x86-64 (0 из 70 номеров
совпадают с asm-generic), гейт драйвера `#if ... __x86_64__`, артефакты
`build/libgs_c.a`/`build/crt0.o` без подкаталога цели, а харнесс и упаковка
не различают архитектуры. Из-за этого новый arch требует правок в десятке
мест без единой точки правды.

Этап даёт две вещи: (1) цель как данные - один версионированный профиль
описывает arch, ОС, syscall-слой, crt0, флаги, линкер и способ запуска;
(2) первый не-x86 порт - aarch64-linux с полной приёмкой под qemu-aarch64,
плюс собираемый, но не запускаемый bare-metal скелет `aarch64-none`.

## 2. Цели и не-цели

### Цели

- Таблица профилей цели в драйвере; `--target` выбирает профиль; профиль
  x86_64-linux остаётся поведением по умолчанию для `--freestanding`.
- Артефакты `libgs_c` разделены по цели; поиск, кэш рантайма и упаковка
  знают имя цели.
- aarch64-linux: crt0, syscall ABI (asm-generic), TLS/TCB, pthread/clone/
  futex, сигналы, setjmp, atomics, математика, `struct stat`, `fcntl`,
  полный `posix_selftest`, все C-фикстуры, math-корпус и `t_app_*`.
- Приёмка aarch64 - отдельный CI-job: кросс-gcc, qemu-aarch64, полный набор
  и ELF-проверки с проверкой `Machine: AArch64`.
- bare-metal скелет `aarch64-none`: crt0 со стеком из linker-символа,
  обнуление bss, вызов `main`, вечный цикл; core-подмножество библиотеки
  (строки/память/ядро математики) без OS-слоя; приёмка - сборка, ELF и
  дизассемблер без syscall-инструкций.

### Не-цели

- macOS/Windows freestanding; ARM32, RISC-V, wasm; bare-metal с MMU, UART,
  прерываниями, кучей и printf - отдельные проекты.
- Полная goose-программа на bare-metal: runtime требует OS-сервисы, скелет
  проверяется C-фикстурой.
- Изменение поведения x86-64-профиля, его ABI или имён артефактов, которые
  видит пользователь (`build/libgs_c.a` раскладка может измениться только
  вместе с обновлением документации и скриптов).
- Двоичная совместимость с glibc/musl на любой архитектуре.

### Анти-цели

- Тихий запуск x86-64-артефакта как «aarch64»: приёмка обязана проверять
  `Machine`.
- Вторая копия логики на arch: различия только в `arch/<name>/` и
  профиле цели; core/OS-слои общие.
- Расширение публичного POSIX-набора: только то, что уже есть в v1.

## 3. Текущее состояние (факты)

- Arch-файлы: `src/libgs_c/arch/x86_64/{crt0.S,syscall.S,sigreturn.S,
  setjmp.S,thread_start.S,start.c}`; arch-привязки вне arch:
  `core/lock.h:12` (`pause`), `thread/tls.c:65,160,175` (`arch_prctl`,
  `%fs`), `thread/tcb.h:9-15,40-45` (variant 2), `thread/pthread.c:24-44`
  (clone-флаги и место TLS), `math/core.c:122,128` (`sqrtsd`/`sqrtss`),
  `include/sys/stat.h:7-31` (layout x86-64), `include/fcntl.h:15`
  (`O_DIRECTORY`), `include/signal.h:42` (`SA_RESTORER`), `include/setjmp.h`
  (jmp_buf x86-64).
- `include/sys/syscall.h` - 70 номеров x86-64, совпадений с asm-generic нет;
  из используемых имён на aarch64 нет `arch_prctl`, `pause` и путь-форм
  `open, stat, lstat, access, chmod, mkdir, rmdir, unlink, symlink,
  readlink, rename, link, dup2, fork, poll, select, time, getdents`
  (`newfstatat` на aarch64 есть, номер 79).
- Драйвер: гейт `src/main.cpp:1636` по хосту; `FindGsLibc` ищет
  `libgs_c.a`/`crt0.o`/`include` без цели; `Toolchain` не знает цели;
  кэш рантайма (`src/build.h:299-311`) не содержит цели; `--cc` принимает
  только gcc/clang/cc по баннеру.
- CMake: `src/libgs_c` и переменные путей только на Linux x86-64;
  `GS_C_CFLAGS` содержит x86-специфичный `-fcf-protection=none`;
  `crt0.o` - custom-команда из `arch/x86_64/crt0.S`.
- Харнесс: `test/freestanding/run.py` берёт `CC` из окружения, но линкует
  `build/crt0.o`/`build/libgs_c.a`; `check.py` требует ровно
  `--exe build/goose`, проверяет ELF без `Machine`, chroot без qemu,
  strace по realpath бинаря (при запуске через qemu не включится),
  `ulimit`/`--stack-reserve` через bash.
- Упаковка: `scripts/package_release.py` кладёт один `libgs_c/` без цели;
  release-матрица x86-64/macOS/Windows.
- Инструменты окружения: `gcc-aarch64-linux-gnu` 15.2 и `qemu-user` 10.1
  установлены локально (apt, 2026-11-28), поэтому aarch64-приёмка
  исполнима до CI; `qemu-aarch64` - static-pie и работает в chroot;
  `llvm-objdump` есть, binutils `objdump -d` aarch64 не умеет;
  проба 2026-11-28: статический aarch64-бинарь (`write` 64,
  `exit_group` 94) выполняется через qemu и под `ulimit -v 262144`
  (код выхода сохраняется), а bare-ссылка с `link.ld` даёт
  `Machine: AArch64`, `Type: EXEC`, пустой `nm -u`, ноль `svc` в
  `llvm-objdump -d` и предупреждение `LOAD segment with RWX
  permissions`. zig cc несовместим с профилем (`-fno-pic`,
  `-print-file-name=include`, чужие заголовки); clang+lld (22) собирает
  aarch64, но вне объёма этого плана.

## 4. Решения

### 4.1 Цель как данные

Единый источник - `src/targets.json` (машиночитаемый, с
`schema_version: 1`). На configure из него генерируются `targets.h`
(`struct TargetSpec` для C++), `targets.cmake` (для сборки библиотек) и
`targets.py` (для `run.py`/`check.py`); тест приёмки сверяет три
представления между собой. Причина: C++-таблица не читается ни CMake, ни
Python, а ручное "дублирование минимума" уже на первом же флаге
(`-mno-outline-atomics`, см. 4.10) ломает x86-сборку, если угадать
место. Поля:

| Поле | Смысл |
|---|---|
| `name` | `x86_64-linux`, `aarch64-linux`, `aarch64-none` |
| `arch` | `x86_64`/`aarch64` - выбор `arch/<arch>/`, syscall-заголовка |
| `os` | `linux`/`none` |
| `default_cc` | `cc` (host) / `aarch64-linux-gnu-gcc` |
| `cflags`/`link_flags` | пер-целевые флаги: `-fcf-protection=none` только x86 (на aarch64 принимается, но бессмыслен), `-mno-outline-atomics` только aarch64 |
| `crt0` | исходник crt0 и имя объекта; для bare - `-Wl,-T,<ld>` |
| `lib_sources` | `full` (весь libgs_c) или `core` (bare-подмножество) |
| `qemu` | команда запуска (`qemu-aarch64`) или пусто |
| `machine` | ожидаемая строка `Machine` для ELF-проверки |
| `features` | доступные семейства: `stdio`, `files`, `threads`, `signals` |

Выбор: `goose build --freestanding [--target NAME]`; без флага -
`x86_64-linux`. Порядок выбора компилятора: `--cc` -> `GOOSE_CC` ->
`default_cc` профиля -> автоопределение хоста. `--cc` должен принимать
имя из PATH (сейчас `toolchain.h:358-482` отвергает всё, кроме
clang/gcc/cc), иначе `aarch64-linux-gnu-gcc` недоступен. Соответствие
цели проверяется через `<cc> -dumpmachine` (`aarch64*` против `x86_64*`);
несовпадение - отказ, чтобы не собрать молча чужую архитектуру.
Гейт `#if __linux__/__x86_64__` заменяется проверкой профиля и наличия
артефактов цели: на macOS/Windows `--freestanding` без `GOOSE_LIBC_PATH`
отказывается с сообщением, называющим цель; кросс-сборка с хостов Apple
допускается, но CI её не проверяет. `--target` вне `--freestanding`
отвергается. `aarch64-none` в списке `--target` отсутствует: цель видна
только CMake и харнессу, bare не принимает goose-программы.

### 4.2 Артефакты и поиск

Раскладка: `build/libgs_c/<target>/{libgs_c.a,crt0.o,include,libgs_c.sym}`.
`FindGsLibc` получает имя цели и ищет подкаталог; `GOOSE_LIBC_PATH` может
указывать на корень с подкаталогами или на каталог цели. Плоская форма
`<dir>/{libgs_c.a,crt0.o,include}` остаётся fall-back только для
`x86_64-linux` (существующие сборки и пользователи `GOOSE_LIBC_PATH` не
ломаются); для чужих целей плоская форма не принимается - иначе `crt0.o`
другой архитектуры просочился бы молча.
Кэш рантайма включает `target` в ключ. Пакеты релиза - по цели:
`libgs_c/<target>/...`; release.yml в этом этапе по-прежнему собирает
только x86-64-пакеты, aarch64 доступен из build-дерева и CI.
`GOOSE_LIBC_CRT0`/`GOOSE_LIBC_INCLUDE` не должны иметь приоритета над
проверкой цели: `check.py`/драйвер сверяют `readelf -h` объекта (и
`ar t`/machine архива), иначе явный env-путь вернёт тот самый тихий
чужой `crt0.o`, который запрещает анти-цель.
Формулировка "x86-путь не меняется" означает "не меняется по составу
проверок": пути переезжают в `build/libgs_c/x86_64-linux/`, и `run.py`,
`check.py`, `package_release.py`, `docs_case` обновляются в той же задаче.

CMake: в одном проекте один `CMAKE_C_COMPILER`, поэтому
`add_library(libgs_c_aarch64 ...)` с чужим компилятором невозможен.
Кросс-архивы собираются per-target custom-командами (каждый `.c`/`.S`
через `${GS_AARCH64_CC}` с его же `-print-file-name=include`, свой `ar`,
свой `nm` для манифеста) либо отдельным CMake-проектом через
ExternalProject; дизайн фиксирует первую схему как более простую и
наблюдаемую. Если кросс-компилятора нет - цель пропускается с
сообщением, x86-сборка не ломается.
`arch/x86_64/start.c` переезжает в arch-нейтральное место
(`core/start.c`): `__gs_start_c`, `environ`, `__gs_auxv` не зависят от
архитектуры, и вторая копия нарушила бы анти-цель "без дублей". В
`arch/<arch>/` остаются только `.S`-файлы.

### 4.3 Syscall-слой

`include/sys/syscall.h` разделяется: общие имена + `#if defined(__x86_64__)`
(x86-номера) / `#elif defined(__aarch64__)` (asm-generic номера).
Контракт имён: `SYS_*` определён только там, где вызов существует;
`syscall()` остаётся сырым pass-through (трансляция номеров исказила бы
четырёхаргументный `openat`). Обёртки `os/linux/*.c` выбирают вызов
per-arch, публичные POSIX-имена (`open`, `stat`, `mkdir`, `symlink`)
не меняются. Фикстурам разрешён `#if defined(__aarch64__)`: смысл и
число проверок `posix_selftest` те же, но raw-syscall места используют
доступные цели (`SYS_symlink` на x86, `SYS_symlinkat` на aarch64).
На aarch64:

- `open` -> `openat(AT_FDCWD, path, flags, mode)`;
- `stat`/`lstat` -> `newfstatat(AT_FDCWD, path, buf, 0|AT_SYMLINK_NOFOLLOW)`;
  `fstat` -> `newfstatat(fd, "", buf, AT_EMPTY_PATH)`;
- `mkdir` -> `mkdirat`, `unlink` -> `unlinkat`, `symlink` ->
  `symlinkat`, `readlink` -> `readlinkat`, `rename` -> `renameat`,
  `access` -> `faccessat`; `stat`/`lstat`/`fstat` идут через `newfstatat`
  (номер 79, на x86-64 это тот же вызов `SYS_newfstatat`);
- `fchmod` остаётся `SYS_fchmod` (x86-64 91, aarch64 52): вызов есть на
  обеих целях, отдельной работы не требует. `fchmodat2` (452) не
  используется: он потребовал бы ядро >= 6.7, а `fchmodat(fd, "", ...)`
  даёт `ENOENT` - путь через `fchmodat` выбора нет;
- `arch_prctl` отсутствует: TP ставится `msr tpidr_el0` (см. 4.4);
- `pause` отсутствует: реализуется через `rt_sigsuspend` (номер 133) с
  текущей маской (блокируется до сигнала, контракт `-1/EINTR` сохраняется);
- `clone` - номер 220, порядок аргументов aarch64
  `(flags, stack, parent_tidptr, tls, child_tidptr)`;
- `futex` - 98, `exit`/`exit_group` - 93/94, `rt_sigreturn` - 139 (при
  возврате из обработчика restorer не нужен).

Реализация: `arch/<arch>/syscall.S` с общим C-контрактом
`__gs_syscall6`; per-arch обёртки в `os/linux/*.c` через `#if`, без второй
копии файлов.

### 4.4 TLS и TCB

- x86-64 сохраняет variant 2: TCB сразу за выровненным блоком, TP=%fs
  указывает в TCB, поля по отрицательным смещениям.
- aarch64 - вариант 1, и смещения берём из СВЯЗАННОГО бинаря (объектник
  вводит в заблуждение). Проба 2026-11-28 (`__thread int a; __thread
  char b[32]; __thread long c;`, `-ftls-model=local-exec`): в `.o`
  смещения `#0`/`#10`/`#30`, в linked ELF - `add #0x10`, `#0x20`,
  `#0x40`; символы TLS стоят на 0x0/0x10/0x30 от `_TLS_MODULE_BASE_`.
  GNU ld и lld (clang-22) дают одинаковый зазор: TLS-образ начинается
  с `TP + 16`, первые 16 байт - ABI-заголовок варианта 1.
- Layout aarch64: `TP` = начало 16-байтного ABI-заголовка; в `TP + 0`
  пишем указатель на `struct gs_tcb` (как `%fs:0` на x86), TLS-образ -
  `TP + 16` (`p_filesz` из `p_vaddr`, до `align_up(p_memsz, p_align)`
  нули), `struct gs_tcb` - сразу за образом: `TP + 16 +
  align_up(p_memsz, max(p_align,16))`. `TP` выбирается так, чтобы
  `TP + 16` был выровнен на `p_align` (проба с `aligned(32)` даёт
  `p_align = 0x20`, и выровнен должен быть именно образ, а не `TP`).
  Размеры `__gs_tls_init`/`__gs_tls_tcb_new` растут на 16, `tcb->
  tls_block` означает базу отображения, а не образ; поля TCB получают
  per-arch смещения под `_Static_assert`.
- x86-64 остаётся как есть: TCB сразу после выровненного блока, TP=%fs
  внутри TCB (`%fs:0` - self), TLS-переменные по отрицательным
  смещениям, поля TCB по положительным.
- `clone` с `CLONE_SETTLS` на aarch64 получает именно `TP`, а не
  `struct gs_tcb` (на x86 variant 2 это допустимо, здесь - нет).
- В дочернем потоке после `svc` `x0 = 0`, а стек уже установлен ядром
  (`newsp`): `thread_start.S` НЕ делает `mov sp, x0` (проба: поток
  падал). SP берётся как есть, `x0` используется только как маркер
  возврата clone.
- `tcb.h`: смещения и `static_assert` под `#if arch`; функции
  `__gs_tls_init` (main) и `__gs_tls_new` (worker) per-arch: x86 -
  `arch_prctl(ARCH_SET_FS)`, aarch64 - копия PT_TLS и `msr tpidr_el0`
  (либо tls-аргумент `clone`); worker: clone с TLS-указателем (x86 -
  5-й аргумент `%r8`, aarch64 - 4-й `x3`), стартовый asm читает
  TLS-указатель из сохранённого слота.
  Пустое начало: при входе в `_start` под qemu-aarch64 10.1 и `tpidr_el0`,
  и `tpidrro_el0` равны 0 (проба 2026-11-28), так что библиотека обязана
  установить TP сама; запись в `tpidr_el0` из EL0 под qemu разрешена.
- `thread_start.S` aarch64: SP уже выставлен ядром, TLS уже в
  `tpidr_el0` (аргумент `clone`), дальше - вызов обёртки `pthread_exit`
  и финальный `exit`; выравнивание 16 байт.

### 4.5 Сигналы, setjmp, atomics, математика, ABI-структуры

- `include/signal.h`: `SA_RESTORER` и `sigreturn.S` - только x86-64;
  `sigaltstack`/`raise`/`kill`/`sigprocmask` общие по семантике, номера
  различаются (x86-64: `rt_sigprocmask` 14, `sigaltstack` 131;
  aarch64: 135, 132) и берутся из таблицы цели; проверено под qemu.
- Внутренняя kernel-структура `sigaction` per-arch: x86-64 - 32 байта
  `{handler@0, flags@8, restorer@16, mask@24}` (так в
  `os/linux/signal.c:12-17`, и на этом стоит зелёный `t_signal`), aarch64 -
  24 байта
  `{handler, flags@8, mask@16}` и `sigsetsize = 8`. Публичный
  `struct sigaction` остаётся общим, но конверсия на aarch64 игнорирует
  `sa_restorer`. `_Static_assert` на размеры; `posix_selftest.c:33` -
  под `#if defined(__x86_64__)`.
- Осознанное расхождение эмулятора: под qemu-aarch64 10.1 обработчик из
  24-байтной структуры устанавливается и вызывается, но её `sa_mask`
  не применяется (проба: во время обработчика блокирован только
  доставленный сигнал, observed = 0x200; вариант с `mask@24` даёт 7,
  потому что QEMU разбирает свой `target_sigaction` со slot restorer).
  Библиотека следует реальному ядру arm64; поэтому aarch64-прогон
  `posix_selftest` проверяет установку/доставку, блокирующие семантики
  сверяются через `sigprocmask`, а CI печатает строку известного
  расхождения qemu вместо молчаливого прохождения.
- `setjmp`: `jmp_buf` per-arch (x86 - 8 слотов; aarch64 - 22 слота:
  `x19-x28, x29, x30, sp, d8-d15`) с `_Static_assert(sizeof(jmp_buf) ==
  22*8)`. И `_setjmp`, и `_longjmp` - asm в `arch/aarch64/setjmp.S`
  (SP и callee-saved из C не восстановить); общим остаётся только
  обёртка `longjmp(env, val) -> _longjmp`. Совместимость с glibc
  `jmp_buf` не заявляется.
- atomics: `core/lock.h` - `pause` на x86, `yield` на aarch64 (проба:
  aarch64-ассемблер не знает `pause` - `unknown mnemonic 'pause'`);
  вызовы `__atomic_*` общие, но линковка без libgcc требует отдельной
  меры (4.10).
- математика: `sqrt`/`sqrtf` через `sqrtsd`/`sqrtss` (x86) и `fsqrt`
  (aarch64) в `math/core.c` под `#if`.
- `struct stat`: x86-64 - текущий layout (144, `st_size`=48); aarch64 -
  asm-generic layout (128; поля по `asm-generic/stat.h`), с
  `_Static_assert` на размер и смещения; `include/sys/stat.h` под `#if`.
- `O_DIRECTORY`: значения различаются и это не выдумка: musl
  `arch/aarch64/bits/fcntl.h` даёт `O_DIRECTORY 040000` / `O_DIRECT
  0200000`, а `arch/generic` - наоборот (`0200000`/`040000`); x86-64
  использует generic. Проба под qemu 2026-11-28: `openat(regular,
  O_RDONLY|0x4000)` -> `ENOTDIR`, а `0x10000` -> успех, то есть на
  aarch64 `O_DIRECTORY = 040000`. `include/fcntl.h` под `#if` с
  `_Static_assert` на оба значения; `/usr/include/asm-generic/fcntl.h`
  на хосте как ориентор использовать нельзя.
- `struct sigaction`, `sigset_t`, `struct dirent`, `FILE`, `pthread_*` -
  общие (LP64 и asm-generic совместимы по используемым полям).

### 4.6 Bare-metal скелет `aarch64-none`

- Профиль: `os=none`, `lib_sources=core`, `qemu=` пусто, `features` -
  только память/строки/ядро математики.
- `arch/aarch64-none/{crt0.S,link.ld}`: `_start` ставит 16-выровненный
  SP из `_stack_top`, копирует `.data` из LMA в VMA (`__data_start`/
  `__data_end`/`__data_load_start` - без этого инициализированные
  глобалы остаются мусором), обнуляет `.bss` по `__bss_start`/`_end`,
  вызывает `bl main`, после возврата - вечный `wfi`. `link.ld`: `PHDRS`
  с RX (`.text`/`.rodata`) и RW (`.data`/`.bss`/стек 64 KiB), без
  RWX-сегмента (проба без `PHDRS` даёт `LOAD segment with RWX
  permissions`); линковка с `-Wl,--build-id=none`.
- Сборка: `core`-подмножество с явным списком в профиле
  (`core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/core.c`)
  без `os/linux`, `stdio`, `thread`, `malloc`. `core/strings.c`
  содержит `strdup` на `malloc` - под `--gc-sections` он вычищается
  (проба: `nm -u` пуст), но это проверяется, а не предполагается.
  `errno` для bare - статическая переменная: `core/errno.c` сейчас
  `__thread`, поэтому нужна per-target конфигурация (или отдельный
  `errno_bare.c`). `math/core.c` без `#if` не собирается (`sqrtsd` -
  `unknown mnemonic`), то есть 4.5 обязателен и для bare.
- Публичный `include/` общий; bare-программа не использует OS-заголовки.
- Приёмка: фикстура `t_bare.c` (memcpy/strlen/sqrt) собирается
  `aarch64-linux-gnu-gcc -ffreestanding -nostdlib -static -no-pie -Wl,-T
  arch/aarch64-none/link.ld -Wl,-e,_start ...`; проверки: `file` ->
  aarch64 static, `readelf -h` Machine AArch64 + Entry `_start`,
  `llvm-objdump -d`: есть `bl main`, нет `svc #0`, нет `__aarch64_*`/
  `__udivti3`/`__umodti3`/`__multi3`, `nm -u` пуст, `readelf -l` без
  RWX, `readelf -S` содержит `.data`/`.bss`, `readelf -h` Entry равен
  `_start`. Запуск не производится (нет целевой машины): статические
  проверки обязаны быть сильными, иначе скелет сертифицирует неверный
  crt0.

### 4.7 Харнесс

- `run.py` получает `--target NAME` (по умолчанию `x86_64-linux`):
  `CC` (или `--cc`), `CFLAGS`/`LDFLAGS` из профиля, пути
  `build/libgs_c/<target>/{crt0.o,libgs_c.a,include}`, `qemu` для запуска
  (`qemu-aarch64 <exe>`); math-варианты: freestanding под qemu, hosted
  glibc и long-double остаются host-сборками (эталон математический).
- Математический baseline становится per-target
  (`math_ulp_baseline.x86_64-linux.txt`,
  `math_ulp_baseline.aarch64-linux.txt`): x86-файл остаётся истиной для
  x86, aarch64 пишет собственные максимумы с той же политикой 2/3 ULP;
  regeneration ради зелёного CI запрещён без решения по дизайну.
- `check.py` получает `--target`; `check_elf` требует
  `Machine: <machine>` профиля и использует `llvm-objdump` (binutils
  `objdump -d` на aarch64 даёт `can't disassemble for architecture
  UNKNOWN` - без этого гейт молча ослабевает).
- chroot: локальный `qemu-aarch64` - static-pie, копируется в root; на
  ubuntu-latest (noble) `qemu-user` динамический, поэтому job ставит
  `qemu-user-static`, а при его отсутствии `check.py` монтирует qemu и
  его загрузчик/библиотеки в root через уже используемый
  `unshare -r -m -p -f` (bind), а не копирует.
- strace: гостевой запуск выглядит как
  `execve("/usr/bin/qemu-aarch64", ["qemu-aarch64", "./prog"], ...)`
  (проба 2026-11-28), поэтому `started` включает фильтрацию по пути цели
  в argv, а не в первом аргументе `execve`; фильтр системных библиотек
  остаётся по путям `openat`.
- `ulimit -v`/`--stack-reserve`: статический aarch64-бинарь под
  `ulimit -v 262144` выполняется (проба вернула код 7). Goose-резерв
  2 GiB `MAP_NORESERVE` может не ужиться с лимитом и отображениями
  qemu: понижать `GS_STACK_*` не нужно - `gs_reserve_region` уже умеет
  делить регион пополам (проба под 256 MB: 2 GiB/1 GiB/512/256/128 MB
  падают, 64 MB проходит, `t_stack_reserve` с массивом 80 KB работает).
  Гейт печатает фактический резерв цели и требует, чтобы default-прогон
  прошёл, а `--stack-reserve 64K` - падал с текстом переполнения; если
  CI не укладывается, увеличивают `ulimit`, а не тихонько меняют
  семантику резерва.
- `Machine` проверяется ОБЯЗАТЕЛЬНО на каждом артефакте цели: 13 C-
  фикстур, `posix_selftest`, `t_forexit`, freestanding-вариант math,
  все `t_app_*`, bare-скелет. Сейчас `check_elf`/`run.py.elf_check`
  машину не смотрят вовсе, и x86-артефакт (например, из-за неверного
  `CC` в окружении) прошёл бы зелёным - это обесценивает весь job.
- `check_manifest` для aarch64 должен допускать линкерные символы этой
  цели (`__bss_end__`, `__end__`, `_bss_end__` - появляются в пробе),
  иначе манифест падает на безобидном.
- Любое отсутствие инструмента в aarch64-job (`strace`, qemu,
  `llvm-objdump`) - FAIL, а не тихий `skip`: иначе проверки исчезают из
  приёмки незаметно.
- `check.py --exe build/goose` сохраняет смысл, но пути переезжают на
  `build/libgs_c/x86_64-linux/` вместе с обновлением `run.py`,
  `package_release.py` и `docs_case`.

### 4.8 CI

Новый job `freestanding-aarch64` на `ubuntu-latest`:
`apt-get install gcc-aarch64-linux-gnu qemu-user qemu-user-static llvm
strace`, smoke-шаг (qemu запускает минимальный `-nostdlib` hello с
`exit_group 94`, `aarch64-linux-gnu-gcc` принимает `-mno-outline-atomics`,
`llvm-objdump` и статический `qemu-aarch64` найдены, chroot-путь работает -
`unshare -r` или `sudo chroot`, как выбирает `check.py`), затем configure/build x86-компилятора и кросс-архива, и
`check.py --target aarch64-linux`. Версии в CI отличаются от локальных
(gcc 15.2/qemu 10.1 локально против gcc 13/qemu 8.2 на раннере), поэтому
все флаги и инструменты (`-mno-outline-atomics`, `llvm-objdump`, static
qemu) проверяются в самом job, а не переносятся с ноутбука.
Существующий `freestanding` job не меняется (x86-64). `timeout-minutes:
45`. Bare-скелет проверяется в том же job (сборка + ELF), без запуска.

### 4.9 Документация и упаковка

- `docs/command_line.md`: `--target`, список целей, требования к кросс-
  компилятору, пределы (aarch64 без `arch_prctl/pause`, restorer не нужен).
- `docs/implementation.md`/`docs/testing.md`: per-target артефакты, qemu-
  приёмка, bare-скелет.
- `docs/design/freestanding_libgs_c.md`: таблица этапов S4 -> «aarch64
  реализован, bare-скелет собирается»; macOS/Windows остаются.
- `scripts/package_release.py`: раскладка `libgs_c/<target>/`; host-пакет
  содержит `x86_64-linux`, при наличии кросс-сборки - `aarch64-linux`;
  release.yml не обязан собирать aarch64 в этом этапе.
- `libgs_c.sym` - per-target.

### 4.10 Линковка aarch64 без libgcc

Проверено на реальном `--emit-runtime` (5464 строки) кросс-gcc 15.2:

| Сборка | Неопределённые libgcc-символы |
|---|---|
| `-O2`, флаги профиля как есть | `__aarch64_ldadd4_acq_rel`, `__aarch64_ldadd8_acq_rel` |
| `-O2 -mno-outline-atomics` | нет |
| `-O0 -mno-outline-atomics` | `__udivti3`, `__umodti3` |

Отсюда два обязательных решения:

- `-mno-outline-atomics` входит в per-target флаги CMake, `build.h`,
  `run.py` и bare-сборки; глобально добавить нельзя - x86 gcc его не
  знает (`unrecognized command-line option`).
- `gs_div128_u64` (`src/runtime/runtime.h:746`) имеет не-x86 ветку на
  `unsigned __int128`, что при `-O0` даёт `__udivti3`/`__umodti3`.
  Для aarch64 добавляется ветка с собственной последовательностью
  `udiv`/`msub` (либо собственный `__udivti3`/`__umodti3` в
  `core/builtins.c`, что явное отступление от «не линкуем libgcc» и
  оформляется как наше решение, а не как чужая библиотека). Это же
  первое место, где правило v1 «runtime не патчится» официально
  снимается для S4.
- Приёмка обязана гонять `nm -u` на собранном cross-объекте runtime при
  `-O0` и `-O2` и запрещать `__aarch64_*`, `__udivti3`, `__umodti3`,
  `__multi3` (в `run.py` такой список уже есть для двух имён).

## 5. Приёмка

| Требование | Доказательство |
|---|---|
| Цель как данные | `--target` выбирает профиль; неизвестная цель отвергнута; x86 по умолчанию; hosted не затронут |
| x86-64 не регрессировал | текущий `check.py --exe build/goose` (134 PASS), hosted `run_tests.py` зелёный, артефакты в `build/libgs_c/x86_64-linux` |
| aarch64-linux полный | `check.py --target aarch64-linux`: 13 C-фикстур, math 40 функций/1485 кейсов ×3 (freestanding под qemu), `posix_selftest` 114 символов в chroot с qemu, 3 goose-приложения, ELF `Machine: AArch64`, `nm -u` пуст, манифест |
| Syscall-слой | все 37 мест вызова используют asm-generic номера; `openat/newfstatat/...` обёртки; `pause` через `rt_sigsuspend`; тесты файлов/каталогов/времени/сигналов проходят под qemu |
| TLS/TCB aarch64 | в СВЯЗАННОМ бинаре смещения `+16/+32/+64` (проба), `t_tls`/`t_thread` под qemu: main TP, seed `.tdata` в worker, `pthread_self`, `errno` per-thread; `_Static_assert` на смещения; `clone` получает TP |
| Линковка без libgcc | `nm -u` cross-объекта runtime при `-O0` и `-O2` не содержит `__aarch64_*`, `__udivti3`, `__umodti3`, `__multi3`; `-mno-outline-atomics` присутствует в целевых флагах и отсутствует в x86 |
| ABI сигналов | kernel `struct sigaction` 24 байта на aarch64 (`_Static_assert`), обработчик и `sigprocmask` проверены под qemu; строка известного расхождения qemu по `sa_mask` напечатана |
| `fchmod` | `files: fchmod` проходит под qemu на `SYS_fchmod` (aarch64 52); отдельного smoke-пробирования `fchmodat2` нет |
| `O_DIRECTORY` | `_Static_assert` на `040000` для aarch64 и `00200000` для x86; `dirs`-группа под qemu проходит |
| `setjmp` | `_longjmp` в asm, `t_signal` проходит под qemu (SP и callee-saved восстановлены) |
| Bare-скелет | `t_bare.c` собирается для `aarch64-none`: `Machine: AArch64`, Entry `_start`, `bl main` в дизассемблере, нет `svc #0` и libgcc-хелперов, `nm -u` пуст, `readelf -l` без RWX; запуск не требуется |
| `Machine` обязательна | отказ, если любой артефакт цели имеет чужую `Machine`; отказ, если `strace`/qemu/`llvm-objdump` отсутствуют, а не `skip` |
| CI | job `freestanding-aarch64` зелёный; x86 job без изменений |
| Документация | `--target`, раскладка, пределы; планы/статусы |

## 6. Риски и меры

| Риск | Мера |
|---|---|
| Тихий x86-номер на aarch64 | 0 совпадений таблиц; тесты всех syscall-обёрток под qemu; ELF Machine-проверка; `<cc> -dumpmachine` против профиля |
| RWX LOAD-сегмент в bare-линке | предупреждение получено пробой; `link.ld` разделяет сегменты, приёмка требует отсутствие RWX по `readelf -l` |
| Неверный порядок аргументов clone | отдельный `clone`-тест (TLS worker, `pthread_self`, join) до остальных потоков |
| TCB layout/смещения | `_Static_assert` на смещения per-arch; `t_tls` seed-тест |
| `struct stat`/`O_DIRECTORY` расходятся | `_Static_assert` на размер/смещения; файловые фикстуры под qemu |
| `sa_mask`: qemu-user разбирает свою структуру sigaction | библиотека следует ядру arm64; приёмка проверяет установку/доставку, блокировки - через `sigprocmask`, расхождение печатается явно |
| Старые gcc/qemu в CI | smoke проверяет `-mno-outline-atomics`, `llvm-objdump`, статический qemu и рабочий путь chroot; версия фиксируется в отчёте |
| qemu в CI отсутствует, медленный или динамический | `qemu-user` + `qemu-user-static`, иначе bind-монтирование qemu и его loader в root; отдельный job со своим таймаутом; smoke первым |
| Кросс-gcc нет в окружении | CMake пропускает aarch64-цели с сообщением; x86-сборка не ломается; CI ставит пакет |
| Bare-скелет тянет OS-функции | профиль `core_sources` без os/stdio/thread; `nm -u` пуст; disasm без syscall |
| Дублирование исходников по arch | только `arch/<arch>/` и `#if` в точках различия; общие файлы не копируются |

## 7. Что остаётся исполнителю

- Точный список core-исходников bare-скелета и минимальный `errno`-конфиг.
- Размер self-cell и точные смещения TCB aarch64 (проба задала направление, значения выбирает исполнитель).
- Точные смещения `struct stat` aarch64 и набор `_Static_assert`.
- Формат имён каталогов кэша/манифеста per-target.
- Разбиение задач на фазы A/B/C и порядок фикстур.
- Точная строка/формат сообщения об известном расхождении qemu по
  `sa_mask` и где её печатать (отчёт `check.py`).
- Решение по strace для qemu (трассировать qemu с фильтром или отключить
  с явной печатью).
