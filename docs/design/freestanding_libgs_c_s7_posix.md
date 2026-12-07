# libgs_c S7: закрытие POSIX-поверхности на Linux x86-64/aarch64

Дата: 2026-12-01.
Статус: выполнен 2026-12-07. Гейты x86/aarch64 по 135 PASS;
`posix_selftest` 237 ok-строк (обе группы net/process/termios/sync2/format);
отчёты Task 1-8 в `.superpowers/sdd/2026-12-01-libgs_c-s7-posix/`.
Связанные документы: `docs/design/freestanding_libgs_c.md`,
`docs/design/freestanding_libgs_c_s4_aarch64.md`,
`docs/design/freestanding_libgs_c_s6_xtensa.md`.

## 1. Цель и почему

S7 закрывает отложенный в v1 POSIX-хвост на обеих Linux-целях
(x86-64 и aarch64): сеть, процессы, терминал, недостающую синхронизацию
и `%n`. Мотивация - `libgs_c` позиционируется как полная замена libc для
программ goose; после S7 от POSIX v1 остаётся только то, что решено не
делать вовсе (`locale`, `aio`, настоящий `dlopen` - см. раздел 3).
Windows-слой (S8) и другие платформы остаются отдельными планами.

## 2. Цели, не-цели, анти-цели

Цели:
- сокетный API и мультиплексирование на x86-64 и aarch64;
- процессы: `fork`, `exec*`, `wait*`, `pipe`, `system`, `popen`;
- терминал: `termios`, `isatty`;
- `sem_*`, `pthread_rwlock_*`, `pthread_barrier_*`, `atexit`;
- `%n` в printf-семействе;
- приёмка расширением `posix_selftest` и `check.py`, регрессия без
  поломок.

Не-цели (остаются отложенными осознанно):
- `locale` и широкие символы;
- настоящий `dlopen` (остаются заглушки с ошибкой);
- `aio`;
- Windows/macOS-слои (S8 и далее);
- изменения в goose-компиляторе и в кодогенерации.

Анти-цели:
- совместимость с glibc-расширениями ради них самих (layout типов -
  только наш, как в S1);
- сетевой стек в.userspace: только syscall-обёртки, никаких
  встроенных TCP-стеков;
- зависимость от glibc-заголовков: свои заголовки, свои константы.

## 3. Объём по группам

| Группа | Символы | Примечание |
|---|---|---|
| Сокеты | `socket socketpair bind listen accept connect shutdown getsockname getpeername setsockopt getsockopt send recv sendto recvfrom sendmsg recvmsg` | AF_INET, AF_INET6, AF_UNIX; SOCK_STREAM/DGRAM/SEQPACKET |
| Мультиплексирование | `poll ppoll select pselect` | `SYS_ppoll`/`SYS_pselect6` |
| Адреса | `htons htonl ntohs ntohl inet_pton inet_ntop` | в `netinet/in.h`; макросы байтового порядка |
| Разрешение имён | `getaddrinfo getnameinfo freeaddrinfo` | см. раздел 4 |
| Процессы | `fork execv execve execl execvp waitpid wait wait3? - нет, только waitpid/wait/status-макросы pipe dup2 _exit` | `fork` через `clone(SIGCHLD, 0)`, `waitpid` через `wait4` |
| Shell | `system popen pclose` | через `/bin/sh -c`; проверяются только вне chroot |
| Терминал | `tcgetattr tcsetattr tcsendbreak tcdrain tcflush tcflow isatty cfmakeraw` | `ioctl TCGETS/TCSETS/...`, скорости `cfsetispeed/cfgetispeed/cfsetospeed/cfgetospeed` |
| Семафоры | `sem_init sem_destroy sem_wait sem_trywait sem_timedwait sem_post sem_getvalue sem_open sem_close sem_unlink` | unnamed - futex; named - файл в `/dev/shm` |
| Rwlock/барьер | `pthread_rwlock_init destroy rdlock wrlock tryrdlock trywrlock unlock unlock attr_*`, `pthread_barrier_init wait destroy` | futex-реализация в `thread/sync.c` |
| atexit | `atexit` | LIFO, вызывается из `exit`; `_exit` не вызывает |
| stdio | `%n` в `printf/fprintf/snprintf/vsnprintf` | запись числа выведенных байтов |

Заголовки: `sys/socket.h`, `sys/un.h`, `netinet/in.h`, `netdb.h`,
`poll.h`, `sys/select.h`, `sys/wait.h`, `termios.h`, `semaphore.h`;
расширения `unistd.h` (`fork`, `exec*`, `isatty`, `pipe`), `stdio.h`
(`popen/pclose`), `stdlib.h` (`atexit`, `system`).

## 4. Решения по API (мои, если не сказано иное)

