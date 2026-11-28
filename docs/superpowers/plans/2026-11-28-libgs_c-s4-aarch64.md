# libgs_c S4: профили цели, aarch64-linux, bare-скелет - план

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Сделать цель сборки данными (единый `src/targets.json` -> C++/CMake/Python), добавить в `libgs_c` полностью рабочий профиль `aarch64-linux` с приёмкой под qemu-aarch64 и собираемый bare-скелет `aarch64-none`, не изменив поведение `x86_64-linux`.

**Architecture:** Фаза A вводит таблицу целей, пер-целевые артефакты `build/libgs_c/<target>/` и флаг `--target` в драйвере. Фаза B добавляет aarch64: asm-generic syscall-слой и ABI-структуры, `crt0.S`/`syscall.S`/`thread_start.S`, TLS варианта 1 с 16-байтным ABI-зазором, clone/futex, сигналы, `setjmp`, математику, затем полную приёмку под qemu и линковку runtime без libgcc. Фаза C - bare-скелет с `link.ld` и core-подмножеством, и документы.

**Tech Stack:** C11 и asm (x86-64, AArch64), C++20 драйвер, CMake + custom-команды для кросс-объектов, Python 3 для харнесса, gcc и `gcc-aarch64-linux-gnu` 15.2, qemu-aarch64 10.1, `llvm-objdump`, GitHub Actions.

**Spec:** `docs/design/freestanding_libgs_c_s4_aarch64.md`

## Global Constraints

- Цели: `x86_64-linux` (по умолчанию для `--freestanding`), `aarch64-linux`, `aarch64-none`. `--target` вне `--freestanding` отвергается; `aarch64-none` не принимается драйвером вообще (только CMake и харнесс).
- Единый источник целей - `src/targets.json` с `schema_version: 1`; производные `src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py` генерируются на configure и не правятся руками; тест сверяет regenerate-vs-committed.
- Общий набор флагов: `-std=c11 -ffreestanding -fno-builtin -fno-stack-protector -U_FORTIFY_SOURCE -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -ftls-model=local-exec -ffunction-sections -fdata-sections -ffp-contract=off -Wall -Wextra`; пер-целевые дополнения: `-fcf-protection=none` только x86, `-mno-outline-atomics` только aarch64.
- Линковка программы: `-nostdlib -nostartfiles -static -no-pie -Wl,-e,_start -Wl,--build-id=none -Wl,--gc-sections`; без libc, libm, libgcc.
- Артефакты: `build/libgs_c/<target>/{libgs_c.a,crt0.o,libgs_c.sym}`, заголовки общие (`src/libgs_c/include`); плоская форма остаётся fall-back только для `x86_64-linux`; `GOOSE_LIBC_CRT0`/плоский путь принимаются только при совпадении `e_machine` цели.
- Syscall-номера x86-64 остаются как есть. Номера aarch64 (asm-generic, сверено с `/usr/include/asm-generic/unistd.h` 2026-11-28): `getcwd 17, dup 23, dup3 24, fcntl 25, ioctl 29, mkdirat 34, unlinkat 35, symlinkat 36, linkat 37, renameat 38, faccessat 48, chdir 49, fchmod 52, fchmodat 53, openat 56, close 57, getdents64 61, lseek 62, read 63, write 64, readv 65, writev 66, pread64 67, pwrite64 68, ppoll 73, newfstatat 79, fstat 80, fsync 82, fdatasync 83, exit 93, exit_group 94, set_tid_address 96, futex 98, set_robust_list 99, nanosleep 101, clock_gettime 113, clock_nanosleep 115, sched_getaffinity 123, sched_yield 124, kill 129, tgkill 131, sigaltstack 132, rt_sigsuspend 133, rt_sigaction 134, rt_sigprocmask 135, rt_sigreturn 139, uname 160, getrlimit 163, setrlimit 164, getpid 172, getppid 173, gettid 178, brk 214, munmap 215, mremap 216, clone 220, execve 221, mmap 222, mprotect 226, madvise 233, getrandom 278, clone3 435, fchmodat2 452`.
- На aarch64 НЕТ `open, stat, lstat, access, chmod, mkdir, rmdir, unlink, symlink, readlink, rename, link, dup2, pause, poll, select, fork, time, getdents, arch_prctl`; обёртки переводятся на существующие формы: `open->openat`, `stat/lstat->newfstatat`, `access->faccessat`, `chmod->fchmodat`, `mkdir->mkdirat`, `rmdir->unlinkat+AT_REMOVEDIR`, `unlink->unlinkat`, `symlink->symlinkat`, `readlink->readlinkat`, `rename->renameat`, `link->linkat`, `dup2->dup3(flags 0)`, `pause->rt_sigsuspend 133`, `poll->ppoll`, `select->pselect6`, `fork->clone`, `arch_prctl` не нужен. `syscall()` остаётся сырым pass-through; имена `SYS_*`, отсутствующие на цели, под `#if defined(__x86_64__)`.
- TLS aarch64: регистр `tpidr_el0` пишется из EL0 (`msr tpidr_el0, x0`) и под qemu-aarch64 10.1, и на ядре 6.18 - проверено прогоном `msr`/`mrs` 2026-11-28; при входе в `_start` и `tpidr_el0`, и `tpidrro_el0` равны 0 (qemu-user их не заполняет), поэтому `__gs_tls_init` обязан выставить TP сам, а не читать его у ядра.
- ABI-значения: `O_DIRECTORY` x86 `00200000`, aarch64 `040000`; `O_DIRECT` x86 `00040000`, aarch64 `0200000`; `struct stat`: x86 144 байт (`st_size` @48), aarch64 128 байт (`st_size` @48, `st_mode` @16); kernel `struct sigaction`: x86 32 байта (`mask` @8, `flags` @16, `restorer` @24), aarch64 24 байта (`handler` @0, `flags` @8, `mask` @16), `sigsetsize = 8`; `SA_RESTORER` и `sigreturn.S` только x86; `jmp_buf`: x86 8 слотов, aarch64 22 слота (`x19-x28, x29, x30, sp, d8-d15`).
- TLS aarch64: TLS-образ начинается с `TP + 16` (подтверждено на связанном бинаре GNU ld и lld), self-указатель `struct gs_tcb` - в `TP + 0`, TCB - сразу за образом; выравнивание считается для `TP + 16`; `clone` с `CLONE_SETTLS` получает `TP`, а не `gs_tcb`; в дочернем потоке SP уже установлен ядром (`x0 = 0`).
- Обязательная `Machine`: `check_elf`/`elf_check` сверяют `Machine` цели на КАЖДОМ артефакте (13 фикстур, `posix_selftest`, `t_forexit`, freestanding-математика, `t_app_*`, bare); отсутствие qemu/`strace`/`llvm-objdump` - FAIL, а не `skip`; на aarch64 дизассемблирование только через `llvm-objdump`.
- Math baseline per-target: `test/freestanding/math_ulp_baseline.<target>.txt`, пороги 2 ULP (tanh/tanhf 3), glibc-сигнал 4 ULP; hosted glibc и long-double эталон собираются хостовым `cc`, freestanding-вариант - целевым и запускается через qemu; перезапись baseline ради зелёного результата запрещена без отдельного решения.
- Hosted-режим и существующие тесты не меняются поведению; `test/run_tests.py` продолжает исключать каталог `freestanding`.
- Код и комментарии - английский, документы - русский; `ASCII + кириллица` без спецсимволов; один коммит на задачу, subject <=72 символов, тело <=2 предложений.
- Ветка работы - `freestanding-libc` (HEAD `1e500beb`); `.worktrees/format-deep-blocks` не трогать.

