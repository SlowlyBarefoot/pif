// SPDX-License-Identifier: BSD-3-Clause
#include "sound/pif_sound_level.h"

#include "core/pif_math.h"

#include <math.h>


#define LN_10			2.302585093f


/**
 * @fn _doTaskAcquire
 * @brief Internal helper that runs pifSoundLevel_ProcessAcquire() on a task.
 * @param p_task Pointer to the task instance that invokes this callback.
 * @return Computed integer value.
 */
static uint32_t _doTaskAcquire(PifTask *p_task)
{
	pifSoundLevel_ProcessAcquire((PifSoundLevel*)p_task->_p_context);
	return 0;
}

/**
 * @fn _coefficient
 * @brief Weight one window carries in a one-pole follower of the given time constant: a step is
 *        1 - e^(-t / tau) of the way there after t. A time constant of 0 follows at once.
 * @param window_ms Time one window covers.
 * @param time_ms Time constant.
 * @return Weight, 0 to 1.
 */
static float _coefficient(float window_ms, uint16_t time_ms)
{
	float coefficient;

	if (!time_ms) return 1.0f;

	coefficient = 1.0f - pifMath_ExpApprox(-window_ms / (float)time_ms);
	if (coefficient < 0.0f) coefficient = 0.0f;
	else if (coefficient > 1.0f) coefficient = 1.0f;
	return coefficient;
}

/**
 * @fn _measure
 * @brief Measures the window handed over by pifSoundLevel_sigSamples() and moves the envelope.
 * @param p_owner Pointer to the owner instance.
 */
static void _measure(PifSoundLevel *p_owner)
{
	int64_t sum, scaled_variance, n = p_owner->_window_size;
	uint64_t sum_sq;
	int32_t peak, mean;
	float rms;

	// Cleared first, so that a window finished during the copy is taken at the next call.
	p_owner->__window_ready = FALSE;
	sum = p_owner->__ready_sum;
	sum_sq = p_owner->__ready_sum_sq;
	peak = p_owner->__ready_peak;

	mean = (int32_t)(sum / n);
	// n^2 times the variance of the window, which is its mean square with its own DC taken out.
	// Kept in integers: the two terms are nearly equal for a small signal on a large DC, and a
	// float subtraction would lose the difference.
	scaled_variance = (int64_t)sum_sq * n - sum * sum;
	if (scaled_variance < 0) scaled_variance = 0;
	rms = sqrtf((float)scaled_variance) / (float)n;

	p_owner->_dc = mean;
	p_owner->__dc_est = mean;
	p_owner->_rms = (int32_t)(rms + 0.5f);
	p_owner->_peak = peak;
	p_owner->_clipped = peak >= p_owner->_full_scale;

	if (!p_owner->__level_set) p_owner->__envelope = rms;
	else if (rms > p_owner->__envelope) p_owner->__envelope += (rms - p_owner->__envelope) * p_owner->__attack;
	else p_owner->__envelope += (rms - p_owner->__envelope) * p_owner->__release;
	p_owner->_level = (int32_t)(p_owner->__envelope + 0.5f);
	p_owner->__level_set = TRUE;

#ifdef COLLECT_SIGNAL_SOUND_LEVEL
	pifCollectSignal_Put(&p_owner->__cs[SL_CSF_LEVEL_IDX], (uint32_t)p_owner->_level);
	pifCollectSignal_Put(&p_owner->__cs[SL_CSF_RMS_IDX], (uint32_t)p_owner->_rms);
#endif
}

BOOL pifSoundLevel_Init(PifSoundLevel *p_owner, PifId id, uint32_t sample_rate_hz, uint16_t window_size)
{
	PifSensor *p_parent;

	if (!p_owner || !sample_rate_hz || window_size < 2) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSoundLevel));

	p_parent = &p_owner->parent;

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_parent->_id = id;
	p_parent->_init_state = OFF;
	p_parent->_curr_state = OFF;

	p_owner->_sample_rate_hz = sample_rate_hz;
	p_owner->_window_size = window_size;
	p_owner->_full_scale = PIF_SOUND_LEVEL_FULL_SCALE;
	p_owner->__window_ms = 1000.0f * window_size / (float)sample_rate_hz;
	p_owner->__attack = 1.0f;
	p_owner->__release = 1.0f;
	return TRUE;
}

void pifSoundLevel_Clear(PifSoundLevel *p_owner)
{
#ifdef COLLECT_SIGNAL_SOUND_LEVEL
	pifSoundLevel_ResetCsFlag(p_owner, PIF_CS_INDEX_ALL, SL_CSF_ALL_BIT);
#else
	(void)p_owner;
#endif
}

BOOL pifSoundLevel_SetFullScale(PifSoundLevel *p_owner, int32_t full_scale)
{
	if (!p_owner || full_scale <= 0) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_full_scale = full_scale;
	return TRUE;
}

BOOL pifSoundLevel_SetEnvelope(PifSoundLevel *p_owner, uint16_t attack_ms, uint16_t release_ms)
{
	if (!p_owner || !p_owner->_sample_rate_hz) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	p_owner->__attack = _coefficient(p_owner->__window_ms, attack_ms);
	p_owner->__release = _coefficient(p_owner->__window_ms, release_ms);
	return TRUE;
}

BOOL pifSoundLevel_SetThreshold(PifSoundLevel *p_owner, int32_t low_threshold, int32_t high_threshold)
{
	if (!p_owner || low_threshold < 0 || low_threshold > high_threshold) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->__low_threshold = low_threshold;
	p_owner->__high_threshold = high_threshold;
	p_owner->__threshold_set = TRUE;
	return TRUE;
}

