// SPDX-License-Identifier: BSD-3-Clause
#include "input/pif_keypad.h"


/**
 * @brief Ends a press: raises the event a release owes and moves the key on.
 * @param p_owner Pointer to the keypad owner instance.
 * @param idx Key index to release.
 */
static void _releaseKey(PifKeypad* p_owner, int idx)
{
	PifKey* p_key = &p_owner->__p_key[idx];

	if (!p_key->double_pressed && !p_key->pressed) {
		if (p_owner->evt_double_pressed) {
			// Wait out the double-press window before reporting the click.
			p_key->short_clicked = TRUE;
			p_key->state = KS_IDLE;
			return;
		}
		// Nothing to wait for, and waiting would let a second click overwrite this one.
		if (p_owner->evt_pressed)  {
			(*p_owner->evt_pressed)(p_owner, p_owner->__p_user_keymap[idx]);
		}
		if (p_owner->__p_key_hook && p_owner->__p_key_hook->evt_pressed) {
			(*p_owner->__p_key_hook->evt_pressed)(p_owner->__p_issuer, p_owner->__p_user_keymap[idx]);
		}
	}
	p_key->state = KS_RELEASED;
}

/**
 * @brief Updates the state machine of a single key and emits events as needed.
 * @param p_owner Pointer to the keypad owner instance.
 * @param idx Key index to process.
 * @param button Current hardware state (`ON` when pressed, `OFF` otherwise).
 */
static void _checkKeyState(PifKeypad* p_owner, int idx, BOOL button)
{
	uint32_t time;
	PifKey* p_key = &p_owner->__p_key[idx];

	switch (p_key->state) {
	case KS_IDLE:
		// A short click waits here for a second press until the double-press window from its press
		// closes. first_time holds that press, because a noise press overwrites pressed_time.
		if (p_key->short_clicked) {
			time = pif_cumulative_timer1ms - p_key->first_time;
			if (time >= p_owner->_double_time1ms) {
				if (p_owner->evt_pressed)  {
					(*p_owner->evt_pressed)(p_owner, p_owner->__p_user_keymap[idx]);
				}
				if (p_owner->evt_released)  {
					(*p_owner->evt_released)(p_owner, p_owner->__p_user_keymap[idx], time);
				}
				p_key->short_clicked = FALSE;
			}
		}
		if (button == ON) {
			p_key->pressed = FALSE;
			p_key->long_pressed = FALSE;
			p_key->repeat_count = 0;
			p_key->pressed_time = pif_cumulative_timer1ms;
			p_key->state = KS_PRESSED;
		}
		break;

	case KS_PRESSED:
		if (button == OFF) {
			// Released before the hold time: noise, which counts neither as a click nor as the second
			// press of a double press.
			p_key->state = KS_IDLE;
		}
		else {
			time = pif_cumulative_timer1ms - p_key->pressed_time;
			if (time >= p_owner->_hold_time1ms) {
				// Only a press that got past the hold time can complete a double press.
				p_key->double_pressed = FALSE;
				if (p_owner->evt_double_pressed) {
					if (p_key->short_clicked && p_key->pressed_time - p_key->first_time < p_owner->_double_time1ms) {
						(*p_owner->evt_double_pressed)(p_owner, p_owner->__p_user_keymap[idx]);
						p_key->double_pressed = TRUE;
						p_key->short_clicked = FALSE;
					}
					else {
						p_key->first_time = p_key->pressed_time;
					}
				}
				p_key->state = KS_HOLD;
			}
		}
		break;

	case KS_HOLD:
		if (!p_key->double_pressed) {
			time = pif_cumulative_timer1ms - p_key->pressed_time;
			if (time >= p_owner->_long_time1ms) {
				if (!p_key->long_pressed) {
					if (p_owner->evt_long_pressed)  {
						(*p_owner->evt_long_pressed)(p_owner, p_owner->__p_user_keymap[idx], time);
					}
					p_key->long_pressed = TRUE;
				}
			}
			else if (time >= p_owner->_double_time1ms) {
				if (!p_key->pressed) {
					if (p_owner->evt_pressed)  {
						(*p_owner->evt_pressed)(p_owner, p_owner->__p_user_keymap[idx]);
					}
					p_key->pressed = TRUE;
				}
			}
			// One repeat a scan at most: a key held through a late scan goes on from there, without a burst.
			if (button == ON && p_key->repeat_count < 0xFFFF &&
					time >= p_owner->_repeat_delay1ms + (uint32_t)p_owner->_repeat_period1ms * p_key->repeat_count) {
				p_key->repeat_count++;
				if (p_owner->evt_repeated) {
					(*p_owner->evt_repeated)(p_owner, p_owner->__p_user_keymap[idx], p_key->repeat_count);
				}
				if (p_owner->__p_key_hook && p_owner->__p_key_hook->evt_repeated) {
					(*p_owner->__p_key_hook->evt_repeated)(p_owner->__p_issuer, p_owner->__p_user_keymap[idx], p_key->repeat_count);
				}
			}
		}
		if (button == OFF) {
			// The press ends here however long the release takes to settle, so the time
			// evt_released reports does not grow with _release_time1ms.
			p_key->released_time = pif_cumulative_timer1ms;
			if (p_owner->_release_time1ms) {
				p_key->state = KS_RELEASING;
			}
			else {
				_releaseKey(p_owner, idx);
			}
		}
		break;

	case KS_RELEASING:
		if (button == ON) {
			// A glitch, not a release. pressed_time and repeat_count are left alone, so the
			// long press and the repeats go on from where they were.
			p_key->state = KS_HOLD;
		}
		else if (pif_cumulative_timer1ms - p_key->released_time >= p_owner->_release_time1ms) {
			_releaseKey(p_owner, idx);
		}
		break;

	case KS_RELEASED:
		if (!p_key->long_pressed && p_owner->evt_released)  {
			time = p_key->released_time - p_key->pressed_time;
			(*p_owner->evt_released)(p_owner, p_owner->__p_user_keymap[idx], time);
		}
		p_key->state = KS_IDLE;
		break;
	}
#ifdef COLLECT_SIGNAL_KEYPAD
	pifCollectSignal_Put(&p_key->__cs[KP_CSF_STATE_IDX], p_key->state);
#endif
}

