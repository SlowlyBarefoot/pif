// SPDX-License-Identifier: BSD-3-Clause
// pifSoundLevel: the RMS of a window with its DC removed, the envelope on it, and the threshold
// that turns the sound detector ON and OFF.
#include "sound/pif_sound_level.h"

#include <math.h>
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

#define RATE			8000
#define WINDOW			160			// 20 ms
#define PERIOD			20			// Samples of one 400 Hz period, 8 whole ones in a window
#define AMPLITUDE		10000
#define SINE_RMS		7071		// AMPLITUDE / sqrt(2)

static BOOL s_failed;
static int s_events;
static SWITCH s_event_state;
static int32_t s_event_level;
static int16_t s_block[WINDOW];


static void _evtChange(PifSensor *p_owner, SWITCH state, PifSensorValueP p_value, PifContext *p_context)
{
    (void)p_owner;
    (void)p_context;
    s_events++;
    s_event_state = state;
    s_event_level = p_value ? *(int32_t*)p_value : 0;
}

// Fills count samples of a 400 Hz sine of the given amplitude on a DC, going on from *p_index.
static void _sine(int16_t *p_buffer, uint16_t count, int32_t amplitude, int32_t dc, uint32_t *p_index)
{
    double value;
    uint16_t i;

    for (i = 0; i < count; i++) {
        value = dc + amplitude * sin(2.0 * 3.14159265358979 * (*p_index % PERIOD) / PERIOD);
        p_buffer[i] = (int16_t)floor(value + 0.5);
        (*p_index)++;
    }
}

// One window of a sine, measured.
static void _window(PifSoundLevel *p_owner, int32_t amplitude, int32_t dc, uint32_t *p_index)
{
    _sine(s_block, WINDOW, amplitude, dc, p_index);
    pifSoundLevel_sigSamples(p_owner, s_block, WINDOW);
    pifSoundLevel_ProcessAcquire(p_owner);
}

static BOOL _near(int32_t value, int32_t expect, int32_t tolerance)
{
    int32_t difference = value - expect;

    if (difference < 0) difference = -difference;
    if (difference <= tolerance) return TRUE;
    printf("  %ld is not within %ld of %ld\n", (long)value, (long)tolerance, (long)expect);
    return FALSE;
}

static void testRmsOfSine(void)
{
    PifSoundLevel level;
    uint32_t index = 0;

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));
    CHECK(level._sample_rate_hz == RATE && level._window_size == WINDOW);
    CHECK(level._full_scale == PIF_SOUND_LEVEL_FULL_SCALE);
    CHECK(level.parent._curr_state == OFF);

    // Nothing is measured before a whole window is in.
    _sine(s_block, WINDOW - 1, AMPLITUDE, 0, &index);
    pifSoundLevel_sigSamples(&level, s_block, WINDOW - 1);
    pifSoundLevel_ProcessAcquire(&level);
    CHECK(level._rms == 0 && level._level == 0);

    // The last sample closes the window: 8 whole periods, so the RMS is the amplitude over sqrt(2).
    _sine(s_block, 1, AMPLITUDE, 0, &index);
    pifSoundLevel_sigSamples(&level, s_block, 1);
    pifSoundLevel_ProcessAcquire(&level);
    CHECK(_near(level._rms, SINE_RMS, 2));
    CHECK(_near(level._dc, 0, 1));
    // The sine reaches the amplitude exactly, a quarter period in.
    CHECK(level._peak == AMPLITUDE);
    // The envelope follows the RMS at once until pifSoundLevel_SetEnvelope().
    CHECK(level._level == level._rms);
    CHECK(!level._clipped);
    CHECK(level._drop_count == 0);
}

static void testDcRemoved(void)
{
    PifSoundLevel level;
    uint32_t index = 0;

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));

    // A reading that sits around 3000 measures the same, because the DC of the window is taken out.
    _window(&level, AMPLITUDE, 3000, &index);
    CHECK(_near(level._rms, SINE_RMS, 2));
    CHECK(_near(level._dc, 3000, 1));
    // The peak of the first window is measured from 0, the DC not being known yet.
    CHECK(_near(level._peak, 3000 + AMPLITUDE, 1));

    // From the second window on it is measured from the DC before it.
    _window(&level, AMPLITUDE, 3000, &index);
    CHECK(_near(level._rms, SINE_RMS, 2));
    CHECK(_near(level._peak, AMPLITUDE, 1));
}

