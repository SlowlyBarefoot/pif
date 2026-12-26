// SPDX-License-Identifier: BSD-3-Clause
// PifVl53l1x against a VL53L1X in memory on a fake I2C port: the setup with its boot wait, its model ID and
// its configuration block, the measurements and the status codes they carry, the settings that are written
// back into the device, and the task that reads the measurements out.
#include "vl53l1x_emu.h"

#include "../source/sensor/range/pif_vl53l1x.c"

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

#define CHECK_EQ(GOT, EXP) \
    do { \
        if ((long)(GOT) != (long)(EXP)) { \
            printf("  FAIL %s:%d: %s is %ld, expected %ld\n", __FILE__, __LINE__, #GOT, \
                   (long)(GOT), (long)(EXP)); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

#define TOF_ADDR		VL53L1X_I2C_ADDR

// What the device reads as after a setup that went through.
#define TOF_CONFIG_WRITES	(VL53L1X_REG_SYSTEM_MODE_START - VL53L1X_REG_CONFIG_FIRST + 1)

// Interrupt clears a setup leaves behind: the measurement of the calibration, and the stop after it.
#define TOF_SETUP_CLEARS	2


static BOOL s_failed;
static uint32_t s_now_us;

static PifI2cPort s_port;
static Vl53l1xEmu s_emu;
static PifVl53l1x s_tof;

static int s_reads;					// Measurements reported through the read event
static BOOL s_result;
static PifVl53l1xResult s_measure;


static uint32_t _timer1us(void)
{
    return s_now_us;
}

static PifI2cReturn _actRead(PifI2cDevice* p_device, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size)
{
    if (p_device->addr != s_emu.addr) return IR_ERROR;
    return vl53l1xEmu_Read(&s_emu, iaddr, isize, p_data, size);
}

static PifI2cReturn _actWrite(PifI2cDevice* p_device, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size)
{
    if (p_device->addr != s_emu.addr) return IR_ERROR;
    return vl53l1xEmu_Write(&s_emu, iaddr, isize, p_data, size);
}

static void _evtRead(PifVl53l1x* p_owner, BOOL result, const PifVl53l1xResult* p_result)
{
    (void)p_owner;
    s_reads++;
    s_result = result;
    s_measure = *p_result;
}

// The word at a register, as the device holds it: high byte first.
static uint16_t _word(uint16_t reg)
{
    return (uint16_t)(((uint16_t)s_emu.reg[reg] << 8) | s_emu.reg[reg + 1]);
}

static BOOL _begin(void)
{
    vl53l1xEmu_Reset(&s_emu);
    s_reads = 0;
    s_result = FALSE;
    memset(&s_measure, 0, sizeof(s_measure));
    return pifVl53l1x_Init(&s_tof, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL);
}

static void _end(void)
{
    pifVl53l1x_Clear(&s_tof);
}

static void _testInitParams(void)
{
    PifVl53l1x tof;

    vl53l1xEmu_Reset(&s_emu);
    CHECK(!pifVl53l1x_Init(NULL, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifVl53l1x_Init(&tof, PIF_ID_AUTO, NULL, TOF_ADDR, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
}

static void _testInit(void)
{
    uint16_t reg;

    CHECK(_begin());

    // The whole configuration block went into the device, and what it left there is what the driver wrote.
    // The four registers of the timing budget are written again at the end of the setup, and the status of
    // GPIO1 and the interrupt clear are not configuration at all: the measurement of the calibration ran
    // through both of them.
    CHECK_EQ(s_emu.config_writes, TOF_CONFIG_WRITES);
    for (reg = VL53L1X_REG_CONFIG_FIRST; reg <= VL53L1X_REG_SYSTEM_MODE_START; reg++) {
        if (reg >= VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_A_HI &&
                reg <= VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_B_HI + 1) continue;
        if (reg == VL53L1X_REG_GPIO_TIO_HV_STATUS || reg == VL53L1X_REG_SYSTEM_INTERRUPT_CLEAR) continue;
        CHECK_EQ(s_emu.reg[reg], s_default_config[reg - VL53L1X_REG_CONFIG_FIRST]);
    }

    // One measurement is taken and collected to calibrate the part, and the device is then stopped. The
    // stop clears the interrupt behind it, which is the second clear.
    CHECK_EQ(s_emu.starts, 1);
    CHECK_EQ(s_emu.stops, 1);
    CHECK_EQ(s_emu.clears, 2);
    CHECK(!s_emu.ranging);
    CHECK(!s_tof._ranging);

    // The VHV is bounded and told to start from the temperature of the run before it.
    CHECK_EQ(s_emu.reg[VL53L1X_REG_VHV_CONFIG_TIMEOUT_MACROP_LOOP_BOUND], 0x09);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_VHV_CONFIG_INIT], 0x00);

    // Long distance mode at 100ms, which is the pair of timeouts the device gives for it.
    CHECK_EQ(s_tof._distance_mode, VL53L1X_DISTANCE_MODE_LONG);
    CHECK_EQ(s_tof._timing_budget, 100);
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_A_HI), 0x01CC);
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_B_HI), 0x01EA);

    CHECK_EQ(s_tof._window, VL53L1X_WINDOW_EVERY_SAMPLE);
    CHECK_EQ(s_tof._inter_measurement, 0);
    // The configuration block asks for the whole array.
    CHECK_EQ(s_tof._roi_x, 16);
    CHECK_EQ(s_tof._roi_y, 16);
    CHECK(s_tof._id != PIF_ID_AUTO);
    CHECK(!s_tof._p_task);
    _end();

    // The device is off the port, so another one fits in its place.
    CHECK(_begin());
    _end();
}

