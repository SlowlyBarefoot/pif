// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_conf_temp.h
 * @brief Template of pif_conf.h, the build options of PIF.
 *
 * Copy it to pif_conf.h on the include path and enable the options the target needs. Every option is commented
 * out at its default.
 *
 * A module is built with its least features. The PIF_USE_ options, and PIF_COLLECT_SIGNAL with its module
 * selections, each put one feature in for a target that needs it.
 */
#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))

// Puts %f in pif_PrintFormat(), and with it pifLog_Printf(), along with the double arithmetic it needs. Without it
// %f takes its argument and writes nothing.
//#define PIF_USE_PRINTF_FLOAT

// pifCrc8(), pifCrc8_Update() and pifCrc8_Add() with PIF_CRC8_POLY_SMBUS from a table of 256 bytes instead of bit
// by bit: the same CRC, about ten times as fast. Other polynomials stay bit by bit. For a slow MCU, or where it
// runs often or with the interrupts masked, as pifTrace does for every frame.
//#define PIF_USE_CRC8_SMBUS_TABLE

// The same with PIF_CRC8_POLY_DVB_S2, for the CRC of every frame of CRSF and of every byte MSPv2 receives.
//#define PIF_USE_CRC8_DVB_S2_TABLE


// -------- Multicore ----------------------------

// The five a port owes pif to run a scheduler on every core (docs/specs/pif-multicore.md 4.1). Leave the
// whole block out and the target stays single core at no cost: PIF_CORE_ID() folds to 0, the index into
// pif_core[] folds away with it, and the barrier and the padding disappear.
//
// They are meant to be set together. Define PIF_CORE_COUNT and leave PIF_CORE_ID(), PIF_MEM_BARRIER() or
// PIF_SHARED out and the build stops, which is what should happen. PIF_CACHE_LINE is the one that does
// not: a name no one defined counts as 0 in an #if, so a line forgotten there means no padding and false
// sharing that nothing reports.

//#define PIF_CORE_COUNT					1		// Cores that run a scheduler of their own
//#define PIF_CORE_ID()						0		// This core's number, 0 to PIF_CORE_COUNT - 1
//#define PIF_MEM_BARRIER()							// Between publishing a record and reading it
//#define PIF_SHARED								// Section of what crosses the boundary
//#define PIF_CACHE_LINE					0		// Bytes of a cache line, 0 where there is no cache

// How long pif_Exit() waits for the other cores to leave their loops (5.3). Past it pif_error is E_TIMEOUT
// and the teardown goes on anyway: by then that core has already failed, and waiting longer would take the
// whole system with it. Raise it for a board whose tasks hold on longer than this.
//#define PIF_CORE_STOP_TIMEOUT_US			100000UL

// How often pifTaskManager_Loop() refreshes this core's handshake slot (5.2). The slot is the core's sign
// of life and the reading pif_CoreCheck() compares rates with, so pif keeps it fresh itself and neither the
// port nor the application needs a task for it. Raise it on a core whose loop is tight and whose shared
// memory is uncached, lower it for a sharper sign of life.
//#define PIF_CORE_HEARTBEAT_US				1000UL

// Reads pif_GetDateTime() gives the time base before it gives up (3.3). The core that owns the base writes
// it once a millisecond, so one retry is already generous; raise it only where long interrupts hold a
// reader off.
//#define PIF_TIME_READ_TRIES				8

// Examples. Model A is one image on identical cores, each asking at run time which of them it is; model B
// is an image per core, where the number is a compile time constant (2.2).
//
// RP2350 (Raspberry Pi Pico 2), two Cortex-M33, model A. No data cache, so there is nothing to place and
// nothing to pad. 0xd0000000 is CPUID of the SIO block, the one register the two cores read differently.
//
//		#define PIF_CORE_COUNT		2
//		#define PIF_CORE_ID()		(*(volatile unsigned int *)0xd0000000u)
//		#define PIF_MEM_BARRIER()	__asm volatile ("dmb 0xF" ::: "memory")
//		#define PIF_SHARED
//		#define PIF_CACHE_LINE		0
//
// ESP32-S3, two Xtensa LX7, model A. Both cores reach internal SRAM directly and the cache is for flash
// and PSRAM, so PIF_SHARED stays empty as long as what they share is in internal RAM. A ring put in PSRAM
// is another matter and needs a section of its own.
//
//		#define PIF_CORE_COUNT		2
//		#define PIF_CORE_ID()		xPortGetCoreID()
//		#define PIF_MEM_BARRIER()	__atomic_thread_fence(__ATOMIC_SEQ_CST)
//		#define PIF_SHARED
//		#define PIF_CACHE_LINE		0
//
// STM32H755, Cortex-M7 and Cortex-M4, model B. Build each image with its own number, -DPIF_CORE_SELF=0 and
// -DPIF_CORE_SELF=1. The M7 has a data cache and the M4 has none, so what they share has to sit in memory
// the MPU marks uncached, SRAM4 of domain D3 for instance, and keep a cache line to itself. Getting that
// wrong does not fail: it reads stale. Both images must agree on PIF_CORE_COUNT and on anything that
// changes a layout crossing the boundary, which pif_CoreCheck() tests at startup.
//
//		#define PIF_CORE_COUNT		2
//		#define PIF_CORE_ID()		PIF_CORE_SELF
//		#define PIF_MEM_BARRIER()	__DMB()
//		#define PIF_SHARED			__attribute__((section(".shared_ram")))
//		#define PIF_CACHE_LINE		32
//
// A desktop build, for trying the partitioning before there is hardware (10.1). The number belongs to the
// thread and not to the CPU: read it from the CPU and the OS moving a thread would hand it another core's
// scheduler in the middle of a loop. Pin the threads and keep the number in a thread local.
//
//		#define PIF_CORE_COUNT		2
//		#define PIF_CORE_ID()		hostCoreId()	// a _Thread_local, set as each thread starts
//		#define PIF_MEM_BARRIER()	__atomic_thread_fence(__ATOMIC_SEQ_CST)
//		#define PIF_SHARED
//		#define PIF_CACHE_LINE		64				// x86-64; false sharing costs more here than on an MCU


