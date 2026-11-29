# libgs_c S4: профили цели, aarch64-linux и bare-metal скелет

Дата: 2026-11-27.
Статус: реализовано 2026-11-29 на ветке `freestanding-libc` (коммиты
`94c382a3`, `aaa1951e`, `c52d4d16`, `e438559a`). Полная приёмка aarch64:
`check.py --target aarch64-linux` даёт 134 PASS под qemu-aarch64. Bare-скелет
`aarch64-none` собирается и проверяется статически; приёмка
`check.py --target aarch64-none` даёт 6 PASS. Вопросы builder-check закрыты
пробами 2026-11-28 (TLS-смещения aarch64, qemu/strace/ulimit,
кросс-компилятор, bare-линковка).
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
| `lib_sources` | явный список исходников цели (он же в `src/targets.json`, `GS_TARGET_<NAME>_LIB_SOURCES` и `TARGETS[t]["lib_sources"]`); отдельного поля `features` нет - доступность семейств выводится из этого списка |
| `qemu` | команда запуска (`qemu-aarch64`) или пусто |
| `machine` | ожидаемая строка `Machine` для ELF-проверки |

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

Раскладка: `build/libgs_c/<target>/{libgs_c.a,crt0.o,libgs_c.sym}`; заголовки
оставались общими (`src/libgs_c/include`), потому что per-arch различия в них
решаются `#if defined(__aarch64__)`, а не вторым набором файлов.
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
- `pause` отсутствует: реализуется через `ppoll(NULL, 0, NULL, NULL, 0)`
  (номер 73), как в glibc `sysdeps/unix/sysv/linux/pause.c`. Вариант через
  `rt_sigsuspend` (133) отвергнут: он ВРЕМЕННО ЗАМЕНЯЕТ маску, поэтому
  обязан предварительно прочитать текущую (`rt_sigprocmask(SIG_BLOCK,
  NULL, &set, 8)`), иначе вызов разблокирует всё; `ppoll` не требует ни
  чтения маски, ни её восстановления. Контракт `-1/EINTR` сохраняется;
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
  `#0x40`. GNU ld 2.45 и lld дают одинаковый результат.
  Зазор ОБОБЩАЕТСЯ как `R = max(p_align, 16)`, а не константа 16: проба
  одной и той же переменной при `__attribute__((aligned(N)))` даёт в
  связанном ELF `add`-смещение `0x10` при `p_align` 4 и 8, `0x20` при
  `p_align = 0x20`, `0x40` при `0x40`, `0x80` при `0x80`; для любой
  переменной `offset(var) = st_value(var) + R`. Первый прогон имел
  `p_align = 0x10`, поэтому `R` совпал с 16 и был принят за константу.