## Review Focus

- Смещения TLS в объекте и в связанном бинаре различаются на 16-байтный ABI-зазор: проверка - seed `.tdata` в worker под qemu (`t_tls`), а не только компиляция.
- Артефакт чужой архитектуры не должен пройти ни один гейт: проверка - отказ на `crt0.o` с чужим `e_machine` и обязательный `Machine` на каждом бинаре.
- Тихая зависимость от libgcc (`__udivti3`, `__umodti3`, `__aarch64_ldadd*`) ломает `-O0` и debug-сборку: проверка - `nm -u` cross-объекта runtime на `-O0` и на `-O2`.
- qemu-user разбирает свою структуру `sigaction`, и `sa_mask` из kernel-раскладки не применяется: приёмка обязана печатать известное расхождение и проверять блокировки через `sigpmask`.
- Динамический qemu в CI и отсутствие инструментов не должны молча ослаблять приёмку: проверка - smoke-шаг job'а и fail-not-skip в `check.py`.

---

## Файловая структура

- `src/targets.json` - описания целей; `scripts/gen_targets.py` - генератор; `src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py` - порождённые файлы.
- `src/main.cpp` - разбор `--target`, `FindGsLibc` по цели, `ElfIsMachine`, гейт профиля вместо `#if __x86_64__`.
- `src/toolchain.h` - явные имена компиляторов из PATH, `dumpmachine`.
- `src/build.h` - флаги и линковка из профиля цели, ключ кэша runtime с целью.
- `src/libgs_c/core/start.c` (из `arch/x86_64/start.c`), `src/libgs_c/arch/{x86_64,aarch64,aarch64_none}/`, `src/libgs_c/core/errno_bare.c`.
- `cmake/libgs_c_cross.cmake` - сборка пер-целевого архива custom-командами.
- `test/freestanding/{run.py,check.py,mathcheck.py,targets.py,abi_test.py,libc_discover_test.py,targets_test.py,t_bare.c,posix_selftest.c}`.
- `scripts/package_release.py`, `.github/workflows/{ci,release}.yml`, `docs/*`.

---

## Фаза A: цель как данные

### Task 1: Единый источник целей и его три представления

**Files:**
- Create: `src/targets.json`
- Create: `scripts/gen_targets.py`
- Create: `test/freestanding/targets_test.py`
- Modify: `CMakeLists.txt:168-187` (генерация на configure)
- Generated (не редактировать): `src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py`

**Interfaces:**
- Consumes: ничего.
- Produces: `src/targets.h` -> `struct TargetSpec { const char* name; const char* arch; const char* os; const char* default_cc; const char* const* cflags; const char* const* link_flags; const char* crt0; const char* crt0_src; const char* lib_sources; const char* qemu; const char* machine; uint16_t elf_machine; }`, `extern const TargetSpec kTargets[]; extern const size_t kTargetCount; const TargetSpec* FindTargetSpec(const char* name); const char* kTargetSchemaVersion;`; `cmake/targets.cmake` -> `GS_TARGET_NAMES`, `GS_TARGET_<NAME>_CC/CFLAGS/LINK/CRT0_SRC/QEMU/MACHINE/ARCH`, `GS_TARGET_<NAME>_ELF_MACHINE`; `test/freestanding/targets.py` -> `TARGETS: dict[str, dict]`, `TARGET_SCHEMA: str`, `default_target() -> str`.
- Имена целей и значения JSON - из Global Constraints; `elf_machine`: `0x3e` (x86-64), `0xb7` (AArch64).

- [ ] **Step 1: Написать падающий тест**

`test/freestanding/targets_test.py` (plain `python3`, без pytest): читает `src/targets.json`, вызывает `scripts/gen_targets.py --check`, и независимо проверяет: схема `1`; ровно три цели `x86_64-linux`, `aarch64-linux`, `aarch64-none`; у x86 в `cflags` есть `-fcf-protection=none` и нет `-mno-outline-atomics`, у aarch64 - наоборот; `qemu` пусто у `x86_64-linux` и равно `qemu-aarch64` у `aarch64-linux`; `default_target() == "x86_64-linux"`.

Run: `python3 test/freestanding/targets_test.py`
Expected: FAIL - `src/targets.json` и генератор ещё не существуют.

- [ ] **Step 2: Реализовать JSON и генератор**

