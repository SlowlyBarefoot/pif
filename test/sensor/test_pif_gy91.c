// SPDX-License-Identifier: BSD-3-Clause
// PifGy91 against the chips of a GY-91 in memory: the MPU as a register file with an auxiliary bus behind
// it, and the AK8963 on that bus. The board is driven over a fake I2C port and over a fake SPI one, since
// the magnetometer is reached the same way on both: through the auxiliary master of the MPU and never on
// the bus of the host.
//
// Which chip the board was built with is what decides whether there is a magnetometer at all, so the tests
// run the file as an MPU-9250, an MPU-9255 and an MPU-6500 in turn. The BMP280 is left out: it is attached
// by the same two calls as the MPU and has a driver and tests of its own.
#include "gy91_emu.h"

#include "sensor/imu/pif_gy91_i2c.h"
#include "sensor/imu/pif_gy91_spi.h"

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

#define MPU_ADDR		MPU6500_I2C_ADDR(0)

// The sensitivity of the AK8963 at 16 bit in LSb per Gauss: 0.15uT per LSb, 100uT to the Gauss.
#define GAIN_16BIT		(100.0 / 0.15)


static BOOL s_failed;
static uint32_t s_now_us;

static PifI2cPort s_port;
static PifSpiPort s_spi_port;
static Gy91Emu s_emu;
static PifImuSensor s_imu_sensor;
static PifGy91 s_gy91;

static uint32_t s_spi_iaddr;
static int s_spi_calls;
static uint32_t s_spi_hz;		// What the port was last set to


static uint32_t _timer1us(void)
{
    return s_now_us;
}

static PifI2cReturn _actRead(PifI2cDevice *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (p_device->addr != MPU_ADDR) return IR_ERROR;
    return gy91Emu_Read(&s_emu, iaddr, isize, p_data, size);
}

static PifI2cReturn _actWrite(PifI2cDevice *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (p_device->addr != MPU_ADDR) return IR_ERROR;
    return gy91Emu_Write(&s_emu, iaddr, isize, p_data, size);
}

// The MPU on SPI: the address byte with bit 7 saying read, then the data, and the same register file behind
// it. The board gives every chip a chip select of its own, and only the MPU is modelled here.
static void _actSpiSelect(PifSpiDevice *p_device, BOOL select)
{
    (void)p_device;
    if (select) s_spi_calls = 0;
}

static void _actSpiSetup(PifSpiDevice *p_device)
{
    s_spi_hz = p_device->_hz;
}

static BOOL _actSpiTransfer(PifSpiPort *p_port, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    (void)p_port;

    if (!s_spi_calls++) {
        s_spi_iaddr = p_write ? p_write[0] : 0;
        return TRUE;
    }

    if (p_read) {
        return gy91Emu_Read(&s_emu, s_spi_iaddr & ~(uint32_t)MPU6500_SPI_READ_BIT, 1, p_read, size) == IR_COMPLETE;
    }
    return gy91Emu_Write(&s_emu, s_spi_iaddr, 1, (uint8_t *)p_write, size) == IR_COMPLETE;
}

static BOOL _begin(uint8_t who_am_i, PifGy91Param *p_param)
{
    gy91Emu_Reset(&s_emu, who_am_i);
    pifImuSensor_Init(&s_imu_sensor);
    // No barometer: the one of the board has a driver and tests of its own.
    return pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, p_param, &s_imu_sensor);
}

static void _end(void)
{
    pifGy91I2c_Clear(&s_gy91);
}

// What the setup has to have left behind for a sample of the magnetometer to arrive on its own.
static BOOL _magIsPumped(void)
{
    if (!(s_emu.reg[MPU6500_REG_USER_CTRL] & MPU6500_I2C_MST_EN_MASK)) return FALSE;
    if (s_emu.reg[MPU6500_REG_INT_PIN_CFG] & MPU6500_BYPASS_EN_MASK) return FALSE;
    if (s_emu.reg[MPU6500_REG_I2C_SLV0_ADDR] !=
            (MPU6500_I2C_ID_x(AK8963_I2C_ADDR(0)) | MPU6500_I2C_SLVx_RNW(1))) return FALSE;
    if (s_emu.reg[MPU6500_REG_I2C_SLV0_REG] != AK8963_REG_ST1) return FALSE;
    return s_emu.reg[MPU6500_REG_I2C_SLV0_CTRL] ==
            (MPU6500_I2C_SLVx_EN(1) | MPU6500_I2C_SLVx_LENG(GY91_MAG_LENGTH));
}

