// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_task_manager.h
 * @brief Cooperative scheduler that runs the tasks, the timer callbacks and the idle callback.
 *
 * Call pifTaskManager_Init() once, add the tasks with pifTaskManager_Add(), and call pifTaskManager_Loop() from
 * the main loop. With PIF_USE_TASK_REALTIME a TM_REALTIME task takes priority, and the other tasks run only when
 * their measured run fits before its next release. Without it the realtime release, the time kept free before it
 * and max_skip are not built, and the tasks, the timer callbacks and the idle callback run as soon as they are due.
 *
 * What that priority is worth depends on the rest of the task set. A run cannot be interrupted once it has
 * started, so the only way to keep the time before a release free is to refuse to start one; and a run whose
 * measured length is at least the realtime period fits in no slack there is, so it is started whatever the time
 * left and the release waits for the whole of it. The priority therefore holds only while every other task,
 * timer callback and idle callback is shorter than the realtime period. One that is not sets the worst case for
 * the realtime task on its own, and no margin, max_skip or period makes any difference to it. The block time is
 * the longest of the last 100 to 200 runs, so a single long run keeps its owner over the period for that many
 * runs after it.
 * Every start let through this way is counted: pifTaskManager_GetRealtimeStatistics() returns the count as
 * lapse_count and pifTaskManager_Print() reports it. A count other than zero says the priority is not holding.
 * What restores it is splitting the task with the longest block time into steps shorter than the realtime
 * period, the way pifSequence and the sensor drivers do; lowering the margin does not.
 * Where the platform can release the work from an interrupt instead, that is the better answer and this one is
 * the fallback for a platform that cannot.
 */
#ifndef PIF_TASK_MANAGER_H
#define PIF_TASK_MANAGER_H


#include "core/pif_task.h"


/**
 * @brief Callback run at the start of every pass of the main loop.
 *
 * Returns TRUE when it did some work. Most passes find nothing to do, and the time of such a call is
 * the main loop waiting rather than load, so only the calls that return TRUE count towards
 * pif_performance._task_load and the timer statistics.
 */
typedef BOOL (*PifEvtTaskTimer)(PifContext *p_context);

/**
 * @struct StPifTaskTimer
 * @brief Callback run at the start of every pass of the main loop, added with pifTaskManager_AddTimer().
 */
typedef struct StPifTaskTimer
{
	// Public Member Variable
#ifdef PIF_USE_TASK_REALTIME
	/// As PifTask::max_skip, for how long this callback may be held back in a row. A timer
	/// callback is meant to run at the start of every loop, so being held back without a bound
	/// would break that contract rather than merely delay it.
	uint16_t max_skip;
#endif

	// Read-only Member Variable
    PifContext *_p_context;		///< Context given to pifTaskManager_AddTimer()
#ifdef PIF_USE_BLOCK_TIME
	PifBlockTime _block_time;	///< longest run of the callback, the delay it can cause
#endif

	// Read-only Event Function
    PifEvtTaskTimer _evt_timer;	///< The callback

#ifdef PIF_USE_TASK_REALTIME
	// Private Member Variable
	uint16_t __skip_count;		///< Runs held back in a row, against max_skip
	uint32_t __skip_time;		///< When the first of them was held back, for the bound of one period
#endif
} PifTaskTimer;

/**
 * @brief Callback run when no task is due, set with pifTaskManager_SetIdle().
 */
typedef void (*PifEvtTaskIdle)(void);

/**
 * @brief Body of an interrupt handler, run by pifTaskManager_sigInterrupt().
 */
typedef void (*PifEvtTaskIsr)(void *p_arg);

#ifdef PIF_USE_ISR_STATISTICS

// The counter that times the interrupts, read inside them. A platform gives a fast one in pif_conf.h,
// all three together: a register read, how two readings make a time in its counts, and how many counts
// make a microsecond. A down counter or one that reloads works as long as no interrupt outlasts its
// period. Without them the 1 us timer of pif_Init() is used, which is coarse and costs a call.
#ifndef PIF_ISR_TICKS
#define PIF_ISR_TICKS()						(pif_act_timer1us ? (*pif_act_timer1us)() : 0UL)
#define PIF_ISR_TICKS_ELAPSED(START, END)	((uint32_t)((END) - (START)))
#define PIF_ISR_TICKS_PER_US				1
#endif

