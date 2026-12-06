// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_menu_control.h
 * @brief A menu as a table: where each screen sits in the tree, and what draws it.
 *
 * A product with a small display and a few keys spends most of its UI code on the same three things -- which
 * screen is showing, how the keys move between them, and knowing when to redraw. Those are here. What a
 * screen looks like stays in the application, in one function per item:
 *
 *     enum { M_HOME, M_MENU, M_INTERVAL, M_CLOCK, M_COUNT };
 *
 *     static const PifMenuControlItem c_menu[] = {
 *         { _drawHome,     PIF_MENU_CONTROL_NONE, 0 },                 // M_HOME:     the root
 *         { _drawMenu,     M_HOME,        0 },                   		// M_MENU:     its child
 *         { _drawInterval, M_MENU,        0 },                  		// M_INTERVAL: a leaf
 *         { _drawClock,    M_MENU,        PIF_MENU_CONTROL_F_MODAL },  // M_CLOCK:    takes the keys itself
 *     };
 *
 *     pifMenuControl_Init(&s_menu, PIF_ID_AUTO, c_menu, M_COUNT, M_HOME);
 *
 * **A parent is the whole tree.** An item holds the index of its parent and nothing else, so there is one
 * place a relation is written and no second place to contradict it. The children of an item are every item
 * whose back is that item, in the order of the table, and they need not sit together: an item may be added
 * anywhere. Finding them is a walk of the table, which at a key press costs nothing.
 *
 * **The keys.** UP and DOWN move between the children of one parent and wrap round at the ends; ENTER goes
 * into the first child of an item, or, for an item with no child, calls it with MCW_SELECT; BACK goes to the
 * parent, and at the root to the home item. A product whose pad has no BACK key gives that key's place in
 * the keymap of pifMenuKey to the one it does have -- LEFT, usually -- and nothing else changes.
 *
 * **An item of PIF_MENU_CONTROL_F_SKIP is only reached by name.** It is in the tree, so BACK leads out of it the
 * usual way, but UP, DOWN and ENTER walk past it. That is where a screen the machine raises itself belongs.
 *
 * **An item of PIF_MENU_CONTROL_F_MODAL keeps the keys.** Editing a name a character at a time, setting a clock
 * field by field, asking a question that must be answered: these read the keys their own way. While such an
 * item is current pifMenuControl_Key() uses nothing and gives FALSE back, and the application reads the key itself.
 * Only pifMenuControl_Goto() and pifMenuControl_Home() bring it back.
 *
 * **An item of PIF_MENU_CONTROL_F_LIST shows its children at once, where the build asks for it.** It takes
 * PIF_USE_MENU_LIST. A display of several rows draws a page as a
 * list with the cursor on one row of it, where a display of two rows shows one child at a time. The tree is
 * the same either way: which of the two it is belongs to the parent, not to the menu, so one menu may hold
 * both. pifMenuControl_Draw() then calls the parent with MCW_DRAW, for the title and whatever else goes round the
 * list, and each child of the window with MCW_ROW, pifMenuControl_Row() saying which row it fell on. The window
 * follows the cursor by itself, and pifMenuControl_SetRows() says how big it is.
 *
 * **ENTER goes back to the child it was last in, where the build asks for it.** PIF_USE_MENU_MEMORY puts
 * that in, and pifMenuControl_UseMemory() takes the one byte an item it needs: a page left and taken up
 * again then lands on the item that was being looked at instead of at the top of the list. Without it
 * ENTER goes to the first child, and the menu costs nothing that was not asked for.
 *
 * **The editor, where the build asks for it.** PIF_USE_MENU_EDIT puts it in. One number in a range, which
 * is what most leaves of a menu come down to, is held here:
 * pifMenuControl_OpenEdit() takes it, UP and DOWN move it by its step, ENTER calls the item with MCW_COMMIT and
 * BACK with MCW_CANCEL. The item draws the number and stores it; the counting, the range and the wrapping are
 * not written again for each one.
 *
 * **Drawing is asked for, not done.** A change sets a mark, and a task of the application draws when it is
 * convenient: pifMenuControl_IsDirty() and then pifMenuControl_Draw(), which calls the current item with MCW_DRAW. That
 * keeps a state machine from waiting on a slow display, and it keeps a screen from being drawn three times
 * for one key.
 */
#ifndef PIF_MENU_CONTROL_H
#define PIF_MENU_CONTROL_H


