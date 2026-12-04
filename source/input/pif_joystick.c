// SPDX-License-Identifier: BSD-3-Clause
#include "input/pif_joystick.h"


/**
 * @brief Turns a raw value of one axis into a position.
 * @param p_owner Pointer to the joystick instance.
 * @param axis Axis the value belongs to.
 * @param raw Raw value, after the filter.
 * @return Position, -PIF_JOYSTICK_RANGE to +PIF_JOYSTICK_RANGE.
 */
static int16_t _toPosition(PifJoystick *p_owner, PifJoystickAxis axis, int16_t raw)
{
	PifJoystickAxisCal *p_cal = &p_owner->_cal[axis];
	int32_t value, dead = p_owner->_dead_zone;

	// Each side of the centre has a scale of its own, since the centre is rarely half-way.
	if (raw >= p_cal->_center) {
		value = (int32_t)(raw - p_cal->_center) * PIF_JOYSTICK_RANGE / (p_cal->_max - p_cal->_center);
	}
	else {
		value = (int32_t)(raw - p_cal->_center) * PIF_JOYSTICK_RANGE / (p_cal->_center - p_cal->_min);
	}
	if (value > PIF_JOYSTICK_RANGE) value = PIF_JOYSTICK_RANGE;
	else if (value < -PIF_JOYSTICK_RANGE) value = -PIF_JOYSTICK_RANGE;

	// What is left outside the dead zone is stretched over the whole range, so the position starts from
	// 0 at its edge instead of jumping to it.
	if (value > dead) value = (value - dead) * PIF_JOYSTICK_RANGE / (PIF_JOYSTICK_RANGE - dead);
	else if (value < -dead) value = (value + dead) * PIF_JOYSTICK_RANGE / (PIF_JOYSTICK_RANGE - dead);
	else value = 0;

	return p_cal->_invert ? -value : value;
}

/**
 * @brief Works out where one axis points, with hysteresis against the way it pointed before.
 * @param position Position of the axis.
 * @param prev -1, 0 or +1: where it pointed before.
 * @return -1, 0 or +1.
 */
static int8_t _axisDirection(int16_t position, int8_t prev)
{
	if (prev > 0 && position >= PIF_JOYSTICK_DIRECTION_OFF) return 1;
	if (prev < 0 && position <= -PIF_JOYSTICK_DIRECTION_OFF) return -1;
	if (position >= PIF_JOYSTICK_DIRECTION_ON) return 1;
	if (position <= -PIF_JOYSTICK_DIRECTION_ON) return -1;
	return 0;
}

/**
 * @brief Periodic joystick task.
 * @param p_task Task context that contains a `PifJoystick` client pointer.
 * @return Always returns `0` to keep the periodic task active.
 */
static uint32_t _doTask(PifTask *p_task)
{
	pifJoystick_Process(p_task->_p_client);
	return 0;
}

#ifdef PIF_USE_JOYSTICK_KEY_HOOK

// The ways a direction may point, in the order a diagonal that arrives whole is taken, and in the order of
// the keymap: its first four characters are UP, DOWN, LEFT, RIGHT.
static const uint8_t c_dir_bit[4] = { JD_UP, JD_DOWN, JD_LEFT, JD_RIGHT };

// The character of one way, or 0 for a way the keymap leaves out. A space is what a keymap writes for a way
// the product does not use, so it stands for nothing at all.
static char _dirChar(PifJoystick *p_owner, uint8_t i)
{
	char ch;

	if (!p_owner->__p_keymap || i >= p_owner->__keymap_size) return 0;
	ch = p_owner->__p_keymap[i];
	return ch == ' ' ? 0 : ch;
}

// Takes the character and starts its repeat. A character of 0 only lets go of the one that was held.
static void _hold(PifJoystick *p_owner, char ch)
{
	p_owner->__held = ch;
	p_owner->__repeat = 0;
	p_owner->__held_time = pif_cumulative_timer1ms;
}

// What the hook is told when the direction changes. The stick is only a source of keys here: the bits
// themselves have gone to evt_direction already.
static void _keyDirection(PifJoystick *p_owner, uint8_t added, uint8_t direction)
{
	uint8_t i;
	char ch;

	// The bit that was just set is the way the stick moved, whatever else it still holds. With none of them
	// new, a direction that no longer holds the character lets go of it; one that still holds it repeats on.
	if (!added) {
		if (p_owner->__held) {
			for (i = 0; i < 4; i++) {
				if (_dirChar(p_owner, i) == p_owner->__held) break;
			}
			if (i >= 4 || !(direction & c_dir_bit[i])) _hold(p_owner, 0);
		}
		return;
	}
	for (i = 0; i < 4; i++) {
		if (!(added & c_dir_bit[i])) continue;
		ch = _dirChar(p_owner, i);
		_hold(p_owner, ch);
		if (ch && p_owner->__p_key_hook->evt_pressed) {
			(*p_owner->__p_key_hook->evt_pressed)(p_owner->__p_issuer, ch);
		}
		return;
	}
}

