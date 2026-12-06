// SPDX-License-Identifier: BSD-3-Clause
// The module holds no state beyond its keymap, so there is no time to run here: a source raises a
// character through the hook and a key comes out. What a stick does with a direction is pifJoystick's, and
// test_pif_joystick covers it.
#include "ui/pif_menu_key.h"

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
static PifMenuKey s_menu_key;
static char s_log[256];     // the keys in order: <letter><repeat>
static int s_len;


static void _log(const char* p_text)
{
    s_len += sprintf(s_log + s_len, "%s%s", s_len ? " " : "", p_text);
}

static void _evtKey(PifMenuKey* p_owner, PifMenuKeyId key, uint16_t repeat)
{
    static const char kLetter[MK_COUNT] = { '?', 'U', 'D', 'L', 'R', 'E', 'B' };
    char text[24];

    // The instance is named too, so that a test of two of them tells them apart.
    sprintf(text, "%u%c%u", (unsigned)(p_owner == &s_menu_key ? 0 : 1),
            key < MK_COUNT ? kLetter[key] : '?', repeat);
    _log(text);
}

static void _clearLog(void)
{
    s_len = 0;
    s_log[0] = 0;
}

static void _setUp(const char* p_keymap)
{
    pifMenuKey_Init(&s_menu_key, PIF_ID_AUTO, p_keymap);
    s_menu_key.evt_key = _evtKey;
    _clearLog();
}

// What a source does: it has the hook and the context, and nothing else of the reader.
static void _press(PifMenuKey* p_owner, char ch)
{
    PifKeyHook* p_hook = pifMenuKey_KeyHook(p_owner);

    (*p_hook->evt_pressed)(p_owner, ch);
}

static void _repeat(PifMenuKey* p_owner, char ch, uint16_t count)
{
    PifKeyHook* p_hook = pifMenuKey_KeyHook(p_owner);

    (*p_hook->evt_repeated)(p_owner, ch, count);
}


// ---- the keymap ----

static void _testKeymap(void)
{
    _setUp("^v<>ob");
    CHECK(pifMenuKey_Id(&s_menu_key, '^') == MK_UP);
    CHECK(pifMenuKey_Id(&s_menu_key, 'v') == MK_DOWN);
    CHECK(pifMenuKey_Id(&s_menu_key, '<') == MK_LEFT);
    CHECK(pifMenuKey_Id(&s_menu_key, '>') == MK_RIGHT);
    CHECK(pifMenuKey_Id(&s_menu_key, 'o') == MK_ENTER);
    CHECK(pifMenuKey_Id(&s_menu_key, 'b') == MK_BACK);
    CHECK(pifMenuKey_Id(&s_menu_key, 'x') == MK_NONE);   // a key of the pad the keymap has not
    CHECK(pifMenuKey_Id(&s_menu_key, 0) == MK_NONE);
}

// A space is a key the product has not, and a short string leaves the rest out.
static void _testKeymapGaps(void)
{
    _setUp("^v  o<");
    CHECK(pifMenuKey_Id(&s_menu_key, ' ') == MK_NONE);
    CHECK(pifMenuKey_Id(&s_menu_key, '^') == MK_UP);
    CHECK(pifMenuKey_Id(&s_menu_key, 'o') == MK_ENTER);
    CHECK(pifMenuKey_Id(&s_menu_key, '<') == MK_BACK);   // the sixth place, not LEFT

    _setUp("^v");
    CHECK(pifMenuKey_Id(&s_menu_key, 'v') == MK_DOWN);
    CHECK(pifMenuKey_Id(&s_menu_key, '<') == MK_NONE);

    // Longer than the six keys is no error: the tail is never looked at.
    _setUp("^v<>obXYZ");
    CHECK(pifMenuKey_Id(&s_menu_key, 'b') == MK_BACK);
    CHECK(pifMenuKey_Id(&s_menu_key, 'X') == MK_NONE);

    _setUp(NULL);
    CHECK(pifMenuKey_Id(&s_menu_key, '^') == MK_NONE);
}

