// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_ads1x1x.h
 * @brief ADS1013/1014/1015 (12 bit) and ADS1113/1114/1115 (16 bit) ADC on I2C.
 *
 * Reads a single shot or continuous conversion of a channel, with the gain, the rate and the comparator set
 * through the config register. A conversion can be waited out or timed by a PifTimer and reported through
 * evt_read.
 */
#ifndef PIF_ADS1X1X_H
#define PIF_ADS1X1X_H


#include "communication/pif_i2c.h"
#include "core/pif_timer_manager.h"


#define ADS1X1X_I2C_ADDR(N)		(0x48 + (N))	///< I2C address with the ADDR pin on GND (0), VDD (1), SDA (2) or SCL (3)

/// Conversions no longer than this are waited out with the CPU held instead of through the timer.
/// The timer counts in ticks of its manager, so a wait this short either does not fit in one tick
/// at all or gets rounded up to one, and a tick can be many times the wait itself: at 3300 SPS the
/// conversion takes 303us, which a manager running at 1ms cannot express at all. Holding the CPU
/// for it is both shorter and more accurate than what the rounding would cost.
#ifndef PIF_ADS1X1X_SPIN_LIMIT_US
#define PIF_ADS1X1X_SPIN_LIMIT_US	1000UL
#endif

/// Added to the wait of every single shot conversion for the device to wake up from power-down
/// before it starts converting.
#ifndef PIF_ADS1X1X_WAKEUP_US
#define PIF_ADS1X1X_WAKEUP_US		50UL
#endif


/**
 * @brief Model of the converter.
 */
typedef enum EnPifAds1x1xType
{
	ADS1X1X_TYPE_1115		= 0,	///< 16 bit, 4 channels, PGA and comparator
	ADS1X1X_TYPE_1114		= 1,	///< 16 bit, 1 channel, PGA and comparator
	ADS1X1X_TYPE_1113		= 2,	///< 16 bit, 1 channel
	ADS1X1X_TYPE_1015		= 3,	///< 12 bit, 4 channels, PGA and comparator
	ADS1X1X_TYPE_1014		= 4,	///< 12 bit, 1 channel, PGA and comparator
	ADS1X1X_TYPE_1013		= 5	///< 12 bit, 1 channel
} PifAds1x1xType;

/**
 * @brief Register pointer values.
 */
typedef enum EnPifAds1x1xReg
{
    ADS1X1X_REG_CONVERSION,	///< Result of the last conversion
	ADS1X1X_REG_CONFIG,	///< Configuration
	ADS1X1X_REG_LO_THRESH,	///< Low threshold of the comparator
	ADS1X1X_REG_HI_THRESH	///< High threshold of the comparator
} PifAds1x1xReg;


// Register : Config
/** @name Config register
 *  Fields of the config register, ORed together.
 *  @{
 */

/**
 * @brief Bit 15 (OS): starts a single shot conversion.
 */
typedef enum EnPifAds1x1xSscs
{
    ADS1X1X_SSCS_NO_EFFECT			= 0 << 15,	///< No effect
	ADS1X1X_SSCS_SINGLE				= 1 << 15	///< Starts a conversion
} PifAds1x1xSscs;

/**
 * @brief Bits 14-12 (MUX): input of the conversion, differential or single ended.
 */
typedef enum ENPifAds1x1xMux
{
    ADS1X1X_MUX_DIFF_0_1			= 0 << 12, 	///< default
	ADS1X1X_MUX_DIFF_0_3			= 1 << 12,
	ADS1X1X_MUX_DIFF_1_3			= 2 << 12,
	ADS1X1X_MUX_DIFF_2_3			= 3 << 12,
	ADS1X1X_MUX_SINGLE_0			= 4 << 12,
	ADS1X1X_MUX_SINGLE_1			= 5 << 12,
	ADS1X1X_MUX_SINGLE_2			= 6 << 12,
	ADS1X1X_MUX_SINGLE_3			= 7 << 12
} PifAds1x1xMux;

/**
 * @brief Bits 11-9 (PGA): full scale range.
 */
