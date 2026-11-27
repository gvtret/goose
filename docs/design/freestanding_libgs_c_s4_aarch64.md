# libgs_c S4: профили цели, aarch64-linux и bare-metal скелет

Дата: 2026-11-27.
Статус: проект на согласование.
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
  три используемых вызова без прямого аналога: `arch_prctl`, `pause`,
  `newfstatat`.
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
- Инструменты окружения: `gcc-aarch64-linux-gnu` нет (есть в apt, 15.2),
  `qemu-aarch64` 10.1 static-pie (работает в chroot), `llvm-objdump` есть,
  binutils `objdump -d` aarch64 не умеет; zig cc несовместим с профилем
  (`-fno-pic`, `-print-file-name=include`, чужие заголовки);
  clang+lld (22) собирает aarch64, но требует `-B`/`--ld-path`.

## 4. Решения

### 4.1 Цель как данные

Новый `src/targets.h`: `struct TargetSpec` и таблица известных целей.
Поля (одна точка правды, версия схемы - константа `kTARGET_SCHEMA = 1`):

| Поле | Смысл |
|---|---|
| `name` | `x86_64-linux`, `aarch64-linux`, `aarch64-none` |
| `arch` | `x86_64`/`aarch64` - выбор `arch/<arch>/`, syscall-заголовка |
| `os` | `linux`/`none` |
| `default_cc` | `cc` (host) / `aarch64-linux-gnu-gcc` |
| `cflags` | дополнительные флаги (например, `-fcf-protection=none` только x86) |
| `link_flags` | `-no-pie` и т.п.; для bare - `-Wl,-T,<ld>` |
| `crt0` | исходник crt0 и имя объекта |
| `lib_sources` | `full` (весь libgs_c) или `core` (bare-подмножество) |
| `qemu` | команда запуска (`qemu-aarch64`) или пусто |
| `machine` | ожидаемая строка `Machine` для ELF-проверки |
| `features` | доступные семейства: `stdio`, `files`, `threads`, `signals` |

Выбор: `goose build --freestanding [--target NAME]`; без флага -
`x86_64-linux` (host), `--target` с чужим arch требует явный кросс-`--cc`
или `default_cc` из профиля. Неизвестная цель - отказ со списком.
Гейт `#if __linux__/__x86_64__` заменяется проверкой профиля; hosted-режим
не меняется. `--target` вне `--freestanding` отвергается.

### 4.2 Артефакты и поиск

Раскладка: `build/libgs_c/<target>/{libgs_c.a,crt0.o,include,libgs_c.sym}`.
`FindGsLibc` получает имя цели и ищет подкаталог; `GOOSE_LIBC_PATH` может
указывать на корень с подкаталогами или на каталог цели (обе формы).
Кэш рантайма включает `target` в ключ. Пакеты релиза - по цели:
`libgs_c/<target>/...`; в этом этапе release.yml по-прежнему собирает
только x86-64-пакеты, aarch64 доступен из build-дерева и CI.

CMake: цель `libgs_c` собирается для host-цели (как сейчас), плюс
`libgs_c_aarch64` (кросс-компилятор из `-DGS_AARCH64_CC`, по умолчанию
`aarch64-linux-gnu-gcc`) и `libgs_c_aarch64_none`; если кросс-компилятора
нет, цели пропускаются с сообщением, x86-сборка не ломается. Исходники
arch выбираются по цели; `GS_C_CFLAGS` получает arch-специфичные
добавления из таблицы (CMake дублирует минимум: arch-каталог и syscall-
заголовок).

### 4.3 Syscall-слой

`include/sys/syscall.h` разделяется: общие имена + `#if defined(__x86_64__)`
(x86-номера) / `#elif defined(__aarch64__)` (asm-generic номера). Набор
имён остаётся тем же публичным контрактом. На aarch64:

- `open` -> `openat(AT_FDCWD, path, flags, mode)`;
- `stat`/`lstat` -> `fstatat(AT_FDCWD, path, buf, 0|AT_SYMLINK_NOFOLLOW)`;
  `fstat` -> `fstatat(fd, "", buf, AT_EMPTY_PATH)`;
- `fchmod` -> `fchmodat`, `mkdir` -> `mkdirat`, `unlink` -> `unlinkat`,
  `symlink` -> `symlinkat`, `readlink` -> `readlinkat`, `rename` ->
  `renameat`, `access` (если нужен) -> `faccessat`;
