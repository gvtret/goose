# libgs_c S4: профили цели, aarch64-linux, bare-скелет - план

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Сделать цель сборки данными (единый `src/targets.json` -> C++/CMake/Python), добавить в `libgs_c` полностью рабочий профиль `aarch64-linux` с приёмкой под qemu-aarch64 и собираемый bare-скелет `aarch64-none`, не изменив поведение `x86_64-linux`.

> **Статус:** исполнен 2026-11-29; отчёты в `.superpowers/sdd/2026-11-28-libgs_c-s4-aarch64/`; закрыт (aarch64-linux 134, aarch64-none 6). Чекбоксы шагов не отмечены задним числом - фактическое состояние см. в отчётах задач.

**Architecture:** Фаза A вводит таблицу целей, пер-целевые артефакты `build/libgs_c/<target>/` и флаг `--target` в драйвере. Фаза B добавляет aarch64: asm-generic syscall-слой и ABI-структуры, `crt0.S`/`syscall.S`/`thread_start.S`, TLS варианта 1 с зазором `R = max(p_align, 16)`, clone/futex, сигналы, `setjmp`, математику, затем полную приёмку под qemu и линковку runtime без libgcc. Фаза C - bare-скелет с `link.ld` и core-подмножеством, и документы.

**Tech Stack:** C11 и asm (x86-64, AArch64), C++20 драйвер, CMake + custom-команды для кросс-объектов, Python 3 для харнесса, gcc и `gcc-aarch64-linux-gnu` 15.2, qemu-aarch64 10.1, `llvm-objdump`, GitHub Actions.

**Spec:** `docs/design/freestanding_libgs_c_s4_aarch64.md`

## Global Constraints

- Цели: `x86_64-linux` (по умолчанию для `--freestanding`), `aarch64-linux`, `aarch64-none`. `--target` вне `--freestanding` отвергается; `aarch64-none` не принимается драйвером вообще (только CMake и харнесс).
- У каждой цели в `src/targets.json` есть `pending_sources` - ровно те пути из
`lib_sources`, которых ещё нет в дереве: для `aarch64-linux` это
`arch/aarch64/setjmp.S`, `arch/aarch64/syscall.S`, `arch/aarch64/thread_start.S`,
`core/start.c`, для `aarch64-none` - `core/errno_bare.c`, для `x86_64-linux` - пусто.
Генератор требует: каждый элемент `lib_sources` либо существует, либо перечислен в
`pending_sources`; каждый элемент `pending_sources` обязан НЕ существовать. Задача,
которая создаёт файл, убирает его из `pending_sources` в том же коммите. Предикат по
хост-машине и по наличию `crt0.S` запрещены: `CMakeLists.txt:296-300` собирает
`libgs_c` только на Linux x86-64, а `arch/aarch64/crt0.S` появляется в задаче 7 -
раньше, чем остальные файлы цели.
- Единый источник целей - `src/targets.json` с `schema_version: 1`; производные `src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py` генерируются на configure и не правятся руками; тест сверяет regenerate-vs-committed.
- Флаги разделены по потребителю: `cflags`/`link_flags` - компиляция самой
`libgs_c` (содержат `-std=c11`, `-Wall`, `-Wextra`), `program_cflags`/
`program_link_flags` - компиляция и линковка ПРОГРАММЫ драйвером (`Builder::CFlags`
и `Builder::Link` в `src/build.h`). И те, и другие порождаются генератором во все три
представления; x86-64 списки программы обязанно совпадать с прежним литералом
`src/build.h` токен-в-токен, иначе dry-run вывод изменится.
- Общий набор флагов: `-std=c11 -ffreestanding -fno-builtin -fno-stack-protector -U_FORTIFY_SOURCE -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -ftls-model=local-exec -ffunction-sections -fdata-sections -ffp-contract=off -Wall -Wextra`; пер-целевые дополнения: `-fcf-protection=none` только x86, `-mno-outline-atomics` только aarch64.
- Линковка программы: `-nostdlib -nostartfiles -static -no-pie -Wl,-e,_start -Wl,--build-id=none -Wl,--gc-sections`; без libc, libm, libgcc.
- Артефакты: `build/libgs_c/<target>/{libgs_c.a,crt0.o,libgs_c.sym}`, заголовки общие (`src/libgs_c/include`); плоская форма остаётся fall-back только для `x86_64-linux`; `GOOSE_LIBC_CRT0`/плоский путь принимаются только при совпадении `e_machine` цели.
- Syscall-номера x86-64 остаются как есть. Номера aarch64 (asm-generic, сверено с `/usr/include/asm-generic/unistd.h` 2026-11-28): `getcwd 17, dup 23, dup3 24, fcntl 25, ioctl 29, mkdirat 34, unlinkat 35, symlinkat 36, linkat 37, renameat 38, faccessat 48, chdir 49, fchmod 52, fchmodat 53, openat 56, close 57, getdents64 61, lseek 62, read 63, write 64, readv 65, writev 66, pread64 67, pwrite64 68, ppoll 73, readlinkat 78, newfstatat 79, fstat 80, fsync 82, fdatasync 83, exit 93, exit_group 94, set_tid_address 96, futex 98, set_robust_list 99, nanosleep 101, clock_gettime 113, clock_nanosleep 115, sched_getaffinity 123, sched_yield 124, kill 129, tgkill 131, sigaltstack 132, rt_sigsuspend 133, rt_sigaction 134, rt_sigprocmask 135, rt_sigreturn 139, uname 160, getrlimit 163, setrlimit 164, getpid 172, getppid 173, gettid 178, brk 214, munmap 215, mremap 216, clone 220, execve 221, mmap 222, mprotect 226, madvise 233, getrandom 278, truncate 45, ftruncate 46`.
- На aarch64 НЕТ `open, stat, lstat, access, chmod, mkdir, rmdir, unlink, symlink, readlink, rename, link, dup2, pause, poll, select, fork, time, getdents, arch_prctl` (сверено с asm-generic). Из них код `src/libgs_c` уже зовёт `*at`-формы (`openat`, `newfstatat`, `mkdirat`, `unlinkat`, `renameat`, `readlinkat`), поэтому реальных правок две: `pause` (`os/linux/syscalls.c:44`) и `arch_prctl` (`thread/tls.c:160`). `pause` на aarch64 - `ppoll(NULL, 0, NULL, NULL)` (как в glibc `sysdeps/unix/sysv/linux/pause.c`), контракт `-1/EINTR` сохраняется; вариант через `rt_sigsuspend 133` требует сначала прочитать текущую маску (`rt_sigprocmask(SIG_BLOCK, NULL, &set, 8)`), иначе временно разблокируются все сигналы. Неиспользуемые на aarch64 имена (`SYS_dup2`, `SYS_fork`, `SYS_time`, `SYS_access`, `SYS_chmod`, `SYS_open`, `SYS_stat`, `SYS_lstat`, `SYS_mkdir`, `SYS_rmdir`, `SYS_unlink`, `SYS_symlink`, `SYS_readlink`, `SYS_rename`) под `#if defined(__x86_64__)`; обёрток `dup2`/`fork` в библиотеке нет, так что ничего не переносится. `fchmod` остаётся `SYS_fchmod` (x86 91, aarch64 52) - `fchmodat2 452` не используется. `syscall()` остаётся сырым pass-through. Под qemu-user 10.1 `clone3` (435) и `set_robust_list` (99) дают `ENOSYS`: приёмка и smoke на них не опираются, библиотека их не вызывает. Под qemu-user 10.1 `clone3` (435) и
`set_robust_list` (99) дают `ENOSYS`, поэтому ни приёмка, ни smoke на них не опираются.
- TLS aarch64: регистр `tpidr_el0` пишется из EL0 (`msr tpidr_el0, x0`) и под qemu-aarch64 10.1, и на ядре 6.18 - проверено прогоном `msr`/`mrs` 2026-11-28; при входе в `_start` и `tpidr_el0`, и `tpidrro_el0` равны 0 (qemu-user их не заполняет), поэтому `__gs_tls_init` обязан выставить TP сам, а не читать его у ядра.
- ABI-значения: `O_DIRECTORY` x86 `00200000`, aarch64 `040000`; `O_DIRECT` x86 `00040000`, aarch64 `0200000`; `struct stat`: x86 144 байт (`st_size` @48), aarch64 128 байт (`st_size` @48, `st_mode` @16); kernel `struct sigaction` ОБЩАЯ для обеих целей - 32 байта `{handler@0, flags@8, restorer@16, mask@24}`, `sigsetsize = 8` (проба под qemu 10.1: маска в `mask@24` блокирует вложенную доставку, в `mask@16` игнорируется; так же в `asm-generic/signal.h` при `SA_RESTORER` и в glibc `kernel_sigaction.h`); `sigreturn.S` и установка `SA_RESTORER` - только x86, на aarch64 `restorer` обнуляется; `jmp_buf`: x86 8 слотов, aarch64 22 слота (21 значение: `x19-x28, x29, x30, sp, d8-d15`, слот 12 пуст, `sp` в слоте 13 - как в glibc).
- TLS aarch64: зазор варианта 1 равен `R = max(p_align, 16)`, и `offset(var) = st_value(var) + R` (пробы на связанном бинаре GNU ld и lld: `p_align` 4/8/16 -> `add #0x10`, 32 -> `#0x20`, 64 -> `#0x40`, 128 -> `#0x80`; константа 16 верна только при `p_align <= 16`). Длина отображения `L = R + align_up(p_memsz, R) + sizeof(struct gs_tcb)`, `TP` = база отображения (значит `TP % R == 0`), self-указатель в `TP + 0`, образ в `TP + R`, TCB в `TP + R + align_up(p_memsz, R)`; байты `TP + 16 .. TP + R - 1` не заняты. `clone` с `CLONE_SETTLS` получает `TP`, а не `gs_tcb`; в дочернем потоке SP уже установлен ядром (`x0 = 0`).
- Обязательная `Machine`: `check_elf`/`elf_check` сверяют на КАЖДОМ артефакте ЧИСЛОВОЙ
`elf_machine` цели (байты 18-19 заголовка, little-endian), а не строку `Machine:` из
вывода `readelf` - её текст зависит от версии binutils (`Advanced Micro Devices
X86-64` против `EM_X86_64`); строку допускается печатать только в сообщении (13 фикстур, `posix_selftest`, `t_forexit`, freestanding-математика, `t_app_*`, bare); отсутствие qemu/`strace`/`llvm-objdump` - FAIL, а не `skip`; на aarch64 дизассемблирование только через `llvm-objdump`.
- Math baseline per-target: `test/freestanding/math_ulp_baseline.<target>.txt`, пороги 2 ULP (tanh/tanhf 3), glibc-сигнал 4 ULP; hosted glibc и long-double эталон собираются хостовым `cc`, freestanding-вариант - целевым и запускается через qemu; перезапись baseline ради зелёного результата запрещена без отдельного решения.
- Hosted-режим и существующие тесты не меняются поведению; `test/run_tests.py` продолжает исключать каталог `freestanding`.
- Код и комментарии - английский, документы - русский; `ASCII + кириллица` без спецсимволов; один коммит на задачу, subject <=72 символов, тело <=2 предложений.
- Ветка работы - `freestanding-libc` (HEAD `a6c49d92`); `.worktrees/format-deep-blocks` не трогать.