1. **`getaddrinfo` - трёхступенчатый, без NSS.** Порядок: числовой адрес
   (`AI_NUMERICHOST`, `inet_pton`), затем `/etc/hosts`, затем минимальный
   DNS-резолвер: UDP-запрос A/AAAA к серверам из `/etc/resolv.conf`,
   таймаут 2 с, 2 попытки, следование CNAME внутри ответа, без TCP-фолбэка
   и без EDNS. `AI_CANONNAME` - только из `/etc/hosts`/DNS-ответа.
   Путь обоих файлов переопределяется переменными окружения
   `GS_LIBC_HOSTS_FILE` и `GS_LIBC_RESOLV_FILE`: заданы - читаются они,
   не заданы - `/etc/hosts` и `/etc/resolv.conf`; переменные влияют на
   hosts- и DNS-ступени и нужны тестам (в chroot `/etc` отсутствует).
   `service` - только числовая строка (`strtoul`); нечисловое значение
   даёт `EAI_SERVICE`, `/etc/services` не читается.
   `getnameinfo` - числовой вывод, `NI_NAMEREQD` без имени даёт
   `EAI_NONAME`. `AI_ADDRCONFIG` не игнорируется, а фильтрует семейства
   дешёвой пробой (`socket(AF_INET/AF_INET6)` без bind, как в musl):
   на машине без работающего IPv6-маршрута AAAA-ответы убрали бы
   приложения в `ENETUNREACH`. `AI_V4MAPPED` принимается и
   игнорируется. Обратный DNS не делаем. Переход по CNAME ограничен
   восемью шагами, дальше - `EAI_FAIL`.
2. **`fork` через `clone`.** Единая точка для обеих архитектур:
   `clone(SIGCHLD, 0)` - на aarch64 syscall `fork` отсутствует вовсе,
   а на x86-64 он есть (`__NR_fork 57`), но не используется ради
   одинаковой обёртки. Ребёнок после syscall сразу возвращается в C
   через per-arch asm-обёртку по образцу `arch/*/thread_start.S`
   (не inline-asm: хрупко при `-O2` и разный порядок аргументов
   `clone` на aarch64 - урок S4). Стек ребёнка - родительский.
3. **`waitpid` через `wait4`**, `WNOHANG/WUNTRACED` и статус-макросы
   (`WIFEXITED` и др.) - свои макросы над `wait4`-статусом.
4. **`execvp`** ищет по `PATH` из `environ`; `execv/execl/execve` -
   прямые обёртки. Неудачный exec в ребёнке fork - `_exit(127)`;
   `execvp` различает `ENOENT` (пробуем дальше) и `EACCES`
   (запоминаем, в конце - `EACCES`, если хоть раз встретился).
5. **`system`/`popen`** требуют `/bin/sh`; в chroot-прогоне
   `check.py` их тесты недоступны (в корне только программа), поэтому
   они проверяются в обычном (не-chroot) прогоне приёмки, а в
   `posix_selftest` под chroot помечаются как пропускаемые через
   `access("/bin/sh", X_OK)`. `popen` - `pipe2(O_CLOEXEC)` плюс
   fork/exec; `system` при недоступном `/bin/sh` возвращает 127.
6. **Семафоры.** `sem_init` - futex-слово в памяти семафора (layout наш:
   `uint32_t value; uint32_t waiters;`); `sem_open` - файл
   `sem.<name>` в `/dev/shm` с расширенным layout
   (`uint32_t refcount; uint32_t value; uint32_t waiters;`),
   отображённый `MAP_SHARED`: refcount поддерживается
   `sem_open`/`sem_close`, `sem_unlink` при живых ссылках откладывает
   удаление до последнего `sem_close` (POSIX-семантика «тот же
   семафор из другого процесса»); `sem_timedwait` через
   `futex(FUTEX_WAIT_BITSET)` с абсолютным `CLOCK_REALTIME` временем.
7. **rwlock/барьер** - futex-реализации в `thread/sync.c` в стиле
   существующих mutex/cond; layout типов наш, не glibc; политика -
   writer-preference, фиксируется комментарием и тестом.
8. **`atexit`** - статический массив 32 слотов `{fn, arg}` (аргумент -
   бесплатная страховка под будущий `__cxa_atexit`) + переполнение в
   динамический список; LIFO; вызывается из `exit` до сброса stdio.
9. **`%n`** - `%n/%hn/%hhn/%ln`; значение - байты, эмитированные к точке
   `%n`, усечение буфера его не понижает (glibc для size-2 snprintf
   "abc%n" даёт 3), возвращаемое значение - полная длина без NUL.
10. **Кодировка ошибок** - все новые функции ставят `errno` и возвращают
    `-1`/`NULL`/`EAI_*` по POSIX; `EAI_*` коды - свои константы,
    совпадающие по значению с glibc где возможно.
11. **EINTR** - блокирующие вызовы (`poll/select`, `accept`/`recv*`,
    `sem_timedwait`, `waitpid`) не ретраятся внутри libc: `EINTR`
    возвращается приложению, как у Linux по умолчанию; тесты
    обрабатывают `EINTR` явно. Исключение по семантике futex: если
    `sem_timedwait` успел захватить семафор до сигнала, возвращается
    успех, а не `EINTR` (захват проверяется после разбуживания).
