// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_vs1838b.h
 * @brief VS-1838B infrared remote receiver, decoded as NEC frames.
 *
 * The VS-1838B is a 38 kHz receiver module that demodulates the carrier for you: its output idles high and
 * is pulled low for as long as it sees a burst. All that is left is to measure the low and high times, which
 * is what this module does. TSOP1838, TL1838, HX1838 and the other modules of the same shape behave the same
 * way and need no change here.
 *
 * The platform gives every edge of the output pin with pifVs1838b_sigEdge(), normally from an edge interrupt
 * on both edges, and the decoder runs there: it keeps about a dozen bytes of state and no buffer. A finished
 * frame goes to a small queue, and the task of the module raises the events from the main context, so an
 * event handler may take its time.
 *
 * What is decoded is the NEC frame, which is what the remote of a VS-1838B kit nearly always sends: a 9 ms
 * burst, a 4.5 ms space, 32 bits LSB first, and a last 560 us burst. The 32 bits carry an address and a
 * command, each with its complement; a remote that uses the 16 bits of the address for the address itself
 * (NEC extended) is taken as VSP_NEC_EXT, and the command is checked against its complement either way.
 * Holding a key down sends a repeat frame -- 9 ms burst, 2.25 ms space, 560 us burst -- every 110 ms, which
 * becomes evt_repeated.
 *
 * Another protocol (RC5, Sony SIRC, ...) is reached with PIF_USE_VS1838B_RAW: the widths of a whole frame in
 * microseconds are handed to evt_raw, and the application decodes them. That is also how the codes of an
 * unknown remote are read off in the first place.
 *
 * With PIF_USE_VS1838B_KEY_HOOK the remote is read as a source of keys for a menu, through a keymap of
 * command to character. See pifVs1838b_AttachKeyHook().
 *
 * Usage:
 *
 *     void EXTI_IRQHandler(void)					// Both edges of the pin the module hangs on
 *     {
 *         pifVs1838b_sigEdge(&g_ir, platform_read_ir_pin(), (*pif_act_timer1us)());
 *     }
 *
 *     static void _evtPressed(PifVs1838b *p_owner, PifVs1838bFrame *p_frame)
 *     {
 *         printf("addr %04X cmd %02X\n", p_frame->address, p_frame->command);
 *     }
 *
 *     pifVs1838b_Init(&g_ir, PIF_ID_AUTO, NULL);
 *     g_ir.evt_pressed = _evtPressed;
 *
 * The automatic gain control of the receiver stretches the bursts it reports and shortens the spaces between
 * them, by some tens of microseconds and the more so the brighter the light. The default tolerance of 30%
 * covers that with room to spare; pifVs1838b_SetTolerance() widens it for a receiver in direct sunlight.
 */
#ifndef PIF_VS1838B_H
#define PIF_VS1838B_H


#include "core/pif_task_manager.h"
#ifdef PIF_USE_VS1838B_KEY_HOOK
#include "input/pif_key_hook.h"
#endif
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_VS1838B)
	#define COLLECT_SIGNAL_VS1838B	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_VS1838B is too
	#include "monitor/pif_collect_signal.h"
#endif


#ifndef PIF_VS1838B_CONTROL_PERIOD
	#define PIF_VS1838B_CONTROL_PERIOD		20	///< Period in ms of the task that raises the events
#endif

#ifndef PIF_VS1838B_TOLERANCE
	#define PIF_VS1838B_TOLERANCE			30	///< Default tolerance in percent that a measured width may differ by
#endif

/// Default time in ms without a frame after which the key counts as let go. A remote repeats every 110 ms
/// while a key is held, so it has to be longer than that and short enough to feel immediate.
#ifndef PIF_VS1838B_RELEASE_TIME
	#define PIF_VS1838B_RELEASE_TIME		150
#endif

/// Quiet time in us on the line that ends a frame. Longer than the 4.5 ms space inside a NEC frame and well
/// under the 40 ms of silence that follows one. Only PIF_USE_VS1838B_RAW uses it.
#ifndef PIF_VS1838B_GAP_US
	#define PIF_VS1838B_GAP_US				10000UL
#endif

/// Frames the decoder holds for the task, a power of two of at least 2. Each one takes 8 bytes. Two are
/// enough for a remote that repeats every 110 ms; more only covers a task kept away from the loop for long.
#ifndef PIF_VS1838B_QUEUE_SIZE
	#define PIF_VS1838B_QUEUE_SIZE			4
