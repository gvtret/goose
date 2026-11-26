# libgs_c: план закрытия отложенных Minor (группа 1)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Закрыть отложенные Minor из финального ревью `libgs_c`: усилить свойства selftest, сделать math-гейт устойчивым к сокращению корпуса и граничным правилам, вычистить гигиену харнесса, диагностику манифеста и релизную проверку лицензий.

**Architecture:** Только тесты, тестовый стенд, CMake-диагностика и документация; библиотека и её ABI не меняются. Шесть независимых задач: math-гейт, свойства selftest, устойчивость selftest, гигиена `run.py`/`check.py`, манифест/релиз/CI, финальные документы. Ветка `freestanding-libc`, база `249dacdc`.

**Tech Stack:** C11 (фикстуры), Python 3 (run.py, check.py, mathcheck.py), CMake/Ninja, GitHub Actions, Linux x86-64.

**Spec:** `docs/design/freestanding_libgs_c_s3_remainder.md`; финальное ревью и триаж Minor - `.superpowers/sdd/2026-11-25-libgs_c-s3-remainder/progress.md`.

## Global Constraints

- Только Linux x86-64; freestanding-флаги и линковка не меняются; библиотека `libgs_c` и её ABI в этом плане не правятся.
- `posix_selftest` остаётся 114 символов и тем же набором `POSIX_SYMBOLS`; новые проверки не добавляют и не убирают ok-строки.
- `mathcheck.py`: порог 2 ULP, `tanh`/`tanhf` 3, glibc-сигнал 4; метрика ULP не меняется.
- Все результаты математики - только битами; baseline остаётся источником истины.
- Код и комментарии английские, документация русская (кроме файлов, которые уже английские по конвенции репозитория).
- Один коммит на задачу; subject <=72 символов, пустая строка, <=2 предложений тела. Команды проверки - в шагах задач.
- Не трогать `.worktrees/format-deep-blocks`; не сливать и не пушить.

## Review Focus

- `mathcheck` boundary self-test должен ловить ошибки правил overflow/underflow независимо от корпуса.
- Per-function case-count guard должен ловить удаление кейса, а не только функции.
- Condvar timeout path не должен превращаться в зависание; detach-then-join не должен гонять освобождённый TCB.
- `--exe` у гейтов: нестандартный компилятор не должен давать ложный PASS.
- Манифест: ручное удаление `libgs_c.sym` должно давать внятную диагностику.
- `release.yml` должен проверять лицензии и layout пакета, а не только собирать его.

---

### Task 1: Math-гейт - граничный самотест, счётчики кейсов, порядок baseline

**Files:**
- Create: `test/freestanding/mathcheck_selftest.py`
- Create: `test/freestanding/math_case_counts.txt`
- Modify: `test/freestanding/mathcheck.py` (`--record` пишет счётчики; `--check` сверяет; сортировка baseline; docstring)
- Modify: `test/freestanding/check.py` (вызов самотеста до math-гейта)
- Modify: `docs/design/freestanding_libgs_c_s3_remainder.md` (§4.2: одна фраза про недостижимость inf-полосы для width 64)

**Interfaces:**
- Consumes: `mathcheck.compare(ours, reference, width, limit)`; выходы `run.py --math-accuracy`.
- Produces: `math_case_counts.txt` (строки `<function> <count>`); `mathcheck_selftest.py` с exit 0/1 и печатью PASS/FAIL.

- [ ] **Step 1: Написать падающий самотест**

`mathcheck_selftest.py` вызывает `mathcheck.compare` на синтетических парах:
`ref == max` (ours=max PASS, ours=inf FAIL); `ref = max + 0.5*ulp` (max и inf PASS); `ref = max + 0.5*ulp + eps` (только inf); `ref < 2^-1074` (0 и min PASS, 2*min FAIL, чужой знак FAIL); `ref = 2^-1074` (общая ветка, 0 = 1 ULP); NaN-класс; inf с неверным знаком. Плюс проба счётчиков: при отсутствии `math_case_counts.txt` вызов `mathcheck.py --check` должен завершиться ненулевым кодом. Запустить: `python3 test/freestanding/mathcheck_selftest.py`; Expected: граничные проверки PASS, проба счётчиков FAIL (текущий `--check` про неё не знает — это RED для Step 3).

- [ ] **Step 2: Реализовать самотест**