// -------- pifAdc -------------------------------

//#define PIF_ADC_MAX_CHANNELS				8


// -------- pifAds1x1x ---------------------------

// Conversions no longer than this (us) are waited out with the CPU held instead of through the timer.
//#define PIF_ADS1X1X_SPIN_LIMIT_US			1000UL

// Time (us) added to the wait of every single shot conversion for the device to wake up from power-down.
//#define PIF_ADS1X1X_WAKEUP_US				50UL


// -------- pifBasic -----------------------------

//#define PIF_BASIC_LINE_SIZE				80		// The max size of a line in a program
//#define PIF_BASIC_SYMBOL					16		// Maximum number of characters in the symbol
//#define PIF_BASIC_PROGRAM					2048	// Program size
//#define PIF_BASIC_STACK					64		// Stack size
//#define PIF_BASIC_STRING					1024	// String table size
//#define PIF_BASIC_VARIABLE				128		// Variable count
//#define PIF_BASIC_LOCAL					8		// Local count
//#define PIF_BASIC_EXEC_SIZE				4		// Maximum number of EXEC command parameters
//#define PIF_BASIC_OPCODE					32		// Count of opcodes processed at one time


// -------- pifBattery ---------------------------

//#define PIF_BATTERY_MAX_CELLS				12


// -------- pifBst -------------------------------

// Key width in bits: 8, 16 or 32.
//#define PIF_BST_KEY						32


// -------- pifCan -------------------------------

// Largest data of a frame: 64 for CAN FD, or 8 when only Classic CAN is used, which saves memory in every
// frame queue and stream.
//#define PIF_CAN_MAX_DATA_SIZE				64


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL

// With PIF_COLLECT_SIGNAL the modules selected below record their signals: a module's macro puts its
// channels, its Put calls and its SetCsFlag/ResetCsFlag in the build.
//#define PIF_COLLECT_SIGNAL_BUZZER
//#define PIF_COLLECT_SIGNAL_CAN
//#define PIF_COLLECT_SIGNAL_DSHOT
//#define PIF_COLLECT_SIGNAL_QUAD_ENCODER
//#define PIF_COLLECT_SIGNAL_GPIO
//#define PIF_COLLECT_SIGNAL_HC_SR04
//#define PIF_COLLECT_SIGNAL_I2C
//#define PIF_COLLECT_SIGNAL_KEYPAD
//#define PIF_COLLECT_SIGNAL_MAX31855
//#define PIF_COLLECT_SIGNAL_MODBUS_ASCII_MASTER
//#define PIF_COLLECT_SIGNAL_MODBUS_RTU_MASTER
//#define PIF_COLLECT_SIGNAL_PID_CONTROL
//#define PIF_COLLECT_SIGNAL_PMW3901
//#define PIF_COLLECT_SIGNAL_PULSE
//#define PIF_COLLECT_SIGNAL_SENSOR_SWITCH
//#define PIF_COLLECT_SIGNAL_SENSOR_THRESHOLD
//#define PIF_COLLECT_SIGNAL_SEQUENCE
//#define PIF_COLLECT_SIGNAL_SERVO
//#define PIF_COLLECT_SIGNAL_SOLENOID
//#define PIF_COLLECT_SIGNAL_SOUND_LEVEL
//#define PIF_COLLECT_SIGNAL_SOUND_TONE
//#define PIF_COLLECT_SIGNAL_SPI
//#define PIF_COLLECT_SIGNAL_UART
//#define PIF_COLLECT_SIGNAL_VL53L1X
//#define PIF_COLLECT_SIGNAL_VS1838B

// Characters of text a transfer task pass hands to pifLog at most, beyond the line it is on.
//#define PIF_COLLECT_SIGNAL_TEXT_SIZE		96

// Bytes every channel keeps for its name, the terminating NUL included. A longer name is refused.
// pifSolenoid needs 7 for its names up to "SNA254".
//#define PIF_COLLECT_SIGNAL_NAME_SIZE		8

// Leaves the VCD output out (CSM_LOG, CSM_BUFFER and their functions), when every capture goes to a backend
// attached with pifCollectSignal_AttachBackend(). It saves the formatting code and what it links in.
//#define PIF_COLLECT_SIGNAL_NO_VCD

// With more than one core, the core that drains the per-core buffers and writes the dump out (7.1). The
// counterpart of PIF_LOG_CORE: any core may put a change in and each puts it in a buffer of its own, and
// this one takes them out. pifCollectSignal_InitHeap() and pifCollectSignal_InitStatic() make the transfer
// task, so they belong to this core and answer E_WRONG_CORE anywhere else. Every image has to name the
// same one. It may differ from PIF_LOG_CORE only when a backend takes the captures; without one the dump
// leaves through the log and pifCollectSignal_Start() refuses the pair.
//#define PIF_COLLECT_SIGNAL_CORE			0

