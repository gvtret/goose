# S8 Task 4 - Отчёт: stdio, файлы, env, каталоги, stat, pipe/dup2, setjmp

Дата: 2026-12-10. Ветка `freestanding-libc`, коммит `libc: add the windows stdio files and env layer`
(30 файлов, +2120/−55, отчёт в коммите; хэш финализирован после amend'а отчёта,
см. `git log --grep` по теме).

## RED-доказательства

До реализации (команды `run.py --fixture <имя> --target x86_64-windows`):

- `t_stdio`: линковка падает - `undefined reference to fopen/fputs/fputc/fclose/...`
  (stdio-слой в windows-архиве отсутствует).
- `t_file`: `undefined reference to open/write/close/...` (плюс `__imp__errno` -
  это артефакт отсутствия errno-ветки, уходит вместе с дельтой).
- `t_dir`: `undefined reference to open/write/stat/opendir/...` (включая новые
  вызовы windows-ветки unicode-path).
- `t_setjmp`: компиляция падает на `_Static_assert("jmp_buf must be 8 slots")` -
  в `setjmp.h` не было win64-раскладки (в jmp_buf win64 нужно 20 слотов).

База до дельты: `check.py --exe build/goose` = **135 PASS, rc 0**
(подтверждает число из Task 3).

## Подход к ok-строкам `ok windows: unicode path` / `ok windows: setjmp`

Бриф содержал нерешённый вопрос (POSIX_SYMBOLS / FULL_ONLY / EXCLUDED). Разрешён
в пользу существующего механизма Task 2 - `WINDOWS_EXPECTED` в `run.py`
(прецеденты: `t_hello`, `t_mem`):

- Линии печатают фикстуры `t_dir` и `t_setjmp` (не posix_selftest) только под
  `GS_TARGET_WINDOWS`; на Linux печатается прежний набор.
- `run.py`: `WINDOWS_EXPECTED["t_dir"] = "ok windows: unicode path\nok dir\n"`,
  `WINDOWS_EXPECTED["t_setjmp"] = "ok setjmp\nok windows: setjmp\n"`,
  `EXPECTED["t_setjmp"] = "ok setjmp\n"`.
- `check.py`: `t_setjmp` добавлен в `FIXTURES` (покрытие на обоих Linux-таргетах).

Почему НЕ POSIX_SYMBOLS: сравнение ok-линий симметрично (`missing` + `extra`), и
`POSIX_SYMBOLS_WINDOWS = POSIX_SYMBOLS - EXCLUDED` - линия, печатаемая только на
windows, не может попасть ни в POSIX_SYMBOLS (Linux-прогон увидит `missing`),
ни в EXCLUDED (windows-прогон увидит `extra`). Любой вариант с POSIX_SYMBOLS
потребовал бы печатать линию и на Linux. Механизм `WINDOWS_EXPECTED` решает это
без изменения формулы check.py; POSIX_SYMBOLS не тронут, EXCLUDED не тронут.

## Слой

### fd-таблица (os/windows/fd.c, расширение)

- В записи появилось `fdflags` (слово F_GETFD/F_SETFD) рядом с `flags`
  (F_GETFL/F_SETFL, O_* набором open()).
- `gs_win_fd_put(fd, handle, kind, flags)` - полная замена слота для dup2:
  вытесненный HANDLE закрывается после снятия лока (никаких kernel-вызовов под
  spinlock), новая запись всегда с FD_CLOEXEC=0 (POSIX dup2).
- `gs_win_fd_get_fdflags/set_fdflags/set_flags` для fcntl.

### conv (os/windows/conv.c, include/win/win_conv.h)

- `gs_win_utf8_to_utf16` / `gs_win_utf16_to_utf8` - CP_UTF8 в обе стороны;
  UTF-8 -> UTF-16 строгий (MB_ERR_INVALID_CHARS): битый UTF-8 отказывает на
  границе, а не создаёт файл с перекошенным именем (Review Focus 4).
- `gs_win_utf8_path` - конверсия C-строки (NUL едет с ней) для путей.

### errors (os/windows/errors.c)

- `gs_win_error_to_errno(DWORD)` - таблица design 4.4: FILE_NOT_FOUND/PATH/... ->
  ENOENT, ACCESS_DENIED/SHARING/LOCK -> EACCES, ALREADY_EXISTS/DIR_NOT_EMPTY ->
  EEXIST и т.д.; неизвестное -> EIO. WSAGetLastError подключится той же таблицей
  в Task 7 (документировано в шапке).

