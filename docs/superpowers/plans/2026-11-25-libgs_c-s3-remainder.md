# libgs_c: план остатка S3 (математика, posix_selftest, интеграция)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Определить в `libgs_c.a` все 40 transcendental-символов, которыми пользуется runtime, с проверенным допуском ULP, и покрыть таблицу 6 дизайна v1 одним `posix_selftest`, включая goose-приложение с математикой без системной libc.

> **Статус:** исполнен 2026-11-26; отчёты в `.superpowers/sdd/2026-11-25-libgs_c-s3-remainder/`; закрыт (musl-математика, selftest). Чекбоксы шагов не отмечены задним числом - фактическое состояние см. в отчётах задач.

**Architecture:** Две фазы в одном плане. Фаза A вендорит и адаптирует 71 файл musl 1.2.5 в `src/libgs_c/math/musl/`, добавляет их в `libgs_c` и строит трёхсторонний ULP-компаратор (freestanding, glibc-сигнал, 80-bit `long double` эталон). Фаза B расширяет `run.py`/`check.py`, добавляет `posix_selftest` по группам таблицы 6 и закрывает интеграцию, лицензии, документацию и CI.

**Tech Stack:** C11 и x86-64, C++20 для компилятора, CMake/Ninja, Python 3 для стенда, gcc/clang, musl 1.2.5, Linux x86-64.

**Spec:** `docs/design/freestanding_libgs_c_s3_remainder.md`

## Global Constraints

- Только Linux x86-64; ARM/aarch64, macOS, Windows и bare-metal - вне плана.
- Флаги `libgs_c`: `-std=c11 -ffreestanding -fno-builtin -fno-stack-protector -U_FORTIFY_SOURCE -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-unwind-tables -fcf-protection=none -fno-ident -ftls-model=local-exec -ffunction-sections -fdata-sections -ffp-contract=off -Wall -Wextra`, заголовки `-nostdinc -isystem <cc-include> -isystem src/libgs_c/include`; `-mfma` и `-march=native` запрещены.
- Линковка программ: `-nostdlib -nostartfiles -static -no-pie -Wl,-e,_start -Wl,--build-id=none -Wl,--gc-sections`; без libc, libm и libgcc.
- Новые `.c` добавляются в `src/libgs_c/CMakeLists.txt:50-77`; `src/libgs_c/math/musl` входит в приватный include каталог, `include/` остаётся публичным слоем.
- Результаты математики передаются только битами: `%016llx` для `double`, `%08x` для `float`; `%a`, `%g`, `%e` в доказательстве не используются.
- ULP: `ulp(ref) = 2^(floor(log2|ref|) - 52)` для `double` и `-23` для `float`, кламп снизу `2^-1074`/`2^-149`; ошибка `|ours - ref| / ulp(ref)`; при `|ref| < 2^-1074` (`2^-149` для `float`) принимаются только 0 и минимальный субнормаль нужного знака.
- Приёмка точности: `measured <= math_ulp_baseline.txt`; по умолчанию 2 ULP, `tanh`/`tanhf` - 3; glibc-сигнал не более 4 ULP.
- `POSIX_SYMBOLS` - литерал в `check.py`, выведенный из таблицы 6 один раз, а не из selftest; одна осмысленная проверка на символ; `E*`/`SA_RESTORER` - exact `static_assert`; `__gs_deferred_*` - отдельный сценарий.
- selftest не требует `/proc`, `/dev` или сети; все функции кроме `main` - `static`.
- Документация и commit-сообщения: документация на русском, код и комментарии на английском; одна тема на коммит.
- Hosted-сборки и `test/run_tests.py` остаются зелёными; `test/run_tests.py` уже исключает каталог `freestanding`.
- musl 1.2.5 tarball: `https://musl.libc.org/releases/musl-1.2.5.tar.gz`, sha256 `a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4`.

## Review Focus

