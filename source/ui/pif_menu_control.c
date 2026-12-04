// SPDX-License-Identifier: BSD-3-Clause
#include "ui/pif_menu_control.h"

#include <string.h>
#ifdef PIF_USE_MENU_MEMORY
#include <stdlib.h>
#endif


static void _call(PifMenuControl *p_owner, uint8_t index, PifMenuControlWhy why)
{
	PifActMenuControlItem act;

	if (index >= p_owner->_count) return;
	act = p_owner->_p_table[index].act_item;
	if (act) (*act)(p_owner, index, why);
}

// Shows an item. The editor belongs to the item that opened it, so it closes here without a word: an item
// that wants to hear of it closes it itself before it leaves.
static void _show(PifMenuControl *p_owner, uint8_t index)
{
	uint8_t back;

	if (index >= p_owner->_count) return;

	// Going where it already is only asks for a redraw. An application that brings up the same screen again
	// and again, a question counting down, would otherwise enter it anew every second.
	if (index == p_owner->_current) {
#ifdef PIF_USE_MENU_EDIT
		p_owner->_editing = FALSE;
#endif
		p_owner->_dirty = TRUE;
		return;
	}
	back = p_owner->_p_table[index].back;
#ifdef PIF_USE_MENU_LIST
	// Another parent is another list, which has not been scrolled yet.
	if (back != p_owner->_p_table[p_owner->_current].back) p_owner->_top = 0;
#endif
#ifdef PIF_USE_MENU_EDIT
	p_owner->_editing = FALSE;
#endif
	p_owner->_current = index;
	p_owner->_dirty = TRUE;
#ifdef PIF_USE_MENU_MEMORY
	// Where ENTER goes when it comes back to the parent: a page taken up again lands on the item that was
	// being looked at, and not at the top of its list.
	// back < _count takes in PIF_MENU_CONTROL_NONE, and keeps a table that was never put through
	// pifMenuControl_Check() from writing past the end of the array.
	if (p_owner->__p_last && back < p_owner->_count) p_owner->__p_last[back] = index;
#endif
	_call(p_owner, index, MCW_OPEN);
}

// The sibling of index one step along, round the ends. The siblings are every item of the same parent, in
// the order of the table, so they need not sit together.
static uint8_t _sibling(PifMenuControl *p_owner, uint8_t index, int8_t step)
{
	uint8_t back = p_owner->_p_table[index].back;
	uint8_t i, first = PIF_MENU_CONTROL_NONE, last = PIF_MENU_CONTROL_NONE;
	uint8_t prev = PIF_MENU_CONTROL_NONE, next = PIF_MENU_CONTROL_NONE;
	BOOL seen = FALSE;

	// One walk gives the one before, the one after, and the two ends, so a step either way is answered
	// whether it has to round or not.
	for (i = 0; i < p_owner->_count; i++) {
		if (p_owner->_p_table[i].back != back) continue;
		if ((p_owner->_p_table[i].flags & PIF_MENU_CONTROL_F_SKIP) && i != index) continue;
		if (first == PIF_MENU_CONTROL_NONE) first = i;
		last = i;
		if (seen) {
			if (next == PIF_MENU_CONTROL_NONE) next = i;
		}
		else if (i == index) seen = TRUE;
		else prev = i;
	}
	if (step > 0) return next != PIF_MENU_CONTROL_NONE ? next : first;
	return prev != PIF_MENU_CONTROL_NONE ? prev : last;
}

#ifdef PIF_USE_MENU_EDIT
static int16_t _move(PifMenuControl *p_owner, int16_t value, int16_t step)
{
	int32_t v = (int32_t)value + step;

	if (v > p_owner->_max) return p_owner->_wrap ? p_owner->_min : p_owner->_max;
	if (v < p_owner->_min) return p_owner->_wrap ? p_owner->_max : p_owner->_min;
	return (int16_t)v;
}
#endif