// Tags: values the application gives with a change (pifCollectSignal_SetTagSet(), pifCollectSignal_PutTagged()),
// passed to a backend that writes them, the trace or the recorder of PIF Pro, whose monitor/pif_tag.h defines the
// sets and PIF_TAG_MAX. The VCD output keeps the values only.
//#define PIF_USE_TAG


// -------- pifComm ------------------------------

// Puts in evt_tap and p_tap_context of PifUart and PifCan: every byte or frame they receive or hand to the
// hardware goes to the tap too, a packet capture for example. Without it the modules have no tap at all.
//#define PIF_USE_COMM_TAP


// -------- pifDshot -----------------------------

//#define PIF_DSHOT_MAX_MOTORS				8
//#define PIF_DSHOT_COMMAND_QUEUE_SIZE		3


// -------- pifDynNotch --------------------------

// Samples in the analysis window. The frequency resolution is the analysis rate divided by this.
//#define PIF_DYN_NOTCH_SDFT_SIZE			72
//#define PIF_DYN_NOTCH_MAX_NOTCHES			7
//#define PIF_DYN_NOTCH_MAX_BATCHES			8


// -------- pifQuadEncoder -----------------------

// Quarter steps whose times are kept per PifQuadEncoder for the speed, a power of two of at least 2. The speed
// averages over whole encoder cycles (4 quarter steps) once 5 are kept. Each one takes 4 bytes.
//#define PIF_QUAD_ENCODER_DATA_SIZE		8


// -------- pifFatfs -----------------------------

// Builds pif_fatfs, which needs FatFs (ff.c in the build, ff.h, diskio.h and an ffconf.h of yours on the
// include path). It answers disk_read(), disk_write() and the rest with the pifSd_ functions.
//#define PIF_USE_FATFS

// Cards pifFatfs_AttachSd() takes, one per volume of FatFs. It has to be at least what the ffconf.h of the
// build says: _VOLUMES on FatFs R0.12 and before, FF_VOLUMES after it.
//#define PIF_FATFS_VOLUMES					1

// Leaves get_fattime(), or ff_convert() and ff_wtoupper(), to the application. Without them pif_fatfs gives
// the clock of pif as the file date, and converts the ASCII range of a long name.
//#define PIF_FATFS_NO_FATTIME
//#define PIF_FATFS_NO_CONVERT


// -------- pifFlash -----------------------------

// Largest program unit (flash word) a PifFlash accepts: 4 on STM32F4, 8 on G4, 32 on H743.
//#define PIF_FLASH_MAX_PROGRAM_SIZE		32


// -------- pifGpio ------------------------------

// State width in bits and maximum pin count of one PifGpio: 8, 16 or 32.
//#define PIF_GPIO_WIDTH					8


// -------- pifGps -------------------------------

// Longest field of an NMEA sentence. A field is kept up to three characters short of this, which
// leaves room for the separator and the terminator that evt_frame hands over.
//#define PIF_GPS_NMEA_VALUE_SIZE			64
//#define PIF_GPS_NMEA_TEXT_SIZE			64

// Most satellites kept in the satellite view, which the NMEA GSV sentences and UBX NAV-SVINFO
// both fill.
//#define PIF_GPS_SV_MAXSATS				16


// -------- pifGpsUblox --------------------------

//#define PIF_GPS_UBLOX_TX_SIZE				64

// Payload bytes a received UBX packet may carry. NAV-SVINFO with 32 channels sets the size unless
// this asks for more. Raise it to read NAV-SAT from a receiver tracking many satellites.
//#define PIF_GPS_UBLOX_RX_PAYLOAD_SIZE		1


// -------- pifGraphics --------------------------

// Bits of a PifColor, which the graphic displays are drawn with: 16 (RGB565) or 32 (XRGB8888). A monochrome
// panel takes 0 for a pixel off and anything else for one on, whatever this is.
#define PIF_COLOR_DEPTH 					16	///< Color depth of the graphic displays: 16 (RGB565) or 32 (XRGB8888)

// Size of the buffer pifGraphics_Printf() formats into, with the terminating null.
//#define PIF_GRAPHICS_PRINTF_SIZE			32

// Leaves pif_font_5x8 out of the build, which saves its 475 bytes of glyphs for an application that draws with
// a font of its own. pifGraphics_SetFont() then has to run before the text functions, which draw nothing until
// it has.
//#define PIF_GRAPHICS_NO_DEFAULT_FONT


// -------- pifGy86 ------------------------------

// How long pifGy86_Init() leaves the auxiliary bus of the MPU-6050 after tying it to the host bus before it
// looks for the magnetometer on it. 0 for a platform where the magnetometer answers at once.
//#define PIF_GY86_BYPASS_DELAY_MS			10


// -------- pifHcSr04 ----------------------------

// How long (us) a measurement may wait for each edge of its echo before it is triggered again.
// The echo lasts at most about 38ms, which is what the sensor gives when nothing is in range.
//#define PIF_HC_SR04_ECHO_TIMEOUT_US		60000UL


// -------- pifHmc5883 ---------------------------