// One call in this many is timed, and every call is counted. A prime keeps the sample from locking
// onto a handler that does more every Nth call, as one with a slower step inside or two alternating
// groups does: with 16 a handler that alternates is only ever timed on one of its two kinds of call.
#ifndef PIF_ISR_SAMPLE
#define PIF_ISR_SAMPLE						17
#endif

#endif

#ifdef PIF_USE_ISR_STATISTICS

/**
 * @struct StPifTaskIsr
 * @brief One interrupt handler, or a group of them sharing it, counted and timed by
 *        pifTaskManager_sigInterrupt() with PIF_USE_ISR_STATISTICS. Added with pifTaskManager_AddIsr().
 *        Every call is counted and a sample of them is timed, so the average and the share are
 *        estimates and the longest call is the longest of the sample. The values are those of the last
 *        CPU load window. An interrupt nested in this one is counted in its time.
 */
typedef struct StPifTaskIsr
{
	// Public Member Variable
	const char *name;			///< Name shown in the statistics

	// Read-only Member Variable
	uint32_t _rate;				///< Calls per second
	uint32_t _average10;		///< Average call in tenths of a microsecond
	uint32_t _max;				///< Longest call of the sample in microseconds
	uint16_t _load10;			///< Share of the window in tenths of a percent

	// Private Member Variable, written by the interrupt
	struct StPifTaskIsr *__p_next;
	uint16_t __sample;			///< One call in this many is timed
	volatile uint16_t __skip;	///< Calls left before the next timed one
	volatile uint32_t __count;	///< Calls in the current window
	volatile uint32_t __sample_count;
	volatile uint32_t __sample_ticks;
	volatile uint32_t __max_ticks;
} PifTaskIsr;

#else

/// Without the statistics a place holder, so that the handlers are declared and given as they are, and
/// pifTaskManager_AddIsr() and pifTaskManager_sigInterrupt() cost nothing.
typedef struct StPifTaskIsr
{
	uint8_t __placeholder;	// not __unused: newlib defines that as an attribute macro
} PifTaskIsr;

#endif

#ifdef PIF_USE_TASK_STATISTICS

/**
 * @struct StPifTaskIdleStatistics
 * @brief The statistics of the idle callback. It runs outside the task ring, so it is not a
 *        PifTask, but it keeps the same measurements over the same moving window so that a report
 *        can put it next to the tasks.
 */
typedef struct StPifTaskIdleStatistics
{
	uint32_t total_execution_time;		///< Sum of the run times since the callback was set (us)
	uint32_t max_execution_time;		///< Longest run since the last reset (us)
	uint32_t average_execution_time;	///< Average run time (us), or PIF_TASK_AVERAGE_NONE until
										///< PIF_TASK_AVERAGE_MIN_COUNT runs are collected
	uint32_t average_delta_time;		///< Average time between the starts of two runs (us), likewise
} PifTaskIdleStatistics;

/**
 * @struct StPifTaskMaxStatistics
 * @brief The worst run and the worst delay over all the tasks, filled in by
 *        pifTaskManager_GetMaxStatistics().
 */
typedef struct StPifTaskMaxStatistics
{
	uint32_t max_execution_time;		///< Longest run of a task since the last reset (us)
	PifId max_execution_id;				///< Its task, 0 for none
	uint32_t max_delay;					///< Longest delay of a task, pifTask_GetMaxDelay() (us)
	PifId max_delay_id;					///< Its task, 0 for none
	uint32_t max_timer_time;			///< Longest run of a timer callback over the moving window of
										///< PifBlockTime (us). Not cleared by pifTaskManager_ResetMaxStatistics(),
										///< the realtime guard keeps using it.
} PifTaskMaxStatistics;

#endif

#ifdef PIF_USE_TASK_REALTIME

/**
 * @struct StPifTaskRealtimeStatistics
 * @brief How well the realtime task was served, filled in by pifTaskManager_GetRealtimeStatistics().
 */
