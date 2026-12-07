// SPDX-License-Identifier: BSD-3-Clause
#include "sound/pif_sound_tone.h"


/**
 * @fn _doTaskAcquire
 * @brief Internal helper that runs pifSoundTone_ProcessAcquire() on a task.
 * @param p_task Pointer to the task instance that invokes this callback.
 * @return Computed integer value.
 */
static uint32_t _doTaskAcquire(PifTask *p_task)
{
	pifSoundTone_ProcessAcquire((PifSoundTone*)p_task->_p_context);
	return 0;
}

/**
 * @fn _binRange
 * @brief Works out which bins cover a band, one beyond it on each side because the windowed power
 *        of a bin is formed from the bin and its two neighbours.
 * @param sample_rate_hz Rate the samples arrive at.
 * @param window_size Samples the DFT covers.
 * @param min_hz Lowest frequency of the band.
 * @param max_hz Highest frequency of the band.
 * @param p_start Takes the first bin.
 * @param p_count Takes the number of bins.
 * @return TRUE when the band is in range and holds at least three bins.
 */
static BOOL _binRange(uint32_t sample_rate_hz, uint16_t window_size, float min_hz, float max_hz,
		uint16_t *p_start, uint16_t *p_count)
{
	float resolution;
	int32_t first, last, top;

	if (!sample_rate_hz || window_size < 4) return FALSE;
	if (min_hz < 0.0f || max_hz < min_hz || max_hz >= (float)sample_rate_hz / 2.0f) return FALSE;

	resolution = (float)sample_rate_hz / window_size;
	top = window_size / 2;
	first = (int32_t)(min_hz / resolution);
	last = (int32_t)(max_hz / resolution);
	if ((float)last * resolution < max_hz) last++;

	first--;
	last++;
	if (first < 0) first = 0;
	if (last > top) last = top;
	if (last - first < 2) return FALSE;

	*p_start = (uint16_t)first;
	*p_count = (uint16_t)(last - first + 1);
	return TRUE;
}

uint16_t pifSoundTone_BinCount(uint32_t sample_rate_hz, uint16_t window_size, float min_hz, float max_hz)
{
	uint16_t start_bin, bin_count;

	if (!_binRange(sample_rate_hz, window_size, min_hz, max_hz, &start_bin, &bin_count)) return 0;
	return bin_count;
}

BOOL pifSoundTone_Init(PifSoundTone *p_owner, PifId id, uint32_t sample_rate_hz, uint16_t window_size,
		float *p_samples, float min_hz, float max_hz, PifSdftBin *p_bins, uint16_t bin_capacity)
{
	PifSensor *p_parent;
	uint16_t start_bin, bin_count;

	if (!p_owner || !p_samples || !p_bins) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_binRange(sample_rate_hz, window_size, min_hz, max_hz, &start_bin, &bin_count) ||
			bin_count > bin_capacity) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSoundTone));

	if (!pifSdft_Init(&p_owner->__sdft, window_size, p_samples, start_bin, bin_count, p_bins,
			PIF_SOUND_TONE_DAMPING)) return FALSE;

	p_parent = &p_owner->parent;

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_parent->_id = id;
	p_parent->_init_state = OFF;
	p_parent->_curr_state = OFF;

	p_owner->_sample_rate_hz = (float)sample_rate_hz;
	p_owner->_resolution_hz = (float)sample_rate_hz / window_size;
	p_owner->_window_size = window_size;
	p_owner->_hop = window_size / 2;
	p_owner->__threshold = PIF_SOUND_TONE_THRESHOLD;
	p_owner->__release = PIF_SOUND_TONE_RELEASE;
	p_owner->__dc_weight = 1.0f / window_size;
	return TRUE;
}

void pifSoundTone_Clear(PifSoundTone *p_owner)
{
#ifdef COLLECT_SIGNAL_SOUND_TONE
	pifSoundTone_ResetCsFlag(p_owner, PIF_CS_INDEX_ALL, SN_CSF_ALL_BIT);
#else
	(void)p_owner;
#endif
}

BOOL pifSoundTone_SetDetect(PifSoundTone *p_owner, float threshold, float release, int32_t min_amplitude)
{
	float peak;

	if (!p_owner || threshold <= 1.0f || release <= 0.0f || release > 1.0f || min_amplitude < 0) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->__threshold = threshold;
	p_owner->__release = release;
	// A tone right on a bin reaches a windowed power of (A * window_size / 4)^2.
	peak = (float)min_amplitude * p_owner->_window_size / 4.0f;
	p_owner->__min_power = peak * peak;
	return TRUE;
}

BOOL pifSoundTone_SetHop(PifSoundTone *p_owner, uint16_t hop)
{
	if (!p_owner || !hop || hop > p_owner->_window_size) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_hop = hop;
	p_owner->__hop_count = 0;
	return TRUE;
}

void pifSoundTone_InitialState(PifSoundTone *p_owner)
{
	PifSensor *p_parent = &p_owner->parent;

	p_parent->_curr_state = p_parent->_init_state;
	pifSdft_Reset(&p_owner->__sdft);
	p_owner->_tone_hz = 0.0f;
	p_owner->_power = 0.0f;
	p_owner->_floor = 0.0f;
	p_owner->_dc = 0.0f;
	p_owner->_analysis_count = 0;
	p_owner->__hop_count = 0;
	p_owner->__window_ready = FALSE;
}

