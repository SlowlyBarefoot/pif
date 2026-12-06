// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_key_hook.h
 * @brief What an input module calls when something is reading it as a source of keys.
 *
 * A keypad raises characters of its own accord; a stick raises a direction. Whatever wants keys --
 * pifMenuKey, and whatever else is written later -- wants one vocabulary and not one per device. This is
 * that vocabulary, and it is the keypad's: a key went down, and a held key repeated.
 *
 * The reader owns the hook and the source is given its address:
 *
 *     pifKeypad_AttachKeyHook(&g_keypad, pifMenuKey_KeyHook(&s_menu_key), &s_menu_key);
 *     pifJoystick_AttachKeyHook(&g_joystick, pifMenuKey_KeyHook(&s_menu_key), &s_menu_key, UI_KEYMAP);
 *
 * p_context is the reader's own, handed back with every event, so one set of handlers serves as many
 * readers as a product has.
 *
 * **A source attached here keeps its own events.** A keypad still raises evt_pressed for whatever else
 * reads it, and a stick still raises evt_direction. Nothing is taken away, so a product may count its keys
 * in one place and drive a menu from another.
 *
 * **A source that is not a module of pif needs none of this.** Four switches on a bus, the sticks of an RC
 * receiver read by polling: the application calls pifMenuKey_sigKey() from wherever it reads them. The hook
 * is the shorter way for the modules pif ships, not the only way in.
 *
 * **A source with no characters of its own is given them.** A stick knows that it moved left, not that left
 * is '<' on this product, which is why pifJoystick_AttachKeyHook() takes a keymap as well.
 */
#ifndef PIF_KEY_HOOK_H
#define PIF_KEY_HOOK_H


#include "core/pif.h"


/**
 * @brief Reports that a key went down.
 * @param p_context What the source was given when the hook was attached to it.
 * @param ch The character of the key.
 */
typedef void (*PifEvtKeyPressed)(PifContext *p_context, char ch);

/**
 * @brief Reports a repeat of a key while it is held.
 * @param p_context What the source was given when the hook was attached to it.
 * @param ch The character of the key.
 * @param count 1 for the first repeat, then 2, 3 and so on. It stops at 65535.
 */
typedef void (*PifEvtKeyRepeated)(PifContext *p_context, char ch, uint16_t count);


/**
 * @class StPifKeyHook
 * @brief The events a source of keys raises, which the reader of those keys fills in.
 *
 * A source calls only what it finds: either may be NULL, and a source that has no repeat of its own leaves
 * evt_repeated alone.
 */
typedef struct StPifKeyHook
{
	PifEvtKeyPressed evt_pressed;		///< A key went down. May be NULL.
	PifEvtKeyRepeated evt_repeated;		///< A held key repeated. May be NULL.
} PifKeyHook;


#endif	// PIF_KEY_HOOK_H
