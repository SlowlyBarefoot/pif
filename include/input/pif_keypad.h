// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_keypad.h
 * @brief Keypad of up to 16 keys per row word, with press, release, long press, double press and repeat events.
 *
 * The platform reads the state of all keys through act_acquire, and a task debounces them and raises the events
 * with the character of each key.
 *
 * With evt_repeated a held key repeats, as a key of a PC keyboard does: from _repeat_delay1ms after its press,
 * every _repeat_period1ms, with a count from 1 on. It is raised next to the other events of the key, so a
 * menu takes evt_pressed as the first step and evt_repeated as those after it, and ignores evt_long_pressed
 * for the keys it repeats. A repeat is raised once a scan at most: a period shorter than the scan period is
 * that of the scan.
 *
 * A press shorter than the hold time raises no event, so bounce at the press edge is already dropped. The
 * release edge is guarded the same way by _release_time1ms: at 0 one sampled OFF ends the hold and raises
 * its events, which looks like a release followed by a new press, while a value past the gap between the two
 * clicks of a double press swallows the second click instead. pifKeypad_SetReleaseTime() changes it.
 * Both guards restart on a glitch, so a line noisy enough to glitch again within the guard never settles. A
 * filter of pifKeypad_AttachFilter() integrates instead, and only delays the change; it is what a long line
 * held up by a weak pull-up needs.
 */
#ifndef PIF_KEYPAD_H
#define PIF_KEYPAD_H


#include "core/pif_task_manager.h"
#include "filter/pif_noise_filter.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_KEYPAD)
	#define COLLECT_SIGNAL_KEYPAD	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_KEYPAD is too
	#include "monitor/pif_collect_signal.h"
#endif
#include "input/pif_key_hook.h"


#ifndef PIF_KEYPAD_DEFAULT_HOLD_TIME
#define PIF_KEYPAD_DEFAULT_HOLD_TIME		100		///< Default time in ms a press has to last to count
#endif

#ifndef PIF_KEYPAD_DEFAULT_RELEASE_TIME
// One scan more of OFF, which drops the lone sampled glitch that would otherwise read as a release and a
// new press. It cannot go much higher: a press within this time counts as a glitch and rejoins the hold,
// so the value eats the gap between the two clicks of a double press one for one.
#define PIF_KEYPAD_DEFAULT_RELEASE_TIME		20		///< Default time in ms a release has to last to count. 0 takes it at once.
#endif

#ifndef PIF_KEYPAD_DEFAULT_LONG_TIME
#define PIF_KEYPAD_DEFAULT_LONG_TIME		1000	///< Default time in ms of holding that makes a long press
#endif

#ifndef PIF_KEYPAD_DEFAULT_DOUBLE_TIME
#define PIF_KEYPAD_DEFAULT_DOUBLE_TIME		300		///< Default time in ms within which a second press makes a double press
#endif

#ifndef PIF_KEYPAD_DEFAULT_REPEAT_DELAY
#define PIF_KEYPAD_DEFAULT_REPEAT_DELAY		500		///< Default time in ms of holding before the first repeat
#endif

#ifndef PIF_KEYPAD_DEFAULT_REPEAT_PERIOD
#define PIF_KEYPAD_DEFAULT_REPEAT_PERIOD	100		///< Default time in ms between the repeats
#endif

#define PIF_KEYPAD_CONTROL_PERIOD			20		///< Period in ms of the scanning task


/**
 * @brief State of one key.
 */
typedef enum EnPifKeyState
{
	KS_IDLE,		///< Not pressed
	KS_PRESSED,		///< Pressed, not yet for the hold time
	KS_HOLD,		///< Held past the hold time
	KS_RELEASING,	///< Let go, not yet for the release time
	KS_RELEASED		///< Just released
} PifKeyState;

#ifdef COLLECT_SIGNAL_KEYPAD

