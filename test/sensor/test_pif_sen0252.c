// SPDX-License-Identifier: BSD-3-Clause
// PifSen0252 against the chips of the module in memory: a BMX160 with the BMM150 die behind its indirect
// interface, and a BMP388, both on one fake I2C port.
//
// What these tests are mostly about is the one thing the module is picked for: the magnetometer is set up
// once, through MAG_IF, and is read out of the data registers of the BMX160 afterwards -- in the same
// transfer as the gyroscope and the accelerometer, which pifBmx160_ReadAll() is checked to do. A module
// whose die does not answer has to go on flying on its other two sensors, which is checked as well.
#include "sen0252_emu.h"

#include "sensor/imu/pif_sen0252.h"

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

#define IMU_ADDR		BMX160_I2C_ADDR(0)
#define BARO_ADDR		BMP388_I2C_ADDR(1)

// The sensitivity of the magnetometer die in LSb per Gauss: 0.3uT per LSb, 100uT to the Gauss.
#define MAG_GAIN		(100.0 / 0.3)


// Trimming picked so that the compensation can be worked out by hand. T2, T3 and every pressure
// coefficient but P1 and P5 are zero, so with a raw temperature of par_t1 the compensated temperature is
// exactly 0 DegC, and the pressure is then par_p5 + raw * par_p1 Pa.
//
//   NVM_PAR_T1 = 100     -> par_t1 = 100 / 2^-8   = 25600
//   NVM_PAR_P1 = 17408   -> par_p1 = (17408 - 2^14) / 2^20 = 0.0009765625
//   NVM_PAR_P5 = 12500   -> par_p5 = 12500 / 2^-3 = 100000 Pa
static const uint8_t c_calib[BMP388_CALIB_LENGTH] = {
    0x64, 0x00,		// NVM_PAR_T1 = 100
    0x00, 0x00,		// NVM_PAR_T2 = 0
    0x00,			// NVM_PAR_T3 = 0
    0x00, 0x44,		// NVM_PAR_P1 = 17408
    0x00, 0x00,		// NVM_PAR_P2 = 0
    0x00,			// NVM_PAR_P3 = 0
    0x00,			// NVM_PAR_P4 = 0
    0xD4, 0x30,		// NVM_PAR_P5 = 12500
    0x00, 0x00,		// NVM_PAR_P6 = 0
    0x00,			// NVM_PAR_P7 = 0
    0x00,			// NVM_PAR_P8 = 0
    0x00, 0x00,		// NVM_PAR_P9 = 0
    0x00,			// NVM_PAR_P10 = 0
    0x00			// NVM_PAR_P11 = 0
};

#define RAW_TEMPERATURE		25600		// par_t1, so the compensated temperature is 0 DegC
#define RAW_PRESSURE		1024		// 100000 + 1024 * 0.0009765625 = 100001 Pa
#define COMP_PRESSURE		1000.01		// hPa


static BOOL s_failed;
static uint32_t s_now_us;

static PifI2cPort s_port;
static Bmx160Emu s_imu_emu;
static Bmp388Emu s_baro_emu;
static PifImuSensor s_imu_sensor;
static PifSen0252 s_sen0252;


static uint32_t _timer1us(void)
{
    return s_now_us;
}

static PifI2cReturn _actRead(PifI2cDevice *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (p_device->addr == IMU_ADDR) return bmx160Emu_Read(&s_imu_emu, iaddr, isize, p_data, size);
    if (p_device->addr == BARO_ADDR) return bmp388Emu_Read(&s_baro_emu, iaddr, isize, p_data, size);
    return IR_ERROR;
}

static PifI2cReturn _actWrite(PifI2cDevice *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (p_device->addr == IMU_ADDR) return bmx160Emu_Write(&s_imu_emu, iaddr, isize, p_data, size);
    if (p_device->addr == BARO_ADDR) return bmp388Emu_Write(&s_baro_emu, iaddr, isize, p_data, size);
    return IR_ERROR;
}