/**
 * @brief Periodic keypad task that acquires hardware states and processes each key.
 * @param p_task Task context that contains a `PifKeypad` client pointer.
 * @return Always returns `0` to keep the periodic task active.
 */
static uint32_t _doTask(PifTask* p_task)
{
	int idx, b, c;
	SWITCH button;

	PifKeypad* p_owner = p_task->_p_client;

	if (!p_owner->__p_key || !p_owner->__act_acquire) return 0;

	(*p_owner->__act_acquire)(p_owner, p_owner->__p_state);

	for (idx = 0, b = 0; b < p_owner->__num_block; b++) {
		for (c = 0; c < p_owner->__num_cell; c++, idx++) {
            if (idx >= p_owner->__num_key) break;

			button = (p_owner->__p_state[b] >> c) & 1;
			// Each key goes through its own filter, so that a glitch while it is held does not
			// end the hold. The press edge is guarded by _hold_time1ms in _checkKeyState().
			if (p_owner->__pp_filter && p_owner->__pp_filter[idx]) {
				button = *(SWITCH *)pifNoiseFilter_Process(p_owner->__pp_filter[idx], &button);
			}
			_checkKeyState(p_owner, idx, button);
		}
	}
	return 0;
}

BOOL pifKeypad_Init(PifKeypad* p_owner, PifId id, PifActKeypadAcquire act_acquire)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifKeypad));

    if (id == PIF_ID_AUTO) id = pif_id++;
    p_owner->_id = id;
    p_owner->_hold_time1ms = PIF_KEYPAD_DEFAULT_HOLD_TIME;
    p_owner->_release_time1ms = PIF_KEYPAD_DEFAULT_RELEASE_TIME;
    p_owner->_long_time1ms = PIF_KEYPAD_DEFAULT_LONG_TIME;
    p_owner->_double_time1ms = PIF_KEYPAD_DEFAULT_DOUBLE_TIME;
    p_owner->_repeat_delay1ms = PIF_KEYPAD_DEFAULT_REPEAT_DELAY;
    p_owner->_repeat_period1ms = PIF_KEYPAD_DEFAULT_REPEAT_PERIOD;
    p_owner->__control_period_1ms = PIF_KEYPAD_CONTROL_PERIOD;
	p_owner->__act_acquire = act_acquire;
    return TRUE;
}