- `features.h`-шим и `hidden`: пустое раскрытие под `#ifndef`, каталог `src/libgs_c/math/musl` в приватном include; иначе data-файлы не компилируются.
- `scalbn`: только musl-файлы, не цикл `ldexp`; иначе субнормали расходятся на 1 ULP.
- `tanh`/`tanhf`: заранее одобренные 3 ULP; все остальные 2.
- Битовый канал: никакой десятичный round-trip; long double эталон как `hi`+`lo` биты.
- `pause`, key-деструктор, `__gs_deferred_*`: сценарии без гонок и без ложных допущений.
- `sudo`-fallback chroot: `GS_POSIX_MARKER` передаётся явно.
- `POSIX_SYMBOLS` не самосертифицируется; `t_forexit` доказывает `_Exit` пустым stdout.
- `t_app_math`: `import math;`, литералы с `.0`, одно неточное значение допуском.

---

## Фаза A: трансцендентная математика

### Task 1: Инфраструктура математики и пилот `sin`/`sinf`

**Files:**
- Create: `src/libgs_c/math/musl/features.h`
- Create: `src/libgs_c/math/musl/libm.h`
- Create: `src/libgs_c/math/musl/sin.c`, `sinf.c`
- Create: `src/libgs_c/math/musl/__sin.c`, `__cos.c`, `__sindf.c`, `__cosdf.c`
- Create: `src/libgs_c/math/musl/__rem_pio2.c`, `__rem_pio2f.c`, `__rem_pio2_large.c`
- Create: `src/libgs_c/math/musl/__math_invalid.c`, `__math_invalidf.c`, `__math_divzero.c`, `__math_divzerof.c`, `__math_oflow.c`, `__math_oflowf.c`, `__math_uflow.c`, `__math_uflowf.c`, `__math_xflow.c`, `__math_xflowf.c`
- Create: `src/libgs_c/math/musl/scalbn.c`, `scalbnf.c`
- Modify: `src/libgs_c/include/math.h` (add `float_t`, `double_t`, `M_PI_2`, `scalbn`, `scalbnf`)
- Modify: `src/libgs_c/CMakeLists.txt` (sources; private include `src/libgs_c/math/musl`)
- Create: `test/freestanding/math_cases.h`
- Create: `test/freestanding/t_mathaccel.c`
- Modify: `test/freestanding/run.py` (mode `--math-accuracy --out DIR`)
- Create: `test/freestanding/mathcheck.py` (ULP comparator and baseline reader)
- Create: `test/freestanding/math_ulp_baseline.txt`

**Interfaces:**
- Consumes: nothing new.
- Produces: `double sin(double)`, `float sinf(float)` from musl; `run.py --math-accuracy --out DIR` builds `DIR/freestanding`, `DIR/hosted`, `DIR/longdouble` and writes the matching `.txt`; `mathcheck.py --out DIR --baseline PATH (--record|--check)`.

Line format produced by `t_mathaccel.c`:
- double mode: `<name> <case> <hex64>`.
- float mode: `<name> <case> <hex32>`.
- long double mode: `<name> <case> <hi_hex64> <lo_hex64>`.

`mathcheck.py`:
- `--record` обновляет baseline измеренными максимумами и печатает их по функциям.
- `--check` требует запись в baseline для каждой функции из freestanding-вывода, падает при отсутствии записи или `measured > baseline`; проверяет glibc-сигнал не более 4 ULP и класс/знак `inf`/`NaN`/нулей.

- [x] **Step 1: Скачать и проверить musl**

```bash
cd /tmp
curl -fsSL https://musl.libc.org/releases/musl-1.2.5.tar.gz -o musl-1.2.5.tar.gz
sha256sum musl-1.2.5.tar.gz   # a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4
tar xzf musl-1.2.5.tar.gz
```

- [x] **Step 2: Написать падающий тест**

Создать `math_cases.h` с макросами `sin`/`sinf` (значения `0.0`, `-0.0`, `0.5`, `1.0`, `-1.0`, `3.14159...`, `1e100`, `1e300`, `-1e300`, `inf`, `nan`, субнормаль), `t_mathaccel.c` с тремя режимами (`GS_MATH_FREESTANDING` по умолчанию, `GS_MATH_GLIBC`, `GS_MATH_LONGDOUBLE`) и `mathcheck.py` с формулой ULP, baseline, glibc-сигналом и проверкой класса/знака.

- [x] **Step 3: Реализовать режим `run.py --math-accuracy`**

