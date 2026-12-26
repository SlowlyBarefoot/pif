# pif multicore design 0.9

pif was built for a single core. This document is a design for extending pif by **giving each core its own scheduler**. It is not tied to one chip: what it asks of a platform is the five items of chapter 9.1. (Korean: `pif-multicore.ko.md`)

This design is implemented in `pif` and `pif-pro`. A single-core build is unchanged; the multicore paths turn on when a port defines the five items of chapter 9.1. What belongs to the porting layer — the heap arenas of 4.6, the doorbell of 5.5, the per-chip mapping of 9.3 — is each port's own work.

## 1. Goals and non-goals

### 1.1 Goals

- One `pifTaskManager` instance per core, each running on its own.
- **Zero** code size and speed cost for a single core build. An AVR or a Cortex-M0 target loses nothing.
- No change to the modules (sensors, communication, display and the rest).
- No lock anywhere. The cooperative, lock free character of pif is kept.
- No chip specific code in the pif core. A platform takes part only through the hooks of `pif_conf.h`.

### 1.2 Non-goals

- **SMP**: tasks moving between cores. Chapter 5.4 gives the reasons it is refused.
- **Dynamic load sharing**: whichever core has slack picking up the work at run time, of a task or of anything smaller.
- **Sharing an object between cores**.
- Two cores running different pif versions. Across versions there is no telling which struct changed its layout. Configurations (`pif_conf.h`) are not forbidden to differ: only those that reach the boundary between the cores have to agree, and chapter 2.2 says which.
- Cores with no shared memory at all, such as separate chips over SPI. There the ring would have to become a transport, which is another design.

## 2. Model

### 2.1 Five rules

1. Each core has one `pifTaskManager`.
2. **The 1 us time source must be a single counter shared by every core.**
3. The schedulers of the cores do not synchronise with each other; each runs on its own.
4. A task belongs to exactly one core. What crosses cores is only (a) read-only configuration that does not change after init, (b) the time base (chapter 3) and (c) the SPSC rings and slots between cores (5.6). **No location has more than one writer.**
5. A signal between cores is delivered as an event (a doorbell or the like).

Rule 4 binds a *task*, not a *service*. A service that must be one of a kind in the system, such as `pifLog` or `pifCollectSignal`, is covered in chapter 7.

**Put exactly, the invariant is not "nothing is shared" but "no location is written by two cores".** The shared 1 us counter is shared, so are the cumulative ms, the data buffer of a ring and a slot. Look at any one location, though, and it has a single writer, which is why there is no lock. What is not allowed is not sharing but **two cores writing the same place**.

### 2.2 Deployment models

A multicore chip carries a program in one of two ways. This design covers both, and **rules 1 to 5 read the same in each**. Only the means differ, and that is the ground on which the design does not depend on the chip.

**Model A: one image, every core runs it.**

RP2350, ESP32 and most chips with identical cores. There is one set of globals, so the `PifCore` array of chapter 4 is needed. The core number is read from a register at run time.

This does not mean modules branch on the core number. The core number is used in two places only: as the index of the per-core state (4.2), and during startup to decide which core owns which objects and loop (4.5, 5.2). A task body or a driver never learns which core it runs on.

**Model B: one image per core.**

An AMP arrangement such as STM32H755 (M7 and M4), i.MX RT1170 or Zynq (A and R). The images are separate, so `pif_error`, the scheduler, the statistics and the rest of the globals **already exist once per core.**

> In model B, build stock single core pif with `PIF_CORE_COUNT=1` once per core and load them. **The pif core needs no change.** Only the SPSC rings and the time base live in shared memory.

In exchange, two images pass records to each other, so a shared record is defined with fixed width types and explicit packing, lest a difference of compiler or ABI move its fields. The rings themselves carry bytes and an `act_size` callback, so they are not concerned; the records the application defines are.

**How far the configurations must agree.** Two images mean two `pif_conf.h`, and nothing keeps the two in step. A pif struct gains and loses fields with the configuration, so where a type crosses the boundary and the configurations differ, the two images read the same memory at different field offsets. It compiles, it links, it boots, and only the data is wrong: the hardest kind of fault to find.

| Must agree | Free to differ |
| --- | --- |
| Any macro that changes the layout of a type crossing the boundary | Which modules are built in |
| `PIF_CORE_COUNT` | The statistics options |
| Any macro that decides how a shared service behaves | The size of a buffer only one core uses |
| The pif version | Options of a type that never crosses a core |

`PifRingBuffer`, for one, gains `__p_name` without `PIF_NO_LOG` and `__act_lock` with `PIF_USE_RING_BUFFER_LOCK`. Let one image define `PIF_NO_LOG` and the head and the tail of a shared ring sit at different offsets in the two. Define `PIF_COLLECT_SIGNAL_NO_VCD` on one side only and one core pushes records at a side that has no VCD path at all.

`PifTask`, on the other hand, gains and loses fields with four settings (`PIF_USE_TASK_REALTIME`, `PIF_USE_TASK_STATISTICS`, `PIF_TASK_SESSION_MAX`, `PIF_USE_BLOCK_TIME`), and a task never crosses a core under rule 4, so the two images may lay it out differently and nothing comes of it. Leaving `pif_basic`, the log command console and the drivers it does not use out of the smaller core's image is not forbidden; it is one of the reasons to take model B.

**Giving the cores their numbers.** A number here is not a name but an index into shared arrays. `pif_core[n]`, `pif_core_hs[n]` and the `buffer[PIF_CORE_COUNT]` of 7.1 are all reached through it, so the numbering itself belongs to the shared contract.

Model A does not have this problem: a register gives the number and the hardware guarantees it is unique. Model B has N images each stating its own number, and nothing checks that the numbers are distinct and complete. Two images both numbered 1 compile, link and boot.

Keep the map in one shared header, and let each image say only which entry it is, through a build flag.

```c
/* pif_core_map.h -- the shared contract every image is built against */
#define PIF_CORE_M7      0
#define PIF_CORE_M4      1
#define PIF_CORE_COUNT   2

#ifndef PIF_CORE_SELF
    #error "the build must pass -DPIF_CORE_SELF=PIF_CORE_xx"
#endif
#define PIF_CORE_ID()    PIF_CORE_SELF
```

The numbers run from 0 without a gap, and `PIF_CORE_SELF < PIF_CORE_COUNT` is checked at compile time. Where the hardware numbers its own cores, as it does with several of a kind, give the design the same numbers. Two numbering schemes and the number in the debugger or the error log is not the number in the design.

**Core 0 is the one that leads the startup.** This is not a policy but a fact of the silicon written down as a number: on STM32H755 the M7 comes up first and releases the M4, and on RP2350 core 0 wakes the other. That core carries the allocation and the ordering of 5.2, so it is numbered 0.

**Which core owns a single service has nothing to do with core 0; the application decides it.** Which core the log UART sits near, and which core has room to spare, is known to whoever built the board. It is not for this design to settle, so it is declared in the configuration.

```c
#define PIF_LOG_CORE              PIF_CORE_M4   /* default 0 */
#define PIF_COLLECT_SIGNAL_CORE   PIF_CORE_M7   /* default 0 */
```

These two must read the same in every image. Disagree, and two cores drive the same UART, or nobody drains the ring. They belong to the "must agree" list above. The two may name different cores, as above, only when `pifCollectSignal` has a backend: without one its dump leaves through the log, so they have to be the same core and `pifCollectSignal_Start()` refuses when they are not (7.1).

The rest of this document is written for model A. In model B chapter 4 is unnecessary and everything else applies as written.

### 2.3 The three layers of a service

To apply rule 4, take a service as three layers.

| Layer | Example | Split per core |
| --- | --- | --- |
| 1. Producer entry | `pifLog_Printf()`, `pifCollectSignal_Put()` | Called from any core |
| 2. State (buffer) | The log buffer, the capture ring | **Replicated per core** |
| 3. Consumer task | Drain and send out of the UART | **One only, on one core** |

Rule 4 binds layer 3. What actually breaks is layer 2, written for a single writer, and the answer is to replicate it per core, **a fan-in of N SPSC rings**. The consumer stays single and no lock appears.

**What binds layer 3 is the device.** The consumer task has to be single because it owns the output device, and when several services share one device, the layer 3 of all of them is **bound to the same core.** `PifMonitorSink` names that place — a sink holds a device such as a `PifUart` in `_p_object`, and a recorder, a trace and a capture write their units into the one sink.

> **One sink, one core.** The unit that binds is the sink, not the service. What sets the placement is not how many services there are but **how many sinks** (7.3).

Layer 1 stays free. It does not matter which core prints a log, puts a signal or marks a marker.

### 2.4 What is shared and what is split

| Item | Treatment |
| --- | --- |
| **The 1 us time source** — the hardware counter `pif_act_timer1us` reads | **Shared, required.** Per core it would make the trigger timestamps meaningless (3.1) |
| Cumulative ms, seconds, date and time | Shared, written by **the core that owns the time base (0) only**. `pif_sigTimer1ms()` has to be split (3.2) |
| 1 ms heartbeat (`pif_performance.__state`) | **Per core, required** (3.2) |
| All scheduler state | Per core |
| `pif_error`, `pif_performance` | Per core |
| **`pif_timer1us`** — the shared source, read once a pass and kept | Per core. That the value is per core and that the source is shared are two different things (4.3) |
| `pif_act_*` hooks | Shared, read-only after init |
| Objects (sensor, communication, display and so on) | Owned by one core |
| Data between cores | A ring for every item, a slot for the latest value. A barrier, and placed with `PIF_SHARED` (5.6) |
| Wake-up between cores | A doorbell or the like |

## 3. The time base

### 3.1 The 1 us counter must be shared

The delayed trigger test of `pif_task_manager.c` would compare **a timestamp taken on one core against the reading of another**.

