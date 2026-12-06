# libgs_c: план закрытия отложенных Minor (группа 1)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Закрыть отложенные Minor из финального ревью `libgs_c`: усилить свойства selftest, сделать math-гейт устойчивым к сокращению корпуса и граничным правилам, вычистить гигиену харнесса, диагностику манифеста и релизную проверку лицензий.

> **Статус:** исполнен 2026-11-26; отчёты в `.superpowers/sdd/2026-11-26-libgs_c-minor-hardening/`; закрыт (хардненинг гейтов). Чекбоксы шагов не отмечены задним числом - фактическое состояние см. в отчётах задач.

**Architecture:** Только тесты, тестовый стенд, CMake-диагностика и документация; библиотека и её ABI не меняются. Шесть независимых задач: math-гейт, свойства selftest, устойчивость selftest, гигиена `run.py`/`check.py`, манифест/релиз/CI, финальные документы. Ветка `freestanding-libc`, база `249dacdc`.

**Tech Stack:** C11 (фикстуры), Python 3 (run.py, check.py, mathcheck.py), CMake/Ninja, GitHub Actions, Linux x86-64.

**Spec:** `docs/design/freestanding_libgs_c_s3_remainder.md`; финальное ревью и триаж Minor - `.superpowers/sdd/2026-11-25-libgs_c-s3-remainder/progress.md`.

## Global Constraints

- Только Linux x86-64; freestanding-флаги и линковка не меняются; логика и ABI библиотеки не правятся (допустимы только комментарии и диагностика сборки).
- `posix_selftest` остаётся 114 символов и тем же набором `POSIX_SYMBOLS`; новые проверки не добавляют и не убирают ok-строки; новый временный файл `_IOFBF`-пробы добавляется в `cleanup()`.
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
- Modify: `test/freestanding/math_cases.h` (переименование float-кейса, docstring бинарных таблиц)
- Modify: `test/freestanding/check.py` (вызов самотеста до math-гейта)
- Modify: `docs/design/freestanding_libgs_c_s3_remainder.md` (§4.2: одна фраза про полосу для width 64 - `hi=DBL_MAX` внутри полосы, `hi=inf` только на точном конце)

**Interfaces:**
- Consumes: `mathcheck.compare(ours, reference, width, limit)`; выходы `run.py --math-accuracy`.
- Produces: `math_case_counts.txt` (строки `<function> <count>`); `mathcheck_selftest.py` с exit 0/1 и печатью PASS/FAIL.

- [x] **Step 1: Написать падающий самотест**

`mathcheck_selftest.py` вызывает `mathcheck.compare` на синтетических парах:
`ref == max` (ours=max PASS, ours=inf FAIL); `ref = max + 0.5*ulp` (max и inf PASS); `ref = max + 0.5*ulp + eps` (только inf); `ref < 2^-1074` (0 и min PASS, 2*min FAIL, чужой знак FAIL); `ref = 2^-1074` (общая ветка, 0 = 1 ULP); NaN-класс; inf с неверным знаком. Плюс три пробы счётчиков: (а) на текущем коде `math_case_counts.txt` отсутствует -> `--check` FAIL (RED для Step 3); (б) регрессионная проба - из /tmp-копии выходов удалены все строки одной REQUIRED-функции -> FAIL (сейчас это ловит `require_functions`/корпусное сравнение; проба фиксирует покрытие); (в) счётчик одной функции ниже записанного -> FAIL (на текущем коде FAIL, т.к. файла нет).
Синтетические пары подаются в `compare` напрямую как кортежи состояния (`("normal", sign, Fraction)`, `"zero"`, `"inf"`, `"nan"`), а не через `reference_entry`: пара hi+lo не может представить `2^-1075`. Запустить: `python3 test/freestanding/mathcheck_selftest.py`; Expected: граничные проверки PASS, проба счётчиков FAIL (текущий `--check` про неё не знает — это RED для Step 3).

- [x] **Step 2: Реализовать самотест**

Файл без внешних зависимостей, `from mathcheck import compare, FLT_MAX, ...` через `sys.path.insert(0, HERE)`; каждая проверка печатает `PASS <name>`/`FAIL <name>`; exit 1 при любом FAIL. Добавить в `check.py` вызов до `math_accuracy_check` (subprocess, `RuntimeError` при ненулевом коде).

- [x] **Step 3: Счётчики кейсов**

