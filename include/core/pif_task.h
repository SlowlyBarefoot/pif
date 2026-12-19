// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_task.h
 * @brief Task of the cooperative scheduler, with its modes, triggers and run statistics.
 *
 * Tasks are added and run by pif_task_manager. Each task has a loop function that runs to its end, so tasks
 * share the CPU only between runs.
 */
#ifndef PIF_TASK_H
#define PIF_TASK_H


#include "core/pif.h"


// The VCD file is made of the statistics, so it takes them along.
// PIF_TASK_SESSION_MAX: a second set of maxima of every task, for a summary of a session, apart from the maxima the
// statistics clear every period. Cleared only by pifTaskManager_ResetSessionMax(), which a recorder calls at the
// start of a session. Undefined, there is no second set.
#if defined(PIF_TASK_SESSION_MAX) && !defined(PIF_USE_TASK_STATISTICS)
#define PIF_USE_TASK_STATISTICS
#endif

#if defined(PIF_USE_TASK_STATISTICS_VCD) && !defined(PIF_USE_TASK_STATISTICS)
#define PIF_USE_TASK_STATISTICS
#endif

// Measures the longest run of each task, timer callback and idle callback. The full statistics
// include it.
#if defined(PIF_USE_TASK_STATISTICS) && !defined(PIF_USE_BLOCK_TIME)
#define PIF_USE_BLOCK_TIME
#endif

/// Samples the moving average needs before pifTask_GetAverage*() reports a value.
#define PIF_TASK_AVERAGE_MIN_COUNT		20

/// Returned by pifTask_GetAverage*() while there are not enough samples yet. It is distinct from
/// an average of 0, which a task short enough to measure as 0 microseconds can produce.
#define PIF_TASK_AVERAGE_NONE			0xFFFFFFFFUL


/**
 * @brief How a task is released.
 */
typedef enum EnPifTaskMode
{
	TM_NONE				= 0,	///< Not used

	TM_EXTERNAL			= 0x10,	///< Released only by pifTask_SetTrigger()
	TM_PERIOD			= 0x20,	///< Released every period
	/// Takes priority over every other task at its release. The release comes from the period,
	/// from pifTask_SetTrigger(), or from both, so a period of zero means released by trigger
	/// alone. A non zero period is also the window kept free before the release, which is why a
	/// task released by trigger alone is protected only while a delayed trigger is pending.
	/// The period releases keep to a grid: a late release does not push the ones after it back, so
	/// the task runs period apart on average, and one late by a whole period or more starts the
	/// grid over from then. A TM_PERIOD task counts its next period from when it actually ran.
	/// The priority holds only while every other task is shorter than the period: a run at least that long
	/// is started whatever the time left before the release, and the release waits for all of it. Those
	/// starts are counted as lapses in pifTaskManager_GetRealtimeStatistics().
	/// Only with PIF_USE_TASK_REALTIME. Without it pifTaskManager_Add() refuses it with E_INVALID_PARAM.
	TM_REALTIME			= 0x40
} PifTaskMode;


#ifdef PIF_USE_BLOCK_TIME

/**
 * @struct StPifBlockTime
 * @brief Longest single run, measured over a moving window rather than since boot.
 *        Two buckets take turns holding the maximum, and the one being replaced is cleared, so
 *        a single outlier is forgotten after 100 to 200 runs. Without that a one off long run,
 *        an initialization path or a flash erase, would hold its owner back for good.
 */
typedef struct StPifBlockTime
{
	// Read-only Member Variable
	uint32_t _max;				///< Longest run of the window, the delay this owner can cause

	// Private Member Variable
	uint32_t __bucket[2];
	uint16_t __count;
	uint8_t __index;
} PifBlockTime;

#endif


#ifdef PIF_USE_TASK_STATISTICS

/**
 * @struct StPifTaskStatistics
 * @brief Copy of the statistics of one task, filled in by pifTask_GetStatistics(). It is laid out
 *        for a report or a backup, apart from the members of PifTask, which change as the
 *        measurements do. Times are in microseconds. An average is PIF_TASK_AVERAGE_NONE until
 *        PIF_TASK_AVERAGE_MIN_COUNT samples are collected, and a maximum is the longest since the
 *        last reset of it.
 */