BOOL pifMenuControl_Check(const PifMenuControlItem *p_table, uint8_t count, uint8_t home)
{
	uint8_t i, j, back;

	if (!p_table || !count || count >= PIF_MENU_CONTROL_NONE || home >= count) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// Every back has to name an item. This pass comes first on its own, because the walk below reads the
	// back of an item it has stepped to, and that one may sit further down the table than the one it
	// started from.
	for (i = 0; i < count; i++) {
		back = p_table[i].back;
		if (back != PIF_MENU_CONTROL_NONE && back >= count) {
			pif_error = E_INVALID_PARAM;
			return FALSE;
		}
	}

	// And no item may be its own ancestor: a ring of backs is a slip of writing, and catching it on the
	// bench beats watching a menu walk into itself.
	for (i = 0; i < count; i++) {
		for (j = 0, back = p_table[i].back; back != PIF_MENU_CONTROL_NONE; j++) {
			if (j >= count) {				// more steps than there are items: it never reaches a root
				pif_error = E_INVALID_PARAM;
				return FALSE;
			}
			back = p_table[back].back;
		}
	}
	return TRUE;
}

BOOL pifMenuControl_Init(PifMenuControl *p_owner, PifId id, const PifMenuControlItem *p_table, uint8_t count, uint8_t home)
{
	if (!p_owner || !p_table || !count || count >= PIF_MENU_CONTROL_NONE || home >= count) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifMenuControl));

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->_p_table = p_table;
	p_owner->_count = count;
	p_owner->_home = home;
	p_owner->_current = home;
#ifdef PIF_USE_MENU_LIST
	p_owner->_rows = 1;
#endif
	p_owner->_dirty = TRUE;
	_call(p_owner, home, MCW_OPEN);
	return TRUE;
}

#ifdef PIF_USE_MENU_MEMORY

BOOL pifMenuControl_UseMemory(PifMenuControl *p_owner)
{
	if (!p_owner || !p_owner->_count) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!p_owner->__p_last) {
		p_owner->__p_last = calloc(p_owner->_count, sizeof(uint8_t));
		if (!p_owner->__p_last) {
			pif_error = E_OUT_OF_HEAP;
			return FALSE;
		}
	}
	// Nothing has been seen yet, so every item starts out sending ENTER to its first child. Called a
	// second time it says the same thing again, which is how a menu is made to forget.
	memset(p_owner->__p_last, PIF_MENU_CONTROL_NONE, p_owner->_count);
	return TRUE;
}

void pifMenuControl_Clear(PifMenuControl *p_owner)
{
	if (!p_owner || !p_owner->__p_last) return;

	free(p_owner->__p_last);
	p_owner->__p_last = NULL;
}

#endif	// PIF_USE_MENU_MEMORY

#ifdef PIF_USE_MENU_LIST
void pifMenuControl_SetRows(PifMenuControl *p_owner, uint8_t rows)
{
	if (!p_owner) return;

	p_owner->_rows = rows ? rows : 1;
	p_owner->_dirty = TRUE;
}
#endif

uint8_t pifMenuControl_Parent(PifMenuControl *p_owner, uint8_t index)
{
	if (!p_owner || index >= p_owner->_count) return PIF_MENU_CONTROL_NONE;
	return p_owner->_p_table[index].back;
}

uint8_t pifMenuControl_FirstChild(PifMenuControl *p_owner, uint8_t index)
{
	uint8_t i;

	if (!p_owner || index >= p_owner->_count) return PIF_MENU_CONTROL_NONE;
	for (i = 0; i < p_owner->_count; i++) {
		if (p_owner->_p_table[i].back != index) continue;
		if (p_owner->_p_table[i].flags & PIF_MENU_CONTROL_F_SKIP) continue;
		return i;
	}
	return PIF_MENU_CONTROL_NONE;
}

#ifdef PIF_USE_MENU_LIST

uint8_t pifMenuControl_ChildCount(PifMenuControl *p_owner, uint8_t index)
{
	uint8_t i, n = 0;

	if (!p_owner || index >= p_owner->_count) return 0;
	for (i = 0; i < p_owner->_count; i++) {
		if (p_owner->_p_table[i].back != index) continue;
		if (p_owner->_p_table[i].flags & PIF_MENU_CONTROL_F_SKIP) continue;
		n++;
	}
	return n;
}

