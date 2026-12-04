// SPDX-License-Identifier: BSD-3-Clause
#include "ui/pif_menu_control.h"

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

// M_A4 is a child of M_A written at the very end, past the children of M_B and M_C. Nothing of the kind is
// allowed to matter: a parent is the whole tree, and the table may be in any order.
enum
{
    M_HOME, M_A, M_B, M_C,
    M_A1, M_A2, M_A3,
    M_B1, M_B2,
    M_C1,
    M_A2A,
    M_MODAL,
    M_A4,
    M_HOME2,
    M_ALERT,
    M_COUNT
};

static BOOL s_failed;
static PifMenuControl s_menu;
static char s_log[512];     // the calls in order: <index><O D R S C X>, a row followed by its row
static int s_len;


static void _item(PifMenuControl* p_owner, uint8_t index, PifMenuControlWhy why)
{
    char text[12];
    char c;

    // Named, not counted: the enum is shorter in a build that left an option out, so its places move.
    switch (why) {
    case MCW_OPEN:		c = 'O';	break;
    case MCW_DRAW:		c = 'D';	break;
    case MCW_SELECT:	c = 'S';	break;
#ifdef PIF_USE_MENU_LIST
    case MCW_ROW:		c = 'R';	break;
#endif
#ifdef PIF_USE_MENU_EDIT
    case MCW_COMMIT:	c = 'C';	break;
    case MCW_CANCEL:	c = 'X';	break;
#endif
    default:			c = '?';	break;
    }

#ifdef PIF_USE_MENU_LIST
    // A row carries the row it fell on: that is the whole of what pifMenuControl tells it about where it is.
    if (why == MCW_ROW) sprintf(text, "%u%c%u", index, c, pifMenuControl_Row(p_owner));
    else
#endif
    sprintf(text, "%u%c", index, c);
    s_len += sprintf(s_log + s_len, "%s%s", s_len ? " " : "", text);
}

// M_HOME and M_A show their children as a list, the others one at a time. One menu holds both, which is
// what a product with a panel of several rows and a screen or two of its own comes down to.
#ifdef PIF_USE_MENU_LIST
#define T_LIST	PIF_MENU_CONTROL_F_LIST
#else
#define T_LIST	0			// without the option the same table is a menu of one screen an item
#endif

static const PifMenuControlItem c_table[M_COUNT] = {
    { _item, PIF_MENU_CONTROL_NONE, T_LIST, 0 },      // M_HOME
    { _item, M_HOME,        T_LIST, 0 },      // M_A
    { _item, M_HOME,        0, 0 },        // M_B
    { _item, M_HOME,        0, 0 },        // M_C
    { _item, M_A,           0, 11 },    // M_A1
    { _item, M_A,           0, 22 },    // M_A2
    { _item, M_A,           0, 0 },        // M_A3
    { _item, M_B,           0, 0 },        // M_B1
    { _item, M_B,           0, 0 },        // M_B2
    { _item, M_C,           0, 0 },        // M_C1
    { _item, M_A2,          0, 0 },        // M_A2A
    { _item, M_C,           PIF_MENU_CONTROL_F_MODAL, 0 },     // M_MODAL
    { _item, M_A,           0, 44 },    // M_A4, a child of M_A written last of all
    { _item, PIF_MENU_CONTROL_NONE, 0, 0 },        // M_HOME2, a second root
    { _item, M_HOME,        PIF_MENU_CONTROL_F_SKIP, 0 },      // M_ALERT, raised by the machine alone
};

static void _clearLog(void)
{
    s_len = 0;
    s_log[0] = 0;
}

// The memory is a build option, so every test that is not about it goes through these two and reads the
// same either way.
static void _memoryOn(PifMenuControl *p_owner)
{
#ifdef PIF_USE_MENU_MEMORY
    pifMenuControl_UseMemory(p_owner);
#else
    (void)p_owner;
#endif
}

static void _memoryOff(PifMenuControl *p_owner)
{
#ifdef PIF_USE_MENU_MEMORY
    pifMenuControl_Clear(p_owner);
#else
    (void)p_owner;
#endif
}

static void _setUp(void)
{
    _clearLog();
    _memoryOff(&s_menu);        // before Init, which clears the menu and would lose the pointer
    pifMenuControl_Init(&s_menu, PIF_ID_AUTO, c_table, M_COUNT, M_HOME);
    _memoryOn(&s_menu);
    _clearLog();
}

static void _key(PifMenuKeyId key)
{
    pifMenuControl_Key(&s_menu, key, 0);
}

