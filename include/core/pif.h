// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif.h
 * @brief Core of PIF: basic types, error codes, the time base and the platform hooks every module uses.
 *
 * Call pif_Init() with a 1 us timer at startup and pif_sigTimer1ms() every millisecond. The time counters,
 * pif_error and the hooks declared here are shared by all modules.
 */
#ifndef PIF_H
#define PIF_H


#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pif_conf.h"


/**
 * The five hooks of a multicore port, which pif_conf.h gives only on a port brought up on more than one
 * core (docs/specs/pif-multicore.md 4.1). They come as one block on purpose: a port that sets
 * PIF_CORE_COUNT and leaves the rest out stops at compile time instead of quietly running as one core.
 */
#ifndef PIF_CORE_COUNT
	#define PIF_CORE_COUNT		1	///< Cores that run a scheduler of their own
	#define PIF_CORE_ID()		0	///< This core's number, from 0
	#define PIF_MEM_BARRIER()		///< Barrier between publishing to a shared ring and consuming from it
	#define PIF_SHARED				///< Section attribute of the data cores share. Empty where none is needed
	#define PIF_CACHE_LINE		0	///< Cache line in bytes, 0 where the cores have no data cache
#endif

#ifndef PIF_ASSERT
	#define PIF_ASSERT(COND)		///< Optional debug check of the multicore rules. Empty costs nothing.
#endif


#define PIF_VERSION_MAJOR	0	///< Major version of PIF
#define PIF_VERSION_MINOR	1	///< Minor version of PIF
#define PIF_VERSION_PATCH	0	///< Patch version of PIF

#ifndef PIF_WEAK
#define PIF_WEAK __attribute__ ((weak))	///< Marks a function the application may replace. Define it in pif_conf.h for a compiler without __attribute__((weak)).
#endif

// Short accessors are defined in the headers with this so they can be inlined across files.
// static keeps every compiler free of duplicate symbols even when it does not inline.
#ifndef PIF_STATIC_INLINE
	#if defined(__cplusplus) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L)
		#define PIF_STATIC_INLINE	static inline
	#elif defined(__GNUC__)
		#define PIF_STATIC_INLINE	static __inline__
	#elif defined(_MSC_VER) || defined(__CC_ARM) || defined(__ICCARM__)
		#define PIF_STATIC_INLINE	static __inline
	#else
		#define PIF_STATIC_INLINE	static	///< Storage class of the short accessors defined in the headers
	#endif
#endif

#ifndef BOOL
#define BOOL   unsigned char	///< Boolean type, TRUE or FALSE. Define it before pif.h to use another type.
#endif

#ifndef FALSE
#define FALSE   0	///< Boolean false
#endif

#ifndef TRUE
#define TRUE   1	///< Boolean true
#endif

#ifndef SWITCH
#define SWITCH  unsigned char	///< ON or OFF state of a switch or a pin
#endif

#ifndef OFF
#define OFF     0	///< Switch off
#endif

#ifndef ON
#define ON      1	///< Switch on
#endif

#define PIF_PI		3.14159265358979323846f	///< Pi as a float

#define PIF_RAD		(PIF_PI / 180.0f)	///< Radians in one degree

#define PIF_ID_AUTO			0x0000	///< Lets the module take the next free ID of its core (pif_GetId)
#define PIF_ID_USER(N)		(0x0100 + (N))	///< ID number N chosen by the application, apart from the automatic ones

#define PIF_CHECK_ELAPSE_TIME_1MS(START, ELAPSE)	(pif_cumulative_timer1ms - (START) >= (ELAPSE))	///< TRUE when ELAPSE milliseconds have passed since START, a value of pif_cumulative_timer1ms
#define PIF_CHECK_ELAPSE_TIME_1US(START, ELAPSE)	((*pif_act_timer1us)() - (START) >= (ELAPSE))	///< TRUE when ELAPSE microseconds have passed since START, a value of pif_act_timer1us

#define REG_VALUE(V, SM)			((V) << ((SM) >> 8))	///< Shifts V into the place of a register field. SM holds the shift in its high byte and the mask in its low byte.

// Left alone when the host project has already defined them. These evaluate
// their arguments twice, so a host that offers safer ones - Betaflight's
// common/maths.h wraps them in a statement expression with __typeof__ - must
// win wherever both are in scope. PIF only needs them to be defined; it does
// not need them to be its own.
/** @name MIN, MAX and ABS
 *  Left alone when the host project has already defined them. They evaluate their arguments twice.
 *  @{
 */
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))	///< Smaller of a and b
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))	///< Larger of a and b
#endif
#ifndef ABS
#define ABS(x) ((x) > 0 ? (x) : -(x))	///< Absolute value of x
#endif
/** @} */

#define _PIF_CONCAT2(x, y) 		x ## y	///< Helper of PIF_CONCAT2
#define PIF_CONCAT2(x, y) 		_PIF_CONCAT2(x, y)	///< Joins two tokens after expanding them