## Review Focus

- Смещения TLS в объекте и в связанном бинаре различаются на зазор `R = max(p_align, 16)`, а не на фиксированные 16: проверка - seed `.tdata` в worker под qemu (`t_tls`) и `aligned(32)`-переменная, адрес которой взят через `volatile`, а не только компиляция.
- Артефакт чужой архитектуры не должен пройти ни один гейт: проверка - отказ на `crt0.o` с чужим `e_machine` и обязательный `Machine` на каждом бинаре.
- Тихая зависимость от libgcc (`__udivti3`, `__umodti3`, `__aarch64_ldadd*`) ломает `-O0` и debug-сборку: проверка - `nm -u` cross-объекта runtime на `-O0` и на `-O2`.
- Ошибка в раскладке kernel `sigaction` (24 байта, `mask@16`) выглядит как работающий обработчик без блокировок: приёмка обязана проверять именно блокировку `sa_mask` (SIGUSR2 не должен приходить вложенно во время обработчика SIGUSR1), а не только сам факт вызова обработчика.
- Динамический qemu в CI и отсутствие инструментов не должны молча ослаблять приёмку: проверка - smoke-шаг job'а и fail-not-skip в `check.py`.

---

## Файловая структура

- `src/targets.json` - описания целей; `scripts/gen_targets.py` - генератор; `src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py` - порождённые файлы.
- `src/main.cpp` - разбор `--target`, `FindGsLibc` по цели, `ElfIsMachine`, гейт профиля вместо `#if __x86_64__`.
- `src/toolchain.h` - явные имена компиляторов из PATH, `dumpmachine`.
- `src/build.h` - флаги и линковка из профиля цели, ключ кэша runtime с целью.
- `src/libgs_c/core/start.c` (из `arch/x86_64/start.c`), `src/libgs_c/arch/{x86_64,aarch64,aarch64-none}/`, `src/libgs_c/core/errno_bare.c`.
- Именование цели: имя цели и все пути - через дефис, одинаково в JSON, в артефактах (`build/libgs_c/aarch64-none/`) и в каталоге исходников (`src/libgs_c/arch/aarch64-none/`); подчёркивание только там, где дефис синтаксически запрещён, - в именах CMake-переменных и таргетов (`GS_TARGET_AARCH64_NONE_CC`, `libgs_c-aarch64-none`). Это же правило у дизайна 4.6 (`arch/aarch64-none/{crt0.S,link.ld}`).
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
- Produces: `src/targets.h` -> `struct TargetSpec { const char* name; const char* arch; const char* os; const char* default_cc; const char* const* cflags; const char* const* link_flags; const char* crt0; const char* crt0_src; const char* lib_sources; const char* qemu; const char* machine; uint16_t elf_machine; }`, `extern const TargetSpec kTargets[]; extern const size_t kTargetCount; const TargetSpec* FindTargetSpec(const char* name);`; `cmake/targets.cmake` -> `GS_TARGET_NAMES`, `GS_HOST_TARGET` (имя цели хоста), `GS_TARGET_<NAME>_LIB_SOURCES`, `GS_TARGET_<NAME>_CC/CFLAGS/LINK/CRT0_SRC/QEMU/MACHINE/ARCH`, `GS_TARGET_<NAME>_ELF_MACHINE`; `test/freestanding/targets.py` -> `TARGETS: dict[str, dict]`, `TARGET_SCHEMA: str`, `default_target() -> str`.
- Имена целей и значения JSON - из Global Constraints; `elf_machine`: `0x3e` (x86-64), `0xb7` (AArch64).

- [ ] **Step 1: Написать падающий тест**

`test/freestanding/targets_test.py` (plain `python3`, без pytest): читает `src/targets.json`, вызывает `scripts/gen_targets.py --check`, и независимо проверяет: схема `1`; ровно три цели `x86_64-linux`, `aarch64-linux`, `aarch64-none`; у x86 в `cflags` есть `-fcf-protection=none` и нет `-mno-outline-atomics`, у aarch64 - наоборот; `qemu` пусто у `x86_64-linux` и равно `qemu-aarch64` у `aarch64-linux`; `default_target() == "x86_64-linux"`.

Run: `python3 test/freestanding/targets_test.py`
Expected: FAIL - `src/targets.json` и генератор ещё не существуют.

- [ ] **Step 2: Реализовать JSON и генератор**

`gen_targets.py` принимает `--out-h/--out-cmake/--out-py` (по умолчанию пути репозитория) и режим `--check`: перегенерирует во временные файлы и сравнивает с коммитированными, падая с диффом. Генератор не форматирует "красиво", он детерминирован: ключи в порядке JSON, список флагов - как в JSON. Валидация: три списка обязаны быть списками строк (`isinstance(value, list)` до обхода - строка иначе раскладывается по символам), `name` - строка, `elf_machine` - hex-строка. Существующее на сегодня и планируемое разделяет поле `pending_sources` (Global Constraints): каждый путь из `lib_sources` обязан либо существовать под `src/libgs_c/`, либо быть перечислен в `pending_sources` цели, и наоборот - путь из `pending_sources` не должен существовать. Никакой привязки к машине или к наличию `crt0.S`: на нативном aarch64-Linux `--check` обязан проходить, а на x86-64 отсутствующий файл в списке x86-цели - падать.

- [ ] **Step 3: Подключить configure**

В `CMakeLists.txt` (в проектном `find_package`-блоке) добавить `find_package(Python3 COMPONENTS Interpreter REQUIRED)` - сейчас Python в CMake не ищется вообще; перед `goose_c_string(...)` (183-187) - `execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_targets.py --check RESULT_VARIABLE ...)` с `FATAL_ERROR` при отличии порождённых файлов от коммитированных, и ОТДЕЛЬНЫЙ `execute_process(... gen_targets.py --out-cmake ${CMAKE_BINARY_DIR}/targets.cmake ...)`, который пишет рабочий копию в build-дир - один только `--check` ничего в `${CMAKE_BINARY_DIR}` не кладёт, и `include(${CMAKE_BINARY_DIR}/targets.cmake)` на чистом configure упал бы. Режим `--check-git` в `targets_test.py` = сравнение рабочих копий трёх порождённых файлов с `git show HEAD:<путь>` (отличия - FAIL, отсутствующий в HEAD файл - FAIL). Поле `schema_version` читает генератор (неизвестная версия -> падение) и сверяет `targets_test.py`; отдельного `kTargetSchemaVersion` в C не нужно, из `TargetSpec` его убираем.