// Raises the repeat of a held direction when it is due, from the task that samples the stick.
static void _keyRepeat(PifJoystick *p_owner)
{
	uint32_t due;

	if (!p_owner->__held || !p_owner->_repeat_period1ms) return;
	if (!p_owner->__p_key_hook || !p_owner->__p_key_hook->evt_repeated) return;

	// The first repeat comes at the delay and the rest a period apart, counting from 1, as a key of
	// pifKeypad does. One a pass at most, so a pass that came late does not let a burst out.
	due = (uint32_t)p_owner->_repeat_delay1ms + (uint32_t)p_owner->__repeat * p_owner->_repeat_period1ms;
	if (!PIF_CHECK_ELAPSE_TIME_1MS(p_owner->__held_time, due)) return;

	if (p_owner->__repeat < 0xFFFF) p_owner->__repeat++;
	else p_owner->__held_time += p_owner->_repeat_period1ms;	// the count has stopped: keep the pace by hand
	(*p_owner->__p_key_hook->evt_repeated)(p_owner->__p_issuer, p_owner->__held, p_owner->__repeat);
}

#endif	// PIF_USE_JOYSTICK_KEY_HOOK

BOOL pifJoystick_Init(PifJoystick *p_owner, PifId id, int16_t raw_min, int16_t raw_max, PifActJoystickRead act_read)
{
	int i;

	// The centre has to lie strictly between the ends, which needs a span of at least two.
	if (!p_owner || (int32_t)raw_max - raw_min < 2) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifJoystick));

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->_control_period_1ms = PIF_JOYSTICK_CONTROL_PERIOD;
#ifdef PIF_USE_JOYSTICK_KEY_HOOK
	p_owner->_repeat_delay1ms = PIF_JOYSTICK_DEFAULT_REPEAT_DELAY;
	p_owner->_repeat_period1ms = PIF_JOYSTICK_DEFAULT_REPEAT_PERIOD;
#endif
	for (i = 0; i < JA_COUNT; i++) {
		p_owner->_cal[i]._min = raw_min;
		p_owner->_cal[i]._center = ((int32_t)raw_min + raw_max) / 2;
		p_owner->_cal[i]._max = raw_max;
	}
	p_owner->__act_read = act_read;
	return TRUE;
}

void pifJoystick_Clear(PifJoystick *p_owner)
{
	if (!p_owner) return;

	if (p_owner->_p_task) {
		pifTaskManager_Remove(p_owner->_p_task);
		p_owner->_p_task = NULL;
	}
}

BOOL pifJoystick_SetAxis(PifJoystick *p_owner, PifJoystickAxis axis, int16_t min, int16_t center, int16_t max)
{
	// _toPosition() divides by both sides of the centre.
	if (!p_owner || axis >= JA_COUNT || center <= min || center >= max) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_cal[axis]._min = min;
	p_owner->_cal[axis]._center = center;
	p_owner->_cal[axis]._max = max;
	return TRUE;
}

BOOL pifJoystick_SetInvert(PifJoystick *p_owner, PifJoystickAxis axis, BOOL invert)
{
	if (!p_owner || axis >= JA_COUNT) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_cal[axis]._invert = invert;
	return TRUE;
}