`gen_targets.py` принимает `--out-h/--out-cmake/--out-py` (по умолчанию пути репозитория) и режим `--check`: перегенерирует во временные файлы и сравнивает с коммитированными, падая с диффом. Генератор не форматирует "красиво", он детерминирован: ключи в порядке JSON, список флагов - как в JSON.

- [ ] **Step 3: Подключить configure**

В `CMakeLists.txt` перед `goose_c_string(...)`: `execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_targets.py --check RESULT_VARIABLE ...)` с `FATAL_ERROR` при отличии порождённых файлов от коммитированных, затем `include(${CMAKE_BINARY_DIR}/targets.cmake)` (генератор пишет и копию в build-дир).

- [ ] **Step 4: Проверить и закоммитить**

```bash
python3 scripts/gen_targets.py
python3 test/freestanding/targets_test.py
cmake -B build && cmake --build build --target goose -j8
python3 test/freestanding/targets_test.py --check-git   # порождённые файлы совпадают с коммитом
```
Expected: тест зелёный, configure не меняет файлы (`git status` чист по ним).
Commit: `build: describe build targets as data`

### Task 2: Артефакты по цели и проверка e_machine

**Files:**
- Modify: `src/libgs_c/CMakeLists.txt` (выход в `build/libgs_c/<host-target>/`, POST_BUILD `libgs_c.sym` туда же, `crt0.o` туда же)
- Modify: `CMakeLists.txt:168-187` (`GOOSE_LIBC_*` указывают на каталог цели)
- Modify: `src/main.cpp:76-133` (`FindGsLibc(archive, crt0, include, const TargetSpec*)`, новый `static bool ElfIsMachine(const string&, uint16_t)`), `src/main.cpp:1636-1657` (гейт использует профиль)
- Modify: `test/freestanding/run.py`, `test/freestanding/check.py` (пути через `targets.py`), `scripts/package_release.py:214-223`
- Create: `test/freestanding/libc_discover_test.py`

**Interfaces:**
- Consumes: `FindTargetSpec`, `GS_TARGET_*` из cmake, `TARGETS` из Python.
- Produces: артефакты `build/libgs_c/x86_64-linux/{libgs_c.a,crt0.o,libgs_c.sym}`; `FindGsLibc` возвращает false и пишет в `err` сообщение, если `crt0.o`/архив не той архитектуры; пакет несёт `libgs_c/x86_64-linux/...`.

- [ ] **Step 1: Написать падающий тест**

`libc_discover_test.py`: (а) с `GOOSE_LIBC_PATH=build/libgs_c` (корень с подкаталогами) dry-run `goose build --freestanding` находит архив цели; (б) плоский `GOOSE_LIBC_PATH` без подкаталога работает только для `x86_64-linux`; (в) в каталоге цели лежит `crt0.o` с `e_machine == 0x3e`; (г) подставленный в каталог цели `crt0.o` с `e_machine == 0xb7` (собрать `aarch64-linux-gnu-gcc -c` из `.empty` asm в /tmp) даёт отказ с `not this target`.
Run: `python3 test/freestanding/libc_discover_test.py`
Expected: FAIL на (а) - подкаталогов цели пока нет.

- [ ] **Step 2: Переложить артефакты и потребителей**

CMake: `LIBRARY_OUTPUT_DIRECTORY`/custom-команды пишут в `${CMAKE_BINARY_DIR}/libgs_c/${GS_HOST_TARGET}`; `POST_BUILD` манифест - туда же. `package_release.py`: `libgs_c/<target>/`. `run.py`/`check.py`: `libc_dir(target)` из `targets.py`, с плоским fall-back для x86.

- [ ] **Step 3: `ElfIsMachine` в драйвере**

Чтение 20 байт заголовка ELF, `e_machine` @18 little-endian; проверка для `crt0.o` (объект) и `libgs_c.a` (первый член `.symtab` не нужен - проверяется `crt0.o` и имя архива каталога цели). Сообщение об ошибке содержит путь, найденное и ожидаемое значения.

- [ ] **Step 4: Проверить и закоммитить**

```bash
cmake --build build -j8
python3 test/freestanding/libc_discover_test.py
python3 test/freestanding/check.py --exe build/goose
rm -rf /tmp/gs-pkg-t2 && python3 scripts/package_release.py --build build --out /tmp/gs-pkg-t2
python3 test/freestanding/run.py --docs --package /tmp/gs-pkg-t2
```
Expected: `libc_discover_test` зелёный; `check.py` - 134 PASS и `PASS freestanding acceptance`; `--docs` PASS.
Commit: `build: place libgs_c artifacts per target`

### Task 3: `--target` в драйвере, `--cc` из PATH, ключ кэша с целью

**Files:**
- Modify: `src/main.cpp` (парсинг `--target`, проверка `--freestanding`, гейт профиля, справка `main.cpp:872-875`, `HelpText`)
- Modify: `src/build.h` (`BuildOptions.target`, флаги/линковка из `TargetSpec`, `RuntimeCacheDir`/ключ с именем цели, `FreestandingIncludes`)
- Modify: `src/toolchain.h` (явное имя компилятора из PATH принимается как `gcc`/`clang` по суффиксу/баннеру; поле `dumpmachine` в `Toolchain`, заполняется `<cc> -dumpmachine`)
- Modify: `docs/command_line.md`
- Modify: `test/freestanding/run.py` (режим `--profile` печатает команды с целью)

**Interfaces:**
- Consumes: `FindTargetSpec`, `kTargets`.
- Produces: `BuildOptions { bool freestanding; const TargetSpec* target; ... }`; строка отказа `--target must be one of: x86_64-linux, aarch64-linux`; при `--target` без `--freestanding` - отказ; при несовпадении `<cc> -dumpmachine` с целью - отказ `compiler ... targets ...`.

- [ ] **Step 1: Расширить падающий профиль-тест**

