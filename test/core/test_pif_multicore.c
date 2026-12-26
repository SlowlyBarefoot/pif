// SPDX-License-Identifier: BSD-3-Clause
//
// The partitioning of docs/specs/pif-multicore.md, checked on the host before any board exists (10.1).
//
// The two cores are played one after the other instead of at the same time. What is under test is the
// partitioning, not the hardware: a task that runs on the wrong core, an ID handed out twice, or a clock
// counted once per core shows up at the line that did it, and the same run comes out the same every time.
#include "core/pif_task_manager.h"

#include <stdio.h>


// Works regardless of NDEBUG, and reports where the failure happened.
#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

static BOOL s_failed;
static int s_core;					// What PIF_CORE_ID() answers, through mcCoreId()
static uint32_t s_now_us;
static int s_ran[PIF_CORE_COUNT];	// Which core the task that ran belongs to
static PifTask *s_p_task[PIF_CORE_COUNT];
static int s_setup_state;			// pif_state as the port setup of pif_Init() found it
static int s_setup_slot;			// and the slot of the last core as it found it


int mcCoreId(void)
{
    return s_core;
}

static uint32_t _timer1us(void)
{
    return s_now_us;
}

// A task counts the core it was created on, not the core it is running on: _runOn() compares the two.
static uint32_t _evtTask(PifTask *p_task)
{
    s_ran[(int)(intptr_t)p_task->_p_context]++;
    return 0;
}

// Runs one pass of the loop of a core and tells which tasks ran during it.
static void _runOn(int core)
{
    s_core = core;
    s_now_us += 1000;
    pifTaskManager_Loop();
}

static void _clearRan(void)
{
    int core;

    for (core = 0; core < PIF_CORE_COUNT; core++) s_ran[core] = 0;
}


// The ID ranges of 4.4: each core numbers from its own start, so two cores making objects at the same time
// cannot hand out one number twice, and no atomic is needed to keep that true.
static void _testIdRange(void)
{
    PifId id0, id1;

    CHECK(PIF_CORE_ID_FIRST(0) == 1);
    CHECK(PIF_CORE_ID_FIRST(1) == 0x8001);

    s_core = 0;
    id0 = pif_GetId(PIF_ID_AUTO);
    s_core = 1;
    id1 = pif_GetId(PIF_ID_AUTO);

    CHECK(id0 != id1);
    CHECK(id0 < PIF_CORE_ID_FIRST(1));
    CHECK(id1 >= PIF_CORE_ID_FIRST(1));

    // An ID the caller names comes back as it is, whichever core asks.
    CHECK(pif_GetId(0x1234) == 0x1234);
    s_core = 0;
    CHECK(pif_GetId(0x1234) == 0x1234);
}

// Rule 4 of 2.1: a task belongs to one core and runs only there. The scheduler of the other core does not
// know it exists.
static void _testPartition(void)
{
    CHECK(s_p_task[0] && s_p_task[1]);

    _clearRan();
    _runOn(0);
    CHECK(s_ran[0] == 1);
    CHECK(s_ran[1] == 0);

    _clearRan();
    _runOn(1);
    CHECK(s_ran[0] == 0);
    CHECK(s_ran[1] == 1);

    // Counts of their own as well: each core keeps its own task array (4.3).
    s_core = 0;
    CHECK(pifTaskManager_Count() == 1);
    s_core = 1;
    CHECK(pifTaskManager_Count() == 1);
}

// 4.5: pifTaskManager_SetTarget() decides which core a task is created on, so a module's _Init() places its
// task without taking a core argument.
static void _testTarget(void)
{
    // Until the startup says otherwise a core creates into its own scheduler, so a module's _Init() called
    // on core 1 does not quietly put its task on core 0.
    s_core = 1;
    CHECK(pifTaskManager_GetTarget() == 1);

    s_core = 0;
    CHECK(pifTaskManager_GetTarget() == 0);
    CHECK(pifTaskManager_SetTarget(1));
    CHECK(pifTaskManager_GetTarget() == 1);
    CHECK(!pifTaskManager_SetTarget(PIF_CORE_COUNT));
    CHECK(pif_error == E_INVALID_PARAM);
    // Refused, so the target is the one that was set.
    CHECK(pifTaskManager_GetTarget() == 1);

    // The target of one core is that core's own (4.5): setting it on core 0 left core 1 alone.
    s_core = 1;
    CHECK(pifTaskManager_GetTarget() == 1);

    s_core = 0;
    CHECK(pifTaskManager_SetTarget(0));
}

