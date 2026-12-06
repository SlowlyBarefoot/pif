// SPDX-License-Identifier: BSD-3-Clause
// PifVs1838b decoding NEC frames from the edges of the receiver pin, with the events raised on its task by
// the real main loop. The same source builds without PIF_USE_VS1838B_RAW and PIF_USE_VS1838B_KEY_HOOK.
#include "input/pif_vs1838b.h"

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

#define STEP_US		500		// Time between two passes of the main loop
#define GAP_US		40000UL		// Quiet line before every frame

static BOOL s_failed;
static uint32_t s_now;
static uint32_t s_us_in_ms;		// Microseconds of the millisecond that has not ticked yet
static uint32_t s_bit_mark = PIF_VS1838B_BIT_MARK_US;	// Burst of a bit, which a test may put off nominal
static PifVs1838b s_ir;
static char s_log[512];
static int s_len;


static uint32_t _timer1us(void)
{
    return s_now;
}

static BOOL _portSetup(void)
{
    return TRUE;
}

static void _log(const char *p_text)
{
    s_len += sprintf(s_log + s_len, "%s%s", s_len ? " " : "", p_text);
}

static void _evtPressed(PifVs1838b *p_owner, PifVs1838bFrame *p_frame)
{
    char text[32];

    sprintf(text, "P%u:%04X:%02X", (unsigned)p_frame->protocol, (unsigned)p_frame->address,
            (unsigned)p_frame->command);
    _log(text);
}

static void _evtRepeated(PifVs1838b *p_owner, PifVs1838bFrame *p_frame, uint16_t count)
{
    char text[16];

    sprintf(text, "r%u", count);
    _log(text);
}

static void _evtReleased(PifVs1838b *p_owner, PifVs1838bFrame *p_frame, uint16_t count)
{
    char text[16];

    sprintf(text, "R%u", count);
    _log(text);
}

// Advances both clocks of PIF together, so that the release time in milliseconds and the gap in
// microseconds measure the same stretch of the test.
static void _advance(uint32_t us)
{
    s_now += us;
    s_us_in_ms += us;
    while (s_us_in_ms >= 1000) {
        s_us_in_ms -= 1000;
        pif_sigTimer1ms();
    }
}

// Advances the clock and gives the edge. The receiver idles at ON and holds the pin at OFF while it sees a
// burst, so an OFF edge opens a burst and an ON edge closes it.
static void _edge(uint32_t us, SWITCH state)
{
    _advance(us);
    pifVs1838b_sigEdge(&s_ir, state, s_now);
}

// A NEC data frame: the leader, then the 32 bits with the low one first, then the burst that closes it.
static void _sendNec(uint32_t data, uint32_t lead_mark_us)
{
    int i;

    _edge(GAP_US, OFF);
    _edge(lead_mark_us, ON);
    _edge(PIF_VS1838B_LEADER_SPACE_US, OFF);
    for (i = 0; i < 32; i++) {
        _edge(s_bit_mark, ON);
        _edge((data >> i) & 1 ? PIF_VS1838B_ONE_SPACE_US : PIF_VS1838B_ZERO_SPACE_US, OFF);
    }
    _edge(s_bit_mark, ON);
}

// A NEC repeat frame, which a remote sends every 110 ms while the key is held.
static void _sendRepeat(uint32_t gap_us)
{
    _edge(gap_us, OFF);
    _edge(PIF_VS1838B_LEADER_MARK_US, ON);
    _edge(PIF_VS1838B_REPEAT_SPACE_US, OFF);
    _edge(PIF_VS1838B_BIT_MARK_US, ON);
}

static uint32_t _necData(uint8_t address, uint8_t address_n, uint8_t command, uint8_t command_n)
{
    return (uint32_t)address | ((uint32_t)address_n << 8) | ((uint32_t)command << 16) |
            ((uint32_t)command_n << 24);
}

// The 32 bits of a remote whose address is 8 bits, and of one that uses all 16 of them.
#define NEC(A, C)		_necData(A, (uint8_t)~(uint8_t)(A), C, (uint8_t)~(uint8_t)(C))
#define NEC_EXT(A, C)	_necData((A) & 0xFF, ((A) >> 8) & 0xFF, C, (uint8_t)~(uint8_t)(C))

// Runs the main loop for us microseconds, ticking the millisecond clock as it goes.
static void _run(uint32_t us)
{
    uint32_t end = s_now + us;

    while ((int32_t)(end - s_now) > 0) {
        pifTaskManager_Loop();
        _advance(STEP_US);
    }
}