uint8_t pifMenuControl_Nth(PifMenuControl *p_owner, uint8_t index, uint8_t n)
{
	uint8_t i;

	if (!p_owner || index >= p_owner->_count) return PIF_MENU_CONTROL_NONE;
	for (i = 0; i < p_owner->_count; i++) {
		if (p_owner->_p_table[i].back != index) continue;
		if (p_owner->_p_table[i].flags & PIF_MENU_CONTROL_F_SKIP) continue;
		if (!n--) return i;
	}
	return PIF_MENU_CONTROL_NONE;
}

uint8_t pifMenuControl_Position(PifMenuControl *p_owner, uint8_t index)
{
	uint8_t back, i, n = 0;

	if (!p_owner || index >= p_owner->_count) return PIF_MENU_CONTROL_NONE;
	if (p_owner->_p_table[index].flags & PIF_MENU_CONTROL_F_SKIP) return PIF_MENU_CONTROL_NONE;
	back = p_owner->_p_table[index].back;
	for (i = 0; i < index; i++) {
		if (p_owner->_p_table[i].back != back) continue;
		if (p_owner->_p_table[i].flags & PIF_MENU_CONTROL_F_SKIP) continue;
		n++;
	}
	return n;
}

#endif	// PIF_USE_MENU_LIST

// The child ENTER goes to: the one it was last in, or the first for a parent not been into yet. What is
// remembered was written as a child of this item, so only PIF_MENU_CONTROL_F_SKIP has to be looked at
// again -- an item may be reached by name and then be meant never to be walked into.
static uint8_t _lastChild(PifMenuControl *p_owner, uint8_t index)
{
#ifdef PIF_USE_MENU_MEMORY
	uint8_t last;

	if (p_owner->__p_last) {
		last = p_owner->__p_last[index];
		if (last < p_owner->_count && p_owner->_p_table[last].back == index &&
				!(p_owner->_p_table[last].flags & PIF_MENU_CONTROL_F_SKIP)) return last;
	}
#endif
	return pifMenuControl_FirstChild(p_owner, index);
}

void pifMenuControl_Goto(PifMenuControl *p_owner, uint8_t index)
{
	if (!p_owner) return;
	_show(p_owner, index);
}

void pifMenuControl_Home(PifMenuControl *p_owner)
{
	if (!p_owner) return;
	_show(p_owner, p_owner->_home);
}

void pifMenuControl_SetDirty(PifMenuControl *p_owner)
{
	if (p_owner) p_owner->_dirty = TRUE;
}

#ifdef PIF_USE_MENU_LIST

// Brings the cursor into the window with as little movement as will do it, and keeps the window on the
// list: a short list is not scrolled at all, and a long one does not run off its end.
static void _window(PifMenuControl *p_owner, uint8_t parent)
{
	uint8_t count = pifMenuControl_ChildCount(p_owner, parent);
	uint8_t pos = pifMenuControl_Position(p_owner, p_owner->_current);
	uint8_t rows = p_owner->_rows;

	if (pos == PIF_MENU_CONTROL_NONE) return;
	if (count <= rows) {
		p_owner->_top = 0;
		return;
	}
	if (pos < p_owner->_top) p_owner->_top = pos;
	else if (pos >= p_owner->_top + rows) p_owner->_top = (uint8_t)(pos - rows + 1);
	if (p_owner->_top + rows > count) p_owner->_top = (uint8_t)(count - rows);
}

void pifMenuControl_Draw(PifMenuControl *p_owner)
{
	uint8_t parent, count, i, index;

	if (!p_owner || !p_owner->_p_table) return;
	p_owner->_dirty = FALSE;

	parent = p_owner->_p_table[p_owner->_current].back;
	// A screen of its own: a root, a child of a parent that shows one child at a time, or one that the
	// machine raised, which takes the display wherever in the tree it happens to sit.
	// parent >= _count takes in PIF_MENU_CONTROL_NONE, and keeps a back that names nothing from reading
	// past the end of a table that was never put through pifMenuControl_Check().
	if (parent >= p_owner->_count || !(p_owner->_p_table[parent].flags & PIF_MENU_CONTROL_F_LIST) ||
			(p_owner->_p_table[p_owner->_current].flags & PIF_MENU_CONTROL_F_SKIP)) {
		_call(p_owner, p_owner->_current, MCW_DRAW);
		return;
	}

	_window(p_owner, parent);
	_call(p_owner, parent, MCW_DRAW);			// the title, and whatever else goes round the list
	count = pifMenuControl_ChildCount(p_owner, parent);
	for (i = 0; i < p_owner->_rows && p_owner->_top + i < count; i++) {
		index = pifMenuControl_Nth(p_owner, parent, (uint8_t)(p_owner->_top + i));
		if (index == PIF_MENU_CONTROL_NONE) break;
		p_owner->_row = i;
		_call(p_owner, index, MCW_ROW);
	}
	p_owner->_row = 0;
}