```c
// A negative difference means an interrupt set the trigger after the reading
// at the top of this loop was taken, so none of the delay has elapsed yet.
diff = pif_timer1us - p_owner->__trigger_time;
if ((int32_t)diff >= 0 && diff >= p_owner->__trigger_delay) {
```

Unless the cores read the same counter this test means nothing. The record merge of chapter 7 rests on the same ground.

So the 1 us source **must not be a counter inside a core**: not SysTick, not the DWT CYCCNT of a Cortex-M, not `rdcycle` of a RISC-V, not the CCOUNT of an Xtensa. Take a timer peripheral on the shared bus. Any chip with one such timer meets this, so in practice the rule says no more than "do not use a counter inside a core".

A counter inside a core is, the other way round, **the right tool for the per-core 1 ms tick** of 3.2. It cannot serve requirement 1; it can serve requirement 2.

### 3.2 The 1 ms heartbeat must be per core

`pif_sigTimer1ms()` sets `pif_performance.__state |= 1` and `pifTaskManager_Loop()` reads that bit to run its 1 ms and 1 s work. **The 1 ms tick is the heartbeat of the loop.**

- Left in one shared word, the read-modify-write of the two cores loses one another's update.
- With only one core ticking, the periodic work of the other core's loop stops.

So each core takes its own tick source, or one tick sets a flag for each core. With one writer per core no lock is needed.

**Split `pif_sigTimer1ms()` in two.** As it stands the function does two things of a different nature. The first part advances `pif_cumulative_timer1ms`, `pif_timer1ms`, `pif_timer1sec` and `pif_datetime`, which is **the shared time base**; the second sets the 1 ms, 1 s and 1 min bits of `pif_performance.__state`, which is **the heartbeat of one core**. If every core calls it as it is, the clock runs as many times too fast as there are cores and `pif_datetime` has several writers. What 2.4 calls "written by one core" and what this chapter asks for, a tick on every core, collide inside one function.

| Part | Who calls it | What it touches |
| --- | --- | --- |
| Advancing the time base | **The core that owns the time base, only** | `pif_cumulative_timer1ms`, `pif_timer1ms`, `pif_timer1sec`, `pif_datetime` |
| The heartbeat bits | **Every core, each its own** | `pif_core[PIF_CORE_ID()].performance.__state` |

Core 0 owns the time base. `pif_Init()` runs there and raises `PST_TIMER` (5.2), so there is no reason for a setting of its own. The 1 s and 1 min bits come not from the shared second but from **the ticks that core has counted itself.** What reads those bits — the loop statistics of `pif_task_manager.c`, the `_count` rate, the longest loop — is all core local, so boundaries that differ a little between cores do no harm.

Get this wrong and `pifCollectSignal` goes wrong with it. `_getTime()` reads `pif_cumulative_timer1ms` at `CSS_1MS` and `pif_timer1sec` at `CSS_1S`, so a time base with two writers takes down the timestamps the merge of 7.1 rests on.

### 3.3 Reading the date and time

`pif_datetime` is a struct, so a read taken while it is being updated tears across its fields. `_makePrefix()` in `pif_log.c` guards it today with `pif_IrqDisable()`, but **disabling interrupts does not stop the tick of the other core.**

And `pif_datetime` is not the only thing that tears. `pif_cumulative_timer1ms`, `pif_timer1ms`, `pif_timer1sec` and `pif_datetime` are **one value, not four.** Read apart, they can straddle the moment a second rolls over and give **a time that never was.** So the four go into one slot of 5.6 and the reading comes down to one place.

```c
BOOL pif_GetDateTime(PifDateTime *p_datetime, uint16_t *p_timer1ms);
```

On one core it reads under `pif_IrqDisable()` as it does now; with more than one it looks at the version and retries. The call sites are the same either way, so **a single core build behaves as it did.**

The writers are only `pif_sigTimer1ms()` on the core that owns the time base and `pif_SetDateTime()`, and both raise the version before and after. Two increments and two barriers at 1 kHz: the cost is nothing to speak of.

**Past the limit the last reading is left in place.** That happens when the core owning the time base stopped in the middle of a write, and a reading that may be torn says more than nothing at all; a caller that only wants to print a time may ignore the answer.

Every core reads those four globals, so on a part with a cache they go in `PIF_SHARED` (9.1).

## 4. Configuration and API

### 4.1 Platform hooks

A port defines only these five, and only a port brought up on more than one core writes them in its `pif_conf.h`.

```c
#define PIF_CORE_COUNT      2
#define PIF_CORE_ID()       /* this core's number, from 0 */
#define PIF_MEM_BARRIER()   /* barrier between publishing and consuming */
#define PIF_SHARED          /* section attribute for data shared between cores */
#define PIF_CACHE_LINE      32    /* cache line in bytes; 0 where there is no data cache */
```

With `PIF_CORE_COUNT` of 1, `PIF_CORE_ID()` is the constant 0, `PIF_MEM_BARRIER()` and `PIF_SHARED` are empty and `PIF_CACHE_LINE` is 0. The index folds at compile time and the padding disappears, so **a single core target pays nothing.**

**The defaults belong to pif.** There are some 240 `pif_conf.h` files across the examples and ports and not one of them defines these five. Leaving the defaults to `pif_conf.h` would mean editing every one of them, so pif fills them in itself after it has read `pif_conf.h`.

```c
/* pif.h -- after including pif_conf.h */
#ifndef PIF_CORE_COUNT
    #define PIF_CORE_COUNT   1
    #define PIF_CORE_ID()    0
    #define PIF_MEM_BARRIER()
    #define PIF_SHARED
    #define PIF_CACHE_LINE   0
#endif
```

There is a reason to keep the five in one block. A port that writes `PIF_CORE_COUNT` as 2 and leaves the rest out **stops at compile time**: without `PIF_SHARED` a declaration breaks and without `PIF_CACHE_LINE` an array size does not stand, so what was left out shows itself at once instead of quietly running as one core. Guard each macro with its own `#ifndef` and that property is lost.

This way the "no module source changes" of 1.1 holds to the letter **for the 240-odd existing ports too.** A port that does not go multicore has not a single file changed.

`PIF_SHARED` and `PIF_CACHE_LINE` are there for a core with a data cache. See 9.1.

The debug checks of 4.6 and chapter 8 use `PIF_ASSERT()`. pif has none yet, so `pif_conf.h` provides it; left undefined it is empty and a release build pays nothing for it. It is optional rather than required, which is why it is not one of the five.

### 4.2 Per-core state

```c
typedef struct StPifCore
{
    PifError       error;
    PifId          id;           /* this core's automatic ID counter (4.4) */
    uint32_t       timer1us;
    PifPerformance performance;
    uint16_t       tick1ms;      /* ticks this core counted in the current second (3.2) */
    uint8_t        tick1sec;     /* seconds this core counted in the current minute (3.2) */
} PifCore;

extern PifCore pif_core[PIF_CORE_COUNT];
```

The global names become lvalue macros.

```c
#define pif_error        (pif_core[PIF_CORE_ID()].error)
#define pif_timer1us     (pif_core[PIF_CORE_ID()].timer1us)
#define pif_performance  (pif_core[PIF_CORE_ID()].performance)
```

The same goes for `g_task_cutin`, `g_realtime_task` and `g_realtime_late` in `pif_task.h`. Those names never leave pif, so they do not run into the trouble `pif_id` does below.

**The scheduler state does not go in this struct.** The file scope statics of `pif_task_manager.c` that 4.3 moves have no reason to be seen outside that file, so they stay there as `PifTaskSched s_sched[PIF_CORE_COUNT]`. In `PifCore` they would put the scheduler's inner layout in `pif.h`, and that layout changes with the configuration (2.2).

`pif_error` is referenced in over 1,200 places across the repositories, more than 950 of them an assignment `pif_error = E_XXX;`. As an lvalue macro, **every one of them compiles unchanged.**

**`pif_id` is the one that does not become a macro.** Unlike the other three, that name is used outside pif as well. A port's callback takes it as a parameter, `actLedLState(PifId pif_id, ...)`, and the recorder's `PifRecorderObject` has a field of the same name. There are 44 such places across the repositories, and an lvalue macro would expand every one of those declarations into `PifId (pif_core[...].id)` and stop the build. The commoner a name is, the less a macro of it is worth. The counter stays in `PifCore`; what changes is that it is reached through a function (4.4).

**Keep the handshake slot outside `PifCore`.** `pif_core[n]` is state that its own core reads and writes. No other core has reason to look at it, so **leave it in ordinary memory and let it be cached.** The readiness used at startup and shutdown is the opposite: the other core has to read it. Put the two in one struct and the whole of `PifCore` has to go into `PIF_SHARED` uncached, which would make everything touched on every pass, `pif_error` and the scheduler state among them, uncached as well. On a part with a cache that costs a great deal.

```c
typedef struct StPifCoreHandshake
{
    volatile PifState state;      /* whether this core's scheduler is ready */
    uint8_t           core;       /* its own number (5.2) */
    uint32_t          signature;  /* the shared contract signature (5.2) */
    uint32_t          timer1us;   /* when it last raised READY (5.2), refreshed by the loop */
} PifCoreHandshake;

PIF_SHARED PifCoreHandshake pif_core_hs[PIF_CORE_COUNT];   /* each element on a PIF_CACHE_LINE */
```

`pif_core_stat[]` of 6.2 is a `PIF_SHARED` array outside `PifCore` for the same reason. **Do not mix the state a core keeps to itself with the state others read** is the rule both of them follow.

### 4.3 What moves per core

File scope statics of `pif_task_manager.c`:

```
s_tasks, s_it_current, s_current_task, s_task_load_start_time,
s_timers, evt_task_idle, s_idle_period, s_idle_pretime,
s_timer_window_count, s_timer_window_time, s_timer_rate, s_timer_average10, s_timer_load,
s_idle_stat, s_idle_block_time,
s_task_guard, s_guard_lapse_count, s_run_end, s_run_since_release,
s_p_isr_first, s_isr_load10, s_ignore_active, s_ignore_end
```

