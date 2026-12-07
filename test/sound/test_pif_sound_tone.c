// SPDX-License-Identifier: BSD-3-Clause
// pifSoundTone: the strongest bin of a band, where it falls between the bins, and the state that
// follows it standing out of the noise floor.
#include "sound/pif_sound_tone.h"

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
#define WINDOW			128			// Bins 62.5 Hz apart
#define RESOLUTION		62.5f
#define MIN_HZ			300.0f
#define MAX_HZ			1000.0f
#define BINS			15			// Bins 3 to 17, one beyond the band on each side
#define ON_BIN_HZ		500.0f		// Bin 8 exactly
#define AMPLITUDE		5000

static BOOL s_failed;
static int s_events;
static SWITCH s_event_state;
static float s_event_tone;

static float s_samples[WINDOW];
static PifSdftBin s_bins[BINS];
static int16_t s_block[WINDOW];


static void _evtChange(PifSensor *p_owner, SWITCH state, PifSensorValueP p_value, PifContext *p_context)
{
    (void)p_owner;
    (void)p_context;
    s_events++;
    s_event_state = state;
    s_event_tone = p_value ? *(float*)p_value : 0.0f;
}

// Fills count samples of a sine of the given frequency and amplitude on a DC, going on from *p_index.
static void _sine(int16_t *p_buffer, uint16_t count, int32_t amplitude, int32_t dc, float hz, uint32_t *p_index)
{
    double value;
    uint16_t i;

    for (i = 0; i < count; i++) {
        value = dc + amplitude * sin(2.0 * 3.14159265358979 * hz * (*p_index) / RATE);
        p_buffer[i] = (int16_t)floor(value + 0.5);
        (*p_index)++;
    }
}

// One window of a sine, analysed.
static void _window(PifSoundTone *p_owner, int32_t amplitude, int32_t dc, float hz, uint32_t *p_index)
{
    _sine(s_block, WINDOW, amplitude, dc, hz, p_index);
    pifSoundTone_sigSamples(p_owner, s_block, WINDOW);
    pifSoundTone_ProcessAcquire(p_owner);
}

static BOOL _nearF(float value, float expect, float tolerance)
{
    float difference = value - expect;

    if (difference < 0.0f) difference = -difference;
    if (difference <= tolerance) return TRUE;
    printf("  %.3f is not within %.3f of %.3f\n", (double)value, (double)tolerance, (double)expect);
    return FALSE;
}

static BOOL _setUp(PifSoundTone *p_owner)
{
    return pifSoundTone_Init(p_owner, PIF_ID_AUTO, RATE, WINDOW, s_samples, MIN_HZ, MAX_HZ, s_bins, BINS);
}

static void testBinCount(void)
{
    // The band 300 to 1000 Hz lands on the bins 5 to 16, and one more on each side is taken in for
    // the windowed power.
    CHECK(pifSoundTone_BinCount(RATE, WINDOW, MIN_HZ, MAX_HZ) == BINS);
    // One tone to watch for is the one bin it falls in and the two its windowed power needs.
    CHECK(pifSoundTone_BinCount(RATE, WINDOW, 500.0f, 500.0f) == 3);
    // A tone between two bins takes both.
    CHECK(pifSoundTone_BinCount(RATE, WINDOW, 530.0f, 530.0f) == 4);
    // Out of range in every way.
    CHECK(pifSoundTone_BinCount(0, WINDOW, MIN_HZ, MAX_HZ) == 0);
    CHECK(pifSoundTone_BinCount(RATE, 2, MIN_HZ, MAX_HZ) == 0);
    CHECK(pifSoundTone_BinCount(RATE, WINDOW, 1000.0f, 300.0f) == 0);
    CHECK(pifSoundTone_BinCount(RATE, WINDOW, -1.0f, 300.0f) == 0);
    CHECK(pifSoundTone_BinCount(RATE, WINDOW, 300.0f, RATE / 2.0f) == 0);
}

