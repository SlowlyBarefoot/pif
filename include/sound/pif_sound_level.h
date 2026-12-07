// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_sound_level.h
 * @brief Loudness of a PCM stream turned into an ON/OFF state: a sound detector built on PifSensor.
 *
 * The module takes blocks of PCM samples and gives, once per window of window_size samples, the RMS
 * and the peak of the window with its DC removed. The RMS goes through an attack/release envelope,
 * and the envelope crosses a threshold with hysteresis, which turns the PifSensor ON and OFF and
 * calls its change event. It is what a clap switch, a knock detector or a VOX is made of.
 *
 * It does not capture the samples: the stream is the client's, as it comes out of an I2S, a PDM or
 * an ADC into a DMA buffer, and only the block and its length are handed over. Nothing here is
 * chip specific and no audio is kept, so the memory of an instance is its own fields and nothing more.
 *
 *     ISR or task                           task
 *     ------------------------------        ----------------------------------------------
 *     pifSoundLevel_sigSamples()            pifSoundLevel_ProcessAcquire()
 *       sum, sum of squares, peak             RMS of the window, DC removed
 *       a full window is handed over          envelope, threshold, change event
 *
 * The sample is an int16_t, which an I2S gives as it is and an ADC gives as its reading, biased or
 * not: the DC of each window is removed before the RMS and the peak, so a reading that sits around
 * mid-scale needs no shifting. full_scale is the largest amplitude around that DC, so it is 32767
 * for 16-bit PCM and 2047 for a 12-bit ADC around mid-scale, and it is what pifSoundLevel_ToDb()
 * and _clipped are measured against. A 24-bit sample is shifted down by the client.
 */
#ifndef PIF_SOUND_LEVEL_H
#define PIF_SOUND_LEVEL_H


#include "core/pif_task_manager.h"
#include "sensor/pif_sensor.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_SOUND_LEVEL)
	#define COLLECT_SIGNAL_SOUND_LEVEL	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_SOUND_LEVEL is too
	#include "monitor/pif_collect_signal.h"
#endif


/// Level pifSoundLevel_ToDb() returns for silence, in tenths of a decibel.
#ifndef PIF_SOUND_LEVEL_DB_MIN
#define PIF_SOUND_LEVEL_DB_MIN		(-1200)
#endif

/// full_scale of a new instance: the largest amplitude of 16-bit PCM.
#define PIF_SOUND_LEVEL_FULL_SCALE	32767


struct StPifSoundLevel;
typedef struct StPifSoundLevel PifSoundLevel;


#ifdef COLLECT_SIGNAL_SOUND_LEVEL

/**
 * @brief Signals of a sound level for pifSoundLevel_SetCsFlag() and pifSoundLevel_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifSoundLevelCsFlag
{
    SL_CSF_OFF			= 0,

    SL_CSF_STATE_IDX	= 0,	///< ON/OFF state
    SL_CSF_LEVEL_IDX	= 1,	///< Envelope the threshold sees
    SL_CSF_RMS_IDX		= 2,	///< RMS of each window

	SL_CSF_STATE_BIT	= 1,
	SL_CSF_LEVEL_BIT	= 2,
	SL_CSF_RMS_BIT		= 4,
    SL_CSF_ALL_BIT		= 7,

    SL_CSF_COUNT		= 3
} PifSoundLevelCsFlag;

#endif	// COLLECT_SIGNAL_SOUND_LEVEL

/**
 * @class StPifSoundLevel
 * @brief Loudness of a PCM stream as an ON/OFF state, reported with the envelope as an int32_t*.
 *
 * The state stays as it is until pifSoundLevel_SetThreshold() succeeds and a window has been
 * measured.
 */
struct StPifSoundLevel
{
	/// The parent variable must be at the beginning of this structure.
	PifSensor parent;