/**
 * @brief Signals of a keypad for pifKeypad_SetCsFlag() and pifKeypad_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifKeypadCsFlag
{
	KP_CSF_OFF			= 0,

	KP_CSF_STATE_IDX	= 0,	///< PifKeyState of each key, named "KP_<key index>"

	KP_CSF_STATE_BIT	= 1,
	KP_CSF_ALL_BIT		= 1,

	KP_CSF_COUNT		= 1
} PifKeypadCsFlag;

#endif	// COLLECT_SIGNAL_KEYPAD


struct StPifKeypad;
typedef struct StPifKeypad PifKeypad;

/**
 * @brief Reads the state of all keys.
 *
 * Bit c of p_state[r] is the key in row r and column c, 1 while it is pressed.
 *
 * @param p_owner The keypad, so that one function may read several of them.
 * @param p_state Takes the state, one word a row.
 */
typedef void (*PifActKeypadAcquire)(PifKeypad *p_owner, uint16_t *p_state);

/**
 * @brief Reports a press of the key ch.
 *
 * Every event is given the keypad, so that one function may serve several of them.
 */
typedef void (*PifEvtKeypadPressed)(PifKeypad *p_owner, char ch);

/**
 * @brief Reports a double press of the key ch.
 */
typedef void (*PifEvtKeypadDoublePressed)(PifKeypad *p_owner, char ch);

/**
 * @brief Reports the release of the key ch held for on_time ms.
 */
typedef void (*PifEvtKeypadReleased)(PifKeypad *p_owner, char ch, uint32_t on_time);

/**
 * @brief Reports a long press of the key ch held for on_time ms so far.
 */
typedef void (*PifEvtKeypadLongPressed)(PifKeypad *p_owner, char ch, uint32_t on_time);

/**
 * @brief Reports a repeat of the key ch while it is held.
 * @param p_owner The keypad.
 * @param ch The key.
 * @param count 1 for the first repeat, then 2, 3 and so on. It stops at 65535.
 */
typedef void (*PifEvtKeypadRepeated)(PifKeypad *p_owner, char ch, uint16_t count);


/**
 * @class StPifKey
 * @brief Runtime state for one key in the keypad matrix.
 */
typedef struct StPifKey
{
	PifKeyState state;		///< State of the key
	BOOL pressed;			///< Pressed for longer than the hold time
	BOOL short_clicked;		///< A short click waits for the double press window to close
	BOOL double_pressed;	///< The press is the second of a double press
	BOOL long_pressed;		///< evt_long_pressed was raised for this press
	uint32_t pressed_time;	///< Time of the press, from pif_cumulative_timer1ms
	uint32_t released_time;	///< Time the key was let go, which ends the press however long the release takes to settle
	uint32_t first_time;	///< Time of the first press of a possible double press
	uint16_t repeat_count;	///< Repeats raised for this press
#ifdef COLLECT_SIGNAL_KEYPAD
	PifCollectSignalChannel __cs[KP_CSF_COUNT];
#endif
} PifKey;

/**
 * @class StPifKeypad
 * @brief Keypad controller context used to scan keys and generate key events.
 */
struct StPifKeypad
{
	// Public Event Function
	/// A press shorter than _hold_time1ms is noise and raises no event.
	PifEvtKeypadPressed evt_pressed;				///< At _double_time1ms of holding, or with evt_released for a short click
	PifEvtKeypadReleased evt_released;				///< On release, unless evt_long_pressed was raised
	PifEvtKeypadLongPressed evt_long_pressed;		///< Once, while still held, at _long_time1ms
	PifEvtKeypadDoublePressed evt_double_pressed;	///< When a second press within _double_time1ms passes _hold_time1ms.
													///< If set, a short click is reported only after that window closes.
	PifEvtKeypadRepeated evt_repeated;				///< While held, from _repeat_delay1ms every _repeat_period1ms, or NULL

	// Read-only Member Variable
	PifId _id;										///< Instance ID
	uint16_t _hold_time1ms;							///< Default: PIF_KEYPAD_DEFAULT_HOLD_TIME
	uint16_t _release_time1ms;						///< Default: PIF_KEYPAD_DEFAULT_RELEASE_TIME
	uint16_t _long_time1ms;							///< Default: PIF_KEYPAD_DEFAULT_LONG_TIME
	uint16_t _double_time1ms;						///< Default: PIF_KEYPAD_DEFAULT_DOUBLE_TIME
	uint16_t _repeat_delay1ms;						///< Default: PIF_KEYPAD_DEFAULT_REPEAT_DELAY
	uint16_t _repeat_period1ms;						///< Default: PIF_KEYPAD_DEFAULT_REPEAT_PERIOD