static void _testInitParams(void)
{
    PifGy91 gy91;

    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    CHECK(!pifGy91I2c_Init(NULL, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifGy91I2c_Init(&gy91, PIF_ID_AUTO, NULL, MPU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifGy91I2c_Init(&gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, NULL, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
}

static void _testDetect(void)
{
    // The three chips the board is sold with.
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU6500);
    CHECK(pifGy91I2c_Detect(&s_port, MPU_ADDR, NULL));
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    CHECK(pifGy91I2c_Detect(&s_port, MPU_ADDR, NULL));
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9255);
    CHECK(pifGy91I2c_Detect(&s_port, MPU_ADDR, NULL));

    // An MPU-6050 at the same address is not one of them.
    gy91Emu_Reset(&s_emu, 0x68);
    CHECK(!pifGy91I2c_Detect(&s_port, MPU_ADDR, NULL));

    // A bus with pull-ups and nothing on it reads as ones.
    gy91Emu_Reset(&s_emu, 0xFF);
    CHECK(!pifGy91I2c_Detect(&s_port, MPU_ADDR, NULL));

    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    s_emu.fail_in = 0;
    CHECK(!pifGy91I2c_Detect(&s_port, MPU_ADDR, NULL));
}

static void _testInitWithMagnetometer(void)
{
    CHECK(_begin(GY91_IMU_MPU9250, NULL));

    CHECK_EQ(s_gy91._who_am_i, GY91_IMU_MPU9250);
    CHECK_EQ(s_gy91._imu, GY91_IMU_MPU9250);
    CHECK(pifGy91_HasMag(&s_gy91));
    CHECK_EQ(s_emu.resets, 1);

    // The magnetometer was set up through the auxiliary master: its own reset, the fuse ROM, and the mode
    // it is left measuring in. None of that is reachable with the bypass on.
    CHECK_EQ(s_emu.mag.resets, 1);
    CHECK_EQ(s_emu.mag.cntl1, AK8963_MODE_CONTINUOUS_2 | AK8963_BIT_16);
    CHECK_NEAR(s_gy91._ak8963.scale[AXIS_X], 1.125f);
    CHECK_NEAR(s_gy91._ak8963.scale[AXIS_Z], 0.75f);

    // And slave 0 was left reading it into the external sensor registers, from ST1 to ST2.
    CHECK(_magIsPumped());

    CHECK(s_imu_sensor._measure & (IMU_MEASURE_GYROSCOPE | IMU_MEASURE_ACCELERO | IMU_MEASURE_MAGNETO));
    CHECK_NEAR(s_imu_sensor._mag_gain, GAIN_16BIT);
    CHECK(s_gy91._id != PIF_ID_AUTO);
    _end();

    // An MPU-9255 is the same board with another number on the chip.
    CHECK(_begin(GY91_IMU_MPU9255, NULL));
    CHECK_EQ(s_gy91._imu, GY91_IMU_MPU9255);
    CHECK(pifGy91_HasMag(&s_gy91));
    CHECK_EQ(s_emu.mag.resets, 1);
    CHECK(_magIsPumped());
    _end();

    // The devices are off the port, so another board fits in their place.
    CHECK(_begin(GY91_IMU_MPU9250, NULL));
    _end();
}

static void _testInitWithoutMagnetometer(void)
{
    // An MPU-6500 has nothing on its auxiliary bus, and the setup leaves it alone.
    CHECK(_begin(GY91_IMU_MPU6500, NULL));
    CHECK_EQ(s_gy91._imu, GY91_IMU_MPU6500);
    CHECK(!pifGy91_HasMag(&s_gy91));
    CHECK_EQ(s_emu.mag.resets, 0);
    CHECK_EQ(s_emu.mag.transfers, 0);
    CHECK(!(s_imu_sensor._measure & IMU_MEASURE_MAGNETO));
    CHECK(s_imu_sensor._measure & IMU_MEASURE_GYROSCOPE);
    CHECK(!(s_emu.reg[MPU6500_REG_I2C_SLV0_CTRL] & MPU6500_I2C_SLVx_EN_MASK));

    // There is nothing to read, and the board says so rather than giving zeros.
    {
        int16_t mag[AXIS_COUNT];

        CHECK(!pifGy91_ReadMag(&s_gy91, mag));
    }
    _end();
}

static void _testImuChoice(void)
{
    PifGy91Param param;

    // A chip the driver does not know is not driven on a guess.
    gy91Emu_Reset(&s_emu, 0x68);
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(!pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_WRONG_DATA);

    // Named in the parameters, it is driven as that chip whatever WHO_AM_I says: a clone that answers
    // with something of its own still has the magnetometer of the board behind it.
    memset(&param, 0, sizeof(param));
    param.imu = GY91_IMU_MPU9250;
    gy91Emu_Reset(&s_emu, 0x68);
    s_emu.mag_absent = FALSE;
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, &param, &s_imu_sensor));
    CHECK_EQ(s_gy91._who_am_i, 0x68);
    CHECK_EQ(s_gy91._imu, GY91_IMU_MPU9250);
    CHECK(_magIsPumped());
    _end();

    // The other way round: an MPU-9250 on the board, driven as the MPU-6500 the parameters name, has no
    // magnetometer as far as anything above is concerned.
    memset(&param, 0, sizeof(param));
    param.imu = GY91_IMU_MPU6500;
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, &param, &s_imu_sensor));
    CHECK(!pifGy91_HasMag(&s_gy91));
    CHECK_EQ(s_emu.mag.resets, 0);
    CHECK(!(s_imu_sensor._measure & IMU_MEASURE_MAGNETO));
    _end();
}