static void _testInitChecksModelId(void)
{
    // A bus that answers every read with zeros is no sensor, and nor is another part of the family.
    vl53l1xEmu_Reset(&s_emu);
    s_emu.reg[VL53L1X_REG_IDENTIFICATION_MODEL_ID] = 0x00;
    s_emu.reg[VL53L1X_REG_IDENTIFICATION_MODEL_ID + 1] = 0x00;
    CHECK(!pifVl53l1x_Init(&s_tof, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL));
    CHECK_EQ(pif_error, E_WRONG_DATA);
    // Nothing was written into a device that is not one.
    CHECK_EQ(s_emu.config_writes, 0);

    vl53l1xEmu_Reset(&s_emu);
    s_emu.reg[VL53L1X_REG_IDENTIFICATION_MODEL_ID + 1] = 0xAA;
    CHECK(!pifVl53l1x_Init(&s_tof, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL));
    CHECK_EQ(pif_error, E_WRONG_DATA);
}

static void _testInitNeedsTheFirmware(void)
{
    // The device answers on the bus before its firmware is up, and everything read until then is nothing.
    vl53l1xEmu_Reset(&s_emu);
    s_emu.reg[VL53L1X_REG_FIRMWARE_SYSTEM_STATUS] = 0x00;
    CHECK(!pifVl53l1x_Init(&s_tof, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL));
    CHECK_EQ(pif_error, E_TIMEOUT);
    CHECK_EQ(s_emu.config_writes, 0);

    // A device that is set up but never reports the measurement the calibration needs.
    vl53l1xEmu_Reset(&s_emu);
    s_emu.polls_to_ready = 1;
    CHECK(!pifVl53l1x_Init(&s_tof, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL));
    CHECK_EQ(pif_error, E_TIMEOUT);
    CHECK_EQ(s_emu.clears, 0);
}

static void _testInitTransferFails(void)
{
    // One that never answers at all.
    vl53l1xEmu_Reset(&s_emu);
    s_emu.fail_in = 0;
    CHECK(!pifVl53l1x_Init(&s_tof, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL));
    CHECK_EQ(s_emu.config_writes, 0);

    // One that stops answering after the model ID has been read.
    vl53l1xEmu_Reset(&s_emu);
    s_emu.fail_in = 2;
    CHECK(!pifVl53l1x_Init(&s_tof, PIF_ID_AUTO, &s_port, TOF_ADDR, NULL));
    CHECK_EQ(s_emu.config_writes, 0);
}