// How long one measurement of the self test in pifHmc5883_Init() is given to report itself ready before the
// calibration of the axes gives up. A single measurement takes 6ms.
//#define PIF_HMC5883_MEASURE_TIMEOUT_MS	50


// -------- pifJoystick --------------------------

//#define PIF_JOYSTICK_CONTROL_PERIOD		20
//#define PIF_JOYSTICK_RANGE				1000

// Position an axis has to reach for the direction to point that way, and to fall below to let go of it.
//#define PIF_JOYSTICK_DIRECTION_ON		    500
//#define PIF_JOYSTICK_DIRECTION_OFF		300

// Puts in pifJoystick_AttachKeyHook() and pifJoystick_SetRepeatTime(): the stick read as a source of keys,
// where each way becomes a character of a keymap and a held way repeats on the task that samples the
// stick. It is what drives a menu from a thumbstick, and a product that reads the stick as an axis or a
// direction wants none of it. 11 bytes of every PifJoystick as well as the code.
//#define PIF_USE_JOYSTICK_KEY_HOOK

// Times a held way repeats at, where PIF_USE_JOYSTICK_KEY_HOOK is in: the first repeat after the delay,
// the rest a period apart. pifJoystick_SetRepeatTime() changes them per instance.
//#define PIF_JOYSTICK_DEFAULT_REPEAT_DELAY	    500
//#define PIF_JOYSTICK_DEFAULT_REPEAT_PERIOD	150


// -------- pifKeypad ----------------------------

//#define PIF_KEYPAD_DEFAULT_HOLD_TIME		100
//#define PIF_KEYPAD_DEFAULT_RELEASE_TIME	20
//#define PIF_KEYPAD_DEFAULT_LONG_TIME		1000
//#define PIF_KEYPAD_DEFAULT_DOUBLE_TIME	300
//#define PIF_KEYPAD_DEFAULT_REPEAT_DELAY	500
//#define PIF_KEYPAD_DEFAULT_REPEAT_PERIOD	100


// -------- pifLittlefs --------------------------

// Builds pif_littlefs, which needs littlefs (lfs.c, lfs_util.c and lfs.h) in the build. pifLittlefs_Init()
// puts a file system on whatever medium the client gives it three functions for: an SPI NOR flash of
// pif_nor_flash, the flash of the MCU, an FRAM, an SD card.
//#define PIF_USE_LITTLEFS


// -------- pifLog -------------------------------

//#define PIF_NO_LOG
//#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80

// With more than one core, the core that holds the log device. The other cores format their line, put it
// in a ring and return, and this one prints them in the order their time stamps give (7.2). Which core it
// is belongs to the board: only the person who wired the UART knows where it is easiest to drive. Every
// image has to name the same one.
//#define PIF_LOG_CORE						0

// Bytes each of the other cores keeps its lines in until the log core takes them (7.2). Size it from the
// worst burst times the period the log core runs at; pifLog_RemotePeak() says how close it came and
// pifLog_RemoteLost() how often it was not enough.
//#define PIF_LOG_CORE_RING_SIZE			512


// -------- pifMenuControl -----------------------

// Puts in PIF_MENU_CONTROL_F_LIST and MCW_ROW, with pifMenuControl_SetRows(), _Row(), _Top(), _ChildCount(),
// _Nth() and _Position(): a parent whose children are one screen, a list with the cursor on one of them,
// instead of a screen each. A display of several rows wants it; one of two rows shows a child at a time and
// does not. The list is drawn from pifMenuControl_Draw(), which every product calls, so without the option
// the code is not merely unused but absent.
//#define PIF_USE_MENU_LIST

// Puts in the editor: one number in a range, which most leaves of a menu come down to. MCW_COMMIT and
// MCW_CANCEL, pifMenuControl_OpenEdit(), _CloseEdit(), _IsEditing() and _Value(), and the keys the editor
// takes before the menu sees them. It is 10 bytes of every PifMenuControl as well as the code, and a
// product whose values live in a dictionary of its own -- pifParam, say, which counts and clamps them
// itself -- has no use for a second one.
//#define PIF_USE_MENU_EDIT

// Puts in pifMenuControl_UseMemory() and pifMenuControl_Clear(), which remember for each item the child it
// was last in so that ENTER goes back there instead of to the first child. One byte an item, taken by the
// call and not by pifMenuControl_Init(), so a menu that is not given it costs nothing. Without the option
// the module allocates nothing at all.
//#define PIF_USE_MENU_MEMORY


// -------- pifModbus ----------------------------

// Time in ms a master waits for the response once the request is out, and for each next byte of it.
// Sending the request gets its own transfer time on top, so a long request does not use it up.
//#define PIF_MODBUS_MASTER_TIMEOUT 	    500

// Time in ms a slave waits for the next byte of a frame it has started to receive, before it drops
// the frame. It runs from byte to byte, so a long frame at a low baud rate is not cut short.
// An RTU slave also waits this long for another slave to answer the request sent to it, before it
// takes the next frame for a request again.
//#define PIF_MODBUS_SLAVE_TIMEOUT  	    300

// The data areas a slave handles, with the functions on them. A request for any other function is answered
// with exception 1 (Illegal Function).
//#define PIF_USE_MODBUS_SLAVE_COILS				// Functions 1, 5 and 15
//#define PIF_USE_MODBUS_SLAVE_DISCRETE_INPUTS		// Function 2
//#define PIF_USE_MODBUS_SLAVE_INPUT_REGISTERS		// Function 4
//#define PIF_USE_MODBUS_SLAVE_HOLDING_REGISTERS	// Functions 3, 6 and 16
//#define PIF_USE_MODBUS_SLAVE_READ_WRITE_MULTIPLE	// Function 23, with the holding registers