Freestanding-вариант собирается существующими `CFLAGS`/`LDFLAGS` с `-DGS_MATH_FREESTANDING`; hosted-варианты - `cc -O2 -DGS_MATH_GLIBC` и `cc -O2 -DGS_MATH_LONGDOUBLE` с `-lm`, без `-nostdinc`. Режим падает, если любая сборка или запуск неуспешны, и пишет три `.txt` в `--out`.

- [x] **Step 4: Убедиться, что тест падает**

```bash
python3 test/freestanding/run.py --math-accuracy --out /tmp/gs-math
```

Expected: FAIL на линковке freestanding-варианта, `undefined reference to 'sin'` и `'sinf'`.

- [x] **Step 5: Добавить заголовки**

В `src/libgs_c/include/math.h` после `NAN`:

```c
typedef float float_t;
typedef double double_t;
#define M_PI_2 1.57079632679489661923
double scalbn(double x, int n);
float scalbnf(float x, int n);
```

- [x] **Step 6: Адаптировать `libm.h` и шим `features.h`**

`src/libgs_c/math/musl/features.h`:

```c
#ifndef GS_MUSL_FEATURES_H
#define GS_MUSL_FEATURES_H
#ifndef hidden
#define hidden
#endif
#endif
```

В копии musl `libm.h`: удалить `#include <endian.h>`, `#include "fp_arch.h"`, все ветки `ldshape`, `fp_barrierl` и прототипы `long double`; добавить `#include <features.h>`; оставить `float_t`/`double_t`, `fp_barrier`, `fp_force_eval`, `eval_as_*`, `predict_*`, `WANT_ROUNDING 1`; локально отключить `-Wunused-but-set-variable` для `fp_force_eval*`.

- [x] **Step 7: Добавить исходники и include в CMake**

В `src/libgs_c/CMakeLists.txt` добавить `target_include_directories(libgs_c PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/math/musl)` и перечислить `math/musl/sin.c`, `sinf.c`, `__sin.c`, `__cos.c`, `__sindf.c`, `__cosdf.c`, `__rem_pio2.c`, `__rem_pio2f.c`, `__rem_pio2_large.c`, `__math_invalid.c`, `__math_invalidf.c`, `__math_divzero.c`, `__math_divzerof.c`, `__math_oflow.c`, `__math_oflowf.c`, `__math_uflow.c`, `__math_uflowf.c`, `__math_xflow.c`, `__math_xflowf.c`, `scalbn.c`, `scalbnf.c`.

- [x] **Step 8: Собрать, записать baseline и проверить**

```bash
cmake --build build -j8
python3 test/freestanding/run.py --math-accuracy --out /tmp/gs-math
python3 test/freestanding/mathcheck.py --out /tmp/gs-math --baseline test/freestanding/math_ulp_baseline.txt --record
python3 test/freestanding/mathcheck.py --out /tmp/gs-math --baseline test/freestanding/math_ulp_baseline.txt --check
nm -u /tmp/gs-math/freestanding   # пусто
```

Expected: `--record` печатает максимумы `sin`/`sinf`; `--check` PASS; класс/знак специальных значений PASS; glibc-сигнал <= 4 ULP; `nm -u` пуст.

- [x] **Step 9: Записать baseline и commit**

`math_ulp_baseline.txt`: шапка с компилятором, флагами и датой, строки `sin <max>`, `sinf <max>`.

```bash
git add src/libgs_c test/freestanding
git commit -m "libc: vendor musl math scaffolding and sin"
```

### Task 2: Остальная тригонометрия

**Files:**
- Create: `src/libgs_c/math/musl/cos.c`, `cosf.c`, `tan.c`, `tanf.c`, `asin.c`, `asinf.c`, `acos.c`, `acosf.c`, `atan.c`, `atanf.c`, `atan2.c`, `atan2f.c`, `__tan.c`, `__tandf.c`
- Modify: `src/libgs_c/CMakeLists.txt` (sources)
- Modify: `test/freestanding/math_cases.h`, `t_mathaccel.c`, `math_ulp_baseline.txt`