Globals:

```
g_task_cutin, g_realtime_task, g_realtime_late
```

From `pif.c`:

```
pif_error, pif_id, pif_timer1us, pif_performance
```

`pif_timer1us` is, as the comment on its declaration says, *"Time in us at the start of the current task run, from `pif_act_timer1us`"* — **the shared source, read once a pass and kept**. The value is per core while the source is shared, so it does not contradict the "the source is shared" of 3.1. It is referenced in `pif.c`, `pif_task.c` and `pif_task_manager.c` only, nine out of ten of those in `pif_task_manager.c`, and does not leak into the modules.

`PifTimerManager` is already an instance type (`pifTimerManager_Init(PifTimerManager *p_manager, ...)`), so one per core costs nothing.

### 4.4 Handing out IDs

An object made with `PIF_ID_AUTO` takes its number in the module's `_Init()`. With one global counter that is a **non-atomic read-modify-write**, so two cores creating objects at the same time hand out one ID twice. Give the counter to each core (4.2) and split the range, and it settles without an atomic.

The place where a number is taken comes down to one line.

```c
PIF_STATIC_INLINE PifId pif_GetId(PifId id)
{
    return id == PIF_ID_AUTO ? pif_core[PIF_CORE_ID()].id++ : id;
}
```

The `if (id == PIF_ID_AUTO) id = pif_id++;` that was spread over the modules becomes `p_owner->_id = pif_GetId(id);`. There are 86 of them across the repositories and every one had the same shape. `PIF_STATIC_INLINE` keeps the unit tests that do not link pif.c free of an unresolved symbol, and it costs what the macro did.

Where `id` is used after that line, the two lines stay — `pifMsp_Init()` prints it in the log of its failure path, and `pifMpu6500Aux_Init()` passes it on to the `_Init()` of a child object. Folded into one line, the child would be handed `PIF_ID_AUTO` and **take a second number of its own.**

```
first ID of core n = 1 + n * (0x10000 / PIF_CORE_COUNT)
```

`PifId` is a `uint16_t`, which leaves 32,768 per core with two of them and 16,384 with four.

**A range names the core that created the object, not the core that owns it.** Because of the affinity of 4.5, core 0 creates the other core's objects during startup and those IDs come out of core 0's range. The split is there to keep IDs **unique**, not to write ownership into them, so this does no harm. Do not read an owning core out of an ID. Ownership is what `__core` of 8.2 says.

### 4.5 Affinity at creation

Over 40 modules call `pifTaskManager_Add()` from inside. Adding a core argument would mean editing every one of them, so the target scheduler is instead **held in one place while the objects are created**.

```c
pifTaskManager_SetTarget(0);
/* create the objects core 0 owns */
pifTaskManager_SetTarget(1);
/* create the objects core 1 owns */
pifTaskManager_SetTarget(PIF_CORE_ID());
```

`pifTaskManager_Add()` goes to the target's array, so no module changes. The target is set only during the startup of chapter 5, never once the loops are running.

**The default is the core itself.** `pifTaskManager_Init()` sets the target to `PIF_CORE_ID()`. Left at zero, **every core would create into core 0** without a word, and the scheduler of core 1 would stay empty for good — a fault that compiles and starts. The target belongs to the core that set it, so changing it on one core leaves the target of another alone.

### 4.6 The heap

In model A there is one image, so there is one heap. Two cores calling the same allocator at once **corrupt it without an error**, because `__malloc_lock()` and `__malloc_unlock()` are usually empty stubs. This is the same "it compiles, it links, it boots, and only the data is wrong" fault 2.2 describes.

**Run time allocation is not handed to the leading core.** Putting a request in a ring and waiting for the answer **stops every task on that core**, the scheduler being cooperative. The answer arrives when the other core's current task ends, so there is no bound on the delay, and the guarantee 6.1 wins with a per-core `TM_REALTIME` is lost with it. Hand the freeing over as well and every object that dies costs a round trip between the cores.

**Split the heap into one arena per core.**

```
+----------- SRAM -----------+
| arena[0] | arena[1] | ...  |   core n touches arena[n] only
+----------------------------+
```

The heap then stops being a location two cores write (2.1). There is no lock, and **any core may allocate at any time**. With newlib, point `_sbrk()` at the core's own arena, or give each core its own allocator. No new hook is needed; `PIF_CORE_ID()` is enough.

**Memory is freed by the core that allocated it**, because `free()` touches the metadata of its own arena. This is not a new constraint but a consequence of rule 4: where an object does not cross cores, neither does its memory. Which arena a pointer belongs to is one range comparison, so a debug build enforces it cheaply.

```c
PIF_ASSERT(pif_HeapOwner(p_mem) == PIF_CORE_ID());
```

**Less run time allocation is still better.** Split into arenas, each arena is smaller and fragments sooner. pif already has the means. `pifObjArray_Init()` takes a pool of `max_count` in one call, and every later Add and Remove hands a node out of that pool and back, so `s_tasks` and `s_timers` **never enter the heap, even as tasks are added and removed while the loop runs.** `pifDList_Add*`, `pifSList_Add*` and `pifBst_Add`, by contrast, call `calloc` per item; code that leans on those containers is better served by a fixed per-core pool.

| Order | Way | Note |
| --- | --- | --- |
| 1 | Take run time allocation away with a pool (`PifObjArray`) | the pattern pif already uses |
| 2 | One arena per core | allocate whenever, no lock |
| 3 | Shared heap with a lock | brings the blocking back; not recommended |
| — | Ask the leading core | not used |

This chapter does not apply to model B. The linker has split the heap there already, and each image has its own. Splitting the heap is a problem that follows from model A's property that the whole address space is shared.

## 5. Startup, shutdown and signals between cores

### 5.1 State in two layers

`pif_state` is one global today and also gates `pif_sigTimer1ms()`. It splits:

- `pif_state` — the state of the time base. Stays shared.
- `pif_core_hs[n].state` — whether that core's scheduler is ready to run. Per core, but kept in `PIF_SHARED` (4.2).

### 5.2 Startup order

```
core0 : pif_Init()  ->  pif_CoreBegin() (clear the slots)
core0 :                 PST_TIMER (the time base runs, the other cores are released)
core0 : start its own scheduler, create the rings between the cores, PIF_MEM_BARRIER()
core0 : affinity 0, create its own objects
core0 : launch the other core
core1 : start its tick source and its scheduler, create its own objects
core1 : pif_core_hs[1].state = READY -> wait for PST_RUNNING
core0 : see pif_core_hs[1]                    <- core 1's scheduler stands from here
core0 : affinity 1, create core 1's objects   <- where ownership is decided (4.5)
core0 : PST_RUNNING
both  : pifTaskManager_Loop()
```

What has to be finished before the launch is **the objects that reach the shared boundary and the decision of who owns what**, not every allocation. The other core may allocate at run time as well; 4.6 says on what grounds.

**Affinity is used after the other core has raised READY.** `pifTaskManager_Add()` puts the task in the `PifObjArray` pool of the target core, and what takes that pool is **that core's own `pifTaskManager_Init()`**. Reverse the order and one of two things happens: the add goes into a pool that is not there yet and fails, or a later `Init()` replaces everything that was added. Neither says a word.

`pif_CoreCheck()` is that boundary. READY goes up only after that core's `act_port_setup` and `act_app_setup` have both finished, so by the time core 0 sees it the other scheduler stands, and that core is waiting for the verdict rather than touching it further. Under launch shapes 2 and 3 the two setups run over each other, which is what makes this order matter.

> **Not using affinity at all is simpler.** Let each core create its own objects in its own `act_app_setup` and no boundary appears. Affinity is for creation that is tied across cores -- a task of core 1 that has to receive an object made by core 0 as its `p_param`.

In model B each image creates its own objects, and only the rings in shared memory and the exchange of `pif_core_hs` have to be ordered.

**Checking the numbers and the contract against each other.** Raising READY, each core writes **its own number and a signature of the shared contract** into its slot. Core 0 looks at both before it goes to `PST_RUNNING`.

- Are the N slots filled exactly once each? This catches a repeated number, a missing number and a core that never started.
- Do the signatures all match? This catches a disagreement over `PIF_CORE_COUNT`, over the configuration and over the pif version.
- Does the 1 us time each core wrote fit the order of the startup? Below.

The signature can be one constant mixing the pif version with the macros 2.2 says must agree. Where it does not match, `PST_RUNNING` is not reached. For a few bytes and a few lines it turns the "only the data is wrong" fault of 2.2 into one that stops the boot, and enforces what 2.2 can otherwise only declare.

**Checking the 1 us time source.** Raising READY, each core also writes `(*pif_act_timer1us)()`. Core 0 reads `t0` of its own in `pif_CoreBegin()` and `t2` just after it sees READY, and asks whether the `t1` the other core wrote falls between them.

```c
/* t0 : in pif_CoreBegin(),  t1 : written by the other core at READY,  t2 : just after READY */
if ((uint32_t)(t1 - t0) > (uint32_t)(t2 - t0)) {
    /* the time source is not shared -- PST_RUNNING is not reached */
}
```

The comparison is made with subtraction, so the 32 bit wrap does not break it. With a counter per core, the other core's value counts from its own startup and comes out below `t0`, which is where it is caught. Reading `t0` in `pif_CoreBegin()` rather than just before the launch widens the window by core 0's own setup, and a counter that starts from its own launch still falls below `t0`.

This catches **a different origin**. **A different rate** does not show in one reading, so the same comparison is made once more after the loops are running. It confirms at startup that the port has done what 3.1 asks; break it, and every timestamp compared across cores is meaningless, which quietly ruins the merge of chapter 7 and the `#time` of the VCD.