Счётчики собираются отдельно от ULP-максимумов: `measure()` возвращает `(measured, counts, problems)`, где `counts = {name: len(случаев функции)}`; оба потребителя (`check()` и `--record`) получают третий элемент. `check_case_counts(counts, path)` падает на трёх пробах из Step 1: файл отсутствует, REQUIRED-функция без строки, счётчик ниже записанного. `--record` пишет `math_case_counts.txt` (строки `<name> <count>`, сортировка по имени). Интеграционная RED-проба: `--record` на полном корпусе, затем удалить один кейс из `math_cases.h`, пересобрать выходы и вызвать только `--check` (без `--record`) - FAIL по счётчику; порядок важен, потому что `--record` переписывает счётчик вниз.

- [x] **Step 4: Порядок baseline и docstring**

`record()` пишет имена в `sorted(order)` после комментариев; повторный `--record` идемпотентен. Переименование float-кейса `dbmax_dbmax` -> `fltmax_fltmax` (имена таблиц независимы); docstring-комментарий бинарных таблиц: `atan2(y, x)`, `pow(base, exp)`, `hypot(a, b)`. В docstring `mathcheck.py` убрать разорванную строку и записать исправленную формулировку: эмиттер округляет эталон к nearest, поэтому точка внутри полосы печатается как `hi=DBL_MAX` с конечным положительным `lo`, точный конец `max+ulp/2` округляется к inf и даёт непригодную пару, в корпусе double таких случаев нет, а правило проверяется синтетически на обеих сетках; полоса точно представима только для float.

- [x] **Step 5: Проверить и commit**

```bash
python3 test/freestanding/mathcheck_selftest.py
python3 test/freestanding/run.py --math-accuracy --out /tmp/gs-math-min
python3 test/freestanding/mathcheck.py --out /tmp/gs-math-min --baseline test/freestanding/math_ulp_baseline.txt --record
python3 test/freestanding/mathcheck.py --out /tmp/gs-math-min --baseline test/freestanding/math_ulp_baseline.txt --check
python3 test/freestanding/check.py --exe build/goose
```

Expected: self-test PASS (включая три пробы счётчиков); `--check` PASS; baseline отсортирован, счётчики записаны; `git diff` по baseline пересмотрен вручную (корпусное расширение не двигает максимумы молча); `check.py` зелёный. Commit `test: harden the math gate and its baseline`.

---

### Task 2: Свойства selftest

**Files:**
- Modify: `test/freestanding/posix_selftest.c`

**Interfaces:**
- Consumes: существующие группы и имена `ok`-строк; набор `POSIX_SYMBOLS` не меняется.
- Produces: те же 114 ok-строк с более сильными свойствами.

- [x] **Step 1: Усилить свойства**

- `setvbuf` (_IONBF): после `fputc('Z')` открыть файл вторым fd и прочитать байт **до** `fclose`; контраст `_IOFBF`: до `fflush` байта не видно.
- `calloc`: `malloc(16*sizeof(unsigned))` -> заполнить `0xFF` -> `free` -> `calloc(16, sizeof(unsigned))` -> все нули.
- `lstat`: перенести проверку после создания `pst-sym.lnk` (сейчас `lstat` стоит раньше ссылки): `lstat` даёт `S_IFLNK`, `stat` - цель; `POSIX_SYMBOLS` не меняется.
- `kill`: после `raise` сбросить `signal_count`, вызвать `kill(getpid(), SIGUSR1)` в однопоточном месте и требовать `signal_count == 1`.
- `pthread_cond_wait`: рабочий возвращает код через `pthread_exit((void *)(long)rc)`; `join` проверяет `retval == 0`.
- `pthread_attr_getdetachstate`: свежий `attr` читается как `PTHREAD_CREATE_JOINABLE` до `setdetachstate`.
- `getppid`: `ppid > 0 || getpid() == 1`, плюс `ppid != getpid()` и повторный вызов даёт то же значение.
- `syscall`: хвостовые аргументы `(long)0`, не `0`.
- `sizeof`-тавтологии (`errno`, `environ`, `sigset_t`) заменить на runtime-свойства: `environ != NULL` и содержит запись с `GS_POSIX_MARKER=gs-posix`; `errno` через failing syscall: `open("pst-nosuch.tmp", O_RDONLY)` возвращает -1 и `errno == ENOENT`; `sigset_t`: заполнить сырые байты (`memset(&set, 0xff, sizeof set)` через `unsigned long`-прокладку), `sigemptyset(&set)` обнуляет - сравнение `memcmp` с нулевым набором; `sigismember` в libgs_c нет и не добавляется.