// -------- pifMpu60x0 ---------------------------

// How long pifMpu60x0I2c_Init() and pifMpu60x0Spi_Init() leave the device after a reset before they read or
// write a register. 0 for a platform that waits for the device somewhere else.
//#define PIF_MPU60X0_RESET_DELAY_MS		100


// -------- pifMs5611 ----------------------------

// How long pifMs5611_Init() leaves the device after the reset for the PROM to be loaded into its internal
// register, which takes 2.8ms at most. 0 for a platform that waits for the device somewhere else.
//#define PIF_MS5611_RESET_DELAY_MS			10


// -------- pifMsp -------------------------------

// Size of the receive buffer of one packet. 0: the client gives one with pifMsp_AssignRxBuffer().
//#define PIF_MSP_RX_PACKET_SIZE			128

// Size of the answer ring buffer. 0: the client gives one with pifMsp_AssignAnswerBuffer().
//#define PIF_MSP_TX_ANSWER_SIZE			128

// Timeout used to receive one complete packet, in timer units. 0: no timeout limit.
//#define PIF_MSP_RECEIVE_TIMEOUT			200

// Native MSPv2 ($X) next to MSPv1: each question is answered in its own frame. Not with the GPL pif_msp_v2.
// PIF_USE_CRC8_DVB_S2_TABLE makes its CRC faster.
//#define PIF_USE_MSP_V2


// -------- pifNorFlash --------------------------

// Reaches past the first 16MB of an SPI NOR flash: the address bits above 24 go into the extended
// address register of the device (0xC5), which names the 16MB bank the three address bytes of each
// command count in. A device of 16MB or less never touches the register, so one build drives both.
//#define PIF_USE_NOR_FLASH_EXTENDED_ADDRESS


// -------- pifPmlcdI2c --------------------------

// Size of the buffer pifPmlcdI2c_Printf() formats into, with the terminating null.
//#define PIF_PMLCD_I2C_PRINTF_SIZE			32


// -------- pifPmw3901 ---------------------------

// How long (ms) pifPmw3901_Init() leaves the chip after the reset before it says anything else to it.
//#define PIF_PMW3901_RESET_DELAY_MS		20

// Wait (us) between the address of a read and the data of it, which the chip needs to put the data up: the
// datasheet's tSRAD, and tSRAD-MOT before the bytes of a motion burst. It holds the CPU, once per reading.
//#define PIF_PMW3901_TSRAD_US				35

// How long (us) the chip select stays low after the last clock of a write. The datasheet's tSCLK-NCS.
//#define PIF_PMW3901_TSCLK_NCS_US			35

// Wait (us) after a write before anything else is said to the chip. The datasheet's tSWW and tSWR.
//#define PIF_PMW3901_TSWW_US				45

// Wait (us) after a read before anything else is said to the chip. The datasheet's tSRW and tSRR.
//#define PIF_PMW3901_TSRR_US				20

// Fewest features a reading may be made of and still count as one worth having, when its shutter is at
// PIF_PMW3901_SHUTTER_UPPER_MAX as well. The two together are a surface the device cannot see.
//#define PIF_PMW3901_SQUAL_MIN				0x19

// The shutter wide open: the device is taking in all the light it can.
//#define PIF_PMW3901_SHUTTER_UPPER_MAX		0x1F

// The two waits (ms) the setup list of the device asks for, in the order it asks for them. They are the
// device's own: a board has no reason to change them, and a host test sets them to 0.
//#define PIF_PMW3901_SETUP_WAIT1_MS		10
//#define PIF_PMW3901_SETUP_WAIT2_MS		240

// How long (us) to leave the device before a reading that failed is tried again.
//#define PIF_PMW3901_RETRY_DELAY_US		100000UL


// -------- pifPulse -----------------------------

// Falling edges kept per PifPulse, a power of two of at least 2. pifPulse_GetAveragePeriod averages over
// one fewer periods than this. Each edge kept takes 8 bytes.
//#define PIF_PULSE_DATA_SIZE				4


// -------- pifPwmGen ----------------------------

//#define PIF_PWM_GEN_MAX_DUTY				1000


// -------- pifRc522 -----------------------------

// How long one exchange with a card waits for the chip, in ms. Above the 25ms the timer of the chip is set
// to, so that the timer, not this, ends an exchange no card answers.
//#define PIF_RC522_COMM_TIMEOUT_MS			40

// How long the CRC_A unit of the chip is given, in ms. It takes at most some tens of us.
//#define PIF_RC522_CRC_TIMEOUT_MS			10


// -------- pifRingBuffer ------------------------

// Puts the lock in every ring buffer, along with pifRingBuffer_AttachActLock(). A target needs it when a chop-off,
// pifRingBuffer_SetHead() or pifRingBuffer_MoveHeadForLinear() runs against a reader in an interrupt.
// With PIF_NO_LOG the name a ring buffer is given is not kept.
//#define PIF_USE_RING_BUFFER_LOCK


// -------- pifRtt -------------------------------