**The sign of life is pif's to raise.** The slot has to go on being refreshed for the rate check above to be possible a second time, and for a core that has stopped to show. Leave that to a task of the application or of the port, and it becomes **a guarantee that disappears quietly when someone forgets it**. So `pifTaskManager_Loop()` calls `pif_CoreReady()` every `PIF_CORE_HEARTBEAT_US`, 1 ms by default.

> What the slot means is **"this core is running its loop"**. Then the loop is what should say so. As a task the meaning and the means come apart, and a build that is missing that task looks whole and is wrong.

**The body of a secondary core is pif's too.** What happens between the reset vector and the loop is the same on every chip -- its own setups, READY, and the wait for the first core's verdict. Only the launch differs, so only the launch stays in the port and the rest becomes `pif_InitCore()`.

```c
BOOL pif_InitCore(PifActSetup act_port_setup, PifActSetup act_app_setup);
```

It runs the same pair of setups as `pif_Init()` on that core, raises `pif_CoreReady()` and waits for the verdict. **`TRUE` when `PST_RUNNING` goes up**, **`FALSE`** when the first core failed a setup of its own and `pif_Exit()` lowered `pif_state` to `PST_NONE` instead; it then tears its own scheduler down and lowers its slot.

> That last line is the point. A port writing this itself will reach for `pif_state < PST_RUNNING` as the wait, and `PST_NONE` is **0**, which is below `PST_RUNNING`. The core then stays in that loop for good when the shutdown comes, with its slot left standing for `pif_CoreStopped()` of 5.3 to wait on until it times out. Something every port could get wrong again belongs in one place.

**The shape of the launch differs from chip to chip, and the same code takes all four.** Model A does not mean the secondary cores all wake the same way.

| Shape | What wakes a secondary core | Example |
| --- | --- | --- |
| 1 Hand it an entry point | core 0 passes a function at run time | RP2350 `multicore_launch_core1()` |
| 2 All cores from reset | every core enters `main()` and branches on `PIF_CORE_ID()` | bare metal on many Cortex-A/R, RISC-V where every hart enters `_start` |
| 3 Hold and release | the secondary core spins on a flag in shared memory until it is let go | many AMP SoCs |
| 4 An RTOS thread | a thread pinned to each core runs the loop | FreeRTOS SMP, Linux SMP (9.4) |

Write for 1 alone and 2 and 3 break, because there a secondary core can run **ahead of core 0's own setup**.

- `pif_CoreReady()` calling `pif_act_timer1us` before it is wired is **a call through a null pointer**.
- A secondary core that writes its slot first has **that answer wiped** by a later `pif_CoreBegin()`, and core 0 then times out waiting for a core that has in fact arrived.
- The two setups overlap, so **allocations happen at the same time** -- what 4.6 arranged to avoid.

One place takes care of all three.

- `pif_CoreBegin()` is called by **`pif_Init()`, not by the port**, and before it raises `pif_state`, so every slot is clear before any core can go past.
- `pif_InitCore()` waits at its first line for `pif_state` to reach `PST_TIMER` before it starts a setup.

> The one line `pif_state = PST_TIMER` becomes **the gate**. Starting the time base and releasing the other cores are the same line, and clearing the slots is the line before it. Under 1 the gate is already open and the wait never spins; under 2 and 3 that wait is all it takes. The difference between the four shapes leaves the port.

`pif_Init()` opens the gate before it runs a single setup of its own, so the only way to stay at the gate is **a build that brought a secondary core up with no first core at all**.

One file covers the application's entry too. Under 2 and 3 the first line of `main()` branches on `PIF_CORE_ID()` and sends a secondary core to its own entry point; under 1 only core 0 ever reaches `main()` and the branch never runs.

```c
if (PIF_CORE_ID() != 0) {
    main_core1();
    return 0;
}
```

`pif_core_hs[PIF_CORE_ID()]` is an array index, so `PIF_CORE_ID()` has to be **contiguous from 0**. A value with the cluster mixed in, such as `MPIDR` on Cortex-A, is masked into shape in `pif_conf.h` (2.2).

### 5.3 Shutdown order

`pif_Exit()` today sets `pif_state = PST_NONE` and calls `pifTaskManager_Clear()`, which with a per-core scheduler **clears only its own.** Freeing a shared resource while the other core is still inside its loop breaks it. The order is:

```
ask to stop -> see that the other core has left its loop -> only then free
```

Startup and shutdown are **the only places that truly need a barrier**, and each happens once.

The slots of the startup serve here as well. No new channel is needed.

```c
/* the core conducting the shutdown */
pif_Exit();          /* lowers pif_state, waits for the others, then clears its own */

/* every other core - the application does nothing */
pifTaskManager_Loop();   /* sees pif_state down, clears its own and lowers its slot */
```

What matters is that the other core does not have to call `pif_Exit()`. **Being in the loop is itself the path by which it hears the request**, so the application needs no shutdown code of its own per core.

The wait in `pif_Exit()` is bounded by `PIF_CORE_STOP_TIMEOUT_US`, 100 ms by default. A core that has not come down by then has already failed, and waiting here forever would **take the sound cores with it.** Past the limit it leaves `E_TIMEOUT` in `pif_error` and goes on with the teardown.

### 5.4 Releasing a task across cores

**`pifTask_SetTrigger()` must not be called on a task owned by another core.** Two reasons.

```c
/* producer - pif_task.c */
p_owner->__trigger_time  = (*pif_act_timer1us)();
p_owner->__trigger       = TRUE;      /* published without a barrier */
p_owner->__trigger_delay = delay;     /* written after TRUE */
```
```c
/* consumer - pif_task_manager.c */
p_owner->__trigger_delay = 0;         /* the consumer writes the same word */
p_owner->__trigger       = FALSE;
```

First, `__trigger = TRUE` can become visible before `__trigger_delay` is stored, and the other core then releases the task with the old delay. Second, `__trigger_delay` is written by both sides, which is a data race. On a single core the consumer is the loop and the producer an interrupt, so it held by construction; with two cores it does not.

For the same reason `pifTask_SetCutinTrigger()`, `pifTask_Pause()`, `pifTask_Resume()` and deleting a task are not called across cores. `g_task_cutin` is per core, so a cut-in across cores has no meaning at all.

### 5.5 How to release instead

**Way 1, a doorbell (preferred).** A doorbell interrupt **runs its handler on the receiving core**, so `pifTask_SetTrigger()` is called by the core that owns the task and the familiar single core pattern, an interrupt setting a trigger, is kept. The only thing that crosses is the ring.

```
core1 : put into the ring -> PIF_MEM_BARRIER() -> doorbell the other core
core0 : doorbell handler (on core 0) -> pifTask_SetTrigger(receiving task, 0)
core0 : the loop runs the task and drains the ring
```

**Way 2, an inbox and a timer callback.** For a platform without a doorbell, or to spend no interrupt. Each core keeps an SPSC inbox of release requests and empties it at the head of its loop. The `PifEvtTaskTimer` contract of `pifTaskManager_AddTimer()` is "called every pass, usually finds nothing, returns TRUE only when it did work", which fits this exactly and keeps the load statistics right.

An interrupt between cores is **not a requirement**. A platform without one takes way 2.

### 5.6 Passing data

SPSC rings (`pifRingData`, `pifRingRecord`, `pifRingBuffer`) with `PIF_MEM_BARRIER()` around publishing and consuming. The producer never touches the other scheduler. No lock, no wait.

**At the same moment, and in what order.** Two cores may touch the ring at the very same moment. What decides is not interrupt against polling but **the same core against another core**. An ISR and a task were safe on one core not because one of them was an interrupt but because that core sees its own writes in its own order, and a doorbell ISR running on the other core is simply another core.

| The case | Safe? | On what condition |
| --- | --- | --- |
| One writes `head`, the other writes `tail` | safe | they are different words |
| One writes `head` while the other reads it | safe | where it is an aligned single machine word |
| One writes into the data area while the other reads from it | safe | the indices keep the ranges apart |
| Both cores write the same word | breaks | this is not SPSC |

An aligned 32 bit load and store is single-copy atomic, and so are 16 and 8 bit ones. The reader gets **the old value or the new one**, never a mixture of the two. `PifRingRecord` keeps to this with `volatile uint32_t` and `PifRingBuffer` with `volatile uint16_t`. What breaks is an index wider than a machine word: a 64 bit index on a 32 bit core goes out as two stores and tears.

**The problem is not simultaneity but order.**

```
producing core             consuming core
  data[head] = ...           h = head         <- sees the new value
  head = head + n            use(data[...])   <- sees the old one  (X)
```

A store buffer changes the order the writes reach the bus, and nothing in the standard stops a plain data write from being moved after a `volatile` one. On one core none of this shows; with two cores it does.

> **`volatile` is not a barrier.** It tells the compiler to go to memory every time, and says nothing at all to the bus or to the cache. Having found `volatile` enough on one core is the most dangerous habit to bring to a second.

So four things are kept to.

1. An index is an **aligned single machine word**.
2. An index is **read once**, into a local. Read twice, as in `if (head != tail) use(head);`, the two reads may differ.
3. `PIF_MEM_BARRIER()` before publishing and after consuming.
4. Placed in `PIF_SHARED`, non-cacheable (9.1). `volatile` does nothing about a cache.

**One ring is one direction.** A ring is not divided into a sending area and a receiving area. What is divided is not the area but **who owns which index**.

| | Owner | The other side |
| --- | --- | --- |
| `__head`, `__put_head` | the writer | reads only |
| `__tail` | the reader | reads only |
| the data buffer | shared | the indices keep the two apart, so the same byte is never touched by both at once |

Where both directions are wanted, there are two rings. `pifUart` is the example: `_p_tx_buffer` and `_p_rx_buffer` are two separate ring objects, not one ring cut in half.

**Rings and slots.** Not everything that crosses between cores has to be a ring. It turns on whether what is needed is every item or only the latest value.