#endif
#define PIF_VS1838B_QUEUE_MASK				(PIF_VS1838B_QUEUE_SIZE - 1)	///< Mask of an index into the frame queue

#if PIF_VS1838B_QUEUE_SIZE < 2 || (PIF_VS1838B_QUEUE_SIZE & PIF_VS1838B_QUEUE_MASK)
	#error "PIF_VS1838B_QUEUE_SIZE must be a power of two and at least 2"
#endif

#ifdef PIF_USE_VS1838B_KEY_HOOK

#ifndef PIF_VS1838B_DEFAULT_REPEAT_DELAY
	#define PIF_VS1838B_DEFAULT_REPEAT_DELAY	500	///< Time in ms a key is held before it repeats
#endif

#ifndef PIF_VS1838B_DEFAULT_REPEAT_PERIOD
	#define PIF_VS1838B_DEFAULT_REPEAT_PERIOD	150	///< Time in ms between the repeats of a held key
#endif

#endif	// PIF_USE_VS1838B_KEY_HOOK

/** @name NEC timing
 *  Nominal widths in microseconds of the parts of a NEC frame. A measured width counts as one of them when it
 *  is within the tolerance of it. Override them for a remote that keeps to its own timing.
 *  @{
 */
#ifndef PIF_VS1838B_LEADER_MARK_US
	#define PIF_VS1838B_LEADER_MARK_US		9000	///< Burst that opens a frame
#endif
#ifndef PIF_VS1838B_LEADER_SPACE_US
	#define PIF_VS1838B_LEADER_SPACE_US		4500	///< Space after the leader of a data frame
#endif
#ifndef PIF_VS1838B_REPEAT_SPACE_US
	#define PIF_VS1838B_REPEAT_SPACE_US		2250	///< Space after the leader of a repeat frame
#endif
#ifndef PIF_VS1838B_BIT_MARK_US
	#define PIF_VS1838B_BIT_MARK_US			560	///< Burst of every bit, and the one that closes a frame
#endif
#ifndef PIF_VS1838B_ZERO_SPACE_US
	#define PIF_VS1838B_ZERO_SPACE_US		560	///< Space that makes the bit a 0
#endif
#ifndef PIF_VS1838B_ONE_SPACE_US
	#define PIF_VS1838B_ONE_SPACE_US		1690	///< Space that makes the bit a 1
#endif
/** @} */

#define PIF_VS1838B_ADDRESS_ALL				(-1)	///< pifVs1838b_SetAddress(): take the frames of every address


/**
 * @brief Step of the decoder, which the edges move along.
 */
typedef enum EnPifVs1838bState
{
	VSS_IDLE			= 0,	///< Waiting for the burst that opens a frame
	VSS_LEADER_MARK		= 1,	///< In that burst
	VSS_LEADER_SPACE	= 2,	///< In the space after it, which tells a data frame from a repeat
	VSS_DATA_MARK		= 3,	///< In the burst of a bit
	VSS_DATA_SPACE		= 4,	///< In the space of a bit, whose width is the bit
	VSS_REPEAT_MARK		= 5		///< In the burst that closes a repeat frame
} PifVs1838bState;

/**
 * @brief Shape of the frame that was decoded.
 */
typedef enum EnPifVs1838bProtocol
{
	VSP_NONE		= 0,	///< No frame yet
	VSP_NEC			= 1,	///< 8 bit address, sent with its complement
	VSP_NEC_EXT		= 2		///< 16 bit address, which is the NEC frame whose address fails the complement
} PifVs1838bProtocol;

#ifdef COLLECT_SIGNAL_VS1838B

/**
 * @brief Signals of a receiver for pifVs1838b_SetCsFlag() and pifVs1838b_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifVs1838bCsFlag
{
	VS_CSF_OFF			= 0,

	VS_CSF_STATE_IDX	= 0,	///< PifVs1838bState, recorded on every edge
	VS_CSF_CODE_IDX		= 1,	///< The 32 bits of every frame the events are raised for

	VS_CSF_STATE_BIT	= 1,
	VS_CSF_CODE_BIT		= 2,
	VS_CSF_ALL_BIT		= 3,

	VS_CSF_COUNT		= 2
} PifVs1838bCsFlag;

#endif	// COLLECT_SIGNAL_VS1838B


/**
 * @class StPifVs1838bFrame
 * @brief What one frame carried.
 */
