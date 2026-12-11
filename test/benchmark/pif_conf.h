#ifndef PIF_CONF_H
#define PIF_CONF_H

// The benchmarks report with printf, so pifLog is not built.
#define PIF_NO_LOG

// The slack rule the benchmark measures needs the block times, and those come with the statistics.
#define PIF_USE_TASK_STATISTICS
#define PIF_USE_BLOCK_TIME

// The Makefile builds each benchmark twice and passes -DBENCH_REALTIME for the second one. Only
// that build puts TM_REALTIME in the scheduler, so the two differ in nothing else.
#ifdef BENCH_REALTIME
#define PIF_USE_TASK_REALTIME
#endif

#endif  // PIF_CONF_H