**Interfaces:**
- Consumes: `libm.h`, `__rem_pio2*`, `__sin/__cos/__sindf/__cosdf`, `__math_*`, `scalbn` из Task 1.
- Produces: 12 новых символов `cos/cosf/tan/tanf/asin/asinf/acos/acosf/atan/atanf/atan2/atan2f` (всего 14 тригонометрических с `sin`/`sinf`); все в `libgs_c.a`.

- [x] **Step 1: Расширить падающий тест**

Добавить случаи `cos`, `tan`, `asin` (`±1`, значения у границы), `acos`, `atan`, `atan2(0,0)`, `atan2(±inf,±inf)`, большие аргументы и швы сокращения (`3π/4`, `5π/4`, `7π/4`, `9π/4`). Для `atan2` добавить в `math_cases.h` таблицу двухаргументных случаев и поддержку в `t_mathaccel.c`/`mathcheck.py`. Запустить `run.py --math-accuracy`; Expected: FAIL `undefined reference to 'cos'`.

- [x] **Step 2: Копировать файлы и добавить в CMake**

Скопировать 14 файлов из `/tmp/musl-1.2.5/src/math` (12 функций и `__tan`/`__tandf`), перечислить в `CMakeLists.txt`.

- [x] **Step 3: Собрать и проверить**

```bash
cmake --build build -j8
python3 test/freestanding/run.py --math-accuracy --out /tmp/gs-math
python3 test/freestanding/mathcheck.py --out /tmp/gs-math --baseline test/freestanding/math_ulp_baseline.txt --record
python3 test/freestanding/mathcheck.py --out /tmp/gs-math --baseline test/freestanding/math_ulp_baseline.txt --check
```

Expected: все 14 символов PASS; `nm --format=posix build/libgs_c.a | awk '$2=="T"{print $1}'` содержит каждый.

- [x] **Step 4: Обновить baseline и commit**

Добавить строки максимумов; commit `libc: add the musl trigonometry`.

### Task 3: exp/log

**Files:**
- Create: `src/libgs_c/math/musl/exp.c`, `expf.c`, `exp2.c`, `exp2f.c`, `expm1.c`, `expm1f.c`, `log.c`, `logf.c`, `log2.c`, `log2f.c`, `log10.c`, `log10f.c`, `log1p.c`, `log1pf.c`
- Create: `src/libgs_c/math/musl/exp_data.c`, `exp2f_data.c`, `log_data.c`, `log2_data.c`, `log2f_data.c`, `logf_data.c` (и их `.h`)
- Modify: `src/libgs_c/CMakeLists.txt`, `test/freestanding/math_cases.h`, `t_mathaccel.c`, `math_ulp_baseline.txt`

**Interfaces:**
- Consumes: все `__math_*` helpers из Task 1, `scalbn`; data-таблицы.
- Produces: `exp/expf/exp2/exp2f/expm1/expm1f/log/logf/log2/log2f/log10/log10f/log1p/log1pf`.

- [x] **Step 1: Добавить падающие случаи** (`log(0)`, `log(-1)`, `exp(710)`, `exp(-745)`, `expm1` у нуля, `log1p(-1)`, `log2` степени двойки). Expected: FAIL на `undefined reference to 'exp'`.
- [x] **Step 2: Копировать 20 `.c` (14 функций и 6 data-таблиц) и 6 `.h`, добавить в CMake.**
- [x] **Step 3: Собрать, записать и проверить** (`run.py`, затем `mathcheck.py --record`, затем `--check`). Expected: все PASS, ULP <= 2.
- [x] **Step 4: Обновить baseline и commit** `libc: add the musl exp and log family`.

### Task 4: pow, hypot, cbrt

**Files:**
- Create: `src/libgs_c/math/musl/pow.c`, `powf.c`, `pow_data.c`, `powf_data.c`, `hypot.c`, `hypotf.c`, `cbrt.c`, `cbrtf.c` (и `.h` таблиц)
- Modify: CMake, cases, accel, baseline

**Interfaces:**
- Consumes: `exp_data` и `pow_data` для `pow`, `exp2f_data` и `powf_data` для `powf`; `__math_*` из Task 1.
- Produces: `pow/powf/hypot/hypotf/cbrt/cbrtf`.