В `run.py --profile` добавить случаи: `--freestanding --target x86_64-linux` (успех, dry-run), `--target riscv64-linux` (отказ со списком), `--target aarch64-linux` без `--freestanding` (отказ), `--freestanding --target aarch64-linux --cc cc` (отказ из-за dumpmachine), `--freestanding --target aarch64-none` (отказ: bare не для goose-программ).
Run: `python3 test/freestanding/run.py --profile`
Expected: FAIL - флаг `--target` неизвестен (`unknown option`).

- [ ] **Step 2: Реализовать разбор и гейт профиля**

Гейт: вместо `#if !defined(__linux__) || !defined(__x86_64__)` - `if (!FindTargetSpec(name))` + `if (!artifacts_available(target))` с сообщением, называющим цель. На хостах Apple/Windows цель `x86_64-linux` остаётся доступной, если артефакты заданы через `GOOSE_LIBC_PATH`.

- [ ] **Step 3: Ключ кэша runtime и `--cc`**

`FreestandingRuntimeHash`/`RuntimeCacheDir`: в путь добавить `target->name`; `--cc aarch64-linux-gnu-gcc` резолвится через PATH, классифицируется баннером (`GccStyle`), `dumpmachine` сверяется с целью (`aarch64` против `x86_64`).

- [ ] **Step 4: Проверить и закоммитить**

```bash
cmake --build build --target goose -j8
python3 test/freestanding/run.py --profile
python3 test/freestanding/check.py --exe build/goose
python3 test/run_tests.py --exe build/goose --profile baseline --cc native -j8 2>&1 | tail -3
```
Expected: profile-случаи зелёные, `check.py` - 134 PASS, hosted - `all tests passed`.
Commit: `driver: select the freestanding target from a profile table`

---

## Фаза B: aarch64-linux

### Task 4: Кросс-механизм сборки архива и `core/start.c`

**Files:**
- Create: `cmake/libgs_c_cross.cmake`
- Create: `src/libgs_c/core/start.c` (перенос из `arch/x86_64/start.c`)
- Delete: `src/libgs_c/arch/x86_64/start.c`
- Modify: `src/libgs_c/CMakeLists.txt` (host-цель использует тот же механизм; опция `GS_EXTRA_TARGETS`)
- Modify: `test/freestanding/libc_discover_test.py` (проверка кросс-архива из одного arch-neutral файла)

**Interfaces:**
- Consumes: `GS_TARGET_<NAME>_*` из `cmake/targets.cmake`.
- Produces: функция `gs_build_libc_for_target(<target> <cc> <src-list> <out-dir>)`, создающая `libgs_c.a`, `crt0.o` и `libgs_c.sym` custom-командами (`-c` на каждый `.c/.S` своим компилятором, `ar qc`, `ranlib`, `nm | awk | sort`), и переменную `GS_AARCH64_CC` (default `aarch64-linux-gnu-gcc`, `find_program`, если нет - `message(STATUS "aarch64 target skipped")`).

- [ ] **Step 1: Написать падающий тест**

В `libc_discover_test.py` добавить: `build/libgs_c/aarch64-linux/libgs_c.a` содержит `core/strings.c.o`, его `readelf -h` даёт `Machine: AArch64`, `ar t` перечисляет ровно ожидаемые имена объектов.
Run: `cmake --build build -j8 && python3 test/freestanding/libc_discover_test.py`
Expected: FAIL - кросс-архив не собирается.

- [ ] **Step 2: Реализовать механизм на arch-neutral файлах**

Первым этапом в список aarch64 входят только `core/strings.c`, `core/qsort.c`, `core/builtins.c` (остальные добавятся в задачах 5-9), `crt0` - заглушка `arch/aarch64/crt0.S` из одной метки (полный - в задаче 7). Механизм: цикл `add_custom_command(OUTPUT ...)` по списку + `add_custom_target` с `ALL`.

- [ ] **Step 3: Перенести `start.c`**

`git mv src/libgs_c/arch/x86_64/start.c src/libgs_c/core/start.c`, обновить `CMakeLists.txt` и include-путь; поведение `__gs_start_c` не меняется.

- [ ] **Step 4: Проверить и закоммитить**

```bash
cmake --build build -j8
python3 test/freestanding/libc_discover_test.py
readelf -h build/libgs_c/aarch64-linux/libgs_c.a | grep -m1 Machine
python3 test/freestanding/check.py --exe build/goose
```
Expected: `Machine: AArch64`, тест зелёный, x86-приёмка без изменений.
Commit: `build: assemble per-target libgs_c archives`

### Task 5: Syscall-номера, ABI-структуры и обёртки aarch64

**Files:**
- Modify: `src/libgs_c/include/sys/syscall.h`
- Modify: `src/libgs_c/include/fcntl.h`, `src/libgs_c/include/sys/stat.h`, `src/libgs_c/include/signal.h` (`sigsetsize`), `src/libgs_c/include/unistd.h` (`pause`)
- Modify: `src/libgs_c/os/linux/{file.c,dir.c,syscalls.c,time.c,process.c,signal.c}`
- Modify: `test/freestanding/posix_selftest.c` (raw-syscall места под `#if`)
- Create: `test/freestanding/abi_test.py`

**Interfaces:**
- Consumes: `__gs_syscall6` (общий контракт).
- Produces: на aarch64 - `open/stat/lstat/fstat` через `openat`/`fstatat`, `mkdir/unlink/symlink/readlink/rename/access` через `*at`, `fchmod` через `fchmodat2(fd, "", mode, AT_EMPTY_PATH)` (452), `pause` через `rt_sigsuspend` с текущей маской (`-1`/`EINTR`), `SYS_*`-набор без `arch_prctl`; заголовки с `_Static_assert` на `sizeof(struct stat)`, `O_DIRECTORY`, размер kernel `sigaction`.

- [ ] **Step 1: Написать падающий тест**