void pifSoundTone_sigSamples(PifSoundTone *p_owner, const int16_t *p_samples, uint16_t count)
{
	float sample;
	uint16_t i;

	if (!p_samples) return;

	for (i = 0; i < count; i++) {
		sample = (float)p_samples[i];
		// One pole on the mean: it takes the bias of an ADC reading out of bin 0 and its skirt.
		p_owner->_dc += (sample - p_owner->_dc) * p_owner->__dc_weight;
		pifSdft_Push(&p_owner->__sdft, sample - p_owner->_dc);

		if (++p_owner->__hop_count >= p_owner->_hop) {
			p_owner->__hop_count = 0;
			p_owner->__window_ready = TRUE;
		}
	}
}

void pifSoundTone_ProcessAcquire(PifSoundTone *p_owner)
{
	PifSdft *p_sdft = &p_owner->__sdft;
	float power, best_power = 0.0f, sum = 0.0f, excluded, y0, y1, y2, denominator, offset, gate;
	uint16_t i, last = p_sdft->_bin_count - 2, best = 0;
	int32_t remaining;
	SWITCH state;

	if (!p_owner->__window_ready) return;
	p_owner->__window_ready = FALSE;

	// A bin means nothing until the window has filled once.
	if (p_sdft->_sample_count < p_owner->_window_size) return;

	// The windowed power exists for the bins 1 to _bin_count - 2.
	for (i = 1; i <= last; i++) {
		power = pifSdft_GetHannPower(p_sdft, i);
		sum += power;
		if (!best || power > best_power) {
			best = i;
			best_power = power;
		}
	}

	y1 = best_power;
	y0 = best > 1 ? pifSdft_GetHannPower(p_sdft, best - 1) : 0.0f;
	y2 = best < last ? pifSdft_GetHannPower(p_sdft, best + 1) : 0.0f;

	// Noise floor: the mean power of the band without the peak and the shoulders it leaks into.
	// A band of a few bins leaves nothing to average, and then min_amplitude is the whole test.
	excluded = y1;
	remaining = (int32_t)last - 1;
	if (best > 1) {
		excluded += y0;
		remaining--;
	}
	if (best < last) {
		excluded += y2;
		remaining--;
	}
	sum -= excluded;
	if (sum < 0.0f) sum = 0.0f;
	p_owner->_floor = remaining > 0 ? sum / (float)remaining : 0.0f;

	// Parabola through the peak and its neighbours, which places it between the bins.
	offset = 0.0f;
	if (best > 1 && best < last) {
		denominator = y0 - 2.0f * y1 + y2;
		if (denominator != 0.0f) offset = 0.5f * (y0 - y2) / denominator;
		if (offset > 0.5f) offset = 0.5f;
		else if (offset < -0.5f) offset = -0.5f;
	}

	p_owner->_tone_hz = ((float)(p_sdft->_start_bin + best) + offset) * p_owner->_resolution_hz;
	p_owner->_power = best_power;
	p_owner->_analysis_count++;

	gate = p_owner->__threshold * p_owner->_floor;
	if (p_owner->parent._curr_state == ON) gate *= p_owner->__release;
	state = best_power > 0.0f && best_power > gate && best_power >= p_owner->__min_power ? ON : OFF;

#ifdef COLLECT_SIGNAL_SOUND_TONE
	pifCollectSignal_PutReal(&p_owner->__cs[SN_CSF_TONE_IDX], p_owner->_tone_hz);
	pifCollectSignal_PutReal(&p_owner->__cs[SN_CSF_POWER_IDX], p_owner->_power);
#endif

	if (pifSensor_ChangeState(&p_owner->parent, state, &p_owner->_tone_hz)) {
#ifdef COLLECT_SIGNAL_SOUND_TONE
		pifCollectSignal_Put(&p_owner->__cs[SN_CSF_STATE_IDX], state);
#endif
	}
}

PifTask* pifSoundTone_AttachTaskAcquire(PifSoundTone *p_owner, PifId id, PifTaskMode mode, uint32_t period, BOOL start)
{
	return pifTaskManager_Add(id, mode, period, _doTaskAcquire, p_owner, start);
}


#ifdef COLLECT_SIGNAL_SOUND_TONE

BOOL pifSoundTone_SetCsFlag(PifSoundTone *p_owner, uint8_t index, PifSoundToneCsFlag flag)
{
	(void)index;
	if (flag & SN_CSF_STATE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SN_CSF_STATE_IDX], "SN", p_owner->parent._id, CSVT_WIRE, 1,
				p_owner->parent._curr_state)) return FALSE;
	}
	if (flag & SN_CSF_TONE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SN_CSF_TONE_IDX], "SNF", p_owner->parent._id, CSVT_REAL, 0,
				0)) return FALSE;
	}
	if (flag & SN_CSF_POWER_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SN_CSF_POWER_IDX], "SNP", p_owner->parent._id, CSVT_REAL, 0,
				0)) return FALSE;
	}
	return TRUE;
}

void pifSoundTone_ResetCsFlag(PifSoundTone *p_owner, uint8_t index, PifSoundToneCsFlag flag)
{
	(void)index;
	if (flag & SN_CSF_STATE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SN_CSF_STATE_IDX]);
	if (flag & SN_CSF_TONE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SN_CSF_TONE_IDX]);
	if (flag & SN_CSF_POWER_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SN_CSF_POWER_IDX]);
}

#endif	// COLLECT_SIGNAL_SOUND_TONE
