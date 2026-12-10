# libgs_c: freestanding-библиотека для goose (дизайн)

Дата: 2026-11-23, обновлено 2026-11-29.
Статус: S1-S3 реализованы на ветке `freestanding-libc` (Linux x86-64); transcendental-математика закрыта остатком S3
(`docs/design/freestanding_libgs_c_s3_remainder.md`) musl-слоем `math/musl`, сводный `posix_selftest` добавлен
(114 символов таблицы 6, запуск в chroot и сверка набора ok-строк в `check.py`);
приёмка - `test/freestanding/check.py` и CI-jobs `freestanding`/`freestanding-aarch64`.
В S4 выполнены aarch64-linux (полная приёмка под qemu) и bare-скелет `aarch64-none`
(`docs/design/freestanding_libgs_c_s4_aarch64.md`); macOS/Windows остаются отдельными планами.

## 1. Зачем

Goose позиционируется как самостоятельный язык для системного
программирования, но сгенерированные программы сегодня живут на
системной C-библиотеке. Runtime встраивается в программу
(`src/runtime/*.h`), однако его системный слой - это POSIX и libc:
`malloc/free`, `memcpy`, `stdio`, `mmap`, `sigaction`, `pthread`,
`dlopen`, `libm`. Сборка идёт одним вызовом драйвера
(`src/build.h:155-184`), который подставляет CRT, libc, `-lm -pthread`
и, на Linux, `-ldl` (`src/build.h:62-76`).

Цель - убрать эту зависимость: у goose должна быть своя системная
библиотека с POSIX-именами и C-ABI, на которой работают и runtime, и
сгенерированные программы. Это первый шаг к языку, которым можно
писать не только прикладные программы, но и саму ОС.

## 2. Цели

1. Профиль сборки `--freestanding` для Linux x86-64: статический
   non-PIE бинарник без libc, CRT, динамического загрузчика и libm.
2. Своя библиотека `libgs_c`: заголовки, символы POSIX, C-ABI,
   собственные `errno`, TLS, stdio, файлы, каталоги, время, сигналы,
   потоки и синхронизация, память, математика.
3. Runtime goose собирается против заголовков `libgs_c` и вызывает
   её символы; поведение hosted-сборок не меняется.
4. Тестовые приложения без единой системной библиотеки: C-приложение
   на `libgs_c` (максимальное покрытие POSIX) и три goose-приложения
   (память и ввод-вывод, потоки, математика runtime).
5. Герметичная приёмка: `readelf/nm/ldd` плюс запуск в окружении, где
   libc физически нет.
6. Hosted-режим, JIT, `--shared` и существующие тесты остаются
   рабочими; новый профиль opt-in.

## 3. Не цели и анти-цели

Не цели v1:

- macOS и Windows freestanding; их системный слой - отдельные этапы. Следующий за S7 этап - S8: Windows-слой.
- ARM/aarch64 в объёме v1; реализован отдельным этапом S4 (см. таблицу
  этапов и `docs/design/freestanding_libgs_c_s4_aarch64.md`).
- bare-metal и ядро; дизайн оставляет для этого задел (см. 5.1).
- Сокеты, `select/poll/epoll`, `fork/exec/wait`, терминал, locale,
  `dlopen`, `sem_*`, aio, rwlocks и барьеры. Перечень v1 фиксирован
  в разделе 6.
- Своя libm с полной точностью transcendental-функций в первом
  рубеже; ядро математики нужно сразу, полный набор - после S3.
- Свой ассемблер, линкер и бэкенд: остаются gcc/clang.
- Динамическая линковка и `--shared` в freestanding.

Анти-цели (не обсуждаются):

- Двоичная совместимость с glibc: layout `FILE`, `pthread_t`,
  `struct stat`, адрес `errno`, версии символов. Чужие объекты,
  собранные против glibc, в v1 не поддерживаются.
- Замена одной зависимости на другую: статическая musl/glibc вместо
  своей библиотеки не считается выполнением задачи.
- Изменение стиля и поведения hosted-сборок ради профиля.

## 4. Зафиксированные решения

- Linux x86-64 первым, ARM/aarch64 отдельным этапом.
- Бэкенд и линкер - gcc/clang, флаги `-nostdlib`, `-static`, `-no-pie`,
  свой `_start`.
- POSIX-совместимость на уровне ABI и имён, свои заголовки.
- Runtime остаётся hosted у компилятора; freestanding только у
  сгенерированных программ.