static void _testRanging(void)
{
    CHECK(_begin());

    CHECK(pifVl53l1x_StartRanging(&s_tof));
    CHECK(s_tof._ranging);
    CHECK(s_emu.ranging);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_SYSTEM_MODE_START], VL53L1X_MODE_START_RANGING);

    CHECK(pifVl53l1x_StopRanging(&s_tof));
    CHECK(!s_tof._ranging);
    CHECK(!s_emu.ranging);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_SYSTEM_MODE_START], VL53L1X_MODE_START_STOP);

    // A device that stopped answering is not measuring for the driver either.
    CHECK(pifVl53l1x_StartRanging(&s_tof));
    s_emu.fail_in = 0;
    CHECK(!pifVl53l1x_StopRanging(&s_tof));
    CHECK(!s_tof._ranging);
    _end();
}

static void _testDataReady(void)
{
    BOOL ready;

    CHECK(_begin());

    // Nothing is waiting until a measurement has been asked for.
    CHECK(pifVl53l1x_CheckForDataReady(&s_tof, &ready));
    CHECK(!ready);

    s_emu.polls_to_ready = 2;
    CHECK(pifVl53l1x_StartRanging(&s_tof));
    CHECK(pifVl53l1x_CheckForDataReady(&s_tof, &ready));
    CHECK(!ready);
    CHECK(pifVl53l1x_CheckForDataReady(&s_tof, &ready));
    CHECK(!ready);
    CHECK(pifVl53l1x_CheckForDataReady(&s_tof, &ready));
    CHECK(ready);

    // Clearing the interrupt lets go of the measurement, and the next one has to be waited for again.
    CHECK(pifVl53l1x_ClearInterrupt(&s_tof));
    CHECK(pifVl53l1x_CheckForDataReady(&s_tof, &ready));
    CHECK(!ready);

    // The pin can be turned around, and the driver reads the level the other way round with it.
    CHECK(pifVl53l1x_SetInterruptPolarity(&s_tof, FALSE));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_GPIO_HV_MUX_CTRL] & 0x10, 0x10);
    CHECK_EQ(s_tof.__interrupt_polarity, 0);
    s_emu.polls_to_ready = 0;
    s_emu.pending = 0;
    CHECK(pifVl53l1x_CheckForDataReady(&s_tof, &ready));
    CHECK(ready);

    CHECK(pifVl53l1x_SetInterruptPolarity(&s_tof, TRUE));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_GPIO_HV_MUX_CTRL] & 0x10, 0x00);
    CHECK_EQ(s_tof.__interrupt_polarity, 1);
    _end();
}