| What is needed | What to use | How many |
| --- | --- | --- |
| Every item (log samples, commands, events) | a ring | one per flow |
| The latest value (attitude, battery, a state summary, a heartbeat) | a **slot** | **one, whatever the number of readers** |

A slot is a single-writer snapshot behind a version counter.

```c
typedef struct {
    volatile uint32_t version;      /* odd while it is being written */
    PifSnapshotData   data;
} PifSlot;

/* writing -- the owning core alone */
p_slot->version++;  PIF_MEM_BARRIER();
p_slot->data = src;
PIF_MEM_BARRIER();  p_slot->version++;

/* reading -- any number of cores */
do {
    v = p_slot->version;  PIF_MEM_BARRIER();
    dst = p_slot->data;
    PIF_MEM_BARRIER();
} while (v & 1 || v != p_slot->version);
```

The readers write nothing, so however many cores there are the slot stays one, and "no state two cores both write" holds unchanged. The torn date and time of 3.3 is solved the same way. A slot goes in `PIF_SHARED` as well.

**What `PifRingBuffer` may not do across cores.** Between cores, take `pifRingData` or `pifRingRecord`: neither has a conditional field, so neither is sensitive to the configuration. `PifRingBuffer` has two, so where it crosses the boundary, `PIF_NO_LOG` and `PIF_USE_RING_BUFFER_LOCK` must match in both images (2.2).

`PifRingBuffer` also has **three paths on which the writer moves `__tail`**. None of the three is used across cores.

| Not allowed | Why |
| --- | --- |
| `pifRingBuffer_ChopsOffChar()` / `ChopsOffLength()` | the writer moves the tail when the buffer fills |
| `pifRingBuffer_SetHead()` | moves the tail where the head runs over it |
| `pifRingBuffer_MoveHeadForLinear()` | the same |

Leave the chop-off policy at its default, none. pif offers `PIF_USE_RING_BUFFER_LOCK` for these paths, but a lock held across cores breaks the "no lock" of this design.

**Placing them.** Rings and slots are placed with `PIF_SHARED` (9.1). On a chip with a data cache that region has to be non-cacheable or hardware coherent, and the head and the tail are kept `PIF_CACHE_LINE` apart. Keep them clear of the other core's stack.

**Finding damage.** What corrupts shared memory is almost always software: a neighbour's stack running over, an array written past its end, a DMA writing to the wrong address, a breach of who owns what. An SRAM soft error is negligible at ground level. A checksum misses the commonest of these, a damaged index, and is useless against a missing barrier, so none is used (5.7). Three cheap things are used instead.

- **Checking the invariants** — the consumer asks whether `tail <= head <= tail + size` and whether the record's length lies inside the buffer. That catches a damaged index exactly, for a few comparisons.
- **A canary** — a magic word at each end of the ring buffer. Anything that runs over it shows at once, and points straight at the cause.
- **The MPU and bus access control** — 8.1. The MPU sits on the CPU side and **does not stop a DMA**. Where the chip offers access control per master, lock the shared region with that instead.

**Topology from three cores on.** Joining every pair of cores in both directions makes `N(N-1)` rings. That is not done.

| N | Every pair | Star | Pipeline | Fan-in (per service) |
| --- | --- | --- | --- | --- |
| 2 | 2 | 2 | 1 | 1 |
| 3 | 6 | 4 | 2 | 2 |
| 4 | 12 | 6 | 3 | 3 |
| 8 | 56 | 14 | 7 | 7 |

Only "every pair" grows with the square; the rest are linear. And what decides the count is not the number of cores but **the number of data flows**. Design the flows first and hang the rings on them.

- **Fan-in** (N producers, one consumer): N rings merged by time. Chapter 7 is already this structure with `buffer[PIF_CORE_COUNT]`, and from three cores on the merge becomes k-way (9.4).
- **Fan-out** (one producer, several readers): not one ring per reader. One slot, as above.
- **Anything else**: join the pairs that actually talk, and no others.

**No MPSC ring.** Several producers on one ring cut the count to one, but the head then needs an atomic compare and swap, and two cores write the same word. The "no lock, no shared write" of this design goes with it. N SPSC rings cost more memory and are cheaper and easier to audit.

### 5.7 What a record looks like

**No communication protocol between cores.** Shared memory is not a link. There is no line, so everything a link needs is of no use here, and reaching for pif's existing framing pays for all of it and gains nothing.

| What a link needs | Between cores |
| --- | --- |
| A checksum, a CRC | Not used. Nothing is damaged in transit here, and a checksum misses the faults that do happen (a damaged index, a missing barrier) while giving the false comfort of having passed. The defence is the damage finding of 5.6 |
| Escaping, a sync byte | Of no use. This is not a byte stream; the indices mark the boundaries |
| An ack, a retransmission | Of no use. A loss is not a failed transfer but a full ring, and size is what answers it |
| Back pressure, flow control | **Not allowed.** A producer that waits stops every task on its core (5.4) |
| Negotiating a version | Of no use. The contract signature of 2.2 settles it once, at startup |

What is settled instead is the shape of a record. There are six rules, and pif already has the means for four of them.

**1. One kind of record per ring.** With a ring per flow a record needs no kind tag. Its length comes from the `PifActRingRecordSize` callback given to `pifRingRecord_Init()`, so there are no framing bytes either. Only where one path has to carry several kinds is a kind written into the record. The sink of 7.3 is that case, and there the units of the recorder, the trace and the capture are already told apart by their own format marks (PDR, PST, PPC), so nothing new has to be tagged.

**2. A record is published whole.** Barriers are not enough: where the head moves a byte at a time, the consumer reads a record that is half written. `pifRingRecord` ties the moment together with `pifRingRecord_SetOpen()` → `Append()` → `Close()`, and `PifRingBuffer` with `BeginPutting()` → `CommitPutting()`. Across cores they are not optional.

**3. A loss is made visible to the consumer.** `_lost` of `pifRingRecord` is a number on the producer's side; the consumer has no way to know its stream has a hole in it. So **the first record after a loss says that there was one.** Losing data quietly is not allowed. It is why chapter 7 gives `pifCollectSignal` a `drop_count` per core, and the merged stream should still say which core lost what.

**4. Size is worked out and then watched.** With no back pressure, size is the only defence.

```
ring size >= worst burst x the consumer's period
```

`_peak` of `pifRingRecord`, the most bytes the ring has held, has to be readable while the firmware runs. A size nobody measured overflows only when the system is busiest.

**5. The timestamp is taken where the record is produced**, not where it is consumed. It is what makes the merge of chapter 7 work, and why 3.1 wants the 1 us counter shared. Taken at consumption, the records of two cores fall into the order of the consumer's task period instead.

**6. The layout.** A record is defined in fixed-width types (2.2).

| Not allowed | Why |
| --- | --- |
| Bitfields | Laid out differently by different compilers |
| An `enum` as a field | Its size is up to the implementation |
| A pointer | Only in model A, where what it points at is in `PIF_SHARED` and ownership moves with it. The side that handed it over does not touch it again |

Alignment is given by the `align` argument of `pifRingRecord_Init()`. On a heterogeneous model B (M7 with M4, say) take the natural alignment of the wider core, and on a chip with a cache `PIF_CACHE_LINE` of 5.6 applies on top.

## 6. What the split gives and what it asks for

### 6.1 A realtime task per core

`pifTask_CheckParam()` in `pif_task.c` allows one `TM_REALTIME` task in the whole system. Once `g_realtime_task` is per core, **each core can hold one.**

Beyond that, a long task on the other core can no longer push out a realtime task, so the priority that the guard and the lapse count defend today holds physically. This is where two cores pay off most.

### 6.2 Statistics across cores

Dynamic load balancing is a non-goal of 1.2, which makes **the placement a decision a person takes**. The more a design leaves balancing to a person, the more it owes that person numbers to look at: placing by hand without measuring is guessing. Deciding with `pifTaskManager_SetTarget()` of 4.5 what goes where needs something to decide on.

**Measuring costs nothing.** With `s_idle_stat`, `s_timer_load`, `s_isr_load10` and `s_guard_lapse_count` moved into `PifCore` by 4.3, the per-core statistics appear by themselves. What is missing is **a way to see them**. `pifTaskManager_Print()` prints its own core only, so with the command console on one core the other core's numbers are never seen.

**The channel is a slot.** Statistics are not every item but the latest value, which is what the slot of 5.6 is for. Each core updates its own slot as its one-second window closes, and whichever core takes the command reads them all into one table. Nothing new is needed, and however many cores read, there is one slot per core.

**The list does not come over a slot.** The figures do, the task list does not. What `pifTaskManager_Print()` reads is that core's `PifObjArray` pool and its `PifTask` objects, memory the owning core is updating and relinking as it goes, and memory that 4.2 keeps in the cache. Read from another core it gives torn figures, or a link that breaks under the walk. Under model B there is not even an address for it.

So when the list is wanted, **that core is asked to print it.** The request crosses on a slot of 5.6, that core calls its own `pifTaskManager_Print()`, and the lines come back over the log ring of 7.2. All that crosses is one request number and lines that are already formatted, which holds under both models and, unlike a core argument on `pifTaskManager_Print()`, changes nothing in pif.

> Figures over a slot, lists on request. What separates them is **whether one word can hold the snapshot** (5.6).

```c
typedef struct {
    volatile uint32_t version;
    uint32_t window_end_us;   /* when these numbers were taken, shared 1 us */
    uint8_t  task_load;
    uint16_t isr_load10;
    uint8_t  idle_ratio;
    uint16_t guard_lapse;
} PifCoreStat;

PIF_SHARED PifCoreStat pif_core_stat[PIF_CORE_COUNT];
```

`window_end_us` is carried for a reason. The one-second windows of the cores do not line up, so without it the numbers put side by side are **loads from different moments**. The time source being shared (3.1), this value compares directly across cores.