- Приёмка B: проверка ELF и символов плюс герметичный запуск;
  сборочный запрет C - позже.

## 5. Архитектура

### 5.1 Размещение и два слоя

```
src/libgs_c/
  include/            публичные заголовки (setjmp.h, string.h, stdio.h,
                      stdlib.h, math.h, errno.h,
                      unistd.h, fcntl.h, signal.h, pthread.h, time.h,
                      sys/*, dirent.h, dlfcn.h, ...)
  arch/x86_64/        crt0.S, start.c, syscall.S, sigreturn.S, setjmp.S,
                      thread_start.S
  core/                память, строки, qsort, errno
  stdio/               FILE, файловые потоки, форматтер
  os/linux/            syscalls, файлы, каталоги, время, окружение, сигналы
  thread/              TLS/TCB, pthread, синхронизация, отложенное освобождение
  math/                ядро математики и musl-слой трансцендентных
```

`libgs_c` делится на два слоя: core (не знает про ОС и зовёт
OS-хуки `gs_os_alloc/gs_os_free` для памяти) и OS-слой
(единственное место с syscall-инструкциями). Это задел для
bare-metal: позже core переиспользуется с другим OS-слоем. Публичные
заголовки - единые; POSIX-имена живут в OS-слое. К S1 должны
существовать заголовки, которые включает runtime: `string.h`,
`stdio.h`, `stdlib.h`, `math.h`, `setjmp.h`, `errno.h`, `fcntl.h`,
`unistd.h`, `sys/mman.h`, `signal.h`, `pthread.h`, `time.h`,
`sys/stat.h`, `sys/syscall.h`, `dirent.h`, `dlfcn.h`;
иначе runtime не компилируется. `stddef.h`, `stdint.h`, `stdarg.h`,
`stdbool.h` и `limits.h` берутся у компилятора: свой каталог не
создаётся, а внутренний include выбранного `cc` определяется один
раз через `-print-file-name=include` (CMake - `execute_process`,
драйвер - `RunProcess`); наша копия этих заголовков только
расходилась бы с типизацией бэкенда.

Библиотека собирается CMake-целью в `libgs_c.a` и `crt0.o`
рядом со сборкой компилятора; путь к ним знает компилятор так же,
как путь к stdlib (переменная CMake и поиск рядом с бинарником).

### 5.2 crt0 и запуск

- `_start` на ассемблере: разбирает начальный стек
  (`argc`, `argv`, `envp`, auxv), выравнивает стек, инициализирует
  TLS главного потока, заполняет `environ`, вызывает `main`.
- Генерируемый `main` сохраняется как есть
  (`src/codegen_emit.h:1142-1145`); язык не меняется.
- Нормальный выход: `main` возвращает 0, crt0 вызывает `exit`, который
  сбрасывает все потоки (`fflush(NULL)`) и завершает через
  `exit_group`. Так сохраняется буферизованный вывод C-приложений.
- `gs_end` (пути abort и `gs_exit`) вызывает `fflush(NULL)` и `_Exit`
  (`exit_group` без сброса), как сейчас.
- `atexit` в v1 нет; деструкторы и финализаторы не нужны.
- CRT и `-nostartfiles`: свои; `Scrt1.o`/`crt1.o` не используются.
- Линковка: `crt0.o`, объект программы, runtime-объект, `libgs_c.a`,
  при необходимости хелперы; порядок и `--start-group` фиксирует
  сборщик.

### 5.3 TLS и потоки

- Модель TLS - local-exec: компилятор выдаёт `R_X86_64_TPOFF32`,
  `__tls_get_addr` не нужен. Это уже так в runtime-объекте
  (43 релокации TPOFF32).
- crt0 находит `PT_TLS` через `__ehdr_start`, копирует `.tdata`,
  зануляет `.tbss`, размещает TCB и вызывает
  `arch_prctl(ARCH_SET_FS)`.
- TCB: `self` по `fs:0`, границы стека, указатель на TLS-блок,
  futex-слово для join. `pthread_self` читает `fs:0`.
- Границы нативного стека главного потока для `pthread_getattr_np`:
  crt0 запоминает начальный `rsp` как верх, низ -
  `rsp - min(RLIMIT_STACK, 8 MiB)`; `getrlimit` входит в v1,
  `/proc/self/maps` не требуется. Принятый компромисс: падение в
  mmap-регионе ниже стека в этом окне может быть названо
  переполнением нативного стека.