- [ ] **Step 4: Проверить и закоммитить**

```bash
python3 scripts/gen_targets.py
python3 test/freestanding/targets_test.py
cmake -B build && cmake --build build --target goose -j8
```
Expected: тест зелёный, configure не меняет файлы в дереве (`git status` чист по порождённым), `${CMAKE_BINARY_DIR}/targets.cmake` существует.
Commit: `build: describe build targets as data`

Затем, уже после коммита: `python3 test/freestanding/targets_test.py --check-git` - до коммита он обязан падать (порождённых файлов ещё нет в HEAD), после коммита - проходить.

### Task 2: Артефакты по цели и проверка e_machine

**Files:**
- Modify: `src/libgs_c/CMakeLists.txt` (выход в `build/libgs_c/<host-target>/`, POST_BUILD `libgs_c.sym` туда же, `crt0.o` туда же; `GS_CRT0` на 168 и `add_custom_target(libgs_c-crt0 ALL ...)` на 176 остаются, меняется только каталог)
- Modify: `scripts/gen_targets.py` и порождённые `cmake/targets.cmake`, `test/freestanding/targets.py` (ввод `GS_HOST_TARGET` и `libc_dir(target)`)
- Modify: `src/main.cpp:76-133` (`FindGsLibc(archive, crt0, include, const TargetSpec*)`, новый `static bool ElfIsMachine(const string&, uint16_t)`), `src/main.cpp:1636-1656` (гейт использует профиль), `src/build.h:19,55,145` (объявление `FindGsLibc` и оба вызова - без этой правки сборка не компилируется), `CMakeLists.txt:172-187` (`GOOSE_LIBC_*` + `goose_c_string`)
- Modify: `test/freestanding/run.py`, `test/freestanding/check.py` (пути через `targets.py`), `scripts/package_release.py:214-223`
- Create: `test/freestanding/libc_discover_test.py`

**Interfaces:**
- Consumes: `FindTargetSpec`, `GS_TARGET_*` из cmake, `TARGETS` из Python.
- Produces: артефакты `build/libgs_c/x86_64-linux/{libgs_c.a,crt0.o,libgs_c.sym}`; `FindGsLibc` возвращает false и пишет в `err` сообщение, если `crt0.o`/архив не той архитектуры; пакет несёт `libgs_c/x86_64-linux/...`.

- [ ] **Step 1: Написать падающий тест**

`libc_discover_test.py`: (а) с `GOOSE_LIBC_PATH=build/libgs_c` (корень с подкаталогами) dry-run `goose build --freestanding` находит архив цели; (б) плоский `GOOSE_LIBC_PATH` без подкаталога работает только для `x86_64-linux`; (в) в каталоге цели лежит `crt0.o` с `e_machine == 0x3e`; (г) подставленный в каталог цели `crt0.o` с `e_machine == 0xb7` (собрать `aarch64-linux-gnu-gcc -c` из пустого asm в /tmp) даёт отказ с `not this target`; (д) то же для архива: в каталог цели кладётся `libgs_c.a`, собранный `ar qc` из aarch64-объекта, - отказ.
Run: `python3 test/freestanding/libc_discover_test.py`
Expected: FAIL на (а) - подкаталогов цели пока нет.

- [ ] **Step 2: Переложить артефакты и потребителей**

CMake: `LIBRARY_OUTPUT_DIRECTORY`/custom-команды пишут в `${CMAKE_BINARY_DIR}/libgs_c/${GS_HOST_TARGET}`; `POST_BUILD` манифест - туда же. `package_release.py`: `libgs_c/<target>/`. `run.py`/`check.py`: `libc_dir(target)` - новую функцию добавляет `test/freestanding/targets.py` (генератор `scripts/gen_targets.py` тоже попадает в Files этой задачи), с плоским fall-back для x86; в CMake имя каталога цели даёт `GS_HOST_TARGET` - переменная, которую определяет `cmake/targets.cmake` (генератор Task 1).

- [ ] **Step 3: `ElfIsMachine` в драйвере**

Чтение 20 байт заголовка ELF, `e_machine` @18 little-endian. Проверяются ОБА артефакта: `crt0.o` напрямую, а архив - через первого члена (`ar t <a> | head -1`, затем `ar p <a> <member>` и тот же заголовок). Имя каталога цели доказательством не считается: архив чужой архитектуры при правильном `crt0.o` обязан быть отвергнут. Сообщение об ошибке содержит путь, найденное и ожидаемое значения.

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
- Modify: `src/toolchain.h` (гейт имени компилятора живёт в `FindToolchain` 358-497 с сообщениями `unknown C compiler name` на 460 и 481: явное имя из PATH принимается как `gcc`/`clang` по суффиксу/баннеру; поле `dumpmachine` в `Toolchain`, заполняется `<cc> -dumpmachine`)
- Modify: `docs/command_line.md`
- Modify: `test/freestanding/run.py` (режим `--profile` печатает команды с целью)

**Interfaces:**
- Consumes: `FindTargetSpec`, `kTargets`.
- Produces: `BuildOptions { bool freestanding; const TargetSpec* target; ... }`; строка отказа `--target must be one of: x86_64-linux, aarch64-linux`; при `--target` без `--freestanding` - отказ; при несовпадении `<cc> -dumpmachine` с целью - отказ `compiler ... targets ...`. Компилятор выбирается в порядке `--cc` -> `GOOSE_CC` -> `TargetSpec::default_cc` (значение aarch64 - `aarch64-linux-gnu-gcc`), поэтому `goose build --freestanding --target aarch64-linux` работает и без `--cc`.

- [ ] **Step 1: Расширить падающий профиль-тест**

В `run.py --profile` добавить случаи: `--freestanding --target x86_64-linux` (успех, dry-run), `--target riscv64-linux` (отказ со списком), `--target aarch64-linux` без `--freestanding` (отказ), `--freestanding --target aarch64-linux --cc cc` (отказ из-за dumpmachine), `--freestanding --target aarch64-none` (отказ: bare не для goose-программ).
Run: `python3 test/freestanding/run.py --profile`
Expected: FAIL - флаг `--target` неизвестен (`unknown option`).

- [ ] **Step 2: Реализовать разбор и гейт профиля**

Гейт: вместо `#if !defined(__linux__) || !defined(__x86_64__)` - `if (!FindTargetSpec(name))` + `static bool artifacts_available(const TargetSpec*)` в `src/main.cpp` рядом с `FindGsLibc` (76-133: тот же порядок поиска, просто проверяет существование `libgs_c.a` и `crt0.o` цели) с сообщением, называющим цель. На хостах Apple/Windows цель `x86_64-linux` остаётся доступной, если артефакты заданы через `GOOSE_LIBC_PATH`.

- [ ] **Step 3: Ключ кэша runtime и `--cc`**

`FreestandingRuntimeHash`/`RuntimeCacheDir`: в путь добавить `target->name`; `--cc aarch64-linux-gnu-gcc` резолвится через PATH, классифицируется баннером (`GccStyle`), `dumpmachine` сверяется с целью (`aarch64` против `x86_64`); без `--cc` берётся `default_cc` цели, и этот порядок проверяется случаем `--freestanding --target aarch64-linux` без `--cc` в `run.py --profile`.

- [ ] **Step 4: Подключить гейты к CI и проверить**

Существующий job `freestanding` (`.github/workflows/ci.yml:137-160`) обязан запускать
`python3 test/freestanding/targets_test.py` перед `check.py` - иначе единственный
источник целей проверяется только вручную.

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
- Consumes: `GS_TARGET_<NAME>_*` из `cmake/targets.cmake` (`<NAME>` - имя цели с `-` -> `_`: `GS_TARGET_AARCH64_LINUX_CC`). Хост-цель остаётся на `add_library(libgs_c STATIC ...)` (`src/libgs_c/CMakeLists.txt:50`, `OUTPUT_NAME gs_c` на 150-152) и на `libgs_c-crt0` (168-176): custom-команды заменяют только кросс-сборку, иначе `$<TARGET_FILE:libgs_c>` в `libgs_c-sym-check` (196-203) и `--target libgs_c` перестают работать.
- Produces: функция `gs_build_libc_for_target(<target> <cc> <src-list> <out-dir>)`, создающая `libgs_c.a`, `crt0.o` и `libgs_c.sym` custom-командами (`-c` на каждый `.c/.S` своим компилятором, `ar qc`, `ranlib`, `nm | awk | sort`). `<src-list>` - список, который передаёт вызывающий: для хост-цели это
`GS_TARGET_X86_64_LINUX_LIB_SOURCES`, для aarch64 - этапный список
`GS_AARCH64_STAGE_SOURCES` из `cmake/libgs_c_cross.cmake` (подмножество
`GS_TARGET_AARCH64_LINUX_LIB_SOURCES`), для bare -
`GS_TARGET_AARCH64_NONE_LIB_SOURCES`. Сам `libgs_c/CMakeLists.txt` второго списка
исходников не содержит. Этапный список обязан быть подмножеством `lib_sources` цели (проверка в
`libgs_c_cross.cmake` на configure), иначе собранное молча выйдет за пределы замысла
цели; равенство проверяется только в задаче 11, когда этап добирает список. Объект
называется `<dir>_<base>.o` (`os_linux_file.c.o`, `stdio_file.c.o`), иначе `ar` теряет
различие между `os/linux/file.c` и `stdio/file.c`. Переменная `GS_AARCH64_CC` (default `aarch64-linux-gnu-gcc`, `find_program`; если компилятора нет - `message(STATUS "aarch64 target skipped")` и цель не входит в `ALL`).