#define _PIF_CONCAT3(x, y, z) 	x ## y ## z	///< Helper of PIF_CONCAT3
#define PIF_CONCAT3(x, y, z) 	_PIF_CONCAT3(x, y, z)	///< Joins three tokens after expanding them

#define RESET_BIT_FILED(V, M)	(V) = (V) & ~(M)	///< Clears the bits M of V
#define SET_BIT_FILED(V, M, D)	(V) = ((V) & ~(M)) | (D)	///< Replaces the bits M of V with D, which must be in place

/// CRC-8 polynomials for pifCrc8_Add() (MSB first, no reflection).
#define PIF_CRC8_POLY_DVB_S2	0xD5	///< MSPv2, CRSF, GHST: from a table with PIF_USE_CRC8_DVB_S2_TABLE
#define PIF_CRC8_POLY_BA		0xBA	///< CRSF command frames
#define PIF_CRC8_POLY_SMBUS		0x07	///< SMBus PEC, ATM HEC, pifTrace: from a table with PIF_USE_CRC8_SMBUS_TABLE


/**
 * @brief ID of an object or a task, unique in the application.
 *
 * PIF_ID_AUTO lets the module take the next free one.
 */
typedef uint16_t PifId;

/**
 * @brief Context the application hands over, given back to the callbacks it registered.
 *
 * Used only as PifContext*: an incomplete type, so it cannot be declared or dereferenced,
 * and it converts to and from any void* without a cast.
 */
typedef void PifContext;

#ifdef PIF_USE_COMM_TAP
/**
 * @brief Direction of the data a communication module hands to its tap, evt_tap of PifUart and PifCan.
 */
typedef enum EnPifTapDir
{
	TD_RX		= 0,	///< Received and taken by the module
	TD_TX		= 1,	///< Handed to the hardware
	TD_RX_LOST	= 2		///< Received, but the module had no room for it
} PifTapDir;
#endif


/**
 * @brief Error codes. The functions that fail set pif_error to one of them.
 */
typedef enum EnPifError
{
    E_SUCCESS           		= 0x00,	///< No error

	E_INVALID_PARAM     		= 0x01,	///< A parameter is out of range
    E_INVALID_STATE     		= 0x02,	///< The object is not in a state that allows the call
    E_OUT_OF_HEAP       		= 0x03,	///< Memory allocation failed
    E_OVERFLOW_BUFFER			= 0x04,	///< A buffer has no room left
	E_EMPTY_IN_BUFFER			= 0x05,	///< A buffer holds no data
	E_WRONG_DATA				= 0x06,	///< The data is malformed
	E_TIMEOUT					= 0x07,	///< The operation timed out
	E_NOT_SET_EVENT				= 0x08,	///< A required event callback is not set
	E_CANNOT_USE				= 0x09,	///< The function cannot be used in this configuration
	E_TRANSFER_FAILED			= 0x0A,	///< A transfer on a bus failed
	E_NOT_SET_TASK				= 0x0B,	///< A required task is not set
	E_MISMATCH_CRC				= 0x0C,	///< CRC check failed
	E_ACCESS_FAILED				= 0x0D,	///< Access to a device or memory failed
	E_CANNOT_FOUND				= 0x0E,	///< The item was not found
	E_IS_NOT_FORMATED			= 0x0F,	///< The storage is not formatted
	E_RECEIVE_NACK				= 0x10,	///< The device answered with NACK
	E_INVALID_ID				= 0x11,	///< The ID is not valid
	E_ALREADY_ATTACHED			= 0x12,	///< Already attached to something else
	E_WRONG_CORE				= 0x13	///< The call came from a core that does not own the object
} PifError;

/**
 * @brief Level and edge of a sampled signal.
 *
 * Bit 0 is the level, bit 1 tells that it changed.
 */
typedef enum EnPifPulseState
{
    PS_LOW_LEVEL	= 0,	///< Low, no change
    PS_FALLING_EDGE	= 1,	///< Changed to low
    PS_RISING_EDGE	= 2,	///< Changed to high
    PS_HIGH_LEVEL	= 3,	///< High, no change

    PS_LEVEL_MASK	= 1,	///< Bit of the level
    PS_EDGE_MASK	= 2	///< Bit of the edge
} PifPulseState;

/**
 * @brief Stage of PIF, from pif_Init() to pif_Exit(). Each stage includes the ones before it, so compare
 *        with >=.
 */
typedef enum EnPifState
{
    PST_NONE		= 0,	///< Before pif_Init() or after pif_Exit(). Nothing runs.
    PST_TIMER		= 1,	///< The 1 us timer is attached and the setups of pif_Init() run. The time base
    						///< advances and pif_Delay1ms() works, but pifTaskManager_Loop() runs no task.
    PST_RUNNING		= 2		///< The setups succeeded. pifTaskManager_Loop() runs the tasks.
} PifState;

/**
 * @struct StPifDateTime
 * @brief Date and time kept by pif_sigTimer1ms().
 */
