// SPDX-License-Identifier: BSD-3-Clause
#include "ui/pif_menu_text.h"

#include <stdio.h>
#include <string.h>


#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

#define ROWS    4
#define COLS    8

static BOOL s_failed;
static PifMenuText s_text;


static void _setUp(void)
{
    pifMenuText_Clear(&s_text);
    pifMenuText_Init(&s_text, PIF_ID_AUTO, ROWS, COLS);
}

// Every row has been accepted: what follows is only what the test itself changes.
static void _settle(void)
{
    uint8_t row;

    for (row = 0; row < ROWS; row++) pifMenuText_Accept(&s_text, row);
}

static BOOL _anyChanged(void)
{
    uint8_t row;

    for (row = 0; row < ROWS; row++) {
        if (pifMenuText_IsChanged(&s_text, row)) return TRUE;
    }
    return FALSE;
}


static void _testInit(void)
{
    PifMenuText text;

    _setUp();
    CHECK(pifMenuText_Rows(&s_text) == ROWS);
    CHECK(pifMenuText_Cols(&s_text) == COLS);

    // It starts blank, and nothing of it has been shown: the display is written once in full.
    CHECK(!strcmp(pifMenuText_Row(&s_text, 0), "        "));
    CHECK(pifMenuText_IsChanged(&s_text, 0));
    CHECK(pifMenuText_IsChanged(&s_text, ROWS - 1));

    CHECK(!pifMenuText_Init(&text, PIF_ID_AUTO, 0, COLS));
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(!pifMenuText_Init(&text, PIF_ID_AUTO, ROWS, 0));
}

// A row is always the full width: a short line wipes what a longer one left, and a long one is cut.
static void _testLine(void)
{
    _setUp();
    pifMenuText_Line(&s_text, 0, "ab");
    CHECK(!strcmp(pifMenuText_Row(&s_text, 0), "ab      "));
    pifMenuText_Line(&s_text, 0, "abcdefghij");
    CHECK(!strcmp(pifMenuText_Row(&s_text, 0), "abcdefgh"));
    pifMenuText_Line(&s_text, 0, "x");
    CHECK(!strcmp(pifMenuText_Row(&s_text, 0), "x       "));
    pifMenuText_Line(&s_text, 0, NULL);
    CHECK(!strcmp(pifMenuText_Row(&s_text, 0), "        "));

    pifMenuText_Line(&s_text, ROWS, "past the end");      // nothing happens, and nothing is written over
    CHECK(!strcmp(pifMenuText_Row(&s_text, ROWS), ""));
    CHECK(!strcmp(pifMenuText_Row(&s_text, ROWS - 1), "        "));
}

static void _testPrintf(void)
{
    _setUp();
    pifMenuText_Printf(&s_text, 1, "%02u:%02u", 7, 5);
    CHECK(!strcmp(pifMenuText_Row(&s_text, 1), "07:05   "));
    pifMenuText_Printf(&s_text, 1, "%s", "0123456789");
    CHECK(!strcmp(pifMenuText_Row(&s_text, 1), "01234567"));
}

// What was sent is not sent again, and a screen that stands still sends nothing at all.
static void _testChanged(void)
{
    _setUp();
    _settle();
    CHECK(!_anyChanged());

    pifMenuText_Line(&s_text, 2, "hello");
    CHECK(pifMenuText_IsChanged(&s_text, 2));
    CHECK(!pifMenuText_IsChanged(&s_text, 1));
    pifMenuText_Accept(&s_text, 2);
    CHECK(!pifMenuText_IsChanged(&s_text, 2));

    // Written again with what it already says: still nothing to send.
    pifMenuText_Line(&s_text, 2, "hello");
    CHECK(!pifMenuText_IsChanged(&s_text, 2));
}

// The attribute counts as a change of its own: a cursor that moves redraws two rows whose text is the same.
static void _testAttr(void)
{
    _setUp();
    _settle();
    CHECK(pifMenuText_Attr(&s_text, 0) == 0);

    pifMenuText_SetAttr(&s_text, 1, PIF_MENU_TEXT_A_INVERSE);
    CHECK(pifMenuText_Attr(&s_text, 1) == PIF_MENU_TEXT_A_INVERSE);
    CHECK(pifMenuText_IsChanged(&s_text, 1));
    pifMenuText_Accept(&s_text, 1);
    CHECK(!pifMenuText_IsChanged(&s_text, 1));

    pifMenuText_SetAttr(&s_text, 1, 0);
    pifMenuText_SetAttr(&s_text, 2, PIF_MENU_TEXT_A_INVERSE);
    CHECK(pifMenuText_IsChanged(&s_text, 1));
    CHECK(pifMenuText_IsChanged(&s_text, 2));

    CHECK(pifMenuText_Attr(&s_text, ROWS) == 0);
}

static void _testBlank(void)
{
    _setUp();
    pifMenuText_Line(&s_text, 0, "one");
    pifMenuText_Line(&s_text, 3, "four");
    pifMenuText_SetAttr(&s_text, 3, PIF_MENU_TEXT_A_INVERSE);
    _settle();

    pifMenuText_Blank(&s_text);
    CHECK(!strcmp(pifMenuText_Row(&s_text, 0), "        "));
    CHECK(pifMenuText_Attr(&s_text, 3) == 0);
    CHECK(pifMenuText_IsChanged(&s_text, 0));
    CHECK(pifMenuText_IsChanged(&s_text, 3));
    CHECK(!pifMenuText_IsChanged(&s_text, 1));      // it was blank already
}

// A display that was switched off and on again holds nothing that is known: all of it goes out afresh.
static void _testRepaint(void)
{
    _setUp();
    pifMenuText_Line(&s_text, 0, "one");
    _settle();
    CHECK(!_anyChanged());

    pifMenuText_Repaint(&s_text);
    CHECK(pifMenuText_IsChanged(&s_text, 0));
    CHECK(pifMenuText_IsChanged(&s_text, 1));       // a blank row too: blank is not the same as unknown
    _settle();
    CHECK(!_anyChanged());
}


typedef struct StTestCase
{
    const char* p_name;
    void (*test)(void);
} TestCase;

int main(void)
{
    static const TestCase kTests[] = {
        { "init", _testInit },
        { "line", _testLine },
        { "printf", _testPrintf },
        { "changed", _testChanged },
        { "attr", _testAttr },
        { "blank", _testBlank },
        { "repaint", _testRepaint },
    };
    unsigned i, failed = 0;

    printf("test_pif_menu_text\n");
    for (i = 0; i < sizeof(kTests) / sizeof(kTests[0]); i++) {
        s_failed = FALSE;
        (*kTests[i].test)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", kTests[i].p_name);
        if (s_failed) failed++;
    }
    pifMenuText_Clear(&s_text);
    printf("%u failed\n", failed);
    return failed ? 1 : 0;
}