void pifKeypad_Clear(PifKeypad* p_owner)
{
	if (p_owner->__p_task) {
		pifTaskManager_Remove(p_owner->__p_task);
		p_owner->__p_task = NULL;
	}
	if (p_owner->__p_state) {
		free(p_owner->__p_state);
		p_owner->__p_state = NULL;
	}
	if (p_owner->__p_key) {
#ifdef COLLECT_SIGNAL_KEYPAD
		pifKeypad_ResetCsFlag(p_owner, PIF_CS_INDEX_ALL, KP_CSF_ALL_BIT);
#endif
		free(p_owner->__p_key);
		p_owner->__p_key = NULL;
	}
}

uint16_t pifKeypad_GetControlPeriod(PifKeypad* p_owner)
{
	return p_owner->__control_period_1ms;
}

BOOL pifKeypad_SetControlPeriod(PifKeypad* p_owner, uint16_t period1ms)
{
	if (!period1ms) {
        pif_error = E_INVALID_PARAM;
        return FALSE;
	}

	p_owner->__control_period_1ms = period1ms;
    if (p_owner->__p_task) {
       	pifTask_ChangePeriod(p_owner->__p_task, p_owner->__control_period_1ms * 1000UL);
    }
	return TRUE;
}

BOOL pifKeypad_SetKeymap(PifKeypad* p_owner, uint8_t num, const char* p_user_keymap)
{
	if (!p_owner || !num || !p_user_keymap) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

    if (p_owner->__p_key) {
#ifdef COLLECT_SIGNAL_KEYPAD
        // While __num_key still counts the keys being freed.
        pifKeypad_ResetCsFlag(p_owner, PIF_CS_INDEX_ALL, KP_CSF_ALL_BIT);
#endif
        free(p_owner->__p_key);
        p_owner->__p_key = NULL;
    }

    p_owner->__num_key = num;
    p_owner->__num_block = (num + 15) / 16;
    p_owner->__num_cell = num < 16 ? num : 16;
	p_owner->__p_key = calloc(sizeof(PifKey), num);
	if (!p_owner->__p_key) {
		pif_error = E_OUT_OF_HEAP;
		goto fail;
	}

    if (p_owner->__p_state) {
        free(p_owner->__p_state);
        p_owner->__p_state = NULL;
    }
	p_owner->__p_state = calloc(sizeof(uint16_t), p_owner->__num_block);
	if (!p_owner->__p_state) {
		pif_error = E_OUT_OF_HEAP;
		goto fail;
	}

	// The filters are indexed by key, so an array for the old count must not survive.
	p_owner->__pp_filter = NULL;

	p_owner->__p_user_keymap = p_user_keymap;
    return TRUE;

fail:
	pifKeypad_Clear(p_owner);
	return FALSE;
}