typedef struct StPifTaskRealtimeStatistics
{
	uint32_t max_delay;		///< Longest delay from the release to the dispatch (us)
	uint32_t miss_count;	///< Releases delayed by a period or more
	uint32_t guard;			///< Margin kept free before the release (us), 0 without PIF_USE_BLOCK_TIME
	uint32_t lapse_count;	///< Runs let through without that margin, 0 without PIF_USE_BLOCK_TIME
} PifTaskRealtimeStatistics;

#endif

#ifdef PIF_USE_TASK_STATISTICS_VCD

/// Room a line of pifTaskManager_GetVcdLine() needs, the terminating NUL included.
#define PIF_TASK_VCD_LINE_SIZE		64

/**
 * @struct StPifTaskStatisticsRecord
 * @brief One set of statistics taken together, as the application keeps it. The record only
 *        points at the copies, so the application lays its storage out as it likes and fills this
 *        in when pifTaskManager_GetVcdLine() asks for a record. A pointer left NULL is a value
 *        that was not taken, which the VCD shows as x.
 */
typedef struct StPifTaskStatisticsRecord
{
	uint32_t time;									///< When it was taken, in the unit of the timescale
	uint8_t load;									///< pif_performance._task_load
	uint8_t task_count;								///< Entries in p_task
	const PifTaskStatistics *p_task;				///< From pifTask_GetStatistics(), the same tasks in the same order in every record
#ifdef PIF_USE_TASK_REALTIME
	const PifTaskRealtimeStatistics *p_realtime;	///< From pifTaskManager_GetRealtimeStatistics()
#endif
	const PifTaskIdleStatistics *p_idle;			///< From pifTaskManager_GetIdleStatistics()
} PifTaskStatisticsRecord;

/**
 * @brief Fills in a record of the VCD file.
 * @param index Record, from 0 for the oldest to the count given to pifTaskManager_StartVcd().
 * @param p_record Filled in with the record.
 * @param p_context Given to pifTaskManager_StartVcd().
 * @return FALSE when the record is gone, which ends the file there.
 */
typedef BOOL (*PifTaskVcdGetRecord)(uint16_t index, PifTaskStatisticsRecord *p_record, PifContext *p_context);

/**
 * @struct StPifTaskVcd
 * @brief Where the making of a VCD file stands. The caller owns it, and nothing else is kept, so
 *        a file can be made while another one is.
 */
typedef struct StPifTaskVcd
{
	// Private Member Variable
	PifTaskVcdGetRecord __get_record;
	PifContext *__p_context;
	const char *__p_version;
	const char *__p_timescale;
	uint16_t __count;
	uint16_t __record;
	uint16_t __signal;
	int16_t __scope;
	uint8_t __stage;
	PifTaskStatisticsRecord __first;			///< Gives the tasks the header declares
	PifTaskStatisticsRecord __current;
	PifTaskStatisticsRecord __previous;			///< Only the values that changed from it are written
} PifTaskVcd;

#endif

#ifdef PIF_DEBUG

extern PifActTaskSignal pif_act_task_signal;

#endif


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Allocates the pools of tasks and timer callbacks. Call it once from the port setup of pif_Init().
 * @param max_count Most tasks.
 * @param timer_count Most timer callbacks, 0 for none.
 * @return TRUE on success, FALSE with pif_error set otherwise. E_INVALID_STATE before PST_TIMER.
 */
BOOL pifTaskManager_Init(int max_count, int timer_count);

/**
 * @brief Removes every task and timer callback and frees the pools. Safe before pif_Init() as well.
 */
void pifTaskManager_Clear();

/**
 * @brief Clears what was measured of the realtime task, pif_performance._max_delay and _miss_count,
 *        and with PIF_USE_BLOCK_TIME also the margin the scheduler learned to keep free before the
 *        release, which then starts again from its lower bound. To clear only the figures, as a
 *        periodic report does, use pifTaskManager_GetRealtimeStatistics() with reset.
 */
void pifTaskManager_ResetRealtime();

#ifdef PIF_USE_TASK_REALTIME

/**
 * @brief Copies how well the realtime task was served, for a report or a periodic backup.
 * @param p_stat Filled in with the figures.
 * @param reset TRUE to clear the longest delay, the miss count and the lapse count once they are
 *              copied, so that each backup holds its own interval. The margin is left alone, as
 *              the scheduler keeps using it.
 */