- `arch_prctl` отсутствует: TP ставится `msr tpidr_el0`;
- `pause` отсутствует: реализуется через `rt_sigsuspend` с текущей маской
  (блокируется до сигнала, контракт `-1/EINTR` сохраняется);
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
- aarch64 - variant 1: TP (`tpidr_el0`) указывает на начало TCB; TCB сразу
  за выровненным TLS-блоком; поля (`stack_hi`, `ctid`, `result`, `self`)
  по положительным смещениям, одинаковый layout LP64.
- `tcb.h`: смещения и `static_assert` под `#if arch`; функции
  `__gs_tls_init` (main) и `__gs_tls_new` (worker) per-arch:
  x86 - `arch_prctl`, aarch64 - копия PT_TLS + `msr tpidr_el0`;
  worker: clone с TLS-указателем (x86 - 5-й аргумент `%r8`, aarch64 -
  4-й `x3`), стартовый asm читает TLS-указатель из сохранённого слота.
- `thread_start.S` aarch64: SP из x0 (аргумент clone), TP из TLS-указателя,
  вызов `pthread_exit`-обёртки, финальный `exit`; выравнивание 16 байт.

### 4.5 Сигналы, setjmp, atomics, математика, ABI-структуры

- `include/signal.h`: `SA_RESTORER` только для x86-64; `sigaction` без
  restorer на aarch64; `sigreturn.S` только x86; `sigaltstack`/`raise`/
  `kill`/`sigprocmask` общие.
- `setjmp`: `jmp_buf` per-arch (x86 - 8 слотов; aarch64 - x19-x30, sp,
  d8-d15, 22 слота по 8 байт), `setjmp.S` per-arch; `longjmp` общий C.
- atomics: `core/lock.h` - `pause` на x86, `yield` (`yield` instruction)
  на aarch64; `__atomic_*` общие.
- математика: `sqrt`/`sqrtf` через `sqrtsd`/`sqrtss` (x86) и `fsqrt`
  (aarch64) в `math/core.c` под `#if`.
- `struct stat`: x86-64 - текущий layout (144, `st_size`=48); aarch64 -
  asm-generic layout (128; поля по `asm-generic/stat.h`), с
  `_Static_assert` на размер и смещения; `include/sys/stat.h` под `#if`.
- `O_DIRECTORY`: x86 `00200000`, aarch64 `040000`; `fcntl.h` под `#if`.
- `struct sigaction`, `sigset_t`, `struct dirent`, `FILE`, `pthread_*` -
  общие (LP64 и asm-generic совместимы по используемым полям).

### 4.6 Bare-metal скелет `aarch64-none`

- Профиль: `os=none`, `lib_sources=core`, `qemu=` пусто, `features` -
  только память/строки/ядро математики.
- `arch/aarch64-none/{crt0.S,link.ld}`: `_start` ставит SP из
  `_stack_top`, обнуляет `.bss` по `__bss_start`/`_end`, вызывает
  `main(argc=0,argv=NULL)`, после возврата - вечный `wfi`-цикл.
  `link.ld`: `.text`/`.rodata`/`.data`/`.bss`, стек 64 KiB в `.bss`.
- Сборка: `core`-подмножество (`core/strings.c`, `math/core.c`,
  `core/errno.c`? errno требует TLS - для bare `errno` статическая
  переменная через отдельный конфиг), без `os/linux`, `stdio`, `thread`,
  `malloc`. Список фиксируется в профиле (`core_sources`).
- Публичный `include/` общий; bare-программа не использует OS-заголовки.
- Приёмка: фикстура `t_bare.c` (memcpy/strlen/sqrt) собирается
  `aarch64-linux-gnu-gcc -ffreestanding -nostdlib -static -no-pie -Wl,-T
  arch/aarch64-none/link.ld -Wl,-e,_start ...`; проверки: `file` ->
  aarch64 static, `readelf -h` Machine AArch64 + Entry `_start`,
  `llvm-objdump -d` без `svc #0` и без вызовов вне объекта, `nm -u` пуст.
  Запуск не производится (нет целевой машины).

### 4.7 Харнесс

