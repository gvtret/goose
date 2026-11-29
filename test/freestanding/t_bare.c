/* The bare-metal skeleton's own fixture: no OS, no stdio, no exit call.
 *
 * It exercises exactly what crt0.S and link.ld must get right:
 *
 *   - .data survives the copy from its load address to its virtual
 *     address (gs_bare_data is initialized, so a stub that skipped the
 *     copy or copied nothing would leave garbage here);
 *   - .bss arrives zeroed (the array is zero-initialized, so a stub
 *     that skipped the clearing loop would read load-image bytes);
 *   - core/strings.c's memcpy and strlen work on a bare link;
 *   - math/core.c's sqrt lowers to fsqrt and is correctly rounded.
 *
 * Distinct nonzero return codes name the failed contract; main returning
 * is itself the failure the crt0 parks on (wfi), so only a zero return
 * would ever be observable on real hardware.
 */

#include <math.h>
#include <string.h>

int gs_bare_data = 41;
static char gs_bare_text[8];
static int gs_bare_zeroes[16];

int main(void) {
    if (gs_bare_data != 41) {
        return 1;
    }
    for (int i = 0; i < 16; i++) {
        if (gs_bare_zeroes[i] != 0) {
            return 2;
        }
    }
    char buffer[8];
    memcpy(buffer, "abc", 4);
    if (strlen(buffer) != 3) {
        return 3;
    }
    if (buffer[3] != 0) {
        return 4;
    }
    if (sqrt(4.0) != 2.0) {
        return 5;
    }
    for (int i = 0; i < 8; i++) {
        gs_bare_text[i] = (char)('a' + i);
    }
    if (gs_bare_text[7] != 'h') {
        return 6;
    }
    return 0;
}
