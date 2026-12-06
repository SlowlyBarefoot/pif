// SPDX-License-Identifier: BSD-3-Clause
// Runs pifJoystick_Process() directly, without the scheduler.
#include "input/pif_joystick.h"
#include "filter/pif_noise_filter_int16.h"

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

static BOOL s_failed;
static PifJoystick s_joystick;
static int16_t s_raw_x, s_raw_y;
static int s_move_count, s_direction_count;
static uint8_t s_direction;
#ifdef PIF_USE_JOYSTICK_KEY_HOOK
static PifKeyHook s_hook;           // what a reader of keys would own
static char s_log[256];             // the characters in order: <ch><repeat>
static int s_len;
#endif


static void _actRead(PifJoystick *p_owner, int16_t *p_x, int16_t *p_y)
{
    *p_x = s_raw_x;
    *p_y = s_raw_y;
}

static void _evtMove(PifJoystick *p_owner, int16_t x, int16_t y)
{
    s_move_count++;
}

static void _evtDirection(PifJoystick *p_owner, uint8_t direction)
{
    s_direction = direction;
    s_direction_count++;
}

// A 10-bit thumbstick that rests at 500 rather than half-way.
static void _setUp(void)
{
    pifJoystick_Init(&s_joystick, PIF_ID_AUTO, 0, 1023, _actRead);
    s_joystick.evt_move = _evtMove;
    s_joystick.evt_direction = _evtDirection;
    s_raw_x = s_raw_y = 500;
    pifJoystick_CalibrateCenter(&s_joystick);
    s_move_count = s_direction_count = 0;
    s_direction = JD_NONE;
}

// ---- the stick as a source of keys ----

#ifdef PIF_USE_JOYSTICK_KEY_HOOK

static void _log(const char* p_text)
{
    s_len += sprintf(s_log + s_len, "%s%s", s_len ? " " : "", p_text);
}

static void _evtKeyPressed(PifContext *p_context, char ch)
{
    char text[24];

    sprintf(text, "%c%u", ch, 0);
    _log(text);
}

static void _evtKeyRepeated(PifContext *p_context, char ch, uint16_t count)
{
    char text[24];

    sprintf(text, "%c%u", ch, count);
    _log(text);
}

// Attaches the hook to a stick that is already set up, and starts the log afresh.
static void _hookUp(const char* p_keymap)
{
    s_hook.evt_pressed = _evtKeyPressed;
    s_hook.evt_repeated = _evtKeyRepeated;
    pifJoystick_AttachKeyHook(&s_joystick, &s_hook, &s_joystick, p_keymap);
    pif_cumulative_timer1ms = 0;
    s_len = 0;
    s_log[0] = 0;
}

#endif	// PIF_USE_JOYSTICK_KEY_HOOK

static void _read(int16_t x, int16_t y)
{
    s_raw_x = x;
    s_raw_y = y;
    pifJoystick_Process(&s_joystick);
}

static void test_init_rejects_bad_params(void)
{
    PifJoystick joystick;

    CHECK(!pifJoystick_Init(NULL, PIF_ID_AUTO, 0, 1023, _actRead));
    CHECK(!pifJoystick_Init(&joystick, PIF_ID_AUTO, 10, 11, _actRead));
    CHECK(pifJoystick_Init(&joystick, PIF_ID_AUTO, 0, 1023, _actRead));
    CHECK(joystick._cal[JA_X]._center == 511);
    CHECK(!pifJoystick_SetAxis(&joystick, JA_X, 100, 100, 200));
    CHECK(!pifJoystick_SetAxis(&joystick, JA_COUNT, 0, 100, 200));
    CHECK(!pifJoystick_SetDeadZone(&joystick, PIF_JOYSTICK_RANGE));
}

static void test_scales_each_side_of_center(void)
{
    _setUp();
    _read(500, 500);
    CHECK(s_joystick._position[JA_X] == 0 && s_joystick._position[JA_Y] == 0);
    CHECK(s_move_count == 0);

    _read(1023, 0);
    CHECK(s_joystick._position[JA_X] == PIF_JOYSTICK_RANGE);
    CHECK(s_joystick._position[JA_Y] == -PIF_JOYSTICK_RANGE);
    CHECK(s_move_count == 1);

    _read(250, 500);    // half-way to the left of a centre at 500
    CHECK(s_joystick._position[JA_X] == -500);
}

static void test_dead_zone_and_invert(void)
{
    _setUp();
    pifJoystick_SetDeadZone(&s_joystick, 100);
    pifJoystick_SetInvert(&s_joystick, JA_Y, TRUE);

    _read(540, 460);    // 76 and -80 of 1000: inside the dead zone
    CHECK(s_joystick._position[JA_X] == 0 && s_joystick._position[JA_Y] == 0);

    _read(1023, 0);
    CHECK(s_joystick._position[JA_X] == PIF_JOYSTICK_RANGE);
    CHECK(s_joystick._position[JA_Y] == PIF_JOYSTICK_RANGE);
}