- Layout aarch64 (`R = max(p_align, 16)`, `A = align_up(p_memsz, R)`):
  отображение `L = R + A + sizeof(struct gs_tcb)`; `TP` = начало
  отображения (page-aligned `mmap`, значит `TP % R == 0` для любого
  `R <= 4096`); в `TP + 0` - указатель на `struct gs_tcb` (как `%fs:0`
  на x86); TLS-образ - в `TP + R` (копия `p_filesz` из `p_vaddr`, далее
  нули до `A`); `struct gs_tcb` - `TP + R + A`. Байты `TP + 16 ..
  TP + R - 1` (при `R > 16`) - дыра ABI, заняать их нельзя.
  Прежняя формулировка `TP = база + 16`, образ `TP + 16`, `L = A + 16 +
  sizeof(gs_tcb)` ошибочна при `p_align > 16`: линкованный код обращается
  к `TP + R + st_value`, а данные лежали на 16 - seed `.tdata` не
  читается (проба: `d_seed=0`, `e_seed=0`), а `L` на `R - 16` байт короче
  и TCB попадает за границу отображения (спасало только округление mmap
  до страницы). `tcb->tls_block` означает базу отображения, а не образ;
  поля TCB получают per-arch смещения под `_Static_assert`.
  Проверку выравнивания в тесте нельзя писать как `(uintptr_t)&var % N`:
  GCC сворачивает её в 0 по объявленному `aligned(N)` (проверено: адрес
  `16 mod 32`, код печатает 0) - адрес берётся через `volatile`-указатель
  или asm-барьер.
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
  `__gs_tls_init` (main) и `__gs_tls_tcb_new` (worker) per-arch (имена как в
  `thread/tcb.h:61,74`): x86 -
  `arch_prctl(ARCH_SET_FS)`, aarch64 - копия PT_TLS и `msr tpidr_el0`
  (либо tls-аргумент `clone`); worker: clone с TLS-указателем (x86 -
  5-й аргумент `%r8`, aarch64 - 4-й `x3`), порядок аргументов clone
  различается: aarch64 `(flags, stack, ptid, tls, ctid)`, x86-64
  `(flags, stack, ptid, ctid, tls)` (проба под qemu: `ptid` = tid ребёнка,
  `ctid` обнуляется при выходе), стартовый asm читает TLS-указатель из
  сохранённого слота.
  Пустое начало: при входе в `_start` под qemu-aarch64 10.1 и `tpidr_el0`,
  и `tpidrro_el0` равны 0 (проба 2026-11-28), так что библиотека обязана
  установить TP сама; запись в `tpidr_el0` из EL0 под qemu разрешена.
- `thread_start.S` aarch64: SP уже выставлен ядром, TLS уже в
  `tpidr_el0` (аргумент `clone`), дальше - вызов обёртки `pthread_exit`
  и финальный `exit`; выравнивание 16 байт.

### 4.5 Сигналы, setjmp, atomics, математика, ABI-структуры

- `include/signal.h`: константа `SA_RESTORER` (`0x04000000`) есть в uapi
  обеих целей (на arm64 - ради AArch32-совместимости), но использует её
  только x86-64; `sigreturn.S` остаётся x86-64.
  `sigaltstack`/`raise`/`kill`/`sigprocmask` общие по семантике, номера
  различаются (x86-64: `rt_sigprocmask` 14, `sigaltstack` 131;
  aarch64: 135, 132) и берутся из таблицы цели; проверено под qemu.
- Внутренняя kernel-структура `sigaction` ОБЩАЯ для обеих целей: 32 байта
  `{handler@0, flags@8, restorer@16, mask@24}` и `sigsetsize = 8`. Так в
  `os/linux/signal.c:12-17` (на этом стоит зелёный `t_signal`), так же её
  определяет `asm-generic/signal.h` при наличии `SA_RESTORER` и так её
  трактует glibc (`sysdeps/unix/sysv/linux/aarch64/libc_sigaction.c:19`,
  `kernel_sigaction.h:4-15`). Проба под qemu 10.1: маска по смещению 24
  блокирует вложенную доставку (`nested=0`), маска по смещению 16
  игнорируется (`nested=1`); `sigsetsize = 16` даёт `EINVAL` для
  `rt_sigaction`, `rt_sigprocmask`, `rt_sigsuspend`. Структура
  `gs_kernel_sigaction` не дублируется per-arch, `posix_selftest.c:33`
  остаётся без `#if`.
- Отличие aarch64 только в использовании: `SA_RESTORER` не выставляется и
  поле `restorer` обнуляется (arm64 возвращает обработчик через свой
  trampoline в сигнальном фрейме; проба с `restorer = 0` проходит).
  Расхождения эмулятора по `sa_mask` нет, и приёмка проверяет блокировку
  `sa_mask` так же, как на x86.