### file (os/windows/file.c)

- `open`: CreateFileW, маппинг O_RDONLY/W/RDWR -> GENERIC_READ/WRITE,
  O_CREAT/O_EXCL/O_TRUNC -> CREATE_NEW/CREATE_ALWAYS/OPEN_ALWAYS/TRUNCATE_EXISTING;
  share mode полный (READ|WRITE|DELETE) - stdio в selftest читает файл, который
  ещё открыт на запись (setvbuf-пробы). mode от O_CREAT игнорируется (как fchmod).
- `O_APPEND`: позиция переносится в конец при open (не бит доступа
  FILE_APPEND_DATA, чтобы lseek/fseeko продолжали работать); POSIX-правило
  always-append для конкурентных писателей вне S8 - документировано.
- `read`: ERROR_BROKEN_PIPE / ERROR_HANDLE_EOF -> 0 (EOF, не ошибка); count
  клампится в DWORD (LLP64).
- `lseek`: SetFilePointer; `_Static_assert(SEEK_SET==FILE_BEGIN...)`; 64-битный
  результат собирается из (res, high).
- `close`: слот очищается до CloseHandle (инвариант churn Task 3: живая запись
  не должна называть закрываемый HANDLE).
- `pipe`: CreatePipe + SetHandleInformation(HANDLE_FLAG_INHERIT, 0) (design 3.4);
  rollback на неудаче.
- `dup2`: oldfd==newfd -> валидация F_GETFD и возврат newfd; иначе DuplicateHandle
  (DUPLICATE_SAME_ACCESS) + gs_win_fd_put (закрывает вытесненный HANDLE,
  FD_CLOEXEC сброшен).

### env (os/windows/env.c)

- `gs_win_env_init()`: GetEnvironmentStringsW -> наш UTF-8 вектор environ
  (определение `environ` - в core/start.c, см. ниже); несконвертировавшиеся
  записи выбрасываются.
- getenv/setenv/unsetenv портированы из os/linux/env.c (те же семантики:
  overwrite, EINVAL на имени с '=', ограниченная утечка заменённых строк);
  setenv/unsetenv синхронизируют процессное окружение через
  SetEnvironmentVariableW (вектор - источник истины для getenv).

### dir (os/windows/dir.c)

- mkdir/rmdir/unlink/rename: CreateDirectoryW/RemoveDirectoryW/DeleteFileW/
  MoveFileExW(REPLACE_EXISTING); rmdir не-пустого каталога -> EEXIST (ENOTEMPTY
  нет в нашем errno-наборе; POSIX допускает).
- opendir/readdir/closedir: FindFirstFileW("<dir>\*")/FindNextFileW; "." и ".."
  возвращаются, как getdents64 на Linux; d_type = 4 (dir) / 8 (reg); имена
  UTF-16 -> UTF-8 через conv.

### stat (os/windows/stat.c)

- `stat`: CreateFileW(FILE_READ_ATTRIBUTES + FILE_FLAG_BACKUP_SEMANTICS - открывает
  и каталоги) -> GetFileInformationByHandle -> st_size, st_mode
  (S_IFDIR/S_IFREG), st_nlink, st_ino, времена (FILETIME 1601 -> Unix,
  клампятся к 0 до 1970).
- `fstat`: fd -> HANDLE; не-disk хэндлы (консоль, pipe) -> S_IFCHR (S_IFIFO в
  наборе S8 нет, design 3.5).
- `lstat` = stat (symlink-ов в S8 нет; design 3.1; в брифе была формулировка
  "ENOSYS-заглушка" - отклонение к более полезному варианту design, линия всё
  равно excluded).
- `fchmod`: no-op, валидирует fd (design 3.1).
- `fsync`: FlushFileBuffers.
- `fcntl`: F_GETFD/F_SETFD/F_GETFL/F_SETFL на fd-таблице; прочее -> EINVAL.
- `openat`/`readlink`: ENOSYS-заглушки (символы нужны линковке selftest).

### process (os/windows/process.c)

- getpid = GetCurrentProcessId; getppid -> -1/EINVAL (design 3.1);
- sysconf: _SC_PAGESIZE и _SC_NPROCESSORS_ONLN из GetSystemInfo (x64 layout
  воспроизведён в win_base.h); остальное -1;
