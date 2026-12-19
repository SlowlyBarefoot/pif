// SPDX-License-Identifier: BSD-3-Clause
// Configuration of the dual core host test. It comes before the template on the include path, so a test
// built with -Icore/mc gets the five platform hooks of docs/specs/pif-multicore.md 4.1 and every other
// test keeps the template as it is.
#ifndef PIF_CONF_MC_H
#define PIF_CONF_MC_H

#include "pif_conf_temp.h"

// Which core the test is pretending to run on. Two cores are played one after the other rather than at the
// same time: what is under test is the partitioning, and a deterministic order shows a task running on the
// wrong core, or a clock counted twice, at the line that did it.
int mcCoreId(void);

#define PIF_CORE_COUNT		2
#define PIF_CORE_ID()		mcCoreId()
#define PIF_MEM_BARRIER()	__atomic_thread_fence(__ATOMIC_SEQ_CST)
#define PIF_SHARED
#define PIF_CACHE_LINE		0

#define PIF_USE_TASK_STATISTICS

#endif	// PIF_CONF_MC_H