`abi_test.py` компилирует `/tmp/abi.c` с `_Static_assert(O_DIRECTORY == 040000, ...)`, `_Static_assert(sizeof(struct stat)==128 && offsetof(struct stat,st_size)==48 && offsetof(struct stat,st_mode)==16)` и `__builtin_offsetof` на внутреннюю kernel `sigaction` (24/`mask`@16) - для обоих целей: `cc -fsyntax-only` и `aarch64-linux-gnu-gcc -fsyntax-only`, с `-nostdinc -isystem <cc-include> -isystem src/libgs_c/include`.
Run: `python3 test/freestanding/abi_test.py`
Expected: FAIL - aarch64-компиляция падает (заголовки сейчас x86).

- [ ] **Step 2: Ввести `#if defined(__aarch64__)` в заголовки**

Таблица `SYS_*` целиком дублируется под `#elif defined(__aarch64__)` из asm-generic (значения из Global Constraints); `__x86_64__` остаётся веткой по умолчанию; неизвестная арх-макрос - `#error`.

- [ ] **Step 3: Переписать обёртки без второй копии файла**

Каждая точка различия - `#if defined(__aarch64__)` внутри существующей функции (`os/linux/file.c` и др.), `AT_FDCWD` уже общий; `syscall()` остаётся сырым; raw-место в selftest (`SYS_symlink`) получает `#if` на `SYS_symlinkat` с `AT_FDCWD` (пути в selftest относительные).

- [ ] **Step 4: Проверить и закоммитить**

```bash
python3 test/freestanding/abi_test.py
cmake --build build -j8
python3 test/freestanding/check.py --exe build/goose
```
Expected: обе цели компилируют ABI-тест; x86-приёмка 134 PASS.
Commit: `libc: describe the aarch64 syscall and ABI surface`

### Task 6: Харнесс знает цель: qemu, Machine, отказ вместо skip

**Files:**
- Modify: `test/freestanding/run.py` (`--target`, флаги из `targets.py`, пути цели, `qemu` при запуске, `libgcc`-стоп-лист)
- Modify: `test/freestanding/check.py` (`--target`, обязательная `Machine` на каждом артефакте, `llvm-objdump` для aarch64, chroot с qemu, strace по argv цели, `EXPECTED_MANIFEST_EXTRA` для aarch64, отсутствие инструмента -> FAIL)
- Modify: `test/freestanding/mathcheck.py` (`--target` выбирает baseline цели, `--baseline` остаётся явным переопределением)
- Modify: `.github/workflows/ci.yml` (job `freestanding-aarch64` со smoke: `qemu-aarch64 -version`, `unshare`, проба `syscall 452`, `llvm-objdump`)

**Interfaces:**
- Consumes: `TARGETS`, артефакты `build/libgs_c/<target>/`.
- Produces: `run.py --fixture NAME --target T [--exe OUT]`, `check.py --target T --exe build/goose`, `elf_machine_ok(path, target) -> bool`, запуск фикстуры как `[qemu, exe]` при непустом `qemu`.

- [ ] **Step 1: Написать падающие тесты гейта**

В `libc_discover_test.py` (или новый `harness_target_test.py`) три случая: (а) `elf_machine_ok` на x86-бинаре с `--target aarch64-linux` возвращает False; (б) `check.py --target aarch64-linux` без установленного qemu печатает `FAIL` и выходит 1 (проверить с `PATH` без qemu); (в) `run.py --fixture t_hello --target x86_64-linux` печатает команду сборки с `-fcf-protection=none` и БЕЗ `-mno-outline-atomics`.
Run: `python3 test/freestanding/harness_target_test.py`
Expected: FAIL - параметра `--target` нет.

- [ ] **Step 2: Реализовать поддержку цели**

Флаги и линковка берутся из `targets.py` (общие + пер-целевые), пути - `libc_dir(target)`, запуск - префикс `qemu`, `readelf -h` сверяется с `elf_machine`, манифест aarch64 допускает `__bss_end__`/`__end__`/`_bss_end__`, дизассемблирование - `llvm-objdump` при arch != x86_64, `chroot_run` копирует qemu (static) или делает bind-монтирование (`unshare -r -m -p -f sh -c 'mount --bind ... && chroot ...'`), `check_strace` трассирует `[qemu, path]` и включает `started` по появлению пути цели в argv, `stack_reserve_check` печатает измеренный резерв.

- [ ] **Step 3: CI-скелет**

`freestanding-aarch64`: apt `gcc-aarch64-linux-gnu qemu-user qemu-user-static llvm strace`, configure+build, затем `test/freestanding/smoke.sh` - шаг, который обязан падеть уже на инструментах: `aarch64-linux-gnu-gcc -dumpmachine` даёт `aarch64-linux-gnu`, `qemu-aarch64 -version` печатает версию, `llvm-objdump --version` доступен, `unshare -r true` работает, маленький aarch64-бинарь (`-nostdlib`, `exit_group 94`) завершается под qemu с кодом 0, а `fchmodat2` (452) возвращает не `ENOSYS`. После smoke - `check.py --target aarch64-linux` (зелёным станет в задаче 10, поэтому у этого шага `continue-on-error: true` до задачи 10, у smoke - нет).

- [ ] **Step 4: Проверить и закоммитить**

```bash
python3 test/freestanding/harness_target_test.py
python3 test/freestanding/run.py --fixture t_hello --target aarch64-linux --check-elf --exe /tmp/gs-a64-hello && qemu-aarch64 /tmp/gs-a64-hello; echo "rc=$?"
python3 test/freestanding/check.py --exe build/goose
```
Expected: тесты зелёные; aarch64-сборка `t_hello` пока падает на отсутствующих объектах цели (ожидается и печатается как явная причина), x86-приёмка 134 PASS.
Commit: `test: teach the freestanding harness about build targets`

### Task 7: crt0 и syscall ABI aarch64 - первый зелёный `t_hello`

**Files:**
- Create: `src/libgs_c/arch/aarch64/crt0.S`
- Create: `src/libgs_c/arch/aarch64/syscall.S`
- Modify: `src/libgs_c/CMakeLists.txt`/`cmake/libgs_c_cross.cmake` (полный список целей aarch64)
- Modify: `test/freestanding/run.py` (aarch64-цель перестаёт быть заглушкой)