// 8.2: a call that touches a task of another core is refused rather than racing the scheduler that owns it.
static void _testOwnership(void)
{
    s_core = 0;
    CHECK(pifTask_IsMine(s_p_task[0]));
    CHECK(!pifTask_IsMine(s_p_task[1]));

    pif_error = E_SUCCESS;
    CHECK(!pifTask_SetTrigger(s_p_task[1], 0));
    CHECK(pif_error == E_WRONG_CORE);

    pif_error = E_SUCCESS;
    pifTask_Pause(s_p_task[1]);
    CHECK(pif_error == E_WRONG_CORE);

    pif_error = E_SUCCESS;
    pifTask_Resume(s_p_task[1]);
    CHECK(pif_error == E_WRONG_CORE);

    pif_error = E_SUCCESS;
    pifTaskManager_Remove(s_p_task[1]);
    CHECK(pif_error == E_WRONG_CORE);
    // Still there, and still its owner's.
    s_core = 1;
    CHECK(pifTaskManager_Count() == 1);

    // Its own core may do all of it.
    pif_error = E_SUCCESS;
    CHECK(pifTask_SetTrigger(s_p_task[1], 0));
    CHECK(pif_error == E_SUCCESS);
    pifTask_Pause(s_p_task[1]);
    pifTask_Resume(s_p_task[1]);
    CHECK(pif_error == E_SUCCESS);
}

// 3.2: the shared time base is advanced by one core only. Every core gets the tick, but a core that is not
// the one that owns the base counts it for itself and leaves the clock alone. Letting every core advance it
// would make the clock run as many times too fast as there are cores.
static void _testClock(void)
{
    uint32_t start = pif_cumulative_timer1ms;
    int i;

    for (i = 0; i < 1000; i++) {
        s_core = 0;
        pif_sigTimer1ms();
        s_core = 1;
        pif_sigTimer1ms();
    }

    CHECK(pif_cumulative_timer1ms - start == 1000);
    CHECK(pif_timer1sec == 1);

    // The tick still reached the core that does not own the base: its own millisecond bit is set, which is
    // what the idle measurement of its loop runs on.
    s_core = 1;
    CHECK((pif_performance.__state & 1) != 0);
}

// 3.3: the time base is one value, not four. A reader that catches a second rolling over between two of
// the fields would get a time that never was, and interrupts off does not stop the tick of another core.
static void _testDateTime(void)
{
    PifDateTime now;
    uint16_t ms = 0xFFFF;
    uint32_t version;

    s_core = 1;
    CHECK(pif_GetDateTime(&now, &ms));
    CHECK(ms < 1000);
    CHECK(now.month >= 1 && now.month <= 12);

    CHECK(!pif_GetDateTime(NULL, NULL));
    CHECK(pif_error == E_INVALID_PARAM);

    // The clock the other core advances is seen here.
    s_core = 0;
    version = pif_time_version;
    pif_sigTimer1ms();
    CHECK(pif_time_version == version + 2);
    s_core = 1;
    CHECK(pif_GetDateTime(&now, &ms));

    // A write caught in progress: the reader gives up rather than hand back a torn reading.
    pif_time_version |= 1UL;
    pif_error = E_SUCCESS;
    CHECK(!pif_GetDateTime(&now, &ms));
    CHECK(pif_error == E_TIMEOUT);
    pif_time_version &= ~1UL;
    CHECK(pif_GetDateTime(&now, &ms));
}