// ---- the table is read through on the bench, not on every unit for ever ----

// Tables that do not hold together, which is what pifMenuControl_Check() is for.
static const PifMenuControlItem c_bad_back[] = { { NULL, PIF_MENU_CONTROL_NONE, 0, 0 }, { NULL, 9, 0, 0 } };
static const PifMenuControlItem c_cycle[] = { { NULL, 1, 0, 0 }, { NULL, 0, 0, 0 } };
static const PifMenuControlItem c_self[] = { { NULL, 0, 0, 0 } };

static void _testCheck(void)
{
    CHECK(pifMenuControl_Check(c_table, M_COUNT, M_HOME));

    CHECK(!pifMenuControl_Check(c_bad_back, 2, 0));              // a back past the table
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(!pifMenuControl_Check(c_cycle, 2, 0));                 // two that point at each other
    CHECK(!pifMenuControl_Check(c_self, 1, 0));                  // its own parent
    CHECK(!pifMenuControl_Check(c_table, M_COUNT, M_COUNT));     // home past the table
    CHECK(!pifMenuControl_Check(NULL, 2, 0));
}

static void _testInit(void)
{
    PifMenuControl menu;

    _setUp();
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME);
    CHECK(pifMenuControl_IsDirty(&s_menu));

    // What Init still refuses: it looks at the size of the table and at nothing inside it.
    CHECK(!pifMenuControl_Init(&menu, PIF_ID_AUTO, c_table, M_COUNT, M_COUNT));    // home past the table
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(!pifMenuControl_Init(&menu, PIF_ID_AUTO, NULL, 2, 0));
    CHECK(!pifMenuControl_Init(&menu, PIF_ID_AUTO, c_table, 0, 0));

    // And a table that would not pass the check is taken all the same, so that a shipped build need not
    // carry the walk. A ring of backs goes round; it does not go off the end of anything.
    CHECK(pifMenuControl_Init(&menu, PIF_ID_AUTO, c_cycle, 2, 0));
    pifMenuControl_Key(&menu, MK_BACK, 0);
    pifMenuControl_Key(&menu, MK_BACK, 0);
    pifMenuControl_Draw(&menu);
    CHECK(pifMenuControl_Current(&menu) < 2);
}

static void _testTree(void)
{
    _setUp();
    CHECK(pifMenuControl_Parent(&s_menu, M_A2A) == M_A2);
    CHECK(pifMenuControl_Parent(&s_menu, M_HOME) == PIF_MENU_CONTROL_NONE);
    CHECK(pifMenuControl_Parent(&s_menu, M_COUNT) == PIF_MENU_CONTROL_NONE);
    CHECK(pifMenuControl_FirstChild(&s_menu, M_A) == M_A1);
    CHECK(pifMenuControl_FirstChild(&s_menu, M_A1) == PIF_MENU_CONTROL_NONE);
    CHECK(pifMenuControl_FirstChild(&s_menu, M_C) == M_C1);

#ifdef PIF_USE_MENU_LIST
    // The same children counted and numbered, which is what a list is drawn from.
    CHECK(pifMenuControl_ChildCount(&s_menu, M_A) == 4);
    CHECK(pifMenuControl_ChildCount(&s_menu, M_HOME) == 3);        // M_ALERT is of PIF_MENU_CONTROL_F_SKIP
    CHECK(pifMenuControl_ChildCount(&s_menu, M_A1) == 0);
    CHECK(pifMenuControl_Nth(&s_menu, M_A, 0) == M_A1);
    CHECK(pifMenuControl_Nth(&s_menu, M_A, 3) == M_A4);            // written last of all, fourth in the list
    CHECK(pifMenuControl_Nth(&s_menu, M_A, 4) == PIF_MENU_CONTROL_NONE);
    CHECK(pifMenuControl_Position(&s_menu, M_A1) == 0);
    CHECK(pifMenuControl_Position(&s_menu, M_A4) == 3);
    CHECK(pifMenuControl_Position(&s_menu, M_ALERT) == PIF_MENU_CONTROL_NONE);     // it stands in no list
#endif

    // The byte of an item is the application's: pifMenuControl hands it back and makes nothing of it.
    CHECK(pifMenuControl_Data(&s_menu, M_A1) == 11);
    CHECK(pifMenuControl_Data(&s_menu, M_A4) == 44);
    CHECK(pifMenuControl_Data(&s_menu, M_A3) == 0);
    CHECK(pifMenuControl_Data(&s_menu, M_COUNT) == 0);
}