Файл без внешних зависимостей, `from mathcheck import compare, FLT_MAX, ...` через `sys.path.insert(0, HERE)`; каждая проверка печатает `PASS <name>`/`FAIL <name>`; exit 1 при любом FAIL. Добавить в `check.py` вызов до `math_accuracy_check` (subprocess, `RuntimeError` при ненулевом коде).

- [ ] **Step 3: Счётчики кейсов**

В `measure()` собирать `{name: len(cases)}`. `--record` пишет `math_case_counts.txt` рядом с baseline (строки `<name> <count>`, сортировка по имени). `--check` падает, если файла нет, если для `REQUIRED`-функции нет строки, или счётчик меньше записанного. Проверить, что удаление одного кейса из `math_cases.h`/выходов даёт FAIL.

- [ ] **Step 4: Порядок baseline и docstring**

`record()` пишет имена в `sorted(order)` после комментариев; повторный `--record` идемпотентен. В docstring `mathcheck.py` убрать разорванную строку и добавить: «для width 64 полоса `(max, max+ulp/2]` недостижима: эталон печатает hi=inf выше DBL_MAX; правило остаётся для float».

- [ ] **Step 5: Проверить и commit**

```bash
python3 test/freestanding/mathcheck_selftest.py
python3 test/freestanding/run.py --math-accuracy --out /tmp/gs-math-min
python3 test/freestanding/mathcheck.py --out /tmp/gs-math-min --baseline test/freestanding/math_ulp_baseline.txt --record
python3 test/freestanding/mathcheck.py --out /tmp/gs-math-min --baseline test/freestanding/math_ulp_baseline.txt --check
python3 test/freestanding/check.py --exe build/goose
```

Expected: self-test PASS; `--check` PASS; baseline отсортирован, счётчики записаны; `check.py` зелёный. Commit `test: harden the math gate and its baseline`.

---

### Task 2: Свойства selftest

**Files:**
- Modify: `test/freestanding/posix_selftest.c`

**Interfaces:**
- Consumes: существующие группы и имена `ok`-строк; набор `POSIX_SYMBOLS` не меняется.
- Produces: те же 114 ok-строк с более сильными свойствами.

- [ ] **Step 1: Усилить свойства**

- `setvbuf` (_IONBF): после `fputc('Z')` открыть файл вторым fd и прочитать байт **до** `fclose`; контраст `_IOFBF`: до `fflush` байта не видно.
- `calloc`: `malloc(16*sizeof(unsigned))` -> заполнить `0xFF` -> `free` -> `calloc(16, sizeof(unsigned))` -> все нули.
- `lstat`: проверить `pst-sym.lnk` (ссылка уже создаётся): `lstat` даёт `S_IFLNK`, `stat` - цель.
- `kill`: после `raise` сбросить `signal_count`, вызвать `kill(getpid(), SIGUSR1)` в однопоточном месте и требовать `signal_count == 1`.
- `pthread_cond_wait`: рабочий возвращает код через `pthread_exit((void *)(long)rc)`; `join` проверяет `retval == 0`.
- `pthread_attr_getdetachstate`: свежий `attr` читается как `PTHREAD_CREATE_JOINABLE` до `setdetachstate`.
- `getppid`: `ppid > 0 || getpid() == 1` (0 допустим только для PID 1 namespace).
- `syscall`: хвостовые аргументы `(long)0`, не `0`.
- `sizeof`-тавтологии (`errno`, `environ`, `sigset_t`) заменить на runtime-свойства: `environ != NULL` и содержит `GS_POSIX_MARKER`; `errno = 0; errno` читается обратно; `sigemptyset` + `sigismember` для `SIGUSR1`.

- [ ] **Step 2: Проверить**

```bash
python3 test/freestanding/run.py --fixture posix_selftest --exe /tmp/gs-posix-min
python3 test/freestanding/check.py --exe build/goose
```

Expected: 115 строк (114 + финальная), `POSIX_SYMBOLS` без изменений; chroot PASS. Commit `test: strengthen the posix selftest properties`.

---

### Task 3: Устойчивость selftest

**Files:**
- Modify: `test/freestanding/posix_selftest.c`
- Modify: `src/libgs_c/include/pthread.h` (block comment: getdetachstate hands the state back)

**Interfaces:**
- Consumes: те же ok-строки; `pthread_attr_getdetachstate`.
- Produces: отсутствие hang-путей в selftest.