void pifTaskManager_GetRealtimeStatistics(PifTaskRealtimeStatistics *p_stat, BOOL reset);

#endif

#ifdef PIF_USE_BLOCK_TIME

/**
 * @brief Clears the longest run measured for every task and for the timer and idle callbacks.
 *        A single outlier stays in those values forever and keeps delaying the run it belongs
 *        to, so reset it after a one off long run such as an initialization path.
 */
void pifTaskManager_ResetBlockTime();

#endif

/**
 * @brief Adds a task with its loop function.
 * @param id Task ID, or PIF_ID_AUTO.
 * @param mode How the task is released. Only one task can be TM_REALTIME.
 * @param period Period in microseconds for TM_PERIOD and TM_REALTIME. Ignored for TM_EXTERNAL.
 * @param evt_loop Loop of the task.
 * @param p_context Context of the task, kept in _p_context.
 * @param start TRUE to start it now, FALSE to leave it paused until pifTask_Resume().
 * @return The task, or NULL with pif_error set.
 */
PifTask *pifTaskManager_Add(PifId id, PifTaskMode mode, uint32_t period, PifEvtTaskLoop evt_loop, PifContext *p_context, BOOL start);

/**
 * @brief Removes a task.
 * @param p_task Task to remove.
 */
void pifTaskManager_Remove(PifTask *p_task);

/**
 * @brief Gets the number of tasks.
 * @return Number of tasks.
 */
int pifTaskManager_Count();

#if PIF_CORE_COUNT > 1

/**
 * @brief Chooses the core that pifTaskManager_Add() creates into, so that a module's _Init() can place
 *        its task on another core without taking a core argument (docs/specs/pif-multicore.md 4.5).
 *
 * Creation only. Call it around the _Init() calls of the startup, before the loops run; once a loop is
 * running, which core owns a task is settled and must not change (5.4). It affects the calling core only.
 *
 * @param core Core the next tasks belong to, 0 to PIF_CORE_COUNT - 1.
 * @return TRUE on success, FALSE with pif_error set to E_INVALID_PARAM for a core that does not exist.
 */
BOOL pifTaskManager_SetTarget(uint8_t core);

/**
 * @brief The core pifTaskManager_Add() currently creates into on this core.
 * @return Core number, 0 to PIF_CORE_COUNT - 1.
 */
uint8_t pifTaskManager_GetTarget();

/**
 * @brief Reads the load another core last published (docs/specs/pif-multicore.md 6.2).
 *
 * Placing tasks is a decision a person makes, since the design balances nothing by itself, so the
 * numbers that decision rests on have to be visible from wherever the command console is. Each core
 * refreshes its slot as its one second window closes; this takes a consistent copy of one.
 *
 * Compare window_end_us with the reader's own time before trusting the rest: a core that has stopped
 * leaves its last numbers in place, and only the age of the window says so. Take that difference as
 * signed: the reader's own reading is taken before this call, and a window the owner closes in between
 * lands ahead of it, which an unsigned subtraction turns into an age of over 4000 seconds.
 *
 * A core that has not closed its first window yet is refused with E_INVALID_STATE rather than answered
 * with the cleared slot, so an age is never computed from a window that was never measured.
 *
 * @param core Core to read, 0 to PIF_CORE_COUNT - 1.
 * @param p_stat Where the copy goes.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifTaskManager_GetCoreStat(uint8_t core, PifCoreStat *p_stat);

#endif

/**
 * @brief Gets the task whose loop is running.
 * @return The task, or NULL outside a loop.
 */
PifTask *pifTaskManager_CurrentTask();

/**
 * @brief Adds a timer process to the task manager. It runs at the start of every loop, before
 *        any task, and the execution time of the calls that did work counts towards
 *        pif_performance._task_load.
 *        With PIF_USE_BLOCK_TIME a TM_REALTIME task delays a timer whose measured run does not
 *        fit in the time left before its next release.
 * @param evt_timer The timer process callback function.
 * @param p_context Context owned by the caller.
 * @return Pointer to the resulting timer object or data, or NULL if unavailable.
 */
PifTaskTimer *pifTaskManager_AddTimer(PifEvtTaskTimer evt_timer, PifContext *p_context);

#ifdef PIF_USE_ISR_STATISTICS