// What the gyroscope and the accelerometer measure, in the registers the chip holds them in: each axis
// LSB first, the gyroscope from DATA_8 and the accelerometer from DATA_14.
static void _setAxes(uint8_t reg, int16_t x, int16_t y, int16_t z)
{
    int16_t axis[AXIS_COUNT];
    int i;

    axis[AXIS_X] = x;
    axis[AXIS_Y] = y;
    axis[AXIS_Z] = z;
    for (i = 0; i < AXIS_COUNT; i++) {
        s_imu_emu.reg[reg + i * 2] = (uint8_t)axis[i];
        s_imu_emu.reg[reg + i * 2 + 1] = (uint8_t)((uint16_t)axis[i] >> 8);
    }
}

static void _setMotion(int16_t gx, int16_t gy, int16_t gz, int16_t ax, int16_t ay, int16_t az)
{
    _setAxes(BMX160_REG_DATA_8, gx, gy, gz);
    _setAxes(BMX160_REG_DATA_14, ax, ay, az);
}

// What a reading task would be given. The values are only kept, so that the test can see that one arrived.
static int s_baro_reads;
static float s_baro_pressure;
static float s_baro_temperature;

static void _evtBaroRead(float pressure, float temperature)
{
    s_baro_reads++;
    s_baro_pressure = pressure;
    s_baro_temperature = temperature;
}

static BOOL _begin(PifSen0252Param *p_param, BOOL with_baro)
{
    bmx160Emu_Reset(&s_imu_emu);
    bmp388Emu_Reset(&s_baro_emu);
    bmp388Emu_SetCalib(&s_baro_emu, c_calib);
    s_baro_emu.raw_pressure = RAW_PRESSURE;
    s_baro_emu.raw_temperature = RAW_TEMPERATURE;
    pifImuSensor_Init(&s_imu_sensor);
    return pifSen0252_Init(&s_sen0252, PIF_ID_AUTO, &s_port, IMU_ADDR, with_baro ? BARO_ADDR : 0, NULL,
            p_param, &s_imu_sensor);
}

static void _end(void)
{
    pifSen0252_Clear(&s_sen0252);
}

static void _testInitParams(void)
{
    bmx160Emu_Reset(&s_imu_emu);
    pifImuSensor_Init(&s_imu_sensor);

    CHECK(!pifSen0252_Init(NULL, PIF_ID_AUTO, &s_port, IMU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifSen0252_Init(&s_sen0252, PIF_ID_AUTO, NULL, IMU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifSen0252_Init(&s_sen0252, PIF_ID_AUTO, &s_port, IMU_ADDR, 0, NULL, NULL, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);

    // Nothing was asked of the chip, so nothing was taken from the port either.
    CHECK_EQ(s_imu_emu.transfers, 0);
}

static void _testDetect(void)
{
    bmx160Emu_Reset(&s_imu_emu);
    CHECK(pifSen0252_Detect(&s_port, IMU_ADDR, NULL));

    // The barometer answers at its own address and is no BMX160.
    CHECK(!pifSen0252_Detect(&s_port, BARO_ADDR, NULL));

    // Something else at the address of the BMX160.
    s_imu_emu.reg[BMX160_REG_CHIP_ID] = 0xD1;		// a BMI160
    CHECK(!pifSen0252_Detect(&s_port, IMU_ADDR, NULL));

    s_imu_emu.reg[BMX160_REG_CHIP_ID] = BMX160_WHO_AM_I_CONST;
    s_imu_emu.fail_in = 0;
    CHECK(!pifSen0252_Detect(&s_port, IMU_ADDR, NULL));
}

static void _testInit(void)
{
    CHECK(_begin(NULL, TRUE));

    // The chip was reset, and both of its sensors and the interface to its die were brought up.
    CHECK_EQ(s_imu_emu.resets, 1);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_PMU_STATUS],
            BMX160_PS_ACC_PMU(BMX160_PMU_NORMAL) | BMX160_PS_GYR_PMU(BMX160_PMU_NORMAL) |
            BMX160_PS_MAG_PMU(BMX160_PMU_NORMAL));

    // All three sensors reached the IMU sensor, with the gains of the ranges the reset left behind:
    // 2000dps and 2g.
    CHECK_EQ(s_imu_sensor._measure,
            IMU_MEASURE_GYROSCOPE | IMU_MEASURE_ACCELERO | IMU_MEASURE_MAGNETO);
    CHECK_NEAR(s_imu_sensor._gyro_gain, 16.4);
    CHECK_NEAR(s_imu_sensor._accel_gain, 16384.0);
    CHECK_NEAR(s_imu_sensor._mag_gain, MAG_GAIN);
    CHECK(pifSen0252_HasMag(&s_sen0252));

    // The barometer is its own device, reset and read out the same way.
    CHECK_EQ(s_baro_emu.resets, 1);
    CHECK_EQ(s_sen0252._bmp388._chip_id, BMP388_WHO_AM_I_CONST);
    CHECK(s_sen0252._bmp388._p_device != NULL);

    _end();
    CHECK(s_sen0252._bmx160._p_device == NULL);
    CHECK(s_sen0252._bmp388._p_device == NULL);
    CHECK_EQ(s_imu_sensor._measure, 0);
}

static void _testMagSetup(void)
{
    CHECK(_begin(NULL, FALSE));

    // The die was taken out of suspend, given the regular preset of the datasheet and put in forced mode,
    // which is the chip's to trigger from here on.
    CHECK_EQ(s_imu_emu.mag.reg[BMX160_MAG_REG_POWER], BMX160_MAG_POWER_ON);
    CHECK_EQ(s_imu_emu.mag.reg[BMX160_MAG_REG_REP_XY], BMX160_MAG_REP_XY_REGULAR);
    CHECK_EQ(s_imu_emu.mag.reg[BMX160_MAG_REG_REP_Z], BMX160_MAG_REP_Z_REGULAR);
    CHECK_EQ(s_imu_emu.mag.reg[BMX160_MAG_REG_OP_MODE], BMX160_MAG_OP_MODE_FORCED);
    CHECK_EQ(s_imu_emu.mag.writes, 4);

    // And the chip was left reading it by itself: manual mode off, a burst of 8, starting at the first
    // measurement register of the die.
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_MAG_IF_0], BMX160_MAG_RD_BURST_8);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_MAG_IF_1], BMX160_MAG_REG_DATA_X_LSB);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_MAG_CONF], BMX160_MAG_ODR_100HZ);

    _end();
}

