# libgs_c S8: Windows-слой (x86_64-windows)

Дата: 2026-12-08.
Статус: черновик, требуется подтверждение.
Связанные документы: `docs/design/freestanding_libgs_c.md`,
`docs/design/freestanding_libgs_c_s7_posix.md`.

## 1. Цель и почему

S8 добавляет цель `x86_64-windows`: freestanding-ядро `libgs_c` для
Windows x64 (PE/COFF, подсистема console), собираемое кросс-компилятором
mingw-w64 gcc из Linux, без CRT, без mingw-рантайма, с импортом только из
`kernel32.dll` и `ws2_32.dll` через direct DLL linking. Мотивация - goose
на Windows: сгенерированная программа линкуется с `libgs_c` и работает
без установленного тулчейна на целевой машине. Ядро v1 (память, stdio,
файлы, потоки, время) плюс сокеты через Winsock2 - объём зафиксирован
пользователем; `fork/exec` не эмулируются (на Windows их нет), `locale`,
`dlopen`, `aio` остаются вне.

## 2. Цели, не-цели, анти-цели

Цели:
- цель `x86_64-windows` в таблице целей: PE/COFF exe, подсистема
  console, своя точка входа `_start`;
- подсистемы: память (VirtualAlloc), stdio/файлы (W-функции kernel32),
  потоки/TLS/синхронизация (CreateThread, SRWLock, ConditionVariable,
  TlsAlloc), время (QueryPerformanceCounter/GetTickCount64), сокеты
  (ws2_32: WSAStartup, BSD-подобные вызовы, select);
- приёмка: фикстуры и selftest под Wine 10.0 как основной гейт и тот же
  exe через WSL2 interop на настоящем Windows как обязательный контроль
  в отчёте.

Не-цели:
- `fork`/`exec`/`waitpid` на Windows (нет семантики; `CreateProcessW`
  не входит в S8);
- GUI/подсистема windows, широкие символы как публичная поверхность
  (W-функции используются внутри, наружу - UTF-8);
- mingw-CRT, msvcrt.dll, ucrtbase.dll - не импортируются вовсе;
- отладочные форматы (PDB), SEH-раскрутка для наших исключений
  (gs_panic через ExitProcess);
- macOS (S9 и далее).

Анти-цели:
- зависимости от mingw-заголовков: WinAPI-типы и прототипы - свои
  (одна папка `include/win/`), свои GUID/константы;
- динамическая загрузка API через LoadLibrary/GetProcAddress во время
  старта: все импорты - статические записи IAT через direct linking.

## 3. Объём по группам