**What is new is not the load split per core.** That is one number cut in two. What is new is the state **between** the cores.

| What is shown | What it says | Where it comes from |
| --- | --- | --- |
| The cores' loads side by side | Whether the placement leans to one side | the per-core statistics, at no extra cost |
| How full a ring got | Whether the size is right, whether it nearly overflowed | `_peak` (5.7, rule 4) |
| How much was lost | Whether it did overflow | `_lost`, `drop_count` (5.7, rule 3) |
| **The lag between cores** | How long production to consumption took | one subtraction |

The last of them needs nothing new carried. The record holds the timestamp of where it was produced (5.7, rule 5) and the time source is shared (3.1), so the consumer taking `now - the record's time` has the lag between the cores. Near the consumer's task period it is healthy; well beyond it, the consuming core is falling behind.

**The four are read together.** Going by the load alone leads to the wrong fix on the first and third rows below.

| What is seen | What it means |
| --- | --- |
| Low load, a ring that fills up | The consumer's period is too long. Nothing to move between cores |
| High load with losses | Really overloaded. The placement has to change |
| Both low, the lag large | The release path: a doorbell that does not fire, or the polling period of an inbox (5.5) |

The output is two tables, one for the cores and one for the rings.

```
Core  Load   ISR   Idle  Guard   Age
   0   62%  3.1%    35%      0   12us
   1   21%  0.0%    78%      0   48us

Ring          Dir    Use  Peak  Lost   Lag avg/max
log           1->0   14%   61%     0   240us / 1.9ms
cmd           0->1    0%    3%     0    11us / 90us
telemetry     1->0    --    --     0   -- (slot)
```

`Age` is the time since `window_end_us`. Where the other core has stopped, its Age keeps growing, so **that its numbers are not to be believed shows at once.**

**Take that subtraction as signed, and refuse a slot nothing has written.** The reader takes its own reading before it reads the slots, so a window the owner closes in between lands *ahead* of it and an unsigned subtraction reports an age of over 4000 seconds instead of zero. The windows of two cores sit a fixed distance apart -- they start from each core's own `pifTaskManager_Init()` and run on the one shared source -- so a reader whose period is a multiple of the window sits on that boundary every single time, and a difference of a few hundred microseconds in how the cores came up decides whether it reads a sane age or a wrapped one. For the same reason `pif_CoreBegin()` clears the load slots, shared memory outliving a warm reset otherwise, and `version == 0` marks a core that has not closed its first window: that is refused rather than answered, since an age taken from a window that was never measured is not a smaller error than a wrapped one.

It costs little. Collecting is core-local and adds nothing; sharing is one slot per core, written once a second. Reading is a retry loop, but with a write a second the retry effectively never happens. With `PIF_CORE_COUNT` at 1 the slots and the loop over cores disappear and the output is what it was, and in a build without `PIF_USE_TASK_STATISTICS` all of it goes.

## 7. Services that are one of a kind

The services that must be one of a kind are `pifLog`, `pifCollectSignal`, and `pifRecorder`, `pifTrace` and `pifCapture` together with the `PifMonitorSink` they share. All of them have the three layers of 2.3 and all take the same answer — replicate layer 2 per core and keep layer 3 single.

### 7.1 pifCollectSignal

`_putRecord()` writes into one ring today, and on overflow `_dropOldest()` **moves the tail from the writer side**. With two writers that does not stand.

Split the struct three ways.

```c
typedef struct StPifCollectSignal
{
    /* --- shared, read-only after init --- */
    PifCollectSignalChannel *p_head;      /* the channel list and __index */
    PifCollectSignalScale    scale;
    const PifCollectSignalSource *p_source;
    ...
    /* --- per core --- */
    PifRingBuffer buffer[PIF_CORE_COUNT];
    uint32_t      drop_count[PIF_CORE_COUNT];
    /* --- the consumer, on PIF_COLLECT_SIGNAL_CORE --- */
    PifTask *p_task;  uint8_t stage;  uint32_t last_time;  ...
} PifCollectSignal;
```

One line changes in `_putRecord()`, to `&s_collect_signal.buffer[PIF_CORE_ID()]`. Every caller of `pifCollectSignal_Put()` stays as it is and a module never learns which core it runs on. `_dropOldest()` becomes writer-local again, so the contention on the tail goes with it. The per-core buffers are `PifRingBuffer`, so in model B the agreement of 2.2 binds here.

**One core consumes.** `PIF_COLLECT_SIGNAL_CORE` names it. It is the counterpart of `PIF_LOG_CORE` and defaults to 0 the way that one does, but which core it is belongs to the board (2.2). `pifCollectSignal_InitHeap()` and `pifCollectSignal_InitStatic()` make the transfer task, so they are that core's to call and fail with `E_WRONG_CORE` anywhere else — `pifCollectSignal_Clear()` has to take that task down later and `pifTaskManager_Remove()` refuses a task of another core (8.2), so a consumer standing on the wrong one would never come down. `pifCollectSignal_Init()`, which makes no task, is not restricted.

**Without a backend it has to be the log core.** The dump then leaves through `pifLog`, and the transfer task holds the log back (`pifLog_Disable()`) and reads its drop count to know whether a pass got through. Both belong to the log core (7.2), so there the two have to be the same, and `pifCollectSignal_Start()` refuses with `E_CANNOT_USE` when they are not. Attach a backend and the two are free of each other.

**The buffer size is divided.** The `size` given to `Init*()` is the whole of it and each core gets `size / PIF_CORE_COUNT`. One core's share needs 21 bytes at the least, so the whole needs `21 × PIF_CORE_COUNT`.

**Merging.** A VCD needs its `#time` lines to rise, so taking from the two rings in turn would break the file. Each pass compares the record at the head of every core's ring and takes **the single oldest of them**.

When the merge runs is what lets it do that. The transfer task runs only in `CS_STEP_PRINT`, and by then the capture has stopped. **Every ring holds all it ever will.** An empty ring is passed over, and the dump ends when they are all empty.

> **A live stream would be the opposite.** Passing over a quiet core's empty ring would let an older record arrive after a newer one had already been emitted. There the emission has to stop at a watermark — the least of the per-core last record times — and wait for the quiet core, and a **heartbeat marker** per core, one record carrying the current time from a 1 ms callback, is what ends that wait. The implementation does not take this road. It only dumps a capture that has stopped, so there is nothing to wait for, and **a wait would let one quiet core keep the dump from ever ending.**

**The rest.** Registering a channel assigns `__index`, which fixes the order of the VCD header, so all registration ends before the other core starts. The backend hook `p_backend->evt_change` is called straight from `Put()`, so a configuration with a backend needs that backend to be core aware too.

### 7.2 pifLog

A problem comes before the shared buffer. `pif_log.c` carries this comment:

```c
// Copies the piece at pos into s_piece. Called with interrupts off, since a print may push it out.
```

`s_piece` is a **shared scratch buffer** holding the piece being given out, and the only thing guarding it is interrupts being off. That is void on two cores: the other core merely calling `pifLog_Printf()` can push out the piece being read. For the same reason the consistent clock read of `_makePrefix()` tears against the tick of the other core (3.3).

**L1, one core calls pifLog. This is what pif does.** The other core's lines go into a per-core `pifRingRecord` as **a timestamp and the text**, and the owning core takes them out and prints them with the prefix. Lines vary in length, which is what `pifRingRecord` is for. The formatting is paid by the producing core, and **the clock read and `s_piece` stay on one core**, which settles 3.3 and the scratch contention at the same time.

The modules are untouched. `pifLog_Printf()` may be called from either core; the fork is inside the function.

```c
if (PIF_CORE_ID() != PIF_LOG_CORE) { /* format the text and put it in this core's ring */ }
```

**L2, a log buffer per core. Not used.** `_store()` would write into the buffer of `PIF_CORE_ID()` and the drain would merge the way 7.1 does. Leaving the modules alone was its argument, and L1 leaves them alone too, so that argument is gone. What decides it is that **the log buffer holds prefixes already turned into text, not timestamps.** Giving the merge a key would mean a new time field on every piece, and then the `console_direct` and `PIF_LOG_COMMAND` paths would have to be split per core as well. There is no reason to merge a command console.

Either way the UART object belongs to the core that owns the log (`PIF_LOG_CORE`, 2.2). That core has no reason to be core 0.

**The core goes in the prefix.** The lines of both cores come out on one timeline, and where it cannot be seen which line came from which core, following what happened is hard. The format does not ask for it: the record layout is unchanged (5.7 rule 6) and the time is shared, so the ordering is right already. It is purely for the person reading, and **it was judged worth more than it costs.**

| | What it gives | What it costs |
| --- | --- | --- |
| Put it in | Every line shows where it came from | One byte a line, and the text parser of the PC tool |
| Leave it out | Nothing changes | Hard to trace a cause through a mixed log |

**It is one character in the prefix and no more.** The producing core's number need not travel in the record. The ring is per core, so **the consuming core already knows which ring it drained.** `_makePrefix()` is the one place that builds a prefix and the owning core runs it, so one more character there is the whole change. No new field, no new format.

Put it **right after the type character.** `_makePrefix()` ends the prefix with `' '`, the type character and `' '`, so one more character lands where the parser of a PC tool already looks and **no rule for finding it is added.**

```
now        : ... 12:34:56.789 I body
multicore  : ... 12:34:56.789 I0 body
```

With `PIF_CORE_COUNT` of 1 no digit is added, because the output of a single core build has to match what it is now down to the character (1.1). The digit is the same number as the `core<N>/` prefix on a `pifCollectSignal` channel name, written differently.

**There is no setting to turn it off.** Splitting the prefix in two would make every PC tool read both forms, and saving the one byte buys nothing. The log of a multicore build **always** looks like this, so a parser needs to know only the number of cores.