static void _testInitWithoutMagnetometer(void)
{
    bmx160Emu_Reset(&s_imu_emu);
    s_imu_emu.mag.absent = TRUE;
    pifImuSensor_Init(&s_imu_sensor);

    // A die that does not answer is not a reason to give the other two sensors up.
    CHECK(pifSen0252_Init(&s_sen0252, PIF_ID_AUTO, &s_port, IMU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK(!pifSen0252_HasMag(&s_sen0252));
    CHECK_EQ(s_imu_sensor._measure, IMU_MEASURE_GYROSCOPE | IMU_MEASURE_ACCELERO);
    CHECK_EQ(s_imu_emu.mag.writes, 0);

    // Nothing is read of it either.
    {
        int16_t mag[AXIS_COUNT];

        CHECK(!pifBmx160_ReadMag(&s_sen0252._bmx160, mag));
        CHECK_EQ(pif_error, E_INVALID_STATE);
    }

    _end();
}

static void _testParam(void)
{
    PifSen0252Param param;

    memset(&param, 0, sizeof(param));
    param.bmx160_acc_odr = BMX160_ACC_ODR_1600HZ;
    param.bmx160_acc_bwp = BMX160_ACC_BWP_OSR4;
    param.bmx160_acc_range = BMX160_ACC_RANGE_8G;
    param.bmx160_gyr_odr = BMX160_GYR_ODR_3200HZ;
    param.bmx160_gyr_bwp = BMX160_GYR_BWP_NORMAL;
    param.bmx160_gyr_range = BMX160_GYR_RANGE_500DPS;
    param.bmx160_mag_odr = BMX160_MAG_ODR_50HZ;

    CHECK(_begin(&param, FALSE));

    CHECK_EQ(s_imu_emu.reg[BMX160_REG_ACC_CONF], BMX160_ACC_ODR_1600HZ | BMX160_ACC_BWP_OSR4);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_ACC_RANGE], BMX160_ACC_RANGE_8G);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_GYR_CONF], BMX160_GYR_ODR_3200HZ | BMX160_GYR_BWP_NORMAL);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_GYR_RANGE], BMX160_GYR_RANGE_500DPS);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_MAG_CONF], BMX160_MAG_ODR_50HZ);

    // The ranges went through the setters, so the gains of the IMU sensor followed them.
    CHECK_NEAR(s_imu_sensor._gyro_gain, 65.6);
    CHECK_NEAR(s_imu_sensor._accel_gain, 4096.0);

    _end();
}