static void testOnBinTone(void)
{
    PifSoundTone tone;
    uint32_t index = 0;

    CHECK(_setUp(&tone));
    CHECK(_nearF(tone._resolution_hz, RESOLUTION, 0.001f));
    CHECK(tone._window_size == WINDOW && tone._hop == WINDOW / 2);
    CHECK(tone.parent._curr_state == OFF);

    // Nothing is reported until the DFT window has filled once.
    _sine(s_block, WINDOW / 2, AMPLITUDE, 0, ON_BIN_HZ, &index);
    pifSoundTone_sigSamples(&tone, s_block, WINDOW / 2);
    pifSoundTone_ProcessAcquire(&tone);
    CHECK(tone._analysis_count == 0 && tone._power == 0.0f);

    _sine(s_block, WINDOW / 2, AMPLITUDE, 0, ON_BIN_HZ, &index);
    pifSoundTone_sigSamples(&tone, s_block, WINDOW / 2);
    pifSoundTone_ProcessAcquire(&tone);
    CHECK(tone._analysis_count == 1);
    // A tone right on a bin needs no interpolation at all.
    CHECK(_nearF(tone._tone_hz, ON_BIN_HZ, 1.0f));
    // And it reaches the power the amplitude says it should.
    CHECK(_nearF(tone._power, (AMPLITUDE * WINDOW / 4.0f) * (AMPLITUDE * WINDOW / 4.0f),
            0.05f * (AMPLITUDE * WINDOW / 4.0f) * (AMPLITUDE * WINDOW / 4.0f)));
    CHECK(tone.parent._curr_state == ON);
}

static void testOffBinTone(void)
{
    PifSoundTone tone;
    uint32_t index = 0;
    int i;

    CHECK(_setUp(&tone));

    // 530 Hz sits between the bins 8 and 9, and the parabola through the peak places it there.
    for (i = 0; i < 4; i++) _window(&tone, AMPLITUDE, 0, 530.0f, &index);
    CHECK(_nearF(tone._tone_hz, 530.0f, 12.0f));

    // So does 780 Hz, higher up the band.
    pifSoundTone_InitialState(&tone);
    for (i = 0; i < 4; i++) _window(&tone, AMPLITUDE, 0, 780.0f, &index);
    CHECK(_nearF(tone._tone_hz, 780.0f, 12.0f));
}

static void testSilenceAndBand(void)
{
    PifSoundTone tone;
    uint32_t index = 0;
    float in_band;
    int i;

    CHECK(_setUp(&tone));
    // The amplitude of its own is what tells the tone from whatever else reaches the band.
    CHECK(pifSoundTone_SetDetect(&tone, PIF_SOUND_TONE_THRESHOLD, PIF_SOUND_TONE_RELEASE, AMPLITUDE / 2));
    pifSensor_AttachEvtChange(&tone.parent, _evtChange, NULL);
    s_events = 0;

    // Silence leaves the state OFF, where it already is.
    for (i = 0; i < 2; i++) _window(&tone, 0, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == OFF && s_events == 0);
    CHECK(tone._power == 0.0f);

    // The tone turns it ON, and the event carries the frequency.
    for (i = 0; i < 2; i++) _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == ON);
    CHECK(s_events == 1 && s_event_state == ON);
    CHECK(_nearF(s_event_tone, ON_BIN_HZ, 1.0f));
    in_band = tone._power;

    // A tone of 2000 Hz is outside the band: what the bins see of it is its skirt, a small part of
    // the power the same amplitude reaches inside, and the state falls back.
    for (i = 0; i < 4; i++) _window(&tone, AMPLITUDE, 0, 2000.0f, &index);
    CHECK(tone._tone_hz >= MIN_HZ - RESOLUTION && tone._tone_hz <= MAX_HZ + RESOLUTION);
    CHECK(tone._power < 0.02f * in_band);
    CHECK(tone.parent._curr_state == OFF);
    CHECK(s_events == 2 && s_event_state == OFF);

    pifSensor_DetachEvtChange(&tone.parent);
}

