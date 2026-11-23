# libgs_rt: план реализации freestanding-библиотеки goose

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Собрать `libgs_rt` и профиль `goose --freestanding`, при которых goose-программа с памятью, файловым вводом-выводом и потоками является статическим non-PIE бинарником без libc, CRT и libgcc и проходит герметичный запуск.

**Architecture:** Своя POSIX-совместимая библиотека из двух слоёв: core (память, строки, форматирование, qsort, errno) и Linux-слой (syscalls, файлы, каталоги, время, сигналы, pthread). Свой crt0 инициализирует TLS по `PT_TLS`, свой TCB и `arch_prctl(ARCH_SET_FS)`. Runtime goose компилируется теми же freestanding-флагами против наших заголовков; сборка идёт gcc/clang с `-nostdlib -static -no-pie`. Профиль opt-in, hosted-режим не меняется.

**Tech Stack:** C11 и x86-64 asm для библиотеки, C++20 для компилятора, CMake, Python для тестового стенда, gcc/clang, Linux x86-64.

**Spec:** `docs/design/freestanding_libgs_rt.md`

## Global Constraints

- Только Linux x86-64; ARM/aarch64, macOS и Windows - вне этого плана.
- Компилятор и линкер - gcc/clang; `-nostdlib -nostartfiles -static -no-pie -Wl,-e,_start -Wl,--build-id=none -Wl,--gc-sections`; без CRT, libc и libgcc.
- Флаги компиляции: `-ffreestanding -fno-builtin -fno-stack-protector -U_FORTIFY_SOURCE -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-unwind-tables -fcf-protection=none -fno-ident -ftls-model=local-exec -ffunction-sections -fdata-sections`.
- Заголовки: `-nostdinc`, затем `-isystem "$(cc -print-file-name=include)"`, затем `-isystem src/libgs_rt/include`.
- Свои заголовки и POSIX-имена; layout `FILE`, `pthread_t`, `struct stat`, `errno` - только наш. Двоичная совместимость с glibc запрещена.
- Runtime goose не патчится в v1; dynamic externs, `--shared`, `--standalone` и JIT в профиле запрещены.
- `GS_NEED_THREADS = 1`; TLS и pthread обязательны.
- Hosted-сборки и существующие тесты остаются зелёными; новый профиль только опцией.
- Все новые файлы и комментарии в коде - на английском; документация - на русском.
- Каждый коммит содержит только свою задачу и проходит её тесты.

## Review Focus

- TLS/TCB: первое обращение к `__thread` и `errno` до и после `arch_prctl`; ошибка здесь даёт SIGSEGV без диагностики.
- Возврат из обработчика сигнала: без `SA_RESTORER` ядро уходит на NULL; altstack и `raise` должны работать.
- Отсоединённые потоки: runtime не зовёт `pthread_join`, стек и TLS-блок обязаны освобождаться, иначе утечка 8 MiB на поток.
- stdio: `snprintf(NULL,0,...)`, `%.*s`, `%lld`, сброс буферов при выходе из `main`.
- Замыкание линковки runtime: неиспользуемые символы не должны протекать, `nm -u` пуст, маркеров glibc нет.

---

## Файловая структура

- `src/libgs_rt/CMakeLists.txt` - цели `libgs_rt`, `crt0`, `libgs_rt-sym`.
- `src/libgs_rt/include/` - публичные заголовки (POSIX-имена, наши типы).
- `src/libgs_rt/src/core/` - malloc, строки, qsort, errno, спинлок.
- `src/libgs_rt/src/stdio/` - `FILE`, файловые потоки, форматтер.
- `src/libgs_rt/src/os/linux/` - syscalls, файлы, каталоги, время, окружение, сигналы.
- `src/libgs_rt/src/thread/` - TLS/TCB, pthread, синхронизация, отложенное освобождение.
- `src/libgs_rt/src/math/` - ядро математики.
- `src/libgs_rt/arch/x86_64/` - `crt0.S`, `syscall.S`, `sigreturn.S`, `setjmp.S`.
- `test/freestanding/` - `run.py`, `check.py`, C-фикстуры `t_*.c`, goose-приложения `t_app_*.goose`.
- `src/build.h`, `src/main.cpp`, `CMakeLists.txt` - профиль и пути.
- `test/run_tests.py`, `.github/workflows/ci.yml` - исключение и новая job.

## Task 1: Вертикальный срез - crt0, syscalls, write, exit

**Files:**
- Create: `src/libgs_rt/CMakeLists.txt`
- Create: `src/libgs_rt/include/unistd.h`
- Create: `src/libgs_rt/include/sys/types.h`
- Create: `src/libgs_rt/include/sys/syscall.h`
- Create: `src/libgs_rt/arch/x86_64/crt0.S`
- Create: `src/libgs_rt/arch/x86_64/syscall.S`
- Create: `src/libgs_rt/arch/x86_64/start.c`
- Create: `src/libgs_rt/src/os/linux/syscalls.c`
- Create: `test/freestanding/t_hello.c`
- Create: `test/freestanding/run.py`
- Modify: `CMakeLists.txt` (добавить `add_subdirectory(src/libgs_rt)` и путь к артефактам)