- [x] **Step 2: Проверить**

```bash
python3 test/freestanding/run.py --fixture posix_selftest --exe /tmp/gs-posix-min
python3 test/freestanding/check.py --exe build/goose
```

Expected: `run.py` печатает одну PASS-строку; счётчик 114 уникальных ok-строк берётся из `check.py`; `POSIX_SYMBOLS` без изменений; chroot PASS. Commit `test: strengthen the posix selftest properties`.

---

### Task 3: Устойчивость selftest

**Files:**
- Modify: `test/freestanding/posix_selftest.c`
- Modify: `src/libgs_c/include/pthread.h` (block comment: getdetachstate hands the state back)

**Interfaces:**
- Consumes: те же ok-строки; `pthread_attr_getdetachstate`.
- Produces: отсутствие hang-путей в selftest.

- [x] **Step 1: Condvar timeout path**

Если `created_all`, но `bcast_waiters < 3` после опроса: под `mutex_bcast` поднять `bcast_abort = 1`, вызвать `pthread_cond_broadcast`, unlock, join. Рабочие перед ожиданием под мьютексом проверяют `bcast_abort` и выходят; строка `cond_broadcast` печатает FAIL по флагу, а не вешает набор.

- [x] **Step 2: Detach-then-join окно**

Рабочий ставит `detach_ready = 1` под `mutex_detach` непосредственно перед длинным (200 мс) `nanosleep`; main ждёт флаг в цикле `lock -> check -> unlock -> nanosleep` (wait_count_locked-стиль, лимит 1 с), затем `pthread_detach`, затем короткий `nanosleep` и `join` с ожиданием `EINVAL`. Это исключает освобождение TCB до detach; сон рабочего удлиняется до 200 мс, чтобы окно не зависело от планировщика.

- [x] **Step 3: Флаги и мелочи**

- Флаги, читаемые из обработчика, - `volatile sig_atomic_t`; кросс-поточные флаги - `volatile int` с комментарием «no atomics in libgs_c; the mutex orders the handshake»; опрос - через существующий хелпер `wait_for(volatile int *flag)` с внутренним лимитом 1 с.
- Watchdog для pause-протокола не вводится: `alarm`/`SIGALRM`/`SYS_alarm` в libgs_c нет, а добавлять их - изменение ABI вне плана; страховкой служат таймауты харнесса (`run_and_check` 60 с, chroot 60 с) и конверсия `TimeoutExpired` -> FAIL из Task 4.
- Маска сигналов: третий `sigprocmask(SIG_BLOCK, &empty, &final)` и проверка `(final & SIGUSR1-bit) == 0` (восстановление наблюдаемо).
- `key_dtor_value`: квалификатор `static void *` (volatile стоит не на том объекте).
- `fdopen`-ветка: при `ff == NULL && fd >= 0` закрыть `fd`.
- `pthread_attr_getdetachstate` в `pthread.h`: добавить в блочный комментарий, что геттер отдаёт сохранённое состояние.
- `trylock`: если пробный захват ошибочно удался, печатать FAIL и выйти из ветки без unlock чужого мьютекса; при штатном `EBUSY` main не держит мьютекс.
- `pthread_key_*`: `getspecific`-строка выполняется только при `key_create == 0` (`kc == 0 && ...`).
- `cleanup()`: добавить `rmdir("pst-empty.d")` и `unlink("pst-file.tmp")`; `mkdir("pst-empty.d")` сохраняет допуск `0 || EEXIST`, но дополнительно проверяет `S_ISDIR` по `stat`.
- `join_worker_returned` после `pthread_exit` оставить с комментарием «belt-and-braces: noreturn, оптимизатор может выкинуть при -O0».

- [x] **Step 4: Стресс-проверка**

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

- [x] **Step 1: `--exe` у гейтов**

`check.py` вычисляет `std_exe = os.path.join(BUILD, "goose")`; если `os.path.abspath(args.exe) != std_exe`, `profile_check`/`compile_runtime_check`/`math_accuracy_check` падают с `RuntimeError("--exe must be build/goose for the freestanding gates; ...")`. Обновить docstring `check.py`: math-гейт также зависит от `build/libgs_c.a` и `build/crt0.o`.

- [x] **Step 2: Таймауты**