**The drain works the way 7.1 does.** It takes the oldest line that is there and passes over an empty ring; neither waits for a quiet core, since holding one core's line until another core happens to log would stop the log for as long as that core stayed quiet. The one difference is that this drain never ends: a capture stops and its dump runs out, while a log is **watched as it comes** and keeps going. The lines of one core keep their order among themselves, and the core digit in the prefix says where each came from.

**The release is method 2 of 5.5.** So that no doorbell is required, the log core looks at the rings in a timer callback at the start of each pass. The contract of `PifEvtTaskTimer` — called every pass, usually with nothing to do, counted only when it did work — is made for this.

**Loss and size are made visible.** A line that finds no room is **dropped.** Making the caller wait would turn the log into a channel that can stop a core (5.4). What is owed instead is the loss count and the high water mark of each core, readable from outside (5.7 (3), (4)).

```c
uint32_t pifLog_RemoteLost(uint8_t core);
uint32_t pifLog_RemotePeak(uint8_t core);
```

**The first byte of a record must not be zero.** `pifRingRecord` marks the filler at the end of its buffer with a first byte of zero, so a field that can be zero at the front makes that record read as filler and **rewinds the ring.** Put the timestamp first and it breaks only when the low byte happens to be zero, which is the kind of fault that is hard to find. Put a kind byte that cannot be zero at the front. The type cannot do that job: `LT_NONE` is zero.

### 7.3 Sinks and adapters

The diagnostic services are several producers coming together into one sink.

```
pifLog ───────────pifRecorderLog──┐
pifCollectSignal ───pifRecorderCs──┤
                                   ├── pifRecorder ──┐
pifTrace ──────────────────────────────────────────┤
pifCapture ────────────────────────────────────────┤
                                                    └── PifMonitorSink ── UART / SD / NOR
```

A sink takes **whole units and nothing else.** That is the same contract as 5.7 rule 2, which makes it a fitting place to put a core boundary.

**The number of sinks sets the placement** (2.3).

| Sinks | Placement | Note |
| --- | --- | --- |
| 1 | One core consumes, any core produces | The default. One timeline |
| 2 or more | Each sink on its own core | The recorder on SD, the trace on a UART |
| One per core | No path between cores | The files split as many ways as there are cores |

**Gathering into one is the default.** The time source is shared (3.1) and the merge of 7.1 is there, so the logs, the signals and the trace of both cores **come out of one file in time order.** That is the most useful property to have on a multicore part, and files split per core are hard to line up afterwards. Keeping one `PifMonitorInfo` and one `PifMonitorBoot`, so a tool can tie the files of one boot together, was meant for the same thing. In return that core carries the formatting and the sending, and one more step of delay between cores appears, which is measured as `Lag` in 6.2.

**Put the adapter on the consuming side.** `pifRecorderLog` and `pifRecorderCs` are the adapters that plug a service into a recorder. When the log and the recorder sit on different cores, the adapter straddles the boundary.

```
(X)  producing core : pifLog -> pifRecorderLog -> [the recorder object across the boundary]
(O)  producing core : pifLog -> a per core ring -> | -> consuming core : pifRecorderLog -> pifRecorder
```

An adapter on the producing side touches the recorder object across the boundary, which chapter 8 does not allow. On the consuming side the only thing that crosses is one record.

**Split the global hooks per core.** `pif_act_marker` is one hook for the whole system, and what it leads to is `s_p_marker_owner` in `pif_recorder_cs.c` and `s_p_owner` in `pif_trace.c`. Whichever core marks a marker, it goes into an object owned by one core, which chapter 8 does not allow as it stands. Either make the target a per core array chosen by `PIF_CORE_ID()`, or put the marker into a per core ring and let the consuming core plug it in. The latter is the same shape as the adapter rule.

### 7.4 Every mutable file scope singleton

| Singleton | Where | Treatment |
| --- | --- | --- |
| `s_log`, `s_piece`, `s_minute` | `core/pif_log.c` | L1 or L2 of 7.2 |
| `s_collect_signal` | `monitor/pif_collect_signal.c` | 7.1 |
| `s_act_param` | `monitor/pif_monitor.c` | Set only at init. Safe to share |
| `s_p_marker_owner` | `monitor/pif_recorder_cs.c` | **The target of the marker hook.** 7.3 |
| `s_p_owner` | `monitor/pif_trace.c` | The same |
| `s_basic` | `interpreter/pif_basic.c` | Fixed to one core. No split needed |
| `s_user_char_count` | `display/pif_fnd.c` | Changes only at init; register on one core |
| Other `s_*` | vl53l1x tables, rc522 and mpu6500 ops | All `const`. Safe to share |

**Every service that takes input from both cores is handled by the same pattern** — one buffer becomes N per core, merged by time. `pifLog` and `pifCollectSignal` are such services, and the recorder, the trace and the capture that share a sink take the same shape in 7.3. There is no new mechanism to build.

N rings cost N times the memory. The capture buffer is the large one; size it per core against the SRAM left.

## 8. Not allowed

- Calling `pifTask_SetTrigger()`, `SetCutinTrigger()`, `Pause()`, `Resume()` or a delete on a task another core owns (5.4)
- Sharing one I2C, SPI or UART bus object between cores
- Promoting `pif_act_irq_disable` to a global spinlock. Every critical section would become a lock across cores, with the contention and the deadlocks that brings. The answer is to leave nothing shared, not to widen the lock
- A counter inside a core as the 1 us time source (3.1)
- **Placing a shared ring in cacheable memory.** Place it with `PIF_SHARED`, in a non-cacheable or hardware coherent region (9.1)
- Allocating from a shared heap on both cores, without an arena each (4.6)
- Back pressure on a transfer between cores. A producer that waits stops every task on its core (5.7)

### 8.1 How each is enforced

What is not allowed does not stay a declaration. Four of the seven above can be stopped in code; the other three have to be seen to in the design and in the port.

| Not allowed | How it is stopped | What it costs |
| --- | --- | --- |
| A call that touches another core's task | `pifTask_IsMine()` → `E_WRONG_CORE` (8.2) | one check per call |
| A bus object shared between cores | No automatic check. Ownership is settled once by the affinity of 4.5 and confirmed in 10.1 | design |
| `pif_act_irq_disable` as a global spinlock | No automatic check. Seen to in the port | porting |
| A counter inside a core as the 1 us source | At the startup handshake each core writes the value it read into its slot and core 0 compares them (5.2). With a counter per core the values do not agree | once, at startup |
| A ring in cacheable memory | Compare the buffer's address against the `PIF_SHARED` range the linker gives | at Init |
| Both cores allocating from a shared heap | `pif_HeapOwner()` (4.6) | once per free |
| Back pressure between cores | No automatic check. Seen to by the rules of 5.7, with `_peak` watched to get the size right | design |

**Three of the checks decide ownership by an address range** — the heap of 4.6, the ring placement of 5.6 and the task of 8.2. They work the same way, so one of them serves for all three. All are a few comparisons, and all may be left to a debug build.

### 8.2 Checking who owns a task

The first item costs almost nothing to stop. Write the owning core into the task. Where `PIF_CORE_COUNT` is 1 the field and the check both disappear, so a single core build pays nothing (1.1).

```c
/* pif_task.h */
#if PIF_CORE_COUNT > 1
    uint8_t __core;     /* the owning core, filled by pifTaskManager_Add() from the target of 4.5 */

BOOL pifTask_IsMine(PifTask *p_owner);      /* __core == PIF_CORE_ID() */
#else
#define pifTask_IsMine(p_owner)     TRUE
#endif
```

The check goes on the first line of every function that changes the state of a task. How it refuses depends on what the function returns.

| Function | Returns | Refusal |
| --- | --- | --- |
| `pifTask_SetTrigger()` | `BOOL` | `FALSE` and `pif_error` |
| `pifTask_SetCutinTrigger()` | `BOOL` | `FALSE` and `pif_error` |
| `pifTask_Pause()` / `Resume()` | `void` | `pif_error` alone, and nothing is done |
| `pifTaskManager_Remove()` | `void` | the same |

The ones returning `void` have no way to tell the caller, so `pif_error` is the only trace they leave. One new code (`E_WRONG_CORE`) carries it.

**The check passes the right pattern of 5.5.** A doorbell interrupt runs on the core that receives it, so the `pifTask_SetTrigger()` its ISR calls is called on the owning core and goes through. One line separates what 5.4 forbids from what 5.5 asks for.

**It can also be done without the field.** A task lives in the `PifObjArray` pool of its core's scheduler, and the pool is one contiguous allocation. Which pool a pointer falls in is therefore a range comparison, the same trick as `pif_HeapOwner()` in 4.6. It costs no memory at all and one comparison per core instead.

**Model B does not need it.** The tasks live in each image's own `.bss` and not in shared memory, so there is no way to form a pointer to another core's task. The linker has stopped it already. This is a model A device, and it moves what 2.2 calls "in model A the split holds by discipline alone" out of discipline and into code.

**A stronger form.** Each core has an MPU of its own (9.1), so a debug build that marks the other core's scheduler pool inaccessible has the hardware refuse rather than a check. The pools have to be laid out on MPU region boundaries and the regions are few, which makes it awkward to leave on; as a one-off confirmation that the split holds, it is cheap.

**What it does not catch.** The check sees only calls that touch a task object. The rest of the list — a bus object shared between cores, a task body reaching for an object the other core owns — goes past it. Those are for the verification of 10.1 and for giving ownership out carefully in the first place.

## 9. Platform requirements and mapping

### 9.1 What the chip has to offer

This design asks five things of a platform, and all of them are settled in `pif_conf.h` and the port. No chip specific code enters the pif core.

1. **A free running counter every core can read.** A timer peripheral on the shared bus, not a counter inside a core (3.1).
2. **A periodic interrupt source per core**, to give each core its own 1 ms tick (3.2). A counter inside a core serves here.
3. **Shared memory that is coherent between cores.** See below.
4. **A memory barrier instruction.**
5. **A way to tell the cores apart**: a register, or a compile time constant in model B.