- `setjmp`: `jmp_buf` per-arch (x86 - 8 слотов; aarch64 - 22 слота, из
  которых 21 значение: `x19-x28, x29, x30, sp, d8-d15`) с
  `_Static_assert(sizeof(jmp_buf) == 22*8)`. Раскладка как у glibc
  (`sysdeps/aarch64/bits/setjmp.h`, `jmpbuf-offsets.h`): слот 12 пуст, SP -
  в слоте 13, `d8-d15` - слоты 14..21. И `_setjmp`, и `_longjmp` - asm в `arch/aarch64/setjmp.S`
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

- Профиль: `os=none`, `lib_sources` - явный список, `qemu=` пусто; то, что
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
  `build/libgs_c/<target>/{crt0.o,libgs_c.a,libgs_c.sym}`, `qemu` для запуска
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

Реализовано 2026-11-29: job `freestanding-aarch64` содержит smoke-шаг
(`smoke.sh`), проверку ABI входа (`entry_abi_test.py`), гейт
target-осведомлённости харнесса (`harness_target_test.py`), полную
приёмку `check.py --exe build/goose --target aarch64-linux` и шаг
`check.py --target aarch64-none` (проверка prebuilt архива, линковка
`t_bare`, статические проверки ELF; запуска нет). `continue-on-error` у
шага aarch64-приёмки снят.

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

Реализовано 2026-11-29: `docs/command_line.md` описывает `--target`, обе
рабочие цели, кросс-компилятор и qemu-приёмку, а также пределы aarch64
(`pause` через `ppoll`, переставленные `O_DIRECTORY`/`O_DIRECT`, слитный
`mul_add`, TLS при `p_align > PAGE_SIZE`); `docs/implementation.md` и
`docs/testing.md` - per-target артефакты `build/libgs_c/<target>/`,
варианты TLS, job `freestanding-aarch64` и bare-секцию;
`docs/design/freestanding_libgs_c.md` отмечает S4 как выполненный для
aarch64. `scripts/package_release.py` раскладывает каждый собранный
target в `libgs_c/<target>/` и копирует `link.ld`, если он есть у цели
(bare); `libgs_c.sym` в пакет не кладётся, а `run.py --docs` требует в
`docs/command_line.md` строки `--target` и `qemu-aarch64`.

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
| Syscall-слой | все 37 мест вызова используют asm-generic номера; `openat/newfstatat/...` обёртки; `pause` через `ppoll`; тесты файлов/каталогов/времени/сигналов проходят под qemu |
| TLS/TCB aarch64 | `R = max(p_align, 16)`, `offset(var) = st_value + R` (пробы при p_align 4/8/16/32/64/128 дают 0x10/0x10/0x10/0x20/0x40/0x80); `t_tls`/`t_thread` под qemu: main TP, seed `.tdata` в worker, `pthread_self`, `errno` per-thread, `aligned(32)`-переменная выровнена (адрес через volatile, не сворачиваемым `%`); `_Static_assert` на смещения; `clone` получает TP |
| Линковка без libgcc | `nm -u` cross-объекта runtime при `-O0` и `-O2` не содержит `__aarch64_*`, `__udivti3`, `__umodti3`, `__multi3`; `-mno-outline-atomics` присутствует в целевых флагах и отсутствует в x86 |
| ABI сигналов | kernel `struct sigaction` 32 байта (`handler@0, flags@8, restorer@16, mask@24`, `_Static_assert`) и `sigsetsize = 8` на обеих целях; под qemu проверено, что `sa_mask` блокирует вложенную доставку, на aarch64 `restorer` не используется |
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
| Ошибка в раскладке sigaction (24/`mask@16`) выглядит как рабочий обработчик без блокировок | структура остаётся общей 32/`mask@24`; приёмка проверяет именно блокировку `sa_mask` (вложенная доставка SIGUSR2), а не только вызов обработчика |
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
- Проверка `sa_mask` на aarch64 делается тем же `t_signal`, что и на x86:
  отдельное сообщение о расхождении эмулятора не нужно (проба 2026-11-28
  показала общую kernel-раскладку).
- Решение по strace для qemu (трассировать qemu с фильтром или отключить
  с явной печатью).