// A fresh task manager and a receiver whose three events go to the log.
static void _setUp(void)
{
    s_now = 0;
    s_us_in_ms = 0;
    s_bit_mark = PIF_VS1838B_BIT_MARK_US;
    s_len = 0;
    s_log[0] = 0;

    pifTaskManager_Clear();
    if (!pifTaskManager_Init(2, 0) || !pifVs1838b_Init(&s_ir, PIF_ID_AUTO, NULL)) {
        s_failed = TRUE;
        return;
    }
    s_ir.evt_pressed = _evtPressed;
    s_ir.evt_repeated = _evtRepeated;
    s_ir.evt_released = _evtReleased;
}

// One frame of a remote whose address is sent with its complement.
static void testNec(void)
{
    _setUp();
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P1:0000:18"));
    CHECK(s_ir._frame.protocol == VSP_NEC);
    CHECK(s_ir._frame.address == 0x0000);
    CHECK(s_ir._frame.command == 0x18);
    CHECK(s_ir._frame.raw == NEC(0x00, 0x18));
    CHECK(s_ir._repeat_count == 0);

    // Nothing more comes, so the key is let go after the release time and not before it.
    _run(100000);
    CHECK(!strcmp(s_log, "P1:0000:18"));
    _run(100000);
    CHECK(!strcmp(s_log, "P1:0000:18 R0"));
}

// A remote that uses all 16 bits of the address, which the complement of the address no longer holds for.
static void testNecExtended(void)
{
    _setUp();
    _sendNec(NEC_EXT(0x7D02, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P2:7D02:18"));
    CHECK(s_ir._frame.protocol == VSP_NEC_EXT);
}

// A repeat frame keeps the key down and counts from 1, and the release reports the repeats it had.
static void testRepeat(void)
{
    _setUp();
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    _sendRepeat(GAP_US);
    _run(2000);
    _sendRepeat(GAP_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P1:0000:18 r1 r2"));
    _run(200000);
    CHECK(!strcmp(s_log, "P1:0000:18 r1 r2 R2"));
}

// A remote that sends the whole frame again instead of a repeat frame is holding the key just the same.
static void testSameFrameRepeats(void)
{
    _setUp();
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P1:0000:18 r1"));
}

// Another key while one is down ends that one first.
static void testOtherKey(void)
{
    _setUp();
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    _sendNec(NEC(0x00, 0x52), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P1:0000:18 R0 P1:0000:52"));
}

// A repeat frame with no frame before it carries nothing, so it raises nothing.
static void testLoneRepeat(void)
{
    _setUp();
    _sendRepeat(GAP_US);
    _run(2000);
    CHECK(!strcmp(s_log, ""));
}

// The command is always sent with its complement, which is what tells a frame from noise.
static void testBadCommand(void)
{
    _setUp();
    _sendNec(_necData(0x00, 0xFF, 0x18, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, ""));
}

// A width outside the tolerance drops the frame, and the decoder is ready for the next one.
static void testBadTiming(void)
{
    _setUp();
    _sendNec(NEC(0x00, 0x18), 3000);		// leader burst far too short
    _run(2000);
    CHECK(!strcmp(s_log, ""));

    s_bit_mark = 900;				// 60% over the 560 us of a bit
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, ""));

    s_bit_mark = 700;				// 25% over, which is inside the default tolerance
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P1:0000:18"));
}

// Only the remote that was asked for.
static void testAddress(void)
{
    _setUp();
    CHECK(pifVs1838b_SetAddress(&s_ir, 0x7D02));
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, ""));
    _sendNec(NEC_EXT(0x7D02, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P2:7D02:18"));
}

// The queue holds what the task has not taken yet, and keeps the oldest frames when it fills.
static void testQueue(void)
{
    int i;

    _setUp();
    for (i = 0; i < 5; i++) _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    // PIF_VS1838B_QUEUE_SIZE entries hold one fewer frame, and the frames past that are dropped.
    CHECK(!strcmp(s_log, "P1:0000:18 r1 r2"));
}

static void testParams(void)
{
    _setUp();
    CHECK(s_ir._tolerance == PIF_VS1838B_TOLERANCE);
    CHECK(s_ir._release_time1ms == PIF_VS1838B_RELEASE_TIME);
    CHECK(s_ir._address == PIF_VS1838B_ADDRESS_ALL);

    CHECK(!pifVs1838b_SetTolerance(&s_ir, 0));
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(!pifVs1838b_SetTolerance(&s_ir, 50));		// the spaces of a 0 and of a 1 would overlap
    CHECK(pifVs1838b_SetTolerance(&s_ir, 25));
    CHECK(s_ir._tolerance == 25);

    CHECK(!pifVs1838b_SetReleaseTime(&s_ir, 0));
    CHECK(pifVs1838b_SetReleaseTime(&s_ir, 200));
    CHECK(s_ir._release_time1ms == 200);

    CHECK(!pifVs1838b_SetAddress(&s_ir, 0x10000));
    CHECK(!pifVs1838b_SetAddress(&s_ir, -2));
    CHECK(pifVs1838b_SetAddress(&s_ir, 0x1234));
    CHECK(s_ir._address == 0x1234);
}

// A tighter tolerance turns a width that passed before into one that does not.
static void testTolerance(void)
{
    _setUp();
    CHECK(pifVs1838b_SetTolerance(&s_ir, 10));
    s_bit_mark = 700;
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, ""));
}