**Interfaces:**
- Consumes: `__gs_start_c(int argc, char **argv, char **envp, unsigned long stack_top, unsigned long *auxv)` - контракт как у x86 (`src/libgs_c/arch/x86_64/crt0.S`), аргументы по AAPCS64 в `x0..x4`, возврат не ожидается (`ud2`/`brk` после вызова).
- Produces: `_start` (align SP 16, argc/argv/envp/auxv из начального стека, вызов `__gs_start_c`, `exit_group`), `__gs_syscall6` (`x8` номер, `x0-x5` аргументы, `svc #0`, `-errno` контракт сохраняется), `write`, `close`, `read`, `exit`, `_Exit`, `_exit`, `pause`.

- [ ] **Step 1: Фикстура как тест**

```bash
python3 test/freestanding/run.py --fixture t_hello --target aarch64-linux --check-elf --exe /tmp/gs-a64-hello
qemu-aarch64 /tmp/gs-a64-hello; echo "rc=$?"
```
Expected до правки: линковка не находит `_start`/`__gs_syscall6` цели.

- [ ] **Step 2: Написать asm**

`crt0.S`: `pop` argc/argv/envp/auxv, `and sp, sp, #-16`, вызов `__gs_start_c` (аргументы в `x0..x4`), `bl exit`. `syscall.S`: AAPCS64-обёртка, шестой аргумент из стека (контракт 6 varargs сохраняется).

- [ ] **Step 3: Проверить**

Expected: вывод `ok hello`, rc 0, `readelf -h` -> `Machine: AArch64`, `Type: EXEC`, `nm -u` пуст.
Run: `python3 test/freestanding/run.py --fixture t_hello --target aarch64-linux --check-elf --exe /tmp/gs-a64-hello && qemu-aarch64 /tmp/gs-a64-hello`.

- [ ] **Step 4: Коммит**

Commit: `libc: add the aarch64 entry and syscall ABI`

### Task 8: TLS варианта 1, TCB, clone и потоки

**Files:**
- Modify: `src/libgs_c/thread/tcb.h`, `src/libgs_c/thread/tls.c`, `src/libgs_c/thread/pthread.c`
- Create: `src/libgs_c/arch/aarch64/thread_start.S`
- Modify: `cmake/libgs_c_cross.cmake` (список aarch64 растёт)

**Interfaces:**
- Consumes: `PT_TLS` из `__ehdr_start`, `__gs_syscall6(SYS_clone, ...)`.
- Produces: `void* __gs_tcb_self(void)` (aarch64: `mrs tpidr_el0` + чтение `TP + 0`), `__gs_tls_init` (main) и `__gs_tls_tcb_new` (worker) с образом в `TP + 16` и TCB за образом, `GS_TLS_FIELD_*` смещения под `_Static_assert`, `clone` с `CLONE_SETTLS|CLONE_PARENT_SETTID|CLONE_CHILD_SETTID|CLONE_CHILD_CLEARTID` и tls-аргументом `TP`, `ctid`-ожидание на `futex` 98, `pthread_exit` -> `exit` 93.

- [ ] **Step 1: Тест**

```bash
python3 test/freestanding/run.py --fixture t_tls --target aarch64-linux --exe /tmp/gs-a64-tls && qemu-aarch64 /tmp/gs-a64-tls; echo "rc=$?"
python3 test/freestanding/run.py --fixture t_thread --target aarch64-linux --exe /tmp/gs-a64-thread && qemu-aarch64 /tmp/gs-a64-thread; echo "rc=$?"
```
Expected: `ok tls`, `ok thread`, rc 0 (seed `.tdata` в worker обязан читаться именно из `TP+16`).

- [ ] **Step 2: Реализовать layout**

Размер отображения = `align_up(p_memsz, max(p_align,16)) + 16 + sizeof(struct gs_tcb)`; `TP = base + 16`, self-указатель в `TP + 0`, TCB по `TP + 16 + align_up(p_memsz, align)`; `__gs_tcb_self` читает `TP + 0`; alignment-тест с `aligned(32)` переменной обязан проходить.

- [ ] **Step 3: `thread_start.S`**

Никакого `mov sp, x0`: поток стартует с уже установленного ядром SP; `x0` игнорируется, TLS уже в `tpidr_el0`; дальше `bl __gs_thread_main`, после возврата `mov x8, #93; svc #0`.

- [ ] **Step 4: Синхронизация и атрибуты**

`thread/sync.c` - `yield` вместо `pause`, номера futex; `stackattr.c` arch-нейтрален; `t_sync`, `t_stackattr` под qemu.

- [ ] **Step 5: Коммит**

Run: `python3 test/freestanding/check.py --target aarch64-linux` (пока без selftest и приложений: ожидаемо падает на сигналах и математике, это задачи 9-10) и `python3 test/freestanding/check.py --exe build/goose`.
Commit: `libc: thread-local storage and pthreads for aarch64`

### Task 9: Сигналы, setjmp, математика

**Files:**
- Modify: `src/libgs_c/include/signal.h`, `src/libgs_c/os/linux/signal.c`
- Create: `src/libgs_c/arch/aarch64/{setjmp.S,sigrestorer.S?}` (без restorer - `sigrestorer.S` не создаётся)
- Modify: `src/libgs_c/include/setjmp.h`, `src/libgs_c/math/core.c`, `src/libgs_c/core/lock.h`
- Modify: `test/freestanding/posix_selftest.c`, `test/freestanding/abi_test.py`

**Interfaces:**
- Consumes: `rt_sigaction` 134, `rt_sigprocmask` 135, `rt_sigsuspend` 133, `sigaltstack` 132.
- Produces: внутренняя `struct gs_kernel_sigaction` per-arch (x86 32/`mask@8`, aarch64 24/`mask@16`, `sigsetsize = 8`), публичный `struct sigaction` не меняется, `_setjmp`/`_longjmp` aarch64 (22 слота, `x19-x28, x29, x30, sp, d8-d15`), `sqrt`/`sqrtf` через `fsqrt`, `yield` в спин-лупе.