- sched_yield = SwitchToThread; rand/srand - точный перенос LCG из
  os/linux/process.c (linux-файл сохраняет свой).

### start (core/start.c, windows-ветка) + crt0.S

- crt0.S теперь вызывает `__gs_start_c` (5 аргументов win64: rcx=argc,
  rdx=argv, r8=0, r9=0, auxv=0 на стеке) вместо прямого main; это устраняет
  находку Task 3 (I1: ветка не в lib_sources, GetCurrentThreadStackLimits с
  неверной ABI).
- `__gs_start_c` (windows): gs_win_fd_init_std() -> gs_win_env_init() ->
  GetCurrentThreadStackLimits (правильная ABI: два out-указателя, оффсеты в
  win_base.h) -> exit(main(argc, argv)). Размер главного стека доступен через
  `__gs_main_stack_size()` (internal.h) - потребитель Task 6.

### setjmp (arch/x86_64_windows/setjmp.S, include/setjmp.h)

- jmp_buf win64 = 20 слотов: rbx/rbp/rdi/rsi/r12-r15 (0..7), rsp (8), rip (9),
  xmm6-15 (10..19, movdqu - буфер выровнен как long).
- _setjmp/_longjmp: win64 ABI - буфер в rcx, значение в edx; в _longjmp rip
  читается в rdx до перезаписи rsp; -fno-asynchronous-unwind-tables в флагах
  таргета делает отсутствие .pdata безопасным.
- abi_test.py не пострадал: проба компилируется хостовым gcc (Linux), видит
  SysV-ветку с 8 слотами (assert 8 сохранён).

### Временный __gs_tcb_self (os/windows/emutls.c)

- stdio/file.c требует `__gs_tcb_self` для file_lock. До Task 6 (gs_tcb через
  TEB) возвращается GetCurrentThreadId: уникален среди живых потоков, file_lock
  держится и отпускается внутри одной цепочки вызовов - переработка id не может
  алиасить удержанный лок. Документировано в коде, Task 6 заменяет.

## W-API маппинг (обозначения: W = kernel32, только kernel32, дизайн 4.3)

| POSIX | Реализация | W-API |
|---|---|---|
| open | CreateFileW + флаг-маппинг | CreateFileW |
| read/write | fd-таблица -> HANDLE | ReadFile / WriteFile |
| lseek | 64-битный офсет | SetFilePointer |
| close | слот -> HANDLE | CloseHandle |
| pipe | два fd-слота | CreatePipe + SetHandleInformation |
| dup2 | дубль в таблице | DuplicateHandle (+GetCurrentProcess) |
| opendir/readdir/closedir | поиск "<dir>\*" | FindFirstFileW/FindNextFileW/FindClose |
| mkdir/rmdir/unlink/rename | UTF-16 пути | CreateDirectoryW/RemoveDirectoryW/DeleteFileW/MoveFileExW |
| stat/lstat | через атрибуты хэндла | CreateFileW(READ_ATTRIBUTES+BACKUP_SEMANTICS) + GetFileInformationByHandle + GetFileType |
| fstat | fd -> HANDLE | GetFileType + GetFileInformationByHandle |
| fsync | | FlushFileBuffers |
| fchmod | no-op, валидация fd | - |
| fcntl GETFD/SETFD/GETFL/SETFL | слова fd-таблицы | - |
| openat/readlink | ENOSYS | - |
| getenv/setenv/unsetenv/environ | наш вектор + sync | GetEnvironmentStringsW/FreeEnvironmentStringsW/SetEnvironmentVariableW |
| getpid/getppid | | GetCurrentProcessId (getppid - заглушка) |
| sysconf PAGESIZE/NPROCESSORS | | GetSystemInfo |
| sched_yield | | SwitchToThread |
| rand/srand | чистый C (перенос) | - |
| setjmp/longjmp | asm, win64 callee-saved | - |
| UTF-8<->UTF-16 | | MultiByteToWideChar/WideCharToMultiByte (CP_UTF8) |

## posix_selftest: windows-ветки групп Task 4

- `files`: fchmod - windows-вариант (no-op: проверка rc==0 и типа), openat и
  связка symlink/readlink/lstat целиком под `#if !defined(GS_TARGET_WINDOWS)`
  (линии excluded).
