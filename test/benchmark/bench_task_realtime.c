// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file bench_task_realtime.c
 * @brief What TM_REALTIME is worth to a flight loop on a platform that cannot run it from an interrupt.
 *
 * Not a unit test: it asserts nothing and prints a report. `make -C test` does not build it.
 *
 * The question it answers is the one that decides whether PIF_USE_TASK_REALTIME is worth its weight:
 * a cooperative scheduler cannot interrupt a run, so it can only keep the time before a realtime
 * release free by refusing to start one, and a run at least as long as the realtime period fits in no
 * slack there is and is started anyway. The header of pif_task_manager.h states that as the contract;
 * this measures what it costs when the contract is not met.
 *
 * The task set is the one pif-flight declares, in its own order and with its own periods:
 * pif-flight/source/flight/flight_task.c and pif-flight/port/speedybee_f405v3/.../board_task.c. Its
 * loop runs at 1600Hz. On the board it is released by the gyro data ready interrupt and never goes
 * through the scheduler at all (FlightBoard::loop_by_port); this is the other path, the one a port
 * with no such interrupt is left with.
 *
 * The clock is virtual. It moves only when a task runs, by the cost declared for that task, and by
 * PASS_COST_US at every pass of the scheduler. So the run is deterministic, carries no noise from the
 * host OS, and lets the scheduler measure the block times it would measure on the board. The costs are
 * what each run would take on an STM32F405 at 168MHz; only the two over the loop period decide the
 * outcome, and the scenarios vary exactly those.
 *
 * Reading the report: the loop is measured by the gap between two of its runs, not against a grid of
 * its own, because the scheduler re-bases its grid after a long stall - which is the right thing for it
 * to do and which no fixed reference can follow. The gap is also the dt the rate controller and the
 * filters are handed, so it is what the loop itself cares about.
 *
 * What it showed when it was written (20 simulated seconds, 32000 releases due):
 *
 *   scenario                              mode          runs   lost%   longest gap   within 650us
 *   0 as pif-flight is                    TM_PERIOD    19551   34.98      102401us         67.06%
 *                                         TM_REALTIME  21285   33.50      100597us         90.09%
 *   1 no SD burst                         TM_PERIOD    29747    2.77        1888us         71.90%
 *                                         TM_REALTIME  31780    0.57        1515us         99.34%
 *   2 SD blocks 2ms                       TM_PERIOD    29415    2.92        3500us         68.35%
 *                                         TM_REALTIME  31679    0.95        2615us         86.96%
 *   3 every task under the loop period    TM_PERIOD    29955    1.32        1705us         70.70%
 *                                         TM_REALTIME  31999    0.00        1021us         99.92%
 *
 * So TM_REALTIME does what it promises, and only in scenario 3 does it promise anything: with one task
 * longer than the loop period the worst case is that task's length whatever the scheduler does, and in
 * scenario 0 it reported 3023 guard lapses while it was happening. The price is about 4% of the runs of
 * the ordinary tasks, which are the ones being held back. An interrupt beats all of it: 625us whatever
 * else is running.
 */
#include "core/pif_task_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#define LOOP_PERIOD_US		625			// port_main.c: the BMI270 releases the loop at 1600Hz
#define DURATION_US			20000000UL	// 20 simulated seconds

// One pass of pifTaskManager_Loop() that starts nothing. It is what the guard margin stands for, so
// the result does depend on it; 3us is an F405 with this many tasks in the ring.
#ifndef PASS_COST_US
#define PASS_COST_US		3
#endif

// The loop itself: gyro read, filters, PID, DShot. Overridden to check that the outcome does not
// turn on it (100, 150, 250 and 350 all gave the same picture).
#ifndef LOOP_COST_US
#define LOOP_COST_US		150
#endif


// ---- the virtual clock ----

static uint32_t s_us = 0UL;
static uint32_t s_next_ms = 1000UL;

static uint32_t _timer1us(void)
{
	return s_us;
}

// Moves the clock and hands the 1ms tick over on the way, so the two clocks agree however many
// tasks there are.
static void _advance(uint32_t us)
{
	s_us += us;
	while (s_us >= s_next_ms) {
		pif_sigTimer1ms();
		s_next_ms += 1000UL;
	}
}


// ---- the task set ----

typedef struct {
	const char *p_name;
	PifTaskMode mode;
	uint32_t period;
	uint32_t cost;			// what one run costs, in microseconds
	uint16_t burst_every;	// runs between two long ones, 0 for none
	uint32_t burst_cost;
	uint32_t runs;
	PifTask *p_task;
} BenchTask;