static void _testRead(void)
{
    int16_t gyro[AXIS_COUNT];
    int16_t accel[AXIS_COUNT];
    int16_t mag[AXIS_COUNT];

    CHECK(_begin(NULL, FALSE));

    _setMotion(100, -200, 300, -1000, 2000, 16384);
    bmm150Emu_SetData(&s_imu_emu.mag, 1234, -567, 8900);

    CHECK(pifBmx160_ReadGyro(&s_sen0252._bmx160, gyro));
    CHECK_EQ(gyro[AXIS_X], 100);
    CHECK_EQ(gyro[AXIS_Y], -200);
    CHECK_EQ(gyro[AXIS_Z], 300);

    CHECK(pifBmx160_ReadAccel(&s_sen0252._bmx160, accel));
    CHECK_EQ(accel[AXIS_X], -1000);
    CHECK_EQ(accel[AXIS_Y], 2000);
    CHECK_EQ(accel[AXIS_Z], 16384);

    // The die holds each axis at the top of its register pair, and the driver shifts it back down.
    CHECK(pifBmx160_ReadMag(&s_sen0252._bmx160, mag));
    CHECK_EQ(mag[AXIS_X], 1234);
    CHECK_EQ(mag[AXIS_Y], -567);
    CHECK_EQ(mag[AXIS_Z], 8900);

    _end();
}

static void _testReadAll(void)
{
    int16_t gyro[AXIS_COUNT];
    int16_t accel[AXIS_COUNT];
    int16_t mag[AXIS_COUNT];
    int reads;

    CHECK(_begin(NULL, FALSE));

    _setMotion(1, 2, 3, 4, 5, 6);
    bmm150Emu_SetData(&s_imu_emu.mag, 7, 8, 9);

    // The whole point of the module: nine axes, one transfer.
    reads = s_imu_emu.reads;
    CHECK(pifBmx160_ReadAll(&s_sen0252._bmx160, mag, gyro, accel));
    CHECK_EQ(s_imu_emu.reads - reads, 1);

    CHECK_EQ(mag[AXIS_X], 7);
    CHECK_EQ(mag[AXIS_Y], 8);
    CHECK_EQ(mag[AXIS_Z], 9);
    CHECK_EQ(gyro[AXIS_X], 1);
    CHECK_EQ(gyro[AXIS_Y], 2);
    CHECK_EQ(gyro[AXIS_Z], 3);
    CHECK_EQ(accel[AXIS_X], 4);
    CHECK_EQ(accel[AXIS_Y], 5);
    CHECK_EQ(accel[AXIS_Z], 6);

    // Any of the three may be left out.
    CHECK(pifBmx160_ReadAll(&s_sen0252._bmx160, NULL, gyro, NULL));
    CHECK_EQ(gyro[AXIS_Y], 2);

    _end();
}

static void _testReadThroughTheImuSensor(void)
{
    float gyro[AXIS_COUNT];
    float accel[AXIS_COUNT];
    float mag[AXIS_COUNT];

    CHECK(_begin(NULL, FALSE));

    _setMotion(328, -164, 820, 8192, -4096, 16384);
    bmm150Emu_SetData(&s_imu_emu.mag, 1000, -500, 250);

    // The gyro is calibrated at rest before it is read in dps, and nothing moves here, so the bias is
    // whatever the registers hold and the reading comes out at zero. The raw read is the one with
    // something to check.
    CHECK(pifImuSensor_ReadRawGyro(&s_imu_sensor, gyro));
    CHECK_NEAR(gyro[AXIS_X], 328.0);
    CHECK_NEAR(gyro[AXIS_Y], -164.0);
    CHECK_NEAR(gyro[AXIS_Z], 820.0);

    CHECK(pifImuSensor_ReadAccel(&s_imu_sensor, accel));
    CHECK_NEAR(accel[AXIS_X], 0.5);
    CHECK_NEAR(accel[AXIS_Y], -0.25);
    CHECK_NEAR(accel[AXIS_Z], 1.0);

    CHECK(pifImuSensor_ReadMag(&s_imu_sensor, mag));
    CHECK_NEAR(mag[AXIS_X], 1000.0 / MAG_GAIN);
    CHECK_NEAR(mag[AXIS_Y], -500.0 / MAG_GAIN);
    CHECK_NEAR(mag[AXIS_Z], 250.0 / MAG_GAIN);

    _end();
}

