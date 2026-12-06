// SPDX-License-Identifier: BSD-3-Clause
#include "input/pif_vs1838b.h"


/**
 * @brief Tells whether a measured width counts as a nominal one, within the tolerance.
 * @param p_owner Pointer to the receiver instance.
 * @param width Measured width in us.
 * @param nominal Nominal width in us.
 * @return TRUE when it is within the tolerance.
 */
static BOOL _inRange(PifVs1838b *p_owner, uint32_t width, uint32_t nominal)
{
	uint32_t margin = nominal * p_owner->_tolerance / 100;

	// width + margin, rather than nominal - margin, so that a nominal smaller than the margin does not wrap.
	return width + margin >= nominal && width <= nominal + margin;
}

/**
 * @brief Leaves a finished frame for the task and releases it. Called from pifVs1838b_sigEdge().
 * @param p_owner Pointer to the receiver instance.
 * @param data The 32 bits of a data frame, 0 for a repeat frame.
 * @param repeat The frame was a repeat.
 */
static void _putCode(PifVs1838b *p_owner, uint32_t data, BOOL repeat)
{
	uint8_t next = (p_owner->__head + 1) & PIF_VS1838B_QUEUE_MASK;

	// Full: the frames already in keep their place, and this one is dropped. A key the application has
	// not taken yet is worth more than one it would see out of order.
	if (next == p_owner->__tail) return;

	p_owner->__queue[p_owner->__head].data = data;
	p_owner->__queue[p_owner->__head].repeat = repeat;
	p_owner->__head = next;
	if (p_owner->_p_task) pifTask_SetTrigger(p_owner->_p_task, 0);
}

#ifdef PIF_USE_VS1838B_KEY_HOOK

/**
 * @brief Looks a command up in the keymap.
 * @param p_owner Pointer to the receiver instance.
 * @param command Command of the frame.
 * @return The character of it, or 0 when the keymap has no entry for it.
 */
static char _keyChar(PifVs1838b *p_owner, uint8_t command)
{
	uint8_t i;

	if (!p_owner->__p_keymap) return 0;
	for (i = 0; i < p_owner->__keymap_count; i++) {
		if (p_owner->__p_keymap[i].command == command) return p_owner->__p_keymap[i].ch;
	}
	return 0;
}

/**
 * @brief Gives the key hook the key that went down, and starts its repeat.
 * @param p_owner Pointer to the receiver instance.
 */
static void _keyPressed(PifVs1838b *p_owner)
{
	if (!p_owner->__p_key_hook) return;

	p_owner->__held = _keyChar(p_owner, p_owner->_frame.command);
	p_owner->__repeat = 0;
	p_owner->__held_time = pif_cumulative_timer1ms;
	if (p_owner->__held && p_owner->__p_key_hook->evt_pressed) {
		(*p_owner->__p_key_hook->evt_pressed)(p_owner->__p_context, p_owner->__held);
	}
}

/**
 * @brief Raises the repeat of the held key when it is due, once a run of the task at most.
 * @param p_owner Pointer to the receiver instance.
 */
static void _keyRepeat(PifVs1838b *p_owner)
{
	uint32_t elapsed, due;

	if (!p_owner->__held || !p_owner->_repeat_period1ms) return;
	if (!p_owner->__p_key_hook || !p_owner->__p_key_hook->evt_repeated) return;

	elapsed = pif_cumulative_timer1ms - p_owner->__held_time;
	due = (uint32_t)p_owner->_repeat_delay1ms + (uint32_t)p_owner->_repeat_period1ms * p_owner->__repeat;
	if (elapsed < due) return;

	if (p_owner->__repeat < 0xFFFF) p_owner->__repeat++;
	(*p_owner->__p_key_hook->evt_repeated)(p_owner->__p_context, p_owner->__held, p_owner->__repeat);
}

#endif	// PIF_USE_VS1838B_KEY_HOOK

/**
 * @brief Ends the press of the key that is down and raises evt_released.
 * @param p_owner Pointer to the receiver instance.
 */
static void _release(PifVs1838b *p_owner)
{
	p_owner->__pressed = FALSE;
#ifdef PIF_USE_VS1838B_KEY_HOOK
	p_owner->__held = 0;
#endif
	if (p_owner->evt_released) {
		(*p_owner->evt_released)(p_owner, &p_owner->_frame, p_owner->_repeat_count);
	}
}