- `process`: getppid/getentropy/getrlimit/fork-группа/execvp/system-popen
  подгвардены; pipe - windows-вариант без fork (design 3.4); dup2 - слот 40
  вместо 300 (таблица 64 записи); getpid/getenv/environ/sysconf/sched_yield/
  srand/rand без изменений.
- Остальные группы - зоны Tasks 5-7/8.

## Фикстуры

- `t_dir.c`: windows-ветка - кириллический round trip
  `t_dir-привет.tmp` -> open/write/close/stat/opendir+readdir (сравнение d_name
  байт в байт) -> rename в `t_dir-тест.tmp` -> stat -> unlink; печатает
  `ok windows: unicode path`.
- `t_setjmp.c` (новая): возвраты 0/9/longjmp(env,0)->1, longjmp из вложенного
  вызова, callee-saved маркеры через register-переменные (windows: rbx/rdi/rsi/
  r12-r15 + xmm6-15; SysV: rbx/r12-r15 - наш 8-слотовый jmp_buf не хранит
  SysV-nonvolatile xmm8-15, маркеры только GP; aarch64: x20-x23 + d8-d11).
  rbp не проверяется register-переменной: gcc запрещает `__asm__("rbp")`
  ("bp cannot be used in asm here") - лок сохраняется setjmp.S, но не
  наблюдаем. Печатает `ok setjmp` (+`ok windows: setjmp` на windows).

## Гейты (последовательно, финальное дерево)

- `cmake --build build -j8`: rc 0, предупреждений 0 (grep warning - пусто).
- `check.py --exe build/goose`: **135 PASS**, rc 0.
- `check.py --target aarch64-linux`: **135 PASS**, rc 0.
- `check.py --target aarch64-none`: **6 PASS**, rc 0.
- `check.py --target x86_64-windows`: **PASS**, rc 0 (3 PASS-строки: emutls-архив,
  t_hello PE32+ console, acceptance).
- `run.py --fixture posix_selftest --target x86_64-windows --compile-only`: PASS.
- Wine-фикстуры PASS: `t_hello` (`ok windows: hello`), `t_mem` (`ok mem` +
  `ok windows: fd churn`), `t_stdio` (`ok stdio`), `t_file` (`ok file`),
  `t_dir` (`ok windows: unicode path` + `ok dir`), `t_setjmp` (`ok setjmp` +
  `ok windows: setjmp`).
- `targets_test.py`: PASS (все утверждения, включая lib_sources/переменные).
- `scripts/gen_targets.py --check`: rc 0 (сгенерированные файлы совпадают с JSON).
- `libc_discover_test.py`: PASS (cross-архив держит stage-лист как flat-члены,
  e_machine 0xb7; crt0.o/манифест собраны).
- `harness_target_test.py`: PASS.
- `git diff --check`: пусто.

Примечания к гейтам:
- Счётчики 135/135 не изменились относительно базы (замерено до и после дельты:
  `check.py --exe build/goose` до правок = 135 PASS, после = 135 PASS): x86-хост-гейт
  не расширился новым PASS-строком от добавления t_setjmp в FIXTURES. Покрытие
  t_setjmp на Linux доказано явными прогонами: `run.py --fixture t_setjmp` =
  PASS и `run.py --fixture t_setjmp --target aarch64-linux` = PASS.
- Setjmp SysV-вариант фикстуры на Linux: PASS (GP-маркеры); windows: PASS
  (GP+XMM маркеры).
- Фикстура t_setjmp при первой сборке поймала реальный дефект - переполнение
  jmp_buf на 80 байт (см. ниже), проявилось как порча стека и не-выход процесса
  (timeout -> FAIL). После исправления - PASS.

## Ошибки, найденные в ходе реализации (не из RED, минус-даже)

1. **jmp_buf переполнение (критично, поймано фикстурой).** Первая раскладка jmp_buf
   подчинялась формуле "20 слотов по 8 байт": GP 10 + rsp + rip + xmm 10 = 20. Но
   xmm регистр - 128 бит: `movdqu` писал 10x16=160 байт в хвост из 80 - 80 байт за
   границу буфера, порча стека, process hang. Правильно: 30 слотов (xmm занимает
   два слота - 240 байт). setjmp.S-оффсеты были верными, починен только setjmp.h.
   Компилятор не заметил (доступ по оффсетам от указателя), фикстура - да.