- [x] **Step 1: Случаи** `pow(0,0)`, `pow(2,10)`, `pow(-2,3)`, `pow(1e300,2)`, `pow(2,-1074)`, `hypot(3,4)`, `hypot(1e300,1e300)`, `cbrt(-8)`. Expected: FAIL `undefined reference to 'pow'`.
- [x] **Step 2: Копировать 8 `.c` и `.h`, добавить в CMake.**
- [x] **Step 3: Собрать, записать и проверить** (`--record`, затем `--check`). Expected: PASS; `pow`/`hypot`/`cbrt` ULP <= 2.
- [x] **Step 4: Baseline и commit** `libc: add musl pow, hypot and cbrt`.

### Task 5: Гиперболические, замыкание 40 символов

**Files:**
- Create: `src/libgs_c/math/musl/sinh.c`, `sinhf.c`, `cosh.c`, `coshf.c`, `tanh.c`, `tanhf.c`, `__expo2.c`, `__expo2f.c`
- Modify: CMake, cases, accel, baseline
- Modify: `docs/design/freestanding_libgs_c_s3_remainder.md` only if a measured exception beyond the spec appears

**Interfaces:**
- Consumes: `exp`, `expm1`, `__math_*`.
- Produces: `sinh/sinhf/cosh/coshf/tanh/tanhf`; all 40 runtime symbols defined.

- [x] **Step 1: Случаи** `sinh(1)`, `sinh(710)`, `cosh(1)`, `cosh(710)`, `tanh(1)`, `tanh(0.1)`, `tanh(0.2)`, `tanh(0.2345)`, `tanh(0.2554)` (зона документированной ошибки musl). Expected: FAIL `undefined reference to 'tanh'`.
- [x] **Step 2: Копировать 8 файлов, добавить в CMake.**
- [x] **Step 3: Собрать и проверить.** Expected: `tanh`/`tanhf` <= 3, остальные <= 2; `mathcheck.py` PASS.
- [x] **Step 4: Проверить замыкание**

```bash
nm --format=posix build/libgs_c.a | awk '$2=="T"{print $1}' | sort -u > /tmp/gs-syms
for s in sin cos tan asin acos atan atan2 exp log log2 log10 pow hypot cbrt exp2 expm1 log1p sinh cosh tanh; do
  grep -qx "$s" /tmp/gs-syms || echo "MISSING $s"
  grep -qx "${s}f" /tmp/gs-syms || echo "MISSING ${s}f"
done
```

Expected: пусто.

- [x] **Step 5: Baseline (`--record`, затем `--check`) и commit** `libc: complete the musl transcendental set`.

### Task 6: goose-приложение с математикой

**Files:**
- Create: `test/freestanding/t_app_math.goose`
- Modify: `test/freestanding/run.py` (`GOOSE_EXPECTED`)
- Modify: `test/freestanding/check.py` (`APPS`/`APP_OUTPUT` или общий список)

**Interfaces:**
- Consumes: `stdlib/math.goose`; runtime `gs_sin...`; libgs_c math из Tasks 1-5.
- Produces: приложение, печатающее `ok app-math\n`.

- [x] **Step 1: Написать приложение (ожидаемо падающее)**

```goose
import std;
import math;
import os;

fn main() {
    if sin(0.0) != 0.0 || cos(0.0) != 1.0 || pow(2.0, 10.0) != 1024.0 ||
       hypot(3.0, 4.0) != 5.0 {
        write_stdout("FAIL math identities\n");
        exit(1);
    }
    if !(sin(1.0) > 0.8414 && sin(1.0) < 0.8415) {
        write_stdout("FAIL math value\n");
        exit(1);
    }
    write_stdout("ok app-math\n");
}
```

Запустить `goose build --freestanding test/freestanding/t_app_math.goose`; Expected: PASS after Task 5 (до Task 5 - FAIL `undefined reference to 'sin'`).

- [x] **Step 2: Добавить в harness**

`run.py`: `GOOSE_EXPECTED["t_app_math"] = "ok app-math\n"`; `check.py`: `APPS` и `APP_OUTPUT` включают `t_app_math`.

- [x] **Step 3: Проверить**

```bash
python3 test/freestanding/run.py --goose-apps
python3 test/freestanding/check.py --exe build/goose
```