typedef struct StPifDateTime
{
    uint8_t year;				///< As of 2000
    uint8_t month;	///< 1 to 12
    uint8_t day;	///< 1 to 31
    uint8_t hour;	///< 0 to 23
    uint8_t minute;	///< 0 to 59
    uint8_t second;	///< 0 to 59
    uint16_t millisecond;	///< 0 to 999
} PifDateTime;
/**
 * @brief Load and timing of the main loop, measured by the task manager.
 */

typedef struct StPifPerformance
{
	// Public Member Variable

	// Read-only Member Variable
	volatile uint32_t _count;	///< Passes of the main loop in the current second
	uint32_t _task_time1us;     ///< Accumulated task time in the current CPU load measurement window.
	uint32_t _max_delay;		///< Longest delay in microseconds from the release to the dispatch
	uint32_t _miss_count;		///< Number of releases that were delayed by more than one period
	uint8_t _task_load;         ///< Ratio of the last measurement window spent in tasks and in the
								///< timer and idle callbacks, as a percentage. Scheduling is not
								///< a task and is excluded, so a saturated system stays a little
								///< under 100%.

	// Private Member Variable
	uint8_t __state;	///< 0 : nomal, 1 : 1 ms, 2 : 1 second, 4: 1 minute
#ifdef PIF_DEBUG
	uint32_t __max_loop_time1us;
#endif
} PifPerformance;

/**
 * @brief Returns a free-running 1 us counter of the platform. It wraps around at 2^32.
 */
typedef uint32_t (*PifActTimer1us)();

/**
 * @brief Sets up the port or the application during pif_Init().
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
typedef BOOL (*PifActSetup)();

/**
 * @brief Reads the state of a GPIO port.
 */
typedef SWITCH (*PifActGpioRead)(uint16_t port);
/**
 * @brief Writes the state of a GPIO port.
 */
typedef void (*PifActGpioWrite)(uint16_t port, SWITCH state);

/**
 * @brief Disables the interrupts of the platform, to begin a section that an interrupt must not enter.
 * @return Interrupt state before the call, such as PRIMASK on Cortex-M or SREG on AVR, for PifActIrqRestore.
 */
typedef uint32_t (*PifActIrqDisable)();
/**
 * @brief Puts the interrupts of the platform back in the state PifActIrqDisable returned, to end the section.
 *        They stay disabled when they already were, so sections may nest and may run inside an interrupt.
 * @param state Value returned by the PifActIrqDisable call that began the section.
 */
typedef void (*PifActIrqRestore)(uint32_t state);

/**
 * @brief State a core keeps to itself (docs/specs/pif-multicore.md 4.2).
 *
 * Only the core it belongs to reads or writes it, so it stays in ordinary, cacheable memory. What another
 * core has to read lives in PifCoreHandshake instead, which is why the two are not one struct: putting them
 * together would force all of this into uncached PIF_SHARED memory on a part with a data cache.
 *
 * Use the macros below rather than the array. With PIF_CORE_COUNT of 1 the index is the constant 0 and folds
 * away, so a single core target pays nothing.
 */
typedef struct StPifCore
{
	PifError error;				///< Error of the last function that failed on this core
	PifId id;					///< Next ID this core gives for PIF_ID_AUTO
	uint32_t timer1us;			///< Time in us at the start of the current task run, from pif_act_timer1us
	PifPerformance performance;	///< Load and timing of this core's main loop
#if PIF_CORE_COUNT > 1
	uint16_t tick1ms;			///< Ticks this core has counted in the current second (3.2)
	uint8_t tick1sec;			///< Seconds this core has counted in the current minute (3.2)
#endif
} PifCore;

extern PifCore pif_core[PIF_CORE_COUNT];	///< State of each core, indexed by PIF_CORE_ID()

/// First ID of core N (docs/specs/pif-multicore.md 4.4). The range names the core that creates an object,
/// not the core that owns it: it is there to keep IDs unique, not to write ownership into them.
#define PIF_CORE_ID_FIRST(N)	((PifId)(1 + (N) * (0x10000 / PIF_CORE_COUNT)))

#define pif_error		(pif_core[PIF_CORE_ID()].error)			///< Error of the last function that failed
#define pif_timer1us	(pif_core[PIF_CORE_ID()].timer1us)		///< Time in us at the start of the current task run
#define pif_performance	(pif_core[PIF_CORE_ID()].performance)	///< Load and timing of the main loop

/**
 * @brief The ID an object is to carry: the one asked for, or the next free one for PIF_ID_AUTO.
 *
 * Every module's _Init() opens with "p_owner->_id = pif_GetId(id);". The counter belongs to the calling core
 * and numbers its own range (PIF_CORE_ID_FIRST), so the read-modify-write needs no atomic even while
 * another core is making objects of its own (docs/specs/pif-multicore.md 4.4).
 *
 * This is a call and not an lvalue macro like the three above, because "pif_id" is a name that ports and
 * structures use for an ID of their own, and a macro of that name would rewrite every one of them.
 *
 * @param id PIF_ID_AUTO, or the ID the caller wants
 * @return The ID to use
 */
PIF_STATIC_INLINE PifId pif_GetId(PifId id)
{
	return id == PIF_ID_AUTO ? pif_core[PIF_CORE_ID()].id++ : id;
}