static void _testParam(void)
{
    PifGy91Param param;

    memset(&param, 0, sizeof(param));
    param.mpu6500_smplrt_div = 9;
    param.mpu6500_dlpf_cfg = MPU6500_DLPF_CFG_41HZ;
    param.mpu6500_gyro_fs_sel = MPU6500_GYRO_FS_SEL_1000DPS;
    param.mpu6500_accel_fs_sel = MPU6500_ACCEL_FS_SEL_8G;
    param.mpu6500_i2c_mst_clk = MPU6500_I2C_MST_CLK_400KHZ;
    param.ak8963_mode = AK8963_MODE_CONTINUOUS_1;
    param.ak8963_output_bit = AK8963_BIT_14;

    CHECK(_begin(GY91_IMU_MPU9250, &param));

    CHECK_EQ(s_emu.reg[MPU6500_REG_SMPLRT_DIV], 9);
    CHECK_EQ(s_emu.reg[MPU6500_REG_CONFIG] & MPU6500_DLPF_CFG_MASK, MPU6500_DLPF_CFG_41HZ);
    CHECK_EQ(s_emu.reg[MPU6500_REG_GYRO_CONFIG] & MPU6500_GYRO_FS_SEL_MASK, MPU6500_GYRO_FS_SEL_1000DPS);
    CHECK_EQ(s_emu.reg[MPU6500_REG_ACCEL_CONFIG] & MPU6500_ACCEL_FS_SEL_MASK, MPU6500_ACCEL_FS_SEL_8G);
    CHECK_EQ(s_emu.reg[MPU6500_REG_I2C_MST_CTRL] & MPU6500_I2C_MST_CLK_MASK, MPU6500_I2C_MST_CLK_400KHZ);

    // The ranges reached the IMU sensor as its gains.
    CHECK_NEAR(s_imu_sensor._gyro_gain, 131.0 / 4);
    CHECK_NEAR(s_imu_sensor._accel_gain, 16384 / 4);

    // The magnetometer took the mode the parameters asked for, and the gain of the IMU sensor followed the
    // resolution.
    CHECK_EQ(s_emu.mag.cntl1, AK8963_MODE_CONTINUOUS_1 | AK8963_BIT_14);
    CHECK_NEAR(s_imu_sensor._mag_gain, 100.0 / 0.6);
    _end();
}