// ---- what a source raises ----

static void _testSigKey(void)
{
    _setUp("^v<>ob");
    _press(&s_menu_key, '^');
    _repeat(&s_menu_key, '^', 1);
    _repeat(&s_menu_key, '^', 2);
    CHECK(!strcmp(s_log, "0U0 0U1 0U2"));

    // The repeat count is the source's and is passed on whole.
    _clearLog();
    _repeat(&s_menu_key, 'o', 300);
    CHECK(!strcmp(s_log, "0E300"));

    // A character the keymap has not is dropped here, so a pad of more keys may hand on all of them.
    _clearLog();
    _press(&s_menu_key, 'x');
    _press(&s_menu_key, ' ');
    CHECK(!strcmp(s_log, ""));
}

// The same call reaches the module whether a source made it or the application did.
static void _testSigKeyByHand(void)
{
    _setUp("^v<>ob");
    pifMenuKey_sigKey(&s_menu_key, '<', 0);
    pifMenuKey_sigKey(&s_menu_key, 'b', 4);
    CHECK(!strcmp(s_log, "0L0 0B4"));
}

// The hook is filled in by Init, so a source has something to call from the moment it is attached.
static void _testHook(void)
{
    _setUp("^v<>ob");
    CHECK(pifMenuKey_KeyHook(&s_menu_key) == &s_menu_key._key_hook);
    CHECK(s_menu_key._key_hook.evt_pressed != NULL);
    CHECK(s_menu_key._key_hook.evt_repeated != NULL);
}

// Two menu keys, each with its own sources, sorted out by the context alone.
static void _testTwoInstances(void)
{
    static PifMenuKey s_other;

    _setUp("^v<>ob");
    pifMenuKey_Init(&s_other, PIF_ID_AUTO, "wsadeq");
    s_other.evt_key = _evtKey;
    _clearLog();

    _press(&s_menu_key, '^');
    _press(&s_other, 'w');
    _press(&s_other, 'q');
    CHECK(!strcmp(s_log, "0U0 1U0 1B0"));

    // Each reads its own keymap: the other's characters mean nothing here.
    _clearLog();
    _press(&s_menu_key, 'w');
    _press(&s_other, '^');
    CHECK(!strcmp(s_log, ""));
}

// Nothing is raised where there is nobody to raise it to.
static void _testNoHandler(void)
{
    _setUp("^v<>ob");
    s_menu_key.evt_key = NULL;
    _press(&s_menu_key, '^');
    CHECK(!strcmp(s_log, ""));
}

static void _testInit(void)
{
    CHECK(!pifMenuKey_Init(NULL, PIF_ID_AUTO, "^v<>ob"));
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(pifMenuKey_Init(&s_menu_key, PIF_ID_AUTO, NULL));     // a keymap is not required
    CHECK(s_menu_key.evt_key == NULL);
}


typedef struct StTestCase
{
    const char* p_name;
    void (*test)(void);
} TestCase;

int main(void)
{
    static const TestCase kTests[] = {
        { "keymap", _testKeymap },
        { "keymap gaps", _testKeymapGaps },
        { "a source raises keys", _testSigKey },
        { "the application raises keys", _testSigKeyByHand },
        { "the hook is ready", _testHook },
        { "two instances", _testTwoInstances },
        { "no handler", _testNoHandler },
        { "init", _testInit },
    };
    unsigned i, failed = 0;

    printf("test_pif_menu_key\n");
    for (i = 0; i < sizeof(kTests) / sizeof(kTests[0]); i++) {
        s_failed = FALSE;
        (*kTests[i].test)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", kTests[i].p_name);
        if (s_failed) failed++;
    }
    printf("%u failed\n", failed);
    return failed ? 1 : 0;
}