typedef enum EnPifAds1x1xPGA
{
    ADS1X1X_PGA_FSR_6_144V			= 0 << 9,
	ADS1X1X_PGA_FSR_4_096V			= 1 << 9,
	ADS1X1X_PGA_FSR_2_048V			= 2 << 9,	///< default
	ADS1X1X_PGA_FSR_1_024V			= 3 << 9,
	ADS1X1X_PGA_FSR_0_512V			= 4 << 9,
	ADS1X1X_PGA_FSR_0_256V			= 5 << 9
} PifAds1x1xPGA;

/**
 * @brief Bit 8 (MODE): continuous or single shot.
 */
typedef enum EnPifAds1x1xMode
{
    ADS1X1X_MODE_CONTINUOUS			= 0 << 8,
	ADS1X1X_MODE_SINGLE_SHOT		= 1 << 8
} PifAds1x1xMode;

/**
 * @brief Bits 7-5 (DR): data rate in samples per second, by model width.
 */
typedef enum EnPifAds1x1xDR
{
    /// for 12bit model
    ADS1X1X_DR_12B_0128_SPS			= 0 << 5,
	ADS1X1X_DR_12B_0250_SPS			= 1 << 5,
	ADS1X1X_DR_12B_0490_SPS			= 2 << 5,
	ADS1X1X_DR_12B_0920_SPS			= 3 << 5,
	ADS1X1X_DR_12B_1600_SPS			= 4 << 5,	///< default
	ADS1X1X_DR_12B_2400_SPS			= 5 << 5,
	ADS1X1X_DR_12B_3300_SPS			= 6 << 5,

    /// for 16bit model
	ADS1X1X_DR_16B_0008_SPS			= 0 << 5,
	ADS1X1X_DR_16B_0016_SPS			= 1 << 5,
	ADS1X1X_DR_16B_0032_SPS			= 2 << 5,
	ADS1X1X_DR_16B_0064_SPS			= 3 << 5,
	ADS1X1X_DR_16B_0128_SPS			= 4 << 5,	///< default
	ADS1X1X_DR_16B_0250_SPS			= 5 << 5,
	ADS1X1X_DR_16B_0475_SPS			= 6 << 5,
	ADS1X1X_DR_16B_0860_SPS			= 7 << 5
} PifAds1x1xDR;

/**
 * @brief Bit 4 (COMP_MODE): comparator mode.
 */
typedef enum EnPifAds1x1xCompMode
{
    ADS1X1X_COMP_MODE_TRADITIONAL	= 0 << 4, 	///< default
	ADS1X1X_COMP_MODE_WINDOW		= 1 << 4
} PifAds1x1xCompMode;

/**
 * @brief Bit 3 (COMP_POL): polarity of the ALERT/RDY pin.
 */
typedef enum EnPifAds1x1xCompPol
{
    ADS1X1X_COMP_POL_ACTIVE_L		= 0 << 3, 	///< default
	ADS1X1X_COMP_POL_ACTIVE_H		= 1 << 3
} PifAds1x1xCompPol;

/**
 * @brief Bit 2 (COMP_LAT): latching comparator.
 */
typedef enum EnPifAds1x1xCompLat
{
    ADS1X1X_COMP_LAT_DISABLE		= 0 << 2, 	///< default
	ADS1X1X_COMP_LAT_ENABLE			= 1 << 2
} PifAds1x1xCompLat;

/**
 * @brief Bits 1-0 (COMP_QUE): conversions over a threshold that assert ALERT/RDY, or no comparator.
 */
typedef enum EnPifAds1x1xCompQue
{
    ADS1X1X_COMP_QUE_ONE			= 0,		///< After one conversion
	ADS1X1X_COMP_QUE_TWO			= 1,	///< After two conversions
	ADS1X1X_COMP_QUE_FOUR			= 2,	///< After four conversions
	ADS1X1X_COMP_QUE_DISABLE		= 3		///< Comparator off, ALERT/RDY high impedance
} PifAds1x1xCompQue;
/** @} */

