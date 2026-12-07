// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_sound_tone.h
 * @brief Strongest tone of a PCM stream inside a band, and an ON/OFF state while it stands out:
 *        a tone detector built on PifSensor and PifSdft.
 *
 * The module takes blocks of PCM samples, keeps the sliding DFT (filter/pif_sdft.h) of the bins
 * that cover min_hz to max_hz, and every hop samples reports the strongest of them: its frequency,
 * placed between the bins by parabolic interpolation, and its windowed power. The PifSensor turns
 * ON while that power stands above the mean power of the band and above an amplitude of its own,
 * which is what a tone-coded remote, a whistle switch or an alarm-sound detector is made of.
 *
 * As with sound/pif_sound_level.h, the stream is the client's and nothing here is chip specific.
 * The two take the same blocks and may be fed from the same callback: the level answers how loud,
 * this one answers at which frequency.
 *
 * Cost. The sliding DFT updates every bin on every sample, one complex multiply each, so the work
 * is bin_count multiplies per sample and the band is what to keep narrow. One tone to watch for
 * needs the 3 bins around it; a band of a few hundred hertz at a resolution of 60 Hz needs about
 * 8. A band that covers the whole spectrum is a full FFT per sample and is not what this is for.
 *
 *     ISR or task                           task
 *     ------------------------------        ----------------------------------------------
 *     pifSoundTone_sigSamples()             pifSoundTone_ProcessAcquire()
 *       DC removed, pushed into the DFT       strongest bin, interpolated and compared
 *       a hop is handed over                  change event
 *
 * Resolution and delay both follow window_size: the bins are sample_rate / window_size apart, and
 * the DFT answers for the last window_size samples, so a narrow band costs a long window and a long
 * window answers more slowly.
 */
#ifndef PIF_SOUND_TONE_H
#define PIF_SOUND_TONE_H


#include "core/pif_task_manager.h"
#include "filter/pif_sdft.h"
#include "sensor/pif_sensor.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_SOUND_TONE)
	#define COLLECT_SIGNAL_SOUND_TONE	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_SOUND_TONE is too
	#include "monitor/pif_collect_signal.h"
#endif


/// Damping of the sliding DFT, slightly below 1 so that float rounding does not build up.
#ifndef PIF_SOUND_TONE_DAMPING
#define PIF_SOUND_TONE_DAMPING		0.9999f
#endif

/// Multiple of the mean power of the band a peak must reach, until pifSoundTone_SetDetect().
#define PIF_SOUND_TONE_THRESHOLD	4.0f

/// Part of that multiple a peak falls back to before the state turns OFF, until pifSoundTone_SetDetect().
#define PIF_SOUND_TONE_RELEASE		0.7f


struct StPifSoundTone;
typedef struct StPifSoundTone PifSoundTone;


#ifdef COLLECT_SIGNAL_SOUND_TONE

/**
 * @brief Signals of a tone detector for pifSoundTone_SetCsFlag() and pifSoundTone_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifSoundToneCsFlag
{
    SN_CSF_OFF			= 0,

    SN_CSF_STATE_IDX	= 0,	///< ON/OFF state
    SN_CSF_TONE_IDX		= 1,	///< Frequency of the strongest bin
    SN_CSF_POWER_IDX	= 2,	///< Its power

	SN_CSF_STATE_BIT	= 1,
	SN_CSF_TONE_BIT		= 2,
	SN_CSF_POWER_BIT	= 4,
    SN_CSF_ALL_BIT		= 7,

    SN_CSF_COUNT		= 3
} PifSoundToneCsFlag;

#endif	// COLLECT_SIGNAL_SOUND_TONE

/**
 * @class StPifSoundTone
 * @brief Strongest tone of a band as an ON/OFF state, reported with its frequency as a float*.
 */
struct StPifSoundTone
{
	/// The parent variable must be at the beginning of this structure.
	PifSensor parent;