- `clone` вызывается из asm-обёртки `__gs_thread_start` (`thread_start.S`): сырой syscall
  возвращается и в родителе, и в ребёнке в одной точке, поэтому
  C-функцию потока из `pthread_create` напрямую не вызвать. Обёртка
  вызывает `fn(arg)` в ребёнке и завершает поток syscall 60 (`exit`),
  а не 231 (`exit_group`).
- `pthread_create`: `clone` с
  `CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD|CLONE_SYSVSEM|CLONE_SETTLS|CLONE_CHILD_CLEARTID`,
  стек 8 MiB плюс guard-страница, копия исходного образа `.tdata`
  (а не живого блока родителя), TCB с `self`, `stack_lo/stack_hi`,
  полем результата и `ctid`; `ctid` содержит tid всё время жизни
  потока (`CLONE_CHILD_SETTID` при старте, `CLONE_CHILD_CLEARTID`
  при выходе), `join` ждёт, пока `ctid != 0`, и берёт результат из
  `TCB->result`.
- Отсоединённые потоки: runtime всегда просит
  `PTHREAD_CREATE_DETACHED` (`runtime_threads.h:269`) и `pthread_join`
  не вызывает, поэтому стек и TLS-блок освобождаются списком
  отложенного освобождения, который разбирается при следующем
  `pthread_create`/`pthread_exit`, либо самоосвобождением перед
  `exit`; `__gs_deferred_total` считает постановки, а
  `__gs_deferred_count` - неразобранные записи, поэтому тест ждёт
  кумулятивного значения и не флейкует.
  `pthread_join`/`pthread_detach` реализуются для API, но
  runtime их не использует.
- Синхронизация: мьютексы и условные переменные на futex,
  `pthread_join/detach`, атрибуты, `pthread_once`, ключи TLS,
  `pthread_getattr_np` и `pthread_condattr_setclock` как расширения,
  которые использует runtime.
- `errno` - TLS-переменная, `__errno_location` экспортируется.

### 5.4 Сигналы

- `sigaction` всегда ставит `SA_RESTORER` (`0x04000000`; glibc этого
  макроса не объявляет) и свой трамплин
  (`mov $15,%rax; syscall`), сохраняет `SA_SIGINFO|SA_ONSTACK`.
- `sigaltstack`, `raise`, `kill`, маски; `SIGSEGV`/`SIGBUS`
  обслуживают runtime-обработчик из `src/runtime/runtime_impl.h:469-513`.
- `setjmp/_setjmp/_longjmp`: сохранение callee-saved регистров,
  `rsp`, `rip`; маска сигналов не сохраняется, как и ожидает runtime.
  `setjmp`/`longjmp` - макросы над `_setjmp`/`_longjmp`, а не
  C-обёртки: обёртка сохранила бы кадр самой себя.

### 5.5 Память

- Свой heap: арены через `gs_os_alloc` (OS-хук), free-list по
  размерам, крупные блоки отдельными участками;
  `malloc/calloc/realloc/free`, выравнивание 16, проверка
  переполнения в `calloc`.
- Потокобезопасность: глобальный мьютекс v1; позже - per-thread
  арены. Runtime аллоцирует из worker-потоков, это обязательное
  требование.
- `mmap/munmap/mprotect/madvise` - syscall-обёртки; регионы data stack
  остаются как сейчас (2 GiB + 1 MiB gap, `MAP_NORESERVE`);
  `--stack-reserve` переопределяет usable, а gap и budget задаются
  через `-D`/`--include` в TU программы.
- `memcpy/memset/memmove/memcmp/memchr` и строковые функции - свои;
  компилятор не должен превращать их в рекурсивные вызовы
  (`-ffreestanding -fno-builtin`).

### 5.6 stdio и форматирование

- `FILE` - непрозрачная структура `libgs_c`: fd, флаги, буфер,
  блокировка; `stdin/stdout/stderr`.
- Набор: `fopen/fdopen/fclose/fread/fwrite/fflush/ferror/fputc/fputs/
fprintf/printf/snprintf/vsnprintf/vfprintf/setvbuf/flockfile/
funlockfile/getc_unlocked`, режимы `r/w/a/+` и необязательный `b`
(`rb`, `wb`, `ab`; на Linux ничего не меняет, runtime открывает
файлы именно так), `_IONBF`.
- `flockfile` рекурсивен (владелец и счётчик захватов), иначе
  `fwrite` под уже взятым замком того же потока зависнет.
