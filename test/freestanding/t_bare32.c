/* Bare-metal fixture for the riscv32-none target: exercises memcpy,
 * strlen, qsort, .data/.bss initialization and the exact bit patterns
 * of sqrt_soft.c under qemu-system-riscv32 -machine virt.
 *
 * Output path: writes "ok bare32\n" to the 16550 UART at 0x10000000
 * (THR offset 0), then writes 0x5555 to the sifive_test device at
 * 0x100000 to exit with code 0. The GS_BARE_QEMU macro selects this
 * path; esp32c3-none (Task 5) will provide its own GPIO2 path but
 * must still compile this file.
 *
 * No strdup, malloc, stdio or OS syscalls. Distinct nonzero return
 * codes name the failed contract; main returning is itself a failure
 * on bare hardware (crt0 parks in wfi), so only exit-via-sifive_test
 * proves success. */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef GS_BARE_QEMU
#define UART_BASE   ((volatile uint8_t *)0x10000000)
#define SIFIVE_TEST ((volatile uint32_t *)0x100000)

static void uart_puts(const char *s) {
    while (*s) {
        *UART_BASE = (uint8_t)*s++;
    }
}

static void bare_exit(int code) {
    /* sifive_test: 0x5555 = pass, other values encode failure. */
    *SIFIVE_TEST = (uint32_t)(code == 0 ? 0x5555 : (0x3333 | (code << 16)));
    for (;;) {}
}
#endif

/* .data seed: crt0 must copy this from LMA to VMA. */
int gs_bare32_data = 41;

/* .bss: crt0 must zero this. */
static int gs_bare32_zeroes[16];

/* qsort comparator for ints. */
static int cmp_int(const void *a, const void *b) {
    int ia = *(const int *)a;
    int ib = *(const int *)b;
    return (ia > ib) - (ia < ib);
}

int main(void) {
    /* .data survived the copy. */
    if (gs_bare32_data != 41) {
#ifdef GS_BARE_QEMU
        bare_exit(1);
#endif
        return 1;
    }

    /* .bss arrived zeroed. */
    for (int i = 0; i < 16; i++) {
        if (gs_bare32_zeroes[i] != 0) {
#ifdef GS_BARE_QEMU
            bare_exit(2);
#endif
            return 2;
        }
    }

    /* memcpy + strlen from core/strings.c. */
    char buffer[8];
    memcpy(buffer, "abc", 4);
    if (strlen(buffer) != 3) {
#ifdef GS_BARE_QEMU
        bare_exit(3);
#endif
        return 3;
    }
    if (buffer[3] != 0) {
#ifdef GS_BARE_QEMU
        bare_exit(4);
#endif
        return 4;
    }

    /* qsort from core/qsort.c. */
    int arr[5] = {5, 2, 4, 1, 3};
    qsort(arr, 5, sizeof(int), cmp_int);
    for (int i = 0; i < 5; i++) {
        if (arr[i] != i + 1) {
#ifdef GS_BARE_QEMU
            bare_exit(5);
#endif
            return 5;
        }
    }

    /* Exact bit patterns from math/sqrt_soft.c. Compare as integers
     * to avoid any floating-point comparison helper emission. */
    {
        union { double f; uint64_t u; } d4 = {.f = sqrt(4.0)};
        if (d4.u != 0x4000000000000000ULL) {
#ifdef GS_BARE_QEMU
            bare_exit(6);
#endif
            return 6;
        }
    }
    {
        union { double f; uint64_t u; } d2 = {.f = sqrt(2.0)};
        if (d2.u != 0x3ff6a09e667f3bcdULL) {
#ifdef GS_BARE_QEMU
            bare_exit(7);
#endif
            return 7;
        }
    }
    {
        union { float f; uint32_t u; } f4 = {.f = sqrtf(4.0f)};
        if (f4.u != 0x40000000U) {
#ifdef GS_BARE_QEMU
            bare_exit(8);
#endif
            return 8;
        }
    }
    {
        union { float f; uint32_t u; } f2 = {.f = sqrtf(2.0f)};
        if (f2.u != 0x3fb504f3U) {
#ifdef GS_BARE_QEMU
            bare_exit(9);
#endif
            return 9;
        }
    }

#ifdef GS_BARE_QEMU
    uart_puts("ok bare32\n");
    bare_exit(0);
#endif
    return 0;
}