static void _testResult(void)
{
    // The status the device reports and what the driver makes of it.
    static const struct { uint8_t device; uint8_t status; } table[] = {
        { 9, VL53L1X_RANGE_STATUS_VALID }, { 6, VL53L1X_RANGE_STATUS_SIGMA_FAIL },
        { 4, VL53L1X_RANGE_STATUS_SIGNAL_FAIL }, { 8, VL53L1X_RANGE_STATUS_MIN_RANGE_FAIL },
        { 5, VL53L1X_RANGE_STATUS_OUT_OF_BOUNDS }, { 3, VL53L1X_RANGE_STATUS_HARDWARE_FAIL },
        { 7, VL53L1X_RANGE_STATUS_WRAPAROUND }, { 0, VL53L1X_RANGE_STATUS_NONE },
        { 31, VL53L1X_RANGE_STATUS_NONE }
    };
    PifVl53l1xResult result;
    uint16_t distance;
    size_t t;

    CHECK(_begin());

    vl53l1xEmu_SetResult(&s_emu, 9, 1234, 0x0100, 0x0040, 0x12);
    CHECK(pifVl53l1x_GetResult(&s_tof, &result));
    CHECK_EQ(s_emu.result_reads, 1);
    CHECK_EQ(result.distance, 1234);
    CHECK_EQ(result.range_status, VL53L1X_RANGE_STATUS_VALID);
    // The two rates are 9.7 Mcps in the device and kcps here.
    CHECK_EQ(result.signal_rate, 0x0100 * 8);
    CHECK_EQ(result.ambient_rate, 0x0040 * 8);
    CHECK_EQ(result.spad_count, 0x12);
    // The measurement is left in the instance as well, and the interrupt is not touched by the read.
    CHECK_EQ(s_tof._result.distance, 1234);
    CHECK_EQ(s_emu.clears, TOF_SETUP_CLEARS);

    // Asking for the distance alone reads it out of its own register.
    CHECK(pifVl53l1x_GetDistance(&s_tof, &distance));
    CHECK_EQ(distance, 1234);

    // A rate that will not fit in kcps is held at the largest one that does rather than wrapped around.
    vl53l1xEmu_SetResult(&s_emu, 9, 100, 0x4000, 0x4000, 1);
    CHECK(pifVl53l1x_GetResult(&s_tof, &result));
    CHECK_EQ(result.signal_rate, 0xFFFF);
    CHECK_EQ(result.ambient_rate, 0xFFFF);

    for (t = 0; t < sizeof(table) / sizeof(table[0]); t++) {
        vl53l1xEmu_SetResult(&s_emu, table[t].device, 500, 0, 0, 1);
        CHECK(pifVl53l1x_GetResult(&s_tof, &result));
        CHECK_EQ(result.range_status, table[t].status);
    }

    // The status is the low five bits of the register; the rest of it is not a status.
    vl53l1xEmu_SetResult(&s_emu, 0xE9, 500, 0, 0, 1);
    CHECK(pifVl53l1x_GetResult(&s_tof, &result));
    CHECK_EQ(result.range_status, VL53L1X_RANGE_STATUS_VALID);
    _end();
}

static void _testDistanceMode(void)
{
    CHECK(_begin());

    CHECK(pifVl53l1x_SetDistanceMode(&s_tof, VL53L1X_DISTANCE_MODE_SHORT));
    CHECK_EQ(s_tof._distance_mode, VL53L1X_DISTANCE_MODE_SHORT);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_PHASECAL_CONFIG_TIMEOUT_MACROP], 0x14);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_A], 0x07);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_B], 0x05);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_RANGE_CONFIG_VALID_PHASE_HIGH], 0x38);
    CHECK_EQ(_word(VL53L1X_REG_SD_CONFIG_WOI_SD0), 0x0705);
    CHECK_EQ(_word(VL53L1X_REG_SD_CONFIG_INITIAL_PHASE_SD0), 0x0606);
    // The same 100ms budget, counted in the macro periods of the shorter VCSEL period.
    CHECK_EQ(s_tof._timing_budget, 100);
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_A_HI), 0x02E1);
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_B_HI), 0x0388);

    // 15ms is the shortest budget and only the short mode offers it.
    CHECK(pifVl53l1x_SetTimingBudget(&s_tof, 15));
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_A_HI), 0x001D);
    CHECK(!pifVl53l1x_SetDistanceMode(&s_tof, VL53L1X_DISTANCE_MODE_LONG));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    // The device is measuring over a budget the long mode cannot express, so the instance stays where the
    // budget still means something.
    CHECK_EQ(s_tof._distance_mode, VL53L1X_DISTANCE_MODE_SHORT);
    CHECK_EQ(s_tof._timing_budget, 15);

    CHECK(pifVl53l1x_SetTimingBudget(&s_tof, 33));
    CHECK(pifVl53l1x_SetDistanceMode(&s_tof, VL53L1X_DISTANCE_MODE_LONG));
    CHECK_EQ(s_tof._distance_mode, VL53L1X_DISTANCE_MODE_LONG);
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_A_HI), 0x0060);
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_B_HI), 0x006E);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_A], 0x0F);

    // Budgets the device does not offer, and a mode it does not have.
    CHECK(!pifVl53l1x_SetTimingBudget(&s_tof, 15));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifVl53l1x_SetTimingBudget(&s_tof, 7));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK_EQ(s_tof._timing_budget, 33);
    CHECK(!pifVl53l1x_SetDistanceMode(&s_tof, (PifVl53l1xDistanceMode)3));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    _end();
}