Expected: `PASS t_app_math: ok app-math`; ELF/манифест/chroot/strace PASS.

- [x] **Step 4: Commit** `test: add the freestanding math application`.

### Task 7: Лицензии, провенанс, упаковка

**Files:**
- Create: `third_party/musl/COPYRIGHT` (текст MIT из musl 1.2.5)
- Create: `third_party/musl/NOTICE` (агрегированные уведомления Sun и Arm из 49 заголовков)
- Create: `third_party/musl/README` (версия 1.2.5, URL, sha256, 71 файл, список адаптаций)
- Modify: `scripts/package_release.py` (`LICENSE_NAME` включает `COPYRIGHT` и `NOTICE`)
- Modify: `test/freestanding/run.py --docs` (проверка `licenses/musl/COPYRIGHT` и `NOTICE`)
- Modify: `docs/design/freestanding_libgs_c.md` (провенанс и статус S3)
- Modify: `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`

**Interfaces:**
- Consumes: 71 вендоренных файла.
- Produces: релизный пакет с `licenses/musl/{COPYRIGHT,NOTICE}`; документация о допуске, `errno`, baseline-only.

- [x] **Step 1: Написать падающий тест упаковки**

Расширить `run.py --docs --package DIR`: требовать `licenses/musl/COPYRIGHT` и `licenses/musl/NOTICE`. Собрать пакет и запустить:

```bash
rm -rf /tmp/gs-pkg && python3 scripts/package_release.py --build build --out /tmp/gs-pkg
python3 test/freestanding/run.py --docs --package /tmp/gs-pkg
```

Expected: FAIL `release package lacks licenses/musl/NOTICE`.

- [x] **Step 2: Создать файлы лицензий**

`COPYRIGHT` - дословный MIT-текст musl; `NOTICE` - уведомления Sun (31 файл) и Arm (18 файлов), извлечённые из заголовков; `README` - провенанс, версия, sha256, список 71 файла и адаптаций.

- [x] **Step 3: Расширить упаковку**

`LICENSE_NAME = re.compile(r"^(LICEN[CS]E|COPYING|COPYRIGHT|NOTICE|RELICENSING)", re.IGNORECASE)`.

- [x] **Step 4: Документация**

Обновить четыре документа: провенанс (31 Sun + 18 Arm + 22 MIT-only), 2 ULP/3 для `tanh`, 4 ULP glibc-сигнал, `errno` не ставится, baseline-only без `-mfma`/`-march=native`, функции и таблица 6.

- [x] **Step 5: Проверить и commit**

```bash
rm -rf /tmp/gs-pkg && python3 scripts/package_release.py --build build --out /tmp/gs-pkg
python3 test/freestanding/run.py --docs --package /tmp/gs-pkg
```

Expected: PASS, `licenses/musl/COPYRIGHT` и `NOTICE` на месте. Commit `docs: record and ship the musl math provenance`.

---

## Фаза B: posix_selftest и интеграция

### Task 8: Экспорт бинарника фикстуры и `t_forexit`

**Files:**
- Modify: `test/freestanding/run.py` (mode `--fixture NAME --exe OUT`, сохранять бинарник)
- Modify: `test/freestanding/check.py` (список `SELFTEST`, chroot-прогон, сравнение набора строк)
- Create: `test/freestanding/t_forexit.c`

**Interfaces:**
- `run.py --fixture X --exe OUT`: собирает и запускает фикстуру, требует код 0 и `EXPECTED`, оставляет `OUT`.
- `check.py` получает `run_fixture(name, out)` и `check_chroot_lines(path, expected_lines)`.

- [x] **Step 1: Написать `t_forexit.c`**

```c
#include <stdio.h>
#include <stdlib.h>
int main(void) {
    printf("not flushed\n");
    _Exit(0);
    return 0;
}
```

`EXPECTED["t_forexit"] = ""`; при возврате `_Exit` `return` сбросит буфер и stdout станет непустым.

- [x] **Step 2: Расширить `run.py`**

Добавить `--exe` к режиму `--fixture`; при `--exe` не удалять каталог сборки; `EXPECTED` с пустой строкой уже поддержан.