/**
 * @brief Counts one more frame of the key that is down and raises evt_repeated.
 * @param p_owner Pointer to the receiver instance.
 */
static void _repeated(PifVs1838b *p_owner)
{
	p_owner->__frame_time = pif_cumulative_timer1ms;
	if (p_owner->_repeat_count < 0xFFFF) p_owner->_repeat_count++;
	if (p_owner->evt_repeated) {
		(*p_owner->evt_repeated)(p_owner, &p_owner->_frame, p_owner->_repeat_count);
	}
}

/**
 * @brief Turns one frame of the queue into the events of the receiver.
 * @param p_owner Pointer to the receiver instance.
 * @param p_code The frame.
 */
static void _processCode(PifVs1838b *p_owner, PifVs1838bCode *p_code)
{
	uint8_t address, address_n, command, command_n;
	PifVs1838bProtocol protocol;
	uint16_t full_address;

	if (p_code->repeat) {
		// A repeat frame carries nothing of its own, so it only makes sense after a frame that did.
		if (p_owner->__pressed) _repeated(p_owner);
		return;
	}

	address = p_code->data & 0xFF;
	address_n = (p_code->data >> 8) & 0xFF;
	command = (p_code->data >> 16) & 0xFF;
	command_n = (p_code->data >> 24) & 0xFF;

	// The command is sent with its complement by every NEC remote, extended address or not, so this is
	// what tells a frame from noise that happened to keep the timing.
	if ((uint8_t)(command ^ command_n) != 0xFF) return;

	if ((uint8_t)(address ^ address_n) == 0xFF) {
		protocol = VSP_NEC;
		full_address = address;
	}
	else {
		protocol = VSP_NEC_EXT;
		full_address = address | ((uint16_t)address_n << 8);
	}

	if (p_owner->_address != PIF_VS1838B_ADDRESS_ALL && (int32_t)full_address != p_owner->_address) return;

#ifdef COLLECT_SIGNAL_VS1838B
	pifCollectSignal_Put(&p_owner->__cs[VS_CSF_CODE_IDX], p_code->data);
#endif

	// A remote that sends the whole frame again instead of a repeat frame is holding the key down just
	// the same, as long as it does so before the key counts as let go.
	if (p_owner->__pressed) {
		if (protocol == p_owner->_frame.protocol && full_address == p_owner->_frame.address &&
				command == p_owner->_frame.command) {
			_repeated(p_owner);
			return;
		}
		_release(p_owner);
	}

	p_owner->_frame.protocol = protocol;
	p_owner->_frame.address = full_address;
	p_owner->_frame.command = command;
	p_owner->_frame.raw = p_code->data;
	p_owner->_repeat_count = 0;
	p_owner->__pressed = TRUE;
	p_owner->__frame_time = pif_cumulative_timer1ms;

#ifdef PIF_USE_VS1838B_KEY_HOOK
	_keyPressed(p_owner);
#endif
	if (p_owner->evt_pressed) (*p_owner->evt_pressed)(p_owner, &p_owner->_frame);
}

#ifdef PIF_USE_VS1838B_RAW

/**
 * @brief Hands the recorded widths to evt_raw once the line has been quiet for a gap.
 * @param p_owner Pointer to the receiver instance.
 */
static void _processRaw(PifVs1838b *p_owner)
{
	uint8_t count;

	if (!p_owner->__p_raw || !p_owner->__raw_active || p_owner->__raw_full) return;
	if (!PIF_CHECK_ELAPSE_TIME_1US(p_owner->__edge_time, PIF_VS1838B_GAP_US)) return;

	// Set first: from here the decoder leaves the buffer alone, so a frame that starts while evt_raw
	// reads it is decoded as usual but not recorded.
	p_owner->__raw_full = TRUE;
	count = p_owner->__raw_count;
	if (count && p_owner->evt_raw) (*p_owner->evt_raw)(p_owner, p_owner->__p_raw, count);
	p_owner->__raw_count = 0;
	p_owner->__raw_active = FALSE;
	p_owner->__raw_full = FALSE;
}

#endif	// PIF_USE_VS1838B_RAW

/**
 * @fn _doTask
 * @brief Empties the queue of the decoder into the events, and watches for the key being let go.
 * @param p_task Pointer to the task instance that invokes this callback.
 * @return 0.
 */