#ifdef PIF_USE_VS1838B_RAW

static int s_raw_count;
static uint16_t s_raw_first;
static uint16_t s_raw_last;

static void _evtRaw(PifVs1838b *p_owner, const uint16_t *p_width, uint8_t count)
{
    char text[16];

    s_raw_count = count;
    s_raw_first = p_width[0];
    s_raw_last = p_width[count - 1];
    sprintf(text, "X%u", count);
    _log(text);
}

// The widths of a whole frame, handed over once the line has been quiet for a gap.
static void testRaw(void)
{
    static uint16_t s_buffer[80];

    _setUp();
    s_raw_count = 0;
    CHECK(pifVs1838b_AttachRawBuffer(&s_ir, s_buffer, 80));
    s_ir.evt_raw = _evtRaw;

    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(!strcmp(s_log, "P1:0000:18"));		// still inside the frame as far as the gap goes
    _run(40000);
    // The leader, its space, a burst and a space for each of the 32 bits, and the closing burst.
    CHECK(!strcmp(s_log, "P1:0000:18 X67"));
    CHECK(s_raw_count == 67);
    CHECK(s_raw_first == PIF_VS1838B_LEADER_MARK_US);
    CHECK(s_raw_last == PIF_VS1838B_BIT_MARK_US);

    // The next frame is recorded from its own first burst.
    s_len = 0;
    s_log[0] = 0;
    _sendRepeat(GAP_US);
    _run(40000);
    CHECK(s_raw_count == 3);
    CHECK(s_raw_first == PIF_VS1838B_LEADER_MARK_US);
}

// A buffer shorter than the frame keeps the widths that fit, and count says how many that was.
static void testRawShort(void)
{
    static uint16_t s_buffer[10];

    _setUp();
    s_raw_count = 0;
    CHECK(pifVs1838b_AttachRawBuffer(&s_ir, s_buffer, 10));
    s_ir.evt_raw = _evtRaw;
    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(40000);
    CHECK(s_raw_count == 10);
    CHECK(!strcmp(s_log, "P1:0000:18 X10"));

    // Without a buffer nothing is recorded, and the frames are decoded as before.
    CHECK(pifVs1838b_AttachRawBuffer(&s_ir, NULL, 0));
    s_len = 0;
    s_log[0] = 0;
    _sendNec(NEC(0x00, 0x52), PIF_VS1838B_LEADER_MARK_US);
    _run(40000);
    CHECK(!strcmp(s_log, "R0 P1:0000:52"));
}

#endif	// PIF_USE_VS1838B_RAW

#ifdef PIF_USE_VS1838B_KEY_HOOK

static int s_hook_presses;
static int s_hook_repeats;
static char s_hook_char;
static uint32_t s_press_ms;
static uint32_t s_first_repeat_ms;

static void _hookPressed(PifContext *p_context, char ch)
{
    s_hook_presses++;
    s_hook_char = ch;
    s_press_ms = pif_cumulative_timer1ms;
}

static void _hookRepeated(PifContext *p_context, char ch, uint16_t count)
{
    s_hook_repeats++;
    s_hook_char = ch;
    if (count == 1) s_first_repeat_ms = pif_cumulative_timer1ms;
}

static PifKeyHook s_hook = { _hookPressed, _hookRepeated };

static const PifVs1838bKey kKeymap[] = {
    { 0x18, 'U' },
    { 0x52, 'D' }
};