**Interfaces:**
- Consumes: ничего.
- Produces: `long __gs_syscall6(long n, long a1, long a2, long a3, long a4, long a5, long a6)`; `void __gs_start_c(int argc, char **argv, char **envp, unsigned long stack_top, unsigned long *auxv)`; `ssize_t write(int fd, const void *buf, size_t n)`; `void _exit(int code)`; `void _Exit(int code)`; `void exit(int code)`; `void pause(void)`; `long syscall(long n, ...)`; `extern char **environ`; `extern unsigned long *__gs_auxv`; `sys/syscall.h` с номерами x86-64, минимум `SYS_sched_getaffinity` (204); символ `_start`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <unistd.h>
int main(int argc, char **argv) {
    const char msg[] = "ok hello\n";
    (void)argc; (void)argv;
    return write(1, msg, sizeof msg - 1) == (int)(sizeof msg - 1) ? 0 : 2;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_hello`
Expected: FAIL, `libgs_rt.a` или `crt0.o` не найдены.

- [ ] **Step 3: Реализовать срез**

`crt0.S`: из начального `%rsp` взять `argc`, `argv`, `envp`, `auxv` (сразу за `envp`), выровнять стек на 16, вызвать `__gs_start_c`, затем `ud2`. `start.c`: сохранить `environ = envp` и `__gs_auxv`, вызвать `main(argc, argv)`, затем `exit`. `syscall.S`: один вход `__gs_syscall6` с номером в `%rdi` и аргументами по SysV. `syscalls.c`: `write` - syscall 1, `_exit`/`_Exit` и `exit` - `exit_group` (231); `exit` пока без flush; `pause` - syscall 34; variadic `syscall(long n, ...)` собирает до шести аргументов через `stdarg.h` и зовёт `__gs_syscall6`. `sys/syscall.h` содержит номера x86-64, минимум `SYS_sched_getaffinity` 204. Заголовки содержат `ssize_t`/`size_t` и прототипы. `src/libgs_rt/CMakeLists.txt` задаёт C11, `-nostdinc`, `-isystem "$(cc -print-file-name=include)"`, `-isystem include` и флаги из Global Constraints; собирает `libgs_rt.a` и `crt0.o` в `build/`. Цель `libgs_rt-sym` пишет нормализованный манифест: `nm -g --defined-only build/libgs_rt.a | awk 'NF==3 && $2 ~ /^[A-Za-z]$/ {print $3}' | sort -u > build/libgs_rt.sym`. В `CMakeLists.txt` `add_subdirectory(src/libgs_rt)` только при `CMAKE_SYSTEM_NAME=Linux` и x86_64; иначе цели не создаются.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_hello --check-elf`
Expected: exit 0, stdout `ok hello`, ELF: нет `INTERP`, нет `NEEDED`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding CMakeLists.txt
git commit -m "libc: add crt0, syscalls and a freestanding hello"
```

## Task 2: Профиль `--freestanding` в драйвере

**Files:**
- Modify: `src/build.h` (поле `BuildOptions`, `CFlags`, `SystemLibs`, `Link`, ключ кэша runtime)
- Modify: `src/main.cpp` (разбор флага, `BuildOptions` init, `RuntimeObjectSource`, запреты)
- Modify: `CMakeLists.txt` (сгенерировать `GOOSE_LIBGS_RT_PATH`, `GOOSE_LIBGS_RT_CRT0`, `GOOSE_LIBGS_RT_INCLUDE`)
- Create: `test/freestanding/native_pkg/native_pkg.goose`, `test/freestanding/native_pkg/native.c`, `test/freestanding/native_pkg/CMakeLists.txt`
- Modify: `test/freestanding/run.py` (режим `--profile`)

**Interfaces:**
- Consumes: `_start`, `libgs_rt.a`, `crt0.o` из Task 1.
- Produces: `bool BuildOptions::freestanding`; `bool FindLibgsRt(string &archive, string &crt0, string &include)`; `SystemLibs()` пуст при профиле; `CFlags()` и `Link()` с freestanding-флагами, включая `-ffunction-sections -fdata-sections -Wl,--gc-sections`; профиль допустим только на Linux x86-64 с gcc/clang и только для команды `build`; при `freestanding` и непустом `nativersps` - диагностика и код 1; ключ кэша runtime включает `freestanding` и хеш `libgs_rt.a` плюс всех заголовков `src/libgs_rt/include/**/*.h`.

- [ ] **Step 1: Написать падающий тест**

```python
def profile_case(goose):
    p = make_probe("probe.goose")
    code, out = run([goose, "build", "--freestanding", "--dry-run", p])
    require(code == 0, out)
    for frag in ("-nostdlib", "-static", "-no-pie", "_start", "crt0.o", "libgs_rt.a",
                 "-ffunction-sections", "-Wl,--gc-sections"):
        require(frag in out, f"missing {frag}:\n{out}")
    for bad in (["--shared"], ["--standalone"], ["--jit"]):
        code, out = run([goose, "build", "--freestanding", *bad, p])
        require(code == 1 and "freestanding" in out, out)
    code, out = run([goose, "run", "--freestanding", p])
    require(code == 1 and "freestanding" in out, out)
    native = make_program("native_probe.goose",
                          'import native_pkg from "./native_pkg";\nfn main() {}\n')
    code, out = run([goose, "build", "--freestanding", native])
    require(code == 1 and "native" in out, out)
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --profile`
Expected: FAIL, `--freestanding` неизвестен.

- [ ] **Step 3: Реализовать профиль**

Добавить `bool freestanding = false;` в `BuildOptions` и в инициализацию `BuildOptions { ... }`. Разбор `--freestanding` до `BuildOptions`; принять флаг только для команды `build` и только на Linux x86-64 с C-бэкендом gcc/clang, иначе диагностика и код 1. В `SystemLibs()` вернуть пустой список. В `CFlags()` добавить флаги из Global Constraints, включая `-ffunction-sections -fdata-sections`. В `Link()` добавить `-nostdlib -nostartfiles -static -no-pie`, `-Wl,-e,_start`, `-Wl,--gc-sections`, `crt0.o`, `libgs_rt.a`; путь к артефактам искать через `GOOSE_LIBGS_RT_PATH`/`GOOSE_LIBGS_RT_CRT0`/`GOOSE_LIBGS_RT_INCLUDE` и рядом с бинарником. `RuntimeObjectSource()` получает заголовки через `-isystem`. Если `nativersps` непуст при `freestanding`, вернуть ошибку "freestanding cannot link a native package". Ключ кэша runtime: `RuntimeVersion() + tc.id + "-fs" + hash(libgs_rt.a + все src/libgs_rt/include/**/*.h)`. Запреты: `--shared`, `--standalone`, `--jit` и dynamic externs при `freestanding` дают диагностику и код 1.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --profile`
Expected: PASS, фрагменты найдены, запреты срабатывают.

- [ ] **Step 5: Коммит**

```bash
git add src/build.h src/main.cpp CMakeLists.txt test/freestanding/run.py
git commit -m "build: add the freestanding profile"
```

## Task 3: TLS главного потока и errno

**Files:**
- Create: `src/libgs_rt/src/thread/tls.c`
- Create: `src/libgs_rt/src/thread/tcb.h`
- Create: `src/libgs_rt/include/errno.h`
- Create: `src/libgs_rt/src/core/errno.c`
- Modify: `src/libgs_rt/arch/x86_64/crt0.S`, `src/libgs_rt/arch/x86_64/start.c`
- Create: `test/freestanding/t_tls.c`

**Interfaces:**
- Consumes: `__gs_syscall6`, mmap из Task 4 ещё нет - использовать syscall 9 напрямую.
- Produces: `struct gs_tcb { struct gs_tcb *self; void *tls_block; unsigned long stack_lo, stack_hi; int ctid; }`; `struct gs_tls_image { const void *vaddr; unsigned long filesz, memsz, align; }`; `void *__gs_tls_init(unsigned long stack_top)`; `const struct gs_tls_image *__gs_tls_image(void)`; `void *__gs_tcb_self(void)`; `int *__errno_location(void)`; `__thread int errno`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <errno.h>
#include <unistd.h>
__thread int a = 42;
__thread int b;
extern void *__gs_tcb_self(void);
int main(void) {
    if (a != 42 || b != 0) return 1;
    a = 7; b = 9;
    if (!__gs_tcb_self()) return 2;
    errno = 3;
    if (*__errno_location() != 3) return 3;
    write(1, "ok tls\n", 7);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_tls`
Expected: FAIL, `__gs_tcb_self` не определён или падение на TLS.

- [ ] **Step 3: Реализовать TLS**

`__gs_tls_init` находит `__ehdr_start`, проходит `PT_TLS`, резервирует `p_memsz`, выровненный по `p_align`, плюс TCB, копирует `p_filesz`, зануляет остаток, кладёт TCB сразу после блока, пишет `self` и `stack_hi = stack_top`, вызывает `arch_prctl(ARCH_SET_FS, tcb)`; дескриптор `PT_TLS` сохраняет в `gs_tls_image` для worker-потоков. `__gs_tcb_self` читает `%fs:0`. `errno` - обычная `__thread` переменная; `__errno_location` возвращает её адрес. `_start` передаёт `stack_top` в `__gs_start_c`, тот первым делом зовёт `__gs_tls_init`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_tls`
Expected: exit 0, stdout `ok tls`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_tls.c
git commit -m "libc: initialize main-thread TLS and errno"
```

## Task 4: Аллокатор и строки

**Files:**
- Create: `src/libgs_rt/include/stdlib.h`, `src/libgs_rt/include/string.h`, `src/libgs_rt/include/sys/mman.h`
- Create: `src/libgs_rt/src/core/lock.h`
- Create: `src/libgs_rt/src/core/malloc.c`
- Create: `src/libgs_rt/src/core/strings.c`
- Create: `src/libgs_rt/src/os/linux/mman.c`
- Create: `test/freestanding/t_mem.c`

**Interfaces:**
- Consumes: syscalls, TLS не обязателен.
- Produces: `void *malloc(size_t)`, `void *calloc(size_t,size_t)`, `void *realloc(void*,size_t)`, `void free(void*)`; `memcpy/memmove/memset/memcmp/memchr`; `strlen/strcmp/strncmp/strcpy/strncpy/strcat/strchr/strrchr/strstr/strdup/strerror`; `mmap/munmap/mprotect/madvise`; `void *gs_os_alloc(size_t)`, `void gs_os_free(void*,size_t)`; `MAP_FAILED`, `PROT_*`, `MAP_*`, `MADV_*`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
int main(void) {
    void *p = malloc(24);
    if (!p || ((unsigned long)p & 15)) return 1;
    for (int i = 0; i < 24; i++) ((char *)p)[i] = 0;
    char *q = realloc(p, 64);
    if (!q) return 2;
    char *z = calloc(8, 8);
    if (!z || z[63] != 0) return 3;
    free(q); free(z);
    char b[32];
    memcpy(b, "abc", 4);
    if (strcmp(b, "abc") || strlen(b) != 3) return 4;
    memmove(b + 1, b, 4);
    if (strcmp(b, "aabc")) return 5;
    void *r = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (r == MAP_FAILED) return 6;
    *(int *)r = 7;
    if (mprotect(r, 4096, PROT_READ)) return 7;
    if (munmap(r, 4096)) return 8;
    write(1, "ok mem\n", 7);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_mem`
Expected: FAIL, `malloc` не определён.

- [ ] **Step 3: Реализовать память и строки**

Аллокатор: чанки по 1 MiB через `gs_os_alloc`, списки свободных блоков по классам, крупные блоки отдельным `mmap`, выравнивание 16, `calloc` с проверкой переполнения, `realloc` с копированием. Спинлок на `__atomic_exchange_n` в `lock.h`, без pthread. `os/linux/mman.c` реализует `mmap/munmap/mprotect/madvise` и хуки `gs_os_alloc/gs_os_free`; core не вызывает syscall напрямую. Строковые функции - по семантике POSIX. Компиляция с `-ffreestanding -fno-builtin`, чтобы компилятор не превращал тела в рекурсивные вызовы. В `t_mem.c` дополнительно проверить `mmap` 4 KiB с записью, `mprotect(PROT_READ)` и `munmap`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_mem`
Expected: exit 0, stdout `ok mem`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_mem.c
git commit -m "libc: add the allocator and string functions"
```

## Task 5: Файловый ввод-вывод

**Files:**
- Create: `src/libgs_rt/include/fcntl.h`, `src/libgs_rt/include/sys/stat.h`
- Modify: `src/libgs_rt/include/unistd.h`
- Create: `src/libgs_rt/src/os/linux/file.c`
- Create: `test/freestanding/t_file.c`

**Interfaces:**
- Consumes: `__gs_syscall6`.
- Produces: `open/openat/close/read/write/lseek/fstat/stat/lstat/mkdir/unlink/rename/rmdir/fsync/fchmod/fcntl/readlink`, `struct stat` в ядровом layout x86-64, `O_*`, `S_IS*`, `SEEK_SET/SEEK_CUR/SEEK_END`; `rename` объявляется и в `unistd.h` для теста Task 5, позже совместимо дублируется в `stdio.h`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void) {
    int fd = open("t_file.tmp", O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0) return 1;
    if (write(fd, "abcd", 4) != 4) return 2;
    close(fd);
    fd = open("t_file.tmp", O_RDONLY);
    char b[8];
    if (read(fd, b, 8) != 4 || b[1] != 'b') return 3;
    if (lseek(fd, 0, SEEK_SET) != 0) return 4;
    close(fd);
    struct stat st;
    if (stat("t_file.tmp", &st) || st.st_size != 4) return 5;
    if (rename("t_file.tmp", "t_file.ren") || unlink("t_file.ren")) return 6;
    write(1, "ok file\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_file`
Expected: FAIL, `open` не определён.

- [ ] **Step 3: Реализовать файловый слой**

Обёртки syscall: `openat` (257), `close` (3), `read` (0), `write` (1), `lseek` (8), `newfstatat` (262), `mkdirat` (258), `unlinkat` (263), `renameat` (264), `fsync` (74), `fchmod` (91), `readlinkat` (267). `stat`/`lstat`/`fstat` используют ядровый `struct stat`. `open` переводит `O_*` в `openat(AT_FDCWD)`. `fcntl` - через syscall 72, поддержать `F_DUPFD` и `F_GETFL`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_file`
Expected: exit 0, stdout `ok file`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_file.c
git commit -m "libc: add file I/O"
```

## Task 6: stdio - FILE, потоки и базовый вывод

**Files:**
- Create: `src/libgs_rt/include/stdio.h`
- Create: `src/libgs_rt/src/stdio/file.c`
- Modify: `src/libgs_rt/src/os/linux/syscalls.c` (exit со сбросом)
- Create: `test/freestanding/t_stdio.c`

**Interfaces:**
- Consumes: `open/read/write/close/lseek` (Task 5), `malloc/free` (Task 4).
- Produces: `typedef struct gs_file FILE`; `extern FILE *stdin, *stdout, *stderr`; `fopen/fdopen/fclose/fread/fwrite/fflush/ferror/fputc/fputs/setvbuf/flockfile/funlockfile/getc_unlocked`; `_IONBF`, `EOF`; `void exit(int)` со `fflush(NULL)`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdio.h>
int main(void) {
    FILE *f = fopen("t_stdio.tmp", "w");
    if (!f) return 1;
    if (fputs("line\n", f) == EOF || fputc('x', f) != 'x') return 2;
    if (fclose(f) != 0) return 3;
    f = fopen("t_stdio.tmp", "r");
    char b[16];
    if (fread(b, 1, 6, f) != 6 || b[0] != 'l') return 4;
    if (ferror(f)) return 5;
    fclose(f);
    FILE *o = fopen("t_stdio.tmp2", "w");
    if (!o) return 6;
    if (setvbuf(o, 0, _IONBF, 0)) return 7;
    flockfile(o);
    if (fwrite("zz", 1, 2, o) != 2) { funlockfile(o); return 8; }
    funlockfile(o);
    fclose(o);
    fputs("ok stdio\n", stdout);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_stdio`
Expected: FAIL, `fopen` не определён.

- [ ] **Step 3: Реализовать stdio**

`FILE` хранит fd, флаги, буфер, длину, позицию и спинлок. `stdout`/`stderr` по умолчанию небуферизованы, `stdin` буферизуется по требованию. `fread/fwrite` работают блоками, `fflush` сбрасывает буфер, `setvbuf(_IONBF)` отключает буфер. `exit` вызывает `fflush(NULL)` и затем `exit_group`. `flockfile`/`funlockfile` берут спинлок потока, `getc_unlocked` читает из буфера без блокировки.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_stdio`
Expected: exit 0, stdout `ok stdio`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_stdio.c
git commit -m "libc: add stdio streams"
```

## Task 7: Форматтер printf

**Files:**
- Create: `src/libgs_rt/src/stdio/printf.c`
- Modify: `src/libgs_rt/include/stdio.h`
- Create: `test/freestanding/t_printf.c`

**Interfaces:**
- Consumes: `FILE`, `fwrite`, `stdout` (Task 6).
- Produces: `int printf(const char*,...)`; `int fprintf(FILE*,const char*,...)`; `int snprintf(char*,size_t,const char*,...)`; `int vsnprintf(char*,size_t,const char*,va_list)`; `int vfprintf(FILE*,const char*,va_list)`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdio.h>
#include <string.h>
int main(void) {
    char b[128];
    snprintf(b, sizeof b, "%d %u %x %o %c %s", -7, 7u, 0x2au, 36u, 'z', "q");
    if (strcmp(b, "-7 7 2a 44 z q")) return 1;
    snprintf(b, sizeof b, "%lld %llu %ld", -9000000000LL, 9000000000ULL, 123456789L);
    if (strcmp(b, "-9000000000 9000000000 123456789")) return 2;
    snprintf(b, sizeof b, "%.*s", 3, "abcdef");
    if (strcmp(b, "abc")) return 3;
    if (snprintf(0, 0, "%s", "abc") != 3) return 4;
    snprintf(b, sizeof b, "%.2f", 3.14159);
    if (strcmp(b, "3.14")) return 5;
    snprintf(b, sizeof b, "%+06d|%8.3f", 42, 3.14159);
    if (strcmp(b, "+00042|   3.142")) return 6;
    snprintf(b, sizeof b, "%p", (void *)0x1234);
    if (strcmp(b, "0x1234")) return 7;
    snprintf(b, sizeof b, "%e", 1000.0);
    if (strcmp(b, "1.000000e+03")) return 8;
    printf("ok printf\n");
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_printf`
Expected: FAIL, `snprintf` не определён.

- [ ] **Step 3: Реализовать форматтер**

Разбор флагов `-+ #0`, ширины, точности и `*`, длины `h/hh/l/ll/z`. Конверсии `%d %i %u %x %X %o %c %s %p %f %e %g`; `%n` не поддерживать. Целые - делением; float - через масштабирование и округление, базовая точность. Собственный вывод не должен зависеть от libc; проверить, что `nm -u` не содержит `snprintf`/`__*_chk`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_printf`
Expected: exit 0, stdout `ok printf`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_printf.c
git commit -m "libc: add the printf formatter"
```

## Task 8: Каталоги и qsort

**Files:**
- Create: `src/libgs_rt/include/dirent.h`
- Create: `src/libgs_rt/src/os/linux/dir.c`
- Create: `src/libgs_rt/src/core/qsort.c`
- Create: `test/freestanding/t_dir.c`

**Interfaces:**
- Consumes: `openat/read/close` (Task 5), `malloc/free` (Task 4).
- Produces: `DIR*`, `struct dirent`, `opendir/readdir/closedir`; `void qsort(void*,size_t,size_t,int(*)(const void*,const void*))`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int cmp(const void *a, const void *b) {
    return *(const int*)a - *(const int*)b;
}
int main(void) {
    mkdir("t_dir.d", 0755);
    int fd = open("t_dir.d/a", O_CREAT | O_WRONLY, 0644);
    if (fd < 0) return 1;
    close(fd);
    DIR *d = opendir("t_dir.d");
    if (!d) return 2;
    int seen = 0;
    struct dirent *e;
    while ((e = readdir(d))) if (!strcmp(e->d_name, "a")) seen = 1;
    closedir(d);
    if (!seen) return 3;
    int v[5] = {3, 1, 4, 2, 0};
    qsort(v, 5, sizeof v[0], cmp);
    if (v[0] != 0 || v[4] != 4) return 4;
    write(1, "ok dir\n", 7);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_dir`
Expected: FAIL, `opendir` не определён.

- [ ] **Step 3: Реализовать каталоги и qsort**

`opendir` открывает `openat(AT_FDCWD, path, O_RDONLY|O_DIRECTORY)`, `readdir` вызывает `getdents64` (217) и возвращает все записи, включая `.` и `..`; фильтрация - на вызывающем. `qsort` - quicksort с медианой из трёх и вставками на малых отрезках.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_dir`
Expected: exit 0, stdout `ok dir`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_dir.c
git commit -m "libc: add directory iteration and qsort"
```

## Task 9: Время, окружение и процесс

**Files:**
- Create: `src/libgs_rt/include/time.h`, `src/libgs_rt/include/sys/resource.h`, `src/libgs_rt/include/sys/random.h`, `src/libgs_rt/include/sched.h`
- Modify: `src/libgs_rt/include/stdlib.h`, `src/libgs_rt/src/os/linux/syscalls.c`
- Create: `src/libgs_rt/src/os/linux/time.c`, `env.c`, `process.c`
- Create: `test/freestanding/t_time.c`

**Interfaces:**
- Consumes: `__gs_syscall6`, `environ` из crt0.
- Produces: `clock_gettime`, `nanosleep`, `time`; `getpid`, `getppid`; `extern char **environ`, `getenv`; `sysconf(_SC_PAGESIZE,_SC_NPROCESSORS_ONLN)`; `sched_yield`; `getentropy`; `getrlimit(RLIMIT_STACK)`; `rand/srand`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdlib.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
int main(void) {
    struct timespec a, b;
    if (clock_gettime(CLOCK_MONOTONIC, &a)) return 1;
    nanosleep(&(struct timespec){0, 10000000}, 0);
    if (clock_gettime(CLOCK_MONOTONIC, &b)) return 2;
    if (b.tv_nsec == a.tv_nsec && b.tv_sec == a.tv_sec) return 3;
    if (getpid() <= 0) return 4;
    if (!getenv("GS_TEST_ENV")) return 5;
    if (sysconf(_SC_PAGESIZE) < 4096) return 6;
    unsigned char r[16];
    if (getentropy(r, sizeof r)) return 7;
    srand(1);
    int x = rand();
    srand(1);
    if (rand() != x) return 8;
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl)) return 9;
    write(1, "ok time\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `GS_TEST_ENV=1 python3 test/freestanding/run.py --fixture t_time`
Expected: FAIL, `clock_gettime` не определён.

- [ ] **Step 3: Реализовать слой**

`clock_gettime` - syscall 228, `nanosleep` - 35, `time` - 201 (или через `clock_gettime`), `getpid` - 39, `getppid` - 110, `getentropy` - `getrandom` (318), `getrlimit` - 97. `sysconf(_SC_PAGESIZE)` берёт `AT_PAGESZ` из auxv, сохранённого crt0 (Task 1), иначе 4096; `_SC_NPROCESSORS_ONLN` - `sched_getaffinity` (204). `rand` - LCG, `srand` задаёт состояние. `environ` сохраняет crt0 (Task 1).

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `GS_TEST_ENV=1 python3 test/freestanding/run.py --fixture t_time`
Expected: exit 0, stdout `ok time`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_time.c
git commit -m "libc: add time, environment and process calls"
```

## Task 10: Сигналы и setjmp

**Files:**
- Create: `src/libgs_rt/include/signal.h`, `src/libgs_rt/include/setjmp.h`
- Create: `src/libgs_rt/arch/x86_64/sigreturn.S`, `setjmp.S`
- Create: `src/libgs_rt/src/os/linux/signal.c`
- Create: `test/freestanding/t_signal.c`

**Interfaces:**
- Consumes: syscalls, TLS/errno.
- Produces: `sigaction`, `sigaltstack`, `raise`, `kill`, `sigemptyset`, `sigaddset`, `sigprocmask`, `sigset_t`, `siginfo_t`, `stack_t`, `SA_SIGINFO`, `SA_ONSTACK`, `SA_RESTORER`, `SIGSTKSZ`; `jmp_buf`, `setjmp`, `_setjmp`, `longjmp`, `_longjmp`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <setjmp.h>
#include <signal.h>
#include <unistd.h>
static volatile int hit;
static void on_usr1(int sig) { (void)sig; hit = 1; }
int main(void) {
    struct sigaction sa;
    sa.sa_handler = on_usr1;
    sa.sa_flags = SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGUSR1, &sa, 0)) return 1;
    if (raise(SIGUSR1) || !hit) return 2;
    static char alt[8192];
    stack_t ss = { .ss_sp = alt, .ss_size = sizeof alt, .ss_flags = 0 };
    if (sigaltstack(&ss, 0)) return 3;
    static jmp_buf jb;
    if (!_setjmp(jb)) _longjmp(jb, 1);
    write(1, "ok signal\n", 10);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_signal`
Expected: FAIL, `sigaction` не определён.

- [ ] **Step 3: Реализовать сигналы**

`rt_sigaction` (13) с ядровым `struct sigaction`; при `SA_RESTORER` подставить `__gs_restore_rt` из `sigreturn.S` (`mov $15,%rax; syscall`), иначе добавить флаг и трамплин сами. `rt_sigprocmask` (14), `sigaltstack` (131), `kill` (62), `raise` через `tgkill`/`kill`. `setjmp.S` сохраняет `rbx, rbp, r12-r15, rsp, rip`; `_longjmp` возвращает 1; `setjmp`/`longjmp` - обёртки без маски.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_signal`
Expected: exit 0, stdout `ok signal`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_signal.c
git commit -m "libc: add signals and setjmp"
```

## Task 11: pthread - создание, TLS, join, detached

**Files:**
- Create: `src/libgs_rt/include/pthread.h`
- Create: `src/libgs_rt/src/thread/pthread.c`
- Create: `src/libgs_rt/src/thread/deferred.c`
- Modify: `src/libgs_rt/src/thread/tcb.h`
- Modify: `src/libgs_rt/src/thread/tls.c`
- Create: `test/freestanding/t_thread.c`

**Interfaces:**
- Consumes: TLS/TCB, mmap, malloc, syscalls.
- Produces: `pthread_t` (указатель на TCB), `pthread_attr_t`, `pthread_create/join/detach/self/equal/exit`, `pthread_attr_init/destroy/setdetachstate/setstacksize/getstacksize`, `size_t __gs_deferred_count(void)`, `void __gs_deferred_drain(void)`; прототипы обоих `__gs_deferred_*` объявлены в `pthread.h`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
static __thread int mine;
static int done;
static void *work(void *arg) {
    mine = (int)(long)arg;
    return (void *)(long)(mine * 2);
}
static void *detached_work(void *arg) {
    (void)arg;
    __atomic_fetch_add(&done, 1, __ATOMIC_SEQ_CST);
    return 0;
}
int main(void) {
    pthread_t t[32];
    for (long i = 0; i < 8; i++)
        if (pthread_create(&t[i], 0, work, (void *)i)) return 1;
    for (long i = 0; i < 8; i++) {
        void *r = 0;
        if (pthread_join(t[i], &r) || (long)r != i * 2) return 2;
    }
    pthread_attr_t da;
    pthread_attr_init(&da);
    pthread_attr_setdetachstate(&da, PTHREAD_CREATE_DETACHED);
    for (int i = 0; i < 32; i++)
        if (pthread_create(&t[i], &da, detached_work, 0)) return 3;
    while (__atomic_load_n(&done, __ATOMIC_ACQUIRE) < 32) sched_yield();
    __gs_deferred_drain();
    if (__gs_deferred_count() != 0) return 4;
    pthread_attr_destroy(&da);
    write(1, "ok thread\n", 10);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_thread`
Expected: FAIL, `pthread_create` не определён.

- [ ] **Step 3: Реализовать pthread**

`pthread_create`: `mmap` стек 8 MiB плюс guard `PROT_NONE`, `mmap` TCB плюс TLS-блок, копия исходного `.tdata`, `clone` с флагами из дизайна, `CLONE_SETTLS` на TCB, `CLONE_CHILD_CLEARTID` на `ctid`. `pthread_exit` пишет `ctid=0` и `futex wake`. `join` ждёт `ctid`, возвращает результат. `detach` помечает поток detached; detached-поток перед `exit` кладёт стек и TCB в список отложенного освобождения; список разбирается в `pthread_create` и `pthread_exit`. `self` читает `fs:0`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_thread`
Expected: exit 0, stdout `ok thread`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_thread.c
git commit -m "libc: add pthread create, join and TLS"
```

## Task 12: Синхронизация

**Files:**
- Modify: `src/libgs_rt/include/pthread.h`
- Modify: `src/libgs_rt/src/thread/tcb.h`
- Modify: `src/libgs_rt/src/thread/tls.c`
- Create: `src/libgs_rt/src/thread/sync.c`
- Create: `test/freestanding/t_sync.c`

**Interfaces:**
- Consumes: futex, TCB, pthread core.
- Produces: `pthread_mutex_t`, `pthread_cond_t`, `PTHREAD_MUTEX_INITIALIZER`, `PTHREAD_COND_INITIALIZER`; `mutex_init/destroy/lock/trylock/unlock`; `cond_init/destroy/wait/timedwait/signal/broadcast`; `condattr_init/setclock/destroy`; `pthread_once`; `pthread_key_create/get/set/delete`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <pthread.h>
#include <time.h>
#include <unistd.h>
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t c = PTHREAD_COND_INITIALIZER;
static int counter, ready;
static void *bump(void *arg) {
    (void)arg;
    pthread_mutex_lock(&m);
    counter++;
    ready = 1;
    pthread_cond_signal(&c);
    pthread_mutex_unlock(&m);
    return 0;
}
int main(void) {
    pthread_t t;
    if (pthread_create(&t, 0, bump, 0)) return 1;
    pthread_mutex_lock(&m);
    while (!ready) pthread_cond_wait(&c, &m);
    pthread_mutex_unlock(&m);
    pthread_join(t, 0);
    if (counter != 1) return 2;
    pthread_mutex_lock(&m);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_nsec += 10000000;
    if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
    int rc = pthread_cond_timedwait(&c, &m, &ts);
    pthread_mutex_unlock(&m);
    if (rc != 110) return 3;
    write(1, "ok sync\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_sync`
Expected: FAIL, `pthread_mutex_lock` не определён.

- [ ] **Step 3: Реализовать синхронизацию**

Мьютекс: 32-битное futex-слово, `lock` - CAS, `unlock` - обмен и `FUTEX_WAKE`. Cond: счётчик последовательности и число ожидающих; `signal` будит одного, `broadcast` всех, `wait` добавляет ожидающего и `FUTEX_WAIT` на счётчике; `timedwait` - `FUTEX_WAIT_BITSET` с абсолютным `CLOCK_MONOTONIC`, по таймауту вернуть `ETIMEDOUT` (110). `once` - атомарное состояние. Ключи TLS - массив указателей в TCB, `key_create` выдаёт индекс с деструктором.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_sync`
Expected: exit 0, stdout `ok sync`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_sync.c
git commit -m "libc: add mutexes, condvars and pthread keys"
```

## Task 13: Атрибуты стека для runtime

**Files:**
- Create: `src/libgs_rt/src/thread/stackattr.c`
- Modify: `src/libgs_rt/include/pthread.h`
- Modify: `src/libgs_rt/arch/x86_64/start.c`
- Create: `test/freestanding/t_stackattr.c`

**Interfaces:**
- Consumes: TCB, pthread core, `getrlimit`.
- Produces: `pthread_getattr_np(pthread_t, pthread_attr_t*)`, `pthread_attr_getstack(const pthread_attr_t*, void**, size_t*)`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <pthread.h>
#include <stddef.h>
#include <unistd.h>
int main(void) {
    pthread_attr_t a;
    void *lo = 0;
    size_t size = 0;
    if (pthread_getattr_np(pthread_self(), &a)) return 1;
    if (pthread_attr_getstack(&a, &lo, &size)) return 2;
    if (!lo || size < 4096) return 3;
    pthread_attr_destroy(&a);
    write(1, "ok stackattr\n", 13);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_stackattr`
Expected: FAIL, `pthread_getattr_np` не определён.

- [ ] **Step 3: Реализовать атрибуты**

TCB хранит `stack_lo` и `stack_hi`. Для главного потока crt0 записывает `hi = stack_top`, `lo = hi - min(RLIMIT_STACK, 8 MiB)`; для worker - границы mmap-блока. `pthread_getattr_np` заполняет attr этими значениями, `attr_getstack` возвращает `lo` и `hi - lo`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_stackattr`
Expected: exit 0, stdout `ok stackattr`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_stackattr.c
git commit -m "libc: add pthread stack attributes"
```

## Task 14: Ядро математики

**Files:**
- Create: `src/libgs_rt/include/math.h`
- Create: `src/libgs_rt/src/math/core.c`
- Create: `test/freestanding/t_math.c`

**Interfaces:**
- Produces: `fabs/fabsf`, `copysign/copysignf`, `floor/floorf`, `ceil/ceilf`, `trunc/truncf`, `round/roundf`, `fmod/fmodf`, `sqrt/sqrtf`, `fma/fmaf`, `frexp/frexp`, `ldexp/ldexp`, `isinf`, `isnan`, `INFINITY`, `NAN`. Объявления transcendental-функций из `runtime_ext.h` присутствуют в `math.h`, реализации - этап S3.

- [ ] **Step 1: Написать падающий тест**

```c
#include <math.h>
#include <unistd.h>
int main(void) {
    if (fabs(-2.5) != 2.5 || fabsf(-2.5f) != 2.5f) return 1;
    if (floor(2.9) != 2.0 || ceil(2.1) != 3.0 || trunc(-2.9) != -2.0) return 2;
    if (round(2.5) != 3.0 || copysign(2.0, -1.0) != -2.0) return 3;
    if (fmod(7.0, 3.0) != 1.0 || fmodf(7.0f, 3.0f) != 1.0f) return 4;
    if (sqrt(9.0) != 3.0 || sqrtf(9.0f) != 3.0f) return 5;
    if (fma(2.0, 3.0, 4.0) != 10.0) return 6;
    double m; int e;
    if (frexp(8.0, &e) != 0.5 || e != 4) return 7;
    if (ldexp(0.5, 4) != 8.0) return 8;
    if (!isinf(1.0 / 0.0) || isnan(0.0 / 0.0)) return 9;
    write(1, "ok math\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_math`
Expected: FAIL, `math.h` нет или `sqrt` не определён.

- [ ] **Step 3: Реализовать ядро**

`fabs/copysign/floor/ceil/trunc/round` - битовые операции над `double`/`float` без вызовов libm. `sqrt/sqrtf` - инструкции `sqrtsd`/`sqrtss` через inline asm. `fma/fmaf` - `vfmadd` при наличии FMA (проверка CPUID), иначе программная реализация с документированной погрешностью; корректное одинарное округление на всех путях - этап S3. `fmod` - цикл вычитания по частному. `frexp/ldexp` - манипуляция экспонентой. `isinf/isnan` - проверка битов. `-ffp-contract=off`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_math`
Expected: exit 0, stdout `ok math`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/t_math.c
git commit -m "libc: add the math core"
```

## Task 15: Компиляция runtime против libgs_rt

**Files:**
- Modify: `test/freestanding/run.py` (режим `--compile-runtime`)
- Modify: `src/libgs_rt/include/*` по мере нехватки объявлений
- Create: `src/libgs_rt/src/os/linux/dlfcn.c` (заглушки `dlopen/dlsym/dlerror` с `RTLD_*`)

**Interfaces:**
- Consumes: все заголовки и символы Task 1-14.
- Produces: успешная компиляция `goose --emit-runtime` с freestanding-флагами; список `nm -u` без glibc-специфичных имён; `dlopen`/`dlsym`/`dlerror` возвращают ошибку и не тянут libdl.

- [ ] **Step 1: Написать падающий тест**

```python
def compile_runtime_case(goose, cc, include, workdir):
    src = workdir / "runtime.c"
    run([goose, "--emit-runtime", src])
    obj = workdir / "runtime.o"
    run([cc, *FREESTANDING_CFLAGS, "-nostdinc",
         "-isystem", gcc_include(cc), "-isystem", include,
         "-c", src, "-o", obj])
    syms = run(["nm", "-u", obj])[1]
    for bad in ("__libc_start_main", "__tls_get_addr", "__uflow", "__stack_chk_fail"):
        require(bad not in syms, f"{bad} in runtime object")
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --compile-runtime`
Expected: FAIL: нет `sys/mman.h`, `dlfcn.h`, `sys/syscall.h` или в объекте есть glibc-имена.

- [ ] **Step 3: Довести заголовки**

Добавить `sys/mman.h`, `dlfcn.h` (заглушки `dlopen/dlsym/dlerror` с `RTLD_*`), `sys/syscall.h`; `math.h`, `dirent.h`, `setjmp.h`, `sys/random.h` уже созданы ранее. Никаких `__*_chk` и glibc-внутренних макросов. Если runtime использует GNU-расширение, реализовать его в libgs_rt, а не патчить runtime.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --compile-runtime`
Expected: PASS, объект собран, запрещённых имён нет.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_rt test/freestanding/run.py
git commit -m "libc: compile the goose runtime freestanding"
```

## Task 16: Линковка runtime и goose-приложение с памятью и I/O

**Files:**
- Create: `test/freestanding/t_app_io.goose`
- Modify: `test/freestanding/run.py` (режим `--goose-apps`)
- Modify: `src/libgs_rt` по результатам линковки

**Interfaces:**
- Consumes: собранный runtime, `libgs_rt.a`, `crt0.o`, профиль Task 2.
- Produces: `goose build --freestanding t_app_io.goose`; статический бинарник; вывод `ok app-io`.

- [ ] **Step 1: Написать падающий тест**

```goose
import std;
import os;
fn main() {
    var data: u8[>..] = [];
    data.append("hi");
    if !write_file("t_app_io.tmp", data) { write_stdout("FAIL write\n"); exit(1); }
    var back: u8[>..] = [];
    if !read_file("t_app_io.tmp", back) || back.len != 2 { write_stdout("FAIL read\n"); exit(1); }
    if !delete_file("t_app_io.tmp") { write_stdout("FAIL delete\n"); exit(1); }
    write_stdout("ok app-io\n");
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --goose-apps`
Expected: FAIL, линковка не находит символы libgs_rt или runtime.

- [ ] **Step 3: Довести линковку**

Линковать `crt0.o`, объект программы, runtime-объект, `libgs_rt.a`; проверить, что в командной строке есть `-Wl,--gc-sections`, а объект программы и runtime собраны с `-ffunction-sections`. При нехватке символов добавить реализацию или убедиться, что недостижимое удаляется. Проверить порядок архивов и отсутствие системных `-lm/-pthread/-ldl`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --goose-apps --check-elf`
Expected: exit 0, stdout `ok app-io`, ELF-проверки проходят.

- [ ] **Step 5: Коммит**

```bash
git add test/freestanding src/libgs_rt
git commit -m "libc: link the runtime into a freestanding goose app"
```

## Task 17: Goose-приложение с потоками

**Files:**
- Create: `test/freestanding/t_app_threads.goose`
- Modify: `test/freestanding/run.py` (второе приложение)

**Interfaces:**
- Consumes: `thread_spawn/thread_wait`, pthread и TLS из Task 11-13.
- Produces: goose-приложение, которое запускает воркеров, ждёт их и печатает `ok app-threads`.

- [ ] **Step 1: Написать падающий тест**

```goose
import std;
import os;
struct Job { n: i32 }
struct Result { sum: i32 }
thread_fn worker() {
    loop {
        let j = qget<Job>();
        guard j.n >= 0 else { break; }
        var acc: i32 = 0;
        for i in 0..j.n { acc += i; }
        qput(Result { sum: acc });
    }
}
fn main() {
    qput(Job { n: 10 });
    qput(Job { n: 20 });
    qput(Job { n: -1 });
    qput(Job { n: -1 });
    let a = thread_spawn(worker);
    let b = thread_spawn(worker);
    if !thread_wait(a) || !thread_wait(b) { write_stdout("FAIL threads\n"); exit(1); }
    let r1 = qget<Result>();
    let r2 = qget<Result>();
    let ok = (r1.sum == 45 && r2.sum == 190) || (r1.sum == 190 && r2.sum == 45);
    if !ok { write_stdout("FAIL results\n"); exit(1); }
    write_stdout("ok app-threads\n");
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --goose-apps --fixture t_app_threads`
Expected: FAIL на линковке или на TLS worker-потока.

- [ ] **Step 3: Довести потоки**

Проверить `pthread_create` из runtime, TLS worker-потоков, `thread_wait` и освобождение отсоединённых стеков. Исправить найденные расхождения в libgs_rt, не в runtime.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --goose-apps --fixture t_app_threads --check-elf`
Expected: exit 0, stdout `ok app-threads`, ELF-проверки.

- [ ] **Step 5: Коммит**

```bash
git add test/freestanding
git commit -m "libc: run goose threads freestanding"
```

## Task 18: Приёмка и CI

**Files:**
- Create: `test/freestanding/check.py`
- Modify: `test/run_tests.py:1528` (исключить `freestanding`)
- Modify: `.github/workflows/ci.yml` (Linux-job `freestanding`)
- Modify: `test/freestanding/run.py` (флаг `--chroot`, `--manifest`)

**Interfaces:**
- Consumes: артефакты Task 1-17, `libgs_rt.sym`.
- Produces: `python3 test/freestanding/check.py --exe build/goose`; CI-job, который падает на любой регрессии.

- [ ] **Step 1: Написать падающий тест**

```python
def hermetic_case(prog, manifest, expected):
    require(statically_linked(prog))
    require(no_dynamic_symbols(prog))
    require(no_glibc_markers(prog))
    got = defined_symbols(prog)
    extra = got - set(load(manifest))
    extra = {s for s in extra
             if s not in {"_start", "main", "__gs_start_c", "__bss_start", "_edata", "_end"}
             and not s.startswith(("gs_", "__gs_"))
             and not s.endswith("_g")}
    require(not extra, f"symbols not from libgs_rt: {extra}")
    require(run_in_chroot(prog, only=prog).stdout == expected)
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/check.py --exe build/goose`
Expected: FAIL, `check.py` нет или остаток символов не пуст.

- [ ] **Step 3: Реализовать приёмку**

`check.py`: `file`, `readelf -l/-d/-h`, `nm -D`, `nm -u`; `nm -g --defined-only` по программе, вычитание `libgs_rt.sym`, символов `gs_*`/`gs_rt_start_*`, `_start`, `main`, `*_g` и линкерных `__bss_start/_edata/_end`; остаток обязан быть пустым. Поиск `__libc_start_main`, `_dl_`, `__tls_get_addr`, `GLIBC_`. Путь к `libgs_rt.sym` - из каталога `--exe` или `GOOSE_LIBGS_RT_SYM`, не жёстко `build/`. Chroot через `unshare -r -m -p -f` с fallback на sudo `chroot`; `strace` разбирать по PID: после `execve("/prog")` ни один успешный `openat` этого PID с путём `^/(lib|usr/lib)` недопустим. Для `ulimit -v 256M` использовать фикстуру с локальным массивом 80 KB: `--stack-reserve 64K` даёт код 1 и строку `"data stack overflow ... past the 64 KB reserved for it"`, default 2G под тем же лимитом даёт код 0 (деградация резерва без паники). `check.py` вызывает `run.py` для всех `t_*.c` и обоих goose-приложений. В `test/run_tests.py:1528` добавить `"freestanding"` в tuple. В `ci.yml` добавить job `freestanding` на ubuntu: собрать `libgs_rt`, `t_app_io`, `t_app_threads`, запустить `check.py`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/check.py --exe build/goose`
Expected: PASS, оба приложения и все C-фикстуры проходят герметичную проверку.

- [ ] **Step 5: Коммит**

```bash
git add test/freestanding test/run_tests.py .github/workflows/ci.yml
git commit -m "ci: add the freestanding acceptance job"
```

## Task 19: Доставка и документация профиля

**Files:**
- Modify: `scripts/package_release.py` (копировать `libgs_rt.a`, `crt0.o`, `src/libgs_rt/include/` в `out/libgs_rt/`)
- Modify: `docs/command_line.md` (флаг, требования, ограничения)
- Modify: `docs/implementation.md` (профиль и libgs_rt)
- Modify: `docs/testing.md` (job и check.py)
- Modify: `docs/design/freestanding_libgs_rt.md` (статус и ссылки на реализацию)

**Interfaces:**
- Consumes: реализованный профиль.
- Produces: релизный набор, в котором `goose --freestanding build` находит `libgs_rt.a`, `crt0.o` и заголовки рядом с компилятором; документация, по которой пользователь может собрать freestanding-программу без чтения кода.

- [ ] **Step 1: Написать падающий тест**

```python
def docs_case(package_dir):
    text = read("docs/command_line.md")
    require("--freestanding" in text)
    require("libgs_rt" in text)
    for name in ("libgs_rt.a", "crt0.o"):
        require((Path(package_dir) / "libgs_rt" / name).exists(), name)
    require((Path(package_dir) / "libgs_rt" / "include" / "stdio.h").exists())
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --docs`
Expected: FAIL, флага нет в документации и/или в релизном наборе нет `libgs_rt/`.

- [ ] **Step 3: Доставить артефакты и описать профиль**

`scripts/package_release.py` копирует `libgs_rt.a`, `crt0.o` и `src/libgs_rt/include/` в `out/libgs_rt/` рядом с `goose`; компилятор ищет их по `GOOSE_LIBGS_RT_PATH`/`GOOSE_LIBGS_RT_CRT0`/`GOOSE_LIBGS_RT_INCLUDE` и рядом с бинарником. В `command_line.md`: что делает флаг, какие платформы, какие ограничения (без `--shared`, JIT, dynamic externs, native-пакетов), как проверить независимость. В `implementation.md`: два слоя библиотеки, crt0/TLS, pthread. В `testing.md`: `check.py` и CI-job. В дизайне обновить статус.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --docs --package DIR`
Expected: PASS, артефакты и документация на месте.

- [ ] **Step 5: Коммит**

```bash
git add docs scripts/package_release.py test/freestanding/run.py
git commit -m "docs: describe and ship the freestanding profile"
```

## Self-Review

- Покрытие спецификации: задачи 1-19 покрывают S1-S2 дизайна; S3 (полный POSIX, transcendental-математика, ARM) - отдельные планы. Приёмка - Task 18, доставка и документация - Task 19.
- Все шаги имеют проверяемый результат; каждый коммит содержит одну задачу.
- Интерфейсы Task 1-13 используются последующими задачами; имена совпадают.
- Review Focus покрыт тестами: TLS (Task 3, 11), сигналы (Task 10), отсоединённые потоки (Task 11), stdio (Task 6-7), замыкание линковки (Task 15, 18).