- [ ] **Step 1: Написать падающий тест**

В `libc_discover_test.py` добавить: `build/libgs_c/aarch64-linux/libgs_c.a` содержит `core_strings.c.o` (`ar` хранит базовые имена - в текущем x86-архиве 98 членов и уже есть дубликат `file.c.o` из `os/linux/file.c` и `stdio/file.c`), поэтому объект в out-dir обязан называться уникально: `os_linux_strings.c.o`, `stdio_file.c.o` (плоская схема `<dir>_<base>.o`), а тест сверяет именно этот список; `readelf -h` даёт `Machine: AArch64`.
Run: `cmake --build build -j8 && python3 test/freestanding/libc_discover_test.py`
Expected: FAIL - кросс-архив не собирается.

- [ ] **Step 2: Реализовать механизм на arch-neutral файлах**

Первым этапом в сборку aarch64 входят только `core/strings.c`, `core/qsort.c`, `core/builtins.c` (остальные добавятся в задачах 7-9), `crt0` - заглушка `arch/aarch64/crt0.S` из одной метки (полный - в задаче 7). Этапный список живёт в `cmake/libgs_c_cross.cmake` и НЕ равен `lib_sources` цели: `lib_sources` - финальный замысел цели, этапный список растёт до него. Задача 11 обязана проверить равенство (иначе незадействованный исходник молча остаётся вне архива): `GS_TARGET_AARCH64_LINUX_LIB_SOURCES` и то, что реально попало в архив. Механизм: цикл `add_custom_command(OUTPUT ...)` по списку + `add_custom_target` с `ALL`.

- [ ] **Step 3: Перенести `start.c`**

`git mv src/libgs_c/arch/x86_64/start.c src/libgs_c/core/start.c`, обновить `CMakeLists.txt` и include-путь, убрать `core/start.c` из `pending_sources` цели `aarch64-linux`; поведение `__gs_start_c` не меняется.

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
- Modify: `src/libgs_c/include/fcntl.h`, `src/libgs_c/include/sys/stat.h`, `src/libgs_c/include/unistd.h` (`pause`)
- Modify: `src/libgs_c/os/linux/syscalls.c` (единственный вызов `SYS_pause` на 44)
(`include/signal.h` и `os/linux/signal.c` здесь НЕ меняются: `GS_KERNEL_SIGSET_SIZE` живёт в `os/linux/signal.c:8`, а раскладка `sigaction` общая - это задача 9. `file.c`/`dir.c`/`time.c`/`process.c` правок не требуют: они уже зовут `openat`/`newfstatat`/`mkdirat`/`unlinkat`/`renameat`/`readlinkat` и `clock_gettime`.)
- Modify: `test/freestanding/posix_selftest.c` (raw-syscall места под `#if`)
- Create: `test/freestanding/abi_test.py`

**Interfaces:**
- Consumes: `__gs_syscall6` (общий контракт).
- Не потребляет: сборка aarch64-объектов начинается только в задаче 7 (`cmake/libgs_c_cross.cmake` здесь не трогается), поэтому проверка задачи 5 - компиляция `-fsyntax-only` и x86-приёмка, а не aarch64-архив.
- Produces: таблица `SYS_*` aarch64 по значениям из Global Constraints, отсутствующие на цели имена (`SYS_pause`, `SYS_arch_prctl`, `SYS_dup2`, `SYS_fork`, `SYS_time`, `SYS_access`, `SYS_chmod`, `SYS_open`, `SYS_stat`, `SYS_lstat`, `SYS_mkdir`, `SYS_rmdir`, `SYS_unlink`, `SYS_symlink`, `SYS_readlink`, `SYS_rename`, `SYS_link`) - только под `#if defined(__x86_64__)`; `pause` через `ppoll` в `os/linux/syscalls.c:44` (`-1/EINTR`); `fchmod` без изменений (`SYS_fchmod` 52); заголовки с `_Static_assert` на `sizeof(struct stat)`, `offsetof(st_size)`, `offsetof(st_mode)` и на `O_DIRECTORY`/`O_DIRECT` цели. Раскладка `sigaction` здесь не трогается (она общая 32-байтовая), её проверка - задача 9.

- [ ] **Step 1: Написать падающий тест**

`abi_test.py` компилирует `/tmp/abi.c` с целевыми ассертами: aarch64 - `_Static_assert(O_DIRECTORY == 040000 && O_DIRECT == 0200000)` и `_Static_assert(sizeof(struct stat)==128 && offsetof(struct stat,st_size)==48 && offsetof(struct stat,st_mode)==16)`, x86 - `00200000`/`00040000` и `sizeof(struct stat)==144`. Компиляция: `cc -fsyntax-only` и `aarch64-linux-gnu-gcc -fsyntax-only` с `-nostdinc -isystem <cc-include> -isystem src/libgs_c/include`. Aarch64 glibc-заголовков в окружении нет (`libc6-dev-arm64-cross` не установлен, `/usr/aarch64-linux-gnu/include` отсутствует), поэтому тест опирается только на заголовки репозитория и внутренний include компилятора.
Run: `python3 test/freestanding/abi_test.py`
Expected: FAIL - aarch64-компиляция падает (заголовки сейчас x86).

- [ ] **Step 2: Ввести `#if defined(__aarch64__)` в заголовки**

Общие имена и их aarch64-номера - под `#elif defined(__aarch64__)` (значения из Global Constraints); имена, которых на aarch64 нет, остаются только в x86-ветке; неизвестный арх-макрос - `#error`. Пустое определение `SYS_pause`/`SYS_arch_prctl` для aarch64 - именно то, что ловит этот пункт: без гейта aarch64-`SYS_pause` стал бы `mkdirat` (номер 34).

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
- Modify: `test/freestanding/run.py` (`--target`, флаги из `targets.py` через `flags_for(target)`, пути цели, `qemu` при запуске)
- Modify: `test/freestanding/check.py` (`--target`, обязательная `Machine` на каждом артефакте, `llvm-objdump` для aarch64, chroot с qemu, strace по argv цели, `EXPECTED_MANIFEST_EXTRA` для aarch64, отсутствие инструмента -> FAIL)
- Modify: `test/freestanding/mathcheck.py` (`--target` выбирает baseline цели, `--baseline` остаётся явным переопределением; сейчас он `required=True` на 463-464, а `case_counts_path()` на 333-336 возвращает фиксированное `math_case_counts.txt` - имя счёта должно выводиться из имени baseline)
- Create: `test/freestanding/harness_target_test.py`
- Modify: `test/freestanding/run.py`: `elf_machine_ok(path, target)` - общий helper, его же вызывает `check.py`
- Modify: `.github/workflows/ci.yml` (job `freestanding-aarch64`)
- Create: `test/freestanding/smoke.sh` (`-dumpmachine`, версия и статичность qemu, `llvm-objdump`, приём `-mno-outline-atomics`, запуск `-nostdlib` hello, проба `fchmod` 52, рабочий chroot-путь)

**Interfaces:**
- Consumes: `TARGETS`, артефакты `build/libgs_c/<target>/`.
- Produces: `run.py --fixture NAME --target T [--exe OUT]`, `check.py --target T --exe build/goose`, `elf_machine_ok(path, target) -> bool`, запуск фикстуры как `[qemu, exe]` при непустом `qemu`. `elf_machine_ok` обязана вызываться и для бинарей `--math-accuracy` (`out/freestanding`), и для `--goose-apps`, и для bare.

- [ ] **Step 1: Написать падающие тесты гейта**

В `libc_discover_test.py` (или новый `harness_target_test.py`) три случая: (а) `elf_machine_ok` на x86-бинаре с `--target aarch64-linux` возвращает False; (б) `check.py --target aarch64-linux` без установленного qemu печатает `FAIL` и выходит 1 (проверить с `PATH` без qemu); (в) `run.py`-функция состава флагов цели (`flags_for(target)` - новая, `build()` в `run.py` обязана её вызывать) возвращает для `x86_64-linux` `-fcf-protection=none` и не возвращает `-mno-outline-atomics`, для `aarch64-linux` - наоборот (печати команд в `--fixture` нет: `run_cmd` её не делает, `print` только `PASS ...`/`ELF: ...`).
Run: `python3 test/freestanding/harness_target_test.py`
Expected: FAIL - параметра `--target` нет.