// Holds the key for ms, as a remote does: a repeat frame every so often while the loop runs.
static void _hold(uint32_t ms)
{
    uint32_t end = s_now + ms * 1000UL;

    while ((int32_t)(end - s_now) > 0) {
        _sendRepeat(GAP_US);
        _run(30000);
    }
}

// A command of the keymap becomes a character, and holding it repeats on the clock of the module.
static void testKeyHook(void)
{
    _setUp();
    s_hook_presses = 0;
    s_hook_repeats = 0;
    s_hook_char = 0;
    s_first_repeat_ms = 0;
    CHECK(s_ir._repeat_delay1ms == PIF_VS1838B_DEFAULT_REPEAT_DELAY);
    CHECK(s_ir._repeat_period1ms == PIF_VS1838B_DEFAULT_REPEAT_PERIOD);
    CHECK(pifVs1838b_AttachKeyHook(&s_ir, &s_hook, NULL, kKeymap, 2));
    CHECK(pifVs1838b_SetRepeatTime(&s_ir, 200, 100));

    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(s_hook_presses == 1);
    CHECK(s_hook_char == 'U');
    CHECK(s_hook_repeats == 0);

    _hold(1000);
    // The first repeat waits out the delay, and the rest come a period apart until the key is let go.
    CHECK(s_first_repeat_ms - s_press_ms >= 200);
    CHECK(s_hook_repeats >= 6 && s_hook_repeats <= 10);
    CHECK(s_hook_presses == 1);

    // Once the remote stops, the key is let go and the repeat stops with it.
    _run(300000);
    s_hook_repeats = 0;
    _run(300000);
    CHECK(s_hook_repeats == 0);
}

// A command that the keymap has no entry for raises nothing on the hook, and the events of the receiver
// are raised either way.
static void testKeyHookUnmapped(void)
{
    _setUp();
    s_hook_presses = 0;
    s_hook_repeats = 0;
    CHECK(pifVs1838b_AttachKeyHook(&s_ir, &s_hook, NULL, kKeymap, 2));

    _sendNec(NEC(0x00, 0x44), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    CHECK(s_hook_presses == 0);
    CHECK(!strcmp(s_log, "P1:0000:44"));
    _hold(1000);
    CHECK(s_hook_repeats == 0);
}

// A period of 0 is a key that does not repeat, and a hook needs a keymap.
static void testKeyHookNoRepeat(void)
{
    _setUp();
    s_hook_presses = 0;
    s_hook_repeats = 0;
    CHECK(!pifVs1838b_AttachKeyHook(&s_ir, &s_hook, NULL, NULL, 0));
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(pifVs1838b_AttachKeyHook(&s_ir, &s_hook, NULL, kKeymap, 2));
    CHECK(!pifVs1838b_SetRepeatTime(&s_ir, 0, 100));
    CHECK(pifVs1838b_SetRepeatTime(&s_ir, 200, 0));

    _sendNec(NEC(0x00, 0x18), PIF_VS1838B_LEADER_MARK_US);
    _run(2000);
    _hold(1000);
    CHECK(s_hook_presses == 1);
    CHECK(s_hook_repeats == 0);
}

#endif	// PIF_USE_VS1838B_KEY_HOOK

int main(void)
{
    int failed = 0;
    size_t t;
    static const struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        { "nec", testNec },
        { "nec extended", testNecExtended },
        { "repeat", testRepeat },
        { "same frame repeats", testSameFrameRepeats },
        { "other key", testOtherKey },
        { "lone repeat", testLoneRepeat },
        { "bad command", testBadCommand },
        { "bad timing", testBadTiming },
        { "address", testAddress },
        { "queue", testQueue },
        { "params", testParams },
        { "tolerance", testTolerance },
#ifdef PIF_USE_VS1838B_RAW
        { "raw", testRaw },
        { "raw short", testRawShort },
#endif
#ifdef PIF_USE_VS1838B_KEY_HOOK
        { "key hook", testKeyHook },
        { "key hook unmapped", testKeyHookUnmapped },
        { "key hook no repeat", testKeyHookNoRepeat },
#endif
    };

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_vs1838b: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("test_pif_vs1838b\n");
    for (t = 0; t < sizeof(tests) / sizeof(tests[0]); t++) {
        s_failed = FALSE;
        (*tests[t].fn)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", tests[t].name);
        if (s_failed) failed++;
    }
    pifVs1838b_Clear(&s_ir);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