static void test_direction_with_hysteresis(void)
{
    _setUp();
    _read(1023, 1000);
    CHECK(s_direction == (JD_RIGHT | JD_UP));
    CHECK(s_direction_count == 1);

    // 400 of 1000: under DIRECTION_ON but over DIRECTION_OFF, so it keeps pointing right.
    _read(709, 500);
    CHECK(s_direction == JD_RIGHT);
    CHECK(s_direction_count == 2);

    _read(600, 500);    // 190 of 1000
    CHECK(s_direction == JD_NONE);

    _read(709, 500);    // 400 again, but from the middle it is not enough
    CHECK(s_direction == JD_NONE);
    CHECK(s_direction_count == 3);

    _read(0, 0);
    CHECK(s_direction == (JD_LEFT | JD_DOWN));
}

static void test_calibrate_center_rejects_ends(void)
{
    _setUp();
    s_raw_x = 0;
    s_raw_y = 500;
    CHECK(!pifJoystick_CalibrateCenter(&s_joystick));
    CHECK(s_joystick._cal[JA_X]._center == 500);
}

// Readings given with pifJoystick_sigData() rather than through act_read.
static void test_sig_data(void)
{
    PifJoystick joystick;

    CHECK(pifJoystick_Init(&joystick, PIF_ID_AUTO, 0, 1023, NULL));
    CHECK(!pifJoystick_CalibrateCenter(&joystick));    // nothing given yet

    pifJoystick_sigData(&joystick, 500, 500);
    CHECK(pifJoystick_CalibrateCenter(&joystick));
    CHECK(joystick._cal[JA_X]._center == 500);

    pifJoystick_sigData(&joystick, 0, 1023);
    pifJoystick_sigData(&joystick, 1023, 0);           // the last one counts
    pifJoystick_Process(&joystick);
    CHECK(joystick._position[JA_X] == PIF_JOYSTICK_RANGE);
    CHECK(joystick._position[JA_Y] == -PIF_JOYSTICK_RANGE);

    joystick._position[JA_X] = 0;                       // Process leaves it alone without a new reading
    pifJoystick_Process(&joystick);
    CHECK(joystick._position[JA_X] == 0);
}

// The switches of an arcade stick as 0, 1 and 2, debounced by a median of three.
static void test_digital_with_median(void)
{
    PifNfInt16Median filter_x, filter_y;
    int16_t buffer_x[PIF_NF_MEDIAN_BUFFER_SIZE(3)], buffer_y[PIF_NF_MEDIAN_BUFFER_SIZE(3)];
    static const int16_t kBounce[] = { 1, 2, 1, 2, 2, 2, 1, 2, 2 };   // a press of RIGHT that bounces
    unsigned i;

    CHECK(pifJoystick_Init(&s_joystick, PIF_ID_AUTO, 0, 2, _actRead));
    CHECK(s_joystick._cal[JA_X]._center == 1);
    CHECK(pifNoiseFilterInt16_InitMedian(&filter_x, buffer_x, 3));
    CHECK(pifNoiseFilterInt16_InitMedian(&filter_y, buffer_y, 3));
    CHECK(pifJoystick_AttachFilter(&s_joystick, &filter_x.parent, &filter_y.parent));
    s_joystick.evt_direction = _evtDirection;
    s_direction_count = 0;

    for (i = 0; i < sizeof(kBounce) / sizeof(kBounce[0]); i++) _read(kBounce[i], 1);
    CHECK(s_direction == JD_RIGHT);
    CHECK(s_direction_count == 1);
}

#ifdef PIF_USE_JOYSTICK_KEY_HOOK

// A way of the stick becomes the character the keymap gives it, and letting go raises nothing.
static void test_key_hook_direction(void)
{
    _setUp();
    _hookUp("^v<>o.");

    _read(500, 1023);                       // up
    CHECK(!strcmp(s_log, "^0"));
    _read(500, 500);                        // back to the middle
    CHECK(!strcmp(s_log, "^0"));            // nothing is raised when it is let go

    _read(1023, 500);                       // right
    CHECK(!strcmp(s_log, "^0 >0"));
    _read(0, 500);                          // straight across to left
    CHECK(!strcmp(s_log, "^0 >0 <0"));
}

// The bit that was not set before is the way the user meant, whatever else the stick still holds.
static void test_key_hook_diagonal(void)
{
    _setUp();
    _hookUp("^v<>o.");

    _read(500, 1023);                       // up
    CHECK(!strcmp(s_log, "^0"));
    _read(1023, 1023);                      // up and right: right is the new one
    CHECK(!strcmp(s_log, "^0 >0"));

    // Dropping back to up alone sets no new bit, so nothing more is raised.
    _read(500, 1023);
    CHECK(!strcmp(s_log, "^0 >0"));
}