- [ ] **Step 2: Реализовать поддержку цели**

Флаги и линковка берутся из `targets.py` (общие + пер-целевые), пути - `libc_dir(target)`, запуск - префикс `qemu`, `readelf -h` сверяется с `elf_machine`, манифест aarch64 допускает `__bss_start__`/`__bss_end__`/`__end__`/`_bss_end__`
(сверено с реальными артефактами: `nm -g --defined-only` даёт все четыре, тогда как
 хост-линковка даёт только общий `__bss_start`), `check_strace` обязан вызывать strace с `-s 4096`
(без него argv qemu обрезается на 32 байта и путь гостя не находится), дизассемблирование - `llvm-objdump` при arch != x86_64, `chroot_run` копирует qemu (static) или делает bind-монтирование (`unshare -r -m -p -f sh -c 'mount --bind ... && chroot ...'`), `check_strace` трассирует `[qemu, path]` и включает `started` по появлению пути цели в argv, `stack_reserve_check` печатает измеренный резерв.

- [ ] **Step 3: CI-скелет**

`freestanding-aarch64`: apt `gcc-aarch64-linux-gnu qemu-user qemu-user-static llvm strace`, configure+build, затем `test/freestanding/smoke.sh` - шаг, который падает на недостающих инструментах: `aarch64-linux-gnu-gcc -dumpmachine` даёт `aarch64-linux-gnu`, `qemu-aarch64 -version` печатает версию и `file` подтверждает статичность, `llvm-objdump --version` доступен, компилятор принимает `-mno-outline-atomics` (x86 `cc` - нет), собранный `-nostdlib` hello с `exit_group 94` завершается под qemu кодом 0, `fchmod` (52) ставит режим 0600 и он виден через `newfstatat`. Работоспособность chroot проверяется так же, как выбирает `check.py:312-316` (`unshare -r -m -p -f chroot` или `sudo chroot`), отдельного требования к `unshare` нет. После smoke - `check.py --target aarch64-linux`: зелёным он станет только к концу задачи 11 (прогон включает `compile_runtime_check`, aarch64-baseline и goose-приложения), поэтому у этого шага `continue-on-error: true` до задачи 11, у smoke - нет.

- [ ] **Step 4: Проверить и закоммитить**

```bash
python3 test/freestanding/harness_target_test.py
python3 test/freestanding/run.py --fixture t_hello --target aarch64-linux --check-elf --exe /tmp/gs-a64-hello && qemu-aarch64 /tmp/gs-a64-hello; echo "rc=$?"
python3 test/freestanding/check.py --exe build/goose
```
Expected: тесты зелёные; aarch64-сборка `t_hello` падает явно, но НЕ на отсутствующих символах: этапный архив задачи 4 линкуется (`--gc-sections` отбрасывает недостижимый `main`), и бинарь умирает в `brk`-заглушке `_start` (SIGTRAP под qemu) - проверено в задаче 6. Ожидание формулируется как «явный ненулевой отказ без трейсбеков харнесса», а не как конкретный текст линковщика. x86-приёмка 134 PASS.
Commit: `test: teach the freestanding harness about build targets`

### Task 7: crt0 и syscall ABI aarch64 - проба входа и syscall-контракта

**Files:**
- Create: `src/libgs_c/arch/aarch64/crt0.S`
- Create: `src/libgs_c/arch/aarch64/syscall.S`
- Modify: `src/targets.json` (убрать `arch/aarch64/syscall.S` из `pending_sources`
  цели `aarch64-linux`; `core/start.c` уходит в задаче 4, `thread_start.S` - в 8,
  `setjmp.S` - в 9)
- Modify: `cmake/libgs_c_cross.cmake` (`GS_AARCH64_STAGE_SOURCES`: добавить
  `arch/aarch64/syscall.S` и те arch-neutral источники, без которых проба не линкуется)
- Create: `test/freestanding/entry_abi_test.py` (проба входа - КОММИТИРУЕТСЯ: это
  критерий приёмки задачи, и без файла в дереве его нельзя ни воспроизвести, ни
  повесить на CI)
- Modify: `.github/workflows/ci.yml` (шаг `entry_abi_test.py` в job `freestanding-aarch64`
  после `smoke.sh`)
(`test/freestanding/run.py` в этой задаче не меняется: задачу 6 уже закрыла
 `harness_target_test.py`, а `t_hello` станет зелёной в задаче 8)

**Interfaces:**
- Consumes: `__gs_start_c(int argc, char **argv, char **envp, unsigned long stack_top, unsigned long *auxv)` - контракт как у x86 (`src/libgs_c/arch/x86_64/crt0.S`), аргументы по AAPCS64 в `x0..x4`, возврат не ожидается (после вызова `brk #0`; `ud2` - это x86).
- Produces: `_start` (align SP 16, argc/argv/envp/auxv из начального стека, вызов `__gs_start_c`, `exit_group`), `__gs_syscall6` (`x8` номер, `x0-x5` аргументы, `svc #0`, `-errno` контракт сохраняется), `write`, `close`, `read`, `exit`, `_Exit`, `_exit`, `pause`.

- [ ] **Step 1: ABI-проба как тест**

Зелёная `t_hello` в этой задаче НЕдостижима: `__gs_start_c` зовёт `__gs_tls_init`
(`thread/tls.c:160` - `SYS_arch_prctl` не определён для aarch64), а `exit` идёт через
`fflush` -> `core/lock.h:12`, который при инстанциации даёт `Error: unknown mnemonic
'pause'`. Оба файла относятся к задаче 8. Проверено на этом HEAD обе ошибки. Значит
критерий задачи 7 - самостоятельная проба, а фикстура переезжает в задачу 8.

```bash
python3 test/freestanding/run.py --fixture t_hello --target aarch64-linux --check-elf --exe /tmp/gs-a64-hello
qemu-aarch64 /tmp/gs-a64-hello; echo "rc=$?"
```
Expected до правки: линковка находит `_start` (это заглушка задачи 4 с `brk #0xf000`), но
запуск под qemu падает по сигналу - заглушка не вызывает `__gs_start_c`.

- [ ] **Step 2: Написать asm**

`crt0.S`: argc берётся из `(sp)`, `argv = sp+8`, `envp` - проход до NULL (`pop` на aarch64 нет), `auxv` - после NULL-терминатора envp, начальный SP сохраняется как `stack_top`; выравнивание стека - `mov x9, sp`, `and x9, x9, #-16`, `mov sp, x9`: форма `and sp, sp, #-16` не ассемблируется (проверено `aarch64-linux-gnu-gcc -c` -> `Error: expected an integer or zero register at operand 2`), SP недопустим как источник AND (immediate); затем `bl __gs_start_c`, `brk #0`. `syscall.S`: обёртка AAPCS64 - номер приходит в `x0`, аргументы `a1..a6` в `x1..x6`, значит `mov x8, x0` и сдвиг `x0..x5` вверх (шестой аргумент берётся из `x6`, а не из стека, как в x86-версии); контракт возврата `-errno` сохраняется.

- [ ] **Step 3: Проверить пробу**

Собирается минимальный TU (`-nostdlib -static -no-pie -Wl,-e,_start`), который через новые
`crt0.S`/`syscall.S` проверяет: распаковку argc/argv/envp/auxv из начального стека,
`write(1, ...)` через `__gs_syscall6`, возврат `-errno` (открытия несуществующего файла
дают `ENOENT = 2`), шестью аргументами работает сдвиг `x1..x6` -> `x0..x5`, и выход через
`exit_group` с заданным кодом.
Пробы, у которых есть зубы (проверено мутациями): `mmap` с offset 0 и с offset 4096
ОБА успешны, а при удалении `mov x5, x6` падают - это и есть доказательство сдвига
`x1..x6` -> `x0..x5`; `close(-1)` даёт `-EBADF` и не трогает `errno` (контракт
`-errno`). НЕ утверждается, что проба доказывает выравнивание стека: при удалении
выравнивающего блока проба остаётся зелёной, потому что ядро arm64 входит с уже
16-выровненным SP, и наблюдение из EL0 невозможно - выравнивание проверяется parity
против `arch/x86_64/crt0.S` и наличием инструкций в дизассемблере `crt0.o`.
`stack_top` в задаче 7 тоже ненаблюдаем (`__gs_tls_init` - из задачи 8).
Expected: все пробы ok, rc пробы = ожидаемому коду выхода, `readelf -h` -> `Machine:
AArch64`, `Type: EXEC`, `nm -u` пуст. Зелёной `t_hello` здесь нет - она в шаге 1 задачи 8.

