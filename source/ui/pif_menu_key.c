// SPDX-License-Identifier: BSD-3-Clause
#include "ui/pif_menu_key.h"

#include <string.h>


// What a source attached to the hook calls. The instance is p_context, which the source was given when the
// hook was attached to it, so one pair of handlers serves every menu key a product has.

static void _evtKeyPressed(PifContext *p_context, char ch)
{
	pifMenuKey_sigKey((PifMenuKey *)p_context, ch, 0);
}

static void _evtKeyRepeated(PifContext *p_context, char ch, uint16_t count)
{
	pifMenuKey_sigKey((PifMenuKey *)p_context, ch, count);
}

BOOL pifMenuKey_Init(PifMenuKey *p_owner, PifId id, const char *p_keymap)
{
	size_t size;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifMenuKey));

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->_key_hook.evt_pressed = _evtKeyPressed;
	p_owner->_key_hook.evt_repeated = _evtKeyRepeated;

	// Only the six keys are read, so a longer string is no error: its tail is simply never looked at.
	size = p_keymap ? strlen(p_keymap) : 0;
	if (size > MK_COUNT - 1) size = MK_COUNT - 1;
	p_owner->__p_keymap = p_keymap;
	p_owner->__keymap_size = (uint8_t)size;
	return TRUE;
}

PifMenuKeyId pifMenuKey_Id(PifMenuKey *p_owner, char ch)
{
	uint8_t i;

	// A space is what the keymap writes for a key the product has not, so it stands for no key at all.
	if (!p_owner || !p_owner->__p_keymap || !ch || ch == ' ') return MK_NONE;
	for (i = 0; i < p_owner->__keymap_size; i++) {
		if (p_owner->__p_keymap[i] == ch) return (PifMenuKeyId)(MK_UP + i);
	}
	return MK_NONE;
}

void pifMenuKey_sigKey(PifMenuKey *p_owner, char ch, uint16_t repeat)
{
	PifMenuKeyId key = pifMenuKey_Id(p_owner, ch);

	if (key != MK_NONE && p_owner->evt_key) (*p_owner->evt_key)(p_owner, key, repeat);
}