// ---- moving about ----

// ENTER goes in, BACK comes out, and the item is told as it goes.
static void _testEnterBack(void)
{
    _setUp();
    _key(MK_ENTER);                     // home -> its first child
    CHECK(!strcmp(s_log, "1O"));
    _clearLog();
    _key(MK_ENTER);                     // M_A -> M_A1
    CHECK(!strcmp(s_log, "4O"));
    CHECK(pifMenuControl_Current(&s_menu) == M_A1);
    _clearLog();
    _key(MK_BACK);
    CHECK(!strcmp(s_log, "1O"));
    _key(MK_BACK);
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME);
}

// A leaf has nothing to go into, so ENTER is a choice the item acts on.
static void _testSelect(void)
{
    _setUp();
    pifMenuControl_Goto(&s_menu, M_A1);
    _clearLog();
    _key(MK_ENTER);
    CHECK(!strcmp(s_log, "4S"));
    CHECK(pifMenuControl_Current(&s_menu) == M_A1);
}

// UP and DOWN run through the children of one parent and round the ends. M_A4 is written last in the table
// and is still the sibling after M_A3.
static void _testSiblings(void)
{
    _setUp();
    pifMenuControl_Goto(&s_menu, M_A1);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A2);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A3);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A4);        // past M_B1 .. M_MODAL in the table
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A1);        // round to the first
    _key(MK_UP);
    CHECK(pifMenuControl_Current(&s_menu) == M_A4);        // and round the other way
    _key(MK_UP);
    CHECK(pifMenuControl_Current(&s_menu) == M_A3);

    // The roots are siblings of each other, which is what a home screen of several pages wants: UP and DOWN
    // turn the pages, ENTER goes into the menu under whichever is showing.
    pifMenuControl_Goto(&s_menu, M_HOME);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME2);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME);
    _key(MK_UP);
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME2);
}

// An only child has nowhere to go and stays where it is, without being entered again.
static void _testOnlyChild(void)
{
    _setUp();
    pifMenuControl_Goto(&s_menu, M_A2A);
    _clearLog();
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A2A);
    _key(MK_UP);
    CHECK(pifMenuControl_Current(&s_menu) == M_A2A);
    CHECK(!strcmp(s_log, ""));
}

// BACK at a root goes home, and home itself has nowhere further to go.
static void _testBackAtRoot(void)
{
    _setUp();
    pifMenuControl_Goto(&s_menu, M_HOME);
    _clearLog();
    _key(MK_BACK);
    CHECK(!strcmp(s_log, ""));
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME);
}

// ---- an item that reads the keys itself ----

// A screen the machine raises is in the tree but out of the way: BACK leads out of it, nothing walks into it.
static void _testSkip(void)
{
    _setUp();
    _key(MK_ENTER);                                 // home -> its first child, never M_ALERT
    CHECK(pifMenuControl_Current(&s_menu) == M_A);
    CHECK(pifMenuControl_FirstChild(&s_menu, M_HOME) == M_A);

    // Walking the children of home goes right round without meeting it: M_C is the last one reached.
    pifMenuControl_Goto(&s_menu, M_C);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A);
    _key(MK_UP);
    CHECK(pifMenuControl_Current(&s_menu) == M_C);

    // Only the application reaches it, and BACK leads out the usual way.
    pifMenuControl_Goto(&s_menu, M_ALERT);
    CHECK(pifMenuControl_Current(&s_menu) == M_ALERT);
    _key(MK_BACK);
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME);

    // Standing on it, a key still leads away: it is in the tree, not a trap.
    pifMenuControl_Goto(&s_menu, M_ALERT);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A);
}

static void _testModal(void)
{
    _setUp();
    pifMenuControl_Goto(&s_menu, M_MODAL);
    _clearLog();
    CHECK(!pifMenuControl_Key(&s_menu, MK_UP, 0));
    CHECK(!pifMenuControl_Key(&s_menu, MK_ENTER, 0));
    CHECK(!pifMenuControl_Key(&s_menu, MK_BACK, 0));
    CHECK(!pifMenuControl_Key(&s_menu, MK_LEFT, 0));
    CHECK(!strcmp(s_log, ""));                      // it was told nothing and went nowhere
    CHECK(pifMenuControl_Current(&s_menu) == M_MODAL);

    // Only the application brings it back.
    pifMenuControl_Home(&s_menu);
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME);
}