#if PIF_CORE_COUNT > 1

/**
 * @brief What one core tells the others at startup (docs/specs/pif-multicore.md 4.2, 5.2).
 *
 * A union with a cache line so the slot of one core cannot share a line with the slot of another. The port
 * places the array itself: PIF_SHARED has to land in memory that is uncached or coherent in hardware, and
 * aligned to PIF_CACHE_LINE where there is a cache.
 */
typedef union UnPifCoreHandshake
{
	struct
	{
		volatile PifState state;	///< Whether this core's scheduler is ready to run
		uint8_t core;				///< The number this core believes it has
		uint32_t signature;			///< Signature of the shared contract: pif version and the macros that
									///< change a layout crossing the boundary (2.2)
		uint32_t timer1us;			///< pif_act_timer1us when it last raised READY, to check the time source
									///< (5.2). pifTaskManager_Loop() refreshes it every
									///< PIF_CORE_HEARTBEAT_US, which is what makes the slot a sign of life
	} v;
#if PIF_CACHE_LINE > 0
	uint8_t __line[PIF_CACHE_LINE];
#endif
} PifCoreHandshake;

extern PifCoreHandshake pif_core_hs[PIF_CORE_COUNT];	///< Startup handshake of each core. Place it in PIF_SHARED.

/// Signature every image has to agree on (5.2). Mix in what changes a layout that crosses the boundary.
#define PIF_CORE_SIGNATURE	((uint32_t)((PIF_VERSION_MAJOR << 24) | (PIF_VERSION_MINOR << 16) | \
							 (PIF_VERSION_PATCH << 8) | PIF_CORE_COUNT))

/**
 * @brief What one core tells the others about its load (docs/specs/pif-multicore.md 6.2).
 *
 * A slot, not a ring: what is wanted is the latest value, not every value, so one of these serves
 * any number of readers and the core it belongs to stays its only writer. An odd version means a
 * write is in progress; pifTaskManager_GetCoreStat() does the retry. A version of 0 is a slot
 * pif_CoreBegin() cleared and nothing has published into since, which that same call refuses.
 *
 * window_end_us is there because the one second windows of the cores do not line up. Without it,
 * putting the numbers of two cores side by side would compare the load of different moments. The
 * 1 us source is shared (3.1), so the value compares across cores as it stands.
 */
typedef union UnPifCoreStat
{
	struct
	{
		volatile uint32_t version;	///< Odd while this core is writing, 0 before its first window closed
		uint32_t window_end_us;		///< When these numbers were taken, on the shared 1 us source
		uint32_t guard_lapse;		///< Realtime releases let through without the margin
		uint16_t isr_load10;		///< Interrupt share of the last window, in tenths of a percent
		uint8_t task_load;			///< Task share of the last window, in percent
		uint8_t timer_load;			///< Timer callback share of the last window, in percent
	} v;
#if PIF_CACHE_LINE > 0
	uint8_t __line[PIF_CACHE_LINE];
#endif
} PifCoreStat;

extern PifCoreStat pif_core_stat[PIF_CORE_COUNT];	///< Load of each core. Place it in PIF_SHARED.

/// Version of the time base slot: pif_datetime, pif_timer1ms, pif_timer1sec and pif_cumulative_timer1ms are
/// one value (3.3). Odd while the core that owns the base is writing. Read it through pif_GetDateTime().
extern volatile uint32_t pif_time_version;

#endif	// PIF_CORE_COUNT > 1

/// Stage set by pif_Init() and pif_Exit(). pif_sigTimer1ms() runs from PST_TIMER and pifTaskManager_Loop() from
/// PST_RUNNING, so a timer interrupt or a main loop that starts before the setup is done needs no guard of its own.
extern volatile PifState pif_state;

extern volatile uint16_t pif_timer1ms;	///< Millisecond in the current second, 0 to 999
extern volatile uint32_t pif_timer1sec;	///< Seconds since pif_Init()
extern volatile PifDateTime pif_datetime;	///< Date and time kept by pif_sigTimer1ms(), set with pif_SetDateTime()

extern volatile uint32_t pif_cumulative_timer1ms;	///< Milliseconds since pif_Init(). Wraps around after about 49 days.

extern PifActTimer1us pif_act_timer1us;	///< 1 us timer given to pif_Init()

extern PifActGpioRead pif_act_gpio_read;	///< Optional GPIO read for debugging. Some modules use it with their ID as the port.
extern PifActGpioWrite pif_act_gpio_write;	///< Optional GPIO write for debugging. Some modules toggle their ID as the port to show timing.

/// Optional interrupt disable of the platform. NULL leaves a section unguarded. Set it together with
/// pif_act_irq_restore. Modules call the pair through pif_IrqDisable() and pif_IrqRestore().
extern PifActIrqDisable pif_act_irq_disable;
extern PifActIrqRestore pif_act_irq_restore;	///< Optional interrupt restore of the platform, paired with pif_act_irq_disable.

extern const char* kPifMonth3[12];	///< Three letter English names of the months

