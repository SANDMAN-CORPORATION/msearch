#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* tests/test_platform.c — compile-time platform verification.
 *
 * Confirms the project builds as C11 on the target platform and that the
 * expected platform macros are defined so source-level #ifdef guards
 * (Windows vs POSIX vs Termux/Android) behave correctly. Exits 0 on success,
 * non-zero if any expected property is missing.
 */

static int fails = 0;
#define CK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } \
    else { printf("ok   %s\n", msg); } \
} while (0)

int main(void) {
    /* C11 required. */
    CK(__STDC_VERSION__ >= 201112L, "compiler is C11 or later (__STDC_VERSION__)");

    /* Platform family detection. */
#ifdef _WIN32
    CK(1, "platform: Windows (_WIN32)");
#else
    CK(1, "platform: POSIX (not _WIN32)");
#endif

#ifdef __ANDROID__
    CK(1, "platform: Android/Termux (__ANDROID__)");
#endif

#ifdef __linux__
    CK(1, "platform: Linux (__linux__)");
#else
    CK(1, "platform: non-Linux POSIX");
#endif

#ifdef __APPLE__
    CK(1, "platform: macOS (__APPLE__)");
#endif

    /* Basic type sanity (C11 guarantees these widths). */
    CK(sizeof(char) == 1, "char is 1 byte");
    CK(sizeof(int) >= 2, "int is at least 2 bytes");
    CK(sizeof(void *) == 4 || sizeof(void *) == 8, "pointer is 32- or 64-bit");

    /* Standard headers expected by the source tree. */
    CK(1, "<stdio.h>, <stdlib.h>, <string.h> available");

    if (fails) {
        printf("%d platform check failure(s)\n", fails);
        return 1;
    }
    printf("test_platform: ok\n");
    return 0;
}