static void testMinAmplitude(void)
{
    PifSoundTone tone;
    uint32_t index = 0;
    int i;

    CHECK(_setUp(&tone));
    // A tone must reach an amplitude of its own, whatever stands around it.
    CHECK(pifSoundTone_SetDetect(&tone, PIF_SOUND_TONE_THRESHOLD, PIF_SOUND_TONE_RELEASE, 2 * AMPLITUDE));

    for (i = 0; i < 2; i++) _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone._power > 0.0f);
    CHECK(tone.parent._curr_state == OFF);

    // Three times the amplitude is nine times the power, which clears it.
    for (i = 0; i < 2; i++) _window(&tone, 3 * AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == ON);
}

static void testHysteresis(void)
{
    PifSoundTone tone;
    uint32_t index = 0;
    float ratio;
    int i;

    CHECK(_setUp(&tone));
    for (i = 0; i < 2; i++) _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == ON);
    CHECK(tone._floor > 0.0f);
    ratio = tone._power / tone._floor;

    // A threshold just above what the tone reaches would turn it OFF without the release, which
    // takes the threshold down to 0.7 of itself while the state is ON.
    CHECK(pifSoundTone_SetDetect(&tone, ratio * 1.2f, 0.7f, 0));
    _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == ON);

    // Far enough above and even the released threshold is out of reach.
    CHECK(pifSoundTone_SetDetect(&tone, ratio * 2.0f, 0.7f, 0));
    _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == OFF);

    // Back below it and the state returns, now against the whole threshold.
    CHECK(pifSoundTone_SetDetect(&tone, ratio * 0.5f, 0.7f, 0));
    _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == ON);
}

static void testDcRemoved(void)
{
    PifSoundTone tone;
    uint32_t index = 0;
    int i;

    CHECK(_setUp(&tone));

    // A reading that sits around 3000 is followed and taken out, so the band sees the tone alone.
    // The one-pole lets a ripple of the tone through, about 2% of its amplitude at this window.
    for (i = 0; i < 12; i++) _window(&tone, AMPLITUDE, 3000, ON_BIN_HZ, &index);
    CHECK(_nearF(tone._dc, 3000.0f, 0.025f * AMPLITUDE));
    CHECK(_nearF(tone._tone_hz, ON_BIN_HZ, 1.0f));
    CHECK(tone.parent._curr_state == ON);
}

static void testHop(void)
{
    PifSoundTone tone;
    uint32_t index = 0;

    CHECK(_setUp(&tone));
    CHECK(pifSoundTone_SetHop(&tone, 32));
    CHECK(tone._hop == 32);

    // The window has to fill first, and the hops inside it are analysed once the call comes.
    _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone._analysis_count == 1);

    // Four hops in the next window, one analysis each.
    _sine(s_block, WINDOW, AMPLITUDE, 0, ON_BIN_HZ, &index);
    pifSoundTone_sigSamples(&tone, s_block, 32);
    pifSoundTone_ProcessAcquire(&tone);
    pifSoundTone_sigSamples(&tone, s_block + 32, 32);
    pifSoundTone_ProcessAcquire(&tone);
    pifSoundTone_sigSamples(&tone, s_block + 64, 32);
    pifSoundTone_ProcessAcquire(&tone);
    pifSoundTone_sigSamples(&tone, s_block + 96, 32);
    pifSoundTone_ProcessAcquire(&tone);
    CHECK(tone._analysis_count == 5);
    CHECK(_nearF(tone._tone_hz, ON_BIN_HZ, 1.0f));
}