| Группа | Функции (POSIX-имена) | WinAPI-основа |
|---|---|---|
| Память | `malloc/calloc/realloc/free`, `posix_memalign` | `VirtualAlloc/VirtualFree` (MEM_RESERVE+COMMIT, PAGE_READWRITE); ядро аллокатора из `core/malloc.c` переиспользуется, `gs_os_alloc/gs_os_free` получают windows-реализацию |
| stdio | `printf/fprintf/snprintf/vsnprintf/fputc/fputs/puts`, `fopen/fdopen/fclose/fread/fwrite/fflush/ferror/setvbuf/flockfile/funlockfile` | `GetStdHandle` (STD_INPUT/OUTPUT/ERROR), `CreateFileW/ReadFile/WriteFile/CloseHandle/SetFilePointer`; пути конвертируются UTF-8 -> UTF-16 (`MultiByteToWideChar`) |
| Файлы/каталоги | `open/read/write/lseek/close/fstat? - см. 4`, `mkdir/unlink/rename/rmdir`, `opendir/readdir/closedir` (FindFirstFileW/FindNextFileW) | `CreateFileW` (GENERIC_READ/WRITE, OPEN_EXISTING/CREATE_ALWAYS), `DeleteFileW/MoveFileExW/RemoveDirectoryW/CreateDirectoryW`, `Find*FileW` для каталогов |
| Потоки | `pthread_create/join/detach/self/equal/exit`, `mutex_*`, `cond_*` (condattr_setclock только CLOCK_MONOTONIC), `once`, `key_*`, `attr_*` | `CreateThread` (join = `WaitForSingleObject` + `CloseHandle`), mutex = `SRWLOCK` (Acquire/ReleaseSRWLockExclusive; trylock = TryAcquire), cond = `SleepConditionVariableSRW` + `WakeConditionVariable`/`WakeAllConditionVariable`, `TlsAlloc/TlsGetValue/TlsSetValue` для key_* |
| Синхронизация S7 | `sem_*` (unnamed+named), `pthread_rwlock_*`, `pthread_barrier_*`, `atexit` | sem unnamed = SRW+ConditionVariable counting; named = именованный `CreateSemaphoreW` (objekt kernel, `OpenSemaphoreW` для cross-process); rwlock = SRWLock; barrier = свой счётчик + `SleepConditionVariableSRW`; atexit переиспользует `syscalls.c`-механику (LIFO до FlushProcessBuffers? - stdio flush наш) |
| Время | `clock_gettime(CLOCK_MONOTONIC/CLOCK_REALTIME)`, `nanosleep`, `time` | `QueryPerformanceCounter/Frequency` (monotonic), `GetSystemTimePreciseAsFileTime` (realtime), `Sleep(ms)` для nanosleep |
| Сокеты | `socket/bind/listen/accept/connect/connect/shutdown/getsockname/getpeername/setsockopt/getsockopt/send/recv/sendto/recvfrom`, `poll` (select отложен), `getaddrinfo/freeaddrinfo` (numeric+DNS через ws2_32 `getaddrinfo`), `htons/htonl/ntohs/ntohl`, `inet_pton/inet_ntop` | `ws2_32.dll`: `WSAStartup(MAKEWORD(2,2))`, `WSACleanup`, BSD-имена из ws2_32, `closesocket` вместо close, `WSAGetLastError` -> свои `E*`/`EAI_*` маппинги; WSAStartup - в `gs_net_init` ленивом при первом сокетном вызове |
| Выход | `exit/_exit/abort` | `ExitProcess` (atexit-хендлеры LIFO до него; stdio flush наш) |

### 3.1 Поверхность v1 вне таблицы (решение по каждой группе)

| Группа | Решение | Комментарий |
|---|---|---|
| `getenv/setenv/unsetenv/environ` | Реализуем | `GetEnvironmentStringsW`/`SetEnvironmentVariableW`; `environ` - наш массив, пересобираемый при setenv |
| `getpid` | Реализуем | `GetCurrentProcessId`; `getppid` - заглушка (нет понятия) возвращает -1/EINVAL |
| `sysconf` | Реализуем (частично) | `_SC_PAGESIZE` (GetSystemInfo), `_SC_NPROCESSORS_ONLN` (GetActiveProcessorCount), остальное - EINVAL |
| `sched_yield` | Реализуем | `SwitchToThread` |
| `rand/srand` | Реализуем | перенос `os/linux/process.c` (чистый C) |
| `getentropy` | N/A: символ отсутствует | все источники энтропии вне разрешённых импортов (см. 4.3); самотест не печатает строку на windows-цели |
| сигналы (`sigaction/raise/kill`) | Заглушки с ошибкой | raise -> EINVAL, sigaction -> ENOSYS; тесты signals в windows-наборе отсутствуют |
| `stat/lstat` | Реализуем (частично) | `GetFileInformationByHandle` -> наш `struct stat` (st_size, st_mode только S_IFREG/DIR, времена); lstat = stat (нет symlink в S8), readlink - ENOSYS |
| `fchmod` | Заглушка | возвращает 0 (no-op: Windows-права не POSIX) |
| `fsync` | Реализуем | `FlushFileBuffers` |
| `fcntl` | Частично | только F_GETFD/F_SETFD no-op на нашем fd-таблице; F_GETFL - чтение своих флагов |
| `openat` | Заглушка ENOSYS | dirfd-семантика не входит в S8 |
| `setjmp/longjmp` | Реализуем | `arch/x86_64_windows/setjmp.S`: RBX/RBP/RDI/RSI/R12-R15/XMM6-15 + return address (win64 callee-saved полнее, чем SysV) |