static uint32_t _doTask(PifTask *p_task)
{
	PifVs1838b *p_owner = (PifVs1838b *)p_task->_p_context;
	PifVs1838bCode code;

	while (p_owner->__tail != p_owner->__head) {
		code.data = p_owner->__queue[p_owner->__tail].data;
		code.repeat = p_owner->__queue[p_owner->__tail].repeat;
		p_owner->__tail = (p_owner->__tail + 1) & PIF_VS1838B_QUEUE_MASK;
		_processCode(p_owner, &code);
	}

	if (p_owner->__pressed && PIF_CHECK_ELAPSE_TIME_1MS(p_owner->__frame_time, p_owner->_release_time1ms)) {
		_release(p_owner);
	}
#ifdef PIF_USE_VS1838B_KEY_HOOK
	_keyRepeat(p_owner);
#endif
#ifdef PIF_USE_VS1838B_RAW
	_processRaw(p_owner);
#endif
	return 0;
}

BOOL pifVs1838b_Init(PifVs1838b *p_owner, PifId id, const char *name)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifVs1838b));

	p_owner->_p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, PIF_VS1838B_CONTROL_PERIOD * 1000UL, _doTask,
			p_owner, TRUE);
	if (!p_owner->_p_task) return FALSE;
	p_owner->_p_task->name = name ? name : "VS1838B";

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->_tolerance = PIF_VS1838B_TOLERANCE;
	p_owner->_release_time1ms = PIF_VS1838B_RELEASE_TIME;
	p_owner->_address = PIF_VS1838B_ADDRESS_ALL;
#ifdef PIF_USE_VS1838B_KEY_HOOK
	p_owner->_repeat_delay1ms = PIF_VS1838B_DEFAULT_REPEAT_DELAY;
	p_owner->_repeat_period1ms = PIF_VS1838B_DEFAULT_REPEAT_PERIOD;
#endif
	return TRUE;
}

void pifVs1838b_Clear(PifVs1838b *p_owner)
{
#ifdef COLLECT_SIGNAL_VS1838B
	pifVs1838b_ResetCsFlag(p_owner, PIF_CS_INDEX_ALL, VS_CSF_ALL_BIT);
#endif
	if (p_owner->_p_task) {
		pifTaskManager_Remove(p_owner->_p_task);
		p_owner->_p_task = NULL;
	}
}

BOOL pifVs1838b_SetTolerance(PifVs1838b *p_owner, uint8_t tolerance)
{
	if (!p_owner || !tolerance || tolerance > 49) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_tolerance = tolerance;
	return TRUE;
}