#define ADS1X1X_COMP_QUE_MASK		0x0003	///< Comparator queue and disable (ADS1114 and ADS1115 only)
#define ADS1X1X_COMP_LAT_MASK		0x0004	///< Latching comparator (ADS1114 and ADS1115 only)
#define ADS1X1X_COMP_POL_MASK		0x0008	///< Comparator polarity (ADS1114 and ADS1115 only)
#define ADS1X1X_COMP_MODE_MASK		0x0010	///< Comparator mode (ADS1114 and ADS1115 only)
#define ADS1X1X_DR_MASK				0x00E0	///< Data rate
#define ADS1X1X_MODE_MASK			0x0100	///< Device operating mode
#define ADS1X1X_PGA_MASK			0x0E00	///< Programmable gain amplifier configuration
#define ADS1X1X_MUX_MASK			0x7000	///< Input multiplexer configuration (ADS1115 only)
#define ADS1X1X_OS_SSCS_MASK		0x8000 	///< Operational Status(R) or single-shot conversion start(W) */


struct StPifAds1x1x;
typedef struct StPifAds1x1x PifAds1x1x;

/**
 * @enum EnPifAds1x1xState
 * @brief Whether a single shot conversion is on its way. Watching this is an alternative to the
 *        read event: it leaves ADS1X1X_STATE_CONVERT once the sample has been read into _value.
 */
typedef enum EnPifAds1x1xState
{
	ADS1X1X_STATE_IDLE		= 0,	///< Nothing is being converted
	ADS1X1X_STATE_CONVERT	= 1		///< A conversion is running and its timer has yet to finish
} PifAds1x1xState;

/**
 * @enum EnPifAds1x1xStart
 * @brief What became of a conversion that pifAds1x1x_StartMux() was asked for. A short enough one
 *        is over by the time the call returns, and this is what says which of the two happened.
 */
typedef enum EnPifAds1x1xStart
{
	ADS1X1X_START_FAILURE	= 0,	///< Nothing was started, and pif_error says why
	ADS1X1X_START_TIMED		= 1,	///< On its way: the read event brings the sample later
	ADS1X1X_START_DONE		= 2		///< Already over: _value holds the sample now
} PifAds1x1xStart;

/**
 * @brief Reports a conversion that was timed rather than waited out. A conversion that finished
 *        inside pifAds1x1x_StartMux() is reported by its return value instead, so this is never
 *        called from inside that call and starting the next conversion from here is safe.
 * @param p_owner Pointer to the owner instance.
 * @param result TRUE when the conversion register was read; FALSE when that transfer failed, in
 *        which case value carries the previous sample rather than a new one.
 * @param value The raw sample, also left in _value. Multiply by convert_voltage for volts.
 */
typedef void (*PifEvtAds1x1xRead)(PifAds1x1x* p_owner, BOOL result, int16_t value);


/**
 * @class StPifAds1x1x
 * @brief ADS1x1x converter.
 */
struct StPifAds1x1x
{
	// Public Member Variable
	double convert_voltage;			///< Volts per LSB at the current full scale range

	// Read-only Member Variable
	PifId _id;						///< Instance ID
	PifAds1x1xType _type;			///< Model
	PifDeviceReg *_p_device;		///< I2C device of the converter
    uint16_t _config;				///< Configuration register, never with the OS bit that starts a conversion
	int16_t _value;					///< Sample of the most recent single shot conversion
	PifAds1x1xState _state;			///< Whether a single shot conversion is on its way

	// Private Member Variable
    uint8_t __resolution;
    uint8_t __channels;
    uint8_t __bit_offset;
    uint32_t __conversion_delay;
	PifTimerManager* __p_timer_manager;
	PifTimer* __p_timer;