### 3.3 exit/abort/gs_panic
`exit` на Windows: atexit LIFO -> `fflush(NULL)` -> `ExitProcess`
(собственный `os/windows/syscalls.c`, не Linux `syscalls.c`);
`_exit` -> `ExitProcess`; `abort`/`gs_panic` -> `ExitProcess` с кодом.
`atexit`-механика переиспользуется (переезд из `os/linux/syscalls.c` в
общий `core/` или дублирование - решение Task 6, задокументировать).
Тест `sync2: atexit` на Windows - без fork: регистрация трёх хендлеров
в главном потоке и отдельный процесс-потомок не нужен, порядок
проверяется файлом и вторым запуском фикстуры с флагом (argv[0]
механика уже есть).

### 3.4 pipe/dup2
`pipe(int [2])` через `CreatePipe` + `SetHandleInformation`; оба хенда
кладутся в fd-таблицу. `dup2(oldfd, newfd)` через `DuplicateHandle`
(который в дизайне был пропущен); `dup2 same fd` - ретёрн newfd после
валидации. Тест pipe - без fork (write/read в одном потоке).

### 3.5 system/popen
N/A на windows-цели: `CreateProcessW` вне S8; строки исключаются.
`fstat(fd, st)` реализуется: fd -> HANDLE через дескрипторную таблицу
(4.5) -> `GetFileInformationByHandle`; `st_size`, `st_mode`
(S_IFREG/S_IFDIR/S_IFCHR по типу хендла), `st_nlink=1`. Точность
времён - `GetFileTime`.

Заголовки: `include/win/` - `win_base.h` (типы HANDLE, DWORD, BOOL,
OVERLAPPED-минимум, `WINAPI`/`__stdcall`, `INFINITE`, `INVALID_HANDLE_VALUE`,
`MAX_PATH`), `win_file.h`, `win_sync.h` (SRWLOCK/CONDITION_VARIABLE/
TlsAlloc-прототипы), `win_sock.h` (WSADATA, sockaddr_in/ин, WSA-коды),
`win_time.h`, `win_conv.h` (UTF-8<->UTF-16). Публичные POSIX-заголовки
не меняются.

## 4. Решения по API и сборке (мои, если не сказано иное)

1a. **TLS-модель**: нативный PE-TLS. mingw-w64 gcc по умолчанию уже
    native (emutls выключен; флаг `-mno-tls-direct-seg-refs` - x86/Linux-
    опция, на PE не применяется - spike Task 1 подтверждает эмпирически
    флаг/без). PE-загрузчик (не "ядро") при создании каждого потока
    выделяет копию `.tls`-секции, прогоняет TLS-callbacks и ставит адрес
    блока в `GS:[0x58]` до первой инструкции. Наш `crt0` не участвует.
    `errno` и весь `__thread` работают через это. Критично: S7-код
    `thread/tls.c` читает self-указатель через `%fs:0` (x86-64 variant 2)
    - на PE сегмент GS и layout TEB другие (`gs:[0x28]` = TEB self,
    `gs:[0x58]` = TlsSlots), поэтому `thread/tls.c` и потребители
    (`stdio/file.c` file_lock, `t_tls`) получают windows-версию
    `__gs_tcb_self` (Task 6). Windows-модель TCB: `__thread struct
    gs_tcb` - нативный TLS-блок переживает её; `gs_tcb.key[]` для key_*.
    `core/malloc.c` несёт `__thread struct gs_cache gs_tcache` - это
    первый TLS-тест в Task 3 (падает раньше t_thread, если TLS сломан).
    `check.py`: наличие `.tls`-секции и TLS directory - не маркер
    корректности; маркеры - отсутствие `__emutls_get_address` в `nm`
    и разные адреса errno в двух потоках.


1. **Тулчейн**: `x86_64-w64-mingw32-gcc` (apt `gcc-mingw-w64-x86-64`) с
   `-ffreestanding -fno-builtin -nostdinc` + наши include;
   линковка `-nostdlib -Wl,-e,_start -Wl,--subsystem,console` плюс
   прямые входы `kernel32.dll ws2_32.dll` (GNU ld PE-target умеет direct
   DLL linking: строит IAT и import table сам). Никаких `.a` из mingw.