static void _testInterMeasurement(void)
{
    uint32_t period;

    CHECK(_begin());

    // The period is counted in PLL clocks, with the margin the device wants on top of it:
    // 1000 clocks a ms, 100 ms, and 1.075 of that.
    CHECK(pifVl53l1x_SetInterMeasurementPeriod(&s_tof, 100));
    CHECK_EQ(s_tof._inter_measurement, 100);
    period = ((uint32_t)_word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD) << 16) |
            _word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD + 2);
    CHECK_EQ(period, VL53L1X_EMU_CLOCK_PLL * 100UL * 43 / 40);

    // Only the low ten bits of the calibration register are the clock.
    s_emu.reg[VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL] = 0xFC;
    s_emu.reg[VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL + 1] = 0x00;
    CHECK(pifVl53l1x_SetInterMeasurementPeriod(&s_tof, 100));
    period = ((uint32_t)_word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD) << 16) |
            _word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD + 2);
    CHECK_EQ(period, 0UL);

    // 0 is refused, and leaves the device as it was. In the timed mode pifVl53l1x_StartRanging() uses, a
    // period of 0 schedules no measurement after the first: the device then measures once and goes quiet
    // while still answering its address and still reading back a data-ready bit that never comes true,
    // which is the one failure here that nothing downstream can see. A real period first, so that the
    // register holds something a call that went through anyway would be seen to have overwritten.
    s_emu.reg[VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL] = (uint8_t)(VL53L1X_EMU_CLOCK_PLL >> 8);
    s_emu.reg[VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL + 1] = (uint8_t)VL53L1X_EMU_CLOCK_PLL;
    CHECK(pifVl53l1x_SetInterMeasurementPeriod(&s_tof, 100));
    period = ((uint32_t)_word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD) << 16) |
            _word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD + 2);
    CHECK_EQ(period, VL53L1X_EMU_CLOCK_PLL * 100UL * 43 / 40);

    CHECK(!pifVl53l1x_SetInterMeasurementPeriod(&s_tof, 0));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK_EQ(s_tof._inter_measurement, 100);        // untouched, as is the device
    CHECK_EQ(((uint32_t)_word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD) << 16) |
            _word(VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD + 2), period);
    _end();
}

static void _testRoi(void)
{
    CHECK(_begin());

    // A window that fits around the optical centre of the part is centred there.
    CHECK(pifVl53l1x_SetRoi(&s_tof, 4, 4));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_ROI_CONFIG_USER_ROI_CENTRE_SPAD], VL53L1X_EMU_OPTICAL_CENTRE);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_ROI_CONFIG_USER_ROI_REQUESTED_GLOBAL_XY_SIZE], 0x33);

    CHECK_EQ(s_tof._roi_x, 4);
    CHECK_EQ(s_tof._roi_y, 4);

    CHECK(pifVl53l1x_SetRoi(&s_tof, 8, 10));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_ROI_CONFIG_USER_ROI_CENTRE_SPAD], VL53L1X_EMU_OPTICAL_CENTRE);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_ROI_CONFIG_USER_ROI_REQUESTED_GLOBAL_XY_SIZE], 0x97);
    CHECK_EQ(s_tof._roi_x, 8);
    CHECK_EQ(s_tof._roi_y, 10);

    // One that does not is centred on the middle of the array instead.
    CHECK(pifVl53l1x_SetRoi(&s_tof, 16, 16));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_ROI_CONFIG_USER_ROI_CENTRE_SPAD], VL53L1X_ROI_CENTRE_MIDDLE);
    CHECK_EQ(s_emu.reg[VL53L1X_REG_ROI_CONFIG_USER_ROI_REQUESTED_GLOBAL_XY_SIZE], 0xFF);

    CHECK(!pifVl53l1x_SetRoi(&s_tof, 3, 4));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifVl53l1x_SetRoi(&s_tof, 4, 17));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    // A window the device never took is not the one the instance reports.
    CHECK_EQ(s_tof._roi_x, 16);
    CHECK_EQ(s_tof._roi_y, 16);

    // The window can be pointed somewhere else in the array.
    CHECK(pifVl53l1x_SetRoiCenter(&s_tof, 0x20));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_ROI_CONFIG_USER_ROI_CENTRE_SPAD], 0x20);
    _end();
}