typedef struct StPifTaskStatistics
{
	PifId id;							///< Task ID
	uint8_t mode;						///< PifTaskMode of the task
	BOOL pause;							///< TRUE while paused
	uint32_t period;					///< Default period
	uint32_t total_execution_time;		///< Sum of the run times
	uint32_t max_execution_time;		///< Longest run
	uint32_t average_execution_time;	///< Average run over the last 100 to 200 runs
	uint32_t average_delta_time;		///< Average time between two releases by the default period
	uint32_t max_delay;					///< Longest start past the period
	uint32_t max_trigger_delay;			///< Longest wait of a release by trigger
	uint32_t average_trigger_delay;		///< Average wait of a release by trigger
	uint32_t execution_rate;			///< Runs per second over the last CPU load window
	uint32_t block_time;				///< Longest run over the block time window
} PifTaskStatistics;

#endif

struct StPifTask;
typedef struct StPifTask PifTask;

/**
 * @brief Loop of a task, run each time the task is released.
 *
 * For TM_PERIOD and TM_REALTIME it returns the period in microseconds until the next release, or 0 to keep the
 * default period. For TM_EXTERNAL a non zero value triggers the task again after that many microseconds.
 */
typedef uint32_t (*PifEvtTaskLoop)(PifTask* p_task);
/**
 * @brief Drives a debug pin, TRUE while a task runs. Only with PIF_DEBUG.
 */
typedef void (*PifActTaskSignal)(BOOL state);

/**
 * @brief Finds the task that is due, used by the task manager for each mode.
 */
typedef PifTask* (*PifTaskProcessing)(PifTask* p_owner);


/**
 * @struct StPifTask
 * @brief One task of the scheduler, added with pifTaskManager_Add().
 */
struct StPifTask
{
	// Public Member Variable
	const char* name;	///< Name shown in the task statistics. May be NULL.
#ifdef PIF_USE_TASK_REALTIME
	/// How long a release of this task may be held back because its measured run does not fit
	/// before the next realtime release. After that it is let through and counted as a guard
	/// lapse, which turns an unbounded wait into a stated one.
	/// 0, what a task registered without an opinion gets, waits up to one realtime period: by then
	/// the realtime task has run and left the widest slack there is. Any other value is a count of
	/// passes of the ring while the task is already due, and 1 means never held back.
	/// PIF_TASK_MAX_SKIP, when it is defined, is the count that 0 takes instead.
	uint16_t max_skip;
#endif

	// Read-only Member Variable
	BOOL _pause;					///< Set by pifTask_Pause(), cleared by pifTask_Resume() and pifTask_Restart()
	PifId _id;						///< Task ID
	PifTaskMode _mode;				///< How the task is released
	uint32_t _default_period;		///< Period in microseconds given at the start
	uint32_t _delta_time;			///< Time in microseconds since the previous run
	PifContext *_p_context;				///< Context given to pifTaskManager_Add()
	uint32_t _last_execute_time;		///< Time in microseconds of the start of the last run
#ifdef PIF_USE_TASK_STATISTICS
    uint32_t _total_execution_time;		///< Sum of the run times of this task (us)
    uint32_t _max_execution_time;		///< Longest run of this task (us)
	uint32_t _max_trigger_delay;		///< Longest delay of a release by trigger (us)
	uint32_t _max_delay;				///< Longest start past the period of this task. A release by
										///< a trigger is measured by _max_trigger_delay instead.
	uint32_t _execution_rate;			///< Runs per second over the last CPU load window, by any
										///< release. 0 until the first window closes.
#endif
#ifdef PIF_TASK_SESSION_MAX
	// The same maxima, cleared only by pifTask_ResetSessionMax()
	uint32_t _session_max_execution_time;	///< Longest run (us)
	uint32_t _session_max_delay;			///< Longest start past the period (us)
	uint32_t _session_max_trigger_delay;	///< Longest delay of a release by trigger (us)
#endif
#ifdef PIF_USE_BLOCK_TIME
	PifBlockTime _block_time;			///< longest single run, the delay this task can cause
#endif