- [ ] **Step 1: Condvar timeout path**

Если `created_all`, но `bcast_waiters < 3` после опроса: под `mutex_bcast` поднять `bcast_abort = 1`, вызвать `pthread_cond_broadcast`, unlock, join. Рабочие перед ожиданием под мьютексом проверяют `bcast_abort` и выходят; строка `cond_broadcast` печатает FAIL по флагу, а не вешает набор.

- [ ] **Step 2: Detach-then-join окно**

Рабочий ставит `detach_ready = 1` непосредственно перед длинным `nanosleep`; main под мьютексом ждёт `detach_ready` (таймаут 1 с), затем `pthread_detach`, затем короткий `nanosleep` и `join` с ожиданием `EINVAL`. Это исключает освобождение TCB до detach.

- [ ] **Step 3: Флаги и мелочи**

- Флаги, читаемые из обработчика, - `volatile sig_atomic_t`; кросс-поточные флаги - `volatile int` с комментарием «no atomics in libgs_c; the mutex orders the handshake».
- `pthread_attr_getdetachstate` в `pthread.h`: добавить в блочный комментарий, что геттер отдаёт сохранённое состояние.
- `trylock`: при успешном пробном захвате main разблокирует мьютекс до join.
- `pthread_key_*`: `getspecific`-строка выполняется только при `key_create == 0` (`kc == 0 && ...`).
- `cleanup()`: добавить `rmdir("pst-empty.d")` и `unlink("pst-file.tmp")`; `mkdir("pst-empty.d")` проверять по коду возврата.
- Удалить `join_worker_returned` после `pthread_exit` (noreturn) или пометить его как запасной при `-O0`.

- [ ] **Step 4: Стресс-проверка**

```bash
for i in $(seq 100); do python3 test/freestanding/run.py --fixture posix_selftest --exe /tmp/gs-posix-$i >/dev/null || exit 1; done
python3 test/freestanding/check.py --exe build/goose
```

Expected: 100/100 PASS, полный гейт зелёный. Commit `test: remove the selftest hang paths`.

---

### Task 4: Гигиена `run.py` и `check.py`

**Files:**
- Modify: `test/freestanding/run.py`
- Modify: `test/freestanding/check.py`

**Interfaces:**
- Consumes: `--exe` у `check.py`; `run.py --profile/--compile-runtime/--math-accuracy`.
- Produces: явный отказ вместо ложного PASS; `TimeoutExpired` -> FAIL; полный stdout math-гейта.

- [ ] **Step 1: `--exe` у гейтов**

`check.py` вычисляет `std_exe = os.path.join(BUILD, "goose")`; если `os.path.abspath(args.exe) != std_exe`, `profile_check`/`compile_runtime_check`/`math_accuracy_check` падают с `RuntimeError("--exe must be build/goose for the freestanding gates; ...")`. Обновить docstring `check.py`: math-гейт также зависит от `build/libgs_c.a` и `build/crt0.o`.

- [ ] **Step 2: Таймауты**

`run.py`: обернуть `subprocess.run` в `run_and_check`, `goose_apps_case`, `run_fixture` и math-варианты: `try/except subprocess.TimeoutExpired` -> `RuntimeError("<stem> timed out after 60s")` / `fail(...)`.

- [ ] **Step 3: Покрытие приложений и stdout**

`check.py`: `UNCOVERED_APPS` вычислять в `main()` и падать через `require`, а не трейсбеком на импорте. В `math_accuracy_check` печатать stdout `run.py` (как у profile/runtime).

- [ ] **Step 4: Комментарии и мёртвые ветки `run.py`**

`env.setdefault("GS_POSIX_MARKER", "gs-posix")` вместо безусловной записи; комментарий про наследование становится верным. `run_fixture`: `parent = os.path.dirname(target)` без `or "."`. Убрать комментарий про «build directory» в export-режиме, заменить на «build to the exact path OUT and keep the binary».

- [ ] **Step 5: Проверить и commit**

```bash
python3 test/freestanding/run.py --fixture t_forexit --exe /tmp/gs-fexit
python3 test/freestanding/check.py --exe build/goose
mkdir -p /tmp/gs-other && cp build/goose /tmp/gs-other/goose
python3 test/freestanding/check.py --exe /tmp/gs-other/goose 2>&1 | head -3   # ожидаемый отказ
```