- [ ] **Step 4: Коммит**

Commit: `libc: add the aarch64 entry and syscall ABI`

### Task 8: TLS варианта 1, TCB, clone и потоки

**Files:**
- Modify: `src/libgs_c/thread/tcb.h`, `src/libgs_c/thread/tls.c`, `src/libgs_c/thread/pthread.c`
- Modify: `src/libgs_c/core/lock.h` (`pause` -> `yield`, нужен уже здесь: `exit` идёт
  через `fflush`, а `fflush` берёт этот lock)
- Create: `src/libgs_c/arch/aarch64/thread_start.S`
- Modify: `cmake/libgs_c_cross.cmake` (список aarch64 растёт)
- Modify: `src/targets.json` (убрать `arch/aarch64/thread_start.S` из `pending_sources`,
  добавить `thread/tls.c` в `GS_AARCH64_STAGE_SOURCES` в `cmake/libgs_c_cross.cmake`)
- Modify: `test/freestanding/entry_abi_test.py` - ОБЯЗАТЕЛЬНО: задача 7 оставила в пробе
  шимы `__gs_tls_init` и `fflush`. Проверено линковкой: явно переданный shim побеждает
  определение из архива БЕЗ ошибки дубликата (член архива просто не вытягивается),
  поэтому после этой задачи проба молча осталась бы зелёной, проверяя подделку вместо
  настоящего `__gs_tls_init`. Удалить оба шима и заменить контракт `tpidr_el0 is 0 at
  entry` на TP, который ставит реальный `__gs_tls_init`. Попутно: комментарий в тесте
  (`:13-16`, `:262-264`) и в `task-7-report.md` обещает "duplicate-symbol link error" -
  исправить на факт затенения; и делегировать проверку ELF целиком `run.py:elf_check`
  вместо локальной копии, потерявшей ассерты об отсутствии `INTERP`/`NEEDED`.

**Interfaces:**
- Consumes: `PT_TLS` из `__ehdr_start`, `__gs_syscall6(SYS_clone, ...)`.
- Produces: `void* __gs_tcb_self(void)` (aarch64: `mrs tpidr_el0` + чтение `TP + 0`), `__gs_tls_init` (main) и `__gs_tls_tcb_new` (worker) с образом в `TP + R` (`R = max(p_align, 16)`) и TCB за образом, смещения полей TCB под `_Static_assert` (имена макросов - существующие поля `struct gs_tcb`, новых `GS_TLS_FIELD_*` не вводится), `clone` с `CLONE_SETTLS|CLONE_PARENT_SETTID|CLONE_CHILD_SETTID|CLONE_CHILD_CLEARTID`; порядок аргументов различается и задаётся per-arch: aarch64 `(flags, stack, ptid, tls, ctid)` (tls - 4-й, `x3`; ctid - 5-й, `x4`), x86-64 `(flags, stack, ptid, ctid, tls)` (ctid - 4-й `%r10`, tls - 5-й `%r8`; так в `arch/x86_64/thread_start.S`). Проба под qemu: `ptid` во 3-м слоте равен tid ребёнка, `ctid` в 5-м обнуляется при выходе ребёнка. `ctid`-ожидание на `futex` 98, `pthread_exit` -> `exit` 93.

- [ ] **Step 1: Тест**

Первым делом - зелёная `t_hello`, перенесённая из задачи 7: она требует ровно этой задачи
(`__gs_tls_init` без `arch_prctl` и `yield` вместо `pause` в `core/lock.h`).

```bash
python3 test/freestanding/run.py --fixture t_hello --target aarch64-linux --check-elf --exe /tmp/gs-a64-hello && qemu-aarch64 /tmp/gs-a64-hello
python3 test/freestanding/run.py --fixture t_tls --target aarch64-linux --exe /tmp/gs-a64-tls && qemu-aarch64 /tmp/gs-a64-tls; echo "rc=$?"
python3 test/freestanding/run.py --fixture t_thread --target aarch64-linux --exe /tmp/gs-a64-thread && qemu-aarch64 /tmp/gs-a64-thread; echo "rc=$?"
```
Expected: `ok hello`, `ok tls`, `ok thread`, rc 0. Worker-seed проверяется в `t_thread` (это он создаёт поток), `t_tls` проверяет main TP; чтение обязано идти из `TP + R`, а не из `TP + 16`.

- [ ] **Step 2: Реализовать layout**

Фикстуры правятся здесь же: в `test/freestanding/t_tls.c` и `test/freestanding/t_thread.c` появляется `static __thread`-переменная с `__attribute__((aligned(32)))`, адрес которой берётся так, чтобы он не сворачивался: квантифицировать надо САМ УКАЗАТЕЛЬ (`int *volatile wp = &var;`) или ставить барьер `__asm__ __volatile__("" : "+r"(wp));` перед `wp % 32`. Формулировка «через `volatile`-указатель» недостаточна: `volatile int *wp` делает волатильной точку, а не адрес, и при `-O2` маска `and #0x1f` из кода исчезает целиком (проверено в задаче 8 на объекте); при `-O0` (дефолт харнесса - в флагах программы нет `-O`) маска выживает. Формула: `R = max(p_align, 16)`, `A = align_up(p_memsz, R)`, размер отображения `L = R + A + sizeof(struct gs_tcb)`; `TP = base` (page-aligned mmap, `TP % R == 0`; при `p_align > PAGE_SIZE` это невыполнимо - либо отказ `_exit(127)` как для битых заголовков, либо явное выравнивание отображения; закоммиченная фикстура покрывает только `p_align = 32`), self-указатель в `TP + 0`, образ в `TP + R`, TCB в `TP + R + A`; `__gs_tcb_self` читает `TP + 0`. Старая формула (`TP = base + 16`, образ `TP + 16`) бракуется: при `p_align = 0x20` линкованный код читает `TP + 32 + st_value`, seed `.tdata` не находится (проба: `d_seed=0`), а `L` короче на `R - 16` байт и TCB выходит за отображение. Тест выравнивания обязан доказывать маску при `-O2` тоже, а не только при `-O0`.

- [ ] **Step 3: `thread_start.S`**

Никакого `mov sp, x0`: поток стартует с уже установленного ядром SP, `x0` (ноль у ребёнка) игнорируется, TLS уже в `tpidr_el0`. Символа `__gs_thread_main` в библиотеке нет (`grep` по `src/` пуст) - aarch64-версия повторяет путь x86 (`arch/x86_64/thread_start.S`): сохранить `fn`, `arg`, `tcb` в callee-saved (`x19`-`x21`), дождаться `svc`, в детской ветке `mov x0, x20`; `blr x19`, записать результат в `tcb->result`, вызвать `pthread_exit(result)`, после возврата `mov x8, #93; svc #0`.

- [ ] **Step 4: Синхронизация и атрибуты**

`core/lock.h:12` - `yield` вместо `pause` (aarch64-ассемблер `pause` не знает), иначе `t_thread`/`t_sync` не собираются уже здесь: `pthread.c`, `sync.c` и `deferred.c` включают этот заголовок. `thread/sync.c` менять не нужно - он пользуется `gs_lock` из `lock.h`; номера futex берутся из таблицы цели. `stackattr.c` arch-нейтрален; `t_sync`, `t_stackattr` под qemu.

- [ ] **Step 5: Коммит**

Run: `python3 test/freestanding/check.py --target aarch64-linux` (пока без selftest и приложений: фактически встаёт раньше - на `--compile-runtime`
  (`__udivti3`, задача 10), а не на сигналах и математике; проверено в задаче 8) и `python3 test/freestanding/check.py --exe build/goose`.
Commit: `libc: thread-local storage and pthreads for aarch64`

### Task 9: Сигналы, setjmp, математика

**Files:**
- Modify: `src/libgs_c/include/signal.h`, `src/libgs_c/os/linux/signal.c`
- Create: `src/libgs_c/arch/aarch64/setjmp.S` (файла restorer нет: arm64 возвращает
  обработчик через trampoline ядра в сигнальном фрейме, `sigreturn.S` остаётся x86-64)
- Modify: `src/targets.json` (убрать `arch/aarch64/setjmp.S` из `pending_sources`)
- Modify: `src/libgs_c/include/setjmp.h`, `src/libgs_c/math/core.c`
  (`core/lock.h` правится в задаче 8 - `pthread.c`/`sync.c` включают его уже тогда)
- Modify: `test/freestanding/posix_selftest.c`, `test/freestanding/abi_test.py`
- Modify: `test/freestanding/t_signal.c` (проверка вложенной доставки `sa_mask`)