	// Private Event Function
	PifEvtAds1x1xRead __evt_read;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Adds the converter at addr to the I2C port and reads its configuration.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param type Model of the converter.
 * @param p_port I2C port the converter is on.
 * @param addr Device address on the bus.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_Init(PifAds1x1x *p_owner, PifId id, PifAds1x1xType type, PifI2cPort *p_port, uint8_t addr, PifContext *p_context);

/**
 * @brief Detaches the timer, if any, and removes the device of the converter from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifAds1x1x_Clear(PifAds1x1x* p_owner);

/**
 * @brief Reads the conversion register, the result of the last conversion.
 * @param p_owner Pointer to the owner instance.
 * @return The sample, or 0 when the read failed. Multiply it by convert_voltage for volts.
 */
int16_t pifAds1x1x_Read(PifAds1x1x* p_owner);

/**
 * @brief Reads the result of the last conversion in volts.
 * @param p_owner Pointer to the owner instance.
 * @return The voltage.
 */
double pifAds1x1x_Voltage(PifAds1x1x* p_owner);

/**
 * @brief Gives the instance the timer it needs to convert one channel at a time without holding
 *        the CPU. A single shot conversion takes the inverse of the data rate, up to 125ms at the
 *        slowest of them, and there is nothing to ask the device in the meantime, so the wait is
 *        left to a timer and the result arrives through the callback.
 *        The callback then runs from the timer process of the task manager, which is the same
 *        context a task runs in, so it may read the device, start the next conversion, and do
 *        anything else a task may do.
 *        A conversion of no more than PIF_ADS1X1X_SPIN_LIMIT_US is too short for the timer to
 *        express and is waited out with the CPU held instead. That one is over before
 *        pifAds1x1x_StartMux() returns, so it is reported by the return value and _value rather
 *        than by this callback.
 * @param p_owner Pointer to the owner instance.
 * @param p_timer_manager Timer manager the conversion timer is taken from.
 * @param evt_read Called with the sample once each conversion is over. May be NULL, which leaves
 *        the conversion running with nobody to collect it.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_AttachTimer(PifAds1x1x* p_owner, PifTimerManager* p_timer_manager, PifEvtAds1x1xRead evt_read);

/**
 * @brief Gives the conversion timer back. A conversion that is on its way is abandoned and its
 *        callback never comes.
 * @param p_owner Pointer to the owner instance.
 */
void pifAds1x1x_DetachTimer(PifAds1x1x* p_owner);

/**
 * @brief Points the multiplexer at one input and starts a single shot conversion there.
 *        A conversion longer than PIF_ADS1X1X_SPIN_LIMIT_US is timed: ADS1X1X_START_TIMED comes
 *        back at once and the sample arrives later through the callback given to
 *        pifAds1x1x_AttachTimer().
 *        A shorter one is waited out with the CPU held, because the timer cannot express it. That
 *        one is finished by the time the call returns: ADS1X1X_START_DONE comes back and _value
 *        already holds the sample, with no callback involved. Nothing therefore runs inside this
 *        call that could start another conversion, so a scan may be driven straight from the
 *        return value.
 *        Only one conversion can be on its way at a time, and only in single shot mode: in
 *        continuous mode the device converts on its own and pifAds1x1x_Read() is what reads it.
 * @param p_owner Pointer to the owner instance.
 * @param mux Input multiplexer channel selection.
 * @return ADS1X1X_START_DONE when the sample is already in _value, ADS1X1X_START_TIMED while it
 *         is still coming, ADS1X1X_START_FAILURE when nothing was started.
 */
PifAds1x1xStart pifAds1x1x_StartMux(PifAds1x1x* p_owner, PifAds1x1xMux mux);

/**
 * @brief Writes the whole configuration register and updates convert_voltage and the conversion
 *        time to match it. The value is written as given, so ADS1X1X_SSCS_SINGLE in it starts a
 *        conversion, but _config keeps it without that bit.
 *        This and every other function that changes the configuration fails with
 *        E_INVALID_STATE while a timed conversion is on its way.
 * @param p_owner Pointer to the owner instance.
 * @param config Configuration value to apply.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetConfig(PifAds1x1x* p_owner, uint16_t config);

/**
 * @brief Starts a single shot conversion with the current configuration. Waiting for it and
 *        reading it with pifAds1x1x_Read() is left to the caller.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SingleShotConvert(PifAds1x1x* p_owner);

/**
 * @brief Selects the input of the conversions.
 * @param p_owner Pointer to the owner instance.
 * @param mux Input multiplexer channel selection.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetMux(PifAds1x1x* p_owner, PifAds1x1xMux mux);

/**
 * @brief Sets the full scale range, and with it convert_voltage.
 * @param p_owner Pointer to the owner instance.
 * @param pga Programmable gain amplifier setting.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetGain(PifAds1x1x* p_owner, PifAds1x1xPGA pga);

/**
 * @brief Selects continuous or single shot conversions.
 * @param p_owner Pointer to the owner instance.
 * @param mode One of PifAds1x1xMode.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetMode(PifAds1x1x* p_owner, PifAds1x1xMode mode);

/**
 * @brief Sets the data rate of the conversions.
 * @param p_owner Pointer to the owner instance.
 * @param dr Data rate configuration.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetDataRate(PifAds1x1x* p_owner, PifAds1x1xDR dr);

/**
 * @brief Sets the comparator mode.
 * @param p_owner Pointer to the owner instance.
 * @param comp_mode Comparator operating mode.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetCompMode(PifAds1x1x* p_owner, PifAds1x1xCompMode comp_mode);

/**
 * @brief Sets the active level of the ALERT/RDY pin.
 * @param p_owner Pointer to the owner instance.
 * @param comp_pol Comparator polarity setting.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetCompPol(PifAds1x1x* p_owner, PifAds1x1xCompPol comp_pol);

/**
 * @brief Sets whether the comparator output latches.
 * @param p_owner Pointer to the owner instance.
 * @param comp_lat Comparator latching behavior setting.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetCompLat(PifAds1x1x* p_owner, PifAds1x1xCompLat comp_lat);

/**
 * @brief Sets how many conversions over a threshold assert ALERT/RDY, or turns the comparator off.
 * @param p_owner Pointer to the owner instance.
 * @param comp_que Comparator queue setting.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetCompQue(PifAds1x1x* p_owner, PifAds1x1xCompQue comp_que);

/**
 * @brief Writes the low threshold of the comparator, in sample units.
 * @param p_owner Pointer to the owner instance.
 * @param threshold Threshold value to apply.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetLoThresh(PifAds1x1x* p_owner, int16_t threshold);

/**
 * @brief Reads the low threshold of the comparator, in sample units.
 * @param p_owner Pointer to the owner instance.
 * @return The threshold, or 0 when the read failed.
 */
int16_t pifAds1x1x_GetLoThresh(PifAds1x1x* p_owner);

/**
 * @brief Writes the low threshold of the comparator, in volts.
 * @param p_owner Pointer to the owner instance.
 * @param threshold Threshold value to apply.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetLoThreshVoltage(PifAds1x1x* p_owner, double threshold);

/**
 * @brief Reads the low threshold of the comparator, in volts.
 * @param p_owner Pointer to the owner instance.
 * @return The threshold, or 0 when the read failed.
 */
double pifAds1x1x_GetLoThreshVoltage(PifAds1x1x* p_owner);

/**
 * @brief Writes the high threshold of the comparator, in sample units.
 * @param p_owner Pointer to the owner instance.
 * @param threshold Threshold value to apply.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetHiThresh(PifAds1x1x* p_owner, int16_t threshold);

/**
 * @brief Reads the high threshold of the comparator, in sample units.
 * @param p_owner Pointer to the owner instance.
 * @return The threshold, or 0 when the read failed.
 */
int16_t pifAds1x1x_GetHiThresh(PifAds1x1x* p_owner);

/**
 * @brief Writes the high threshold of the comparator, in volts.
 * @param p_owner Pointer to the owner instance.
 * @param threshold Threshold value to apply.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAds1x1x_SetHiThreshVoltage(PifAds1x1x* p_owner, double threshold);

/**
 * @brief Reads the high threshold of the comparator, in volts.
 * @param p_owner Pointer to the owner instance.
 * @return The threshold, or 0 when the read failed.
 */
double pifAds1x1x_GetHiThreshVoltage(PifAds1x1x* p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_ADS1X1X_H