Expected: PASS на штатном пути; нестандартный `--exe` отвергнут с внятным сообщением. Commit `test: harden the freestanding harness diagnostics`.

---

### Task 5: Манифест, релиз и CI

**Files:**
- Create: `cmake/libgs_c_sym_check.cmake`
- Modify: `src/libgs_c/CMakeLists.txt` (ALL-цель проверки; исправить комментарий: манифест читает только `check.py`)
- Modify: `.github/workflows/release.yml` (Linux-шаг: `run.py --docs --package` после упаковки)
- Modify: `.github/workflows/ci.yml` (job `freestanding`: `timeout-minutes: 45`)

**Interfaces:**
- Consumes: `libgs_c.sym` POST_BUILD; пакет `scripts/package_release.py`.
- Produces: диагностика удалённого/протухшего манифеста; релизный гейт лицензий.

- [ ] **Step 1: CMake-проверка**

`cmake/libgs_c_sym_check.cmake` получает `-DSYM=... -DARCHIVE=...`; `if(NOT EXISTS SYM)` -> `message(FATAL_ERROR "libgs_c.sym is missing; rebuild libgs_c")`; `if(ARCHIVE IS_NEWER_THAN SYM)` -> FATAL_ERROR с тем же советом. В `CMakeLists.txt`: `add_custom_target(libgs_c-sym-check ALL COMMAND ${CMAKE_COMMAND} -DSYM=... -DARCHIVE=... -P ...)`. Проверить: удалить `build/libgs_c.sym`, `cmake --build build` падает с сообщением; полная сборка восстанавливает файл.

- [ ] **Step 2: release.yml**

На Linux-release job после `package_release.py` добавить `python test/freestanding/run.py --docs --package dist/<RELEASE_NAME>` (только там, где собирается `libgs_c`). Проверить локально на свежем пакете.

- [ ] **Step 3: CI timeout и commit**

`ci.yml`: `timeout-minutes: 45`. Commit `build: diagnose the manifest and gate release licenses`.

---

### Task 6: Документы и ledger

**Files:**
- Modify: `docs/design/freestanding_libgs_c_s3_remainder.md` (§4.2/§4.3: счётчики кейсов, граничный самотест, устойчивость selftest)
- Modify: `docs/testing.md` (новые проверки: mathcheck_selftest, math_case_counts, 45-минутный CI-job)
- Modify: `docs/command_line.md` (кратко: baseline + счётчики кейсов; `--exe`-ограничение гейтов)
- Modify: `.superpowers/sdd/2026-11-25-libgs_c-s3-remainder/progress.md` (закрытые пункты и остаток)

**Interfaces:**
- Consumes: результаты Tasks 1-5.
- Produces: документация, совпадающая с кодом.

- [ ] **Step 1: Документы**

Обновить три файла: описание `mathcheck_selftest.py`, `math_case_counts.txt`, правила «baseline + счётчики», ограничение `--exe` у гейтов, 45-минутный timeout. В ledger вычеркнуть закрытые Minor, оставить остаток.

- [ ] **Step 2: Финальный прогон**

```bash
cmake --build build -j8
python3 test/freestanding/check.py --exe build/goose
rm -rf /tmp/gs-pkg-min && python3 scripts/package_release.py --build build --out /tmp/gs-pkg-min
python3 test/freestanding/run.py --docs --package /tmp/gs-pkg-min
python3 test/run_tests.py --exe build/goose --profile baseline --cc native -j8
```

Expected: `PASS freestanding acceptance`, `--docs` PASS, hosted без новых провалов (известный `FAIL format` - waiver). Commit `docs: record the minor-hardening gate`.

---

## Self-Review

- Spec coverage: каждый отложенный Minor группы 1 имеет задачу: math-границы/счётчики (Task 1), свойства selftest (Task 2), hang-пути (Task 3), харнесс (Task 4), манифест/релиз/CI (Task 5), документы (Task 6).
- Каждая задача имеет падающий/проверяемый тест, команду и commit.
- Имена согласованы: `mathcheck_selftest.py`, `math_case_counts.txt`, `libgs_c-sym-check`, `--exe`-ограничение.
- Вне плана остаются: `format-deep-blocks`, S4, release-подпись, untracked-каталоги, per-case ULP-максимумы.
