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
- aarch64 - смещения диктует линкер: проба 2026-11-28
  (`__thread int a; __thread char b[32];`, `-ftls-model=local-exec`)
  даёт `mrs x0, tpidr_el0` и `add x0, #0` / `add x0, #16`, то есть
  TLS-данные лежат ВЫШЕ TP по положительным смещениям. Значит TP
  указывает на начало TLS-блока, а не на TCB (в отличие от текста
  первоначального проекта). Layout: `[TCB-поля][self-cell]
  [выровненный TLS-блок] = TP`; указатель TCB - в `TP - 16`, поля TCB
  ниже self-cell; `__gs_tcb_self()` читает `TP - 16`. Порядок и размеры
  полей LP64 сохраняются, смещения per-arch и закрыты `_Static_assert`.
- x86-64 остаётся как есть: TCB сразу после выровненного блока, TP=%fs
  внутри TCB, TLS-переменные по отрицательным смещениям, поля TCB по
  положительным.
- `tcb.h`: смещения и `static_assert` под `#if arch`; функции
  `__gs_tls_init` (main) и `__gs_tls_new` (worker) per-arch: x86 -
  `arch_prctl(ARCH_SET_FS)`, aarch64 - копия PT_TLS и `msr tpidr_el0`
  (либо tls-аргумент `clone`); worker: clone с TLS-указателем (x86 -
  5-й аргумент `%r8`, aarch64 - 4-й `x3`), стартовый asm читает
  TLS-указатель из сохранённого слота.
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
  `link.ld`: сегменты разделены (`.text`/`.rodata` - RX, `.data`/`.bss` -
  RW, стек 64 KiB отдельным RW-участком), чтобы не получить предупрежденное
  пробой `LOAD segment with RWX permissions`; линковка с
  `-Wl,--build-id=none`.
- Сборка: `core`-подмножество (`core/strings.c`, `math/core.c`,
  `core/errno.c`? errno требует TLS - для bare `errno` статическая
  переменная через отдельный конфиг), без `os/linux`, `stdio`, `thread`,
  `malloc`. Список фиксируется в профиле (`core_sources`).
- Публичный `include/` общий; bare-программа не использует OS-заголовки.
- Приёмка: фикстура `t_bare.c` (memcpy/strlen/sqrt) собирается
  `aarch64-linux-gnu-gcc -ffreestanding -nostdlib -static -no-pie -Wl,-T
  arch/aarch64-none/link.ld -Wl,-e,_start ...`; проверки: `file` ->
  aarch64 static, `readelf -h` Machine AArch64 + Entry `_start`,
  `llvm-objdump -d` без `svc #0` и без вызовов вне объекта, `nm -u` пуст,
  `readelf -l` без RWX-сегмента. Запуск не производится (нет целевой
  машины).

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
  qemu: гейт измеряет фактический резерв цели и, если 256 MB не хватает,
  профиль понижает `budget`/`gap` через `-DGS_STACK_*` с печатью
  значений - проверка `--stack-reserve 64K` обязана остаться значимой.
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
| TLS aarch64 | смещения из пробы (0 и 16 от TP) совпадают с layout; `t_tls` и `posix_selftest` под qemu | `t_bare.c` собирается для `aarch64-none`, ELF Machine AArch64, `_start` entry, `llvm-objdump -d` без `svc #0`, `nm -u` пуст; запуск не требуется |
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
- Решение по strace для qemu (трассировать qemu с фильтром или отключить
  с явной печатью).