static BenchTask s_task[] = {
	// flight_task.c
	{ "Imu",	TM_PERIOD,	LOOP_PERIOD_US,	LOOP_COST_US,	0,	0,		0, NULL },
	{ "House",	TM_PERIOD,	10000,			80,				0,	0,		0, NULL },
	{ "Mag",	TM_PERIOD,	20000,			250,			0,	0,		0, NULL },	// QMC5883L on I2C
	{ "Gps",	TM_PERIOD,	50000,			400,			0,	0,		0, NULL },	// ublox parse
	{ "Osd",	TM_PERIOD,	100000,			900,			0,	0,		0, NULL },	// over the loop period
	{ "Menu",	TM_PERIOD,	50000,			60,				0,	0,		0, NULL },
	{ "RecQ",	TM_PERIOD,	2000,			120,			0,	0,		0, NULL },
	{ "LogWr",	TM_PERIOD,	5000,			300,			40,	100000,	0, NULL },	// the card blocks
	// board_task.c
	{ "CdcTx",	TM_PERIOD,	1000,			10,				0,	0,		0, NULL },
	{ "CdcRx",	TM_PERIOD,	1000,			10,				0,	0,		0, NULL },
	{ "CdcRsm",	TM_PERIOD,	1000,			5,				0,	0,		0, NULL },
	{ "GpsRx",	TM_PERIOD,	5000,			20,				0,	0,		0, NULL },
	{ "GpsTx",	TM_PERIOD,	5000,			15,				0,	0,		0, NULL },
	{ "BtRx",	TM_PERIOD,	1000,			10,				0,	0,		0, NULL },
	{ "BtTx",	TM_PERIOD,	1000,			10,				0,	0,		0, NULL },
	{ "Baro",	TM_PERIOD,	50000,			300,			0,	0,		0, NULL },	// DPS310 on I2C
	{ "Sonar",	TM_PERIOD,	60000,			100,			0,	0,		0, NULL },
	{ "Led",	TM_PERIOD,	500000,			20,				0,	0,		0, NULL },
	{ "Guard",	TM_PERIOD,	100000,			10,				0,	0,		0, NULL }
};

#define TASK_COUNT		((int)(sizeof(s_task) / sizeof(s_task[0])))

#define T_LOOP			0
#define T_OSD			4
#define T_LOGWR			7

// Only the two tasks whose run is longer than the loop period decide anything, so those are what
// the scenarios vary.
static const struct {
	const char *p_text;
	uint32_t osd_cost;
	uint32_t logwr_burst;	// 0: every LogWr run costs the same
} c_scenario[] = {
	{ "as pif-flight is: the card blocks 100ms every 40th write, OSD 900us",	900,	100000 },
	{ "no card burst, OSD still 900us",										900,	0 },
	{ "the card blocks 2ms, still longer than the loop period",				900,	2000 },
	{ "every task shorter than the loop period (OSD 400us, no burst)",		400,	0 }
};

#define SCENARIO_COUNT	((int)(sizeof(c_scenario) / sizeof(c_scenario[0])))

static int s_scenario = 0;


// ---- what the loop got ----

#define BUCKET_COUNT	8
static const uint32_t c_bucket[BUCKET_COUNT] = { 650, 700, 800, 1000, 1250, 2500, 25000, 0xFFFFFFFFUL };

static uint32_t s_gap_last = 0UL;
static BOOL s_gap_started = FALSE;
static uint32_t s_gap_max = 0UL;
static uint64_t s_gap_sum = 0ULL;
static uint32_t s_gap_count = 0UL;
static uint32_t s_cycles_lost = 0UL;
static uint32_t s_gap_bucket[BUCKET_COUNT];


static uint32_t _evtLoop(PifTask *p_task)
{
	BenchTask *p_bench = (BenchTask *)p_task->_p_context;
	uint32_t cost = p_bench->cost;
	uint32_t gap;
	int i;

	if (p_bench == &s_task[T_LOOP]) {
		if (!s_gap_started) s_gap_started = TRUE;
		else {
			gap = s_us - s_gap_last;
			if (gap > s_gap_max) s_gap_max = gap;
			s_gap_sum += gap;
			s_gap_count++;
			for (i = 0; i < BUCKET_COUNT; i++) {
				if (gap <= c_bucket[i]) {
					s_gap_bucket[i]++;
					break;
				}
			}
			// A gap of more than one period swallowed the releases in between.
			s_cycles_lost += (gap + LOOP_PERIOD_US / 2) / LOOP_PERIOD_US - 1;
		}
		s_gap_last = s_us;
	}

	if (p_bench->burst_cost && p_bench->burst_every && !((p_bench->runs + 1) % p_bench->burst_every)) {
		cost = p_bench->burst_cost;
	}
	p_bench->runs++;
	_advance(cost);
	return 0UL;
}