// LEFT and RIGHT are nobody's business here, so they are handed back for the application to use.
static void _testUnusedKeys(void)
{
    _setUp();
    CHECK(!pifMenuControl_Key(&s_menu, MK_LEFT, 0));
    CHECK(!pifMenuControl_Key(&s_menu, MK_RIGHT, 0));
    CHECK(!pifMenuControl_Key(&s_menu, MK_NONE, 0));
    CHECK(pifMenuControl_Key(&s_menu, MK_ENTER, 0));
}

// ---- the editor ----

#ifdef PIF_USE_MENU_EDIT

static void _testEdit(void)
{
    _setUp();
    pifMenuControl_Goto(&s_menu, M_A1);
    CHECK(pifMenuControl_OpenEdit(&s_menu, 10, 0, 20, 5, FALSE));
    CHECK(pifMenuControl_IsEditing(&s_menu));
    CHECK(pifMenuControl_Value(&s_menu) == 10);

    _key(MK_UP);
    CHECK(pifMenuControl_Value(&s_menu) == 15);
    _key(MK_UP);
    CHECK(pifMenuControl_Value(&s_menu) == 20);
    _key(MK_UP);
    CHECK(pifMenuControl_Value(&s_menu) == 20);            // it stops at the end
    _key(MK_DOWN);
    CHECK(pifMenuControl_Value(&s_menu) == 15);

    _clearLog();
    _key(MK_ENTER);
    CHECK(!strcmp(s_log, "4C"));
    CHECK(!pifMenuControl_IsEditing(&s_menu));
    CHECK(pifMenuControl_Value(&s_menu) == 15);            // still readable from MCW_COMMIT

    // The menu moves again once the editor has closed.
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A2);
}

static void _testEditWrap(void)
{
    _setUp();
    CHECK(pifMenuControl_OpenEdit(&s_menu, 0, 0, 23, 1, TRUE));
    _key(MK_DOWN);
    CHECK(pifMenuControl_Value(&s_menu) == 23);            // round to the top
    _key(MK_UP);
    CHECK(pifMenuControl_Value(&s_menu) == 0);

    // A value given outside the range is brought into it.
    CHECK(pifMenuControl_OpenEdit(&s_menu, 99, 0, 23, 1, TRUE));
    CHECK(pifMenuControl_Value(&s_menu) == 23);
    CHECK(pifMenuControl_OpenEdit(&s_menu, -5, 0, 23, 1, TRUE));
    CHECK(pifMenuControl_Value(&s_menu) == 0);

    CHECK(!pifMenuControl_OpenEdit(&s_menu, 0, 10, 0, 1, FALSE));      // max below min
    CHECK(!pifMenuControl_OpenEdit(&s_menu, 0, 0, 10, 0, FALSE));      // a step of nothing
    CHECK(pif_error == E_INVALID_PARAM);
}

static void _testEditCancel(void)
{
    _setUp();
    pifMenuControl_Goto(&s_menu, M_A1);
    pifMenuControl_OpenEdit(&s_menu, 10, 0, 20, 1, FALSE);
    _clearLog();
    _key(MK_BACK);
    CHECK(!strcmp(s_log, "4X"));
    CHECK(!pifMenuControl_IsEditing(&s_menu));
    CHECK(pifMenuControl_Current(&s_menu) == M_A1);        // cancelling leaves the item where it was

    // Closing it by hand says nothing to the item.
    pifMenuControl_OpenEdit(&s_menu, 10, 0, 20, 1, FALSE);
    _clearLog();
    pifMenuControl_CloseEdit(&s_menu);
    CHECK(!strcmp(s_log, ""));
    CHECK(!pifMenuControl_IsEditing(&s_menu));
}

#endif	// PIF_USE_MENU_EDIT

// ---- brought up from outside, and redrawn when asked ----

static void _testGoto(void)
{
    _setUp();
    _clearLog();
    pifMenuControl_Goto(&s_menu, M_B2);
    CHECK(!strcmp(s_log, "8O"));

    // The same item again only asks for a redraw: a question counting down must not be entered anew each
    // time the application shows it.
    _clearLog();
    pifMenuControl_Goto(&s_menu, M_B2);
    CHECK(!strcmp(s_log, ""));
    CHECK(pifMenuControl_IsDirty(&s_menu));

    pifMenuControl_Goto(&s_menu, M_COUNT);                 // past the table: nothing happens
    CHECK(pifMenuControl_Current(&s_menu) == M_B2);

#ifdef PIF_USE_MENU_EDIT
    // It closes an editor that was open, since the item it belonged to is no longer showing.
    pifMenuControl_OpenEdit(&s_menu, 1, 0, 9, 1, FALSE);
    pifMenuControl_Goto(&s_menu, M_HOME);
    CHECK(!pifMenuControl_IsEditing(&s_menu));
#endif
}