	// Read-only Member Variable
	uint32_t _sample_rate_hz;		///< Rate of the samples given to pifSoundLevel_sigSamples()
	uint16_t _window_size;			///< Samples measured as one window
	int32_t _full_scale;			///< Largest amplitude around the DC, default PIF_SOUND_LEVEL_FULL_SCALE
	int32_t _rms;					///< RMS of the last window, its DC removed
	int32_t _peak;					///< Largest distance from the DC in the last window
	int32_t _dc;					///< Mean of the last window
	int32_t _level;					///< Envelope of _rms; what the thresholds see
	BOOL _clipped;					///< The last window reached full scale
	uint16_t _drop_count;			///< Windows finished before the previous one was taken, up to 0xFFFF

	// Private Member Variable
	int64_t __sum;					///< Sum of the window being filled
	uint64_t __sum_sq;				///< Sum of its squares
	int32_t __peak;					///< Its largest distance from __dc_est
	uint16_t __count;				///< Samples in it
	int32_t __dc_est;				///< DC its peak is measured from: the _dc before it

	volatile BOOL __window_ready;	///< A window waits for pifSoundLevel_ProcessAcquire()
	int64_t __ready_sum;
	uint64_t __ready_sum_sq;
	int32_t __ready_peak;

	float __window_ms;				///< Time one window covers
	float __envelope;				///< _level before it is rounded
	float __attack;					///< Weight of a rising RMS, 0 to 1
	float __release;				///< Weight of a falling RMS, 0 to 1
	int32_t __low_threshold;
	int32_t __high_threshold;
	BOOL __threshold_set;
	BOOL __level_set;

#ifdef COLLECT_SIGNAL_SOUND_LEVEL
    PifCollectSignalChannel __cs[SL_CSF_COUNT];
#endif
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets up a sound level. The state starts OFF, the envelope follows the RMS at once, and
 *        no threshold is set: pifSoundLevel_SetThreshold() gives one.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param sample_rate_hz Rate the samples arrive at, above 0. It sets how long a window lasts.
 * @param window_size Samples measured as one window, 2 or more. A window of 10 to 30 ms suits
 *        speech and a clap; a shorter one follows a transient more closely and costs more calls.
 * @return TRUE on success, FALSE with E_INVALID_PARAM on a parameter out of range.
 */
BOOL pifSoundLevel_Init(PifSoundLevel *p_owner, PifId id, uint32_t sample_rate_hz, uint16_t window_size);

/**
 * @brief Removes the collected signals of the instance.
 * @param p_owner Pointer to the owner instance.
 */
void pifSoundLevel_Clear(PifSoundLevel *p_owner);

/**
 * @brief Sets the amplitude that pifSoundLevel_ToDb() calls 0 dB and that _clipped is measured
 *        against: 32767 for 16-bit PCM, 2047 for a 12-bit ADC around mid-scale.
 * @param p_owner Pointer to the owner instance.
 * @param full_scale Largest amplitude around the DC, above 0.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when full_scale is not above 0.
 */
BOOL pifSoundLevel_SetFullScale(PifSoundLevel *p_owner, int32_t full_scale);

/**
 * @brief Sets how fast the envelope follows the RMS: one time constant while it rises and another
 *        while it falls. A short attack catches a clap, a long release holds the state through the
 *        gaps of speech, which is what makes a VOX.
 * @param p_owner Pointer to the owner instance.
 * @param attack_ms Time constant while the RMS rises, or 0 to follow it at once.
 * @param release_ms Time constant while it falls, or 0 to follow it at once.
 * @return TRUE on success, FALSE with E_INVALID_STATE before pifSoundLevel_Init().
 */
BOOL pifSoundLevel_SetEnvelope(PifSoundLevel *p_owner, uint16_t attack_ms, uint16_t release_ms);

/**
 * @brief Sets the hysteresis the envelope crosses: the state turns ON at or above high_threshold
 *        and OFF below low_threshold. Equal thresholds make a single threshold.
 *
 * The thresholds are amplitudes, on the scale of the samples. pifSoundLevel_FromDb() turns a level
 * in decibels below full scale into one, which is how a microphone is usually set.
 * @param p_owner Pointer to the owner instance.
 * @param low_threshold Lower threshold, 0 or more.
 * @param high_threshold Upper threshold, not below low_threshold.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when the thresholds are out of order or negative.
 */
BOOL pifSoundLevel_SetThreshold(PifSoundLevel *p_owner, int32_t low_threshold, int32_t high_threshold);

/**
 * @brief Returns to the OFF state and forgets the window being filled and the envelope, without
 *        calling the change event.
 * @param p_owner Pointer to the owner instance.
 */
void pifSoundLevel_InitialState(PifSoundLevel *p_owner);

/**
 * @brief Takes a block of samples, which may be the half of a DMA buffer that has just filled. It
 *        may be called from an interrupt: it only sums, and the window is measured at the next
 *        pifSoundLevel_ProcessAcquire().
 *
 * A block is not a window: blocks are summed until window_size samples are in, so the size of the
 * DMA buffer and the length of a window are set apart from each other. A window that finishes while
 * the one before it still waits counts in _drop_count and takes its place.
 * @param p_owner Pointer to the owner instance.
 * @param p_samples Samples, each the amplitude around whatever DC the stream carries.
 * @param count Samples in the block.
 */
void pifSoundLevel_sigSamples(PifSoundLevel *p_owner, const int16_t *p_samples, uint16_t count);

/**
 * @brief Measures the window that pifSoundLevel_sigSamples() handed over, if any, moves the
 *        envelope and applies the thresholds to it.
 *
 * pifSoundLevel_AttachTaskAcquire() runs it on a task of the instance's own. Call it at least once
 * per window, so that no window is dropped.
 * @param p_owner Pointer to the owner instance.
 */
void pifSoundLevel_ProcessAcquire(PifSoundLevel *p_owner);

/**
 * @brief Creates a task of the instance's own that calls pifSoundLevel_ProcessAcquire().
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param mode Task operating mode that controls scheduling behavior.
 * @param period Task period value; its unit depends on the selected mode. It should be no longer
 *        than a window.
 * @param start Set to TRUE to start the task immediately.
 * @return Pointer to the created or selected object, or NULL on failure.
 */
PifTask* pifSoundLevel_AttachTaskAcquire(PifSoundLevel *p_owner, PifId id, PifTaskMode mode, uint32_t period, BOOL start);

/**
 * @brief Turns an amplitude into tenths of a decibel below full scale, 20 log10(level / full_scale).
 * @param p_owner Pointer to the owner instance.
 * @param level Amplitude, such as _level or _rms.
 * @return Tenths of a decibel, PIF_SOUND_LEVEL_DB_MIN at the lowest. Full scale is 0.
 */
int16_t pifSoundLevel_ToDb(PifSoundLevel *p_owner, int32_t level);

/**
 * @brief Turns tenths of a decibel below full scale into an amplitude, the inverse of
 *        pifSoundLevel_ToDb(). It is how a threshold is set from a level in decibels.
 * @param p_owner Pointer to the owner instance.
 * @param db Tenths of a decibel, 0 at full scale and negative below it.
 * @return Amplitude, 0 at the lowest.
 */
int32_t pifSoundLevel_FromDb(PifSoundLevel *p_owner, int16_t db);


#ifdef COLLECT_SIGNAL_SOUND_LEVEL

/**
 * @brief Adds the selected signals of the instance to pifCollectSignal as channels.
 * @param p_owner Pointer to the owner instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifSoundLevel_SetCsFlag(PifSoundLevel *p_owner, uint8_t index, PifSoundLevelCsFlag flag);

/**
 * @brief Removes the selected signals of the instance from pifCollectSignal.
 * @param p_owner Pointer to the owner instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifSoundLevel_ResetCsFlag(PifSoundLevel *p_owner, uint8_t index, PifSoundLevelCsFlag flag);

#endif	// COLLECT_SIGNAL_SOUND_LEVEL

#ifdef __cplusplus
}
#endif


#endif  // PIF_SOUND_LEVEL_H