// 5.2: the startup handshake catches a core that never started, one that took a number already taken, an
// image built against another contract, and a 1 us source that is not shared.
static void _testHandshake(void)
{
    s_core = 0;
    pif_CoreBegin();

    // Core 1 has not answered yet.
    CHECK(!pif_CoreCheck());
    CHECK(pif_error == E_INVALID_STATE);

    s_now_us += 100;
    s_core = 1;
    pif_CoreReady();

    s_core = 0;
    s_now_us += 100;
    CHECK(pif_CoreCheck());

    // A core that answered with another core's number: two images built with the same PIF_CORE_SELF.
    pif_core_hs[1].v.core = 0;
    CHECK(!pif_CoreCheck());
    CHECK(pif_error == E_INVALID_ID);
    pif_core_hs[1].v.core = 1;

    // A core built against another version or core count.
    pif_core_hs[1].v.signature ^= 1UL;
    CHECK(!pif_CoreCheck());
    CHECK(pif_error == E_WRONG_DATA);
    pif_core_hs[1].v.signature ^= 1UL;

    // A 1 us source of its own: the reading starts from that core's launch and so falls before the window
    // this core measured. The unsigned subtraction turns that into a value larger than the span.
    pif_core_hs[1].v.timer1us = 1;
    CHECK(!pif_CoreCheck());
    CHECK(pif_error == E_WRONG_DATA);

    s_core = 1;
    pif_CoreReady();
    s_core = 0;
    CHECK(pif_CoreCheck());
}

// 5.2: the loop refreshes the slot of the core it runs on, so neither the port nor the application has to
// keep a task for it, and a core that has stopped running its loop stops saying it is alive.
static void _testHeartbeat(void)
{
    uint32_t was[PIF_CORE_COUNT];
    int core;

    s_core = 0;
    pif_CoreBegin();
    for (core = 0; core < PIF_CORE_COUNT; core++) {
        CHECK(pif_core_hs[core].v.state == PST_NONE);
    }

    // One pass of each core's loop is all it takes: no task was added for this.
    for (core = 0; core < PIF_CORE_COUNT; core++) _runOn(core);
    for (core = 0; core < PIF_CORE_COUNT; core++) {
        CHECK(pif_core_hs[core].v.state == PST_TIMER);
        CHECK(pif_core_hs[core].v.core == (uint8_t)core);
        was[core] = pif_core_hs[core].v.timer1us;
    }
    s_core = 0;
    CHECK(pif_CoreCheck());

    // The reading moves on with the core, which is what turns the slot into a sign of life.
    for (core = 0; core < PIF_CORE_COUNT; core++) _runOn(core);
    for (core = 0; core < PIF_CORE_COUNT; core++) {
        CHECK(pif_core_hs[core].v.timer1us != was[core]);
    }

    // A core that stops running its loop stops refreshing, and the others' readings leave it behind.
    was[1] = pif_core_hs[1].v.timer1us;
    for (core = 0; core < 8; core++) _runOn(0);
    CHECK(pif_core_hs[1].v.timer1us == was[1]);
    CHECK(pif_core_hs[0].v.timer1us - was[1] >= 8000);

    s_core = 0;
}

// 6.2: a core publishes its load into a slot of its own, and any core reads it. The slot is a seqlock, so
// a read while the owner writes is retried rather than torn.
static void _testCoreStat(void)
{
    PifCoreStat stat;

    // pif_Init() cleared the slots, so nothing has been published yet: the age of a window that was never
    // measured is no better than a wrapped one, and the slot is refused rather than handed back.
    CHECK(pif_core_stat[1].v.version == 0);
    CHECK(!pifTaskManager_GetCoreStat(1, &stat));
    CHECK(pif_error == E_INVALID_STATE);

    pif_core_stat[1].v.version = 2;
    pif_core_stat[1].v.window_end_us = 12345;
    pif_core_stat[1].v.task_load = 37;

    s_core = 0;
    CHECK(pifTaskManager_GetCoreStat(1, &stat));
    CHECK(stat.v.window_end_us == 12345);
    CHECK(stat.v.task_load == 37);

    CHECK(!pifTaskManager_GetCoreStat(PIF_CORE_COUNT, &stat));
    CHECK(pif_error == E_INVALID_PARAM);
}