static void _testDirty(void)
{
    _setUp();
    CHECK(pifMenuControl_IsDirty(&s_menu));                // Init leaves it to be drawn
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(!strcmp(s_log, "0D"));
    CHECK(!pifMenuControl_IsDirty(&s_menu));

    // Every move asks for one, and so does the application when what it draws has changed.
    _key(MK_ENTER);
    CHECK(pifMenuControl_IsDirty(&s_menu));
    pifMenuControl_Draw(&s_menu);
    CHECK(!pifMenuControl_IsDirty(&s_menu));
    pifMenuControl_SetDirty(&s_menu);
    CHECK(pifMenuControl_IsDirty(&s_menu));

    // A key the menu has no use for changes nothing.
    pifMenuControl_Draw(&s_menu);
    _key(MK_RIGHT);
    CHECK(!pifMenuControl_IsDirty(&s_menu));
}


// ---- a parent that shows its children at once ----

#ifdef PIF_USE_MENU_LIST

// The parent draws what goes round the list, and the children of the window draw themselves as rows.
static void _testList(void)
{
    _setUp();
    pifMenuControl_SetRows(&s_menu, 2);
    pifMenuControl_Goto(&s_menu, M_A1);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(!strcmp(s_log, "1D 4R0 5R1"));
    CHECK(pifMenuControl_Top(&s_menu) == 0);

    // The cursor is still in the window, so nothing scrolls.
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_A2);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(!strcmp(s_log, "1D 4R0 5R1"));

    // It leaves the window, which follows it by one row and no more.
    _key(MK_DOWN);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(pifMenuControl_Top(&s_menu) == 1);
    CHECK(!strcmp(s_log, "1D 5R0 6R1"));

    _key(MK_DOWN);                              // M_A4, which is written last of all in the table
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(pifMenuControl_Top(&s_menu) == 2);
    CHECK(!strcmp(s_log, "1D 6R0 12R1"));

    // Round to the first, and the window comes back with it.
    _key(MK_DOWN);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(pifMenuControl_Current(&s_menu) == M_A1);
    CHECK(pifMenuControl_Top(&s_menu) == 0);
    CHECK(!strcmp(s_log, "1D 4R0 5R1"));
}

// A window with room to spare is never scrolled: it draws what there is and leaves the rest to the
// application, which knows what its display does with a row nobody wrote.
static void _testListShort(void)
{
    _setUp();
    pifMenuControl_SetRows(&s_menu, 7);
    pifMenuControl_Goto(&s_menu, M_A4);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(pifMenuControl_Top(&s_menu) == 0);
    CHECK(!strcmp(s_log, "1D 4R0 5R1 6R2 12R3"));

    // Home has three children of its own, M_ALERT not being one of them.
    pifMenuControl_Goto(&s_menu, M_B);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(!strcmp(s_log, "0D 1R0 2R1 3R2"));
}

// A screen the machine raised has the display to itself, wherever in the tree it happens to sit.
static void _testListSkip(void)
{
    _setUp();
    pifMenuControl_SetRows(&s_menu, 2);
    pifMenuControl_Goto(&s_menu, M_ALERT);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(!strcmp(s_log, "14D"));

    // And a child of a parent that shows one child at a time is a screen of its own as before.
    pifMenuControl_Goto(&s_menu, M_B1);
    _clearLog();
    pifMenuControl_Draw(&s_menu);
    CHECK(!strcmp(s_log, "7D"));
}

#endif	// PIF_USE_MENU_LIST

// ---- coming back to where the work was ----

#ifdef PIF_USE_MENU_MEMORY
static void _testLastChild(void)
{
    _setUp();
    _key(MK_ENTER);                             // home -> M_A, the first of its children
    _key(MK_DOWN);
    _key(MK_DOWN);
    CHECK(pifMenuControl_Current(&s_menu) == M_C);
    _key(MK_ENTER);
    CHECK(pifMenuControl_Current(&s_menu) == M_C1);
    _key(MK_BACK);
    _key(MK_BACK);
    CHECK(pifMenuControl_Current(&s_menu) == M_HOME);

    // In again, and it lands where the work was and not at the top of the list.
    _key(MK_ENTER);
    CHECK(pifMenuControl_Current(&s_menu) == M_C);

    // A parent never been into goes to its first child, as it always did.
    pifMenuControl_Goto(&s_menu, M_B);
    _key(MK_ENTER);
    CHECK(pifMenuControl_Current(&s_menu) == M_B1);

    // A screen the machine raised is not somewhere ENTER goes back to: the first child answers again.
    pifMenuControl_Goto(&s_menu, M_ALERT);
    pifMenuControl_Home(&s_menu);
    _key(MK_ENTER);
    CHECK(pifMenuControl_Current(&s_menu) == M_A);
}
#endif	// PIF_USE_MENU_MEMORY