static void testInitialState(void)
{
    PifSoundTone tone;
    uint32_t index = 0;
    int i;

    s_events = 0;
    CHECK(_setUp(&tone));
    pifSensor_AttachEvtChange(&tone.parent, _evtChange, NULL);

    for (i = 0; i < 2; i++) _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == ON && s_events == 1);

    // The window is emptied and nothing is reported, nor any event called.
    pifSoundTone_InitialState(&tone);
    CHECK(tone.parent._curr_state == OFF && s_events == 1);
    CHECK(tone._analysis_count == 0 && tone._power == 0.0f && tone._tone_hz == 0.0f);
    CHECK(tone._dc == 0.0f);

    // It takes a whole window again before anything is said.
    _sine(s_block, WINDOW / 2, AMPLITUDE, 0, ON_BIN_HZ, &index);
    pifSoundTone_sigSamples(&tone, s_block, WINDOW / 2);
    pifSoundTone_ProcessAcquire(&tone);
    CHECK(tone._analysis_count == 0);

    for (i = 0; i < 2; i++) _window(&tone, AMPLITUDE, 0, ON_BIN_HZ, &index);
    CHECK(tone.parent._curr_state == ON && s_events == 2);

    pifSensor_DetachEvtChange(&tone.parent);
}

static void testInvalid(void)
{
    PifSoundTone tone;

    CHECK(!pifSoundTone_Init(NULL, PIF_ID_AUTO, RATE, WINDOW, s_samples, MIN_HZ, MAX_HZ, s_bins, BINS));
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(!pifSoundTone_Init(&tone, PIF_ID_AUTO, RATE, WINDOW, NULL, MIN_HZ, MAX_HZ, s_bins, BINS));
    CHECK(!pifSoundTone_Init(&tone, PIF_ID_AUTO, RATE, WINDOW, s_samples, MIN_HZ, MAX_HZ, NULL, BINS));
    // The band needs more bins than the buffer holds.
    CHECK(!pifSoundTone_Init(&tone, PIF_ID_AUTO, RATE, WINDOW, s_samples, MIN_HZ, MAX_HZ, s_bins, BINS - 1));
    // And a band that is no band at all.
    CHECK(!pifSoundTone_Init(&tone, PIF_ID_AUTO, RATE, WINDOW, s_samples, 1000.0f, 300.0f, s_bins, BINS));
    CHECK(!pifSoundTone_Init(&tone, PIF_ID_AUTO, RATE, WINDOW, s_samples, 300.0f, 5000.0f, s_bins, BINS));
    // The one frequency is a band of its own, though.
    CHECK(pifSoundTone_Init(&tone, PIF_ID_AUTO, RATE, WINDOW, s_samples, 1000.0f, 1000.0f, s_bins, BINS));

    CHECK(_setUp(&tone));
    CHECK(!pifSoundTone_SetDetect(&tone, 1.0f, 0.7f, 0));
    CHECK(!pifSoundTone_SetDetect(&tone, 4.0f, 0.0f, 0));
    CHECK(!pifSoundTone_SetDetect(&tone, 4.0f, 1.5f, 0));
    CHECK(!pifSoundTone_SetDetect(&tone, 4.0f, 0.7f, -1));
    CHECK(pif_error == E_INVALID_PARAM);
    // No hysteresis is allowed, and so is a threshold just above the noise.
    CHECK(pifSoundTone_SetDetect(&tone, 1.1f, 1.0f, 0));

    CHECK(!pifSoundTone_SetHop(&tone, 0));
    CHECK(!pifSoundTone_SetHop(&tone, WINDOW + 1));
    CHECK(pifSoundTone_SetHop(&tone, WINDOW));

    // A block that is not there is ignored.
    pifSoundTone_sigSamples(&tone, NULL, 10);
    CHECK(tone._analysis_count == 0);
}

int main(void)
{
    int failed = 0;
    size_t t;
    static const struct {
        const char* name;
        void (*fn)(void);
    } tests[] = {
        { "bin count", testBinCount },
        { "on bin tone", testOnBinTone },
        { "off bin tone", testOffBinTone },
        { "silence and band", testSilenceAndBand },
        { "min amplitude", testMinAmplitude },
        { "hysteresis", testHysteresis },
        { "dc removed", testDcRemoved },
        { "hop", testHop },
        { "initial state", testInitialState },
        { "invalid", testInvalid },
    };

    printf("pif_sound_tone\n");
    for (t = 0; t < sizeof(tests) / sizeof(tests[0]); t++) {
        s_failed = FALSE;
        tests[t].fn();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", tests[t].name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