**Interfaces:**
- Consumes: `rt_sigaction` 134, `rt_sigprocmask` 135, `sigaltstack` 132 (`rt_sigsuspend` не используется: `pause` реализован через `ppoll` в задаче 5).
- Produces: `struct gs_kernel_sigaction` остаётся ОДНОЙ общей структурой (32 байта, `handler@0, flags@8, restorer@16, mask@24`, `sigsetsize = 8`); правка только в том, что на aarch64 `SA_RESTORER` не выставляется и `restorer` обнуляется (сейчас `os/linux/signal.c:41` безусловно пишет `&__gs_restore_rt`); `_setjmp`/`_longjmp` aarch64 в `arch/aarch64/setjmp.S` (22 слота, порядок как в glibc: слот 12 пуст, `sp` в слоте 13, `d8-d15` в 14..21), `sqrt`/`sqrtf` через `fsqrt`; `yield` в `core/lock.h` уже сделан в задаче 8.

- [ ] **Step 1: Тесты**

`abi_test.py` дополняется проверкой kernel `sigaction` (32 байта, `flags@8`, `restorer@16`, `mask@24` - на обеих целях) и `jmp_buf` (`sizeof == 22*8` на aarch64, `8*8` на x86); заодно фиксруется, что структура объявлена в заголовке, а не file-local в `os/linux/signal.c:12`. Точные команды запуска `t_signal`/`t_math` - как в Task 7 Step 1 (`run.py --fixture ... --target aarch64-linux` + `qemu-aarch64`).
Expected до правки: компиляция `math/core.c` падает (`unknown mnemonic 'sqrtsd'`), `t_signal` не линкуется - нет `arch/aarch64/setjmp.S`.

- [ ] **Step 2: Реализовать различия цели**

`posix_selftest.c:33` (`_Static_assert(SA_RESTORER == 0x04000000, ...)`) остаётся БЕЗ `#if`: константа есть в uapi обеих целей (на arm64 - ради AArch32-совместимости). Приёмка добавляет проверку блокировки: во время обработчика SIGUSR1 сигнал SIGUSR2 из `sa_mask` не должен доставляться вложенно; расхождения qemu-user по `sa_mask` нет (проба 2026-11-28).

- [ ] **Step 3: Проверить**

Expected: `ok signal`, `ok math` (40 функций ядра+transcendental считаются на aarch64 тем же mathcheck-корпусом, baseline aarch64 записывается в Task 11).
Commit: `libc: signals, setjmp and math for aarch64`

### Task 10: Runtime линкуется без libgcc, goose-приложения на aarch64

**Files:**
- Modify: `src/runtime/runtime.h` (`gs_div128_u64` на 739-753: ветка `__aarch64__` без `unsigned __int128` - shift-subtract, потому что `udiv` только 64/64 и законен лишь при `hi == 0`; там же `GS_MUL_ADD_BASE` на 369-385 - ожидание fused фиксируется документально)
- Modify: `src/build.h` (per-target флаги из профиля, в том числе `-mno-outline-atomics`), `test/freestanding/run.py` (стоп-лист: префикс `__aarch64_*`; `__multi3` перенесён в задачу 11 - измерено, что его нет ни на `-O0`, ни на `-O2`, а единственное 128-битное умножение понижается в `mul`/`umulh`)
- Modify: `test/freestanding/check.py` (`compile_runtime_check` для цели), `docs/command_line.md` (пределы: aarch64 `mul_add` слитный)

**Interfaces:**
- Consumes: `--target`, `gs_emit-runtime`.
- Produces: cross-объект runtime c пустым `nm -u` после вычитания символов `libgs_c.a` на `-O0` И на `-O2`; собранные `t_app_io`/`t_app_threads`/`t_app_math` для aarch64.

- [ ] **Step 1: Падающий тест**

`python3 test/freestanding/run.py --compile-runtime --target aarch64-linux`
Expected: FAIL - `__udivti3`/`__umodti3` (или `__aarch64_ldadd*`) в unresolved.

- [ ] **Step 2: Реализовать деление и флаги**

`gs_div128_u64` для aarch64: без `unsigned __int128`. У aarch64 `udiv` только 64-битный, поэтому `udiv`+`msub` законны лишь в ветке `hi == 0`; общий случай (`hi < d`, но `hi != 0`) - schoolbook-деление 128/64 по 32-битным половинам или побитовый цикл. Единственный вызывающий (`runtime.h:771`) даёт `hi = 1 << k`, так что общий случай обязателен. Флаги править НЕ нужно: `-mno-outline-atomics` уже лежит в `src/targets.json` (задача 1) и приходит через `TargetSpec` (задача 3) и `flags_for` (задача 6); `cmake/targets.cmake` - порождённый файл, ручная правка сломает `gen_targets.py --check` на configure.

- [ ] **Step 3: Goose-приложения**

```bash
python3 test/freestanding/run.py --goose-apps --target aarch64-linux
GOOSE_HOME=/tmp/gs-a64/home ./build/goose build --freestanding --target aarch64-linux -o /tmp/gs-a64/app test/freestanding/t_app_math.goose && qemu-aarch64 /tmp/gs-a64/app
```
Expected: `ok app-io`, `ok app-threads`, `ok app-math` (rc 0), `readelf -h` -> AArch64.

- [ ] **Step 4: Проверить и закоммитить**

Run: `python3 test/freestanding/run.py --compile-runtime --target aarch64-linux && python3 test/freestanding/check.py --exe build/goose`
Expected: `--compile-runtime` зелёный для обеих целей, x86-приёмка без изменений (134 PASS). Полная `check.py --target aarch64-linux` - следующая задача.
Commit: `runtime: link the aarch64 runtime without libgcc helpers`

---

### Task 11: Полная aarch64-приёмка и per-target baseline

**Files:**
- Modify: `test/freestanding/check.py` (полный прогон по цели, `EXPECTED`/`POSIX_SYMBOLS` сверка в chroot с qemu, manifest, markers, strace, stack reserve)
- Create: `test/freestanding/math_ulp_baseline.aarch64-linux.txt`, `math_case_counts.aarch64-linux.txt`
- Rename: `math_ulp_baseline.txt` -> `math_ulp_baseline.x86_64-linux.txt`, `math_case_counts.txt` ->
  `math_case_counts.x86_64-linux.txt` (`git mv`); потребители: `check.py:501`,
  `mathcheck.py:336,464`, `mathcheck_selftest.py:208,227` - все переводятся на цель
- Modify: `test/freestanding/run.py` (стоп-лист получает `__multi3`: префикс
  `__aarch64_` уже стоит с задачи 10)
- Modify: `test/freestanding/rt_divu.c` (эталон без `unsigned __int128`: старшая
  половина из 32-битных половин либо явный пропуск с сообщением, когда компилятор
  не умеет 128-битное умножение)
- Modify: `src/libgs_c/os/linux/signal.c`, `src/libgs_c/math/core.c`: `#else`
  заменить на `#elif defined(__aarch64__)` + `#error`, чтобы новая цель не
  наследовала чужое правило молча (сейчас `signal.c:43`, `math/core.c:127,137`)
- Modify: `src/libgs_c/os/linux/signal.c`: в read-back снимать `SA_RESTORER`
  из `old->sa_flags` только под x86, иначе публичная структура показывает
  указатель ресторера без флага
- Modify: `test/freestanding/t_signal.c` (или новая фикстура): asm-раундтрип
  маркеров `x20-x23` и `d8-d15` через `_setjmp`/`_longjmp` - сохранность
  регистров обязана быть в дереве, а не только во внешней пробе ревьюера
- Modify: `.github/workflows/ci.yml` (снять `continue-on-error` с полного шага,
  добавить шаг `check.py --target aarch64-none` из задачи 12, если он ещё не стоит)
- Проверить: этапный список `cmake/libgs_c_cross.cmake` равен
  `GS_TARGET_AARCH64_LINUX_LIB_SOURCES` (все файлы цели собраны, `pending_sources`
  пуст), иначе незакрытый исходник молча остаётся вне архива; задача 10 уже
  довела его до полного набора, здесь это только проверка. `dlfcn.c` в наборе есть,
  но отдельной aarch64-фикстуры у него нет - либо добавить, либо записать почему нет

- [ ] **Step 1: Прогон всех фикстур**

```bash
for f in t_hello t_tls t_mem t_file t_stdio t_printf t_dir t_time t_signal t_thread t_sync t_stackattr t_math; do
  GS_TEST_ENV=1 python3 test/freestanding/run.py --fixture $f --target aarch64-linux --check-elf --exe /tmp/gs-a64/$f || exit 1
  GS_TEST_ENV=1 qemu-aarch64 /tmp/gs-a64/$f >/dev/null || exit 1
done
```
Expected: 13/13, ни одного падения. `GS_TEST_ENV=1` обязателен: без него `t_time` выходит с кодом 5 (`run.py --fixture t_time --check-elf` -> `FAIL: t_time exited 5`).

- [ ] **Step 2: `posix_selftest` и `t_forexit` в chroot**

