// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_menu_key.h
 * @brief The six keys a menu is driven by, from whatever a product has for input.
 *
 * A menu wants UP, DOWN, LEFT, RIGHT, ENTER and BACK, and a key that repeats while it is held. What a
 * product has instead is a keypad that raises characters, or a two-axis stick, or a stick for the four ways
 * with a key or two beside it. They all arrive here as characters, and a keymap says which key each
 * character stands for, so that whatever reads the keys is written once:
 *
 *     static PifMenuKey s_menu_key;
 *
 *     static void _evtKey(PifMenuKey *p_owner, PifMenuKeyId key, uint16_t repeat) { ... }
 *
 *     pifMenuKey_Init(&s_menu_key, PIF_ID_AUTO, "^v<>o.");    // UP DOWN LEFT RIGHT ENTER BACK
 *     s_menu_key.evt_key = _evtKey;
 *     pifKeypad_AttachKeyHook(&g_keypad, pifMenuKey_KeyHook(&s_menu_key), &s_menu_key);
 *
 * **Every source speaks characters, and each keeps its own quirks.** A keypad debounces and repeats
 * already; a stick samples on a task of its own and reads a diagonal as the way it just moved. Both hand
 * over a character and a repeat count, so nothing of either is known here and a source added later changes
 * nothing of this module. That is also why there is no task and no repeat time to set: the source that
 * raised a key is the one that knows when it should raise it again.
 *
 * **Sources add up.** A stick for the four ways and a keypad for ENTER and BACK attach to the same hook,
 * and the keys arrive here as though one device had raised them all.
 *
 * **A space in the keymap is a key the product has not.** A stick whose left and right are only modifiers
 * for a button beside it writes "^v  o." and nothing is raised when it moves that way -- while the
 * application still reads the direction from the stick itself, to tell ENTER from BACK.
 *
 * **A product whose input is of its own making attaches nothing.** Four switches on a bus, the sticks of an
 * RC receiver read by polling: it calls pifMenuKey_sigKey() from its own handler and the rest is the same.
 */
#ifndef PIF_MENU_KEY_H
#define PIF_MENU_KEY_H


#include "input/pif_key_hook.h"


/**
 * @brief The keys a menu is driven by.
 *
 * They are the order of the keymap too: its first character is MK_UP.
 */
typedef enum EnPifMenuKeyId
{
	MK_NONE		= 0,	///< No key
	MK_UP		= 1,
	MK_DOWN		= 2,
	MK_LEFT		= 3,
	MK_RIGHT	= 4,
	MK_ENTER	= 5,
	MK_BACK		= 6,

	MK_COUNT	= 7		///< The keys and MK_NONE
} PifMenuKeyId;


struct StPifMenuKey;
typedef struct StPifMenuKey PifMenuKey;

/**
 * @brief Reports a key, whichever source it came from.
 * @param p_owner The instance.
 * @param key The key, never MK_NONE.
 * @param repeat 0 the first time, then 1, 2 and so on while the key is held.
 */
typedef void (*PifEvtMenuKey)(PifMenuKey *p_owner, PifMenuKeyId key, uint16_t repeat);


/**
 * @class StPifMenuKey
 * @brief Turns the characters of whatever a product reads into the six keys of a menu.
 */
struct StPifMenuKey
{
	// Public Event Function
	PifEvtMenuKey evt_key;		///< A key, with its repeat count. May be NULL.

	// Read-only Member Variable
	PifId _id;					///< Instance ID
	PifKeyHook _key_hook;		///< What a source attaches to: pifMenuKey_KeyHook() gives its address

	// Private Member Variable
	const char *__p_keymap;		///< A character per key from MK_UP, or NULL
	uint8_t __keymap_size;		///< Characters of the keymap that are read
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets an instance up and fills in its key hook.
 *
 * @param p_owner The instance.
 * @param id Instance ID. PIF_ID_AUTO takes the next free one.
 * @param p_keymap A character per key from MK_UP: "^v<>o" gives UP, DOWN, LEFT, RIGHT and ENTER and
 *        leaves BACK out. A space is a key the product has not, and a string shorter than six leaves the
 *        rest out. The string is not copied, so it outlives the call.
 * @return TRUE on success. FALSE with E_INVALID_PARAM for a NULL instance.
 */
BOOL pifMenuKey_Init(PifMenuKey *p_owner, PifId id, const char *p_keymap);

/**
 * @brief The hook a source of keys is attached to.
 *
 * It is what pifKeypad_AttachKeyHook() and pifJoystick_AttachKeyHook() are given, along with the instance
 * itself as the context.
 */
PIF_STATIC_INLINE PifKeyHook *pifMenuKey_KeyHook(PifMenuKey *p_owner) { return &p_owner->_key_hook; }

/**
 * @brief The key a character stands for.
 * @param ch The character.
 * @return The key, or MK_NONE for a space and for a character the keymap has not.
 */
PifMenuKeyId pifMenuKey_Id(PifMenuKey *p_owner, char ch);

/**
 * @brief Takes a key, from a source attached to the hook or from a handler of the application's own.
 *
 * A character the keymap has not is dropped, so an application hands on every key of a pad that has more
 * than these six and lets the keymap choose.
 *
 * @param ch The character, as the source raised it.
 * @param repeat 0 for a press, the count for a repeat.
 */
void pifMenuKey_sigKey(PifMenuKey *p_owner, char ch, uint16_t repeat);

#ifdef __cplusplus
}
#endif


#endif	// PIF_MENU_KEY_H