	// Private Member Variable
	PifKeyHook *__p_key_hook;
	PifContext *__p_context;						///< pifKeypad_AttachKeyHook(): handed back with its events
    PifTask* __p_task;
	const char* __p_user_keymap;
	uint8_t __num_block;
	uint8_t __num_cell;
	uint8_t __num_key;
	uint16_t* __p_state;
	PifKey* __p_key;
	PifNoiseFilter **__pp_filter;	///< One filter per key, or NULL. The caller owns the array.
    uint16_t __control_period_1ms;					///< PIF_KEYPAD_CONTROL_PERIOD

	// Private Action Function
	PifActKeypadAcquire __act_acquire;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initializes a keypad instance.
 * @param p_owner Pointer to the keypad instance to initialize.
 * @param id Instance ID. Use `PIF_ID_AUTO` to assign an ID automatically.
 * @param act_acquire Callback that reads the keypad bit-state array.
 * @return `TRUE` if initialization succeeds, otherwise `FALSE`.
 */
BOOL pifKeypad_Init(PifKeypad* p_owner, PifId id, PifActKeypadAcquire act_acquire);

/**
 * @brief Releases runtime resources held by the keypad instance.
 * @param p_owner Pointer to the keypad instance.
 */
void pifKeypad_Clear(PifKeypad* p_owner);

/**
 * @brief Gets the current keypad scan period.
 * @param p_owner Pointer to the keypad instance.
 * @return Scan period in milliseconds.
 */
uint16_t pifKeypad_GetControlPeriod(PifKeypad* p_owner);

/**
 * @brief Updates the keypad scan period.
 * @param p_owner Pointer to the keypad instance.
 * @param period1ms New scan period in milliseconds. Must be greater than zero.
 * @return `TRUE` if the period is valid and applied, otherwise `FALSE`.
 */
BOOL pifKeypad_SetControlPeriod(PifKeypad* p_owner, uint16_t period1ms);

/**
 * @brief Configures the key count and index-to-character mapping.
 * @param p_owner Pointer to the keypad instance.
 * @param num Number of keys to manage.
 * @param p_user_keymap Character mapping table indexed by key position.
 * @return `TRUE` on success, otherwise `FALSE`.
 */
BOOL pifKeypad_SetKeymap(PifKeypad* p_owner, uint8_t num, const char* p_user_keymap);

/**
 * @brief Attaches the filters that the sampled state of each key goes through before the state machine.
 *
 * The press edge is already guarded by _hold_time1ms, which drops a press that does not last. A filter guards
 * the other edge: without one, a single sampled OFF ends a hold and raises its events. A PifNfBitIntegrator of
 * a low on_count and a higher off_count takes a press as fast as before and absorbs a glitch while it is held.
 *
 * Call it after pifKeypad_SetKeymap(), which detaches the filters because they are indexed by key.
 * @param p_owner Pointer to the keypad instance.
 * @param pp_filter Array of as many pointers as there are keys, each a filter that takes and gives SWITCH
 *        (NFV_SWITCH) or NULL for a key that needs none; NULL for the array itself detaches them. The array
 *        and the filters must stay valid while they are attached.
 * @return TRUE on success, FALSE with E_INVALID_STATE before pifKeypad_SetKeymap(), or with E_INVALID_PARAM
 *         when a filter takes another type.
 */
BOOL pifKeypad_AttachFilter(PifKeypad *p_owner, PifNoiseFilter **pp_filter);

/**
 * @brief Reads the pad as a source of keys, beside whatever else reads it.
 *
 * Every key that goes down and every repeat of a held key is given to the hook as well as to evt_pressed
 * and evt_repeated, which are left alone. So a product may count its keys in one place and drive a menu
 * from another, and a stick may attach to the same hook for the four ways while the pad gives the rest.
 *
 * @param p_owner Pointer to the keypad instance.
 * @param p_key_hook The hook of whatever reads the keys, or NULL to stop reading the pad that way.
 * @param p_context Handed back with every event of the hook.
 * @return TRUE on success. FALSE with E_INVALID_PARAM for a NULL instance.
 */
BOOL pifKeypad_AttachKeyHook(PifKeypad *p_owner, PifKeyHook *p_key_hook, PifContext *p_context);

/**
 * @brief Sets the threshold for entering hold state.
 * @param p_owner Pointer to the keypad instance.
 * @param hold_time1ms Hold threshold in milliseconds.
 * @return `TRUE` if the value is valid, otherwise `FALSE`.
 */
BOOL pifKeypad_SetHoldTime(PifKeypad* p_owner, uint16_t hold_time1ms);

/**
 * @brief Sets how long a release has to last before it ends the press.
 *
 * It guards the release edge as _hold_time1ms guards the press edge. While a key is held, a sampled OFF that
 * is followed by ON again within this time is a glitch: the key stays held, and pressed_time, repeat_count and
 * the long press go on from where they were. The time a key was held, as evt_released reports it, ends at the
 * first sampled OFF, so it does not grow with this value.
 * @param p_owner Pointer to the keypad instance.
 * @param release_time1ms Time in ms a release has to last. 0 takes a release at the first sampled OFF. Keep
 *        it well under _double_time1ms: a second click that lands within this time rejoins the first press.
 * @return TRUE.
 */
BOOL pifKeypad_SetReleaseTime(PifKeypad *p_owner, uint16_t release_time1ms);

/**
 * @brief Sets the threshold used for long-release detection.
 * @param p_owner Pointer to the keypad instance.
 * @param long_time1ms Long-release threshold in milliseconds.
 * @return `TRUE` if the value is valid, otherwise `FALSE`.
 */
BOOL pifKeypad_SetLongTime(PifKeypad* p_owner, uint16_t long_time1ms);

/**
 * @brief Sets the interval used for double-press detection.
 * @param p_owner Pointer to the keypad instance.
 * @param double_time1ms Double-press interval in milliseconds.
 * @return `TRUE` if the value is valid, otherwise `FALSE`.
 */
BOOL pifKeypad_SetDoubleTime(PifKeypad* p_owner, uint16_t double_time1ms);

/**
 * @brief Sets when a held key repeats, for evt_repeated.
 * @param p_owner Pointer to the keypad instance.
 * @param delay1ms Time in ms of holding before the first repeat, not less than _double_time1ms, so a key
 *        that repeats has had its evt_pressed.
 * @param period1ms Time in ms between the repeats, more than 0.
 * @return `TRUE` if the values are valid, otherwise `FALSE` with E_INVALID_PARAM.
 */
BOOL pifKeypad_SetRepeatTime(PifKeypad* p_owner, uint16_t delay1ms, uint16_t period1ms);

/**
 * @brief Starts or resumes periodic keypad scanning.
 * @param p_owner Pointer to the keypad instance.
 * @param p_name Optional task name. If `NULL`, `"Keypad"` is used.
 * @return `TRUE` if scanning starts successfully, otherwise `FALSE`.
 */
BOOL pifKeypad_Start(PifKeypad* p_owner, const char* p_name);

/**
 * @brief Pauses periodic keypad scanning.
 * @param p_owner Pointer to the keypad instance.
 */
void pifKeypad_Stop(PifKeypad* p_owner);

#ifdef COLLECT_SIGNAL_KEYPAD

/**
 * @brief Adds the selected signals of every key to pifCollectSignal as channels. Call it after
 *        pifKeypad_SetKeymap(), which removes them again when it changes the keys.
 * @param p_owner Pointer to the keypad instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifKeypad_SetCsFlag(PifKeypad* p_owner, uint8_t index, PifKeypadCsFlag flag);

/**
 * @brief Removes the selected signals of every key from pifCollectSignal.
 * @param p_owner Pointer to the keypad instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifKeypad_ResetCsFlag(PifKeypad* p_owner, uint8_t index, PifKeypadCsFlag flag);

#endif	// COLLECT_SIGNAL_KEYPAD

#ifdef __cplusplus
}
#endif


#endif	// PIF_KEYPAD_H