#else	// PIF_USE_MENU_LIST

void pifMenuControl_Draw(PifMenuControl *p_owner)
{
	if (!p_owner || !p_owner->_p_table) return;

	p_owner->_dirty = FALSE;
	_call(p_owner, p_owner->_current, MCW_DRAW);
}

#endif	// PIF_USE_MENU_LIST

#ifdef PIF_USE_MENU_EDIT

BOOL pifMenuControl_OpenEdit(PifMenuControl *p_owner, int16_t value, int16_t min, int16_t max, int16_t step, BOOL wrap)
{
	if (!p_owner || min > max || step < 1) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_min = min;
	p_owner->_max = max;
	p_owner->_step = step;
	p_owner->_wrap = wrap;
	p_owner->_value = value < min ? min : (value > max ? max : value);
	p_owner->_editing = TRUE;
	p_owner->_dirty = TRUE;
	return TRUE;
}

void pifMenuControl_CloseEdit(PifMenuControl *p_owner)
{
	if (!p_owner || !p_owner->_editing) return;

	p_owner->_editing = FALSE;
	p_owner->_dirty = TRUE;
}

#endif	// PIF_USE_MENU_EDIT

BOOL pifMenuControl_Key(PifMenuControl *p_owner, PifMenuKeyId key, uint16_t repeat)
{
	uint8_t next;

	(void)repeat;
	if (!p_owner || !p_owner->_p_table || key == MK_NONE) return FALSE;

	// An item that reads the keys its own way gets them whole: a name edited a character at a time has its
	// own use for every one of them, and a menu guessing at some of them would only be in the way.
	if (p_owner->_p_table[p_owner->_current].flags & PIF_MENU_CONTROL_F_MODAL) return FALSE;

#ifdef PIF_USE_MENU_EDIT
	if (p_owner->_editing) {
		switch (key) {
		case MK_UP:
			p_owner->_value = _move(p_owner, p_owner->_value, p_owner->_step);
			p_owner->_dirty = TRUE;
			return TRUE;

		case MK_DOWN:
			p_owner->_value = _move(p_owner, p_owner->_value, (int16_t)-p_owner->_step);
			p_owner->_dirty = TRUE;
			return TRUE;

		case MK_ENTER:
			p_owner->_editing = FALSE;
			p_owner->_dirty = TRUE;
			_call(p_owner, p_owner->_current, MCW_COMMIT);
			return TRUE;

		case MK_BACK:
			p_owner->_editing = FALSE;
			p_owner->_dirty = TRUE;
			_call(p_owner, p_owner->_current, MCW_CANCEL);
			return TRUE;

		default:
			return FALSE;
		}
	}
#endif

	switch (key) {
	case MK_UP:
	case MK_DOWN:
		next = _sibling(p_owner, p_owner->_current, key == MK_DOWN ? 1 : -1);
		if (next == PIF_MENU_CONTROL_NONE || next == p_owner->_current) return TRUE;	// an only child stays put
		_show(p_owner, next);
		return TRUE;

	case MK_ENTER:
		next = _lastChild(p_owner, p_owner->_current);
		if (next != PIF_MENU_CONTROL_NONE) _show(p_owner, next);
		else _call(p_owner, p_owner->_current, MCW_SELECT);
		return TRUE;

	case MK_BACK:
		next = p_owner->_p_table[p_owner->_current].back;
		if (next != PIF_MENU_CONTROL_NONE) _show(p_owner, next);
		else if (p_owner->_current != p_owner->_home) pifMenuControl_Home(p_owner);
		return TRUE;

	default:
		return FALSE;
	}
}