static void _testOneFrameForAllThree(void)
{
    float mag[AXIS_COUNT];

    CHECK(_begin(NULL, FALSE));

    // 5.2 Sensing Axes Orientation of the datasheet draws one set of axes for the package, so the three
    // sensors are registered unturned and the magnetometer is not singled out.
    CHECK_EQ(s_imu_sensor.__gyro_info.align, IMUS_ALIGN_CW0_DEG);
    CHECK_EQ(s_imu_sensor.__accel_info.align, IMUS_ALIGN_CW0_DEG);
    CHECK_EQ(s_imu_sensor.__mag_info.align, IMUS_ALIGN_CW0_DEG);

    // A field along one axis of the die comes out along that same axis of the board, and the other two
    // stay at zero: nothing is swapped and no sign is turned on the way.
    bmm150Emu_SetData(&s_imu_emu.mag, 1000, 0, 0);
    CHECK(pifImuSensor_ReadMag(&s_imu_sensor, mag));
    CHECK_NEAR(mag[AXIS_X], 1000.0 / MAG_GAIN);
    CHECK_NEAR(mag[AXIS_Y], 0.0);
    CHECK_NEAR(mag[AXIS_Z], 0.0);

    bmm150Emu_SetData(&s_imu_emu.mag, 0, 1000, 0);
    CHECK(pifImuSensor_ReadMag(&s_imu_sensor, mag));
    CHECK_NEAR(mag[AXIS_X], 0.0);
    CHECK_NEAR(mag[AXIS_Y], 1000.0 / MAG_GAIN);
    CHECK_NEAR(mag[AXIS_Z], 0.0);

    bmm150Emu_SetData(&s_imu_emu.mag, 0, 0, 1000);
    CHECK(pifImuSensor_ReadMag(&s_imu_sensor, mag));
    CHECK_NEAR(mag[AXIS_X], 0.0);
    CHECK_NEAR(mag[AXIS_Y], 0.0);
    CHECK_NEAR(mag[AXIS_Z], 1000.0 / MAG_GAIN);

    _end();
}

static void _testBarometer(void)
{
    float pressure, temperature;

    CHECK(_begin(NULL, TRUE));

    // Forced mode: one measurement is asked for and read back, which is what the reading task does a step
    // at a time.
    CHECK(pifBmp388_StartMeasurement(&s_sen0252._bmp388));
    CHECK_EQ(s_baro_emu.measurements, 1);
    CHECK(pifBmp388_ReadBarometric(&s_sen0252._bmp388, &pressure, &temperature));
    CHECK_NEAR(temperature, 0.0);
    CHECK_NEAR(pressure, COMP_PRESSURE);

    // The sample was taken, so there is nothing to read until the next measurement is asked for.
    CHECK(!pifBmp388_ReadBarometric(&s_sen0252._bmp388, &pressure, &temperature));

    // Another sample, and the raw values go through the compensation and not past it.
    s_baro_emu.raw_pressure = RAW_PRESSURE + 1024;		// one more Pa
    CHECK(pifBmp388_StartMeasurement(&s_sen0252._bmp388));
    CHECK(pifBmp388_ReadBarometric(&s_sen0252._bmp388, &pressure, &temperature));
    CHECK_NEAR(pressure, COMP_PRESSURE + 0.01);

    _end();
}