static BOOL _portSetup(void)
{
	PifTaskMode mode;
	int i;

	if (!pifTaskManager_Init(TASK_COUNT, 1)) return FALSE;

	for (i = 0; i < TASK_COUNT; i++) {
		mode = s_task[i].mode;
#ifdef PIF_USE_TASK_REALTIME
		if (i == T_LOOP) mode = TM_REALTIME;		// the loop takes the one realtime slot
#endif
		s_task[i].p_task = pifTaskManager_Add(PIF_ID_AUTO, mode, s_task[i].period, _evtLoop,
				&s_task[i], TRUE);
		if (!s_task[i].p_task) {
			printf("add %s failed, error %d\n", s_task[i].p_name, pif_error);
			return FALSE;
		}
		s_task[i].p_task->name = s_task[i].p_name;
	}
	return TRUE;
}


int main(int argc, char *argv[])
{
	PifTaskStatistics stat;
	uint64_t busy = 0ULL;
	uint32_t due = DURATION_US / LOOP_PERIOD_US;
	int i;
#ifdef PIF_USE_TASK_REALTIME
	PifTaskRealtimeStatistics rt;
#endif

	if (argc > 1) s_scenario = atoi(argv[1]);
	if (s_scenario < 0 || s_scenario >= SCENARIO_COUNT) {
		printf("usage: %s [0..%d]\n", argv[0], SCENARIO_COUNT - 1);
		for (i = 0; i < SCENARIO_COUNT; i++) printf("  %d  %s\n", i, c_scenario[i].p_text);
		return 1;
	}
	s_task[T_OSD].cost = c_scenario[s_scenario].osd_cost;
	s_task[T_LOGWR].burst_cost = c_scenario[s_scenario].logwr_burst;
	memset(s_gap_bucket, 0, sizeof(s_gap_bucket));

	if (!pif_Init(_timer1us, _portSetup, NULL)) {
		printf("pif_Init failed, error %d\n", pif_error);
		return 1;
	}

	while (s_us < DURATION_US) {
		pifTaskManager_Loop();
		_advance(PASS_COST_US);
	}

#ifdef PIF_USE_TASK_REALTIME
	printf("==== [%d] %s / loop task TM_REALTIME ====\n", s_scenario, c_scenario[s_scenario].p_text);
#else
	printf("==== [%d] %s / loop task TM_PERIOD ====\n", s_scenario, c_scenario[s_scenario].p_text);
#endif
	printf("%lu ms simulated, loop period %u us, %lu releases due\n",
			(unsigned long)(DURATION_US / 1000UL), LOOP_PERIOD_US, (unsigned long)due);

	printf("\nloop task, gap between two runs\n");
	printf("  runs              %lu of %lu\n", (unsigned long)s_task[T_LOOP].runs, (unsigned long)due);
	printf("  cycles lost       %lu  (%.2f%%)\n", (unsigned long)s_cycles_lost,
			100.0 * s_cycles_lost / (double)due);
	printf("  longest gap       %lu us  (%.1f periods)\n", (unsigned long)s_gap_max,
			s_gap_max / (double)LOOP_PERIOD_US);
	printf("  mean gap          %.1f us\n", (double)s_gap_sum / (double)s_gap_count);
	printf("  gap spread\n");
	for (i = 0; i < BUCKET_COUNT; i++) {
		if (i < BUCKET_COUNT - 1) {
			printf("    <= %6lu us  %8lu  (%6.2f%%)\n", (unsigned long)c_bucket[i],
					(unsigned long)s_gap_bucket[i], 100.0 * s_gap_bucket[i] / (double)s_gap_count);
		}
		else {
			printf("    >  %6lu us  %8lu  (%6.2f%%)\n", (unsigned long)c_bucket[i - 1],
					(unsigned long)s_gap_bucket[i], 100.0 * s_gap_bucket[i] / (double)s_gap_count);
		}
	}

#ifdef PIF_USE_TASK_REALTIME
	pifTaskManager_GetRealtimeStatistics(&rt, FALSE);
	printf("\nscheduler\n");
	printf("  max_delay         %lu us\n", (unsigned long)rt.max_delay);
	printf("  miss_count        %lu\n", (unsigned long)rt.miss_count);
	printf("  guard settled at  %lu us\n", (unsigned long)rt.guard);
	printf("  guard lapses      %lu  (runs started with no margin: the contract broken that often)\n",
			(unsigned long)rt.lapse_count);
#endif

	printf("\ntask           runs   block_time(us)\n");
	for (i = 0; i < TASK_COUNT; i++) {
		pifTask_GetStatistics(s_task[i].p_task, &stat, FALSE);
		printf("  %-8s %8lu   %8lu%s\n", s_task[i].p_name, (unsigned long)s_task[i].runs,
				(unsigned long)stat.block_time,
				stat.block_time >= LOOP_PERIOD_US ? "   <-- over the loop period" : "");
		busy += (uint64_t)s_task[i].runs * s_task[i].cost;
	}
	printf("  steady load, bursts aside: %.1f%%\n", 100.0 * busy / (double)DURATION_US);
	return 0;
}