static void _testReadMag(void)
{
    int16_t mag[AXIS_COUNT];
    int axis;

    CHECK(_begin(GY91_IMU_MPU9250, NULL));
    for (axis = 0; axis < AXIS_COUNT; axis++) s_gy91._ak8963.scale[axis] = 1.0f;

    s_emu.mag.field[AXIS_X] = -1600;
    s_emu.mag.field[AXIS_Y] = 2345;
    s_emu.mag.field[AXIS_Z] = -456;
    // The measurement waiting in the device is the one before these, so one reading passes first.
    CHECK(pifGy91_ReadMag(&s_gy91, mag));
    CHECK(pifGy91_ReadMag(&s_gy91, mag));
    CHECK_EQ(mag[AXIS_X], -1600);
    CHECK_EQ(mag[AXIS_Y], 2345);
    CHECK_EQ(mag[AXIS_Z], -456);

    // The deviation of the axes multiplies what comes out, as it does on the device itself.
    s_gy91._ak8963.scale[AXIS_X] = 1.125f;
    s_gy91._ak8963.scale[AXIS_Z] = 0.75f;
    CHECK(pifGy91_ReadMag(&s_gy91, mag));
    CHECK_EQ(mag[AXIS_X], -1800);
    CHECK_EQ(mag[AXIS_Y], 2345);
    CHECK_EQ(mag[AXIS_Z], -342);
    for (axis = 0; axis < AXIS_COUNT; axis++) s_gy91._ak8963.scale[axis] = 1.0f;

    // Nothing is read while the device has no new measurement to give.
    s_emu.mag.ready = FALSE;
    CHECK(!pifGy91_ReadMag(&s_gy91, mag));

    // A field past the range of the device is reported in ST2, and there is no measurement in it.
    s_emu.mag.ready = TRUE;
    s_emu.mag.overflow = TRUE;
    CHECK(!pifGy91_ReadMag(&s_gy91, mag));
    CHECK_EQ(pif_error, E_WRONG_DATA);
    s_emu.mag.overflow = FALSE;

    s_emu.fail_in = 0;
    CHECK(!pifGy91_ReadMag(&s_gy91, mag));
    _end();
}

static void _testReadMagThroughTheImuSensor(void)
{
    int16_t raw[AXIS_COUNT];
    float mag[AXIS_COUNT];
    int axis;

    CHECK(_begin(GY91_IMU_MPU9250, NULL));
    for (axis = 0; axis < AXIS_COUNT; axis++) s_gy91._ak8963.scale[axis] = 1.0f;

    s_emu.mag.field[AXIS_X] = 2000;
    s_emu.mag.field[AXIS_Y] = -4000;
    s_emu.mag.field[AXIS_Z] = 0;
    CHECK(pifGy91_ReadMag(&s_gy91, raw));

    // The board registered itself as the magnetometer of the IMU sensor in place of the AK8963 driver,
    // which turns the raw values into Gauss with the gain of the resolution.
    CHECK(pifImuSensor_ReadMag(&s_imu_sensor, mag));
    CHECK_NEAR(mag[AXIS_X], 3.0f);
    CHECK_NEAR(mag[AXIS_Y], -6.0f);
    CHECK_NEAR(mag[AXIS_Z], 0.0f);
    _end();
}