#include "ui/pif_menu_key.h"


#define PIF_MENU_CONTROL_NONE		0xFF	///< No item: the back of a root, and what a search gives when it fails

#define PIF_MENU_CONTROL_F_MODAL	0x01	///< The item reads the keys itself: pifMenuControl_Key() uses none of them
/// UP, DOWN and ENTER pass it by: only pifMenuControl_Goto() reaches it. A screen the machine puts up of its own
/// accord -- a fault, a question that has to be answered -- sits in the tree so that BACK knows where to go
/// from it, without turning up in the round of screens the user walks through.
#define PIF_MENU_CONTROL_F_SKIP		0x02
#ifdef PIF_USE_MENU_LIST
/// Its children are one screen, a list with the cursor on one of them, instead of a screen each. The parent
/// is drawn with MCW_DRAW and the children of the window with MCW_ROW, and pifMenuControl_SetRows() says how
/// many of them fit. An item of PIF_MENU_CONTROL_F_SKIP is never a row of one: it has the screen to itself
/// wherever it sits.
#define PIF_MENU_CONTROL_F_LIST		0x04
#endif


struct StPifMenuControl;
typedef struct StPifMenuControl PifMenuControl;

/**
 * @brief Why an item is being called, in the order the three of them can happen.
 *
 * Only the drawing has to be answered -- MCW_DRAW, or MCW_ROW for an item that is a row of a list. An item
 * that draws and does nothing else writes one line for it and returns for everything else. The rest are
 * offered, not demanded.
 *
 * None of them is a key. MCW_SELECT is the only one a key raises on its own, and it is named for what the
 * user did -- chose this item -- not for which key did it.
 */
typedef enum EnPifMenuControlWhy
{
	// Showing: this item has become the screen.
	MCW_OPEN,	///< It is the current item now, from a key or from pifMenuControl_Goto(). Set up what it shows.

	// Drawing: the one an item cannot do without.
	MCW_DRAW,	///< Draw it. From pifMenuControl_Draw(), which a task of the application calls.
#ifdef PIF_USE_MENU_LIST
	MCW_ROW,	///< Draw it as one row of the list its parent shows. pifMenuControl_Row() says which row.
#endif

	// Acting: what the user did on it.
	MCW_SELECT,	///< It was chosen, and it has no child to go into. Do what it is for.
#ifdef PIF_USE_MENU_EDIT
	MCW_COMMIT,	///< The editor was closed on a value: pifMenuControl_Value() is it. Keep it.
	MCW_CANCEL,	///< The editor was left instead. The item may stay as it was.
#endif
} PifMenuControlWhy;

/**
 * @brief Draws one item and does what it is for.
 *
 * The same function may serve several items, which is what keeps a table of two dozen screens down to a
 * handful of functions: index says which item, and p_owner->p_context is the application's.
 *
 *     static void _item(PifMenuControl *p_menu, uint8_t index, PifMenuControlWhy why)
 *     {
 *         switch (why) {
 *         case MCW_DRAW:                             // the only one that has to be answered
 *             if (pifMenuControl_IsEditing(p_menu)) _showNumber(pifMenuControl_Value(p_menu));
 *             else _showName(index);
 *             break;
 *
 *         case MCW_SELECT:                           // chosen, and it has no child
 *             pifMenuControl_OpenEdit(p_menu, g_rpm, 30, 200, 5, FALSE);
 *             break;
 *
 *         case MCW_COMMIT:                           // the editor was closed on a value
 *             g_rpm = pifMenuControl_Value(p_menu);
 *             pifMenuControl_Home(p_menu);
 *             break;
 *
 *         default:                                  // MCW_OPEN and MCW_CANCEL are of no use here
 *             break;
 *         }
 *     }
 *
 * An item that only shows something needs none of that:
 *
 *     static void _showOnly(PifMenuControl *p_menu, uint8_t index, PifMenuControlWhy why)
 *     {
 *         if (why == MCW_DRAW) _showReading();
 *     }
 *
 * @param p_owner The menu.
 * @param index The item, its place in the table.
 * @param why What is wanted of it.
 */
typedef void (*PifActMenuControlItem)(PifMenuControl *p_owner, uint8_t index, PifMenuControlWhy why);

/**
 * @class StPifMenuControlItem
 * @brief One line of the table: a screen, and where it sits.
 *
 * The table is const, so it costs no RAM on a machine that reads its constants where they are.
 */