2. **Точка входа и argv**: `_start` в `arch/x86_64_windows/crt0.S`
   - asm: пролог `sub rsp, 0x28` (win64 ABI требует 32-байтный shadow
   space + выравнивание 16 **от самого _start** - PE-загрузчик не
   выделяет его и не задаёт аргументы), затем вызовы
   `gs_windows_argv_get(int *argc)` (`arch/x86_64_windows/argv.c`:
   `GetCommandLineW` - kernel32, свой парсер Windows-правил командной
   строки ~60 строк C, `UTF-16 -> UTF-8` через `WideCharToMultiByte`;
   `argv[0]` - полное имя из командной строки, не обрезается) и `main`,
   затем `exit(ret)`. win64 ABI - RCX/RDX/R8/R9; компилятор выделяет
   shadow space на каждом C-вызове, но `_start` - asm и делает это сам.
3. **Импорт-поверхность**: только `kernel32.dll` и `ws2_32.dll`;
   `MultiByteToWideChar`/`WideCharToMultiByte` - kernel32 (разрешены);
   `CommandLineToArgvW` (shell32) не импортируется (см. 2).
4. **Ошибки**: `GetLastError`/`WSAGetLastError` -> свои константы
   `E*` маппингом (таблица в `os/windows/errors.c`): ERROR_ACCESS_DENIED
   -> EACCES, ERROR_FILE_NOT_FOUND -> ENOENT, WSAEWOULDBLOCK -> EAGAIN
   и т.д.; неизвестные -> EIO. POSIX-контракт: -1/NULL + errno.
5. **Пути**: публичный API - UTF-8; внутренне - UTF-16 через
   `MultiByteToWideChar(CP_UTF8)`; константы OPEN_EXISTING/CREATE_ALWAYS
   маппятся из O_* флагов `open()`. `GetFinalPathNameByHandleW` для
   realpath-подобных нужд отложено.
6. **Время**: CLOCK_MONOTONIC = QPC/Frequency (int64 100нс-конверсия
   через умножение, без floating point); CLOCK_REALTIME =
   GetSystemTimePreciseAsFileTime (FILETIME 100нс с 1601 -> конверсия в
   Unix-эпоху константой вычитания 11644473600e9). nanosleep = `Sleep`
   (ms-гранулярность, документируется).
7. **Потоки и TLS**: CreateThread(NULL stack size default) возвращает
   HANDLE; pthread_t = HANDLE из CreateThread (не псевдо-handle
   GetCurrentThread - он одинаков у всех потоков), сохранённый в
   gs_tcb; join = WaitForSingleObject + CloseHandle. Единственная
   TLS-модель - нативный PE-TLS (4.1a); `TlsAlloc` не используется.
   windows-`pthread_exit` = flush tcache malloc-кэша -> `ExitThread`.
8. **Сокеты**: `WSAStartup` - ленивый (первый вызов любого сокетного
   API через `gs_net_init` once); блокирующий режим по умолчанию;
   `poll` поверх `WSAPoll`; `getaddrinfo` из ws2_32 (AI_* константы
   совпадают по значению с нашими - проверяется static assert); SIGPIPE
   нет - send возвращает ошибку без сигнала (документируется).
9. **Wine-специфика**: тесты не опираются на полный Winsock-стек -
   только loopback; доступ к реальной сети не требуется. `getentropy`
   на Windows-цели отсутствует (все источники ОС-энтропии - bcrypt/
   advapi32/bcryptprimitives - вне разрешённых импортов kernel32+ws2_32);
   его строка в windows-expected-наборе отсутствует (N/A-механика как у
   chroot/full в S7).
10. **Именование цели**: `x86_64-windows` (`arch: x86_64`, `os:
    windows`), `default_cc: x86_64-w64-mingw32-gcc`; HOST_ARCH_PATTERNS
    не трогается (хост - Linux, цель всегда кросс).
11. **Константы сокетов**: публичные POSIX-заголовки держат наши
    (Linux-происхождения) значения `AF_*`, `SOCK_*`, `SOL_SOCKET`,
    `SO_*`, `MSG_*`, `POLL*`; `os/windows/net.c` транслирует на границе
    в Windows-значения (AF_INET6=23, SOL_SOCKET=0xffff, WSA-флаги) по
    статическим таблицам; фикстуры остаются одинаковыми на обеих целях.
    `MSG_DONTWAIT`/`MSG_NOSIGNAL` игнорируются с комментарием (Windows
    send всегда с ошибкой без сигнала).