2. **LLP64 `long` в jmp_buf.** `typedef long jmp_buf[20]` на Windows = 4-байтовый
   элемент (80 байт). Исправлено на `long long` (8 байт на LLP64 и LP64).
3. **mingw sysroot stddef.h переопределял errno.** Включение <errno.h> (наш), затем
   <stddef.h> (мигвовский sysroot): тот объявляет `#define errno (*_errno())`
   (dllimport), ссылка на `__imp__errno` не разрешается freestanding-линковкой -
   undefined reference в t_file. Глушилстановка `_CRT_ERRNO_DEFINED` в нашем
   errno.h (Baby ivали: это тот самый маркер, по которому mingw headers сами себя
   глушат). Это сняло и RED-появление `__imp__errno` в красной фазе.
4. **COFF-ассемблер не принимает ELF-псевдоопы.** `.type`/`.size` вне .def/.endef -
   warning + junk (`_setjmp`), `.note.GNU-stack` - junk (тире в имени секции).
   Убраны из setjmp.S (для COFF они не несут смысла; unwind-таблицы в S8
   отсутствуют по флагам таргета).
5. **check_pe substring-фильтр (M4) слomан ростом поверхности.** Дельта добавила
   archive-символы (stdio/env/fd/start), и mingw ld оставил stale U-записи для
   всех них; substring-список не масштабируется. Реализован символ-aware фильтр
   по TODO M4: имя разрешено, если (а) определено в libgs_c.a (у stale-записей
   есть определение), (б) линкер-маркер (___crt_*, __bss_*, __end__, .text),
   (в) `_pei386_runtime_relocator`. Слабый набор остался тестируемым: мутант
   с вырезанным символом обязателен к FAIL.

## Отклонения

1. `ok windows: *` - механизм `run.py:WINDOWS_EXPECTED` вместо мета-вопроса
   брифа про POSIX_SYMBOLS (обоснование в разделе выше; POSIX_SYMBOLS/
   EXCLUDED/FULL_ONLY не тронуты).2. `lstat` = stat (design 3.1), а не ENOSYS-заглушка из брифа; линия excluded,
   различие не наблюдаемо.
3. `t_setjmp` добавлен в check.py FIXTURES - счётчик PASS гейтов x86/aarch64
   остался 135 (см. гейты: t_setjmp гоняется explicit-гейтом run.py и на
   windows-таргете; FIXTURES влияет только на target-specific прогоны).
4. sysconf реализует 2 имени через GetSystemInfo (design упоминал
   GetActiveProcessorCount - оба валидны, GetSystemInfo даёт оба значения одним
   вызовом).
5. Windows setjmp сохраняет rsp/rip SysV-подобно (возврат в кадр setjmp), xmm -
   movdqu; `.note.GNU-stack` секция убрана (COFF её не принимает).
6. env.c требует определение `environ`: core/start.c теперь в windows
   lib_sources (его безусловные определения), определение оставлено там (не в
   env.c), чтобы Linux-раскладка не менялась.
7. errno.h получил `_CRT_ERRNO_DEFINED` (пункт 3 выше) - публичный заголовок
   расширен guard-ом, значение errno не меняются.
8. dup2-слот фикстуры selftest на windows - 40 вместо 300 (fd-таблица 64
   записи).