static void _testInitGivesUp(void)
{
    int transfers;

    // A board that does not answer at all is not set up.
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    pifImuSensor_Init(&s_imu_sensor);
    s_emu.fail_in = 0;
    CHECK(!pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK(!(s_imu_sensor._measure & IMU_MEASURE_MAGNETO));

    // One that stops at the very last transfer of the setup, which is checked like all the others.
    CHECK(_begin(GY91_IMU_MPU9250, NULL));
    transfers = s_emu.transfers;
    _end();
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    pifImuSensor_Init(&s_imu_sensor);
    s_emu.fail_in = transfers - 1;
    CHECK(!pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK(!(s_imu_sensor._measure & IMU_MEASURE_MAGNETO));

    // A magnetometer that is not there, on a chip that says it has one: the auxiliary master answers with
    // a nack and the setup stops rather than reporting a magnetometer that gives nothing.
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    s_emu.mag_absent = TRUE;
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(!pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &s_port, MPU_ADDR, 0, NULL, NULL, &s_imu_sensor));
    CHECK_EQ(pif_error, E_RECEIVE_NACK);
    CHECK(!(s_imu_sensor._measure & IMU_MEASURE_MAGNETO));
}

static void _testSpi(void)
{
    int16_t mag[AXIS_COUNT];
    int axis;

    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    CHECK(pifGy91Spi_Detect(&s_spi_port, NULL));

    gy91Emu_Reset(&s_emu, 0x68);
    CHECK(!pifGy91Spi_Detect(&s_spi_port, NULL));

    // The same board over SPI, and no barometer with it. The magnetometer is behind the auxiliary master
    // either way, so it is set up and read exactly as on I2C.
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU9250);
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(pifGy91Spi_Init(&s_gy91, PIF_ID_AUTO, &s_spi_port, NULL, NULL, NULL, &s_imu_sensor));
    CHECK_EQ(s_gy91._imu, GY91_IMU_MPU9250);
    CHECK(pifGy91_HasMag(&s_gy91));
    CHECK_EQ(s_emu.mag.resets, 1);
    CHECK_EQ(s_emu.mag.cntl1, AK8963_MODE_CONTINUOUS_2 | AK8963_BIT_16);
    CHECK(_magIsPumped());
    CHECK(s_imu_sensor._measure & IMU_MEASURE_MAGNETO);

    // The I2C interface of the MPU is off, as the datasheet asks of a host on SPI, and the bypass with it:
    // the auxiliary master is the only way to the magnetometer there.
    CHECK(s_emu.reg[MPU6500_REG_USER_CTRL] & MPU6500_I2C_IF_DIS_MASK);
    CHECK(s_emu.reg[MPU6500_REG_USER_CTRL] & MPU6500_I2C_MST_EN_MASK);

    // The configuration registers were written at the slow clock the chip wants for them.
    CHECK_EQ(s_spi_hz, PIF_GY91_SPI_INIT_HZ);

    for (axis = 0; axis < AXIS_COUNT; axis++) s_gy91._ak8963.scale[axis] = 1.0f;
    s_emu.mag.field[AXIS_X] = 111;
    s_emu.mag.field[AXIS_Y] = -222;
    s_emu.mag.field[AXIS_Z] = 333;
    CHECK(pifGy91_ReadMag(&s_gy91, mag));
    CHECK(pifGy91_ReadMag(&s_gy91, mag));
    CHECK_EQ(mag[AXIS_X], 111);
    CHECK_EQ(mag[AXIS_Y], -222);
    CHECK_EQ(mag[AXIS_Z], 333);

    // And the sample came in at the fast one, which the setup left the device at.
    CHECK_EQ(s_spi_hz, PIF_GY91_SPI_HZ);

    CHECK(pifGy91Spi_Clear(&s_gy91));

    // An MPU-6500 on the same port: no magnetometer, and nothing was asked of the auxiliary bus.
    gy91Emu_Reset(&s_emu, GY91_IMU_MPU6500);
    pifImuSensor_Init(&s_imu_sensor);
    CHECK(pifGy91Spi_Init(&s_gy91, PIF_ID_AUTO, &s_spi_port, NULL, NULL, NULL, &s_imu_sensor));
    CHECK(!pifGy91_HasMag(&s_gy91));
    CHECK_EQ(s_emu.mag.transfers, 0);
    CHECK(pifGy91Spi_Clear(&s_gy91));
}

static const struct
{
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { _testInitParams, "init parameters" },
    { _testDetect, "detect" },
    { _testInitWithMagnetometer, "init with a magnetometer" },
    { _testInitWithoutMagnetometer, "init without a magnetometer" },
    { _testImuChoice, "the chip the board was built with" },
    { _testParam, "parameters" },
    { _testReadMag, "read the magnetometer" },
    { _testReadMagThroughTheImuSensor, "read through the IMU sensor" },
    { _testInitGivesUp, "init gives up" },
    { _testSpi, "the same board on SPI" },
};

static BOOL _portSetup(void)
{
    return TRUE;
}

// Both ports start over before each test, so a test that gave up in the middle leaves nothing of its board
// behind on one of them. Which port the board was on is the test's own business that way.
static BOOL _setUpPorts(void)
{
    pifI2cPort_Clear(&s_port);
    pifSpiPort_Clear(&s_spi_port);
    if (!pifI2cPort_Init(&s_port, PIF_ID_AUTO, 2)) return FALSE;
    if (!pifSpiPort_Init(&s_spi_port, PIF_ID_AUTO, 2)) return FALSE;
    s_port.act_read = _actRead;
    s_port.act_write = _actWrite;
    s_spi_port.act_select = _actSpiSelect;
    s_spi_port.act_setup = _actSpiSetup;
    s_spi_port.act_transfer = _actSpiTransfer;
    memset(&s_gy91, 0, sizeof(s_gy91));
    return TRUE;
}

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_gy91: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_gy91\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        if (!_setUpPorts()) {
            printf("pif_gy91: port failed (%d)\n", pif_error);
            return 1;
        }
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    pifI2cPort_Clear(&s_port);
    pifSpiPort_Clear(&s_spi_port);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