static void _testOffsetAndXtalk(void)
{
    int16_t offset;
    uint16_t xtalk;

    CHECK(_begin());

    // The register is in quarters of a mm, and the offsets of the measurement mode are cleared out of the way.
    s_emu.reg[VL53L1X_REG_MM_CONFIG_INNER_OFFSET_MM] = 0x12;
    s_emu.reg[VL53L1X_REG_MM_CONFIG_OUTER_OFFSET_MM] = 0x34;
    CHECK(pifVl53l1x_SetOffset(&s_tof, 20));
    CHECK_EQ(_word(VL53L1X_REG_ALGO_PART_TO_PART_RANGE_OFFSET_MM), 80);
    CHECK_EQ(_word(VL53L1X_REG_MM_CONFIG_INNER_OFFSET_MM), 0);
    CHECK_EQ(_word(VL53L1X_REG_MM_CONFIG_OUTER_OFFSET_MM), 0);
    CHECK(pifVl53l1x_GetOffset(&s_tof, &offset));
    CHECK_EQ(offset, 20);

    // A negative offset comes back as one: the field is signed and only thirteen bits wide.
    CHECK(pifVl53l1x_SetOffset(&s_tof, -20));
    CHECK(pifVl53l1x_GetOffset(&s_tof, &offset));
    CHECK_EQ(offset, -20);
    CHECK(pifVl53l1x_SetOffset(&s_tof, 0));
    CHECK(pifVl53l1x_GetOffset(&s_tof, &offset));
    CHECK_EQ(offset, 0);

    // The crosstalk register is 7.9 kcps, which counts per second go into and come back out of.
    s_emu.reg[VL53L1X_REG_ALGO_CROSSTALK_X_PLANE_GRADIENT_KCPS] = 0x56;
    s_emu.reg[VL53L1X_REG_ALGO_CROSSTALK_Y_PLANE_GRADIENT_KCPS] = 0x78;
    CHECK(pifVl53l1x_SetXtalk(&s_tof, 1000));
    CHECK_EQ(_word(VL53L1X_REG_ALGO_CROSSTALK_PLANE_OFFSET_KCPS), 512);
    CHECK_EQ(_word(VL53L1X_REG_ALGO_CROSSTALK_X_PLANE_GRADIENT_KCPS), 0);
    CHECK_EQ(_word(VL53L1X_REG_ALGO_CROSSTALK_Y_PLANE_GRADIENT_KCPS), 0);
    CHECK(pifVl53l1x_GetXtalk(&s_tof, &xtalk));
    CHECK_EQ(xtalk, 1000);

    CHECK(pifVl53l1x_SetXtalk(&s_tof, 0));
    CHECK_EQ(_word(VL53L1X_REG_ALGO_CROSSTALK_PLANE_OFFSET_KCPS), 0);
    _end();
}