/**
 * @brief Adds an interrupt handler, or a group of them sharing p_isr, to the statistics. The interrupt
 *        may already run through pifTaskManager_sigInterrupt(): what it counted before is dropped.
 * @param p_isr Statistics of the handler, kept by the caller.
 * @param name Name shown in the statistics.
 * @param sample One call in this many is timed, best a prime. 1 times every call, for an exact
 *        longest call, and 0 takes PIF_ISR_SAMPLE.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifTaskManager_AddIsr(PifTaskIsr *p_isr, const char *name, uint16_t sample);

/**
 * @brief Runs the body of an interrupt handler, counts the call and times one in the sample of p_isr.
 *        Called from the interrupt. The time of the interrupts stays in the run of the task or timer
 *        callback it falls in, as without the statistics. The handler code the driver runs before and
 *        after the body is not timed.
 * @param p_isr Statistics given to pifTaskManager_AddIsr().
 * @param evt_isr Body of the handler.
 * @param p_arg Argument given to evt_isr.
 */
PIF_STATIC_INLINE void pifTaskManager_sigInterrupt(PifTaskIsr *p_isr, PifEvtTaskIsr evt_isr, void *p_arg)
{
	uint32_t start, end, ticks;

	p_isr->__count++;
	if (p_isr->__skip) {
		p_isr->__skip--;
		(*evt_isr)(p_arg);
		return;
	}
	p_isr->__skip = p_isr->__sample - 1;
	start = PIF_ISR_TICKS();
	(*evt_isr)(p_arg);
	end = PIF_ISR_TICKS();
	ticks = PIF_ISR_TICKS_ELAPSED(start, end);
	p_isr->__sample_count++;
	p_isr->__sample_ticks += ticks;
	if (ticks > p_isr->__max_ticks) p_isr->__max_ticks = ticks;
}

#endif

/**
 * @brief Removes a timer process from the task manager.
 * @param p_timer Pointer to the timer object.
 */
void pifTaskManager_RemoveTimer(PifTaskTimer *p_timer);

/**
 * @brief Sets the idle process callback for the task manager. It runs only in a loop where no
 *        task was dispatched, which makes it the place for work to be done with the time left
 *        over. That work is work all the same, so its execution time counts towards
 *        pif_performance._task_load.
 *        With PIF_USE_BLOCK_TIME a TM_REALTIME task delays it when its measured run does not fit
 *        in the time left before the release.
 * @param evt_idle The idle process callback function.
 * @param period_ms The idle period in milliseconds. Zero runs the callback in every idle loop.
 */
void pifTaskManager_SetIdle(PifEvtTaskIdle evt_idle, uint32_t period_ms);

/**
 * @brief Runs one scheduling loop iteration and dispatches eligible tasks in the manager.
 *        A loop callback runs to its end before anything else does: there is no way to give the
 *        CPU up in the middle of one and get it back later. A task that has to wait for something
 *        returns instead, and is released again when the wait is over, either after the delay it
 *        returned or by pifTask_SetTrigger().
 *        With PIF_USE_BLOCK_TIME a TM_REALTIME task delays a task whose measured run does not fit
 *        in the time left before its release, whether the task is due by its period, by the delay
 *        it returned or by pifTask_SetTrigger(). Only pifTask_SetCutinTrigger() is dispatched
 *        regardless.
 *        Returns at once before PST_RUNNING, that is until the setups of pif_Init() are done.
 */
void pifTaskManager_Loop();

/**
 * @brief Calls the callback once for every task in the manager, in ring order.
 * @param callback Callback function invoked for each task entry.
 * @param p_arg Passed to every call of the callback unchanged, so the caller can carry state
 *              such as a running total across the tasks without a static variable.
 */
void pifTaskManager_AllTask(void (*callback)(PifTask *p_task, void *p_arg), void *p_arg);

#ifdef PIF_USE_TASK_STATISTICS

/**
 * @brief Retrieves the statistics of the idle callback set by pifTaskManager_SetIdle().
 * @param p_stat Filled in with the statistics. Left untouched when there is no idle callback.
 * @return FALSE when no idle callback is set, so there is nothing to report.
 */
BOOL pifTaskManager_GetIdleStatistics(PifTaskIdleStatistics *p_stat);