static void _testBaroTask(void)
{
    PifSen0252Param param;

    memset(&param, 0, sizeof(param));
    param.bmp388_osr_p = BMP388_OSR_P_X16;
    param.bmp388_osr_t = BMP388_OSR_T_X2;
    param.bmp388_filter = BMP388_FILTER_X7;
    param.bmp388_read_period = 25;
    param.bmp388_evt_read = NULL;		// no task, and the barometer is then read by hand

    CHECK(_begin(&param, TRUE));
    CHECK(s_sen0252._bmp388._p_task == NULL);
    CHECK_EQ(s_imu_emu.reg[BMX160_REG_GYR_RANGE], BMX160_GYR_RANGE_2000DPS);
    CHECK_EQ(s_baro_emu.reg[BMP388_REG_OSR], BMP388_OSR_P_X16 | BMP388_OSR_T_X2);
    CHECK_EQ(s_baro_emu.reg[BMP388_REG_CONFIG], BMP388_FILTER_X7);
    _end();

    // The same with a reading function: a task is added, and the oversampling it was given decides the
    // wait of each measurement. The datasheet puts 16 times on the pressure and twice on the temperature
    // at 234 + 392 + 32000 + 313 + 4000 us, which is 37ms once rounded up.
    param.bmp388_evt_read = _evtBaroRead;
    CHECK(_begin(&param, TRUE));
    CHECK(s_sen0252._bmp388._p_task != NULL);
    CHECK_EQ(s_sen0252._bmp388.__delay, 37);
    _end();
    CHECK(s_sen0252._bmp388._p_task == NULL);
}

static void _testInitGivesUp(void)
{
    int i;

    // However far the setup gets before the bus goes quiet, it has to report the failure and leave nothing
    // of itself on the port.
    for (i = 0; i < 24; i++) {
        bmx160Emu_Reset(&s_imu_emu);
        bmp388Emu_Reset(&s_baro_emu);
        bmp388Emu_SetCalib(&s_baro_emu, c_calib);
        pifImuSensor_Init(&s_imu_sensor);
        s_imu_emu.fail_in = i;

        if (pifSen0252_Init(&s_sen0252, PIF_ID_AUTO, &s_port, IMU_ADDR, BARO_ADDR, NULL, NULL,
                &s_imu_sensor)) {
            // Far enough in that only the magnetometer was still to come, which the setup is allowed to
            // do without.
            _end();
            continue;
        }
        CHECK(s_sen0252._bmx160._p_device == NULL);
        CHECK(s_sen0252._bmp388._p_device == NULL);
        CHECK_EQ(s_imu_sensor._measure, 0);
    }

    // And the same of the barometer: a module whose BMP388 is silent is not a module that cannot fly.
    bmx160Emu_Reset(&s_imu_emu);
    bmp388Emu_Reset(&s_baro_emu);
    pifImuSensor_Init(&s_imu_sensor);
    s_baro_emu.fail_in = 0;
    CHECK(!pifSen0252_Init(&s_sen0252, PIF_ID_AUTO, &s_port, IMU_ADDR, BARO_ADDR, NULL, NULL,
            &s_imu_sensor));
    CHECK(s_sen0252._bmx160._p_device == NULL);

    // Without the barometer the same module comes up.
    bmx160Emu_Reset(&s_imu_emu);
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(pifSen0252_Init(&s_sen0252, PIF_ID_AUTO, &s_port, IMU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    _end();
}

static const struct
{
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { _testInitParams, "init parameters" },
    { _testDetect, "detect" },
    { _testInit, "init" },
    { _testMagSetup, "the magnetometer through MAG_IF" },
    { _testInitWithoutMagnetometer, "init without a magnetometer" },
    { _testParam, "parameters" },
    { _testRead, "read the three sensors" },
    { _testReadAll, "nine axes in one transfer" },
    { _testReadThroughTheImuSensor, "read through the IMU sensor" },
    { _testOneFrameForAllThree, "one frame for all three sensors" },
    { _testBarometer, "the barometer" },
    { _testBaroTask, "the reading task of the barometer" },
    { _testInitGivesUp, "init gives up" },
};

static BOOL _portSetup(void)
{
    // One task for the reading task of the barometer, and one task timer for the timer manager.
    return pifTaskManager_Init(1, 1);
}

// The port starts over before each test, so a test that gave up in the middle leaves nothing of its board
// behind on it.
static BOOL _setUpPort(void)
{
    pifI2cPort_Clear(&s_port);
    if (!pifI2cPort_Init(&s_port, PIF_ID_AUTO, 2)) return FALSE;
    s_port.act_read = _actRead;
    s_port.act_write = _actWrite;
    memset(&s_sen0252, 0, sizeof(s_sen0252));
    return TRUE;
}

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_sen0252: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_sen0252\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        if (!_setUpPort()) {
            printf("pif_sen0252: port failed (%d)\n", pif_error);
            return 1;
        }
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    pifI2cPort_Clear(&s_port);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