BOOL pifJoystick_SetDeadZone(PifJoystick *p_owner, uint16_t dead_zone)
{
	if (!p_owner || dead_zone >= PIF_JOYSTICK_RANGE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_dead_zone = dead_zone;
	return TRUE;
}

BOOL pifJoystick_CalibrateCenter(PifJoystick *p_owner)
{
	int16_t raw[JA_COUNT];
	int i;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (p_owner->__act_read) {
		(*p_owner->__act_read)(p_owner, &raw[JA_X], &raw[JA_Y]);
	}
	else if (p_owner->__sampled) {
		raw[JA_X] = p_owner->_raw[JA_X];
		raw[JA_Y] = p_owner->_raw[JA_Y];
	}
	else {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}
	for (i = 0; i < JA_COUNT; i++) {
		if (raw[i] <= p_owner->_cal[i]._min || raw[i] >= p_owner->_cal[i]._max) {
			pif_error = E_INVALID_STATE;
			return FALSE;
		}
	}
	for (i = 0; i < JA_COUNT; i++) p_owner->_cal[i]._center = raw[i];
	return TRUE;
}

BOOL pifJoystick_AttachFilter(PifJoystick *p_owner, PifNoiseFilter *p_filter_x, PifNoiseFilter *p_filter_y)
{
	if (!p_owner || !p_filter_x || !p_filter_y || p_filter_x->_value != NFV_INT16 || p_filter_y->_value != NFV_INT16) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->__p_filter[JA_X] = p_filter_x;
	p_owner->__p_filter[JA_Y] = p_filter_y;
	return TRUE;
}

#ifdef PIF_USE_JOYSTICK_KEY_HOOK

BOOL pifJoystick_AttachKeyHook(PifJoystick *p_owner, PifKeyHook *p_key_hook, PifIssuerP p_issuer,
		const char *p_keymap)
{
	size_t size;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// Only the four ways are read, so the whole keymap of a menu may be handed over: its tail is never
	// looked at.
	size = p_keymap ? strlen(p_keymap) : 0;
	if (size > 4) size = 4;

	p_owner->__p_key_hook = p_key_hook;
	p_owner->__p_issuer = p_issuer;
	p_owner->__p_keymap = p_keymap;
	p_owner->__keymap_size = (uint8_t)size;
	_hold(p_owner, 0);
	return TRUE;
}

BOOL pifJoystick_SetRepeatTime(PifJoystick *p_owner, uint16_t delay1ms, uint16_t period1ms)
{
	if (!p_owner || (delay1ms && !period1ms)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_repeat_delay1ms = delay1ms;
	p_owner->_repeat_period1ms = period1ms;
	return TRUE;
}

#endif	// PIF_USE_JOYSTICK_KEY_HOOK

void pifJoystick_sigData(PifJoystick *p_owner, int16_t x, int16_t y)
{
	int16_t raw[JA_COUNT] = { x, y };
	int i;

	if (!p_owner) return;

	if (p_owner->__p_filter[JA_X] && p_owner->__p_filter[JA_Y]) {
		for (i = 0; i < JA_COUNT; i++) {
			raw[i] = *(int16_t*)pifNoiseFilter_Process(p_owner->__p_filter[i], &raw[i]);
		}
		if (!p_owner->__p_filter[JA_X]->_ready || !p_owner->__p_filter[JA_Y]->_ready) return;
	}

	p_owner->_raw[JA_X] = raw[JA_X];
	p_owner->_raw[JA_Y] = raw[JA_Y];
	p_owner->__sampled = TRUE;
	p_owner->__updated = TRUE;
}

void pifJoystick_Process(PifJoystick *p_owner)
{
	int16_t raw[JA_COUNT], position[JA_COUNT];
	int8_t dir_x, dir_y;
	uint8_t direction;
	int i;

	if (!p_owner) return;

	if (p_owner->__act_read) {
		(*p_owner->__act_read)(p_owner, &raw[JA_X], &raw[JA_Y]);
		pifJoystick_sigData(p_owner, raw[JA_X], raw[JA_Y]);
	}
	if (!p_owner->__updated) return;

	// Cleared before _raw is copied, so a reading that pifJoystick_sigData() gives from an interrupt
	// meanwhile is used by the next call rather than lost.
	p_owner->__updated = FALSE;
	raw[JA_X] = p_owner->_raw[JA_X];
	raw[JA_Y] = p_owner->_raw[JA_Y];

	for (i = 0; i < JA_COUNT; i++) {
		position[i] = _toPosition(p_owner, (PifJoystickAxis)i, raw[i]);
	}

	if (position[JA_X] != p_owner->_position[JA_X] || position[JA_Y] != p_owner->_position[JA_Y]) {
		p_owner->_position[JA_X] = position[JA_X];
		p_owner->_position[JA_Y] = position[JA_Y];
		if (p_owner->evt_move) (*p_owner->evt_move)(p_owner, position[JA_X], position[JA_Y]);
	}

	dir_x = _axisDirection(position[JA_X], (p_owner->_direction & JD_RIGHT) ? 1 : (p_owner->_direction & JD_LEFT) ? -1 : 0);
	dir_y = _axisDirection(position[JA_Y], (p_owner->_direction & JD_UP) ? 1 : (p_owner->_direction & JD_DOWN) ? -1 : 0);
	direction = (dir_x > 0 ? JD_RIGHT : dir_x < 0 ? JD_LEFT : JD_NONE) | (dir_y > 0 ? JD_UP : dir_y < 0 ? JD_DOWN : JD_NONE);
	if (direction != p_owner->_direction) {
#ifdef PIF_USE_JOYSTICK_KEY_HOOK
		uint8_t added = (uint8_t)(direction & ~p_owner->_direction);
#endif

		p_owner->_direction = direction;
		if (p_owner->evt_direction) (*p_owner->evt_direction)(p_owner, direction);
#ifdef PIF_USE_JOYSTICK_KEY_HOOK
		if (p_owner->__p_key_hook) _keyDirection(p_owner, added, direction);
#endif
	}
#ifdef PIF_USE_JOYSTICK_KEY_HOOK
	if (p_owner->__p_key_hook) _keyRepeat(p_owner);
#endif
}

BOOL pifJoystick_SetControlPeriod(PifJoystick *p_owner, uint16_t period1ms)
{
	if (!p_owner || !period1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_control_period_1ms = period1ms;
	if (p_owner->_p_task) {
		pifTask_ChangePeriod(p_owner->_p_task, p_owner->_control_period_1ms * 1000UL);
	}
	return TRUE;
}

BOOL pifJoystick_Start(PifJoystick *p_owner, const char *p_name)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (p_owner->_p_task) pifTask_Resume(p_owner->_p_task);
	else {
		p_owner->_p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, p_owner->_control_period_1ms * 1000UL, _doTask, p_owner, TRUE);
		if (!p_owner->_p_task) return FALSE;
		p_owner->_p_task->name = p_name ? p_name : "Joystick";
	}
	return TRUE;
}

void pifJoystick_Stop(PifJoystick *p_owner)
{
	if (p_owner && p_owner->_p_task) pifTask_Pause(p_owner->_p_task);
}