static void testBlocksMakeWindow(void)
{
    PifSoundLevel level;
    uint32_t index = 0;
    int i;

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));

    // Blocks of 7 samples, which no window boundary falls on: 22 of them leave 6 samples short.
    for (i = 0; i < 22; i++) {
        _sine(s_block, 7, AMPLITUDE, 0, &index);
        pifSoundLevel_sigSamples(&level, s_block, 7);
        pifSoundLevel_ProcessAcquire(&level);
    }
    CHECK(level._rms == 0);

    _sine(s_block, 7, AMPLITUDE, 0, &index);
    pifSoundLevel_sigSamples(&level, s_block, 7);
    pifSoundLevel_ProcessAcquire(&level);
    CHECK(_near(level._rms, SINE_RMS, 2));
}

static void testEnvelope(void)
{
    PifSoundLevel level;
    uint32_t index = 0;
    int32_t attacked;

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));
    // One window is one time constant, so a step moves 1 - 1/e = 0.6321 of the way.
    CHECK(pifSoundLevel_SetEnvelope(&level, 20, 20));

    // The first window sets the envelope outright; there is nothing to come from.
    _window(&level, 0, 0, &index);
    CHECK(level._level == 0);

    _window(&level, AMPLITUDE, 0, &index);
    attacked = (int32_t)(0.6321 * SINE_RMS);
    CHECK(_near(level._level, attacked, 20));
    CHECK(_near(level._rms, SINE_RMS, 2));

    // Falling back takes the release weight, from the envelope and not from the RMS.
    _window(&level, 0, 0, &index);
    CHECK(_near(level._level, (int32_t)(0.3679 * attacked), 20));

    // A time constant of 0 follows at once again.
    CHECK(pifSoundLevel_SetEnvelope(&level, 0, 0));
    _window(&level, AMPLITUDE, 0, &index);
    CHECK(level._level == level._rms);
}

static void testThresholdEvent(void)
{
    PifSoundLevel level;
    uint32_t index = 0;

    s_events = 0;
    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));
    pifSensor_AttachEvtChange(&level.parent, _evtChange, NULL);

    // Without a threshold the state never moves, however loud it is.
    _window(&level, AMPLITUDE, 0, &index);
    CHECK(level.parent._curr_state == OFF && s_events == 0);

    CHECK(pifSoundLevel_SetThreshold(&level, 2000, 4000));

    // Silence leaves it OFF, which it already is.
    _window(&level, 0, 0, &index);
    CHECK(level.parent._curr_state == OFF && s_events == 0);

    // Above the upper threshold it turns ON, and the event carries the envelope.
    _window(&level, AMPLITUDE, 0, &index);
    CHECK(level.parent._curr_state == ON);
    CHECK(s_events == 1 && s_event_state == ON);
    CHECK(_near(s_event_level, SINE_RMS, 2));

    // Between the thresholds it stays ON: an RMS of 2828 is below the upper one.
    _window(&level, 4000, 0, &index);
    CHECK(_near(level._level, 2828, 2));
    CHECK(level.parent._curr_state == ON && s_events == 1);

    // Below the lower one it turns OFF.
    _window(&level, 1000, 0, &index);
    CHECK(level.parent._curr_state == OFF);
    CHECK(s_events == 2 && s_event_state == OFF);

    pifSensor_DetachEvtChange(&level.parent);
    _window(&level, AMPLITUDE, 0, &index);
    CHECK(level.parent._curr_state == ON && s_events == 2);
}

static void testClipped(void)
{
    PifSoundLevel level;
    uint32_t index = 0;

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));
    _window(&level, AMPLITUDE, 0, &index);
    CHECK(!level._clipped);

    // A 12-bit reading around mid-scale reaches full scale at an amplitude of 2047.
    CHECK(pifSoundLevel_SetFullScale(&level, 2047));
    _window(&level, AMPLITUDE, 0, &index);
    CHECK(level._clipped);

    CHECK(pifSoundLevel_SetFullScale(&level, PIF_SOUND_LEVEL_FULL_SCALE));
    _window(&level, 100, 0, &index);
    CHECK(!level._clipped);
}

static void testDrop(void)
{
    PifSoundLevel level;
    uint32_t index = 0;

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));

    // Three windows and no call in between: the last one is the one that is left.
    _sine(s_block, WINDOW, AMPLITUDE, 0, &index);
    pifSoundLevel_sigSamples(&level, s_block, WINDOW);
    pifSoundLevel_sigSamples(&level, s_block, WINDOW);
    _sine(s_block, WINDOW, 1000, 0, &index);
    pifSoundLevel_sigSamples(&level, s_block, WINDOW);
    CHECK(level._drop_count == 2);

    pifSoundLevel_ProcessAcquire(&level);
    CHECK(_near(level._rms, 707, 2));
}