typedef struct StPifVs1838bFrame
{
	PifVs1838bProtocol protocol;	///< Shape the 32 bits were read as
	uint16_t address;				///< Address of the remote, 8 bits of it for VSP_NEC
	uint8_t command;				///< Key of the remote
	uint32_t raw;					///< The 32 bits in the order they came, the address first and its low bit leading
} PifVs1838bFrame;

/**
 * @class StPifVs1838bCode
 * @brief One entry of the queue the decoder fills and the task empties.
 */
typedef struct StPifVs1838bCode
{
	uint32_t data;	///< The 32 bits of a data frame, 0 for a repeat frame
	BOOL repeat;	///< The frame was a repeat
} PifVs1838bCode;

#ifdef PIF_USE_VS1838B_KEY_HOOK

/**
 * @class StPifVs1838bKey
 * @brief One entry of the keymap of pifVs1838b_AttachKeyHook(): what key of the remote is what character.
 */
typedef struct StPifVs1838bKey
{
	uint8_t command;	///< Command of the frame
	char ch;			///< Character given to the key hook for it
} PifVs1838bKey;

#endif	// PIF_USE_VS1838B_KEY_HOOK

struct StPifVs1838b;
typedef struct StPifVs1838b PifVs1838b;

/**
 * @brief Reports a key of the remote that went down, which is a frame that follows no frame of the same key.
 */
typedef void (*PifEvtVs1838bPressed)(PifVs1838b *p_owner, PifVs1838bFrame *p_frame);

/**
 * @brief Reports that the key is still down: a repeat frame, or the same frame sent again.
 * @param p_owner The receiver.
 * @param p_frame The frame the key was pressed with, which a repeat frame does not carry again.
 * @param count 1 for the first repeat, then 2, 3 and so on. It stops at 65535.
 */
typedef void (*PifEvtVs1838bRepeated)(PifVs1838b *p_owner, PifVs1838bFrame *p_frame, uint16_t count);

/**
 * @brief Reports that the key was let go, which is _release_time1ms without a frame.
 * @param p_owner The receiver.
 * @param p_frame The frame the key was pressed with.
 * @param count Repeats that were raised for it.
 */
typedef void (*PifEvtVs1838bReleased)(PifVs1838b *p_owner, PifVs1838bFrame *p_frame, uint16_t count);

#ifdef PIF_USE_VS1838B_RAW

/**
 * @brief Hands over the widths of a whole frame, for a protocol this module does not decode.
 * @param p_owner The receiver.
 * @param p_width Widths in microseconds, the first burst first and then space and burst in turn. A width
 *        past 65535 us is given as 65535. The buffer is the one of pifVs1838b_AttachRawBuffer() and is
 *        reused as soon as this returns.
 * @param count Widths in it, which is the size of the buffer when the frame did not fit.
 */
typedef void (*PifEvtVs1838bRaw)(PifVs1838b *p_owner, const uint16_t *p_width, uint8_t count);

#endif	// PIF_USE_VS1838B_RAW


/**
 * @class StPifVs1838b
 * @brief Infrared remote receiver whose edges come from an interrupt and whose events come from a task.
 *
 * pifVs1838b_sigEdge() writes the fields marked volatile and the head of the queue, and the task reads them
 * and moves the tail, so the two need no lock of their own.
 */
struct StPifVs1838b
{
	// Public Event Function
	PifEvtVs1838bPressed evt_pressed;	///< A key of the remote went down. May be NULL.
	PifEvtVs1838bRepeated evt_repeated;	///< The key is still down. May be NULL.
	PifEvtVs1838bReleased evt_released;	///< The key was let go. May be NULL.
#ifdef PIF_USE_VS1838B_RAW
	PifEvtVs1838bRaw evt_raw;			///< A frame of widths, for pifVs1838b_AttachRawBuffer(). May be NULL.
#endif