An interrupt between cores (a doorbell) is not among them. Without one, way 2 of 5.5 polls an inbox instead.

**Chips with a data cache.** Where there is no data cache (RP2350 and many other Cortex-M0 and M33 duals) shared SRAM is coherent by itself and only the reordering of the compiler and the store buffer has to be stopped. **On a core with a data cache that does not hold.**

- A Cortex-M7 has a D-cache and is not hardware coherent with the M4 beside it (STM32H755 and the like).
- A Cortex-A cluster is coherent inside itself, but not with a companion R5F or M4.
- The TI R5F and the M7 of an i.MX RT carry caches as well.

The answer is **not** cache maintenance on every access: a maintenance operation per record would take away what the ring is for. As AMP practice has it, **it is solved by placement.**

- `PIF_SHARED` — put the rings and the shared state in an MPU non-cacheable region, or a hardware coherent one.
- `PIF_CACHE_LINE` — keep the head and the tail in different cache lines. Left in one line the two cores ping-pong over it (false sharing) and the throughput of the ring falls sharply. On a chip without a cache it is 0 and the padding disappears.

### 9.2 Deciding whether a chip fits

Five questions settle it.

1. Is there a free running counter every core can read? (a peripheral, not a counter inside a core)
2. Can each core be given a periodic interrupt source of its own?
3. Is there shared memory that is coherent, or that can be marked non-cacheable?
4. Is there a memory barrier instruction?
5. Is there a way to tell the cores apart? (a register, or a compile time constant in model B)

Five times yes and the design applies.

### 9.3 Mapping examples

| Need | RP2350 | STM32H755 (M7+M4) | ESP32-S3 |
| --- | --- | --- | --- |
| Deployment model (2.2) | A | B (dual bank flash splits the images) | A |
| Shared 1 us counter | `timer_hw->timerawl` | TIM2 (D2 domain, both cores) | systimer |
| Per-core 1 ms tick | An alarm of TIMER0 and TIMER1 | The SysTick of each core | CCOMPARE inside each core |
| `PIF_CORE_ID()` | `sio_hw->cpuid` | A compile time constant (separate images) | PRID |
| `PIF_MEM_BARRIER()` | `__dmb()` | `__dmb()` | `memw` |
| `PIF_SHARED` | Not needed (empty) | SRAM4 (D3), marked non-cacheable in the M7 MPU | Internal SRAM |
| `PIF_CACHE_LINE` | 0 | 32 (M7 D-cache) | 0 (internal SRAM is reached directly) |
| Interrupt between cores | A doorbell | HSEM and EXTI | A crosscore interrupt |

**The board for model B is the NUCLEO-H755ZI-Q.** It is a Nucleo-144 with an ST-LINK on it, so the toolchain, the HAL and the port structure of `nucleo_f767zi` in `pif-example` carry straight over. Everything model B has to prove is on this board.

- The M7 has a D-cache and the M4 does not, so the two are **not hardware coherent**. Unless `PIF_SHARED` is marked non-cacheable in the MPU it does not work. This is the combination that exercises the cache part of 9.1, which RP2350 cannot test at all.
- The flash is split in banks, the M7 booting from 0x08000000 and the M4 from 0x08100000, so separate images come naturally.
- At startup the M7 initialises first and the M4 waits on a HSEM until it is released, which answers one for one to the `pif_core_hs` handshake of 5.2.

The NUCLEO-H745ZI-Q carries the same silicon but shows signs of being discontinued, so take the H755.

On a RISC-V core, `PIF_CORE_ID()` is the standard CSR `mhartid` and `PIF_MEM_BARRIER()` is `fence`. On a Cortex-A, `MPIDR` and `CNTVCT`, whose count the architecture keeps common to the cores.

### 9.4 Watch out for

- **The cost of reading the shared timer.** `act_timer1us` is called every pass of the loop. Where the shared timer sits across a bus bridge that read is expensive. It is not a matter of correctness, but it belongs on the list of things to **measure when porting**.
- **Record layout between unlike cores.** In model B two images pass the same record, and a difference of ABI can move its fields. Define it with fixed width types and explicit packing (2.2).
- **More than two cores.** With `PIF_CORE_COUNT` of N the fan-in is N rings and the merge is k-way. It grows linearly, so a handful of cores is fine; with many, look at the merge cost of 7.1 again.
- **Under an RTOS.** On Linux SMP or FreeRTOS SMP this holds as it is, with a pif loop in a thread pinned to each core. The verification setup of 10.1 is exactly that.
- **Writing the flash on RP2350.** It stops XIP, so the other core must be held, and the 1 ms ticks missed in that time leave the cumulative ms behind. Derive ms from the hardware timer instead of counting ticks, or resynchronise after the write. If the other core's stack sits in a SCRATCH bank, keep the shared rings clear of it.

## 10. Order of work

1. **A single core port.** The same as any existing port: `act_timer1us`, a 1 ms tick, `pif_act_irq_disable/restore`, the GPIO and UART `act_*`. The pif core is untouched.
2. **Introduce `PIF_MEM_BARRIER()` and `PIF_SHARED`**, empty by default with `PIF_CACHE_LINE` at 0, at the publish and consume points of the rings between cores and in their placement. A single core build is unaffected.
3. **Introduce `PifCore`** (chapter 4). Confirm first that `PIF_CORE_COUNT=1` matches the previous behaviour and code size. Skip this step where only model B is wanted.
4. **Partition with `PIF_CORE_COUNT=2`**: the startup and shutdown of chapter 5, the affinity, and the rules of 5.6 and 5.7 for what crosses.
5. **Split the single services** (chapter 7). Take `pifCollectSignal` first: the structure is simpler and seeing the signals of both cores on one timeline shows the value at once. The log comes next, and the time slot of 3.3 has to be in place first: that is what lets a producing core read, without tearing, the time it is to send. Where a sink is in use, settle the adapter placement and the split of `pif_act_marker` at the same time (7.3).
6. **Enforce it** (chapter 8). Put `pifTask_IsMine()` and the three address-range checks into the debug build, and let them say whether the earlier steps really hold.

### 10.1 Verification

This can be checked on a desktop port before any hardware. Set `PIF_CORE_COUNT=2`, define `PIF_CORE_ID()` as a thread local, and let two threads each run `pifTaskManager_Loop()`. If the partitioning does not hold, it breaks here first.

**Something comes before the threads.** Make `PIF_CORE_ID()` an ordinary variable and play the two cores one after the other, and the test gives the same answer on the same input every time. A task that ran on the wrong core, or a clock counted twice, shows at **the line that did it**, and no timing has to be hit to reproduce a failure. Threads come afterwards, to look at barriers and caches. `pif/test/core/test_pif_multicore.c` works this way.

What to check:

- A `PIF_CORE_COUNT=1` build matches the code size and the behaviour from before the change
- **The clock runs at one times speed.** `pif_cumulative_timer1ms` and `pif_datetime` do not advance as many times too fast as there are cores (3.2)
- **The `PIF_ID_AUTO` IDs of objects made on either core do not collide** (4.4)
- Neither loop can see the other's tasks
- Per-core statistics (load, block time, ISR) are collected separately
- Startup and shutdown complete in order, and nothing is freed until the other core has left its loop (5.3)
- **The startup holds in all four shapes.** `pif_Init()` clears the slots before it raises `pif_state`, and a secondary core that ran ahead waits at the gate of `pif_InitCore()` (5.2)
- `#time` rises monotonically in the VCD of `pifCollectSignal`, and **the dump of a capture only one core put changes into comes to an end** (7.1)
- The consumer init (`pifCollectSignal_InitHeap`/`InitStatic`) called from a core other than `PIF_COLLECT_SIGNAL_CORE` fails with `E_WRONG_CORE` (7.1)
- The shared rings lie in the `PIF_SHARED` region, head and tail in different cache lines, on a chip with a cache
- A call that touches another core's task is refused with `E_WRONG_CORE` (8)
- The statistics command, given on one core, shows the load and the rings of every core, and the `Age` of a stopped core grows (6.2)
- Markers made on either core all reach the same sink, and no adapter straddles the boundary (7.3)
- The date and time read on any core does not tear at a second boundary (3.3)
- A log line of another core comes out with the time it was made and the core digit, and a quiet core does not stop the log (7.2)

## 11. Summary

- The change touches `pif.h`, `pif.c`, `pif_task_manager.c`, `pif_task.c`, `pif_log.c` and the services that are one of a kind. The signal collector grows a buffer per core, the log hands the lines of the other cores over through a ring, and the monitor family needs only the adapter placement and the marker hook. In the modules nothing changes but the one line where `id = pif_id++` becomes `pif_GetId(id)`, bar the two exceptions of 4.4.
- At run time the two schedulers exchange **a ring and a wake-up, and nothing else**; otherwise neither knows the other exists.
- The design is not tied to one chip. It applies to any that meets the five requirements of 9.1, and in **model B, one image per core, it stands without changing the pif core at all.** What this work adds is support for model A, one image on every core.
- No communication protocol is built between cores. Shared memory is not a link, so there is no checksum, no ack and no back pressure; what there is instead is the six rules for a record in 5.7.
- The placement being a person's decision, the design owes that person the numbers it rests on: the loads, how full the rings got, what was lost and the lag between cores, in one table (6.2).
- The rules do not stay declarations. The four checks of chapter 8 stop what is not allowed in code, and three of them are the same address-range comparison. With `PIF_CORE_COUNT` at 1 they all disappear.
- **No location has more than one writer**: that is the one invariant of this design. Sharing itself is not forbidden — the time base is shared, so is the data buffer of a ring, so is a slot. What is forbidden is two cores writing the same place. Where that line holds the extension stands; where it cannot, it is better not to take it.