	// Private Member Variable
	PifTaskProcessing __processing;
	uint32_t __period;
	BOOL __trigger;
	uint32_t __delay_us;
	uint32_t __current_time;
	uint32_t __pretime;
	uint32_t __trigger_time;
	uint32_t __trigger_delay;
#ifdef PIF_USE_TASK_REALTIME
	uint16_t __skip_count;			///< Releases held back in a row, against max_skip
	uint32_t __skip_time;			///< When the first of them was held back, for the bound of one period
#endif
#ifdef PIF_USE_BLOCK_TIME
	BOOL __ignore_block;
	uint32_t __next_block_time;		///< Length the task declared for its next run, 0 to use _block_time._max
#endif
#ifdef PIF_USE_TASK_STATISTICS
	/// Moving average buckets. The pair holds up to 199 samples, so their sum overflows once the
	/// average sample passes about 21 seconds. A task with a period that long reports a wrong
	/// average delta time.
	uint32_t __total_delta_time[2];
    uint32_t __sum_execution_time[2];
	uint32_t __total_trigger_delay[2];
	uint32_t __window_count;		///< Runs in the current CPU load window, for _execution_rate
	uint16_t __delta_count;			///< Samples in __total_delta_time, which leaves some runs out
	uint16_t __execution_count;
	uint16_t __trigger_count;
	uint8_t __execute_index;
	uint8_t __delta_index;
	uint8_t __trigger_index;
	BOOL __ignore_stats;			///< The current run is left out, see pifTask_IgnoreStatistics()
	BOOL __skip_delay;				///< The next release is not measured: the first after a resume
									///< or a change of the period
#endif

#if PIF_CORE_COUNT > 1
	uint8_t __core;					///< Core that owns this task, filled in by pifTaskManager_Add()
									///< from the creation target (docs/specs/pif-multicore.md 4.5, 8.2)
#endif

	// Private Event Function
	PifEvtTaskLoop __evt_loop;
};

/**
 * @struct StPifTaskTimeout
 * @brief One shot deadline in microseconds, for the timeouts a module used to keep a TT_ONCE timer
 *        for. Any number of them can share one task: each start, and each check that finds the
 *        deadline still ahead, brings the trigger of the task forward to it when it is nearer
 *        than the one pending. The task therefore runs at the nearest deadline and, by checking
 *        every timeout it owns with pifTaskTimeout_IsExpired(), handles what is due and arms the
 *        trigger for the next one.
 *        A timeout without a task is only polled: pifTaskTimeout_IsExpired() is then the whole
 *        mechanism, as it is for a module that has no task of its own.
 *        A stopped timeout leaves the trigger it may have set, because other timeouts can share
 *        it. The task then runs once with nothing due, which is harmless.
 *        A timeout filled with zeros is stopped and has no task.
 */
typedef struct StPifTaskTimeout
{
	// Private Member Variable
	PifTask* __p_task;
	uint32_t __start;
	uint32_t __time;				///< 0 while stopped
} PifTaskTimeout;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Gives a task its ID. Used by the task manager.
 * @param p_owner Pointer to the target object instance.
 * @param id Task ID, or PIF_ID_AUTO.
 */
void pifTask_Init(PifTask* p_owner, PifId id);

/**
 * @brief Checks a mode and a period for a task: TM_PERIOD needs a period, and only one task can be TM_REALTIME.
 * @param p_mode Mode to check.
 * @param period Period in microseconds.
 * @return TRUE when they are valid, FALSE with pif_error set otherwise.
 */
BOOL pifTask_CheckParam(PifTaskMode* p_mode, uint32_t period);

/**
 * @brief Sets configuration or runtime state for the task based on the provided parameters.
 * @param p_owner Pointer to the target object instance.
 * @param mode Mode of the task.
 * @param period Execution period value for scheduling.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifTask_SetParam(PifTask* p_owner, PifTaskMode mode, uint32_t period);

/**
 * @brief Changes the mode and the period of a task.
 * @param p_owner Pointer to the target object instance.
 * @param mode New mode.
 * @param period New period in microseconds.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifTask_ChangeMode(PifTask* p_owner, PifTaskMode mode, uint32_t period);

/**
 * @brief Changes the period of a TM_PERIOD or TM_REALTIME task.
 *        With PIF_USE_TASK_STATISTICS, a new default period starts the average delta time and the
 *        longest delay over, and the release pending at the change is not measured. The execution
 *        time, trigger delay and block time are not touched.
 * @param p_owner Pointer to the target object instance.
 * @param period New period in microseconds.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifTask_ChangePeriod(PifTask* p_owner, uint32_t period);

#if PIF_CORE_COUNT > 1

/**
 * @brief Whether the calling core owns the task (docs/specs/pif-multicore.md 8.2).
 *
 * The calls that change the state of a task check this and refuse with E_WRONG_CORE otherwise, because
 * a task belongs to one core and its scheduler is the only writer of that state (5.4). The right way to
 * release a task of another core is a doorbell, whose interrupt runs on the receiving core, so the
 * pifTask_SetTrigger() it makes is a call by the owner and passes this check (5.5).
 *
 * @param p_owner Pointer to the target object instance.
 * @return TRUE when this core owns it.
 */