- [ ] **Step 1: Тесты**

`abi_test.py` дополняется проверкой `sizeof`/смещений kernel `sigaction` и `jmp_buf`; `t_signal` и `t_math` под qemu как в Task 7 командах запуска.
Expected до правки: компиляция `math/core.c` падает (`unknown mnemonic 'sqrtsd'`), `t_signal` не собирается (`pause`/`%fs`).

- [ ] **Step 2: Реализовать per-arch**

`posix_selftest.c:33` (`SA_RESTORER` assert) - под `#if defined(__x86_64__)`; в `check_posix_selftest` для aarch64 добавляется печать известной строки расхождения qemu по `sa_mask` (см. Task 10).

- [ ] **Step 3: Проверить**

Expected: `ok signal`, `ok math` (40 функций ядра+transcendental считаются на aarch64 тем же mathcheck-корпусом, baseline aarch64 записывается в Task 10).
Commit: `libc: signals, setjmp and math for aarch64`

### Task 10: Полная aarch64-приёмка и per-target baseline

**Files:**
- Modify: `test/freestanding/check.py` (полный прогон по цели, `EXPECTED`/`POSIX_SYMBOLS` сверка в chroot с qemu, manifest, markers, strace, stack reserve)
- Create: `test/freestanding/math_ulp_baseline.aarch64-linux.txt`, `math_case_counts.aarch64-linux.txt`
- Rename: `math_ulp_baseline.txt` -> `math_ulp_baseline.x86_64-linux.txt`, `math_case_counts.txt` ->
  `math_case_counts.x86_64-linux.txt` (`git mv`); потребители: `check.py:501`,
  `mathcheck.py:336,464`, `mathcheck_selftest.py:208,227` - все переводятся на цель
- Modify: `.github/workflows/ci.yml` (снять `continue-on-error` с полного шага)

- [ ] **Step 1: Прогон всех фикстур**

```bash
for f in t_hello t_tls t_mem t_file t_stdio t_printf t_dir t_time t_signal t_thread t_sync t_stackattr t_math; do
  python3 test/freestanding/run.py --fixture $f --target aarch64-linux --check-elf --exe /tmp/gs-a64/$f || exit 1
  qemu-aarch64 /tmp/gs-a64/$f >/dev/null || exit 1
done
```
Expected: 13/13 (часть с `GS_TEST_ENV=1`), ни одного падения.

- [ ] **Step 2: `posix_selftest` и `t_forexit` в chroot**

Run: `python3 test/freestanding/check.py --target aarch64-linux --exe build/goose`
Expected: 114 `ok`-строк совпадают с `POSIX_SYMBOLS`, финальная строка, rc 0; в chroot qemu и бинарь, `/proc` не требуется; строка `known qemu divergence: sa_mask` присутствует в выводе.

- [ ] **Step 3: Первая запись aarch64 baseline**

```bash
python3 test/freestanding/run.py --math-accuracy --target aarch64-linux --out /tmp/gs-a64-math
python3 test/freestanding/mathcheck.py --out /tmp/gs-a64-math --target aarch64-linux --record
# глазами: все <= 2 ULP, tanh/tanhf <= 3; иначе - не записывать, а разбираться
python3 test/freestanding/mathcheck.py --out /tmp/gs-a64-math --target aarch64-linux --check
python3 test/freestanding/run.py --math-accuracy --target x86_64-linux --out /tmp/gs-x86-math
python3 test/freestanding/mathcheck.py --out /tmp/gs-x86-math --target x86_64-linux --check
python3 test/freestanding/mathcheck_selftest.py
```
Expected: 40 записей в baseline цели, обе проверки PASS (переименованный x86-файл читается по `--target x86_64-linux`); в описании задачи - фактические максимумы ULP на aarch64.

- [ ] **Step 4: CI**

Снять `continue-on-error` с aarch64-шага; `timeout-minutes: 45`.
Commit: `test: accept libgs_c on aarch64 under qemu`

### Task 11: Runtime линкуется без libgcc, goose-приложения на aarch64

**Files:**
- Modify: `src/runtime/runtime.h` (`gs_div128_u64`: ветка `__aarch64__` на `udiv`/`msub`-последовательности вместо `unsigned __int128`), `src/runtime/runtime_impl.h` (`GS_MUL_ADD_BASE` - ожидание fused фиксируется документально)
- Modify: `src/build.h` (per-target флаги из профиля, в том числе `-mno-outline-atomics`), `test/freestanding/run.py` (стоп-лист `__aarch64_*`, `__multi3`)
- Modify: `test/freestanding/check.py` (`compile_runtime_check` для цели), `docs/command_line.md` (пределы: aarch64 `mul_add` слитный)

**Interfaces:**
- Consumes: `--target`, `gs_emit-runtime`.
- Produces: cross-объект runtime c пустым `nm -u` после вычитания символов `libgs_c.a` на `-O0` И на `-O2`; собранные `t_app_io`/`t_app_threads`/`t_app_math` для aarch64.

- [ ] **Step 1: Падающий тест**

`python3 test/freestanding/run.py --compile-runtime --target aarch64-linux`
Expected: FAIL - `__udivti3`/`__umodti3` (или `__aarch64_ldadd*`) в unresolved.

- [ ] **Step 2: Реализовать деление и флаги**

`gs_div128_u64` для aarch64: 64-битный long-division циклом (или `udiv`+`msub` при `hi < d`), без `unsigned __int128`; `-mno-outline-atomics` добавляется в пер-целевые флаги во всех четырёх местах (CMake, `build.h`, `run.py`, bare-сборка).

- [ ] **Step 3: Goose-приложения**

```bash
python3 test/freestanding/run.py --goose-apps --target aarch64-linux
GOOSE_HOME=/tmp/gs-a64/home ./build/goose build --freestanding --target aarch64-linux -o /tmp/gs-a64/app test/freestanding/t_app_math.goose && qemu-aarch64 /tmp/gs-a64/app
```
Expected: `ok app-io`, `ok app-threads`, `ok app-math` (rc 0), `readelf -h` -> AArch64.