BOOL pifVs1838b_SetReleaseTime(PifVs1838b *p_owner, uint16_t release_time1ms)
{
	if (!p_owner || !release_time1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_release_time1ms = release_time1ms;
	return TRUE;
}

BOOL pifVs1838b_SetAddress(PifVs1838b *p_owner, int32_t address)
{
	if (!p_owner || address < PIF_VS1838B_ADDRESS_ALL || address > 0xFFFF) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_address = address;
	return TRUE;
}

void pifVs1838b_sigEdge(PifVs1838b *p_owner, SWITCH state, uint32_t time_us)
{
	uint32_t width = time_us - p_owner->__edge_time;
	// Any falling edge may be the burst that opens a frame, so whatever the decoder was waiting for, a
	// width that does not fit leaves it at the leader of a new frame rather than at a dead end.
	PifVs1838bState next = state ? VSS_IDLE : VSS_LEADER_MARK;

	p_owner->__edge_time = time_us;

#ifdef PIF_USE_VS1838B_RAW
	if (p_owner->__p_raw && !p_owner->__raw_full) {
		if (!p_owner->__raw_active) {
			if (!state) {
				// The quiet before the frame is not part of it, so recording starts with this burst.
				p_owner->__raw_active = TRUE;
				p_owner->__raw_count = 0;
			}
		}
		else if (p_owner->__raw_count < p_owner->__raw_size) {
			p_owner->__p_raw[p_owner->__raw_count++] = width > 0xFFFF ? 0xFFFF : (uint16_t)width;
		}
	}
#endif

	switch (p_owner->__state) {
	case VSS_LEADER_MARK:
		if (state && _inRange(p_owner, width, PIF_VS1838B_LEADER_MARK_US)) next = VSS_LEADER_SPACE;
		break;

	case VSS_LEADER_SPACE:
		if (!state) {
			if (_inRange(p_owner, width, PIF_VS1838B_LEADER_SPACE_US)) {
				p_owner->__data = 0;
				p_owner->__bit = 0;
				next = VSS_DATA_MARK;
			}
			else if (_inRange(p_owner, width, PIF_VS1838B_REPEAT_SPACE_US)) next = VSS_REPEAT_MARK;
		}
		break;

	case VSS_DATA_MARK:
		if (state && _inRange(p_owner, width, PIF_VS1838B_BIT_MARK_US)) next = VSS_DATA_SPACE;
		break;

	case VSS_DATA_SPACE:
		if (!state) {
			if (_inRange(p_owner, width, PIF_VS1838B_ONE_SPACE_US)) {
				p_owner->__data |= 1UL << p_owner->__bit;
			}
			else if (!_inRange(p_owner, width, PIF_VS1838B_ZERO_SPACE_US)) break;

			p_owner->__bit++;
			if (p_owner->__bit < 32) next = VSS_DATA_MARK;
			else {
				// The burst that closes the frame has just begun. Its width says nothing, so the frame
				// is handed over here and the decoder waits for the next one.
				_putCode(p_owner, p_owner->__data, FALSE);
				next = VSS_IDLE;
			}
		}
		break;

	case VSS_REPEAT_MARK:
		if (state && _inRange(p_owner, width, PIF_VS1838B_BIT_MARK_US)) _putCode(p_owner, 0, TRUE);
		break;

	default:	// VSS_IDLE
		break;
	}

	p_owner->__state = next;
#ifdef COLLECT_SIGNAL_VS1838B
	pifCollectSignal_Put(&p_owner->__cs[VS_CSF_STATE_IDX], next);
#endif
}

#ifdef PIF_USE_VS1838B_RAW

BOOL pifVs1838b_AttachRawBuffer(PifVs1838b *p_owner, uint16_t *p_buffer, uint8_t size)
{
	if (!p_owner || (p_buffer && !size)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The decoder leaves the buffer alone while __raw_full is set, which is what guards the swap.
	p_owner->__raw_full = TRUE;
	p_owner->__raw_active = FALSE;
	p_owner->__raw_count = 0;
	p_owner->__raw_size = p_buffer ? size : 0;
	p_owner->__p_raw = p_buffer;
	p_owner->__raw_full = FALSE;
	return TRUE;
}

#endif	// PIF_USE_VS1838B_RAW

#ifdef PIF_USE_VS1838B_KEY_HOOK

BOOL pifVs1838b_AttachKeyHook(PifVs1838b *p_owner, PifKeyHook *p_key_hook, PifContext *p_context,
		const PifVs1838bKey *p_keymap, uint8_t count)
{
	if (!p_owner || (p_key_hook && (!p_keymap || !count))) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->__p_key_hook = p_key_hook;
	p_owner->__p_context = p_context;
	p_owner->__p_keymap = p_key_hook ? p_keymap : NULL;
	p_owner->__keymap_count = p_key_hook ? count : 0;
	p_owner->__held = 0;
	p_owner->__repeat = 0;
	return TRUE;
}

BOOL pifVs1838b_SetRepeatTime(PifVs1838b *p_owner, uint16_t delay1ms, uint16_t period1ms)
{
	if (!p_owner || !delay1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_repeat_delay1ms = delay1ms;
	p_owner->_repeat_period1ms = period1ms;
	return TRUE;
}

#endif	// PIF_USE_VS1838B_KEY_HOOK

#ifdef COLLECT_SIGNAL_VS1838B

BOOL pifVs1838b_SetCsFlag(PifVs1838b *p_owner, uint8_t index, PifVs1838bCsFlag flag)
{
	(void)index;
	if (flag & VS_CSF_STATE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[VS_CSF_STATE_IDX], "VSS", p_owner->_id, CSVT_REG, 3,
				p_owner->__state)) return FALSE;
	}
	if (flag & VS_CSF_CODE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[VS_CSF_CODE_IDX], "VSC", p_owner->_id, CSVT_REG, 32,
				p_owner->_frame.raw)) return FALSE;
	}
	return TRUE;
}

void pifVs1838b_ResetCsFlag(PifVs1838b *p_owner, uint8_t index, PifVs1838bCsFlag flag)
{
	(void)index;
	if (flag & VS_CSF_STATE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[VS_CSF_STATE_IDX]);
	if (flag & VS_CSF_CODE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[VS_CSF_CODE_IDX]);
}

#endif	// COLLECT_SIGNAL_VS1838B