extern const char* kPifHexUpperChar;	///< "0123456789ABCDEF"
extern const char* kPifHexLowerChar;	///< "0123456789abcdef"


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Starts PIF with the 1 us timer of the platform, then runs the setups. Call it once at startup, before
 *        any other module.
 *
 * pif_state is PST_TIMER while the setups run: they may wait with pif_Delay1ms() and add tasks, but no task
 * runs before both are done. Then it becomes PST_RUNNING. When a setup fails, pif_Exit() undoes what was set up
 * and pif_error keeps the error of the setup.
 * @param act_timer1us Callback that returns the current 1us tick count.
 * @param act_port_setup Sets up the port: the task manager and the drivers of the platform. Runs first.
 * @param act_app_setup Sets up the application after the port. NULL when there is none.
 * @return TRUE on success. FALSE with E_INVALID_PARAM when act_timer1us or act_port_setup is NULL, or with the
 *         error of the setup that failed.
 */
BOOL pif_Init(PifActTimer1us act_timer1us, PifActSetup act_port_setup, PifActSetup act_app_setup);

/**
 * @brief Ends PIF: sets pif_state to PST_NONE, then removes every task, timer and idle callback from the task
 *        manager.
 *
 * With more than one core it clears only the calling core's scheduler, and before it does, it waits for the
 * other cores to leave their loops (docs/specs/pif-multicore.md 5.3). Freeing while another core is still
 * inside a task would pull the ground from under it. A core that does not stop within
 * PIF_CORE_STOP_TIMEOUT_US leaves pif_error at E_TIMEOUT and the teardown goes on: by then that core has
 * already failed, and hanging here would take the whole system with it.
 */
void pif_Exit();

#if PIF_CORE_COUNT > 1

/**
 * @brief Clears the handshake and load slots and takes the reading the other cores are judged against
 *        (docs/specs/pif-multicore.md 5.2).
 *
 * pif_Init() calls it, before it raises pif_state and so before any other core can answer. A port does not
 * call it: doing so after a core has already written its slot would wipe that answer, and the startup would
 * then wait for a core that has in fact arrived.
 *
 * The load slots of 6.2 go down here for the same reason: shared memory survives a warm reset, and a slot
 * left standing would hand the previous run's figures to the first reader of this one.
 */
void pif_CoreBegin();

/**
 * @brief Tells the other cores that this core's scheduler is set up, writing its number, the
 *        signature of the shared contract and its reading of pif_act_timer1us into its own slot.
 *
 * pifTaskManager_Loop() calls it again every PIF_CORE_HEARTBEAT_US, so neither the port nor the
 * application needs a task for it. The reading is refreshed, which lets pif_CoreCheck() see a time
 * source whose rate differs as well as one whose origin does, and makes the slot a sign of life: a
 * core that has stopped running its loop stops refreshing it.
 */
void pif_CoreReady();

/// How often pifTaskManager_Loop() refreshes this core's slot, in microseconds. Raise it on a core whose
/// loop is tight and whose shared memory is uncached, lower it for a sharper sign of life.
#ifndef PIF_CORE_HEARTBEAT_US
	#define PIF_CORE_HEARTBEAT_US		1000UL
#endif

/**
 * @brief The whole of what a core other than the first does before its loop (docs/specs/pif-multicore.md 5.2):
 *        its own setups, its answer to the startup, and the wait for the startup's verdict.
 *
 * It is pif_Init() for that core, with the launch left to the port because only the chip knows how a core is
 * started. The two setups are the same pair and run on this core: act_port_setup brings up its tick and its
 * scheduler, act_app_setup adds what the application placed here.
 *
 * It waits for pif_Init() to raise pif_state before it touches anything, so it may be called the moment this
 * core starts running. That covers both launch shapes: the first core handing this one an entry point, and
 * every core coming out of reset into an entry point of its own and branching on PIF_CORE_ID().
 *
 * On FALSE this core's scheduler is torn down and its slot lowered, so the first core's pif_Exit() does not
 * wait for a core that is never going to run.
 *
 * @param act_port_setup Sets up the port on this core. Runs first.
 * @param act_app_setup Sets up the application on this core. NULL when there is none.
 * @return TRUE when the startup raised PST_RUNNING, so this core may enter pifTaskManager_Loop(). FALSE when
 *         a setup failed, or when the first core gave up and lowered pif_state instead.
 */
BOOL pif_InitCore(PifActSetup act_port_setup, PifActSetup act_app_setup);

/// How long pif_Exit() waits for the other cores to leave their loops, in microseconds (5.3). Define it in
/// pif_conf.h for a board whose tasks hold on longer than this.
#ifndef PIF_CORE_STOP_TIMEOUT_US
	#define PIF_CORE_STOP_TIMEOUT_US	100000UL
#endif

/**
 * @brief Whether every other core has left its loop and torn its own scheduler down (5.3).
 *
 * pif_Exit() lowers pif_state, and each core sees that on its next pass through
 * pifTaskManager_Loop(), clears its own tasks and timers, and lowers its own slot. Only once this
 * answers TRUE is nothing shared still in use by a task.
 *
 * @return TRUE when every other core has stopped.
 */