// Builds pif_rtt, a PifUart on a SEGGER RTT channel, which needs SEGGER_RTT.c, SEGGER_RTT.h and
// SEGGER_RTT_Conf.h of SEGGER in the build.
//#define PIF_USE_SEGGER_RTT

// Baud rate of the UART of pif_rtt, which only the periods of its tasks follow.
//#define PIF_RTT_BAUDRATE					1000000UL


// -------- pifSequence --------------------------

// How often (us) a wait looks for its signal, which is the latency between the signal and the next step.
//#define PIF_SEQUENCE_WAIT_POLL_US			1000UL


// -------- pifServo -----------------------------

// Channels one PifServo takes at most. Their state is allocated by pifServo_Init for the count asked for, so this
// is only a bound, at most 255.
//#define PIF_SERVO_MAX_COUNT				16

// Range every channel starts with: pulses in microseconds at the lowest and the highest angle, in 0.1 degrees.
// The default pulses are inside what any RC servo takes, so that a servo is not driven against its stop before
// pifServo_SetRange() widens them.
//#define PIF_SERVO_DEFAULT_MIN_PULSE		1000
//#define PIF_SERVO_DEFAULT_MAX_PULSE		2000
//#define PIF_SERVO_DEFAULT_MIN_ANGLE		0
//#define PIF_SERVO_DEFAULT_MAX_ANGLE		1800


// -------- pifSolenoid --------------------------

// Channels one PifSolenoid takes at most. Their state is allocated by pifSolenoid_Init for the count
// asked for, so this is only a bound, at most 255.
//#define PIF_SOLENOID_MAX_COUNT			16


// -------- pifSoundLevel ------------------------

// Level in tenths of a decibel that pifSoundLevel_ToDb() returns for silence, and that
// pifSoundLevel_FromDb() turns back into an amplitude of 0.
//#define PIF_SOUND_LEVEL_DB_MIN			(-1200)


// -------- pifSoundTone -------------------------

// Damping of the sliding DFT the tone detector keeps, above 0 and at most 1. Slightly below 1 keeps
// float rounding from building up; 1 is the exact DFT.
//#define PIF_SOUND_TONE_DAMPING			0.9999f


// -------- pifSsd1306 ---------------------------

// How long pifSsd1306_Begin() waits at its end for the charge pump of the panel to reach its voltage, as the
// application note of the controller asks. 0 for a platform that waits for the panel somewhere else.
//#define PIF_SSD1306_BEGIN_DELAY_MS		100


// -------- pifTask ------------------------------

// Puts TM_REALTIME in the scheduler, with the time kept free before its release and max_skip. Without it the
// tasks, timer callbacks and idle callback run as soon as they are due, and the two options below have no use.
// The priority it gives holds only while every other task is shorter than the realtime period. A run at
// least that long fits in no slack and is started whatever the time left, so the release waits for all of
// it. pifTaskManager_Print() counts those starts as lapses, and a count other than zero says the priority
// is not holding: split the task with the longest block time instead of lowering the margin below.
//#define PIF_USE_TASK_REALTIME

// Margin in microseconds that a run has to leave free before the realtime release, on top of its
// own measured length. It stands for what the scheduler itself spends between deciding that the
// run fits and dispatching the release, which no measurement of the run can see.
// The margin is not fixed at the minimum: a release that found a run still going when it fell due
// raises it, and every other release lowers it again, between these two bounds. A release that is
// late only by the time the loop takes to come round to it does not raise it, since no margin
// shortens that. Raise the minimum only if the very first releases have to be on time as well,
// since the margin needs a few overruns to find its level. pifTaskManager_Print() reports where it
// settled, next to the number of runs that were let through although they do not fit.
//#define PIF_TASK_GUARD_MIN_US		        2
//#define PIF_TASK_GUARD_MAX_US		        100

// How long the margin above may hold a release back before it is let through anyway. The margin
// alone gives no bound: a run shorter than the realtime period but longer than the slack it
// happens to be offered can be refused on every visit, and nothing in the rule makes the next
// visit any more likely to succeed. Left undefined, the bound is one realtime period from the
// first refusal: by then the realtime task has run and left the widest slack there is, so only a
// run that never fits is let through, and the bound means the same wait on every CPU.
// Defined, it is a count of passes of the ring while the release is already due instead. A pass
// takes a few microseconds on one CPU and tens on another, so the same count is a different wait
// on each. Lower it and the wait tightens while realtime jitter grows, because more runs are let
// through against the margin; raise it and the opposite. Runs let through either way are counted
// with the ones that do not fit at all, which pifTaskManager_Print() reports as lapses.
// PifTask::max_skip and PifTaskTimer::max_skip set a count for one owner, where 0 means the
// default above and 1 means never held back. The idle callback is not bounded: having no time
// left over is the answer for idle work, not a wait to cut short.
//#define PIF_TASK_MAX_SKIP			        10

// A second set of maxima of every task (run, delay, trigger delay), cleared only at the start of a session of a
// recorder, apart from those the statistics clear every period: the summary of a session the recorder writes at its
// end. 12 bytes a task. PIF_USE_TASK_STATISTICS is enabled with it.
//#define PIF_TASK_SESSION_MAX

//#define PIF_USE_TASK_STATISTICS

// Turns statistics records the application keeps, of pifTask_GetStatistics() and the like, into a
// VCD file for a waveform viewer, one line at a time with pifTaskManager_StartVcd() and
// pifTaskManager_GetVcdLine(). PIF_USE_TASK_STATISTICS is enabled with it.
//#define PIF_USE_TASK_STATISTICS_VCD