- [x] **Step 3: Проверить падающий/проходящий тест**

```bash
python3 test/freestanding/run.py --fixture t_forexit --exe /tmp/gs-forexit
```

Expected: PASS, stdout пуст, код 0; затем `check.py` прогоняет его в chroot.

- [x] **Step 4: Commit** `test: prove _Exit does not flush`.

### Task 9: selftest - память, строки, stdio, файлы, каталоги

**Files:**
- Create: `test/freestanding/posix_selftest.c`
- Modify: `test/freestanding/check.py` (`POSIX_SYMBOLS` для этих групп; сравнение набора; chroot)
- Modify: `test/freestanding/run.py` (`SELFTEST` без `EXPECTED`, финальная строка)

**Interfaces:**
- Consumes: `run.py --fixture --exe`, `check_chroot_lines` из Task 8.
- Produces: `posix_selftest` печатает `ok <группа>: <символ>`; код 1 при `FAIL`.

- [x] **Step 1: Каркас selftest**

`static int failures;`, `check(name, condition)`, группы `memory/strings/stdio/files/dirs/qsort`, одна осмысленная проверка на символ: `malloc/calloc/realloc/free`, `memcpy/memmove/memset/memcmp/memchr`, все строковые, `fopen/fdopen/fclose/fread/fwrite/fflush/ferror/fputc/fputs/fprintf/printf/snprintf/vsnprintf/setvbuf/flockfile/funlockfile/getc_unlocked`, `open/openat/close/read/write/lseek/fstat/stat/lstat/mkdir/unlink/rename/rmdir/fsync/fchmod/fcntl`, `opendir/readdir/closedir`, `qsort`.

- [x] **Step 2: Запустить падающий тест**

Добавить ожидаемые строки для этих групп в `POSIX_SYMBOLS`, запустить selftest до реализации; Expected: FAIL на отсутствующих `ok`-строках.

- [x] **Step 3: Дописать проверки и `POSIX_SYMBOLS`**

`POSIX_SYMBOLS` - словарь группа -> точные строки; `check.py` сравнивает set(полученных `ok`-строк) с ожидаемым, падает на пропуске/лишней.

- [x] **Step 4: Проверить**

```bash
python3 test/freestanding/run.py --fixture posix_selftest --exe /tmp/gs-posix
python3 test/freestanding/check.py --exe build/goose
```

Expected: PASS, chroot, набор строк совпал.

- [x] **Step 5: Commit** `test: add the posix selftest core groups`.

### Task 10: selftest - время, окружение, процесс, syscalls, сигналы

**Files:**
- Modify: `src/libgs_c/include/sys/syscall.h` (add `SYS_symlink` 88)
- Modify: `test/freestanding/posix_selftest.c`
- Modify: `test/freestanding/check.py` (`POSIX_SYMBOLS`; `GS_POSIX_MARKER`; `sudo env ...`)
- Modify: `test/freestanding/run.py` (env marker)

**Interfaces:**
- Consumes: `syscall`, signals, time, process.
- Produces: группы `time/process/syscalls/signals` покрыты.

- [x] **Step 1: Failing checks** - добавить ожидаемые строки и проверки, запустить; Expected: FAIL на отсутствующих строках.
- [x] **Step 2: `SYS_symlink` и `readlink`**

Добавить `SYS_symlink 88`; в selftest создать ссылку `syscall(SYS_symlink, target, link, 0, 0, 0, 0)` (шесть аргументов), проверить `readlink`.

- [x] **Step 3: `pause` без гонки**

Заблокировать SIGUSR1 до `pthread_create`, разблокировать и вызвать `pause()`; рабочий шлёт `kill(getpid(), SIGUSR1)` в цикле 5-10 мс до `done`.

- [x] **Step 4: `getenv` маркер**

`check.py` ставит `GS_POSIX_MARKER=gs-posix`; при sudo-fallback передаёт `sudo env GS_POSIX_MARKER=gs-posix chroot ...`.

- [x] **Step 5: `E*`, `SA_RESTORER`, типы**

`_Static_assert(EAGAIN == 11)`, `_Static_assert(EINVAL == 22)`, `_Static_assert(SA_RESTORER == 0x04000000)`; `sigset_t`/`errno`/`environ` по одной проверке.