typedef struct StPifMenuControlItem
{
	PifActMenuControlItem act_item;	///< Draws it and does what it is for, or NULL for an item that only groups
	uint8_t back;					///< Its parent, or PIF_MENU_CONTROL_NONE for a root
	uint8_t flags;					///< PIF_MENU_CONTROL_F_MODAL, PIF_MENU_CONTROL_F_SKIP, PIF_MENU_CONTROL_F_LIST, or 0
	uint8_t data;					///< The application's, which pifMenuControl never reads: see pifMenuControl_Data()
} PifMenuControlItem;

/**
 * @class StPifMenuControl
 * @brief Which screen is showing, and the number being edited on it.
 */
struct StPifMenuControl
{
	// Public Member Variable
	PifContext *p_context;				///< The application's, for the item functions to find it again

	// Read-only Member Variable
	PifId _id;							///< Instance ID
	const PifMenuControlItem *_p_table;	///< The table, which outlives the menu
	uint8_t _count;						///< Items in it
	uint8_t _home;						///< Where pifMenuControl_Home() goes, and BACK from a root
	uint8_t _current;					///< The item showing
#ifdef PIF_USE_MENU_LIST
	uint8_t _rows;						///< Children of a PIF_MENU_CONTROL_F_LIST parent that fit on the screen at once
	uint8_t _top;						///< First of them that is drawn, which follows the cursor
	uint8_t _row;						///< Row an item is drawn on, while it is being called with MCW_ROW
#endif
#ifdef PIF_USE_MENU_MEMORY
	uint8_t *__p_last;					///< pifMenuControl_UseMemory(): the child last shown under each item
#endif
	BOOL _dirty;						///< Something changed and the screen has not been drawn since
#ifdef PIF_USE_MENU_EDIT
	BOOL _editing;						///< The editor is open
	int16_t _value;						///< What it is at
	int16_t _min;						///< Lowest it may go
	int16_t _max;						///< Highest it may go
	int16_t _step;						///< What UP and DOWN add
	BOOL _wrap;							///< It goes round at the ends instead of stopping
#endif
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Reads a table through and says whether it holds together. For a development build.
 *
 * Every back has to name an item of the table or be PIF_MENU_CONTROL_NONE, no item may be its own
 * ancestor, and home has to name an item. All three are mistakes of writing and not of running: the table
 * is const, so one that is wrong is wrong on the bench and never afterwards. That is why this is not in
 * pifMenuControl_Init() -- a product would otherwise carry the walk, and the flash it takes, for the life
 * of every unit to learn what one run on the bench already told it.
 *
 *     #ifdef PIF_DEBUG
 *         if (!pifMenuControl_Check(c_items, MENU_COUNT, MENU_HOME)) return FALSE;
 *     #endif
 *
 * A table that would fail it is still taken, and still does not misbehave beyond the menu: a back that
 * names nothing leads nowhere and a ring of them goes round. It is wrong, not dangerous, which is what
 * lets the check be left out of a shipped build.
 *
 * @param p_table The table.
 * @param count Items in it.
 * @param home The item to start on.
 * @return TRUE if it holds together, FALSE with E_INVALID_PARAM.
 */
BOOL pifMenuControl_Check(const PifMenuControlItem *p_table, uint8_t count, uint8_t home);

/**
 * @brief Sets a menu up on the home item and calls it with MCW_OPEN.
 *
 * It takes nothing, so there is nothing to give back: a menu is set up where it stands and never needs
 * clearing.
 *
 * @param p_owner The menu.
 * @param id Instance ID. PIF_ID_AUTO takes the next free one.
 * @param p_table The table, which is not copied and so outlives the menu.
 * @param count Items in it, 1 to PIF_MENU_CONTROL_NONE - 1.
 * @param home The item to start on and to come back to.
 * @return TRUE on success. FALSE with E_INVALID_PARAM for a count or a home that says nothing. Whether
 *         the table itself holds together is pifMenuControl_Check()'s business.
 */
BOOL pifMenuControl_Init(PifMenuControl *p_owner, PifId id, const PifMenuControlItem *p_table, uint8_t count, uint8_t home);

#ifdef PIF_USE_MENU_MEMORY

/**
 * @brief Takes the room to remember which child each item was last in, so that ENTER goes back there.
 *
 * Without it ENTER goes to the first child every time. With it, a page left and taken up again lands on
 * the item that was being looked at, which is the difference between a menu that is pleasant to work in
 * and one that is tiring. It is one byte an item.
 *
 * It takes a build option and a call: PIF_USE_MENU_MEMORY puts the feature in the module, and this turns
 * it on for one menu, so a product with two of them may give it to the one that is worth it. Called
 * again, it forgets where every page was, which is what a menu that has been reset wants.
 *
 * Call it after pifMenuControl_Init(), which clears the menu.
 *
 * @return TRUE on success. FALSE with E_OUT_OF_HEAP.
 */
BOOL pifMenuControl_UseMemory(PifMenuControl *p_owner);

/**
 * @brief Gives back what pifMenuControl_UseMemory() took.
 *
 * A menu that lives as long as the product never needs it. Setting the same menu up again does: it is
 * pifMenuControl_Init() that clears the menu, and with it the pointer this would have freed.
 */
void pifMenuControl_Clear(PifMenuControl *p_owner);

#endif	// PIF_USE_MENU_MEMORY

#ifdef PIF_USE_MENU_LIST
/**
 * @brief Says how many children of a PIF_MENU_CONTROL_F_LIST item are on the screen at once.
 *
 * It is the rows of the display, less whatever the parent draws round them. The default is 1, which shows
 * the cursor alone and is what a display of two rows comes down to.
 *
 * @param rows 1 or more; 0 is taken as 1.
 */
void pifMenuControl_SetRows(PifMenuControl *p_owner, uint8_t rows);
#endif

/**
 * @brief Takes a key, from the evt_key of pifMenuKey or from the application.
 *
 * @param key The key.
 * @param repeat 0 for a press, then the count of a held key. The editor moves by its step either way, so a
 *        held key runs through a range as fast as the keys repeat.
 * @return TRUE if the menu used the key. FALSE for a key it has no use for, and for every key while an item
 *         of PIF_MENU_CONTROL_F_MODAL is showing, so that the application may read it instead.
 */
BOOL pifMenuControl_Key(PifMenuControl *p_owner, PifMenuKeyId key, uint16_t repeat);

/**
 * @brief Shows an item, wherever the menu was.
 *
 * The new item is called with MCW_OPEN, the editor is closed without MCW_COMMIT or MCW_CANCEL, and the screen
 * is marked to be drawn. It is how an application brings up what the machine has to say -- a fault, a
 * question -- over whatever the user was doing.
 *
 * @param index The item. An index past the table does nothing.
 */
void pifMenuControl_Goto(PifMenuControl *p_owner, uint8_t index);

/**
 * @brief Shows the home item, as pifMenuControl_Goto() does.
 */
void pifMenuControl_Home(PifMenuControl *p_owner);

/**
 * @brief The item showing.
 */
PIF_STATIC_INLINE uint8_t pifMenuControl_Current(PifMenuControl *p_owner) { return p_owner->_current; }

/**
 * @brief The data byte of an item, which the table writes and pifMenuControl never reads.
 *
 * It is what lets one function serve a whole page of items that differ only in which value they stand for:
 * the entry of a parameter dictionary, the field of a clock, the channel of a motor. Without it the
 * application writes a second table beside the first, in the same order, to say the same thing.
 *
 * @param index The item. 0 for an index past the table.
 */
PIF_STATIC_INLINE uint8_t pifMenuControl_Data(PifMenuControl *p_owner, uint8_t index)
{
	return index < p_owner->_count ? p_owner->_p_table[index].data : 0;
}

/**
 * @brief The parent of an item, or PIF_MENU_CONTROL_NONE for a root or an index past the table.
 */
uint8_t pifMenuControl_Parent(PifMenuControl *p_owner, uint8_t index);

/**
 * @brief The first child of an item in the order of the table that UP and DOWN may reach, or PIF_MENU_CONTROL_NONE
 *        for an item with none. An item of PIF_MENU_CONTROL_F_SKIP is passed by.
 */
uint8_t pifMenuControl_FirstChild(PifMenuControl *p_owner, uint8_t index);

#ifdef PIF_USE_MENU_LIST
/**
 * @brief How many children of an item UP and DOWN may reach, which is the length of its list.
 *
 * An item of PIF_MENU_CONTROL_F_SKIP is not one of them.
 */
uint8_t pifMenuControl_ChildCount(PifMenuControl *p_owner, uint8_t index);

/**
 * @brief The n-th child of an item in the order of the table, or PIF_MENU_CONTROL_NONE past the end.
 *
 * @param index The parent.
 * @param n Its place among the children, 0 for the first.
 */
uint8_t pifMenuControl_Nth(PifMenuControl *p_owner, uint8_t index, uint8_t n);

/**
 * @brief Where an item stands among its siblings, the other way round from pifMenuControl_Nth().
 *
 * @param index The item. PIF_MENU_CONTROL_NONE for one of PIF_MENU_CONTROL_F_SKIP, which is in no list, and for an index
 *        past the table.
 */
uint8_t pifMenuControl_Position(PifMenuControl *p_owner, uint8_t index);
#endif	// PIF_USE_MENU_LIST

/**
 * @brief Says the screen has changed and is to be drawn again.
 *
 * pifMenuControl sets it itself for everything it does. An application sets it when something it draws has changed
 * under it: a new reading, a clock that has ticked.
 */
void pifMenuControl_SetDirty(PifMenuControl *p_owner);

/**
 * @brief Whether the screen is waiting to be drawn.
 */
PIF_STATIC_INLINE BOOL pifMenuControl_IsDirty(PifMenuControl *p_owner) { return p_owner->_dirty; }

/**
 * @brief Draws the screen and clears the mark.
 *
 * A task of the application calls it, every 100 or 200 ms, after pifMenuControl_IsDirty(). Calling it without that
 * draws anyway, which is what a screen that has to be redrawn on a timer wants.
 *
 * The item showing is called with MCW_DRAW. With PIF_USE_MENU_LIST, where its parent is of
 * PIF_MENU_CONTROL_F_LIST, the parent is called with MCW_DRAW instead, for the title and whatever else goes
 * round the list, and then every child of the window with MCW_ROW -- the item showing among them, which is
 * the one the cursor is on, and which an item tells by comparing its own index with
 * pifMenuControl_Current(). The window is worked out here, so pifMenuControl_Top() answers for the screen
 * that was last drawn.
 */
void pifMenuControl_Draw(PifMenuControl *p_owner);

#ifdef PIF_USE_MENU_LIST
/**
 * @brief The row an item is being drawn on, while it is called with MCW_ROW. 0 is the first of the window.
 */
PIF_STATIC_INLINE uint8_t pifMenuControl_Row(PifMenuControl *p_owner) { return p_owner->_row; }

/**
 * @brief The first child of the list that is on the screen: how far a list longer than the screen has
 *        scrolled. pifMenuControl_Draw() works it out.
 */
PIF_STATIC_INLINE uint8_t pifMenuControl_Top(PifMenuControl *p_owner) { return p_owner->_top; }
#endif

#ifdef PIF_USE_MENU_EDIT

/**
 * @brief Opens the editor on the item showing.
 *
 * An item opens it from MCW_SELECT, and from then until MCW_COMMIT or MCW_CANCEL the keys move the number
 * instead of the menu. It draws the number itself, from pifMenuControl_Value(), as it is called with MCW_DRAW.
 *
 * @param value What to start at. A value outside the range is brought into it.
 * @param min Lowest it may go.
 * @param max Highest it may go, min or more.
 * @param step What UP and DOWN add, 1 or more.
 * @param wrap TRUE to go round at the ends, FALSE to stop there.
 * @return TRUE on success. FALSE with E_INVALID_PARAM for a range or a step that says nothing.
 */
BOOL pifMenuControl_OpenEdit(PifMenuControl *p_owner, int16_t value, int16_t min, int16_t max, int16_t step, BOOL wrap);

/**
 * @brief Closes the editor without calling the item, for an item that has changed its mind.
 */
void pifMenuControl_CloseEdit(PifMenuControl *p_owner);

/**
 * @brief Whether the editor is open.
 */
PIF_STATIC_INLINE BOOL pifMenuControl_IsEditing(PifMenuControl *p_owner) { return p_owner->_editing; }

/**
 * @brief What the editor is at, which is what MCW_COMMIT is about.
 */
PIF_STATIC_INLINE int16_t pifMenuControl_Value(PifMenuControl *p_owner) { return p_owner->_value; }

#endif	// PIF_USE_MENU_EDIT

#ifdef __cplusplus
}
#endif


#endif	// PIF_MENU_CONTROL_H