// Measures the longest single run of each task, over a moving window of the last 100 to 200 runs.
// That is what the realtime task can be delayed by, and TM_REALTIME uses it to skip a task that
// would not finish before the release. The timer and idle callbacks are measured and held back by
// the same rule. PIF_USE_TASK_STATISTICS enables it as well.
//#define PIF_USE_BLOCK_TIME

// Counts the calls of the interrupt handlers that run their body through pifTaskManager_sigInterrupt(),
// and times one in PIF_ISR_SAMPLE of them: calls per second, average and longest call and share of the
// CPU, in the task statistics. An interrupt taken during a task stays in the time of the task. Without it
// pifTaskManager_sigInterrupt() only runs the body.
//#define PIF_USE_ISR_STATISTICS

// The counter that times the interrupts, all three or none: a fast read of a hardware counter, the time
// between two readings in its counts, and its counts in a microsecond (a whole number of at least 1). It
// is read inside every timed interrupt, so it should be a register read with no division. A down counter
// or one that reloads works when no interrupt outlasts its period. Without them the 1 us timer of
// pif_Init() is used, which is coarse and costs a call.
//
// Cortex-M3/M4/M7 (STM32F1/F4/F7/H7, nRF52, SAMD51 ...): the cycle counter of DWT, 32 bits counting up.
// It is off after reset: CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
//#define PIF_ISR_TICKS()					(DWT->CYCCNT)
//#define PIF_ISR_TICKS_ELAPSED(START, END)	((uint32_t)((END) - (START)))
//#define PIF_ISR_TICKS_PER_US				(SystemCoreClock / 1000000UL)
//
// Cortex-M0/M0+ (STM32F0/G0/L0, SAMD21, LPC8xx ...): no DWT, but SysTick counts down 24 bits from LOAD at
// the core clock. With the usual 1 ms tick no interrupt comes near a reload.
//#define PIF_ISR_TICKS()					(SysTick->VAL)
//#define PIF_ISR_TICKS_ELAPSED(START, END)	((START) >= (END) ? (START) - (END) : (START) + SysTick->LOAD + 1UL - (END))
//#define PIF_ISR_TICKS_PER_US				(SystemCoreClock / 1000000UL)
//
// Kinetis KE06 (Cortex-M0+), PIT channel 0 counting down at the 24 MHz bus clock and reloading every
// 50 us (LDVAL 1199). The address saves the device header here.
//#define PIF_ISR_TICKS()					(*(volatile uint32_t *)0x40037104UL)	// PIT_CVAL0
//#define PIF_ISR_TICKS_ELAPSED(START, END)	((START) >= (END) ? (START) - (END) : (START) + 1200UL - (END))
//#define PIF_ISR_TICKS_PER_US				24
//
// RP2040 (Raspberry Pi Pico): the 1 MHz timer, its low 32 bits read without latching the high ones.
//#define PIF_ISR_TICKS()					(timer_hw->timerawl)
//#define PIF_ISR_TICKS_ELAPSED(START, END)	((uint32_t)((END) - (START)))
//#define PIF_ISR_TICKS_PER_US				1
//
// ESP32 (Xtensa): the cycle counter of the core at the CPU clock, such as 240 MHz.
//#define PIF_ISR_TICKS()					((uint32_t)esp_cpu_get_cycle_count())
//#define PIF_ISR_TICKS_ELAPSED(START, END)	((uint32_t)((END) - (START)))
//#define PIF_ISR_TICKS_PER_US				240
//
// AVR (ATmega328P at 16 MHz): Timer1 left free running in normal mode with a prescaler of 8, 16 bits
// counting up at 2 MHz. Timer0 of the Arduino core is too coarse at 4 us a count.
//#define PIF_ISR_TICKS()					(TCNT1)
//#define PIF_ISR_TICKS_ELAPSED(START, END)	((uint16_t)((END) - (START)))
//#define PIF_ISR_TICKS_PER_US				2

// One call in this many is timed unless pifTaskManager_AddIsr() is given its own. A prime keeps it
// from locking onto a handler that does more every Nth call.
//#define PIF_ISR_SAMPLE					17


// -------- pifTouchScreen -----------------------

//#define PIF_TOUCH_CONTROL_PERIOD			10

// Puts the interactive calibration in. Without it the edges given to pifTouchScreen_Init() are used, and the
// calibration options below have no use.
//#define PIF_USE_TOUCH_CALIBRATION

// Reads of the pressed state that have to agree before calibration accepts a press or a release.
//#define PIF_TOUCH_CALIBRATION_DEBOUNCE	10

// Samples of one crosshair that calibration accepts before it moves on to the next.
//#define PIF_TOUCH_CALIBRATION_SAMPLES		400

// Reads calibration takes per release of the task while sampling a crosshair.
//#define PIF_TOUCH_CALIBRATION_BATCH		40

// Reads of an unpressed panel that make calibration give up on a crosshair.
//#define PIF_TOUCH_CALIBRATION_MAX_FAIL	10000

// Smallest raw span between the edges that calibration accepts, along X and Y of the panel at TLR_0_DEGREE.
//#define PIF_TOUCH_CALIBRATION_MIN_RANGE_X	500
//#define PIF_TOUCH_CALIBRATION_MIN_RANGE_Y	650