Все точки `subprocess.run` в `run.py` и `check.py` прогоняются через один хелпер с таймаутом и `except subprocess.TimeoutExpired -> RuntimeError("<what> timed out after Ns")`: `run_and_check`, `run_fixture`/`build`, `goose_apps_case`, math-варианты, `docs_case`, а в `check.py` - `run()` (chroot 60 с, profile/runtime 1200 с, math 1800/300 с). `check.py` уже импортирует `run.py`, хелпер живёт в `run.py` и переиспользуется.

- [x] **Step 3: Покрытие приложений и stdout**

`check.py`: `UNCOVERED_APPS` вычислять в `main()` и падать через `require`, а не трейсбеком на импорте. В `math_accuracy_check` печатать stdout `run.py` (как у profile/runtime).

- [x] **Step 4: Комментарии и мёртвые ветки `run.py`**

`GS_POSIX_MARKER` остаётся безусловной записью (фикстура требует ровно `gs-posix`, унаследованное чужое значение сломало бы её); комментарий переписывается: «the harness plants the marker, overriding an inherited value». `run_fixture`: `parent = os.path.dirname(target)` без `or "."`. Убрать комментарий про «build directory» в export-режиме, заменить на «build to the exact path OUT and keep the binary».

- [x] **Step 5: Проверить и commit**

```bash
python3 test/freestanding/run.py --fixture t_forexit --exe /tmp/gs-fexit
python3 test/freestanding/check.py --exe build/goose
mkdir -p /tmp/gs-other && cp build/goose build/libgs_c.sym /tmp/gs-other/
python3 test/freestanding/check.py --exe /tmp/gs-other/goose 2>&1 | grep -c "must be build/goose"
```

Expected: PASS на штатном пути; нестандартный `--exe` отвергнут с внятным сообщением (валидация `--exe` в `main()` переносится выше проверки манифеста); `run.py --fixture` ловит `RuntimeError` хелпера таймаута и печатает FAIL. Commit `test: harden the freestanding harness diagnostics`.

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

- [x] **Step 1: CMake-проверка**

`cmake/libgs_c_sym_check.cmake` получает `-DSYM=${CMAKE_BINARY_DIR}/libgs_c.sym` и `-DARCHIVE=$<TARGET_FILE:libgs_c>`; логика: `if(NOT EXISTS "${SYM}")` -> `message(FATAL_ERROR "libgs_c.sym is missing; run: rm <ARCHIVE> && cmake --build build")`; `if(NOT "${SYM}" IS_NEWER_THAN "${ARCHIVE}")` -> FATAL_ERROR "libgs_c.sym is stale; ..." (равные таймстампы tolerated: IS_NEWER_THAN истинно при равенстве). В `CMakeLists.txt`: `add_custom_target(libgs_c-sym-check ALL COMMAND ${CMAKE_COMMAND} -DSYM=... -DARCHIVE=$<TARGET_FILE:libgs_c> -P ...)` плюс `add_dependencies(libgs_c-sym-check libgs_c)`; комментарий исправить: манифест читает только `check.py`. Проверки: удалить `build/libgs_c.sym` при актуальном архиве -> `cmake --build build` падает с сообщением; восстановление - `rm build/libgs_c.a && cmake --build build` (POST_BUILD перегенерирует и архив, и манифест); «полная сборка восстанавливает файл» не заявляется.

- [x] **Step 2: release.yml**

На Linux-release job после `package_release.py` добавить шаг с `if: runner.os == 'Linux'` и командой `python test/freestanding/run.py --docs --package "$PWD/dist/${{ env.RELEASE_NAME }}"` - абсолютный путь обязателен: `docs_case` запускает packaged goose с `cwd=tempdir`, и относительный путь ломает `subprocess`. Проверить локально на свежем пакете: относительный путь -> отказ, абсолютный -> PASS.

- [x] **Step 3: CI timeout и commit**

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

- [x] **Step 1: Документы**

Обновить три файла: описание `mathcheck_selftest.py`, `math_case_counts.txt`, правила «baseline + счётчики», ограничение `--exe` у гейтов, 45-минутный timeout. В ledger вычеркнуть закрытые Minor, оставить остаток.

- [x] **Step 2: Финальный прогон**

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
- Вне плана остаются (осознанно, с причиной): `format-deep-blocks`; S4 и target-as-data; подпись релиза; untracked-каталоги; per-case ULP-максимумы (только счётчики кейсов); добавление `FD_CLOEXEC` в `fcntl.h` и содержание `strerror`; `Counter`-дедупликация ok-строк; переименование бинарных аргументов в коде (только комментарий); `count()==0` против неявного drain (брификсный протокол).