static void testDecibel(void)
{
    PifSoundLevel level;

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));

    // Full scale is 0 dB, and silence is the floor.
    CHECK(pifSoundLevel_ToDb(&level, PIF_SOUND_LEVEL_FULL_SCALE) == 0);
    CHECK(pifSoundLevel_ToDb(&level, 0) == PIF_SOUND_LEVEL_DB_MIN);
    CHECK(pifSoundLevel_ToDb(&level, -5) == PIF_SOUND_LEVEL_DB_MIN);

    // A tenth of full scale is -20 dB, a half is -6.02 dB.
    CHECK(_near(pifSoundLevel_ToDb(&level, PIF_SOUND_LEVEL_FULL_SCALE / 10), -200, 1));
    CHECK(_near(pifSoundLevel_ToDb(&level, PIF_SOUND_LEVEL_FULL_SCALE / 2), -60, 1));

    // And back again, which is how a threshold is set from a level in decibels.
    CHECK(_near(pifSoundLevel_FromDb(&level, -200), PIF_SOUND_LEVEL_FULL_SCALE / 10, 4));
    CHECK(_near(pifSoundLevel_FromDb(&level, 0), PIF_SOUND_LEVEL_FULL_SCALE, 4));
    CHECK(pifSoundLevel_FromDb(&level, PIF_SOUND_LEVEL_DB_MIN) == 0);
    CHECK(_near(pifSoundLevel_ToDb(&level, pifSoundLevel_FromDb(&level, -405)), -405, 1));

    // The scale moves with full scale: 2047 on a 12-bit reading is 0 dB.
    CHECK(pifSoundLevel_SetFullScale(&level, 2047));
    CHECK(pifSoundLevel_ToDb(&level, 2047) == 0);
    CHECK(_near(pifSoundLevel_FromDb(&level, -200), 205, 2));
}

static void testInitialState(void)
{
    PifSoundLevel level;
    uint32_t index = 0;

    s_events = 0;
    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));
    pifSensor_AttachEvtChange(&level.parent, _evtChange, NULL);
    CHECK(pifSoundLevel_SetThreshold(&level, 2000, 4000));

    _window(&level, AMPLITUDE, 3000, &index);
    CHECK(level.parent._curr_state == ON && s_events == 1);

    // Everything measured is forgotten and no event is called.
    pifSoundLevel_InitialState(&level);
    CHECK(level.parent._curr_state == OFF && s_events == 1);
    CHECK(level._rms == 0 && level._peak == 0 && level._dc == 0 && level._level == 0);
    CHECK(!level._clipped && level._drop_count == 0);

    // The half window that was in flight is gone too, so the next window starts clean.
    _window(&level, AMPLITUDE, 0, &index);
    CHECK(_near(level._rms, SINE_RMS, 2));
    CHECK(level.parent._curr_state == ON && s_events == 2);

    pifSensor_DetachEvtChange(&level.parent);
}

static void testInvalid(void)
{
    PifSoundLevel level;

    CHECK(!pifSoundLevel_Init(NULL, PIF_ID_AUTO, RATE, WINDOW));
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(!pifSoundLevel_Init(&level, PIF_ID_AUTO, 0, WINDOW));
    CHECK(!pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, 1));

    CHECK(pifSoundLevel_Init(&level, PIF_ID_AUTO, RATE, WINDOW));
    CHECK(!pifSoundLevel_SetFullScale(&level, 0));
    CHECK(!pifSoundLevel_SetThreshold(&level, 4000, 2000));
    CHECK(!pifSoundLevel_SetThreshold(&level, -1, 2000));
    CHECK(pif_error == E_INVALID_PARAM);
    // Equal thresholds are a single threshold, not an error.
    CHECK(pifSoundLevel_SetThreshold(&level, 2000, 2000));

    // A block that is not there is ignored.
    pifSoundLevel_sigSamples(&level, NULL, 10);
    CHECK(level._rms == 0);
}

int main(void)
{
    int failed = 0;
    size_t t;
    static const struct {
        const char* name;
        void (*fn)(void);
    } tests[] = {
        { "rms of sine", testRmsOfSine },
        { "dc removed", testDcRemoved },
        { "blocks make a window", testBlocksMakeWindow },
        { "envelope", testEnvelope },
        { "threshold event", testThresholdEvent },
        { "clipped", testClipped },
        { "drop", testDrop },
        { "decibel", testDecibel },
        { "initial state", testInitialState },
        { "invalid", testInvalid },
    };

    printf("pif_sound_level\n");
    for (t = 0; t < sizeof(tests) / sizeof(tests[0]); t++) {
        s_failed = FALSE;
        tests[t].fn();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", tests[t].name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