Run: `python3 test/freestanding/check.py --target aarch64-linux --exe build/goose`
Expected: `POSIX_SYMBOLS` (114 строк в 11 группах) полностью покрывается `ok`-строками selftest-а (115 строк вместе с финальной `ok posix selftest`), rc 0; в chroot - qemu и бинарь, `/proc` не обязателен; новой `ok`-строки selftest не появляется (сверка `EXPECTED == onts` в `check.py` падает на лишней строке) - блокировка `sa_mask` проверяется фикстурой `t_signal` (задача 9).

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

## Фаза C: bare-скелет, документы

### Task 12: `aarch64-none` - crt0, link.ld, core-подмножество, t_bare

**Files:**
- Create: `src/libgs_c/arch/aarch64-none/{crt0.S,link.ld}`
- Create: `src/libgs_c/core/errno_bare.c`
- Modify: `src/targets.json` (убрать `core/errno_bare.c` из `pending_sources` цели
  `aarch64-none`)
- Create: `test/freestanding/t_bare.c`
- Modify: `cmake/libgs_c_cross.cmake` (сборка цели `aarch64-none`), `.github/workflows/ci.yml` (шаг `check.py --target aarch64-none` после aarch64-linux), `test/freestanding/run.py` (`--target aarch64-none`, запуск не выполняется), `test/freestanding/check.py` (bare-секция: вызывается из того же `check.py --target aarch64-none`, отдельного флага `--bare-only` не появляется), `src/targets.json` (список `lib_sources` цели)

**Interfaces:**
- Consumes: `gs_build_libc_for_target`, `core/strings.c`, `core/builtins.c`, `core/qsort.c`, `math/core.c`, `core/errno_bare.c`.
- Produces: `build/libgs_c/aarch64-none/{libgs_c.a,crt0.o,libgs_c.sym,link.ld}`; `int *__errno_location(void)` на статической переменной; `_start` (SP 16-выровненный из `_stack_top`, копия `.data` LMA->VMA, обнуление `.bss`, `bl main`, `wfi`-цикл).

- [ ] **Step 1: Падающий тест**

`python3 test/freestanding/run.py --fixture t_bare --target aarch64-none --check-elf`
Expected: FAIL - цель/объекты не существуют.

- [ ] **Step 2: Реализовать crt0/link.ld/список**

`link.ld`: `ENTRY(_start)`, `PHDRS` по дизайн-4.6 - RX для `.text`/`.rodata` и RW для `.data`/`.bss`/стека (никакого RWX; без `PHDRS` ld выдаёт `LOAD segment with RWX permissions`), секции с `AT>`, `_stack_top` 64 KiB RW, `__data_start/__data_end/__data_load_start`, `__bss_start/_end`; `lib_sources` (единственное поле схемы из задачи 1; отдельного `core_sources` не вводится) для `aarch64-none` без `os/linux`, `stdio`, `thread`, `malloc`; `strdup` живёт в `core/strings.c.o` и остаётся в архиве; в бинарь он не попадает за счёт `--gc-sections` (проверять `nm -u` бинаря, а не состав архива).

- [ ] **Step 3: Статическая приёмка**

`llvm-objdump -d` содержит `bl main`, не содержит `svc #0`, `__aarch64_*`, `__udivti3`, `__umodti3`, `__multi3`; `nm -u` пуст; `readelf -l` не содержит RWX; `readelf -h` - `Machine: AArch64`, Entry == `_start`; `readelf -S` содержит `.data`/`.bss`.
Run: `python3 test/freestanding/check.py --target aarch64-none`
Expected: PASS по всем пунктам (bare-секция - единственная, запуска ничего нет).

- [ ] **Step 4: Коммит**

Commit: `libc: add the aarch64 bare-metal skeleton`

### Task 13: Документы, статусы и финальный прогон

**Files:**
- Modify: `docs/command_line.md` (`--target`, кросс-компилятор, `qemu`-приёмка, пределы aarch64: `pause` через `ppoll`, `O_DIRECTORY`/`O_DIRECT` переставлены, слитный `mul_add`)
- Modify: `docs/implementation.md` (per-target артефакты, TLS варианта 1, кросс-механизм), `docs/testing.md` (`freestanding-aarch64` job, baseline по цели, bare-секция)
- Modify: `docs/design/freestanding_libgs_c.md` (таблица этапов: S4 aarch64 реализован, bare собирается), `docs/design/freestanding_libgs_c_s4_aarch64.md` (статус)
- Modify: `scripts/package_release.py` (упаковка aarch64-каталога при наличии; host-пакет не меняется по содержимому x86)
- Modify: `test/freestanding/run.py` (`--docs` проверяет не только `--freestanding`/`libgs_c` в `docs/command_line.md`, но и строки `--target`, `qemu-aarch64`: сейчас `run.py:288` ищет только `--freestanding`)

Известные долги документации (найдены ревью задач 8-10, правятся здесь):

- `docs/command_line.md:217-219`: «on x86-64 built for AVX2 or past it» шире, чем
  макрос: `GS_MUL_ADD_BASE` смотрит на `__FMA__`, а `-mavx2` его не определяет
  (`-march=x86-64-v3` и `-mfma` определяют); в профиле x86 `__FMA__` не задан,
  так что x86-исключение недостижимо - переписать через `__FMA__` или убрать.
- `docs/command_line.md:231-233`: «non-FMA branches, without `-mfma`» неверно для
  aarch64: `aarch64-linux-gnu-gcc` определяет `__FP_FAST_FMA 1`, и musl берёт
  fused-ветки (`log2.c`, `pow.c`, `log.c`) - оговорить по цели.
- `src/libgs_c/core/errno.c:4-5`: комментарий «below the thread pointer» верен
  только для x86 варианта 2; на aarch64 образ выше TP.
- Предел TLS: при `p_align > PAGE_SIZE` условие `TP % R == 0` невыполнимо;
  закоммиченная фикстура покрывает только `p_align = 32` - записать как
  ограничение (или реализовать отказ `_exit(127)` отдельной задачей).
- Устаревшие пути: `docs/implementation.md:7884`, `docs/testing.md:122`,
  `docs/command_line.md:198`.

- [ ] **Step 1: Финальный прогон**

```bash
cmake --build build -j8
python3 test/freestanding/targets_test.py
python3 test/freestanding/abi_test.py
python3 test/freestanding/libc_discover_test.py
python3 test/freestanding/harness_target_test.py
python3 test/freestanding/check.py --exe build/goose
python3 test/freestanding/check.py --target aarch64-linux --exe build/goose
python3 test/freestanding/check.py --target aarch64-none
rm -rf /tmp/gs-pkg-s4 && python3 scripts/package_release.py --build build --out /tmp/gs-pkg-s4
python3 test/freestanding/run.py --docs --package /tmp/gs-pkg-s4
python3 test/run_tests.py --exe build/goose --profile baseline --cc native -j8
```
Expected: x86 `check.py` 134 PASS, aarch64-прогон зелёный (включая bare-секцию), `--docs` PASS, hosted `all tests passed`.

- [ ] **Step 2: Коммит**

Commit: `docs: record the aarch64 target and its limits`

---

## Self-Review

- Spec coverage: 4.1 -> Tasks 1, 3; 4.2 -> Tasks 2, 4; 4.3 -> Task 5; 4.4 -> Task 8; 4.5 -> Tasks 5, 9; 4.6 -> Task 12; 4.7 -> Tasks 6, 11; 4.8 -> Tasks 6, 11; 4.9 -> Tasks 2, 13; 4.10 -> Task 10; таблица 5 приёмки -> Tasks 1-13; раздел 6 рисков покрыт тестами Machine (6), clone/TLS (7-8), libgcc (10), раскладка sigaction (5, 9, 11), qemu-расхождения (сняты пробой: общей осталась только структура sigaction - задачи 9, 11), bare (12).
- Шаги: каждый либо пишет тест, либо запускает команду с ожидаемым выводом, либо задаёт сигнатуру/значение; тела алгоритмов не переписаны.
- Типы и имена согласованы: `FindTargetSpec`, `GS_TARGET_<NAME>_*`, `TARGETS`, `libc_dir`, `elf_machine_ok`, `math_ulp_baseline.<target>.txt`, `math_case_counts.<target>.txt`, `__gs_tcb_self`, `gs_div128_u64`.
- Review Focus: все пять пунктов закреплены тестами задач 5-11; TLS-пункт - `t_thread` под qemu с seed `.tdata` в worker и `volatile`-проверкой выравнивания (задача 8), sigaction-пункт - проверка вложенной доставки (задачи 9, 11).
- Вне объёма: macOS/Windows, ARM32/RISC-V, MMU/UART/прерывания, glibc-совместимость `jmp_buf`, релизные aarch64-пакеты (упомянуты как опция в Task 13).