void pifSoundLevel_InitialState(PifSoundLevel *p_owner)
{
	PifSensor *p_parent = &p_owner->parent;

	p_parent->_curr_state = p_parent->_init_state;
	p_owner->_rms = 0;
	p_owner->_peak = 0;
	p_owner->_dc = 0;
	p_owner->_level = 0;
	p_owner->_clipped = FALSE;
	p_owner->_drop_count = 0;
	p_owner->__sum = 0;
	p_owner->__sum_sq = 0;
	p_owner->__peak = 0;
	p_owner->__count = 0;
	p_owner->__dc_est = 0;
	p_owner->__window_ready = FALSE;
	p_owner->__envelope = 0.0f;
	p_owner->__level_set = FALSE;
}

void pifSoundLevel_sigSamples(PifSoundLevel *p_owner, const int16_t *p_samples, uint16_t count)
{
	int32_t sample, distance;
	uint16_t i;

	if (!p_samples) return;

	for (i = 0; i < count; i++) {
		sample = p_samples[i];
		p_owner->__sum += sample;
		p_owner->__sum_sq += (uint32_t)(sample * sample);
		distance = sample - p_owner->__dc_est;
		if (distance < 0) distance = -distance;
		if (distance > p_owner->__peak) p_owner->__peak = distance;

		if (++p_owner->__count >= p_owner->_window_size) {
			if (p_owner->__window_ready && p_owner->_drop_count < 0xFFFF) p_owner->_drop_count++;
			p_owner->__ready_sum = p_owner->__sum;
			p_owner->__ready_sum_sq = p_owner->__sum_sq;
			p_owner->__ready_peak = p_owner->__peak;
			p_owner->__window_ready = TRUE;
			p_owner->__sum = 0;
			p_owner->__sum_sq = 0;
			p_owner->__peak = 0;
			p_owner->__count = 0;
		}
	}
}

void pifSoundLevel_ProcessAcquire(PifSoundLevel *p_owner)
{
	PifSensor *p_parent = &p_owner->parent;
	SWITCH state;

	if (p_owner->__window_ready) _measure(p_owner);

	if (!p_owner->__threshold_set || !p_owner->__level_set) return;

	state = pifSensor_Hysteresis(p_parent->_curr_state, p_owner->_level, p_owner->__low_threshold,
			p_owner->__high_threshold);
	if (pifSensor_ChangeState(p_parent, state, &p_owner->_level)) {
#ifdef COLLECT_SIGNAL_SOUND_LEVEL
		pifCollectSignal_Put(&p_owner->__cs[SL_CSF_STATE_IDX], state);
#endif
	}
}

PifTask* pifSoundLevel_AttachTaskAcquire(PifSoundLevel *p_owner, PifId id, PifTaskMode mode, uint32_t period, BOOL start)
{
	return pifTaskManager_Add(id, mode, period, _doTaskAcquire, p_owner, start);
}

int16_t pifSoundLevel_ToDb(PifSoundLevel *p_owner, int32_t level)
{
	float db;

	if (level <= 0) return PIF_SOUND_LEVEL_DB_MIN;

	db = 200.0f * pifMath_LogApprox((float)level / (float)p_owner->_full_scale) / LN_10;
	if (db <= (float)PIF_SOUND_LEVEL_DB_MIN) return PIF_SOUND_LEVEL_DB_MIN;
	if (db >= 32767.0f) return 32767;
	return (int16_t)(db >= 0.0f ? db + 0.5f : db - 0.5f);
}

int32_t pifSoundLevel_FromDb(PifSoundLevel *p_owner, int16_t db)
{
	float level;

	if (db <= PIF_SOUND_LEVEL_DB_MIN) return 0;

	level = (float)p_owner->_full_scale * pifMath_ExpApprox((float)db * LN_10 / 200.0f);
	if (level <= 0.0f) return 0;
	if (level >= 2147483520.0f) return 2147483647;
	return (int32_t)(level + 0.5f);
}


#ifdef COLLECT_SIGNAL_SOUND_LEVEL

BOOL pifSoundLevel_SetCsFlag(PifSoundLevel *p_owner, uint8_t index, PifSoundLevelCsFlag flag)
{
	(void)index;
	if (flag & SL_CSF_STATE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SL_CSF_STATE_IDX], "SL", p_owner->parent._id, CSVT_WIRE, 1,
				p_owner->parent._curr_state)) return FALSE;
	}
	if (flag & SL_CSF_LEVEL_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SL_CSF_LEVEL_IDX], "SLL", p_owner->parent._id, CSVT_INTEGER, 32,
				(uint32_t)p_owner->_level)) return FALSE;
	}
	if (flag & SL_CSF_RMS_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SL_CSF_RMS_IDX], "SLR", p_owner->parent._id, CSVT_INTEGER, 32,
				(uint32_t)p_owner->_rms)) return FALSE;
	}
	return TRUE;
}

void pifSoundLevel_ResetCsFlag(PifSoundLevel *p_owner, uint8_t index, PifSoundLevelCsFlag flag)
{
	(void)index;
	if (flag & SL_CSF_STATE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SL_CSF_STATE_IDX]);
	if (flag & SL_CSF_LEVEL_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SL_CSF_LEVEL_IDX]);
	if (flag & SL_CSF_RMS_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SL_CSF_RMS_IDX]);
}

#endif	// COLLECT_SIGNAL_SOUND_LEVEL