BOOL pif_CoreStopped();

/**
 * @brief Checks every other core's slot before the startup raises PST_RUNNING (5.2).
 *
 * It catches a core that never started or that took a number already taken (E_INVALID_STATE,
 * E_INVALID_ID), an image built against a different contract (E_WRONG_DATA), and a 1 us time
 * source that is not shared by every core (E_WRONG_DATA), which chapter 3.1 requires and which
 * nothing else would notice until the merged timestamps of chapter 7 were already wrong.
 *
 * @return TRUE when every other core answered and agreed, FALSE with pif_error set otherwise.
 */
BOOL pif_CoreCheck();

#endif

/**
 * @brief Advances the time base by 1 ms: pif_cumulative_timer1ms, pif_timer1ms, pif_timer1sec and pif_datetime.
 *        Call it every millisecond, from a timer interrupt for example. Does nothing before PST_TIMER.
 */
void pif_sigTimer1ms();

/**
 * @brief Sets pif_datetime, which pif_sigTimer1ms() keeps from then on. millisecond goes to pif_timer1ms, so the
 *        next second starts when it reaches 1000. Guarded by pif_IrqDisable() against pif_sigTimer1ms().
 * @param p_datetime Date and time to set. year counts from 2000, and day must exist in its month.
 * @return TRUE on success. FALSE with E_INVALID_PARAM when p_datetime is NULL or a field is out of range.
 */
BOOL pif_SetDateTime(const PifDateTime* p_datetime);

/// How many times pif_GetDateTime() retries before it gives up on a time core that stopped mid-write.
#ifndef PIF_TIME_READ_TRIES
	#define PIF_TIME_READ_TRIES		8
#endif

/**
 * @brief Reads pif_datetime and pif_timer1ms as one value.
 *
 * Reading the fields one by one can catch a second, or a day, rolling over between two of them and give a
 * time that never was. Interrupts off was enough on one core; it does not stop the tick of another, so with
 * more than one core the time base is published as a slot with a version and this retries until it has a
 * copy nothing was writing (docs/specs/pif-multicore.md 3.3, 5.6).
 *
 * @param p_datetime Where the date and time go.
 * @param p_timer1ms Where the milliseconds of the current second go, or NULL.
 * @return TRUE on success. FALSE with E_INVALID_PARAM for a NULL p_datetime, or E_TIMEOUT when the slot was
 *         being written for PIF_TIME_READ_TRIES reads in a row, which means the core that owns the time base
 *         stopped in the middle of one. Even then the last reading is left in p_datetime, so a caller that
 *         only wants to print a time may ignore the answer.
 */
BOOL pif_GetDateTime(PifDateTime *p_datetime, uint16_t *p_timer1ms);

/**
 * @brief Waits for the requested time with the CPU held. Nothing else runs meanwhile, so the whole
 *        wait is added to the block time of whichever task is executing and delays a TM_REALTIME
 *        release by that much. Keep it to initialization and to waits a device cannot be asked
 *        about; a wait a task can be released from again belongs in the return value of its loop
 *        callback instead.
 * @param delay Delay duration in milliseconds.
 */
void pif_Delay1ms(uint32_t delay);

/**
 * @brief Waits for the requested time with the CPU held, as pif_Delay1ms() does.
 * @param delay Delay duration in microseconds.
 */
void pif_Delay1us(uint32_t delay);

/**
 * @brief Turns a status LED on or off. A weak function that does nothing: the application overrides it to drive
 *        its LEDs.
 * @param num Number of the status LED.
 * @param state TRUE to turn it on, FALSE to turn it off.
 */
void PIF_WEAK pif_ChangeStatusLed(int num, BOOL state);

/**
 * @brief Toggles a status LED. A weak function that does nothing: the application overrides it to drive its
 *        LEDs.
 * @param num Number of the status LED.
 */
void PIF_WEAK pif_ToggleStatusLed(int num);

/**
 * @brief Sets pif_error back to E_SUCCESS.
 */
void pif_ClearError();

/**
 * @brief Begins a section that an interrupt must not enter, with pif_act_irq_disable when it is set.
 * @return Interrupt state to pass to pif_IrqRestore(), or 0 when pif_act_irq_disable is NULL.
 */
PIF_STATIC_INLINE uint32_t pif_IrqDisable()
{
	return pif_act_irq_disable ? (*pif_act_irq_disable)() : 0;
}

/**
 * @brief Ends the section begun by pif_IrqDisable(), with pif_act_irq_restore when it is set.
 * @param state Value returned by the pif_IrqDisable() call that began the section.
 */
PIF_STATIC_INLINE void pif_IrqRestore(uint32_t state)
{
	if (pif_act_irq_restore) (*pif_act_irq_restore)(state);
}

/**
 * @brief Writes value as binary digits. No NUL is added.
 * @param p_buffer Destination, large enough for the digits.
 * @param value Value to write.
 * @param str_cnt Number of low bits to write, or 0 for the digits without leading zeros.
 * @return Number of characters written.
 */