BOOL pifTask_IsMine(PifTask *p_owner);

#else
	#define pifTask_IsMine(p_owner)		TRUE
#endif

/**
 * @brief Releases the task once after the delay. When the delay is over the release is due the
 *        way a period is: with PIF_USE_BLOCK_TIME and a TM_REALTIME task it is held back while the
 *        run of the task does not fit before the next realtime release, by the same rule and bound
 *        (max_skip) as a period release. A task that must never wait sets max_skip to 1, and work
 *        that cannot wait at all takes pifTask_SetCutinTrigger().
 *        A trigger still pending is replaced, delay included. Safe to call from an interrupt.
 * @param p_owner Pointer to the target object instance.
 * @param delay Delay in microseconds. 0 releases the task on its next visit.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifTask_SetTrigger(PifTask* p_owner, uint32_t delay);

/**
 * @brief Releases the task at the next loop, ahead of the ring and of the realtime task, and
 *        without asking whether its run fits before the next realtime release. Only one cut in is
 *        held at a time: while one is pending the task gets pifTask_SetTrigger() with no delay
 *        instead, which waits for its turn in the ring and for the realtime slack.
 * @param p_owner Pointer to the target object instance.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifTask_SetCutinTrigger(PifTask *p_owner);

/**
 * @brief Withdraws a release that pifTask_SetTrigger(), pifTask_SetCutinTrigger() or the return
 *        value of a TM_EXTERNAL task asked for and that has not happened yet. A pause does not do
 *        this: a trigger releases a paused task.
 *        Not for interrupt context, where a trigger may be set at the same time.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_CancelTrigger(PifTask *p_owner);

/**
 * @brief Stops the periodic release of the task. A trigger still releases it: pifTask_CancelTrigger()
 *        withdraws one that is pending. A TM_EXTERNAL task has no periodic release, so this has no
 *        effect on it.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_Pause(PifTask *p_owner);

/**
 * @brief Lets the periodic release run again on the grid it had. A task paused for longer than its
 *        period is therefore released on its next visit; pifTask_Restart() counts the period from
 *        now instead. No effect on a TM_EXTERNAL task.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_Resume(PifTask *p_owner);

/**
 * @brief Resumes the task and counts the period from now, so that the first release after it is
 *        one full period later. The period a run returned is dropped for the default one. A pending
 *        trigger is kept.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_Restart(PifTask *p_owner);

/**
 * @brief Divides the runs of a periodic task into a slower step, such as the blink of a display
 *        refreshed by that task. Returns TRUE once every period. After a gap longer than a period,
 *        a paused task for instance, it starts over from now instead of catching up with a burst.
 * @param p_time_us Time the current step began. Set it to (*pif_act_timer1us)() to start.
 * @param period_us Length of a step in microseconds.
 * @return TRUE if a step has elapsed since *p_time_us.
 */
BOOL pifTask_IsSubPeriodElapsed(uint32_t *p_time_us, uint32_t period_us);

#ifdef PIF_USE_TASK_STATISTICS

/**
 * @brief Resets all accumulated statistics for the task, including total execution time,
 *        maximum execution time, maximum trigger delay, maximum block time, delta time
 *        counters, and execution count. Use this to clear historical data when measuring
 *        performance from a new baseline.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_ResetStatistics(PifTask* p_owner);

/**
 * @brief Resets only the maximum execution time statistic for the task to zero,
 *        leaving all other accumulated statistics unchanged.
 *        Use this to start tracking a new peak execution time without discarding
 *        total execution time or delta time history.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_ResetMaxExecutionTime(PifTask* p_owner);

/**
 * @brief Clears the longest run, delay and trigger delay of the task, the maxima that
 *        pifTask_GetStatistics() clears with reset_max, without the copy and the divisions of
 *        the averages it makes. Use it where the maxima are read from the task as they are.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_ResetMaxStatistics(PifTask* p_owner);

#ifdef PIF_TASK_SESSION_MAX
/**
 * @brief Clears the session maxima of the task (PIF_TASK_SESSION_MAX), not the maxima of the statistics.
 */