- Движок `printf` поддерживает `%d %i %u %x %X %o %c %s %p %f %e %g`
  с флагами, шириной и точностью; `%n` не поддерживается.
  Модификаторы длины `l`, `ll`, `z` и `*` для ширины и точности
  входят в v1: их использует runtime (`%lld/%llu` в
  `src/runtime/runtime_impl.h:124,137,142,154,161`, `%ld` в
  `runtime_threads.h:70`, `%.*s` в `runtime_os.h:608`).
  `snprintf(NULL,0,...)` обязан работать: его использует runtime
  (`src/runtime/runtime_impl.h:75`).
- Собственный runtime-форматтер (`gs_fmt_*`) остаётся для `print`;
  форматтер libgs_c нужен для диагностики и stdio.
- Дробные `%f/%e/%g` - базовая точность: до 18 знаков после
  точки, `%g` не удаляет хвостовые нули, половина округляется
  от нуля (round-half-away-from-zero); `inf`/`nan` печатаются
  с знаком и шириной, как в glibc. `%.0f` округляет, но не
  печатает точку. Расширенная точность - за пределами S3.

### 5.7 Файлы, каталоги, время, окружение

- Файлы: `open/openat/close/read/write/lseek/fstat/stat/lstat/mkdir/
unlink/rename/rmdir/fsync/fchmod/fcntl/readlink`, `O_*`,
  `struct stat` в ядровом layout x86-64.
- Каталоги: `opendir/readdir/closedir` через `getdents64`,
  `struct dirent` в ядровом layout; `qsort` свой.
- Время: `clock_gettime` (`CLOCK_REALTIME/MONOTONIC`), `nanosleep`,
  `time`; vDSO не обязателен, v1 - syscall.
- Окружение и процесс: `environ`, `getenv`, `getpid/getppid`,
  `sysconf(_SC_PAGESIZE,_SC_NPROCESSORS_ONLN)` через auxv/syscall,
  `sched_yield`, `getentropy` через `getrandom`,
  `getrlimit(RLIMIT_STACK)`, `rand/srand`.
- Контракт ошибок: обёртка при `r < 0` пишет `errno = -r` и
  возвращает `-1` (`mmap` - `MAP_FAILED`); успех `errno` не трогает;
  `readdir` не меняет `errno` в конце каталога. Runtime сравнивает
  `p == MAP_FAILED` и проверяет `EEXIST`/`EINTR`, поэтому сырой
  `-errno` из обёртки сломал бы деградацию резерва.
  `struct stat` - ядровый layout x86-64: 144 байта, `st_size` на
  смещении 48.
- `dlfcn.h`: заглушки `dlopen/dlsym/dlerror`, возвращающие ошибку;
  dynamic externs в freestanding не поддерживаются и тесты
  пропускаются.

### 5.8 Математика

- Ядро сразу: `fabs/fabsf`, `copysign`, `floor/ceil/trunc/round`,
  `fmod/fmodf`, `sqrt/sqrtf`, `fma/fmaf`, `frexp/ldexp`,
  `isinf/isnan`. `sqrt/sqrtf` - встроенные `sqrtsd`/`sqrtss`;
  `floor/ceil/trunc/round` берут целую часть из экспоненты и битов
  дробной части, а не из приведения к `long long`, поэтому верны
  для |x| >= 2^63, `inf`, `NaN` и сохраняют знак `-0`.
  `fma/fmaf` пока считаются как `x*y+z`, без слияния (слитная
  форма - за пределами S3).
- Полный набор, который нужен `runtime_ext.h` (`sin/cos/tan/asin/
acos/atan/atan2/exp/log/log2/log10/pow/hypot/cbrt/exp2/expm1/log1p/
sinh/cosh/tanh` и f32-варианты), - вендоренное подмножество musl
  1.2.5 в `src/libgs_c/math/musl/` (71 .c файл musl и 8 заголовков
  данных, плюс адаптированный `libm.h` и шим `features.h`; см.
  `docs/design/freestanding_libgs_c_s3_remainder.md`). Это исходники,
  которые мы поставляем как часть своей библиотеки, а не системная
  зависимость. Провенанс зафиксирован в `third_party/musl/`
  (COPYRIGHT - MIT-текст musl, NOTICE - уведомления Sun и Arm,
  README - версия, sha256 и адаптации): 31 .c файл несет уведомление
  Sun Microsystems (тригонометрия и обратные к ней, их ядра,
  `__rem_pio2*`, `cbrt`, `expm1`, `log1p`, `log10`), 18 - уведомление
  Arm Limited (exp/exp2, log/log2, pow и их данные), остальные 22 -
  чистый MIT (гиперболические, `hypot`, `__expo2*`, `__math_*`,
  `scalbn*`); 8 заголовков данных несут уведомление Arm. Релиз
  кладёт COPYRIGHT и NOTICE в `licenses/musl/`.