	// Read-only Member Variable
	PifId _id;					///< Instance ID
	PifTask *_p_task;			///< Task that raises the events
	PifVs1838bFrame _frame;		///< Frame of the key that is down, or of the last one that was
	uint16_t _repeat_count;		///< Repeats raised for it so far
	uint8_t _tolerance;			///< Percent a width may differ by. Default: PIF_VS1838B_TOLERANCE
	uint16_t _release_time1ms;	///< Default: PIF_VS1838B_RELEASE_TIME
	int32_t _address;			///< Address taken, or PIF_VS1838B_ADDRESS_ALL
#ifdef PIF_USE_VS1838B_KEY_HOOK
	uint16_t _repeat_delay1ms;	///< Default: PIF_VS1838B_DEFAULT_REPEAT_DELAY
	uint16_t _repeat_period1ms;	///< Default: PIF_VS1838B_DEFAULT_REPEAT_PERIOD. 0: no repeat
#endif

	// Private Member Variable
	BOOL __pressed;					///< A frame came and the release time has not run out
	uint32_t __frame_time;			///< When the last frame was taken, from pif_cumulative_timer1ms
	volatile uint8_t __tail;		///< Moved by the task, read by the decoder to see whether the queue is full
#ifdef PIF_USE_VS1838B_KEY_HOOK
	PifKeyHook *__p_key_hook;
	PifContext *__p_context;		///< pifVs1838b_AttachKeyHook(): handed back with its events
	const PifVs1838bKey *__p_keymap;
	uint8_t __keymap_count;
	char __held;					///< Character the key that is down maps to, 0 for none
	uint16_t __repeat;				///< Repeats given to the key hook for it
	uint32_t __held_time;			///< When it went down, from pif_cumulative_timer1ms
#endif
#ifdef PIF_USE_VS1838B_RAW
	uint16_t *__p_raw;				///< Buffer of pifVs1838b_AttachRawBuffer(), owned by the caller
	uint8_t __raw_size;
	volatile uint8_t __raw_count;
	volatile BOOL __raw_active;		///< A frame of widths is being recorded
	volatile BOOL __raw_full;		///< The task has the buffer; the decoder records nothing into it
#endif
	// Written by pifVs1838b_sigEdge(), which is normally called from an interrupt.
	volatile PifVs1838bState __state;
	volatile uint32_t __edge_time;	///< time_us of the last edge
	volatile uint32_t __data;		///< Bits of the frame being decoded
	volatile uint8_t __bit;			///< Bits of it that are in
	volatile uint8_t __head;
	volatile PifVs1838bCode __queue[PIF_VS1838B_QUEUE_SIZE];
#ifdef COLLECT_SIGNAL_VS1838B
	PifCollectSignalChannel __cs[VS_CSF_COUNT];
#endif
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets up a receiver and adds its task, so pifTaskManager_Init() must have room for one more task.
 *        The decoder takes edges from then on, and the task raises the events.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param name Name of the task. If NULL, "VS1838B" is used.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifVs1838b_Init(PifVs1838b *p_owner, PifId id, const char *name);

/**
 * @brief Removes the task. The edges given after it are dropped.
 * @param p_owner Pointer to the owner instance.
 */
void pifVs1838b_Clear(PifVs1838b *p_owner);

/**
 * @brief Sets how far a measured width may differ from its nominal value and still count as it.
 * @param p_owner Pointer to the owner instance.
 * @param tolerance Tolerance in percent, 1 to 49. Past 50 the space of a 0 and the one of a 1 would overlap.
 * @return TRUE on success, FALSE with E_INVALID_PARAM otherwise.
 */
BOOL pifVs1838b_SetTolerance(PifVs1838b *p_owner, uint8_t tolerance);

/**
 * @brief Sets how long the receiver waits without a frame before the key counts as let go.
 * @param p_owner Pointer to the owner instance.
 * @param release_time1ms Time in ms, longer than the 110 ms a remote repeats at.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when it is 0.
 */
BOOL pifVs1838b_SetReleaseTime(PifVs1838b *p_owner, uint16_t release_time1ms);

/**
 * @brief Takes only the frames of one remote, which keeps another remote in the room out of the events.
 * @param p_owner Pointer to the owner instance.
 * @param address Address of the remote, or PIF_VS1838B_ADDRESS_ALL for every address. For a VSP_NEC remote
 *        it is the 8 bit address; the complement it is sent with is not part of it.
 * @return TRUE on success, FALSE with E_INVALID_PARAM for an address past 16 bits.
 */
BOOL pifVs1838b_SetAddress(PifVs1838b *p_owner, int32_t address);

/**
 * @brief Gives an edge of the output pin. Call it from the edge interrupt, on both edges.
 *
 * It decodes in the context it is called in and leaves a finished frame in the queue, so it does no more
 * than a dozen comparisons and raises no event of the module.
 * @param p_owner Pointer to the owner instance.
 * @param state Level of the pin after the edge. The receiver idles at ON and pulls the pin to OFF while it
 *        sees a burst, so OFF is a burst and ON is a space.
 * @param time_us Time of the edge on the 1 us clock, from pif_act_timer1us or from a capture register that
 *        counts with it.
 */
void pifVs1838b_sigEdge(PifVs1838b *p_owner, SWITCH state, uint32_t time_us);

#ifdef PIF_USE_VS1838B_RAW

/**
 * @brief Records the widths of every frame into a buffer of the caller and hands them to evt_raw, next to
 *        the decoding that goes on as before.
 *
 * A frame is over when the line has been quiet for PIF_VS1838B_GAP_US, which the task looks for, so evt_raw
 * is raised up to one period of the task after the last edge. A NEC frame takes 67 widths; a buffer shorter
 * than the frame keeps its first widths and count says so.
 * @param p_owner Pointer to the owner instance.
 * @param p_buffer Buffer of the caller, which must stay valid while it is attached, or NULL to stop recording.
 * @param size Widths it holds, 1 to 255.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when a buffer is given with a size of 0.
 */
BOOL pifVs1838b_AttachRawBuffer(PifVs1838b *p_owner, uint16_t *p_buffer, uint8_t size);

#endif	// PIF_USE_VS1838B_RAW

#ifdef PIF_USE_VS1838B_KEY_HOOK

/**
 * @brief Reads the remote as a source of keys: a command becomes a character, and holding the key repeats.
 *
 * A remote knows that the key it sent is command 0x18, not that 0x18 is 'U' on this product, so it is given
 * the keymap for that. A command that is in no entry raises nothing on the hook.
 *
 * The repeat on the hook is this module's own, on the task and at the times of pifVs1838b_SetRepeatTime(),
 * so a menu repeats at the rate it was built for rather than at the 110 ms of the remote. evt_pressed and
 * evt_repeated of the receiver are left alone and still raised, so a product may read the frames in one place
 * and drive a menu from another.
 *
 * @param p_owner Pointer to the owner instance.
 * @param p_key_hook The hook of whatever reads the keys, or NULL to stop reading the remote that way.
 * @param p_context Handed back with every event of the hook.
 * @param p_keymap Commands and their characters, which must stay valid while it is attached.
 * @param count Entries of the keymap.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when a hook is given without a keymap.
 */
BOOL pifVs1838b_AttachKeyHook(PifVs1838b *p_owner, PifKeyHook *p_key_hook, PifContext *p_context,
		const PifVs1838bKey *p_keymap, uint8_t count);

/**
 * @brief Sets when a held key repeats on the key hook: the first repeat after the delay, the rest a period
 *        apart. A repeat is raised once a run of the task at most.
 * @param p_owner Pointer to the owner instance.
 * @param delay1ms Time in ms the key is held before the first repeat.
 * @param period1ms Time in ms between the repeats, or 0 for no repeat at all.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when the delay is 0.
 */
BOOL pifVs1838b_SetRepeatTime(PifVs1838b *p_owner, uint16_t delay1ms, uint16_t period1ms);

#endif	// PIF_USE_VS1838B_KEY_HOOK

#ifdef COLLECT_SIGNAL_VS1838B

/**
 * @brief Adds the selected signals of the receiver to pifCollectSignal as channels.
 * @param p_owner Pointer to the receiver instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifVs1838b_SetCsFlag(PifVs1838b *p_owner, uint8_t index, PifVs1838bCsFlag flag);

/**
 * @brief Removes the selected signals of the receiver from pifCollectSignal.
 * @param p_owner Pointer to the receiver instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifVs1838b_ResetCsFlag(PifVs1838b *p_owner, uint8_t index, PifVs1838bCsFlag flag);

#endif	// COLLECT_SIGNAL_VS1838B

#ifdef __cplusplus
}
#endif


#endif  // PIF_VS1838B_H