int pif_BinToString(char* p_buffer, uint32_t value, uint16_t str_cnt);

/**
 * @brief Writes value as decimal digits. No NUL is added.
 * @param p_buffer Destination, large enough for the digits.
 * @param value Value to write.
 * @param str_cnt Smallest number of digits, padded with leading zeros, or 0 for no padding.
 * @return Number of characters written.
 */
int pif_DecToString(char* p_buffer, uint32_t value, uint16_t str_cnt);

/**
 * @brief Writes value as hexadecimal digits. No NUL is added.
 * @param p_buffer Destination, large enough for the digits.
 * @param value Value to write.
 * @param str_cnt Smallest number of digits, padded with leading zeros, or 0 for no padding.
 * @param upper TRUE for A to F, FALSE for a to f.
 * @return Number of characters written.
 */
int pif_HexToString(char* p_buffer, uint32_t value, uint16_t str_cnt, BOOL upper);

/**
 * @brief Writes value as a decimal number with a fraction, truncated. No NUL is added.
 * @param p_buffer Destination, large enough for the number.
 * @param value Value to write.
 * @param point Digits after the decimal point, 0 for 6.
 * @return Number of characters written.
 */
int pif_FloatToString(char* p_buffer, double value, uint16_t point);

/**
 * @brief Compares two strings without regard to the case of the ASCII letters, as the POSIX strcasecmp()
 *        does, which not every C library has.
 * @param p_str1 First string.
 * @param p_str2 Second string.
 * @return 0 if they match, otherwise a value whose sign is that of the first difference.
 */
int pif_StrCaseCmp(const char* p_str1, const char* p_str2);

/**
 * @brief Compares at most n characters of two strings without regard to the case of the ASCII letters,
 *        as the POSIX strncasecmp() does.
 * @param p_str1 First string.
 * @param p_str2 Second string.
 * @param n Most characters to compare.
 * @return 0 if they match, otherwise a value whose sign is that of the first difference.
 */
int pif_StrNCaseCmp(const char* p_str1, const char* p_str2, size_t n);

/**
 * @brief Formats a string like vsnprintf with the conversions %d, %u, %x, %X, %b, %f, %s, %c and %%. A width
 *        sets the least characters written, or the digits after the point for %f, and l takes a long. The
 *        width is filled with spaces: in front of a number, behind the text of a %s. A '0' in front of it
 *        ("%02u") fills a %d or a %u with '0' instead, the sign counting as one of the characters, and a
 *        width wider than 32 is then cut; %x and %X fill with '0' either way, and %b takes spaces only.
 *        A number that does not fit in what is left of the buffer is dropped whole. The result always ends
 *        with NUL. %f is written only with PIF_USE_PRINTF_FLOAT; without it %f takes its argument and writes
 *        nothing.
 * @param p_buffer Destination.
 * @param buffer_size Size of p_buffer in bytes, the NUL included. What does not fit is dropped.
 * @param p_data Arguments of the format.
 * @param p_format Format string.
 */
void pif_PrintFormat(char* p_buffer, size_t buffer_size, va_list* p_data, const char* p_format);

/**
 * @brief Formats a string like snprintf, with the conversions of pif_PrintFormat().
 * @param p_buffer Destination.
 * @param buffer_size Size of p_buffer in bytes, the NUL included. What does not fit is dropped.
 * @param p_format Format string, followed by its arguments.
 */
void pif_Printf(char* p_buffer, size_t buffer_size, const char* p_format, ...);

/**
 * @brief Adds one byte to a CRC-7 (polynomial 0x09, as SD cards use it). Start with 0.
 * @param crc CRC so far.
 * @param data Byte to add.
 * @return New CRC.
 */
uint8_t pifCrc7_Add(uint8_t crc, uint8_t data);

/**
 * @brief Turns a CRC-7 into the byte that is sent: the CRC shifted left with the end bit set.
 * @param crc CRC from pifCrc7_Add().
 * @return Byte to send.
 */
uint8_t pifCrc7_Result(uint8_t crc);

/**
 * @brief Calculates the CRC-7 byte of a block, as pifCrc7_Result() gives it.
 * @param p_data Data.
 * @param length Number of bytes.
 * @return Byte to send.
 */
uint8_t pifCrc7(uint8_t* p_data, uint16_t length);

/**
 * @brief Adds one byte to a CRC-16/XMODEM (polynomial 0x1021, MSB first). Start with 0.
 * @param crc CRC so far.
 * @param data Byte to add.
 * @return New CRC.
 */
uint16_t pifCrc16_Add(uint16_t crc, uint8_t data);

/**
 * @brief Calculates the CRC-16/XMODEM of a block, starting from 0.
 * @param p_data Data.
 * @param length Number of bytes.
 * @return CRC.
 */
uint16_t pifCrc16(uint8_t* p_data, uint16_t length);