static void _testThresholds(void)
{
    CHECK(_begin());

    // kcps per SPAD into the 9.7 Mcps of the register, and mm into its 14.2.
    CHECK(pifVl53l1x_SetSignalThreshold(&s_tof, 1024));
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_MIN_COUNT_RATE_RTN_LIMIT_MCPS), 128);
    CHECK(pifVl53l1x_SetSigmaThreshold(&s_tof, 15));
    CHECK_EQ(_word(VL53L1X_REG_RANGE_CONFIG_SIGMA_THRESH), 60);
    CHECK(!pifVl53l1x_SetSigmaThreshold(&s_tof, 0x4000));
    CHECK_EQ(pif_error, E_INVALID_PARAM);

    // A window picks out the measurements the device reports; the thresholds are its edges.
    CHECK(pifVl53l1x_SetDistanceThreshold(&s_tof, VL53L1X_WINDOW_IN_WINDOW, 100, 300));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO], VL53L1X_WINDOW_IN_WINDOW);
    CHECK_EQ(_word(VL53L1X_REG_SYSTEM_THRESH_LOW), 100);
    CHECK_EQ(_word(VL53L1X_REG_SYSTEM_THRESH_HIGH), 300);
    CHECK_EQ(s_tof._window, VL53L1X_WINDOW_IN_WINDOW);

    // The window is replaced rather than gathered, so a second call does not leave the first one in.
    CHECK(pifVl53l1x_SetDistanceThreshold(&s_tof, VL53L1X_WINDOW_ABOVE_HIGH, 100, 300));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO], VL53L1X_WINDOW_ABOVE_HIGH);

    // The bit that adds the measurements with no target is not a window and stays where it is.
    s_emu.reg[VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO] |= VL53L1X_INTERRUPT_NO_TARGET;
    CHECK(pifVl53l1x_SetDistanceThreshold(&s_tof, VL53L1X_WINDOW_BELOW_LOW, 100, 300));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO],
            VL53L1X_INTERRUPT_NO_TARGET | VL53L1X_WINDOW_BELOW_LOW);

    CHECK(pifVl53l1x_SetDistanceThreshold(&s_tof, VL53L1X_WINDOW_EVERY_SAMPLE, 0, 0));
    CHECK_EQ(s_emu.reg[VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO],
            VL53L1X_INTERRUPT_NO_TARGET | VL53L1X_INTERRUPT_NEW_SAMPLE);
    CHECK_EQ(s_tof._window, VL53L1X_WINDOW_EVERY_SAMPLE);

    CHECK(!pifVl53l1x_SetDistanceThreshold(&s_tof, (PifVl53l1xWindow)5, 0, 0));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    _end();
}