// 5.2: the gate. pif_Init() clears every slot before it raises pif_state, and that raising is what releases
// a core that comes out of reset into an entry point of its own, ahead of the first core's setup. Clearing
// the slots later, from the port, would wipe an answer that had already arrived, and the startup would then
// wait for a core that was in fact there. It runs first because any loop pass would fill the slots.
static void _testGate(void)
{
    // main() left a READY of an earlier run in the slot, and the port setup of pif_Init() has since run.
    CHECK(s_setup_state == PST_TIMER);	// the gate was open by then, so the time source is wired
    CHECK(s_setup_slot == PST_NONE);	// and the stale answer was already gone

    // Which is to say pif_Init() cleared them, before PST_TIMER and without the port asking.
    s_core = 0;
    pif_error = E_SUCCESS;
    CHECK(!pif_CoreCheck());
    CHECK(pif_error == E_INVALID_STATE);
}


// 5.3: the shutdown asks, waits, and only then frees. It runs last because it ends the run.
static void _testShutdown(void)
{
    // Both cores are up, as the handshake test left them.
    s_core = 0;
    CHECK(pif_CoreCheck());
    CHECK(!pif_CoreStopped());

    // The request alone does not stop the other core: it is still holding its tasks.
    pif_state = PST_NONE;
    CHECK(!pif_CoreStopped());
    s_core = 1;
    CHECK(pifTaskManager_Count() == 1);

    // Its next pass through the loop is where it lets go.
    _runOn(1);
    s_core = 1;
    CHECK(pifTaskManager_Count() == 0);
    s_core = 0;
    CHECK(pif_CoreStopped());
    // And its own tasks are still its own until it runs pif_Exit().
    CHECK(pifTaskManager_Count() == 1);

    pif_error = E_SUCCESS;
    pif_Exit();
    CHECK(pif_error == E_SUCCESS);
    CHECK(pifTaskManager_Count() == 0);
    CHECK(pif_state == PST_NONE);
}

static const struct
{
    const char *p_name;
    void (*run)(void);
} s_tests[] = {
    { "gate",       _testGate },
    { "id range",   _testIdRange },
    { "partition",  _testPartition },
    { "target",     _testTarget },
    { "ownership",  _testOwnership },
    { "clock",      _testClock },
    { "datetime",   _testDateTime },
    { "handshake",  _testHandshake },
    { "heartbeat",  _testHeartbeat },
    { "core stat",  _testCoreStat },
    { "shutdown",   _testShutdown },
};

// Every core sets its own scheduler up, and the tasks are placed with the creation affinity of 4.5.
static BOOL _portSetup(void)
{
    int core;

    // What the gate test looks at: by the time a setup runs, pif_Init() has raised pif_state and the slots
    // are clear.
    s_setup_state = (int)pif_state;
    s_setup_slot = (int)pif_core_hs[PIF_CORE_COUNT - 1].v.state;

    for (core = 0; core < PIF_CORE_COUNT; core++) {
        s_core = core;
        if (!pifTaskManager_Init(4, 2)) return FALSE;
    }

    s_core = 0;
    for (core = 0; core < PIF_CORE_COUNT; core++) {
        if (!pifTaskManager_SetTarget((uint8_t)core)) return FALSE;
        s_p_task[core] = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 1000, _evtTask,
                (PifContext *)(intptr_t)core, TRUE);
        if (!s_p_task[core]) return FALSE;
    }
    return pifTaskManager_SetTarget(0);
}

int main(void)
{
    int failed = 0;
    size_t t;

    s_core = 0;

    // A READY left over from an earlier run. pif_Init() has to clear it before it opens the gate, or a core
    // that answers the instant the gate opens loses its answer to a later clear (5.2).
    pif_core_hs[PIF_CORE_COUNT - 1].v.state = PST_RUNNING;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_multicore: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_multicore\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