void pifTask_ResetSessionMax(PifTask* p_owner);
#endif

/**
 * @brief The longer of the two maximum delays of the task: past its period, or after its trigger.
 * @param p_owner Pointer to the target object instance.
 * @return The delay (us).
 */
uint32_t pifTask_GetMaxDelay(const PifTask* p_owner);

/**
 * @brief Copies the statistics of the task, for a report or a periodic backup. Read it from a task,
 *        not from an interrupt: the scheduler updates the values between runs, so a task always
 *        reads a consistent set.
 * @param p_owner Pointer to the target object instance.
 * @param p_stat Filled in with the statistics.
 * @param reset_max TRUE to clear the longest run, delay and trigger delay once they are copied, so
 *                  that each backup holds the maxima of its own interval. The averages, the rate and
 *                  the block time are left alone: the block time is what the scheduler judges the
 *                  task by.
 */
void pifTask_GetStatistics(PifTask* p_owner, PifTaskStatistics* p_stat, BOOL reset_max);

/**
 * @brief Retrieves the average time between the executions of the task. Only releases by the
 *        default period are counted: one by a trigger, one by a period the task returned from its
 *        loop, and the first after a resume or a change of the period, are left out.
 * @param p_owner Pointer to the target object instance.
 * @return Average in microseconds, or PIF_TASK_AVERAGE_NONE until PIF_TASK_AVERAGE_MIN_COUNT
 *         samples are collected. Always PIF_TASK_AVERAGE_NONE for a TM_EXTERNAL task, which
 *         does not keep it.
 */
PIF_STATIC_INLINE uint32_t pifTask_GetAverageDeltaTime(PifTask* p_owner)
{
	if (p_owner->_mode == TM_EXTERNAL) return PIF_TASK_AVERAGE_NONE;
	if (p_owner->__delta_count < PIF_TASK_AVERAGE_MIN_COUNT) return PIF_TASK_AVERAGE_NONE;
	return (p_owner->__total_delta_time[0] + p_owner->__total_delta_time[1]) / p_owner->__delta_count;
}

/**
 * @brief Retrieves the average execution time of the task.
 * @param p_owner Pointer to the target object instance.
 * @return Average in microseconds, or PIF_TASK_AVERAGE_NONE until PIF_TASK_AVERAGE_MIN_COUNT
 *         samples are collected.
 */
PIF_STATIC_INLINE uint32_t pifTask_GetAverageExecuteTime(PifTask* p_owner)
{
	if (p_owner->__execution_count < PIF_TASK_AVERAGE_MIN_COUNT) return PIF_TASK_AVERAGE_NONE;
	return (p_owner->__sum_execution_time[0] + p_owner->__sum_execution_time[1]) / p_owner->__execution_count;
}

/**
 * @brief Retrieves the average delay between a trigger and the execution it caused.
 * @param p_owner Pointer to the target object instance.
 * @return Average in microseconds, or PIF_TASK_AVERAGE_NONE until PIF_TASK_AVERAGE_MIN_COUNT
 *         samples are collected.
 */
PIF_STATIC_INLINE uint32_t pifTask_GetAverageTriggerTime(PifTask* p_owner)
{
	if (p_owner->__trigger_count < PIF_TASK_AVERAGE_MIN_COUNT) return PIF_TASK_AVERAGE_NONE;
	return (p_owner->__total_trigger_delay[0] + p_owner->__total_trigger_delay[1]) / p_owner->__trigger_count;
}

#endif

#ifdef PIF_USE_BLOCK_TIME

/**
 * @brief Clears a block time measurement, both buckets of its moving window.
 * @param p_owner Pointer to the target measurement.
 */
void pifTask_ResetBlockTime(PifBlockTime *p_owner);

/**
 * @brief Adds one run to a block time measurement. The scheduler calls this where the run ends,
 *        which is the return of the task or of the callback.
 * @param p_owner Pointer to the target measurement.
 * @param block_time Length of the run in microseconds.
 */
void pifTask_UpdateBlockTime(PifBlockTime *p_owner, uint32_t block_time);

