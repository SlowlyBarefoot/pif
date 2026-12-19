// SPDX-License-Identifier: BSD-3-Clause
//
// pifLog with two cores (docs/specs/pif-multicore.md 7.2, model L1). One core owns the log; every other
// core puts its lines in a ring and that core prints them, so the scratch buffer and the reading of the
// clock stay on one core.
//
// As in test_pif_multicore.c the two cores are played one after the other, so a line that came out on the
// wrong side, or in the wrong order, shows at the line of the test that caused it.
#include "core/pif_log.h"
#include "core/pif_task_manager.h"

#include <stdio.h>
#include <string.h>


// Works regardless of NDEBUG, and reports where the failure happened.
#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

#define LINES_MAX		16

// Keeps every line it is given, with its prefix, so the order can be checked afterwards.
typedef struct
{
    PifLogSink parent;
    int count;
    char prefix[LINES_MAX][48];
    char text[LINES_MAX][PIF_LOG_LINE_SIZE];
} TestSink;

static BOOL s_failed;
static int s_core;
static uint32_t s_now_us;
static TestSink s_sink;


int mcCoreId(void)
{
    return s_core;
}

static uint32_t _timer1us(void)
{
    return s_now_us;
}

static BOOL _actWrite(PifLogSink *p_sink, PifLogType type, const char *p_prefix, const char *p_text)
{
    TestSink *p_owner = (TestSink *)p_sink;

    (void)type;
    if (p_owner->count >= LINES_MAX) return FALSE;
    strcpy(p_owner->prefix[p_owner->count], p_prefix ? p_prefix : "");
    strcpy(p_owner->text[p_owner->count], p_text);
    p_owner->count++;
    return TRUE;
}

static void _clearSink(void)
{
    s_sink.count = 0;
}

// One pass of the loop of a core. On the core that owns the log this is where the lines of the others are
// taken out, by the timer callback pifLog_Init() added.
static void _runOn(int core)
{
    s_core = core;
    s_now_us += 100;
    pifTaskManager_Loop();
}

// The character after the type is the core the line was made on. The prefix ends "X<core> ".
static int _prefixCore(const char *p_prefix)
{
    size_t len = strlen(p_prefix);

    if (len < 3) return -1;
    return p_prefix[len - 2] - '0';
}


// A line made on the core that owns the log takes the path it always took, and comes out at once.
static void _testLocal(void)
{
    _clearSink();
    s_core = 0;
    pifLog_Printf(LT_INFO, "local %d", 7);

    CHECK(s_sink.count == 1);
    CHECK(strcmp(s_sink.text[0], "local 7") == 0);
    CHECK(_prefixCore(s_sink.prefix[0]) == 0);
}

// A line made on the other core waits in its ring until the owner runs.
static void _testRemote(void)
{
    _clearSink();
    s_core = 1;
    pifLog_Printf(LT_INFO, "remote %d", 9);
    // Nothing has come out: the core that owns the log has not run.
    CHECK(s_sink.count == 0);

    // And its own loop does not print it either, which is the whole point.
    _runOn(1);
    CHECK(s_sink.count == 0);

    _runOn(0);
    CHECK(s_sink.count == 1);
    CHECK(strcmp(s_sink.text[0], "remote 9") == 0);
    CHECK(_prefixCore(s_sink.prefix[0]) == 1);
}

// pifLog_Print() takes the same path as pifLog_Printf().
static void _testRemotePrint(void)
{
    _clearSink();
    s_core = 1;
    pifLog_Print(LT_WARN, "plain");
    CHECK(s_sink.count == 0);

    _runOn(0);
    CHECK(s_sink.count == 1);
    CHECK(strcmp(s_sink.text[0], "plain") == 0);
    CHECK(_prefixCore(s_sink.prefix[0]) == 1);
}

// Lines of one core keep their order among themselves, and the time in the prefix is the one the line was
// made at, not the one it was printed at (5.7 (5)).
static void _testOrder(void)
{
    int i;

    _clearSink();
    for (i = 0; i < 4; i++) {
        s_core = 1;
        s_now_us += 1000;
        pifLog_Printf(LT_INFO, "line %d", i);
    }
    CHECK(s_sink.count == 0);

    _runOn(0);
    CHECK(s_sink.count == 4);
    for (i = 0; i < 4; i++) {
        char want[16];

        sprintf(want, "line %d", i);
        CHECK(strcmp(s_sink.text[i], want) == 0);
        CHECK(_prefixCore(s_sink.prefix[i]) == 1);
    }
}

// A core that logs more than its ring holds loses lines rather than block or overwrite the reader, and the
// loss is counted where the owner can report it (5.7 (3), (4)).
static void _testOverflow(void)
{
    uint32_t lost;
    int i;

    _clearSink();
    lost = pifLog_RemoteLost(1);
    CHECK(pifLog_RemotePeak(1) > 0);

    s_core = 1;
    for (i = 0; i < 200; i++) pifLog_Printf(LT_INFO, "flood %03d", i);
    CHECK(pifLog_RemoteLost(1) > lost);

    // What did fit still comes out whole: a record is put or it is not (5.7 (2)).
    while (s_sink.count < LINES_MAX) {
        int before = s_sink.count;

        _runOn(0);
        if (s_sink.count == before) break;
    }
    CHECK(s_sink.count > 0);
    for (i = 0; i < s_sink.count; i++) {
        CHECK(strncmp(s_sink.text[i], "flood ", 6) == 0);
        CHECK(strlen(s_sink.text[i]) == 9);
    }
}


static const struct
{
    const char *p_name;
    void (*run)(void);
} s_tests[] = {
    { "local",          _testLocal },
    { "remote",         _testRemote },
    { "remote print",   _testRemotePrint },
    { "order",          _testOrder },
    { "overflow",       _testOverflow },
};

static BOOL _portSetup(void)
{
    int core;

    for (core = 0; core < PIF_CORE_COUNT; core++) {
        s_core = core;
        if (!pifTaskManager_Init(4, 4)) return FALSE;
    }

    // The log, its ring and the callback that empties it belong to core 0 here. Which core owns it is the
    // application's to say (2.2); PIF_LOG_CORE is what pif_log.c goes by.
    s_core = 0;
    if (!pifLog_Init()) return FALSE;

    memset(&s_sink, 0, sizeof(s_sink));
    s_sink.parent.act_write = _actWrite;
    s_sink.parent.type_mask = PIF_LOG_TYPE_ALL;
    return pifLog_AddSink(&s_sink.parent);
}

int main(void)
{
    int failed = 0;
    size_t t;

    s_core = 0;
    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_log_mc: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_log_mc\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
