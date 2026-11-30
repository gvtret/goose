/* Bare-metal fixture for the 32-bit freestanding targets: exercises
 * memcpy, strlen, qsort, .data/.bss initialization and the exact bit
 * patterns of sqrt_soft.c.
 *
 * Two output paths, chosen by the build:
 *  - GS_BARE_QEMU (riscv32-none): writes "ok bare32\n" to the 16550 UART
 *    at 0x10000000 (THR offset 0), then writes 0x5555 to the sifive_test
 *    device at 0x100000 to exit with code 0.
 *  - GS_BARE_ESP32 (esp32-none): writes "ok bare32\n" (or
 *    "FAIL <code>\n") to UART0 at 0x3FF40000, then blinks GPIO2 forever;
 *    it never returns, because a return would park in crt0 and look like
 *    a silent success on hardware.
 *
 * No strdup, malloc, stdio or OS syscalls. Distinct nonzero return
 * codes name the failed contract; main returning is itself a failure
 * on bare hardware (crt0 parks in wfi), so only exit-via-sifive_test
 * proves success under qemu. */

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

#ifdef GS_BARE_ESP32
/* ESP32-D0WD-V3 (Xtensa LX6) bare fixture path. GPIO2 is the board LED;
 * UART0 is the boot console at 115200 left by the ROM loader. The blink
 * period is a build-time spin constant; the spin loop below runs about
 * six cycles per iteration, so 5,000,000 iterations is roughly 0.3 s at
 * 160 MHz and 0.2 s at 240 MHz - a visible blink on either clock.
 * GS_LED_ACTIVE_LOW defaults to 0: the DOIT DevKit V1 wires the blue LED
 * on GPIO2 as GPIO2 -> 1k -> LED -> GND, so the LED is lit while the pin
 * is high. This is reference-derived (the DOIT schematic and the pinout
 * tables of deepbluembedded, circuitstate and mokxi), not instrumented:
 * a symmetric blink looks the same at either level, only the phase
 * changes. A board wired the other way overrides it at build time. */
#ifndef GS_LED_ACTIVE_LOW
#define GS_LED_ACTIVE_LOW 0
#endif
#ifndef GS_BLINK_SPIN
#define GS_BLINK_SPIN 5000000U
#endif

#define GPIO_BASE          ((volatile uint32_t *)0x3FF44000U)
#define GPIO_OUT_W1TS      (GPIO_BASE + 0x08U / 4U)
#define GPIO_OUT_W1TC      (GPIO_BASE + 0x0CU / 4U)
#define GPIO_ENABLE_W1TS   (GPIO_BASE + 0x24U / 4U)
#define GPIO_PIN_BIT       (1U << 2)

#define UART0_BASE         ((volatile uint32_t *)0x3FF40000U)
#define UART0_FIFO         (UART0_BASE + 0x00U / 4U)
#define UART0_STATUS       (UART0_BASE + 0x1CU / 4U)
#define UART0_TXFIFO_MASK  0x00FF0000U
#define UART0_TXFIFO_SHIFT 16

static void esp32_uart_putc(char c) {
    /* Wait while the TX FIFO has >= 127 bytes queued (bits [23:16]).
     * The mask isolates the count field; shifting yields 0..127. */
    while (((*UART0_STATUS & UART0_TXFIFO_MASK) >> UART0_TXFIFO_SHIFT) >= 127) {
        /* spin; no UART driver and no timer. */
    }
    *UART0_FIFO = (uint32_t)(unsigned char)c;
}

static void esp32_uart_puts(const char *s) {
    while (*s) {
        esp32_uart_putc(*s++);
    }
}

static void esp32_gpio_enable(void) {
    *GPIO_ENABLE_W1TS = GPIO_PIN_BIT;
}

static void esp32_led_set(int on) {
    /* Active-low: on = clear the output bit, off = set it. Invert when
     * the board is wired active-high. */
#if GS_LED_ACTIVE_LOW
    if (on) {
        *GPIO_OUT_W1TC = GPIO_PIN_BIT;
    } else {
        *GPIO_OUT_W1TS = GPIO_PIN_BIT;
    }
#else
    if (on) {
        *GPIO_OUT_W1TS = GPIO_PIN_BIT;
    } else {
        *GPIO_OUT_W1TC = GPIO_PIN_BIT;
    }
#endif
}

static void esp32_blink_forever(unsigned int period) {
    /* A volatile counter prevents the compiler from eliding the loop or
     * folding it into a single instruction. The constant is unsigned so
     * the comparison never wraps on a 32-bit target. The period follows
     * the CPU clock, which the IDF bootloader sets; both 160 MHz and
     * 240 MHz leave a visible blink. */
    for (;;) {
        esp32_led_set(1);
        for (volatile unsigned int i = 0; i < period; i++) {}
        esp32_led_set(0);
        for (volatile unsigned int i = 0; i < period; i++) {}
    }
}

static void esp32_report_and_halt(int code) {
    esp32_gpio_enable();
    if (code == 0) {
        esp32_uart_puts("ok bare32\n");
        esp32_blink_forever(GS_BLINK_SPIN);
    } else {
        /* "FAIL <code>\n" without stdio: write each byte directly. */
        esp32_uart_puts("FAIL ");
        if (code >= 10) {
            esp32_uart_putc('0' + (char)(code / 10));
        }
        esp32_uart_putc('0' + (char)(code % 10));
        esp32_uart_putc('\n');
        /* Fast blink distinguishes failure from success at a glance. */
        esp32_blink_forever(GS_BLINK_SPIN / 5);
    }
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
#ifdef GS_BARE_ESP32
        esp32_report_and_halt(1);
#endif
        return 1;
    }

    /* .bss arrived zeroed. */
    for (int i = 0; i < 16; i++) {
        if (gs_bare32_zeroes[i] != 0) {
#ifdef GS_BARE_QEMU
            bare_exit(2);
#endif
#ifdef GS_BARE_ESP32
            esp32_report_and_halt(2);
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
#ifdef GS_BARE_ESP32
        esp32_report_and_halt(3);
#endif
        return 3;
    }
    if (buffer[3] != 0) {
#ifdef GS_BARE_QEMU
        bare_exit(4);
#endif
#ifdef GS_BARE_ESP32
        esp32_report_and_halt(4);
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
#ifdef GS_BARE_ESP32
            esp32_report_and_halt(5);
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
#ifdef GS_BARE_ESP32
            esp32_report_and_halt(6);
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
#ifdef GS_BARE_ESP32
            esp32_report_and_halt(7);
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
#ifdef GS_BARE_ESP32
            esp32_report_and_halt(8);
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
#ifdef GS_BARE_ESP32
            esp32_report_and_halt(9);
#endif
            return 9;
        }
    }

#ifdef GS_BARE_QEMU
    uart_puts("ok bare32\n");
    bare_exit(0);
#endif
#ifdef GS_BARE_ESP32
    /* Success: UART report, then the slow blink; never returns. A plain
     * return here would park in crt0 and look like a silent success. */
    esp32_report_and_halt(0);
#endif
    return 0;
}