static void _testReadingTask(void)
{
    CHECK(_begin());
    CHECK(pifVl53l1x_AttachTaskForReading(&s_tof, PIF_ID_AUTO, 20, _evtRead, TRUE, NULL));
    CHECK(s_tof._p_task);

    // Nothing to collect while the device is not measuring: the status register would hand the measurement
    // that was read last over again.
    s_emu.result_reads = 0;
    CHECK_EQ(_doTask(s_tof._p_task), 0);
    CHECK_EQ(s_reads, 0);
    CHECK_EQ(s_emu.result_reads, 0);

    vl53l1xEmu_SetResult(&s_emu, 9, 850, 0x0080, 0x0010, 8);
    s_emu.polls_to_ready = 1;
    CHECK(pifVl53l1x_StartRanging(&s_tof));

    // The first pass finds nothing waiting yet.
    CHECK_EQ(_doTask(s_tof._p_task), 0);
    CHECK_EQ(s_reads, 0);

    // The second reads the measurement out, clears the interrupt and hands it over.
    CHECK_EQ(_doTask(s_tof._p_task), 0);
    CHECK_EQ(s_reads, 1);
    CHECK(s_result);
    CHECK_EQ(s_measure.distance, 850);
    CHECK_EQ(s_measure.range_status, VL53L1X_RANGE_STATUS_VALID);
    CHECK_EQ(s_measure.signal_rate, 0x0080 * 8);
    CHECK_EQ(s_emu.clears, TOF_SETUP_CLEARS + 1);
    CHECK(!s_emu.data_ready);

    // A device that stops answering is reported rather than passed over, and the poll after it waits.
    s_emu.fail_in = 0;
    CHECK_EQ(_doTask(s_tof._p_task), VL53L1X_RETRY_DELAY_US);
    CHECK_EQ(s_reads, 2);
    CHECK(!s_result);
    // The measurement handed over on that path is the one before it.
    CHECK_EQ(s_measure.distance, 850);

    // An interrupt from the pin only brings the task forward; the task still asks the device itself.
    s_emu.fail_in = -1;
    s_emu.polls_to_ready = 0;
    s_emu.pending = 0;
    pifVl53l1x_sigReceiveInterrupt(&s_tof);
    CHECK_EQ(_doTask(s_tof._p_task), 0);
    CHECK_EQ(s_reads, 3);
    CHECK(s_result);

    // The task goes with the instance.
    _end();
    CHECK(!s_tof._p_task);

    // A task without a read event reads the measurements and throws them away.
    CHECK(_begin());
    CHECK(pifVl53l1x_AttachTaskForReading(&s_tof, PIF_ID_AUTO, 20, NULL, TRUE, "TOF"));
    CHECK(pifVl53l1x_StartRanging(&s_tof));
    CHECK_EQ(_doTask(s_tof._p_task), 0);
    CHECK_EQ(s_emu.clears, TOF_SETUP_CLEARS + 1);
    _end();

    CHECK(!pifVl53l1x_AttachTaskForReading(&s_tof, PIF_ID_AUTO, 0, _evtRead, TRUE, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
}

static void _testI2cAddress(void)
{
    BOOL ready;

    CHECK(_begin());

    // The write goes to the address the device is at now, and both it and the instance are at the new one
    // from its acknowledge on.
    CHECK(pifVl53l1x_SetI2cAddress(&s_tof, 0x30));
    CHECK_EQ(s_emu.addr, 0x30);
    CHECK_EQ(((PifI2cDevice *)s_tof._p_device)->addr, 0x30);
    CHECK(pifVl53l1x_CheckForDataReady(&s_tof, &ready));

    CHECK(!pifVl53l1x_SetI2cAddress(&s_tof, 0x80));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK_EQ(s_emu.addr, 0x30);
    _end();
}


static const struct
{
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { _testInitParams, "init parameters" },
    { _testInit, "init" },
    { _testInitChecksModelId, "init checks the model ID" },
    { _testInitNeedsTheFirmware, "init needs the firmware" },
    { _testInitTransferFails, "a transfer of the setup fails" },
    { _testRanging, "ranging starts and stops" },
    { _testDataReady, "data ready and the interrupt polarity" },
    { _testResult, "reading a measurement" },
    { _testDistanceMode, "distance mode and timing budget" },
    { _testInterMeasurement, "inter-measurement period" },
    { _testRoi, "region of interest" },
    { _testOffsetAndXtalk, "offset and crosstalk" },
    { _testThresholds, "signal, sigma and distance thresholds" },
    { _testReadingTask, "reading by task" },
    { _testI2cAddress, "the I2C address moves" },
};


static BOOL _portSetup(void)
{
    // One task for the reading task of the driver.
    return pifTaskManager_Init(1, 0);
}

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_vl53l1x: setup failed (%d)\n", pif_error);
        return 1;
    }
    if (!pifI2cPort_Init(&s_port, PIF_ID_AUTO, 1)) {
        printf("pif_vl53l1x: port failed (%d)\n", pif_error);
        return 1;
    }
    s_port.act_read = _actRead;
    s_port.act_write = _actWrite;

    printf("pif_vl53l1x\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        // A test that gave up in the middle left its device on the port, which only takes one, and a task
        // it gave back is only collected by a pass of the loop.
        pifVl53l1x_Clear(&s_tof);
        pifTaskManager_Loop();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    pifI2cPort_Clear(&s_port);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
