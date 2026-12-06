// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_quad_encoder.h
 * @brief Quadrature encoder input with position, direction and speed.
 *
 * Quadrature encoder input.
 *
 * pifQuadEncoder_sigState takes the levels of phase A and B on every edge of either phase, from the edge
 * interrupts or from a poll that is fast enough to see every edge. It decodes each quarter step (X4) with
 * its direction and counts a change of both phases at once, which means a missed edge, as an error.
 *
 *   - The position counts in X1, X2 or X4 and can be set at any time.
 *   - The speed comes from the times of the last steps in the same direction, so it stays accurate at low
 *     speed. Once the next step is later than the measured step period, the speed falls with the time
 *     since the last step, and after the timeout it reads as stopped.
 *
 * Phase A leading phase B counts up. pifQuadEncoder_SetReverse turns the direction around.
 */
#ifndef PIF_QUAD_ENCODER_H
#define PIF_QUAD_ENCODER_H


#include "core/pif.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_QUAD_ENCODER)
	#define COLLECT_SIGNAL_QUAD_ENCODER		///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_QUAD_ENCODER is too
	#include "monitor/pif_collect_signal.h"
#endif


/// Quarter steps whose times are kept for the speed. A power of two, at least 2. The speed averages over a
/// whole number of encoder cycles (4 quarter steps) once 5 steps are kept.
#ifndef PIF_QUAD_ENCODER_DATA_SIZE
	#define PIF_QUAD_ENCODER_DATA_SIZE		8
#endif
#define PIF_QUAD_ENCODER_DATA_MASK			(PIF_QUAD_ENCODER_DATA_SIZE - 1)	///< Mask of an index into the step times

#if PIF_QUAD_ENCODER_DATA_SIZE < 2 || (PIF_QUAD_ENCODER_DATA_SIZE & PIF_QUAD_ENCODER_DATA_MASK)
	#error "PIF_QUAD_ENCODER_DATA_SIZE must be a power of two and at least 2"
#endif

/// Bits of the state given to pifQuadEncoder_sigState.
#define QUAD_ENCODER_PHASE_A				2
#define QUAD_ENCODER_PHASE_B				1	///< Phase B bit


/**
 * @enum EnPifQuadEncoderResolution
 * @brief Counts per encoder cycle that the position and the speed use.
 */
typedef enum EnPifQuadEncoderResolution
{
	QUAD_ENCODER_RES_X1		= 0,	///< 1 count per cycle
	QUAD_ENCODER_RES_X2		= 1,	///< 2 counts per cycle
	QUAD_ENCODER_RES_X4		= 2		///< 4 counts per cycle, every edge
} PifQuadEncoderResolution;

/**
 * @enum EnPifQuadEncoderResult
 * @brief Tells why pifQuadEncoder_ReadSpeed has or has not a value.
 */
typedef enum EnPifQuadEncoderResult
{
	QUAD_ENCODER_R_OK		= 0,	///< The value is valid
	QUAD_ENCODER_R_NO_DATA	= 1,	///< Not enough steps in one direction came yet
	QUAD_ENCODER_R_TIMEOUT	= 2		///< No step came within the timeout
} PifQuadEncoderResult;

#ifdef COLLECT_SIGNAL_QUAD_ENCODER

/**
 * @brief Signals of an encoder for pifQuadEncoder_SetCsFlag() and pifQuadEncoder_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifQuadEncoderCsFlag
{
	QUAD_ENCODER_CSF_OFF			= 0,

	QUAD_ENCODER_CSF_STATE_IDX		= 0,	///< Phase A and B
	QUAD_ENCODER_CSF_POSITION_IDX	= 1,	///< Position

	QUAD_ENCODER_CSF_STATE_BIT		= 1,
	QUAD_ENCODER_CSF_POSITION_BIT	= 2,
	QUAD_ENCODER_CSF_ALL_BIT		= 3,

	QUAD_ENCODER_CSF_COUNT			= 2
} PifQuadEncoderCsFlag;

#endif	// COLLECT_SIGNAL_QUAD_ENCODER


/**
 * @brief Called from pifQuadEncoder_sigState whenever the position changes.
 * @param direction 1 or -1.
 * @param p_context User context pointer given to pifQuadEncoder_AttachEvtStep.
 */
typedef void (*PifEvtQuadEncoderStep)(int8_t direction, PifContext *p_context);


struct StPifQuadEncoder;
typedef struct StPifQuadEncoder PifQuadEncoder;

/**
 * @struct StPifQuadEncoder
 * @brief Quadrature encoder.
 */
struct StPifQuadEncoder
{
	// Read-only Member Variable
	PifId _id;								///< Instance ID
	PifQuadEncoderResolution _resolution;		///< Counts per quarter step: X1, X2 or X4

	// Private Member Variable
	/// Written by pifQuadEncoder_sigState, usually from an interrupt. __seq changes after every call so that
	/// a reader can tell that a step came while it copied them.
	volatile int32_t __raw;					///< Quarter steps
	volatile uint32_t __time[PIF_QUAD_ENCODER_DATA_SIZE];	///< Times of the last steps in __direction
	volatile uint32_t __error_count;
	volatile uint8_t __ptr;					///< Next slot of __time
	volatile uint8_t __count;				///< Times kept, up to PIF_QUAD_ENCODER_DATA_SIZE
	volatile uint8_t __seq;
	volatile uint8_t __state;
	volatile BOOL __has_state;
	volatile int8_t __direction;			///< 1, -1 or 0 before the first step
	BOOL __reverse;
	int32_t __offset;						///< Added to the counts of __raw to give the position
	uint32_t __timeout;
	PifContext *__p_context;

#ifdef COLLECT_SIGNAL_QUAD_ENCODER
	PifCollectSignalChannel __cs[QUAD_ENCODER_CSF_COUNT];
#endif