- `run.py` получает `--target NAME` (по умолчанию `x86_64-linux`):
  `CC` (или `--cc`), `CFLAGS`/`LDFLAGS` из профиля, пути
  `build/libgs_c/<target>/{crt0.o,libgs_c.a,include}`, `qemu` для запуска
  (`qemu-aarch64 <exe>`); math-варианты: freestanding под qemu, hosted
  glibc и long-double остаются host-сборками (эталон математический).
- `check.py` получает `--target`; `check_elf` дополнительно требует
  `Machine: <machine>` профиля и использует `llvm-objdump` для
  `objdump -T/-d` на aarch64; chroot копирует `qemu-aarch64` (static-pie)
  в root и запускает `/qemu /prog`; strace-проверка для qemu-цели
  трассирует qemu (артефактные открытия qemu не считаются нарушением -
  фильтр по путям пакета), либо явно отключается с печатью причины;
  `ulimit -v`/`--stack-reserve` остаются, запуск через qemu.
- `check.py --exe build/goose` и текущий x86-путь не меняются.
- Проверка ELF-машины - обязательная часть приёмки (`Machine: AArch64`
  для aarch64, `Advanced Micro Devices X86-64` для x86).

### 4.8 CI

Новый job `freestanding-aarch64` на `ubuntu-latest`:
`apt-get install gcc-aarch64-linux-gnu qemu-user llvm`, configure/build
x86-компилятора и кросс-архива, `check.py --target aarch64-linux`.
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

## 5. Приёмка

| Требование | Доказательство |
|---|---|
| Цель как данные | `--target` выбирает профиль; неизвестная цель отвергнута; x86 по умолчанию; hosted не затронут |
| x86-64 не регрессировал | текущий `check.py --exe build/goose` (134 PASS), hosted `run_tests.py` зелёный, артефакты в `build/libgs_c/x86_64-linux` |
| aarch64-linux полный | `check.py --target aarch64-linux`: 13 C-фикстур, math 40 функций/1485 кейсов ×3 (freestanding под qemu), `posix_selftest` 114 символов в chroot с qemu, 3 goose-приложения, ELF `Machine: AArch64`, `nm -u` пуст, манифест |
| Syscall-слой | все 37 мест вызова используют asm-generic номера; `openat/fstatat/...` обёртки; `pause` через `rt_sigsuspend`; тесты файлов/каталогов/времени/сигналов проходят под qemu |
| TLS/TCB | `t_tls`/`t_thread` под qemu: main TP, seed `.tdata` в worker, `pthread_self`, `errno` per-thread |
| Bare-скелет | `t_bare.c` собирается для `aarch64-none`, ELF Machine AArch64, `_start` entry, `llvm-objdump -d` без `svc #0`, `nm -u` пуст; запуск не требуется |
| CI | job `freestanding-aarch64` зелёный; x86 job без изменений |
| Документация | `--target`, раскладка, пределы; планы/статусы |

## 6. Риски и меры

| Риск | Мера |
|---|---|
| Тихий x86-номер на aarch64 | 0 совпадений таблиц; тесты всех syscall-обёрток под qemu; ELF Machine-проверка |
| Неверный порядок аргументов clone | отдельный `clone`-тест (TLS worker, `pthread_self`, join) до остальных потоков |
| TCB layout/смещения | `_Static_assert` на смещения per-arch; `t_tls` seed-тест |
| `struct stat`/`O_DIRECTORY` расходятся | `_Static_assert` на размер/смещения; файловые фикстуры под qemu |
| qemu в CI отсутствует/медленный | `apt-get install qemu-user`; отдельный job с собственным таймаутом; smoke первым |
| Кросс-gcc нет в окружении | CMake пропускает aarch64-цели с сообщением; x86-сборка не ломается; CI ставит пакет |
| Bare-скелет тянет OS-функции | профиль `core_sources` без os/stdio/thread; `nm -u` пуст; disasm без syscall |
| Дублирование исходников по arch | только `arch/<arch>/` и `#if` в точках различия; общие файлы не копируются |

## 7. Что остаётся исполнителю

- Точный список core-исходников bare-скелета и минимальный `errno`-конфиг.
- Точные смещения `struct stat` aarch64 и набор `_Static_assert`.
- Формат имён каталогов кэша/манифеста per-target.
- Разбиение задач на фазы A/B/C и порядок фикстур.
- Решение по strace для qemu (трассировать qemu с фильтром или отключить
  с явной печатью).