/**
 * @brief Clears the longest run of the idle callback, as pifTask_ResetMaxExecutionTime() does
 *        for a task.
 */
void pifTaskManager_ResetIdleMaxExecutionTime();

/**
 * @brief Finds the worst run and the worst delay over all the tasks, from the maxima they keep.
 * @param p_stat Filled in with the maxima and their tasks.
 * @param p_exclude A task left out, such as the one that reports, which would show itself. NULL for none.
 */
void pifTaskManager_GetMaxStatistics(PifTaskMaxStatistics *p_stat, const PifTask *p_exclude);

/**
 * @brief Clears the maxima of every task with pifTask_ResetMaxStatistics().
 */
void pifTaskManager_ResetMaxStatistics();

#ifdef PIF_TASK_SESSION_MAX
/**
 * @brief Clears the session maxima of every task with pifTask_ResetSessionMax().
 */
void pifTaskManager_ResetSessionMax();
#endif

#endif

#ifdef PIF_USE_TASK_STATISTICS_VCD

/**
 * @brief Starts a VCD file of statistics records the application keeps, such as a periodic backup.
 *        The file has a scope for the system figures (load, realtime and idle) and one for each
 *        task of the first record, named after the task with that ID that runs now. Each record
 *        is one time step, and after the first only the values that changed are written.
 *        The lines are taken with pifTaskManager_GetVcdLine(), so the caller decides where they
 *        go and how fast. The records must stay as they are until the file is done.
 * @param p_owner The making of the file, owned by the caller.
 * @param count Records, 1 or more.
 * @param get_record Fills in a record when its turn comes.
 * @param p_context Passed to get_record unchanged.
 * @param p_version Text of the $version line.
 * @param p_timescale Text of the $timescale line, the unit of PifTaskStatisticsRecord::time, such as "1 s".
 * @return FALSE with pif_error set when there is no first record.
 */
BOOL pifTaskManager_StartVcd(PifTaskVcd *p_owner, uint16_t count, PifTaskVcdGetRecord get_record, PifContext *p_context,
		const char *p_version, const char *p_timescale);

/**
 * @brief Makes the next line of the VCD file, its newline included. The last one is a $comment
 *        that says the file is complete, so a file cut short can be told from a whole one.
 * @param p_owner The making of the file.
 * @param p_line Filled in with the line.
 * @param size Room in p_line, PIF_TASK_VCD_LINE_SIZE or more.
 * @return Length of the line, 0 once the file is done, or with pif_error set when size is too small.
 */
uint16_t pifTaskManager_GetVcdLine(PifTaskVcd *p_owner, char *p_line, uint16_t size);

#endif

#if !defined(PIF_NO_LOG) || defined(PIF_LOG_COMMAND)

/**
 * @brief Logs every task with its mode, period and, with PIF_USE_BLOCK_TIME or PIF_USE_TASK_STATISTICS, its
 *        measurements, then the realtime figures and the load. The whole list in one go: a caller that has a
 *        terminal to answer takes pifTaskManager_PrintEmit() instead.
 */
void pifTaskManager_Print();

#ifdef PIF_LOG_COMMAND

/**
 * @brief Hands that same list to the task of the log, which sends it a line at a time as the transmit buffer
 *        of the terminal makes room (pifLog_SetEmitter()), so that a list of tens of tasks does not have to
 *        fit in the log buffer. The command "task" (pifLog_CmdPrintTask()) is this. Only with
 *        PIF_LOG_COMMAND.
 * @return TRUE on success, FALSE when another output has the terminal, which leaves nothing printed.
 */
BOOL pifTaskManager_PrintEmit();

#endif

#endif	// PIF_NO_LOG

#ifdef __cplusplus
}
#endif

#ifndef PIF_USE_ISR_STATISTICS
/// Without the statistics nothing is added and the body runs as it is, at no cost.
#define pifTaskManager_AddIsr(P_ISR, NAME, SAMPLE)			((void)(P_ISR), (void)(NAME), (void)(SAMPLE), TRUE)
#define pifTaskManager_sigInterrupt(P_ISR, EVT_ISR, P_ARG)	((void)(P_ISR), (*(EVT_ISR))(P_ARG))
#endif


#endif  // PIF_TASK_MANAGER_H