- Компиляция `-ffp-contract=off` для воспроизводимости.

### 5.9 Совместимость с runtime goose

- Runtime-объект собирается теми же freestanding-флагами и с нашими
  заголовками (`-nostdinc`, `-isystem <gcc-internal-include>`,
  `-isystem src/libgs_c/include`); новых макросов в runtime не вводим.
- `GS_NEED_THREADS` остаётся 1: TLS и pthread реализуются сразу,
  чтобы поведение runtime не расходилось с hosted.
- Dynamic externs и `--shared` запрещаются на уровне драйвера
  (`src/build.h`/`src/main.cpp`), а не в runtime;
  `dlopen/dlsym/dlerror` в libgs_c - заглушки с ошибкой; драйвер
  после кодогенерации проверяет `CodeGen::DlLibs()` и отказывает
  профилю, если список непуст.
  GNU-расширения pthread (`getattr_np`, `condattr_setclock`)
  реализуются в libgs_c, правки runtime в v1 не нужны.
- Единый TU runtime и мёртвый код: включаем
  `-ffunction-sections -Wl,--gc-sections`; это же снимает
  необходимость реализовывать неиспользуемые `dlopen/qsort/opendir`
  в первых этапах.
- Кэш runtime-объекта получает профиль в ключ
  (`src/build.h:191-221`): `RuntimeVersion`, toolchain id, `debug`
  или `release`, признак профиля и хеш `libgs_c.a` вместе со всеми
  заголовками `src/libgs_c/include`, чтобы правка заголовка
  не переиспользовала устаревший объект.

### 5.10 Профиль сборки

- Новый флаг `--freestanding` в `BuildOptions` (`src/build.h:15-22`)
  и CLI; допустим только с native C на Linux x86-64.
- Компиляция программы, runtime и libgs_c:
  `-ffreestanding -fno-builtin -fno-stack-protector
-U_FORTIFY_SOURCE -fno-pic -fno-pie -fno-asynchronous-unwind-tables
-fno-unwind-tables -fcf-protection=none -fno-ident
-ftls-model=local-exec -ffunction-sections -fdata-sections
-ffp-contract=off`.
- Заголовки: `-nostdinc`; внутренний include каталог выбранного
  `cc` (`-print-file-name=include`) остаётся первым, POSIX-заголовки
  идут только из `src/libgs_c/include`. Один запечённый каталог не
  годится: gcc с каталогом clang не собирает, clang с каталогом
  gcc собирает, поэтому путь берётся у того компилятора, которым
  собирают.
- Линковка: `-nostdlib -nostartfiles -static -no-pie
-Wl,-e,_start -Wl,--build-id=none -Wl,--gc-sections`.
- libgcc не подключается. Хелперы, которые компилятор просит,
  реализуются в libgs_c: при `-O0` gcc не встраивает
  `__builtin_popcountll` и ссылается на `__popcountdi2`
  (`__popcountsi2` для 32-битного), поэтому эти символы входят в
  библиотеку и проверяются сборкой debug-профиля.
- Доставка: `libgs_c.a`, `crt0.o` и `src/libgs_c/include` кладутся рядом
  с компилятором в дереве сборки; компилятор ищет их как stdlib, плюс
  `GOOSE_LIBC_PATH`. В релизный архив они попадают через
  `scripts/package_release.py`; отдельного `install()` в CMake пока
  нет, его добавление - часть задачи.
- `--shared`, JIT, dynamic externs и native-пакеты, собранные
  против чужой libc, в профиле запрещены с понятной диагностикой.

## 6. POSIX-поверхность v1

Покрываем в v1:

| Группа | Символы |
|---|---|
| Память | `malloc calloc realloc free`, `memcpy memmove memset memcmp memchr` |
| Строки | `strlen strcmp strncmp strcpy strncpy strcat strchr strrchr strstr strdup strerror` |
| stdio | `fopen fdopen fclose fread fwrite fflush ferror fputc fputs fprintf printf snprintf vsnprintf setvbuf flockfile funlockfile getc_unlocked` |
| Файлы | `open openat close read write lseek fstat stat lstat mkdir unlink rename rmdir fsync fchmod fcntl readlink` |
| Каталоги | `opendir readdir closedir qsort` |
| Системные вызовы | `syscall`, `sys/syscall.h`, номера `SYS_*` x86-64, как минимум `SYS_sched_getaffinity`, `pause` |
| Время | `clock_gettime nanosleep time` |
| Сигналы | `sigaction sigaltstack raise kill sigemptyset sigaddset sigprocmask`, `sigset_t`, `SA_RESTORER` |
| Потоки | `pthread_create join detach self equal exit attr_* getattr_np mutex_* cond_* condattr_setclock once key_*`, `__gs_deferred_total/count/drain` |
| Выход | `exit _Exit _exit` |
| Процесс и окружение | `getpid getppid getenv environ sysconf sched_yield getentropy getrlimit rand srand` |
| Ошибки | `errno`, `__errno_location`, `E*` |
| Математика | ядро из 5.8, `__popcountdi2`/`__popcountsi2`; transcendental - musl-слой `math/musl` (остаток S3) |

Откладываем после S7: `locale`, полную реализацию `dlopen` (в v1 только
заглушки с ошибкой), `aio`, полную буферизацию сверх нужного, `%n` с
позиционными модификаторами сверх `%n/%hn/%hhn/%ln`. Сокеты и
мультиплексирование, процессы (`fork/exec/wait`, `system/popen`),
терминал (`termios`, `isatty`), семафоры, rwlocks/barriers и `atexit`
реализованы в S7 (`freestanding_libgs_c_s7_posix.md`).
`getc_unlocked` реализуется своим макросом или функцией; glibc-макрос
и `__uflow` не копируются.

## 7. Тестовые приложения и приёмка

### 7.1 Приложения

- `test/freestanding/posix_selftest.c` - сводное C-приложение на
  таблицу 6 (114 символов): память, строки, stdio, файлы, каталоги,
  qsort, время, процесс, syscalls, сигналы, потоки и синхронизация, без
  математики. Каждая проверка печатает `ok <группа>: <символ>` или
  `FAIL <группа>: <символ>`; код выхода 1 при любом провале. `check.py`
  запускает его в chroot и сверяет набор ok-строк с `POSIX_SYMBOLS`.
  Покрытие по секциям дополняют фикстуры `t_*.c` (память, файлы, stdio,
  printf, каталоги, время, сигналы, потоки, синхронизация, атрибуты
  стека, математика).
- `test/freestanding/t_app_io.goose` - goose-приложение: память,
  строки, файловый ввод-вывод. Собирается
  `goose build --freestanding test/freestanding/t_app_io.goose`.
- `test/freestanding/t_app_threads.goose` - goose-приложение: потоки
  языка, очереди, обмен данными. Проверяет связку компилятор +
  runtime + libgs_c и TLS worker-потоков.
- `test/freestanding/t_app_math.goose` - goose-приложение: математика
  runtime (`stdlib/math.goose`) на musl-слое, без системной libc.
- `test/freestanding/check.py` - сборка всех приложений и C-фикстур,
  проверки артефактов, запуск в изоляции, сверка вывода.

### 7.2 Проверки артефакта

```
file prog                         # ELF 64-bit, statically linked
readelf -l prog | grep INTERP     # пусто
readelf -d prog | grep NEEDED     # пусто
ldd prog                          # not a dynamic executable
nm -D prog                        # пусто
nm -u prog                        # пусто
readelf -SW prog | grep -E '.plt|.rela.plt'  # пусто
nm -g --defined-only prog | awk '{print $3}' | sort -u > got.txt
# got.txt минус libgs_c.sym, символы gs_*, _start, main, *_g
# и линкерные __bss_start/_edata/_end: остаток пуст
nm prog | grep -E '__libc_start_main|_dl_|__tls_get_addr|GLIBC_'  # пусто
readelf -h prog | grep 'Type:'       # EXEC, не DYN
goose build --freestanding --dry-run x.goose | grep -c -- '-nostdlib'  # 1
```

`ldd` на статическом бинарнике пишет "not a dynamic executable" в
stderr и возвращает 1; `nm -D` пишет "no symbols" и возвращает 0.
`check.py` обязан учитывать это, иначе даст ложный FAIL.
`libgs_c.sym` - нормализованный манифест архива; `start.c` входит
в `libgs_c.a`, поэтому `__gs_start_c` и `environ` в манифесте есть:
`nm -g --defined-only libgs_c.a | awk 'NF==3 && $2 ~ /^[A-Za-z]$/ {print $3}' | sort -u`,
генерируемый при его сборке. Проверка - разность множеств, а не
`diff`: в бинарнике есть `_start`, `main`, `gs_*` и локальные статики.