// -------- pifUart ------------------------------

// Puts in XON/XOFF and RTS/CTS flow control: fc_limit, act_get_rx_rate, act_device_flow_state and the
// pifUart_*FlowControl/*FlowState functions. Without it the flow state of the UART transport is always ON.
//#define PIF_USE_UART_FLOW_CONTROL

// Puts in the direction control of a half-duplex line such as RS-485: dir_delay and
// pifUart_AttachActDirection/SetDirection. Without it nothing switches the line between transfers.
//#define PIF_USE_UART_DIRECTION


// -------- pifUsbCdc ----------------------------

// Builds pifUsbCdc_InitTinyUsb(), the act functions of pif_usb_cdc for TinyUSB, which needs tusb.h on the
// include path. pif_usb_cdc itself builds without it, for any stack.
//#define PIF_USE_TINYUSB

// Most bytes handed to the stack at once: 64 for a full speed device, 512 for high speed.
//#define PIF_USB_CDC_PACKET_SIZE			64

// Baud rate of the UART of pif_usb_cdc, which only the periods of its tasks follow.
//#define PIF_USB_CDC_BAUDRATE				10000000UL


// -------- pifVl53l1x ---------------------------

// How long (ms) pifVl53l1x_Init() waits for the firmware of the device to boot, which takes 1.2ms after the
// supply is up. 0 for a platform that waits for the device elsewhere.
//#define PIF_VL53L1X_BOOT_TIMEOUT_MS		50

// How long (ms) pifVl53l1x_Init() waits for the one measurement that calibrates the part, which runs with the
// timing budget of the configuration block, about 100ms. 0 as above.
//#define PIF_VL53L1X_CALIBRATION_TIMEOUT_MS	500


// -------- pifVs1838b ---------------------------

// Period in ms of the task that raises the events of the receiver.
//#define PIF_VS1838B_CONTROL_PERIOD		20

// How far a measured width may differ from its nominal value and still count as it, in percent, 1 to 49.
// The gain control of the receiver stretches the bursts it reports and shortens the spaces between them,
// so the tolerance covers more than the clock of the remote.
//#define PIF_VS1838B_TOLERANCE				30

// Time in ms without a frame after which the key counts as let go. A remote repeats every 110 ms while a
// key is held, so it has to be longer than that.
//#define PIF_VS1838B_RELEASE_TIME			150

// Quiet time in us on the line that ends a frame. Only PIF_USE_VS1838B_RAW uses it.
//#define PIF_VS1838B_GAP_US				10000UL

// Frames the decoder holds for the task, a power of two of at least 2. Each one takes 8 bytes.
//#define PIF_VS1838B_QUEUE_SIZE			4

// Nominal widths in us of the parts of a NEC frame, for a remote that keeps to a timing of its own.
//#define PIF_VS1838B_LEADER_MARK_US		9000
//#define PIF_VS1838B_LEADER_SPACE_US		4500
//#define PIF_VS1838B_REPEAT_SPACE_US		2250
//#define PIF_VS1838B_BIT_MARK_US			560
//#define PIF_VS1838B_ZERO_SPACE_US			560
//#define PIF_VS1838B_ONE_SPACE_US			1690

// Puts in pifVs1838b_AttachRawBuffer() and evt_raw: the widths of a whole frame handed to the application.
// It is how a protocol this module does not decode is reached, and how the codes of an unknown remote are
// read off in the first place. A pointer and 4 bytes of every PifVs1838b as well as the code; the buffer
// itself is the caller's.
//#define PIF_USE_VS1838B_RAW

// Puts in pifVs1838b_AttachKeyHook() and pifVs1838b_SetRepeatTime(): the remote read as a source of keys,
// where a command becomes a character of a keymap and a held key repeats on the task that raises the
// events. It is what drives a menu from a remote, and a product that reads the frames itself wants none
// of it. Three pointers and 8 bytes of every PifVs1838b as well as the code.
//#define PIF_USE_VS1838B_KEY_HOOK

// Times a held key repeats at, where PIF_USE_VS1838B_KEY_HOOK is in: the first repeat after the delay,
// the rest a period apart. pifVs1838b_SetRepeatTime() changes them per instance.
//#define PIF_VS1838B_DEFAULT_REPEAT_DELAY	500
//#define PIF_VS1838B_DEFAULT_REPEAT_PERIOD	150


// -------- pifXmodem ----------------------------

// Time in ms to wait for ACK/NAK after sending one packet or EOT. The time to send the packet on
// the transport is added to it. pifXmodem_SetResponseTimeout() changes it per instance.
//#define PIF_XMODEM_RESPONSE_TIMEOUT		500

// Time in ms allowed to receive one complete packet. The time to receive the packet on the
// transport is added to it. pifXmodem_SetReceiveTimeout() changes it per instance.
//#define PIF_XMODEM_RECEIVE_TIMEOUT		300

// Quiet time in ms on the line that ends the purge after a bad packet, before the NAK is sent.
// Keep it longer than any gap the sender may leave between the bytes of a packet.
//#define PIF_XMODEM_PURGE_TIME				100

// Interval in ms at which the receiver repeats the start request until the first packet comes.
//#define PIF_XMODEM_START_INTERVAL			1000

// How many times EOT is sent again after a NAK or no answer before the transfer is given up.
//#define PIF_XMODEM_EOT_RETRY				3


#endif  // PIF_CONF_H