/**
 * @brief Adds a block of bytes to a CRC-16/CCITT (polynomial 0x1021, MSB first).
 *
 * pifCrc16() is this function started from 0 (CRC-16/XMODEM). Start from 0xFFFF
 * for CRC-16/CCITT-FALSE.
 * @param crc Current CRC accumulator value.
 * @param p_data Pointer to the data buffer used by this operation.
 * @param length Number of bytes to process.
 * @return Updated CRC accumulator value.
 */
uint16_t pifCrc16_Update(uint16_t crc, const uint8_t* p_data, uint16_t length);

#ifdef PIF_USE_CRC8_DVB_S2_TABLE

/**
 * @brief CRC-8 of PIF_CRC8_POLY_DVB_S2 for each byte, with PIF_USE_CRC8_DVB_S2_TABLE: the CRC after a byte is
 *        pif_crc8_dvbs2_table[crc ^ data]. pifCrc8_Add(), pifCrc8_Update() and pifCrc8() use it for that
 *        polynomial, about ten times as fast as bit by bit, and go bit by bit for those without a table.
 */
extern const uint8_t pif_crc8_dvbs2_table[256];

#endif

#ifdef PIF_USE_CRC8_SMBUS_TABLE

/**
 * @brief CRC-8 of PIF_CRC8_POLY_SMBUS for each byte, with PIF_USE_CRC8_SMBUS_TABLE: the CRC after a byte is
 *        pif_crc8_smbus_table[crc ^ data]. pifCrc8_Add(), pifCrc8_Update() and pifCrc8() use it for that
 *        polynomial, about ten times as fast as bit by bit, and go bit by bit for the others.
 */
extern const uint8_t pif_crc8_smbus_table[256];

#endif

/**
 * @brief Adds one byte to a CRC-8 with the given polynomial (MSB first, no reflection, no final XOR).
 * @param crc Current CRC accumulator value.
 * @param data Input byte value used in CRC accumulation.
 * @param poly CRC polynomial without the x^8 term, for example PIF_CRC8_POLY_DVB_S2.
 * @return Updated CRC accumulator value.
 */
uint8_t pifCrc8_Add(uint8_t crc, uint8_t data, uint8_t poly);

/**
 * @brief Adds a block of bytes to a CRC-8 with the given polynomial.
 * @param crc Current CRC accumulator value.
 * @param p_data Pointer to the data buffer used by this operation.
 * @param length Number of bytes to process.
 * @param poly CRC polynomial without the x^8 term, for example PIF_CRC8_POLY_DVB_S2.
 * @return Updated CRC accumulator value.
 */
uint8_t pifCrc8_Update(uint8_t crc, const uint8_t* p_data, uint16_t length, uint8_t poly);

/**
 * @brief Calculates a CRC-8 with the given polynomial over a block of bytes, starting from 0.
 * @param p_data Pointer to the data buffer used by this operation.
 * @param length Number of bytes to process.
 * @param poly CRC polynomial without the x^8 term, for example PIF_CRC8_POLY_DVB_S2.
 * @return CRC of the block.
 */
uint8_t pifCrc8(const uint8_t* p_data, uint16_t length, uint8_t poly);

/**
 * @brief Adds a block of bytes to a CRC-32 (IEEE 802.3: reflected polynomial 0xEDB88320, initial value and
 *        final XOR 0xFFFFFFFF), the CRC of Ethernet, zlib, PNG and ZIP.
 *
 * As with zlib's crc32(), crc is a finished CRC: start with 0 and pass each result on to continue, so
 * pifCrc32_Update(pifCrc32_Update(0, a, n), b, m) is the CRC of a followed by b. It is weak, so a platform
 * with a CRC unit can replace it.
 * @param crc CRC of the bytes before, or 0.
 * @param p_data Pointer to the data buffer used by this operation.
 * @param length Number of bytes to process.
 * @return CRC of everything so far.
 */
uint32_t pifCrc32_Update(uint32_t crc, const uint8_t* p_data, uint32_t length);

/**
 * @brief Calculates the CRC-32 (IEEE 802.3) of a block of bytes.
 * @param p_data Pointer to the data buffer used by this operation.
 * @param length Number of bytes to process.
 * @return CRC of the block.
 */
uint32_t pifCrc32(const uint8_t* p_data, uint32_t length);

/**
 * @brief Adds a block of bytes to an XOR checksum.
 * @param val Current XOR accumulator value.
 * @param p_data Pointer to the data buffer used by this operation.
 * @param length Number of bytes to process.
 * @return Updated XOR accumulator value.
 */
uint8_t pifCheckXor_Update(uint8_t val, const uint8_t* p_data, uint16_t length);

/**
 * @brief Adds the bytes of a block.
 * @param p_data Data.
 * @param length Number of bytes.
 * @return Sum of the bytes.
 */
uint32_t pifCheckSum(uint8_t* p_data, uint16_t length);

/**
 * @brief XORs the bytes of a block.
 * @param p_data Data.
 * @param length Number of bytes.
 * @return XOR of the bytes.
 */
uint8_t pifCheckXor(uint8_t* p_data, uint16_t length);

#ifdef __cplusplus
}
#endif


#endif  // PIF_H