/**
 * @brief Clears the longest run measured for the task, both buckets of the moving window.
 *        The window forgets an outlier on its own, so this is for starting a measurement from
 *        a known baseline rather than for undoing one long run: pifTask_IgnoreBlockTime()
 *        keeps that run out of the value in the first place.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_ResetMaxBlockTime(PifTask *p_owner);

/**
 * @brief Declares how long the next run of the task will be, for the scheduler to judge against
 *        the time left before the next realtime release. It replaces _block_time._max for that
 *        one run only, and the declaration is consumed when the task is dispatched: a task that
 *        says nothing is judged by its measurement again.
 *        This is for a task whose runs are not interchangeable - a state machine whose states
 *        differ by an order of magnitude, where the longest run seen would keep the short states
 *        out for no reason. Call it at the end of a run, for the run that follows.
 *        0 restores the measured value.
 * @param p_owner Pointer to the target object instance.
 * @param block_time Length of the next run in microseconds.
 */
void pifTask_SetNextBlockTime(PifTask *p_owner, uint32_t block_time);

/**
 * @brief Leaves the current execution out of the block time of the task. Call it from inside the
 *        task when the run is not representative, such as an initialization path or a flash
 *        erase.
 *        The time still counts towards the CPU load, because the CPU was held either way, and
 *        the execution time statistics are unaffected. Only the value the scheduler uses to
 *        decide whether this task fits before a realtime release is left untouched.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_IgnoreBlockTime(PifTask *p_owner);

#endif

/**
 * @brief Leaves the current run out of the statistics: its block time, its run time and the
 *        lateness of the releases of other tasks that fall due before it ends. Call it from inside
 *        the task for a run that is not part of the load being measured, such as a command typed
 *        on a terminal. The time still counts towards the CPU load, because the CPU was held
 *        either way. Without PIF_USE_BLOCK_TIME and PIF_USE_TASK_STATISTICS it does nothing.
 * @param p_owner Pointer to the target object instance.
 */
void pifTask_IgnoreStatistics(PifTask *p_owner);


/**
 * @brief Stops the timeout and binds it to the task released at its expiry.
 * @param p_owner Pointer to the timeout.
 * @param p_task Task to trigger at the deadline, or NULL for a timeout that is only polled.
 */
void pifTaskTimeout_Init(PifTaskTimeout *p_owner, PifTask *p_task);

/**
 * @brief Starts or restarts the timeout from now, and triggers its task for the deadline unless a
 *        nearer trigger is already pending. Not for interrupt context.
 * @param p_owner Pointer to the timeout.
 * @param time_us Time to the deadline in microseconds. 0 is taken as 1, expired at the next check.
 */
void pifTaskTimeout_Start(PifTaskTimeout *p_owner, uint32_t time_us);

/**
 * @brief Stops the timeout. See PifTaskTimeout for the trigger it leaves.
 * @param p_owner Pointer to the timeout.
 */
void pifTaskTimeout_Stop(PifTaskTimeout *p_owner);

/**
 * @brief Tells whether the timeout is started and not yet reported as expired.
 * @param p_owner Pointer to the timeout.
 * @return TRUE while it runs.
 */
BOOL pifTaskTimeout_IsRunning(PifTaskTimeout *p_owner);

/**
 * @brief Checks the timeout and stops it when it has expired, so that each expiry is reported once.
 *        While the deadline is still ahead it triggers the task for it, as pifTaskTimeout_Start()
 *        does, which is what keeps the remaining timeouts of a task armed after the task has run
 *        for the nearest one.
 * @param p_owner Pointer to the timeout.
 * @return TRUE if it was running and has expired.
 */
BOOL pifTaskTimeout_IsExpired(PifTaskTimeout *p_owner);


/**
 * Scheduler state that pif_task.c and pif_task_manager.c both reach, one of each per core
 * (docs/specs/pif-multicore.md 4.3). Private to those two files; an application does not use them.
 * They are declared here rather than extern in each .c so that the two cannot drift apart.
 *
 * The realtime task is now one per core, not one per system, which is what lets each core keep a
 * release grid of its own that no other core's long task can push aside (6.1).
 */
extern PifTask *g_pif_task_cutin[PIF_CORE_COUNT];
#define g_task_cutin	(g_pif_task_cutin[PIF_CORE_ID()])

#ifdef PIF_USE_TASK_REALTIME
	extern PifTask *g_pif_realtime_task[PIF_CORE_COUNT];
	extern uint32_t g_pif_realtime_late[PIF_CORE_COUNT];
	#define g_realtime_task	(g_pif_realtime_task[PIF_CORE_ID()])
	#define g_realtime_late	(g_pif_realtime_late[PIF_CORE_ID()])
#endif

#ifdef __cplusplus
}
#endif


#endif  // PIF_TASK_H
