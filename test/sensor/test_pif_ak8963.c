// SPDX-License-Identifier: BSD-3-Clause
// PifAk8963 against an AK8963 in memory on a fake I2C port: the identification, the fuse ROM the deviation of
// the axes comes out of, the mode changes that go through power down, the order and the scaling of a reading,
// the reading that waits for nothing, and the self test.
#include "ak8963_emu.h"

#include "sensor/mag/pif_ak8963_i2c.h"
#include "sensor/mag/pif_ak8963_spi.h"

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

#define CHECK_NEAR(GOT, EXP) \
    do { \
        double d = (double)(GOT) - (double)(EXP); \
        if (d < -0.001 || d > 0.001) { \
            printf("  FAIL %s:%d: %s is %f, expected %f\n", __FILE__, __LINE__, #GOT, \
                   (double)(GOT), (double)(EXP)); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

// The sensitivity of the two resolutions in LSb per Gauss: 0.15uT per LSb at 16 bit, 0.6uT at 14 bit.
#define GAIN_16BIT	(100.0 / 0.15)
#define GAIN_14BIT	(100.0 / 0.6)


static BOOL s_failed;
static uint32_t s_now_us;

static PifI2cPort s_port;
static Ak8963Emu s_emu;
static PifImuSensor s_imu_sensor;
static PifAk8963 s_mag;
static PifSpiPort s_spi_port;
static PifAk8963 s_spi_mag;
static uint32_t s_spi_iaddr;
static int s_spi_calls;


static uint32_t _timer1us(void)
{
    return s_now_us;
}

static PifI2cReturn _actRead(PifI2cDevice *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (p_device->addr != AK8963_I2C_ADDR(0)) return IR_ERROR;
    return ak8963Emu_Read(&s_emu, iaddr, isize, p_data, size);
}

static PifI2cReturn _actWrite(PifI2cDevice *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (p_device->addr != AK8963_I2C_ADDR(0)) return IR_ERROR;
    return ak8963Emu_Write(&s_emu, iaddr, isize, p_data, size);
}

// The same device on SPI: the board in front of it frames a register access as the address byte and then the
// data, with bit 7 of the address saying read, and the registers behind it are the ones above.
static void _actSpiSelect(PifSpiDevice *p_device, BOOL select)
{
    (void)p_device;
    if (select) s_spi_calls = 0;
}

static BOOL _actSpiTransfer(PifSpiPort *p_port, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    (void)p_port;

    // The first transfer of the frame carries the address, the one after it the data.
    if (!s_spi_calls++) {
        s_spi_iaddr = p_write ? p_write[0] : 0;
        return TRUE;
    }

    if (p_read) {
        return ak8963Emu_Read(&s_emu, s_spi_iaddr & ~PIF_AK8963_SPI_READ_BIT, 1, p_read, size) == IR_COMPLETE;
    }
    return ak8963Emu_Write(&s_emu, s_spi_iaddr, 1, (uint8_t *)p_write, size) == IR_COMPLETE;
}

static BOOL _begin(void)
{
    ak8963Emu_Reset(&s_emu);
    pifImuSensor_Init(&s_imu_sensor);
    return pifAk8963I2c_Init(&s_mag, PIF_ID_AUTO, &s_port, AK8963_I2C_ADDR(0), NULL, &s_imu_sensor);
}

// The deviation of the axes is not what a reading is about, so the tests that look at one take it out.
static void _noScale(void)
{
    int axis;

    for (axis = 0; axis < AXIS_COUNT; axis++) s_mag.scale[axis] = 1.0f;
}

static void _end(void)
{
    pifAk8963I2c_Clear(&s_mag);
}

static void _testInitParams(void)
{
    PifAk8963 mag;

    ak8963Emu_Reset(&s_emu);
    CHECK(!pifAk8963I2c_Init(NULL, PIF_ID_AUTO, &s_port, AK8963_I2C_ADDR(0), NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifAk8963I2c_Init(&mag, PIF_ID_AUTO, NULL, AK8963_I2C_ADDR(0), NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifAk8963I2c_Init(&mag, PIF_ID_AUTO, &s_port, AK8963_I2C_ADDR(0), NULL, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
}

static void _testDetect(void)
{
    ak8963Emu_Reset(&s_emu);
    CHECK(pifAk8963I2c_Detect(&s_port, AK8963_I2C_ADDR(0), NULL));

    // Another device that answers at the same address is not this one.
    ak8963Emu_Reset(&s_emu);
    s_emu.wia = 0x68;
    CHECK(!pifAk8963I2c_Detect(&s_port, AK8963_I2C_ADDR(0), NULL));

    // A bus with pull-ups and nothing on it reads as ones.
    ak8963Emu_Reset(&s_emu);
    s_emu.wia = 0xFF;
    CHECK(!pifAk8963I2c_Detect(&s_port, AK8963_I2C_ADDR(0), NULL));

    ak8963Emu_Reset(&s_emu);
    s_emu.fail_in = 0;
    CHECK(!pifAk8963I2c_Detect(&s_port, AK8963_I2C_ADDR(0), NULL));

    // Nothing answers at the other three addresses the device can be strapped to.
    ak8963Emu_Reset(&s_emu);
    CHECK(!pifAk8963I2c_Detect(&s_port, AK8963_I2C_ADDR(1), NULL));
}

static void _testInitReadsTheFuseRom(void)
{
    CHECK(_begin());

    // The device starts from its reset state, and the fuse ROM is read in the mode of its own: a device
    // that was not put into it answers the read with an error.
    CHECK_EQ(s_emu.resets, 1);

    // (ASA - 128) / 256 + 1, out of the 160, 128 and 64 the fuse ROM of this one holds.
    CHECK_EQ(s_mag._asa[AXIS_X], 160);
    CHECK_NEAR(s_mag.scale[AXIS_X], 1.125f);
    CHECK_NEAR(s_mag.scale[AXIS_Y], 1.0f);
    CHECK_NEAR(s_mag.scale[AXIS_Z], 0.75f);

    // The device is left measuring at 100Hz with 16 bit resolution, and every mode it went through on the
    // way was entered from power down.
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_2 | AK8963_BIT_16);
    CHECK(!s_emu.bad_mode_change);
    CHECK_NEAR(s_imu_sensor._mag_gain, GAIN_16BIT);
    CHECK(s_imu_sensor._measure & IMU_MEASURE_MAGNETO);
    CHECK(s_mag._id != PIF_ID_AUTO);
    _end();

    // The device is off the port, so another one fits in its place.
    CHECK(_begin());
    _end();
}

static void _testInitGivesUp(void)
{
    int transfers;

    // A device that does not answer at all is not set up.
    ak8963Emu_Reset(&s_emu);
    pifImuSensor_Init(&s_imu_sensor);
    s_emu.fail_in = 0;
    CHECK(!pifAk8963I2c_Init(&s_mag, PIF_ID_AUTO, &s_port, AK8963_I2C_ADDR(0), NULL, &s_imu_sensor));
    CHECK(!(s_imu_sensor._measure & IMU_MEASURE_MAGNETO));

    // One that stops at the very last transfer of the setup, which is checked like all the others.
    CHECK(_begin());
    transfers = s_emu.transfers;
    _end();
    ak8963Emu_Reset(&s_emu);
    pifImuSensor_Init(&s_imu_sensor);
    s_emu.fail_in = transfers - 1;
    CHECK(!pifAk8963I2c_Init(&s_mag, PIF_ID_AUTO, &s_port, AK8963_I2C_ADDR(0), NULL, &s_imu_sensor));
    CHECK(!(s_imu_sensor._measure & IMU_MEASURE_MAGNETO));
}

static void _testSetMode(void)
{
    CHECK(_begin());

    // 14 bit at 8Hz, and the gain of the IMU sensor follows the resolution.
    CHECK(pifAk8963_SetMode(&s_mag, AK8963_MODE_CONTINUOUS_1, AK8963_BIT_14));
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_1 | AK8963_BIT_14);
    CHECK_NEAR(s_imu_sensor._mag_gain, GAIN_14BIT);

    CHECK(pifAk8963_SetMode(&s_mag, AK8963_MODE_SINGLE, AK8963_BIT_16));
    CHECK_NEAR(s_imu_sensor._mag_gain, GAIN_16BIT);
    // One measurement is all the single mode makes, and the device powers down behind it.
    CHECK_EQ(s_emu.cntl1 & AK8963_MODE_MASK, AK8963_MODE_POWER_DOWN);

    CHECK(pifAk8963_SetMode(&s_mag, AK8963_MODE_POWER_DOWN, AK8963_BIT_16));
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_POWER_DOWN | AK8963_BIT_16);

    // Not one of them went from a mode into another one without power down in between.
    CHECK(!s_emu.bad_mode_change);

    s_emu.fail_in = 0;
    CHECK(!pifAk8963_SetMode(&s_mag, AK8963_MODE_CONTINUOUS_2, AK8963_BIT_16));
    _end();
}

static void _testReadMag(void)
{
    int16_t mag[AXIS_COUNT];

    CHECK(_begin());
    _noScale();

    s_emu.field[AXIS_X] = -1600;
    s_emu.field[AXIS_Y] = 2345;
    s_emu.field[AXIS_Z] = -456;
    // The measurement in the output registers is the one before these, so one reading passes first.
    CHECK(pifAk8963_ReadMag(&s_mag, mag));
    CHECK(pifAk8963_ReadMag(&s_mag, mag));
    CHECK_EQ(mag[AXIS_X], -1600);
    CHECK_EQ(mag[AXIS_Y], 2345);
    CHECK_EQ(mag[AXIS_Z], -456);

    // The deviation of the axes multiplies what comes out.
    s_mag.scale[AXIS_X] = 1.125f;
    s_mag.scale[AXIS_Z] = 0.75f;
    CHECK(pifAk8963_ReadMag(&s_mag, mag));
    CHECK_EQ(mag[AXIS_X], -1800);
    CHECK_EQ(mag[AXIS_Y], 2345);
    CHECK_EQ(mag[AXIS_Z], -342);

    // A deviation of up to 1.5 takes the top of the range past what an int16_t carries, and there it stops.
    s_mag.scale[AXIS_X] = 1.5f;
    s_mag.scale[AXIS_Z] = 1.5f;
    s_emu.field[AXIS_X] = 32000;
    s_emu.field[AXIS_Z] = -32000;
    CHECK(pifAk8963_ReadMag(&s_mag, mag));
    CHECK(pifAk8963_ReadMag(&s_mag, mag));
    CHECK_EQ(mag[AXIS_X], 32767);
    CHECK_EQ(mag[AXIS_Z], -32768);
    _noScale();

    // Nothing is read while the device has no measurement to give.
    s_emu.ready = FALSE;
    CHECK(!pifAk8963_ReadMag(&s_mag, mag));

    // A field past the range of the device is reported in ST2, and there is no measurement in it.
    s_emu.ready = TRUE;
    s_emu.overflow = TRUE;
    CHECK(!pifAk8963_ReadMag(&s_mag, mag));
    CHECK_EQ(pif_error, E_WRONG_DATA);
    s_emu.overflow = FALSE;

    s_emu.fail_in = 0;
    CHECK(!pifAk8963_ReadMag(&s_mag, mag));
    _end();
}

static void _testReadMagAsync(void)
{
    int16_t mag[AXIS_COUNT];

    CHECK(_begin());
    _noScale();

    s_emu.field[AXIS_X] = 111;
    s_emu.field[AXIS_Y] = -222;
    s_emu.field[AXIS_Z] = 333;
    // The measurement in the output registers is the one before these, so one reading passes first.
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK_EQ(s_mag._state, AK8963_STATE_READ_ST1);
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK_EQ(s_mag._state, AK8963_STATE_READ_DATA);
    CHECK(pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK_EQ(s_mag._state, AK8963_STATE_IDLE);

    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK(pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK_EQ(mag[AXIS_X], 111);
    CHECK_EQ(mag[AXIS_Y], -222);
    CHECK_EQ(mag[AXIS_Z], 333);

    // A device with nothing to give is left alone until the next time round.
    s_emu.ready = FALSE;
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK_EQ(s_mag._state, AK8963_STATE_IDLE);

    // A transfer that fails starts over, and the port is left free.
    s_emu.ready = TRUE;
    s_emu.fail_in = 0;
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK_EQ(s_mag._state, AK8963_STATE_IDLE);
    s_emu.fail_in = -1;
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK(!pifAk8963_ReadMagAsync(&s_mag, mag));
    CHECK(pifAk8963_ReadMagAsync(&s_mag, mag));
    _end();
}

static void _testSelfTest(void)
{
    int16_t mag[AXIS_COUNT];

    CHECK(_begin());

    // The coil of the device makes a field of 100, -100 and -2000 here, which the deviation of the axes
    // turns into 112, -100 and -1500. All three are within the limits the datasheet gives for 16 bit.
    CHECK(pifAk8963_SelfTest(&s_mag, mag));
    CHECK_EQ(mag[AXIS_X], 112);
    CHECK_EQ(mag[AXIS_Y], -100);
    CHECK_EQ(mag[AXIS_Z], -1500);

    // The coil is off again and the device is back at what it was doing before the test.
    CHECK_EQ(s_emu.astc, 0);
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_2 | AK8963_BIT_16);
    CHECK(!s_emu.bad_mode_change);

    // An axis outside its limits is a device that does not measure, and the test says so without keeping
    // anything of what it read.
    s_emu.self_test[AXIS_Z] = -500;
    CHECK(!pifAk8963_SelfTest(&s_mag, mag));
    CHECK_EQ(pif_error, E_WRONG_DATA);
    CHECK_EQ(s_emu.astc, 0);
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_2 | AK8963_BIT_16);
    s_emu.self_test[AXIS_Z] = -2000;

    // The limits of 14 bit are the ones of 16 bit over four, so the same field fails there.
    CHECK(pifAk8963_SetMode(&s_mag, AK8963_MODE_CONTINUOUS_1, AK8963_BIT_14));
    CHECK(!pifAk8963_SelfTest(&s_mag, mag));
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_1 | AK8963_BIT_14);
    CHECK(pifAk8963_SetMode(&s_mag, AK8963_MODE_CONTINUOUS_2, AK8963_BIT_16));

    // A device that never reports a measurement ready is given up on after the timeout, and is still left
    // the way it was found.
    s_emu.not_ready_reads = 10000;
    s_emu.ms_per_status_read = 10;
    CHECK(!pifAk8963_SelfTest(&s_mag, mag));
    CHECK_EQ(pif_error, E_TIMEOUT);
    CHECK_EQ(s_emu.astc, 0);
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_2 | AK8963_BIT_16);
    s_emu.not_ready_reads = 0;
    s_emu.ms_per_status_read = 0;

    s_emu.fail_in = 0;
    CHECK(!pifAk8963_SelfTest(&s_mag, mag));
    _end();
}

static void _testReadMagThroughTheImuSensor(void)
{
    int16_t raw[AXIS_COUNT];
    float mag[AXIS_COUNT];

    CHECK(_begin());
    _noScale();

    s_emu.field[AXIS_X] = 2000;
    s_emu.field[AXIS_Y] = -4000;
    s_emu.field[AXIS_Z] = 0;
    CHECK(pifAk8963_ReadMag(&s_mag, raw));

    // The driver registered itself as the magnetometer of the IMU sensor, which turns the raw values into
    // Gauss with the gain of the resolution: 0.15uT per LSb, and 100uT to the Gauss.
    CHECK(pifImuSensor_ReadMag(&s_imu_sensor, mag));
    CHECK_NEAR(mag[AXIS_X], 3.0f);
    CHECK_NEAR(mag[AXIS_Y], -6.0f);
    CHECK_NEAR(mag[AXIS_Z], 0.0f);
    _end();
}

static void _testSpi(void)
{
    int16_t mag[AXIS_COUNT];
    int axis;

    ak8963Emu_Reset(&s_emu);
    CHECK(pifAk8963Spi_Detect(&s_spi_port, NULL));

    // Another device that answers on the port is not this one.
    ak8963Emu_Reset(&s_emu);
    s_emu.wia = 0x68;
    CHECK(!pifAk8963Spi_Detect(&s_spi_port, NULL));

    // The setup is the one of the I2C side, down to the fuse ROM and the mode it leaves the device in:
    // the driver speaks registers and the bus under them is the port's business.
    ak8963Emu_Reset(&s_emu);
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(pifAk8963Spi_Init(&s_spi_mag, PIF_ID_AUTO, &s_spi_port, NULL, &s_imu_sensor));
    CHECK_EQ(s_emu.resets, 1);
    CHECK_NEAR(s_spi_mag.scale[AXIS_X], 1.125f);
    CHECK_NEAR(s_spi_mag.scale[AXIS_Z], 0.75f);
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_2 | AK8963_BIT_16);
    CHECK(!s_emu.bad_mode_change);
    CHECK_NEAR(s_imu_sensor._mag_gain, GAIN_16BIT);
    CHECK(s_imu_sensor._measure & IMU_MEASURE_MAGNETO);

    for (axis = 0; axis < AXIS_COUNT; axis++) s_spi_mag.scale[axis] = 1.0f;
    s_emu.field[AXIS_X] = -1600;
    s_emu.field[AXIS_Y] = 2345;
    s_emu.field[AXIS_Z] = -456;
    // The measurement in the output registers is the one before these, so one reading passes first.
    CHECK(pifAk8963_ReadMag(&s_spi_mag, mag));
    CHECK(pifAk8963_ReadMag(&s_spi_mag, mag));
    CHECK_EQ(mag[AXIS_X], -1600);
    CHECK_EQ(mag[AXIS_Y], 2345);
    CHECK_EQ(mag[AXIS_Z], -456);

    CHECK(pifAk8963_SetMode(&s_spi_mag, AK8963_MODE_CONTINUOUS_1, AK8963_BIT_14));
    CHECK_EQ(s_emu.cntl1, AK8963_MODE_CONTINUOUS_1 | AK8963_BIT_14);
    CHECK_NEAR(s_imu_sensor._mag_gain, GAIN_14BIT);

    CHECK(pifAk8963Spi_Clear(&s_spi_mag));

    // The device is off the port, so another one fits in its place.
    ak8963Emu_Reset(&s_emu);
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(pifAk8963Spi_Init(&s_spi_mag, PIF_ID_AUTO, &s_spi_port, NULL, &s_imu_sensor));
    CHECK(pifAk8963Spi_Clear(&s_spi_mag));
}