12. **Дескрипторная модель**: `os/windows/fd.c` ведёт единую таблицу
    `int fd -> {HANDLE handle; enum kind; DWORD flags;}` (0/1/2 -
    стандартные хендлы из GetStdHandle). Файлы и сокеты в одном
    fd-пространстве: `open` кладёт HANDLE, `socket` - SOCKET
    SOCKET и HANDLE - разные пространства: `WaitForSingleObject` на
    SOCKET недопустим; мультиплексирование - только `WSAPoll`),
    `stdio/file.c` работает с fd через
    `gs_os_read/gs_os_write/gs_os_close`-хуки, которые на Linux - уже
    существующие syscall-обёртки, на Windows - таблица. `poll`
    мультиплексирует оба вида. fdopen переносится без изменений.
13. **thread/-слой**: собственный `os/windows/pthread.c` и
    `os/windows/sync.c` (SRWLock/ConditionVariable); `thread/` остаётся
    Linux-only (futex-ядро S7 не обобщается). `pthread_condattr_setclock`
    принимает только CLOCK_MONOTONIC (ms-гранулярность
    SleepConditionVariableSRW документируется, S7-тесты с наносекундами
    в windows-наборе отсутствуют - тесты синхронизации там с tolerance).
14. **Named semaphores**: `sem_getvalue` для named возвращает -1/EINVAL
    (документированное отклонение: у kernel-semaphore нет API запроса
    счётчика; unnamed - возвращает реальное значение). Cross-process
    тест из S7 в windows-набор не входит.
15. **PE-DLL для линковки**: spike задачи 1 фиксирует источник и путь:
    в этом окружении Wine-DLL лежат в
    `/usr/lib/x86_64-linux-gnu/wine/x86_64-windows/` (kernel32.dll,
    ws2_32.dll - проверено `find`), путь задаётся переменной окружения
    `GS_WIN_DLL_DIR` (default - эта константа), `targets.json` получает
    поле `import_dlls: ["kernel32.dll", "ws2_32.dll"]`. DLL в репозиторий
    не вендорятся. Direct linking резолвит по именам экспорта; probe
    обязан доказать, что обе импорт-таблицы реально разрешаются
    (`objdump -x`-срез + Wine-run). Fallback при отказе ld: генерация
    import-записей из `.def`-шаблона (не asm, не `-l` mingw-библиотеки) -
    задаётся как реальная альтернатива, не как «минимальные записи».
16. **Goose-драйвер вне S8**: S8 - C-фикстуры и check.py/run.py; цель
    `x86_64-windows` в goose-сборке (`--target x86_64-windows` в
    драйвере, PE-линковка, кэш runtime-объекта) - отдельный этап после
    обкатки слоя, в план не входит.
17. **Стек-модель**: guard-страницы на Windows ставит сама ОС - и для
    главного потока (PE `SizeOfStackReserve`, дефолт ld - 1 МиБ,
    поднимается `-Wl,--stack,<reserve>`; фактическое значение
    проверяется в spike), и для CreateThread (dwStackSize = reserve из
    attr, рост по page-fault с guard-страницами). `core/start.c` на
    Linux читает `getrlimit(RLIMIT_STACK)` - windows-ветка берёт порог
    из константы или `GetCurrentThreadStackLimits` (Win8+); ветка
    `getrlimit` на windows не собирается. Переполнение стека без SEH
    уводит процесс (документируется).