9. `gs_os_*`-слой хуков для stdio не вводился: `stdio/file.c` не изменён вовсе -
   windows-слой (os/windows/file.c) предоставляет те же публичные символы
   open/close/read/write/lseek через fd-таблицу, симметрично os/linux/file.c
   (сисколлы). Намерение брифа ("LINUX branch untouched, windows branch via fd
   table") выполнено без новой абстракции: per-target os-файл с публичными
   символами - устоявшийся паттерн кодовой базы (fd.c/mman.c/syscalls.c).

## Ограничения

- posix_selftest на windows не запускается (только --compile-only) - полный
  windows-прогон самотеста - гейт Task 8.
- t_time - Task 5; сокеты/потоки - Tasks 6-7.
- O_APPEND - позиция на open; always-append против конкурентных писателей не
  гарантируется (вне S8).
- rename между томами не поддерживается (MoveFileExW без COPY) - EINVAL/EIO.
- Wine-флейки свежих префиксов - окружение, не дельта.

## Fix round 1 (2026-12-10)

Закрыты все находки ревью: I1-I3 и m1-m11 (без m9 - отклонение задокументировано,
и m12 - осознанное ограничение). Один коммит
`libc: fix the windows env lookup and readdir truncation`; план обновлён
(Task 4: Files/шаг 7 - check_pe и long-name тест; Task 8: шаг 3 - windows-этап
гоняет t_stdio/t_file/t_dir/t_setjmp).

### I1: check_pe снова проверяет неопределённые символы

Правка `test/freestanding/check.py`:

- `nm -u` PE-образа печатает **два** поля (`U .text`), имя - последнее:
  `if len(fields) < 2: continue; name = fields[-1]` (старый `len < 3` +
  `fields[2]` отбрасывал все строки - гейт был слеп).
- Префиксное `startswith("___")` заменено на явный список маркеров
  (`___crt_`, `___tls_`, `___RUNTIME_`, `___chkstk_ms`), остальное -
  `__bss_*`, `.text`, `__end__`, `_pei386_runtime_relocator` и символы архива.
- Проход архива читает `nm --defined-only` **без `-g`**: mingw в
  финальном образе оставляет видимыми перекрёстные ссылки
  `-ffunction-sections`-объектов, включая ссылки на static-функции
  (`U gs_env_name_eq` при статическом определении в env.c.o) - набор
  «должен быть определён» обязан нести и локальные символы. Это
  всплыло на гейте (см. ниже) и не совпадает с рекомендацией ревью
  буквально - отклонение зафиксировано здесь.

Мутационное доказательство (проба `m4probe.py`: `check.run` патчится только
для `nm -u`, синтетический вывод подаётся в настоящий `check_pe` на реальном
`t_hello.exe`):

```
pre-fix  (a0d4c1c5): ACCEPTED (with-bogus)   <- слепой гейт, RED
                     ACCEPTED (clean)
post-fix:            REJECTED (with-bogus): undefined symbols remain:
                     ACCEPTED (clean)
```

Позитивный контроль: реальный `check_pe` на пяти свежих образах - в составе
гейта `check.py --target x86_64-windows` (rc 0), каждый exe проверен.

### I2: readdir публикует длинное имя усечённым по границе UTF-8

- `dir.c`: старый guard `n < 0` был мёртв (конверсия отвечает 0 при
  нехватке буфера) - запись выходила с пустым `d_name`. Новый
  `fill_name`: конверсия всего имени; при 0 - бисекция по длине
  источника (максимальный префикс, влезающий в 255 байт), отступ на
  единицу назад, если префикс кончается старшим суррогатом. Одно
  UTF-16-условие всегда влезает, запись не бывает пустой. Документировано
  в комментарии.
- `t_dir.c`: тест `long_name` - имя `t_dir-` + 128x U+0430 + `.tmp`
  (266 байт UTF-8, 138 UTF-16-условий). На реальном Windows создаётся
  (NTFS-лимит компонента 255 UTF-16-условий); readdir обязан вернуть
  не пустую запись, префикс имени длиной >= 127, при усечении -
  завершающийся трейл-байтом U+0430 (0xb0). На Wine файл создать нельзя
  (хост ext4 ограничивает компонент 255 байтами) - тест молча проходит
  мимо (документировано в комментарии), truncation-ветку гоняет только
  interop-контроль.
- m10: после rename фикстура дополнительно проверяет readdir нового
  имени (`scan`-хелпер переиспользован).

Interрop-проба `probe_long.exe` (реальный Windows 10, `C:\Users\trgv\s8t4fx`):

```
pre-fix  t_dir.exe : exit 52 (длинное имя создано, запись пустая)  RED
post-fix t_dir.exe : exit 0
post-fix probe_long: open rc=3, full_len=266, empty_records=0,
                     match=1, match_len=254, ok long name probe
```

254 = 127 символов U+0430, конец на границе кодовой точки. Примечание:
`boundary=0` в выводе - дефект формулы самой пробы (она проверяла, что
СЛЕДУЮЩИЙ байт - continuation; после полного трейл-байта идёт лид);
граничность гарантирует условие в матчере (`d_name[len-1] == 0xb0`),
на котором построен match=1. Под Wine `probe_long`: `open rc=-1`,
exit 1 (ожидаемый skip, задокументирован).

### I3 + m1: env

`env.c`: один матчер имени `gs_env_name_eq` (ASCII-fold) для
getenv/setenv/unsetenv; значения сравниваются байт в байт; setenv
заменяет регистронезависимый матч вместо добавления второй записи;
`getenv("")` и `getenv(NULL)` -> NULL; записи блока с ведущим `=`
(`=C:=...`) не попадают в `environ`. Решение задокументировано в
комментарии файла и в заголовке (отступление от os/linux/env.c).

Проба `probe_env.c` (16 проверок; собрана профилем фикстур):

```
pre-fix, Wine              : FAIL env probe (5)  <- регистрозависимые проверки
pre-fix, реальный Windows  : FAIL env probe (10), exit 1:
    FAIL: getenv PATH (initial, real case Path)   <- реестр хранит Path
    FAIL: overwrite=1 replaced, not appended
    FAIL: getenv empty name is NULL               <- отвечала "=C:=..."
    FAIL: no '='-prefixed entries in environ
post-fix, Wine             : ok env probe (16/16), exit 0
post-fix, реальный Windows : ok env probe (16/16), exit 0
```

Первая pre-fix версия пробы (без guard-а NULL) падала page fault-ом на
`strcmp(NULL, ...)` - подтверждает серьёзность I3; финальная версия
пробы guard-ит NULL и на pre-fix даёт чистые FAIL-строки.

### Minors

- m2: комментарий `win_conv.h` для `gs_win_utf16_to_utf8` приведён к
  поведению conv.c (явная длина - без терминатора, терминирует
  вызывающий).
- m3: `fcntl(fd, F_SETFL, ...)` -> -1/EINVAL с комментарием (флаг
  читается при open: O_APPEND двигает позицию один раз; post-open
  изменение молча не сработало бы). `gs_win_fd_set_flags` удалена из
  fd.c и win_base.h (стала мёртвой), вместо неё - объясняющий комментарий.
- m4: fsync не-дискового хэндла -> EINVAL (GetFileType != FILE_TYPE_DISK),
  POSIX-код вместо EBADF от FlushFileBuffers.
- m5: комментарии у open (каталог -> EACCES: нет FILE_FLAG_BACKUP_SEMANTICS)
  и opendir (файл -> EACCES: ENOTDIR в наборе errno нет) в file.c/dir.c.
- m6: лимит 1024 UTF-16-условий назван `GS_WIN_PATH_CHARS` с комментарием
  в dir.c и stat.c (в file.c был).
- m7: `__gs_main_stack_size` -> `unsigned long long` (start.c, internal.h);
  комментарий про LLP64-усечение > 4 ГиБ.
- m8: sysconf с неизвестным именем -> -1/EINVAL (дизайн 3.1); паритет с
  linux снят явно в комментарии.
- m11: `check.py --target x86_64-windows` строит, гоняет под Wine и
  прогоняет check_pe для t_hello, t_stdio, t_file, t_dir, t_setjmp.
- m9/m12: без изменений (отклонения задокументированы ревью).

### Гейты (последовательно, все rc 0)

| Команда | Результат |
|---|---|
| `cmake --build build -j8` | rc 0, без предупреждений |
| `check.py --exe build/goose` | 135 PASS |
| `check.py --target aarch64-linux` | 135 PASS |
| `check.py --target aarch64-none` | 6 PASS |
| `check.py --target x86_64-windows` | 7 PASS: архив, t_hello, t_stdio, t_file, t_dir, t_setjmp (+ check_pe на каждом), acceptance |
| `targets_test.py` | 8 PASS (строк 8, а не 6 - предсуществующее расхождение, отмечено ревью) |
| `gen_targets.py --check` | rc 0 |
| `libc_discover_test.py` | 12 PASS |
| `harness_target_test.py` | 6 PASS |
| `git diff --check` | пусто |

### Замечания

- Пробы и мутационный скрипт лежат вне дерева: `/tmp/opencode/p4fx`
  (`m4probe.py`, `probe_env.c`, `probe_long.c`, `build_probe.py` - сборка
  тем же профилем, что у фикстур). В дерево не попадают.
- Промежуточный сбой гейта windows (U `gs_env_name_eq` на свежесобранном
  t_stdio) - не дефект слоя: гейт честно поймал то, что проход архива
  с `-g` не видел локальных символов. Исправление вошло в правку I1.