### 7.3 Герметичный запуск

- `unshare -r -m -p -f` + tmpfs + chroot, в корне только бинарник;
  fallback - `chroot` через sudo на CI.
- `strace -f -e trace=openat,execve` разбирается по PID: после
  `execve("/prog")` ни один успешный `openat` этого PID с путём
  `^/(lib|usr/lib)` недопустим. Открытия самого `chroot` до `execve`
  не считаются.
- Отказ резервирования проверяется на фикстуре с локальным массивом
  80 KB: `--stack-reserve 64K` даёт код 1 и строку
  `"data stack overflow ... past the 64 KB reserved for it"`;
  default 2G под `ulimit -v 256M` даёт код 0 (резерв дробится,
  паники нет). `--stack-reserve 300T` отвергается CLI (предел 2^48,
  256 TB), а `GS_STACK_RESERVE > 2^48` даёт `#error` в
  `src/runtime/runtime.h:138-140`.
- В корне chroot нет `/proc` и `/dev`; `check.py` либо bind-mount-ит
  `/proc` (ro) и `/dev/urandom`, либо тесты явно не используют
  `resource_dir` и random, иначе будет тихая деградация.

### 7.4 CI

- Новая Linux-only job `freestanding`: сборка libgs_c, обоих
  приложений, проверки 7.2/7.3; падение job - блокер.
- В `test/run_tests.py:1528` в tuple исключений добавить
  `"freestanding"`: сейчас там только `errors`, `errors_tc`,
  `goose_in_goose`, `lsp`, и `app.goose` иначе попадёт в
  hosted-прогон и упадёт на отсутствии `test/expected/app.out`.
  `app.goose` проверяется только этим job'ом и печатает
  детерминированный результат без гонок вывода потоков.
- Hosted-матрица (ubuntu/macos/windows, ASan/UBSan) не меняется.
- JIT, dylib и resource-path тесты в freestanding-профиле
  пропускаются явно, а не падают.

## 8. Этапы

| Этап | Содержание | Приёмка | Статус |
|---|---|---|---|
| S1 | Профиль, crt0/TLS главного потока, syscall-слой, память, строки, errno, минимальные stdio и файлы; компиляция (не линковка) runtime против заголовков libgs_c | C-smoke без libc, ELF-проверки, запуск в chroot | выполнено |
| S2 | Сигналы, mmap/guard, pthread и TLS worker-потоков, синхронизация, `clock_gettime`, `sysconf`, каталоги, qsort, dl-заглушки; runtime собирается и линкуется | `app.goose` с памятью, вводом-выводом и потоками в chroot | выполнено |
| S3 | `nanosleep/time`, `getpid/getppid`, `getenv`, `getentropy`, `getrlimit`, `rand/srand`, `sched_yield`, ядро математики, фикстуры по секциям раздела 6, сводный `posix_selftest`, CI-job, документация; transcendental-математика - отдельным планом остатка S3 | три goose-приложения, `posix_selftest` и все `t_*` проходят 7.2/7.3 в CI (`freestanding` job) | выполнено |
| S4 | ARM/aarch64: цель как данные в профиле, `--target`, aarch64-linux с полной приёмкой под qemu, per-target baseline; bare-скелет `aarch64-none` | `check.py --target aarch64-linux` - 134 PASS, `check.py --target aarch64-none` - 6 PASS, CI-job `freestanding-aarch64` | aarch64-linux и bare-скелет выполнены (2026-11-29); macOS/Windows-слои не начаты, отдельные планы |
| S5 | 32-битный RISC-V: цель `riscv32-none`, `math/sqrt_soft.c`, фикстура `t_bare32` под `qemu-system-riscv32` | `check.py --target riscv32-none` - 7 PASS | выполнен и заморожен (2026-11-30): цель остаётся в таблице, по умолчанию не собирается, явная сборка работает |
| S6 | ESP32 Xtensa LX6: цель `esp32-none`, call0, карта IROM/DROM/DRAM, `esp_app_desc_t`, GPIO2 blink, IDF bootloader + esptool | статический гейт `esp32-none` - 6 PASS; на плате: bootloader грузит образ, UART `ok bare32`, LED мигает | выполнен (2026-11-30); CI без Xtensa toolchain, аппаратная проверка ручная |
| S7 | POSIX-хвост на x86-64/aarch64: сокеты, poll/select, `getaddrinfo`, процессы, termios, sem/rwlock/barrier, atexit, `%n` | `check.py` x86/aarch64 по 135 PASS с расширенными `posix_selftest` (237 ok-строк) | выполнен (2026-12-07) |
| S8 | Windows-слой `x86_64-windows`: PE/COFF console, mingw-w64 кросс, direct DLL linking kernel32+ws2_32, fd-таблица, net.c трансляция границ + WSAPoll sockets-only + ленивый WSAStartup, env/dirs/stat, sem SRW+CV (named CreateSemaphoreW), rwlock SRW, barrier CV, atexit через syscalls.c, emutls-провайдер, TEB self gs:[0x30], chkstk в crt0, argv-парсер, стек 2 МиБ по умолчанию (`--stack`) | `check.py --target x86_64-windows` 10 фикстур PASS под Wine; interop-контроль на реальном Windows 10.0.26200 (9/9 t_* совпадают с Wine); Linux-гейты не изменены (x86 135, aarch64-linux 135, aarch64-none 6) | выполнен (2026-12-10) |