12. **exec-тест в chroot без `/proc`.** `posix_selftest` делает
    `execve(argv[0], [argv[0], "--selftest-child"])` - путь тот же
    бинарник, `check.py` гарантирует абсолютный `argv[0]` внутри
    chroot; ребёнок печатает свой маркер и выходит. Никакой
    зависимости от смонтированного proc и от копий бинарника.

## 5. Приёмка

- `posix_selftest` расширяется группами `net`, `process`, `termios`,
  `sync2` (sem/rwlock/barrier/atexit). Тесты сети поднимают TCP/UDP
  пары на loopback и `socketpair(AF_UNIX)`; резолвер проверяется
  числовым `getaddrinfo` и разбором hosts-файла через
  `GS_LIBC_HOSTS_FILE` (временный файл теста - см. 4.1); DNS-запрос к
  реальному серверу - опциональный тест, выполняется только если сеть
  есть, и даёт строку только в не-chroot прогоне.
- fork/wait-тесты в chroot обязаны работать без `/bin/sh` (ребёнок
  делает `_exit(код)`); `exec` проверяется через
  `execve(argv[0], ...)` с флагом в argv (4.12); `system/popen` под
  chroot пропускаются (4.5).
- **Пропуски и byte-exact.** Пропущенный тест не печатает строки.
  Ожидаемый набор ok-строк у двух прогонов разный: chroot-набор не
  содержит `system/popen` (нет `/bin/sh`), `sem_open` (нет `/dev/shm`)
  и DNS-строк; не-chroot-набор содержит их все. `check.py` хранит оба
  набора и применяет свой к каждому прогону; `net`-группа (loopback)
  обязательна в обоих прогонах, включая chroot (`unshare -r -m -p -f`
  не создаёт новый netns - это фиксируется как требование к окружению).
- `check.py`: расширение `POSIX_SYMBOLS` и новые обязательные наборы
  PASS-строк; chroot-прогон остаётся byte-exact; число PASS линий
  растёт против 134 - точное значение фиксируется в плане после
  реализации групп.
- Регрессия: x86-64 и aarch64-linux полные прогоны, aarch64-none 6,
  riscv32 7 (заморожен), esp32-none 6, bare-артефакты не меняются
  (новый слой только в `os/linux`, `lib_sources` Linux-целей
  расширяется, bare-списки не трогаются).
- CI: job'ы Linux без изменений по структуре; `posix_selftest` и
  математика уже в них.
- aarch64: все тесты групп обязаны проходить под `qemu-aarch64`;
  номера syscall'ов сверяются с `asm-generic` (socket-семейство там
  прямое, без `socketcall`).

## 6. Риски и меры

| Риск | Мера |
|---|---|
| Расхождение номеров/ABI syscall между x86-64 и aarch64 | Spike в задаче 1: таблица номеров для обеих архитектур, проверка под qemu |
| DNS-резолвер: таймауты, кривые ответы | Жёсткий парсер, лимиты размера, таймауты; тесты только на loopback/файлах; сеть не обязательна для гейта |
| fork в многопоточной программе | Документируем как в POSIX: ребёнок после fork в MT-программе может вызывать только async-signal-safe; тест фиксирует базовый случай |
| sem_open в окружениях без `/dev/shm` | Ошибка `ENOSYS`/`ENOENT` по POSIX, тест пропускается, если `/dev/shm` недоступен |
| Расползание объёма | Перечень раздела 3 закрыт; всё остальное - явно не-S7 |
| Поломка 134 PASS базовой линии | Число PASS меняется предсказуемо; план фиксирует новое ожидаемое значение после задачи 2 |

## 7. План задач (черновик)

1. Spike: номера syscall (socket-семейство, wait4, pipe2, pselect6) на
   x86-64 и aarch64; проба socketpair/TCP под qemu-aarch64; проба
   `%n` в текущем printf.
2. Заголовки (`sys/socket.h`, `netdb.h`, `poll.h`, `termios.h`,
   `sys/wait.h`, `semaphore.h`, `netinet/in.h`, `sys/un.h`,
   `sys/select.h`), `POSIX_SYMBOLS`, таблица целей без изменений.
3. Сокеты + мультиплексирование (`os/linux/net.c`) + `inet_*`.
4. `getaddrinfo/getnameinfo/freeaddrinfo` (числовой, hosts,
   минимальный DNS).
5. Процессы: `fork/exec*/waitpid/pipe/dup2/system/popen`
   (`os/linux/process.c`).
6. Терминал: `termios/isatty` (`os/linux/termios.c`).
7. Синхронизация: `sem_*`, `pthread_rwlock_*`, `pthread_barrier_*`,
   `atexit`, `%n`.
8. Документы (`command_line`/`implementation`/`testing`/дизайн),
   финальная регрессия, фиксация новых PASS-чисел.

Исполнение - subagent-driven с независимым ревью после каждой задачи,
ledger в `.superpowers/sdd/2026-12-01-libgs_c-s7-posix/`, отчёты
`task-N-report.md`. Один коммит на задачу, без push/merge/PR.