BOOL pifKeypad_AttachFilter(PifKeypad *p_owner, PifNoiseFilter **pp_filter)
{
	uint8_t idx;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!p_owner->__p_key) {
		// The array is indexed by key, so the keys have to be set first.
		pif_error = E_INVALID_STATE;
		return FALSE;
	}
	if (pp_filter) {
		// Check every filter before attaching any, so a bad one leaves the keypad as it was.
		for (idx = 0; idx < p_owner->__num_key; idx++) {
			if (!pifNoiseFilter_Check(pp_filter[idx], NFV_SWITCH)) return FALSE;
		}
	}
	p_owner->__pp_filter = pp_filter;
	return TRUE;
}

BOOL pifKeypad_AttachKeyHook(PifKeypad *p_owner, PifKeyHook *p_key_hook, PifIssuerP p_issuer)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	p_owner->__p_key_hook = p_key_hook;
	p_owner->__p_issuer = p_issuer;
	return TRUE;
}

BOOL pifKeypad_SetHoldTime(PifKeypad* p_owner, uint16_t hold_time1ms)
{
	if (hold_time1ms >= p_owner->_double_time1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_hold_time1ms = hold_time1ms;
	return TRUE;
}

BOOL pifKeypad_SetReleaseTime(PifKeypad *p_owner, uint16_t release_time1ms)
{
	p_owner->_release_time1ms = release_time1ms;
	return TRUE;
}

BOOL pifKeypad_SetLongTime(PifKeypad* p_owner, uint16_t long_time1ms)
{
	if (long_time1ms <= p_owner->_double_time1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_long_time1ms = long_time1ms;
	return TRUE;
}

BOOL pifKeypad_SetDoubleTime(PifKeypad* p_owner, uint16_t double_time1ms)
{
	if (double_time1ms <= p_owner->_hold_time1ms || double_time1ms >= p_owner->_long_time1ms ||
			double_time1ms > p_owner->_repeat_delay1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_double_time1ms = double_time1ms;
	return TRUE;
}

BOOL pifKeypad_SetRepeatTime(PifKeypad* p_owner, uint16_t delay1ms, uint16_t period1ms)
{
	if (delay1ms < p_owner->_double_time1ms || !period1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_repeat_delay1ms = delay1ms;
	p_owner->_repeat_period1ms = period1ms;
	return TRUE;
}

BOOL pifKeypad_Start(PifKeypad* p_owner, const char* p_name)
{
	if (!p_owner->__p_state || !p_owner->__p_key) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}

	if (p_owner->__p_task) pifTask_Resume(p_owner->__p_task);
	else {
		p_owner->__p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, p_owner->__control_period_1ms * 1000UL, _doTask, p_owner, TRUE);
		if (!p_owner->__p_task) return FALSE;
		p_owner->__p_task->name = p_name ? p_name : "Keypad";
	}
	return TRUE;
}

void pifKeypad_Stop(PifKeypad* p_owner)
{
	if (p_owner->__p_task) pifTask_Pause(p_owner->__p_task);
}

#ifdef COLLECT_SIGNAL_KEYPAD

BOOL pifKeypad_SetCsFlag(PifKeypad* p_owner, uint8_t index, PifKeypadCsFlag flag)
{
	int i;

	(void)index;

	if (!p_owner->__p_key) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}

	if (flag & KP_CSF_STATE_BIT) {
		for (i = 0; i < p_owner->__num_key; i++) {
			if (!pifCollectSignal_AddChannel(&p_owner->__p_key[i].__cs[KP_CSF_STATE_IDX], "KP", i, CSVT_REG, 2,
					p_owner->__p_key[i].state)) return FALSE;
		}
	}
	return TRUE;
}

void pifKeypad_ResetCsFlag(PifKeypad* p_owner, uint8_t index, PifKeypadCsFlag flag)
{
	int i;

	(void)index;

	if (!p_owner->__p_key) return;

	if (flag & KP_CSF_STATE_BIT) {
		for (i = 0; i < p_owner->__num_key; i++) {
			pifCollectSignal_RemoveChannel(&p_owner->__p_key[i].__cs[KP_CSF_STATE_IDX]);
		}
	}
}

#endif	// COLLECT_SIGNAL_KEYPAD