18. **pipe**: `pipe(int [2])` через `CreatePipe` + `SetHandleInformation`
    (inherit flags), чтение/запись - ReadFile/WriteFile; тест pipe без
    fork (два handle'а, write/read в одном потоке).
19. **system/popen** - N/A на windows-цели (`CreateProcessW` вне S8);
    строки full-only-механики исключаются через
    POSIX_SYMBOLS_WINDOWS_EXCLUDED.
20. **Исключаемые ok-строки** (`POSIX_SYMBOLS_WINDOWS_EXCLUDED`):
    полный набор selftest - 157 строк (`POSIX_SYMBOLS`), 6 из них
    FULL_ONLY; windows-исключения - все сигнальные (sigemptyset,
    sigaddset, sigaction, sigaltstack, raise, kill, sigprocmask),
    getentropy, getppid, fork wait, fork exit code, exec self, execvp
    enoent, system, popen, openat, readlink, lstat, все termios (4),
    sem cross process, ppoll eintr, ppoll sigmask, net: select, net:
    socketpair, net: dns optional, getrlimit, syscall/syscalls: syscall,
    t_tls-зависимые. Полная карта «строка / задача / реализовано или
    исключено» - в плане (приложение ревью). Реализуемые на windows
    строки из §3.1 (env/process/sysconf/rand/stat/fsync/fcntl/dirs/
    pipe/dup2/setjmp) закреплены за задачами 3-7.

## 5. Приёмка

- `run.py --target x86_64-windows` собирает фикстуры mingw-gcc и
  запускает через `wine` (основной гейт); фикстура печатает
  windows-подмножество ok-строк Linux-набора: строки signals,
  `getentropy`, `openat`, `readlink`, `getppid`, семафор cross-process
  отсутствуют - N/A-набор по механике POSIX_SYMBOLS_FULL_ONLY из S7
  (обратный смысл: есть POSIX_SYMBOLS_WINDOWS_EXCLUDED, вычитаемый из
  полного набора).
- Interop-контроль (в отчёте, не в гейте): тот же exe копируется через
  `wslpath -w` и запускается `cmd.exe /c` - вывод совпадает с Wine.
- `check.py --target x86_64-windows`: ELF-проверки заменяются PE
  (file: PE32+ executable console; import table содержит только
  kernel32/ws2_32; экспорт пуст; subsystem = 3), фикстуры сравниваются
  по ok-строкам.
- Регрессия: x86/aarch64 Linux-гейты не меняются; bare-цели не
  трогаются; `sem.c` в Linux-списках остаётся.
- CI: Wine-джоба - опционально, отдельное решение (не в S8-гейте).

## 6. Риски и меры

| Риск | Мера |
|---|---|
| mingw ld не справится с direct DLL linking (версия binutils) | Spike в задаче 1: probe линковки против kernel32.dll до всего остального; fallback - сгенерировать минимальные import-записи своим asm (задокументировано) |
| Wine != Windows в семантике (SRWLock, QPC гранулярность) | Interop-контроль в отчёте на настоящем Windows 10.0.26200 |
| stdcall/ABI ошибки в crt0 (shadow space) | Spike: asm-проба вызова WinAPI из _start до всего остального |
| Winsock требует WSAStartup до любого вызова | Ленивая once-инициализация + тест «первый вызов - socket» |
| Sleep(ms) гранулярность для nanosleep | Документируется (не realtime-гарантия); тесты с tolerance |
| Unicode-пути (кириллица) | Тест с не-ASCII именем файла через W-функции |
| Расползание объёма | Перечень раздела 3 закрыт; `CreateProcessW`, GUI, console-API сверх ReadFile/WriteFile - не-S8 |

## 7. План задач (черновик)

1. Spike: `apt install gcc-mingw-w64-x86-64`; probe PE -nostdlib с
   `_start` + прямым вызовом `ExitProcess` через IAT; линковка против
   `kernel32.dll` (источник DLL: Wine, `GS_WIN_DLL_DIR`); запуск в Wine
   и через interop; проверка нативного PE-TLS (`__thread int` в двух
   потоках - разные адреса, TLS directory в PE, без emutls-вызовов);
   offsetof-проверки win-структур.
2. Цель `x86_64-windows` в таблице, crt0.S, link-флаги, `t_hello` под
   Wine + interop-контроль.
3. Память: VirtualAlloc-backed `gs_os_alloc/free`, malloc поверх,
   `t_mem`.
4. stdio/файлы: GetStdHandle/CreateFileW/ReadFile/WriteFile, UTF-8<->16
   конвертер, `t_stdio`/`t_file`.
5. Время: QPC/GetSystemTimePreciseAsFileTime, `t_time`.
6. Потоки/TLS/синхронизация: CreateThread, TlsAlloc, SRWLock,
   ConditionVariable, `t_thread`/`t_sync`.
7. Сокеты: ws2_32, WSAStartup-ленивый, loopback TCP/UDP, `t_net`.
8. Доки и финальная регрессия: Wine+interop-отчёт, все Linux-гейты
   зелёные.

Исполнение - subagent-driven с независимым ревью каждой задачи, ledger
в `.superpowers/sdd/<date>-libgs_c-s8-windows/`, один коммит на задачу.