static const struct
{
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { _testInitParams, "init parameters" },
    { _testDetect, "detect" },
    { _testInitReadsTheFuseRom, "init reads the fuse ROM" },
    { _testInitGivesUp, "init gives up" },
    { _testSetMode, "set mode" },
    { _testReadMag, "read" },
    { _testReadMagAsync, "read without waiting" },
    { _testSelfTest, "self test" },
    { _testReadMagThroughTheImuSensor, "read through the IMU sensor" },
    { _testSpi, "the same device on SPI" },
};

static BOOL _portSetup(void)
{
    return TRUE;
}

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_ak8963: setup failed (%d)\n", pif_error);
        return 1;
    }
    if (!pifI2cPort_Init(&s_port, PIF_ID_AUTO, 1)) {
        printf("pif_ak8963: port failed (%d)\n", pif_error);
        return 1;
    }
    s_port.act_read = _actRead;
    s_port.act_write = _actWrite;
    if (!pifSpiPort_Init(&s_spi_port, PIF_ID_AUTO, 1)) {
        printf("pif_ak8963: SPI port failed (%d)\n", pif_error);
        return 1;
    }
    s_spi_port.act_select = _actSpiSelect;
    s_spi_port.act_transfer = _actSpiTransfer;

    printf("pif_ak8963\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        // A test that gave up in the middle left its device on the port, which only takes one.
        pifAk8963I2c_Clear(&s_mag);
        pifAk8963Spi_Clear(&s_spi_mag);
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    pifI2cPort_Clear(&s_port);
    pifSpiPort_Clear(&s_spi_port);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