- [ ] **Step 4: Проверить и закоммитить**

Run: `python3 test/freestanding/check.py --target aarch64-linux --exe build/goose && python3 test/freestanding/check.py --exe build/goose`
Commit: `runtime: link the aarch64 runtime without libgcc helpers`

---

## Фаза C: bare-скелет, документы

### Task 12: `aarch64-none` - crt0, link.ld, core-подмножество, t_bare

**Files:**
- Create: `src/libgs_c/arch/aarch64_none/{crt0.S,link.ld}`
- Create: `src/libgs_c/core/errno_bare.c`
- Create: `test/freestanding/t_bare.c`
- Modify: `cmake/libgs_c_cross.cmake` (сборка цели `aarch64-none`), `test/freestanding/run.py` (`--target aarch64-none`, запуск не выполняется), `test/freestanding/check.py` (bare-секция), `src/targets.json` (`core_sources`)

**Interfaces:**
- Consumes: `gs_build_libc_for_target`, `core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/core.c`, `core/errno_bare.c`.
- Produces: `build/libgs_c/aarch64_none/{libgs_c.a,crt0.o,link.ld}`; `int *__errno_location(void)` на статической переменной; `_start` (SP 16-выровненный из `_stack_top`, копия `.data` LMA->VMA, обнуление `.bss`, `bl main`, `wfi`-цикл).

- [ ] **Step 1: Падающий тест**

`python3 test/freestanding/run.py --fixture t_bare --target aarch64-none --check-elf`
Expected: FAIL - цель/объекты не существуют.

- [ ] **Step 2: Реализовать crt0/link.ld/список**

`link.ld`: `ENTRY(_start)`, `PHDRS { text PT_LOAD FLAGS(5); rodata PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); }`, секции с `AT>`, `_stack_top` 64 KiB RW, `__data_start/__data_end/__data_load_start`, `__bss_start/_end`; `core_sources` без `os/linux`, `stdio`, `thread`, `malloc`; `strdup` остаётся в архиве только если его требует фикстура (проверить `ar t`/`nm -u`).

- [ ] **Step 3: Статическая приёмка**

`llvm-objdump -d` содержит `bl main`, не содержит `svc #0`, `__aarch64_*`, `__udivti3`, `__umodti3`, `__multi3`; `nm -u` пуст; `readelf -l` не содержит RWX; `readelf -h` - `Machine: AArch64`, Entry == `_start`; `readelf -S` содержит `.data`/`.bss`.
Run: `python3 test/freestanding/check.py --bare-only`
Expected: PASS по всем пунктам.

- [ ] **Step 4: Коммит**

Commit: `libc: add the aarch64 bare-metal skeleton`

### Task 13: Документы, статусы и финальный прогон

**Files:**
- Modify: `docs/command_line.md` (`--target`, кросс-компилятор, `qemu`-приёмка, пределы aarch64: `pause` через `rt_sigsuspend`, `fchmodat2`, слитный `mul_add`)
- Modify: `docs/implementation.md` (per-target артефакты, TLS варианта 1, кросс-механизм), `docs/testing.md` (`freestanding-aarch64` job, baseline по цели, bare-секция)
- Modify: `docs/design/freestanding_libgs_c.md` (таблица этапов: S4 aarch64 реализован, bare собирается), `docs/design/freestanding_libgs_c_s4_aarch64.md` (статус)
- Modify: `scripts/package_release.py` (упаковка aarch64-каталога при наличии; host-пакет не меняется по содержимому x86)

- [ ] **Step 1: Финальный прогон**

```bash
cmake --build build -j8
python3 test/freestanding/targets_test.py
python3 test/freestanding/abi_test.py
python3 test/freestanding/libc_discover_test.py
python3 test/freestanding/harness_target_test.py
python3 test/freestanding/check.py --exe build/goose
python3 test/freestanding/check.py --target aarch64-linux --exe build/goose
rm -rf /tmp/gs-pkg-s4 && python3 scripts/package_release.py --build build --out /tmp/gs-pkg-s4
python3 test/freestanding/run.py --docs --package /tmp/gs-pkg-s4
python3 test/run_tests.py --exe build/goose --profile baseline --cc native -j8
```
Expected: x86 `check.py` 134 PASS, aarch64-прогон зелёный (включая bare-секцию), `--docs` PASS, hosted `all tests passed`.

- [ ] **Step 2: Коммит**

Commit: `docs: record the aarch64 target and its limits`

---

## Self-Review

- Spec coverage: 4.1 -> Tasks 1, 3; 4.2 -> Tasks 2, 4; 4.3 -> Task 5; 4.4 -> Task 8; 4.5 -> Tasks 5, 9; 4.6 -> Task 12; 4.7 -> Tasks 6, 10; 4.8 -> Tasks 6, 10; 4.9 -> Tasks 2, 13; 4.10 -> Task 11; таблица 5 приёмки -> Tasks 1-13; раздел 6 рисков покрыт тестами Machine (6), clone/TLS (7-8), libgcc (11), qemu-divergence (6, 9, 10), bare (12).
- Шаги: каждый либо пишет тест, либо запускает команду с ожидаемым выводом, либо задаёт сигнатуру/значение; тела алгоритмов не переписаны.
- Типы и имена согласованы: `FindTargetSpec`, `GS_TARGET_<NAME>_*`, `TARGETS`, `libc_dir`, `elf_machine_ok`, `math_ulp_baseline.<target>.txt`, `math_case_counts.<target>.txt`, `__gs_tcb_self`, `gs_div128_u64`.
- Review Focus: все пять пунктов закреплены тестами задач 5-11.
- Вне объёма: macOS/Windows, ARM32/RISC-V, MMU/UART/прерывания, glibc-совместимость `jmp_buf`, релизные aarch64-пакеты (упомянуты как опция в Task 13).