- [x] **Step 6: Проверить и commit** `libc: add SYS_symlink for the selftest` с телом, называющим новые проверки.

### Task 11: selftest - потоки, ключи, отложенное освобождение

**Files:**
- Modify: `src/libgs_c/thread/stackattr.c` (add `pthread_attr_getdetachstate`)
- Modify: `src/libgs_c/include/pthread.h` (declaration)
- Modify: `test/freestanding/posix_selftest.c`
- Modify: `test/freestanding/check.py` (`POSIX_SYMBOLS` threads/attr/key/deferred)

**Interfaces:**
- Produces: `int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *detachstate)` (0 или EINVAL).
- Selftest: create/join/self/exit/equal/detach, attr list, mutex/cond/condattr, once, keys with destructor, deferred.

- [x] **Step 1: Failing test** - добавить ожидаемые строки; Expected: FAIL `pthread_attr_getdetachstate` undefined.
- [x] **Step 2: Реализовать `getdetachstate`**

`const pthread_attr_t *attr, int *state`; NULL/EINVAL при неверном указателе; вернуть сохранённое поле.

- [x] **Step 3: Key-деструктор**

Detached или join-поток с `pthread_exit`: деструктор получает значение; другой поток `getspecific` видит NULL.

- [x] **Step 4: Deferred**

Создавать detached-потоки, ждать `__gs_deferred_total()` до начального+N, вызвать `__gs_deferred_drain()`, проверить `count()==0`.

- [x] **Step 5: Проверить и commit** `libc: add pthread_attr_getdetachstate` с телом, называющим новые проверки.

### Task 12: Полная интеграция, CI и финальная приёмка

**Files:**
- Modify: `test/freestanding/check.py` (вызовы `--math-accuracy`, `--profile`, `--compile-runtime`, `--goose-apps`, chroot selftest)
- Modify: `docs/design/freestanding_libgs_c.md`, `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`
- Modify: `.github/workflows/ci.yml` only if the command change requires it
- Modify: `docs/superpowers/plans/2026-11-25-libgs_c-s3-remainder.md` (mark completed)

**Interfaces:**
- Consumes: all previous tasks.
- Produces: one `check.py` gate that covers math, selftest, apps, profile and runtime compilation.

- [x] **Step 1: Включить проверки в `check.py`**

`math_accuracy_case()` и `profile_case()`/`compile_runtime_case()` вызываются из `main()` и запускают `run.py --math-accuracy`, `--profile`, `--compile-runtime`; приложения остаются на существующем пути `APPS` в `check.py`, без повторного `goose_apps_case()`; `--docs --package` остаётся отдельной pre-merge проверкой.

- [x] **Step 2: Финальный прогон**

```bash
cmake --build build -j8
rm -rf /tmp/gs-pkg
python3 scripts/package_release.py --build build --out /tmp/gs-pkg
python3 test/freestanding/check.py --exe build/goose
python3 test/freestanding/run.py --docs --package /tmp/gs-pkg
python3 test/run_tests.py --exe build/goose --profile baseline --cc native -j8
```

Expected: `PASS freestanding acceptance`, `PASS --docs`, hosted-набор без новых провалов. Известный pre-existing `FAIL format` остаётся на этой ветке; он исправлен в отдельной ветке `format-deep-blocks` и не считается регрессией плана.

- [x] **Step 3: Обновить только статус плана и commit** `docs: complete the libgs_c S3 remainder` (четыре документа уже обновлены в Task 7).

---

## Self-Review

- Spec coverage: 40 символов (Tasks 1-5), точность (Tasks 1-5 + baseline), goose-приложение (Task 6), лицензии и docs (Task 7), selftest таблицы 6 (Tasks 9-11), chroot/набор строк (Tasks 8-9), CI-интеграция (Task 12).
- Каждая задача имеет падающий тест, команду проверки и commit.
- Типы и имена совпадают: `pthread_attr_getdetachstate`, `SYS_symlink 88`, `math_ulp_baseline.txt`, `POSIX_SYMBOLS`, `t_forexit`.
- Открытых TBD нет; значения ULP, лицензионные имена и формат строк фиксированы.