	// Private Event Function
	PifEvtQuadEncoderStep __evt_step;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initializes the encoder instance with the position at 0.
 * @param p_owner Pointer to the target object instance.
 * @param id Object identifier, or PIF_ID_AUTO.
 * @param resolution Counts per encoder cycle.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifQuadEncoder_Init(PifQuadEncoder *p_owner, PifId id, PifQuadEncoderResolution resolution);

/**
 * @brief Releases the resources of the instance.
 * @param p_owner Pointer to the target object instance.
 */
void pifQuadEncoder_Clear(PifQuadEncoder *p_owner);

/**
 * @brief Makes phase B leading phase A count up instead.
 * @param p_owner Pointer to the target object instance.
 * @param reverse TRUE to reverse the direction.
 */
void pifQuadEncoder_SetReverse(PifQuadEncoder *p_owner, BOOL reverse);

/**
 * @brief Makes the speed read as stopped once no step has come for timeout_us. The time is taken from
 *        pif_act_timer1us, which must run on the same clock as the time_us given to pifQuadEncoder_sigState.
 * @param p_owner Pointer to the target object instance.
 * @param timeout_us Timeout in microseconds, or 0 to disable it.
 */
void pifQuadEncoder_SetTimeout(PifQuadEncoder *p_owner, uint32_t timeout_us);

/**
 * @brief Sets the current position. Call it from a context that the edge interrupt can preempt.
 * @param p_owner Pointer to the target object instance.
 * @param position New position in counts of the resolution.
 */
void pifQuadEncoder_SetPosition(PifQuadEncoder *p_owner, int32_t position);

/**
 * @brief Returns the position in counts of the resolution.
 *        Call it from a context that the edge interrupt can preempt, such as a task.
 * @param p_owner Pointer to the target object instance.
 * @return Position.
 */
int32_t pifQuadEncoder_GetPosition(PifQuadEncoder *p_owner);

/**
 * @brief Returns the direction of the last step.
 * @param p_owner Pointer to the target object instance.
 * @return 1, -1, or 0 before the first step.
 */
int8_t pifQuadEncoder_GetDirection(PifQuadEncoder *p_owner);

/**
 * @brief Returns how many times both phases changed at once, each of which lost a step.
 * @param p_owner Pointer to the target object instance.
 * @return Error count.
 */
uint32_t pifQuadEncoder_GetErrorCount(PifQuadEncoder *p_owner);

/**
 * @brief Reads the speed and tells why there is none.
 *        Call it from a context that the edge interrupt can preempt, such as a task.
 * @param p_owner Pointer to the target object instance.
 * @param p_speed Receives the speed in counts of the resolution per second, negative when counting down,
 *        or 0 if there is none. May be NULL.
 * @return QUAD_ENCODER_R_OK, or the reason that there is no speed.
 */
PifQuadEncoderResult pifQuadEncoder_ReadSpeed(PifQuadEncoder *p_owner, float *p_speed);

/**
 * @brief Returns the speed as pifQuadEncoder_ReadSpeed does, with 0 when there is none.
 * @param p_owner Pointer to the target object instance.
 * @return Speed in counts of the resolution per second, negative when counting down.
 */
float pifQuadEncoder_GetSpeed(PifQuadEncoder *p_owner);

/**
 * @brief Gives the levels of both phases after an edge of either.
 * @param p_owner Pointer to the target object instance.
 * @param state QUAD_ENCODER_PHASE_A and QUAD_ENCODER_PHASE_B bits of the phases that are high.
 * @param time_us Time of the edge in microseconds.
 * @return TRUE if a step was counted.
 */
BOOL pifQuadEncoder_sigState(PifQuadEncoder *p_owner, uint8_t state, uint32_t time_us);

/**
 * @brief Attaches a callback that pifQuadEncoder_sigState calls whenever the position changes.
 * @param p_owner Pointer to the target object instance.
 * @param evt_step Callback, or NULL to detach it.
 * @param p_context User context pointer passed to the callback.
 */
void pifQuadEncoder_AttachEvtStep(PifQuadEncoder *p_owner, PifEvtQuadEncoderStep evt_step, PifContext *p_context);

#ifdef COLLECT_SIGNAL_QUAD_ENCODER

/**
 * @brief Adds the selected signals of the instance to pifCollectSignal as channels.
 * @param p_owner Pointer to the owner instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifQuadEncoder_SetCsFlag(PifQuadEncoder *p_owner, uint8_t index, PifQuadEncoderCsFlag flag);

/**
 * @brief Removes the selected signals of the instance from pifCollectSignal.
 * @param p_owner Pointer to the owner instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifQuadEncoder_ResetCsFlag(PifQuadEncoder *p_owner, uint8_t index, PifQuadEncoderCsFlag flag);

#endif	// COLLECT_SIGNAL_QUAD_ENCODER

#ifdef __cplusplus
}
#endif


#endif  // PIF_QUAD_ENCODER_H