// A menu that was not given the memory goes to the first child every time, which is what a product that
// would rather keep the bytes gets. It is the same code path a build without PIF_USE_MENU_MEMORY takes,
// so this stands whichever way the module was built.
static void _testNoMemory(void)
{
    PifMenuControl plain;

    _clearLog();
    CHECK(pifMenuControl_Init(&plain, PIF_ID_AUTO, c_table, M_COUNT, M_HOME));
    pifMenuControl_Key(&plain, MK_ENTER, 0);                // home -> M_A, its first child
    pifMenuControl_Key(&plain, MK_DOWN, 0);
    pifMenuControl_Key(&plain, MK_DOWN, 0);
    CHECK(pifMenuControl_Current(&plain) == M_C);
    pifMenuControl_Key(&plain, MK_BACK, 0);
    CHECK(pifMenuControl_Current(&plain) == M_HOME);
    pifMenuControl_Key(&plain, MK_ENTER, 0);
    CHECK(pifMenuControl_Current(&plain) == M_A);           // the first child again, not where it was

#ifdef PIF_USE_MENU_MEMORY
    // Given the room, the same menu remembers from then on.
    CHECK(pifMenuControl_UseMemory(&plain));
    pifMenuControl_Key(&plain, MK_DOWN, 0);
    pifMenuControl_Key(&plain, MK_DOWN, 0);
    CHECK(pifMenuControl_Current(&plain) == M_C);
    pifMenuControl_Key(&plain, MK_BACK, 0);
    pifMenuControl_Key(&plain, MK_ENTER, 0);
    CHECK(pifMenuControl_Current(&plain) == M_C);

    // And told again, it forgets: a menu that has been reset starts at the top of every page.
    CHECK(pifMenuControl_UseMemory(&plain));
    pifMenuControl_Key(&plain, MK_BACK, 0);
    pifMenuControl_Key(&plain, MK_ENTER, 0);
    CHECK(pifMenuControl_Current(&plain) == M_A);
#endif
    _memoryOff(&plain);
}


typedef struct StTestCase
{
    const char* p_name;
    void (*test)(void);
} TestCase;

int main(void)
{
    static const TestCase kTests[] = {
        { "check reads the table", _testCheck },
        { "init", _testInit },
        { "without the memory", _testNoMemory },
        { "tree", _testTree },
        { "enter and back", _testEnterBack },
        { "select", _testSelect },
        { "siblings", _testSiblings },
        { "only child", _testOnlyChild },
        { "back at root", _testBackAtRoot },
        { "skip", _testSkip },
        { "modal", _testModal },
        { "unused keys", _testUnusedKeys },
#ifdef PIF_USE_MENU_EDIT
        { "edit", _testEdit },
        { "edit wrap", _testEditWrap },
        { "edit cancel", _testEditCancel },
#endif
        { "goto", _testGoto },
        { "dirty", _testDirty },
#ifdef PIF_USE_MENU_LIST
        { "list", _testList },
        { "list shorter than the window", _testListShort },
        { "a screen of its own in a list", _testListSkip },
#endif
#ifdef PIF_USE_MENU_MEMORY
        { "last child", _testLastChild },
#endif
    };
    unsigned i, failed = 0;

    // Four builds of this file run in the suite, so each says which options it was given.
    printf("test_pif_menu_control"
#ifdef PIF_USE_MENU_MEMORY
            " +memory"
#endif
#ifdef PIF_USE_MENU_LIST
            " +list"
#endif
#ifdef PIF_USE_MENU_EDIT
            " +edit"
#endif
            "\n");
    for (i = 0; i < sizeof(kTests) / sizeof(kTests[0]); i++) {
        s_failed = FALSE;
        (*kTests[i].test)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", kTests[i].p_name);
        if (s_failed) failed++;
    }
    printf("%u failed\n", failed);
    return failed ? 1 : 0;
}