// A stick has no repeat of its own, so the module makes one on the passes of its own task.
static void test_key_hook_repeat(void)
{
    uint32_t t;

    _setUp();
    _hookUp("^v<>o.");
    CHECK(pifJoystick_SetRepeatTime(&s_joystick, 500, 150));

    _read(500, 1023);                       // up, held from here
    CHECK(!strcmp(s_log, "^0"));

    // A pass every 20 ms, as the task of pifJoystick_Start() would make them.
    for (t = 0; t < 800; t += 20) {
        pif_cumulative_timer1ms += 20;
        _read(500, 1023);
    }
    CHECK(!strcmp(s_log, "^0 ^1 ^2 ^3"));   // at 500, 660 and 800

    // Let go, and the repeats stop.
    _read(500, 500);
    for (t = 0; t < 400; t += 20) {
        pif_cumulative_timer1ms += 20;
        _read(500, 500);
    }
    CHECK(!strcmp(s_log, "^0 ^1 ^2 ^3"));

    // A period of 0 is a stick that never repeats.
    _setUp();
    _hookUp("^v<>o.");
    CHECK(pifJoystick_SetRepeatTime(&s_joystick, 0, 0));
    _read(500, 1023);
    for (t = 0; t < 800; t += 20) {
        pif_cumulative_timer1ms += 20;
        _read(500, 1023);
    }
    CHECK(!strcmp(s_log, "^0"));

    CHECK(!pifJoystick_SetRepeatTime(&s_joystick, 500, 0));
    CHECK(pif_error == E_INVALID_PARAM);
}

// A space is a way the product uses for something else -- a modifier for the button beside the stick --
// and a keymap shorter than four leaves the rest out.
static void test_key_hook_gap(void)
{
    uint32_t t;

    _setUp();
    _hookUp("^v  o.");
    CHECK(pifJoystick_SetRepeatTime(&s_joystick, 500, 150));

    _read(0, 500);                          // left, which the keymap leaves out
    CHECK(!strcmp(s_log, ""));
    for (t = 0; t < 800; t += 20) {         // and a way with no character never repeats
        pif_cumulative_timer1ms += 20;
        _read(0, 500);
    }
    CHECK(!strcmp(s_log, ""));

    // The ways it does have still work, and evt_direction is left alone throughout.
    _read(500, 1023);
    CHECK(!strcmp(s_log, "^0"));
    CHECK(s_direction == JD_UP);

    _setUp();
    _hookUp("^v");                          // only two ways given
    _read(0, 500);
    _read(500, 1023);
    CHECK(!strcmp(s_log, "^0"));
}

// Attaching alone is enough to repeat: the times of pifJoystick_Init() stand until they are changed.
static void test_key_hook_default_repeat(void)
{
    uint32_t t;

    _setUp();
    CHECK(s_joystick._repeat_delay1ms == PIF_JOYSTICK_DEFAULT_REPEAT_DELAY);
    CHECK(s_joystick._repeat_period1ms == PIF_JOYSTICK_DEFAULT_REPEAT_PERIOD);

    _hookUp("^v<>o.");
    _read(500, 1023);
    for (t = 0; t < 700; t += 20) {
        pif_cumulative_timer1ms += 20;
        _read(500, 1023);
    }
    CHECK(!strcmp(s_log, "^0 ^1 ^2"));      // at 500 and at 660, with the defaults
}

#endif	// PIF_USE_JOYSTICK_KEY_HOOK


typedef struct
{
    const char *p_name;
    void (*test)(void);
} TestCase;

int main(void)
{
    static const TestCase kTests[] = {
        { "init rejects bad params", test_init_rejects_bad_params },
        { "scales each side of center", test_scales_each_side_of_center },
        { "dead zone and invert", test_dead_zone_and_invert },
        { "direction with hysteresis", test_direction_with_hysteresis },
        { "calibrate center rejects ends", test_calibrate_center_rejects_ends },
        { "sig data", test_sig_data },
        { "digital with median", test_digital_with_median },
#ifdef PIF_USE_JOYSTICK_KEY_HOOK
        { "key hook: a way is a character", test_key_hook_direction },
        { "key hook: a diagonal is the new way", test_key_hook_diagonal },
        { "key hook: a held way repeats", test_key_hook_repeat },
        { "key hook: a way the keymap leaves out", test_key_hook_gap },
        { "key hook: the times it starts with", test_key_hook_default_repeat },
#endif
    };
    unsigned i, failed = 0;

    printf("test_pif_joystick"
#ifdef PIF_USE_JOYSTICK_KEY_HOOK
            " +key hook"
#endif
            "\n");
    for (i = 0; i < sizeof(kTests) / sizeof(kTests[0]); i++) {
        s_failed = FALSE;
        (*kTests[i].test)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", kTests[i].p_name);
        if (s_failed) failed++;
    }
    pifJoystick_Clear(&s_joystick);
    return failed ? 1 : 0;
}