Заявленный пользователем рубеж (приложение с памятью, вводом-выводом
и потоками без системных библиотек) достигается в S2; приёмка
POSIX-поверхности v1 идёт в S3 через `posix_selftest`, фикстуры и
`check.py`; transcendental-математика закрыта остатком S3
(`docs/design/freestanding_libgs_c_s3_remainder.md`).

## 9. Риски и меры

| Риск | Мера |
|---|---|
| TLS/local-exec: без FS и копии PT_TLS первое обращение падает | Ранний пробный crt0 на C до всей библиотеки; проверка `arch_prctl` и TLS-переменной |
| Сигналы: без `SA_RESTORER` возврат из обработчика ломается | Отдельный тест `raise` + возврат; сверка с hosted |
| stdio/формат: расхождения в тексте диагностики | Сверка `snprintf`/`fprintf` с hosted байт-в-байт для целых, строк и символов; для `%f/%e/%g` - допуск, точность объявлена базовой |
| Математика: точность | Вендоренный musl-слой; сверка с long-double эталоном и записанный baseline (`mathcheck.py`) |
| Runtime - один TU, неразрешённые символы | `-ffunction-sections -Wl,--gc-sections`; `nm -u` как тест |
| Runtime использует GNU-расширения (`pthread_getattr_np`) | Реализовать их в libgs_c, не менять runtime без нужды |
| Герметичный запуск в CI | `unshare` с fallback на sudo `chroot`; job только Linux |
| Расползание объёма | Перечень v1 из раздела 6; всё остальное - явно later |
| Соблазн совместимости с glibc | Анти-цель из раздела 3; layout типов - только наш |
| Производительность malloc/stdio | v1 корректность; замеры и оптимизация отдельным этапом |

## 10. Что остаётся исполнителю

- Точная схема аллокатора и размеры арен.
- Политика буферизации `FILE` и потокобезопасность stdio.
- Способ поиска `PT_TLS` (через `__ehdr_start` или минимальный
  linker script) и layout TCB.
- Форма `--freestanding` в CLI и именование ключа кэша runtime.
- Устройство `check.py` и способ изоляции в CI.
- Обновление `docs/command_line.md`, `docs/implementation.md`,
  `docs/testing.md`.

## 11. Источники фактов

- Runtime: `src/runtime/runtime.h`, `runtime_impl.h`, `runtime_os.h`,
  `runtime_threads.h`, `runtime_ext.h`; объект содержит около 90
  внешних символов, TLS 56+8 байт и 41-44 релокации TPOFF32.
- Сборка: `src/build.h:15-22,62-76,155-184,191-221`;
  `src/main.cpp:607-618,1775-1808`; `src/codegen_emit.h:1142-1145`.
- В коде сборки программ `-nostdlib` сегодня есть только у JIT
  (`src/jit.h:55`); ещё он используется при сборке самого TinyCC
  (`cmake/libtcc.cmake:157`). Контракт юнита программы -
  `src/runtime/jit_c.h`.
- Тесты и CI: `test/run_tests.py`, `scripts/toolchain.py`,
  `samples/run_samples.py`, `.github/workflows/ci.yml`.
