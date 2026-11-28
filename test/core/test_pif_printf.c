// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif.h"

#include <stdio.h>
#include <string.h>


// Works regardless of NDEBUG, and reports where the failure happened.
#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

static BOOL s_failed;


static void testInteger(void)
{
    char buffer[32];

    pif_Printf(buffer, sizeof(buffer), "%d,%u,%x,%X,%s,%c", -12, 34u, 0xabu, 0xCDu, "ok", 'z');
    CHECK(!strcmp(buffer, "-12,34,ab,CD,ok,z"));
    pif_Printf(buffer, sizeof(buffer), "%4d|%%", 7);
    CHECK(!strcmp(buffer, "   7|%"));
    pif_Printf(buffer, sizeof(buffer), "%5d|%3u|%4x|%4X|%4b", -12, 5u, 0xabu, 0xCDu, 5u);
    CHECK(!strcmp(buffer, "  -12|  5|00ab|00CD| 101"));
    pif_Printf(buffer, sizeof(buffer), "%2d|%2b", 1234, 5u);
    CHECK(!strcmp(buffer, "1234|101"));
}

static void testZeroPadded(void)
{
    char buffer[48];

    // A '0' in front of the width fills it with '0', and the sign of a %d is one of its characters.
    pif_Printf(buffer, sizeof(buffer), "%04u/%02u/%02u %02u:%02u:%02u", 2026u, 11u, 27u, 9u, 5u, 3u);
    CHECK(!strcmp(buffer, "2026/11/27 09:05:03"));
    pif_Printf(buffer, sizeof(buffer), "%06d|%0d|%02d|%0u", -42, -42, -42, 7u);
    CHECK(!strcmp(buffer, "-00042|-42|-42|7"));
    // The widest values of a long, filled out to a width that takes them both.
    pif_Printf(buffer, sizeof(buffer), "%012lu|%012ld", 4294967295ul, -2147483647L);
    CHECK(!strcmp(buffer, "004294967295|-02147483647"));
    // %b takes its width with spaces only: filling it with '0' would mean cutting the high bits to the width.
    pif_Printf(buffer, sizeof(buffer), "%04b|%4b", 5u, 5u);
    CHECK(!strcmp(buffer, " 101| 101"));
    // A width wider than the number buffer is cut to it.
    pif_Printf(buffer, sizeof(buffer), "%040u", 1u);
    CHECK(strlen(buffer) == 32);
}

static void testNumberDropped(void)
{
    char buffer[16];

    // Ten digits do not fit in the six characters of room, so the number is dropped whole -- and the
    // argument after it is still the right one.
    memset(buffer, 0x7F, sizeof(buffer));
    pif_Printf(buffer, 7, "%0u%d", 4294967295u, 5);
    CHECK(!strcmp(buffer, "5"));
    // Nothing was written past the end of the buffer it was given.
    CHECK(buffer[7] == 0x7F && buffer[15] == 0x7F);
    // The same of the hex conversions and of a padded decimal with a sign.
    pif_Printf(buffer, 7, "%lx|%d", 0xABCDEF12ul, 6);
    CHECK(!strcmp(buffer, "|6"));
    pif_Printf(buffer, 5, "%06d|%d", -1234567, 7);
    CHECK(!strcmp(buffer, "|7"));
}

static void testString(void)
{
    char buffer[16];

    // A string is left-aligned in its width.
    pif_Printf(buffer, sizeof(buffer), "%4s|%s|%s", "ab", "cd", (char*)NULL);
    CHECK(!strcmp(buffer, "ab  |cd|"));
    pif_Printf(buffer, sizeof(buffer), "%4.2s|%.3s|", "abcdef", "ghijkl");
    CHECK(!strcmp(buffer, "ab  |ghi|"));
    // A string is cut where the buffer ends, its padding included.
    pif_Printf(buffer, sizeof(buffer), "0123456789%8s", "ab");
    CHECK(!strcmp(buffer, "0123456789ab   "));
}

static void testFloat(void)
{
    char buffer[32];

    pif_Printf(buffer, sizeof(buffer), "%2f|%d", 3.25, 9);
#ifdef PIF_USE_PRINTF_FLOAT
    CHECK(!strcmp(buffer, "3.25|9"));
#else
    // Nothing is written for it, and the argument after it is still the right one.
    CHECK(!strcmp(buffer, "|9"));
#endif
}

static void testFloatDropped(void)
{
    char buffer[16];

    // No room for the number, which is given 20 characters: it is dropped, and the argument after it
    // is still the right one.
    pif_Printf(buffer, sizeof(buffer), "ab%f%d", 1.5, 4);
    CHECK(!strcmp(buffer, "ab4"));
}

int main(void)
{
    int failed = 0;
    size_t t;
    static const struct {
        const char* name;
        void (*fn)(void);
    } tests[] = {
        { "integer", testInteger },
        { "zero padded", testZeroPadded },
        { "number dropped", testNumberDropped },
        { "string", testString },
        { "float", testFloat },
        { "float dropped", testFloatDropped },
    };

#ifdef PIF_USE_PRINTF_FLOAT
    printf("pif_printf (PIF_USE_PRINTF_FLOAT)\n");
#else
    printf("pif_printf\n");
#endif
    for (t = 0; t < sizeof(tests) / sizeof(tests[0]); t++) {
        s_failed = FALSE;
        (*tests[t].fn)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", tests[t].name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