	// Read-only Member Variable
	float _sample_rate_hz;			///< Rate of the samples given to pifSoundTone_sigSamples()
	float _resolution_hz;			///< Width of one bin, the rate divided by window_size
	float _tone_hz;					///< Frequency of the strongest bin of the last analysis
	float _power;					///< Its windowed power
	float _floor;					///< Mean windowed power of the band, the noise floor
	float _dc;						///< DC removed from the samples
	uint16_t _window_size;			///< Samples the DFT covers
	uint16_t _hop;					///< Samples between analyses
	uint32_t _analysis_count;		///< Analyses done, up to 0xFFFFFFFF

	// Private Member Variable
	PifSdft __sdft;
	float __threshold;				///< Multiple of _floor a peak must reach to turn the state ON
	float __release;				///< Part of it a peak falls back to before the state turns OFF
	float __min_power;				///< Power a peak must reach whatever the floor is
	float __dc_weight;				///< Weight of one sample in the DC estimate
	uint16_t __hop_count;			///< Samples since the last analysis
	volatile BOOL __window_ready;	///< An analysis waits for pifSoundTone_ProcessAcquire()

#ifdef COLLECT_SIGNAL_SOUND_TONE
    PifCollectSignalChannel __cs[SN_CSF_COUNT];
#endif
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets up a tone detector over the bins that cover min_hz to max_hz. The state starts OFF
 *        and the detection starts at PIF_SOUND_TONE_THRESHOLD and PIF_SOUND_TONE_RELEASE with no
 *        amplitude of its own.
 *
 * The bins taken in reach one bin beyond the band on each side, because the windowed power of a bin
 * is formed from the bin and its two neighbours. _resolution_hz tells how far apart they are, and
 * pifSoundTone_BinCount() tells how many there are before the buffer is laid out.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param sample_rate_hz Rate the samples arrive at, above 0.
 * @param window_size Samples the DFT covers, 4 or more. The bins are sample_rate_hz / window_size apart.
 * @param p_samples Buffer of window_size floats, which stays with the instance.
 * @param min_hz Lowest frequency of the band, 0 or more.
 * @param max_hz Highest frequency of the band, not below min_hz and below half the sample rate.
 *        The same frequency as min_hz asks for the one bin it falls in, which is one tone to watch
 *        for and the three bins its windowed power needs.
 * @param p_bins Buffer of pifSoundTone_BinCount() bins, which stays with the instance.
 * @param bin_capacity Bins the buffer holds. The call fails when the band needs more.
 * @return TRUE on success, FALSE with E_INVALID_PARAM on a parameter out of range or a buffer too small.
 */
BOOL pifSoundTone_Init(PifSoundTone *p_owner, PifId id, uint32_t sample_rate_hz, uint16_t window_size,
		float *p_samples, float min_hz, float max_hz, PifSdftBin *p_bins, uint16_t bin_capacity);

/**
 * @brief Tells how many bins a band needs, so that the buffer of pifSoundTone_Init() can be laid
 *        out. It takes the same parameters and reads nothing.
 * @param sample_rate_hz Rate the samples arrive at, above 0.
 * @param window_size Samples the DFT covers, 4 or more.
 * @param min_hz Lowest frequency of the band, 0 or more.
 * @param max_hz Highest frequency of the band, not below min_hz and below half the sample rate.
 * @return Bins needed, 3 at the least, or 0 when the band is out of range.
 */
uint16_t pifSoundTone_BinCount(uint32_t sample_rate_hz, uint16_t window_size, float min_hz, float max_hz);

/**
 * @brief Removes the collected signals of the instance.
 * @param p_owner Pointer to the owner instance.
 */
void pifSoundTone_Clear(PifSoundTone *p_owner);

/**
 * @brief Sets when a peak counts as a tone.
 *
 * The state turns ON while the strongest peak is above threshold times the mean power of the band
 * and at or above min_amplitude, and turns OFF when it falls below threshold * release times that
 * mean. A tone right on a bin of amplitude A reaches a power of (A * window_size / 4)^2, which is
 * what min_amplitude is turned into.
 * @param p_owner Pointer to the owner instance.
 * @param threshold Multiple of the mean power, above 1. Noise alone sits near 1.
 * @param release Part of that multiple the peak falls back to before the state turns OFF, above 0
 *        and at most 1. 1 leaves no hysteresis.
 * @param min_amplitude Amplitude the tone must reach whatever the floor is, on the scale of the
 *        samples, or 0 for none. It is what keeps the noise of a silent room from winning its own band.
 * @return TRUE on success, FALSE with E_INVALID_PARAM on a parameter out of range.
 */
BOOL pifSoundTone_SetDetect(PifSoundTone *p_owner, float threshold, float release, int32_t min_amplitude);

/**
 * @brief Sets how often the bins are searched: every hop samples. The DFT itself is up to date at
 *        every sample, so a shorter hop answers sooner and costs only the search.
 * @param p_owner Pointer to the owner instance.
 * @param hop Samples between analyses, 1 to window_size. The default is half the window.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when hop is out of range.
 */
BOOL pifSoundTone_SetHop(PifSoundTone *p_owner, uint16_t hop);

/**
 * @brief Returns to the OFF state and empties the DFT window, without calling the change event.
 * @param p_owner Pointer to the owner instance.
 */
void pifSoundTone_InitialState(PifSoundTone *p_owner);

/**
 * @brief Takes a block of samples into the DFT, which may be the half of a DMA buffer that has just
 *        filled. The DC is removed as it goes, so a biased ADC reading needs no shifting.
 *
 * The DC is followed by a one-pole over window_size samples, which is a high-pass well below the
 * first bin. It carries a ripple of whatever the signal is doing, so _dc is the bias give or take
 * that, and what the DFT is given is the sample without it.
 *
 * Unlike pifSoundLevel_sigSamples() this one carries the DFT update, bin_count complex multiplies
 * per sample, so it belongs in an interrupt only where that fits in one. Where it does not, hand
 * the blocks to a task and call it there.
 * @param p_owner Pointer to the owner instance.
 * @param p_samples Samples, each the amplitude around whatever DC the stream carries.
 * @param count Samples in the block.
 */
void pifSoundTone_sigSamples(PifSoundTone *p_owner, const int16_t *p_samples, uint16_t count);

/**
 * @brief Searches the bins when a hop has gone by, and turns the state ON or OFF.
 *
 * pifSoundTone_AttachTaskAcquire() runs it on a task of the instance's own. Nothing is reported
 * until the DFT window has filled once.
 * @param p_owner Pointer to the owner instance.
 */
void pifSoundTone_ProcessAcquire(PifSoundTone *p_owner);

/**
 * @brief Creates a task of the instance's own that calls pifSoundTone_ProcessAcquire().
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param mode Task operating mode that controls scheduling behavior.
 * @param period Task period value; its unit depends on the selected mode. It should be no longer
 *        than a hop.
 * @param start Set to TRUE to start the task immediately.
 * @return Pointer to the created or selected object, or NULL on failure.
 */
PifTask* pifSoundTone_AttachTaskAcquire(PifSoundTone *p_owner, PifId id, PifTaskMode mode, uint32_t period, BOOL start);


#ifdef COLLECT_SIGNAL_SOUND_TONE

/**
 * @brief Adds the selected signals of the instance to pifCollectSignal as channels.
 * @param p_owner Pointer to the owner instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifSoundTone_SetCsFlag(PifSoundTone *p_owner, uint8_t index, PifSoundToneCsFlag flag);

/**
 * @brief Removes the selected signals of the instance from pifCollectSignal.
 * @param p_owner Pointer to the owner instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifSoundTone_ResetCsFlag(PifSoundTone *p_owner, uint8_t index, PifSoundToneCsFlag flag);

#endif	// COLLECT_SIGNAL_SOUND_TONE

#ifdef __cplusplus
}
#endif


#endif  // PIF_SOUND_TONE_H
