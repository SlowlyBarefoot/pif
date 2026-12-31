# Host-side unit tests for PIF modules.
#
#   make -C test          build and run every test
#   make -C test clean    remove build output
#
# test/benchmark holds benchmarks that print a report instead of passing or failing. They are
# built and run on their own: see test/benchmark/Makefile.
#
# The compiler defaults to "zig cc" on every platform. Any C99 compiler works,
# e.g. "make -C test CC=gcc" or CC=clang.
# On Windows it runs under cmd.exe (mingw32-make) as well as under a POSIX
# shell (Git Bash, MSYS2).

ifeq ($(OS),Windows_NT)
  EXE := .exe
endif

# make predefines CC as cc, so "?=" would never apply.
ifeq ($(origin CC),default)
  CC := zig cc
endif

CFLAGS  ?= -std=c99 -O1 -g -Wall -Wextra -Wno-unused-parameter
ROOT    := ..
INC     := -I. -I$(ROOT)/include
BUILD   := build

# cmd.exe keeps the quotes that a POSIX shell strips.
ifeq ($(shell echo "q"),"q")
  MKDIR = if not exist $(subst /,\,$1) mkdir $(subst /,\,$1)
  RMDIR = if exist $(subst /,\,$1) rmdir /s /q $(subst /,\,$1)
  RUN   = $(subst /,\,$1)
else
  MKDIR = mkdir -p $1
  RMDIR = rm -rf $1
  RUN   = $1
endif

NAMES   := test_pif_bst test_pif_bst_key8 test_pif_ring_buffer test_pif_ring_data test_pif_ring_record test_pif_sequence test_pif_timer test_pif_pwm_gen test_pif_collect_signal test_pif_gpio test_pif_gpio_cs test_pif_gpio_cs_off test_pif_can test_pif_can_stream test_pif_spi test_pif_device_reg test_pif_ubx_ddc_stream test_pif_gps test_pif_gps_ublox test_pif_spi_fd_stream test_pif_transport test_pif_transport_min test_pif_pulse test_pif_quad_encoder test_pif_sensor test_pif_sensor_modulated test_pif_ms5611 test_pif_hmc5883 test_pif_ak8963 test_pif_gy86 test_pif_gy91 test_pif_sen0252 test_pif_vl53l1x test_pif_pmw3901 test_pif_rc522 test_pif_noise_filter test_pif_task_manager test_pif_solenoid test_pif_solenoid_cs test_pif_servo test_pif_servo_cs test_pif_dshot test_pif_dshot_cs \
           test_pif_dot_matrix test_pif_fnd test_pif_led test_pif_graphics test_pif_graphics_nofont test_pif_ssd1306 test_pif_tft_lcd test_pif_max7456 test_pif_modbus test_pif_modbus_nolog test_pif_rc_serial \
           test_pif_nor_flash test_pif_nor_flash_ext test_pif_nor_flash_fast test_pif_sd_spi test_pif_sd_sdio test_pif_fat_locate \
           test_pif_printf test_pif_printf_nofloat test_pif_ring_buffer_nolock test_pif_modbus_slave_min \
           test_pif_task_manager_nort test_pif_crc test_pif_pid_control_cs test_pif_motion_profile \
           test_pif_sound_level test_pif_sound_tone \
           test_pif_crc_table test_pif_keypad test_pif_joystick test_pif_joystick_min test_pif_vs1838b test_pif_vs1838b_min test_pif_menu_key test_pif_menu_control test_pif_menu_control_min test_pif_menu_control_list \
           test_pif_menu_control_edit test_pif_menu_text test_pif_log \
           test_pif_log_cmd \
           test_pif_encoding \
           test_pif_rtc test_pif_rtt test_pif_usb_cdc test_pif_usb_cdc_tinyusb \
           test_pif_msp test_pif_msp_v2 test_pif_msp_v2_table \
           test_pif_multicore test_pif_log_mc test_pif_cs_mc

# The tests built for two cores. core/mc/pif_conf.h comes before "." on the include path, so these
# targets get the platform hooks of docs/specs/pif-multicore.md 4.1 and every other test keeps the template.
MC_SRC  := core/test_pif_multicore.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c \
               pif_task_manager.c pif_timer.c pif_timer_manager.c)
MC_DEP  := core/mc/pif_conf.h $(ROOT)/include/core/pif.h $(ROOT)/include/core/pif_task.h \
            $(ROOT)/include/core/pif_task_manager.h
MC_INC  := -Icore/mc $(INC)

# The log of two cores: one core prints and the other hands its lines over through a ring (7.2).
MC_LOG_SRC := core/test_pif_log_mc.c $(addprefix $(ROOT)/source/communication/, pif_uart.c pif_transport.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c \
                   pif_ring_record.c pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c)
MC_LOG_DEP := core/mc/pif_conf.h $(ROOT)/include/core/pif_log.h $(ROOT)/include/core/pif_ring_record.h

# test_pif_collect_signal.c includes pif_collect_signal.c itself and stands in for pif_log.c. It also checks the
# channels of pif_sequence.c.
CS_SRC  := monitor/test_pif_collect_signal.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_buffer.c pif_sequence.c \
               pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c)
CS_DEP  := $(ROOT)/source/monitor/pif_collect_signal.c $(ROOT)/include/monitor/pif_collect_signal.h \
            $(ROOT)/source/core/pif_sequence.c $(ROOT)/include/core/pif_sequence.h
CS_MC_DEP := core/mc/pif_conf.h $(CS_DEP)
TIMER_SRC := core/test_pif_timer.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c \
                 pif_task_manager.c pif_timer.c pif_timer_manager.c)
TIMER_DEP := $(ROOT)/include/core/pif_timer.h $(ROOT)/include/core/pif_timer_manager.h
PWM_GEN_SRC := control/test_pif_pwm_gen.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c \
               pif_task_manager.c pif_timer.c pif_timer_manager.c) $(ROOT)/source/control/pif_pwm_gen.c
PWM_GEN_DEP := $(TIMER_DEP) $(ROOT)/include/control/pif_pwm_gen.h
# test_pif_gpio.c includes pif_gpio.c itself to reach its polling task.
GPIO_SRC  := core/test_pif_gpio.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
# With PIF_COLLECT_SIGNAL the channels pull in pif_log.c and what it needs.
GPIO_CS_SRC := $(ROOT)/source/communication/pif_uart.c $(ROOT)/source/communication/pif_transport.c \
               $(addprefix $(ROOT)/source/core/, pif_log.c pif_ring_buffer.c pif_timer.c \
                   pif_timer_manager.c) $(ROOT)/source/monitor/pif_collect_signal.c
GPIO_DEP  := $(ROOT)/source/core/pif_gpio.c $(ROOT)/include/core/pif_gpio.h
PULSE_SRC := sensor/test_pif_pulse.c $(ROOT)/source/sensor/pif_pulse.c \
             $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
QUAD_ENCODER_SRC := sensor/test_pif_quad_encoder.c $(ROOT)/source/sensor/pif_quad_encoder.c \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
# test_pif_sensor.c includes pif_max31855.c itself to run its task directly.
SENSOR_SRC := sensor/test_pif_sensor.c \
              $(addprefix $(ROOT)/source/sensor/, pif_sensor.c pif_sensor_switch.c pif_sensor_threshold.c) \
              $(addprefix $(ROOT)/source/filter/, pif_noise_filter.c pif_noise_filter_bit.c pif_noise_filter_int16.c \
                  pif_noise_filter_int32.c) \
              $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
              $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ptr_array.c pif_task.c \
                  pif_task_manager.c)
SENSOR_DEP := $(addprefix $(ROOT)/include/sensor/, pif_sensor.h pif_sensor_switch.h pif_sensor_threshold.h) $(ROOT)/include/sensor/temp/pif_max31855.h \
              $(ROOT)/source/sensor/temp/pif_max31855.c
# test_pif_sensor_modulated.c plays the ADC interrupt between the passes of the main loop.
SENSOR_MODULATED_SRC := sensor/test_pif_sensor_modulated.c \
                        $(addprefix $(ROOT)/source/sensor/, pif_sensor.c pif_sensor_modulated.c pif_sensor_threshold.c) \
                        $(ROOT)/source/filter/pif_noise_filter.c \
                        $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
SENSOR_MODULATED_DEP := $(addprefix $(ROOT)/include/sensor/, pif_sensor_modulated.h pif_sensor_threshold.h)
# test_pif_ms5611.c includes pif_ms5611.c itself to step a reading along without the scheduler.
MS5611_SRC := sensor/test_pif_ms5611.c \
              $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c) \
              $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c \
                  pif_timer.c pif_timer_manager.c)
MS5611_DEP := $(ROOT)/source/sensor/baro/pif_ms5611.c $(ROOT)/include/sensor/baro/pif_ms5611.h \
              sensor/ms5611_emu.h
HMC5883_SRC := sensor/test_pif_hmc5883.c $(ROOT)/source/sensor/mag/pif_hmc5883.c \
               $(ROOT)/source/sensor/imu/pif_imu_sensor.c \
               $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
HMC5883_DEP := $(ROOT)/include/sensor/mag/pif_hmc5883.h sensor/hmc5883_emu.h
# The one driver on both buses: the test drives it over a fake I2C port and a fake SPI one.
AK8963_SRC := sensor/test_pif_ak8963.c \
              $(addprefix $(ROOT)/source/sensor/mag/, pif_ak8963.c pif_ak8963_i2c.c pif_ak8963_spi.c) \
              $(ROOT)/source/sensor/imu/pif_imu_sensor.c \
              $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c pif_spi.c) \
              $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ptr_array.c pif_task.c \
                  pif_task_manager.c)
AK8963_DEP := $(addprefix $(ROOT)/include/sensor/mag/, pif_ak8963.h pif_ak8963_i2c.h pif_ak8963_spi.h) \
              sensor/ak8963_emu.h
# test_pif_vl53l1x.c includes pif_vl53l1x.c itself to run its reading task directly.
VL53L1X_SRC := sensor/test_pif_vl53l1x.c \
               $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
VL53L1X_DEP := $(ROOT)/source/sensor/range/pif_vl53l1x.c $(ROOT)/include/sensor/range/pif_vl53l1x.h \
               sensor/vl53l1x_emu.h
# test_pif_pmw3901.c includes pif_pmw3901.c itself to run its reading task directly. The chip is a device of
# SDT_BUS, so the port under it is the whole of pif_spi.
PMW3901_SRC := sensor/test_pif_pmw3901.c \
               $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ptr_array.c pif_task.c \
                   pif_task_manager.c)
PMW3901_DEP := $(ROOT)/source/sensor/flow/pif_pmw3901.c $(ROOT)/include/sensor/flow/pif_pmw3901.h \
               sensor/pmw3901_emu.h
# The three chips of a GY-86 in memory, the magnetometer behind the auxiliary bus of the MPU-6050.
GY86_SRC := sensor/test_pif_gy86.c \
            $(addprefix $(ROOT)/source/sensor/, imu/pif_gy86.c imu/pif_mpu60x0.c imu/pif_mpu60x0_i2c.c \
                imu/pif_imu_sensor.c mag/pif_hmc5883.c baro/pif_ms5611.c) \
            $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c) \
            $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c \
                pif_timer.c pif_timer_manager.c)
GY86_DEP := $(ROOT)/include/sensor/imu/pif_gy86.h sensor/hmc5883_emu.h sensor/ms5611_emu.h
# The chips of a GY-91 in memory, the magnetometer behind the auxiliary bus of the MPU. The board is driven
# over a fake I2C port and over a fake SPI one, since it is reached the same way on both.
GY91_SRC := sensor/test_pif_gy91.c \
            $(addprefix $(ROOT)/source/sensor/imu/, pif_gy91.c pif_gy91_i2c.c pif_gy91_spi.c \
                pif_mpu6500.c pif_mpu6500_i2c.c pif_mpu6500_spi.c pif_mpu6500_aux.c pif_imu_sensor.c) \
            $(ROOT)/source/sensor/mag/pif_ak8963.c \
            $(addprefix $(ROOT)/source/sensor/baro/, pif_bmp280.c pif_bmp280_i2c.c pif_bmp280_spi.c) \
            $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c pif_spi.c) \
            $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ptr_array.c pif_task.c \
                pif_task_manager.c pif_timer.c pif_timer_manager.c)
GY91_DEP := $(addprefix $(ROOT)/include/sensor/imu/, pif_gy91.h pif_gy91_i2c.h pif_gy91_spi.h \
                pif_mpu6500_aux.h) \
            sensor/gy91_emu.h sensor/ak8963_emu.h
# The chips of a SEN0252 in memory: a BMX160 with the BMM150 die behind its indirect interface, and a
# BMP388, both on one fake I2C port. Nine axes in one register map is what the module is picked for, so the
# magnetometer is read out of the data registers of the BMX160 and not off a bus of its own.
SEN0252_SRC := sensor/test_pif_sen0252.c \
               $(addprefix $(ROOT)/source/sensor/imu/, pif_sen0252.c pif_bmx160.c pif_bmx160_i2c.c pif_imu_sensor.c) \
               $(addprefix $(ROOT)/source/sensor/baro/, pif_bmp388.c pif_bmp388_i2c.c) \
               $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ptr_array.c pif_task.c \
                   pif_task_manager.c pif_timer.c pif_timer_manager.c)
SEN0252_DEP := $(addprefix $(ROOT)/include/sensor/imu/, pif_sen0252.h pif_bmx160.h pif_bmx160_i2c.h) \
               $(addprefix $(ROOT)/include/sensor/baro/, pif_bmp388.h pif_bmp388_i2c.h) \
               sensor/sen0252_emu.h
# An MFRC522 with up to two Type A cards in its field, behind a fake SPI port.
RC522_SRC := sensor/test_pif_rc522.c \
             $(addprefix $(ROOT)/source/sensor/rfid/, pif_rc522.c pif_rc522_spi.c) \
             $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
             $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ptr_array.c pif_task.c \
                 pif_task_manager.c)
RC522_DEP := $(addprefix $(ROOT)/include/sensor/rfid/, pif_rc522.h pif_rc522_spi.h) sensor/rc522_emu.h

NOISE_FILTER_SRC := filter/test_pif_noise_filter.c \
                    $(addprefix $(ROOT)/source/filter/, pif_noise_filter.c pif_noise_filter_bit.c pif_noise_filter_int16.c \
                        pif_noise_filter_int32.c) \
                    $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
NOISE_FILTER_DEP := $(ROOT)/source/filter/pif_noise_filter_int_impl.h \
                    $(addprefix $(ROOT)/include/filter/, pif_noise_filter.h pif_noise_filter_bit.h pif_noise_filter_int.h \
                        pif_noise_filter_int16.h pif_noise_filter_int32.h)

# pifSoundLevel over blocks of PCM. Nothing is captured here either: the test plays the blocks that
# a DMA hands over, and checks the RMS of each window, the envelope on it and the threshold.
SOUND_LEVEL_SRC := sound/test_pif_sound_level.c \
                   $(addprefix $(ROOT)/source/, sound/pif_sound_level.c sensor/pif_sensor.c) \
                   $(addprefix $(ROOT)/source/core/, pif.c pif_math.c pif_obj_array.c pif_task.c \
                       pif_task_manager.c)
SOUND_LEVEL_DEP := $(ROOT)/include/sound/pif_sound_level.h $(ROOT)/include/sensor/pif_sensor.h
# pifSoundTone on the sliding DFT of pif_sdft, over the same blocks.
SOUND_TONE_SRC := sound/test_pif_sound_tone.c \
                  $(addprefix $(ROOT)/source/, sound/pif_sound_tone.c sensor/pif_sensor.c filter/pif_sdft.c) \
                  $(addprefix $(ROOT)/source/core/, pif.c pif_math.c pif_obj_array.c pif_task.c \
                      pif_task_manager.c)
SOUND_TONE_DEP := $(addprefix $(ROOT)/include/, sound/pif_sound_tone.h filter/pif_sdft.h sensor/pif_sensor.h)

# The slack rule that a trigger waits for exists only with PIF_USE_BLOCK_TIME.
TASK_SRC := core/test_pif_task_manager.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c \
                pif_task_manager.c)
TASK_DEP := $(ROOT)/include/core/pif_task.h $(ROOT)/include/core/pif_task_manager.h
SOLENOID_SRC := actuator/test_pif_solenoid.c $(ROOT)/source/actuator/pif_solenoid.c \
                $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_data.c pif_task.c pif_task_manager.c)
SERVO_SRC := actuator/test_pif_servo.c $(ROOT)/source/actuator/pif_servo.c \
             $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
# pifDshot runs no task of its own, but pif.c brings the task manager along.
DSHOT_SRC := actuator/test_pif_dshot.c $(ROOT)/source/actuator/motor/pif_dshot.c \
             $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
DOT_MATRIX_SRC := display/test_pif_dot_matrix.c $(ROOT)/source/display/pif_dot_matrix.c \
                  $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
FND_SRC := display/test_pif_fnd.c $(ROOT)/source/display/pif_fnd.c \
           $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
LED_SRC := display/test_pif_led.c $(ROOT)/source/display/pif_led.c \
           $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
TFT_LCD_SRC := display/test_pif_tft_lcd.c $(addprefix $(ROOT)/source/display/, pif_tft_lcd.c pif_graphics.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
GRAPHICS_SRC := display/test_pif_graphics.c $(ROOT)/source/display/pif_graphics.c \
                $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
SSD1306_SRC := display/test_pif_ssd1306.c $(addprefix $(ROOT)/source/display/, pif_ssd1306.c pif_graphics.c) \
               $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
# pif_max7456 over a MAX7456 in memory.
MAX7456_SRC := display/test_pif_max7456.c $(ROOT)/source/display/osd/pif_max7456.c \
               $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
MAX7456_DEP := $(ROOT)/include/display/osd/pif_max7456.h display/max7456_emu.h
MODBUS_SRC := protocol/test_pif_modbus.c $(ROOT)/source/communication/pif_uart.c $(ROOT)/source/communication/pif_transport.c \
              $(addprefix $(ROOT)/source/protocol/, pif_modbus.c pif_modbus_ascii.c pif_modbus_rtu.c pif_modbus_slave.c \
                  pif_modbus_rtu_master.c pif_modbus_rtu_slave.c pif_modbus_ascii_master.c pif_modbus_ascii_slave.c) \
              $(addprefix $(ROOT)/source/core/, pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c pif_task.c \
                  pif_task_manager.c)
MODBUS_DEP := $(wildcard $(ROOT)/include/protocol/pif_modbus*.h)
# Every function a slave can handle.
MODBUS_SLAVE_ALL := -DPIF_USE_MODBUS_SLAVE_COILS -DPIF_USE_MODBUS_SLAVE_DISCRETE_INPUTS -DPIF_USE_MODBUS_SLAVE_INPUT_REGISTERS \
                    -DPIF_USE_MODBUS_SLAVE_HOLDING_REGISTERS -DPIF_USE_MODBUS_SLAVE_READ_WRITE_MULTIPLE

# test_pif_can.c includes pif_can.c itself to run its tasks directly.
CAN_SRC := communication/test_pif_can.c \
           $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_data.c pif_task.c pif_task_manager.c)
CAN_DEP := $(ROOT)/source/communication/pif_can.c $(ROOT)/include/communication/pif_can.h \
           $(ROOT)/include/core/pif_ring_data.h
# test_pif_can_stream.c includes pif_can.c and pif_can_stream.c to run the tasks directly.
CAN_STREAM_SRC := communication/test_pif_can_stream.c $(ROOT)/source/communication/pif_transport.c \
                  $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_buffer.c pif_ring_data.c \
                      pif_task.c pif_task_manager.c)
CAN_STREAM_DEP := $(CAN_DEP) $(ROOT)/source/communication/pif_can_stream.c \
                  $(ROOT)/include/communication/pif_can_stream.h $(ROOT)/include/communication/pif_transport.h
# test_pif_ubx_ddc_stream.c includes pif_device_stream.c and pif_ubx_ddc_stream.c to run the task directly.
UBX_DDC_SRC := gps/test_pif_ubx_ddc_stream.c \
               $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c pif_transport.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
STREAM_DEP := $(addprefix $(ROOT)/source/communication/, pif_device_stream.c) \
              $(addprefix $(ROOT)/include/communication/, pif_device_reg.h pif_device_stream.h pif_transport.h)
UBX_DDC_DEP := $(STREAM_DEP) $(ROOT)/source/gps/pif_ubx_ddc_stream.c $(ROOT)/include/gps/pif_ubx_ddc_stream.h \
               $(ROOT)/include/communication/pif_i2c.h
# The NMEA parser of pif_gps, and pif_gps_nmea over an in-memory wire. The UART tasks are not run: the
# parser and the transmit callback are called the way the tasks do.
GPS_PORT_SRC := $(addprefix $(ROOT)/source/communication/, pif_uart.c pif_transport.c) \
                $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_buffer.c pif_task.c \
                    pif_task_manager.c pif_timer.c pif_timer_manager.c)
GPS_SRC := gps/test_pif_gps.c $(addprefix $(ROOT)/source/gps/, pif_gps.c pif_gps_nmea.c) $(GPS_PORT_SRC)
GPS_DEP := $(addprefix $(ROOT)/include/gps/, pif_gps.h pif_gps_nmea.h)
# The UBX side of pif_gps_ublox on the same wire: the NAV messages, the framing and the commands.
UBLOX_SRC := gps/test_pif_gps_ublox.c $(addprefix $(ROOT)/source/gps/, pif_gps.c pif_gps_ublox.c) $(GPS_PORT_SRC)
UBLOX_DEP := $(addprefix $(ROOT)/include/gps/, pif_gps.h pif_gps_ublox.h)

# test_pif_spi_fd_stream.c includes pif_device_stream.c and pif_spi_fd_stream.c to run the task directly.
SPI_FD_SRC := communication/test_pif_spi_fd_stream.c \
              $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c pif_transport.c) \
              $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
SPI_FD_DEP := $(STREAM_DEP) $(ROOT)/source/communication/pif_spi_fd_stream.c \
              $(addprefix $(ROOT)/include/communication/, pif_spi_fd_stream.h pif_spi.h)
# pif_spi, the SPI bus and the devices of both kinds on it.
SPI_SRC := communication/test_pif_spi.c \
           $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
           $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
SPI_DEP := $(ROOT)/include/communication/pif_spi.h
# PifDeviceReg over pif_i2c and pif_spi.
DEVICE_REG_SRC := communication/test_pif_device_reg.c \
              $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_i2c.c pif_spi.c) \
              $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
DEVICE_REG_DEP := $(addprefix $(ROOT)/include/communication/, pif_device_reg.h pif_i2c.h pif_spi.h)
# pif_xmodem over PifUart and PifCanStream.
TRANSPORT_SRC := protocol/test_pif_transport.c \
                 $(addprefix $(ROOT)/source/communication/, pif_can.c pif_can_stream.c pif_transport.c pif_uart.c) \
                 $(ROOT)/source/protocol/pif_xmodem.c \
                 $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_buffer.c pif_ring_data.c pif_task.c \
                     pif_task_manager.c pif_timer.c pif_timer_manager.c)
TRANSPORT_DEP := $(wildcard $(ROOT)/include/communication/*.h) $(ROOT)/include/protocol/pif_xmodem.h

# The S.BUS, Spektrum and SUMD receivers over an in-memory wire, with their parsers called directly.
RC_SERIAL_SRC := rc/test_pif_rc_serial.c $(ROOT)/source/communication/pif_uart.c $(ROOT)/source/communication/pif_transport.c \
                 $(addprefix $(ROOT)/source/rc/, pif_rc.c pif_rc_sbus.c pif_rc_spektrum.c pif_rc_sumd.c) \
                 $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_buffer.c pif_task.c pif_task_manager.c)
RC_SERIAL_DEP := $(addprefix $(ROOT)/include/rc/, pif_rc.h pif_rc_sbus.h pif_rc_spektrum.h pif_rc_sumd.h)

# pif_nor_flash over an SPI NOR flash in memory.
NOR_FLASH_SRC := storage/test_pif_nor_flash.c $(ROOT)/source/storage/pif_nor_flash.c \
                 $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
                 $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
NOR_FLASH_DEP := $(ROOT)/include/storage/pif_nor_flash.h storage/nor_flash_emu.h
# pif_sd_spi over an SD card in SPI mode in memory.
SD_SPI_SRC := storage/test_pif_sd_spi.c $(addprefix $(ROOT)/source/storage/, pif_sd.c pif_sd_spi.c) \
              $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
              $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
SD_SPI_DEP := $(addprefix $(ROOT)/include/storage/, pif_sd.h pif_sd_spi.h) $(ROOT)/include/communication/pif_spi.h \
              storage/sd_spi_emu.h
# pif_sd_sdio over an SD card in SD mode in memory, command by command.
SD_SDIO_SRC := storage/test_pif_sd_sdio.c $(addprefix $(ROOT)/source/storage/, pif_sd.c pif_sd_sdio.c) \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
SD_SDIO_DEP := $(addprefix $(ROOT)/include/storage/, pif_sd.h pif_sd_sdio.h) storage/sdio_emu.h
# pifFatLocate_File over a FAT16 and a FAT32 volume that are synthesized sector by sector.
FAT_LOCATE_SRC := storage/test_pif_fat_locate.c $(addprefix $(ROOT)/source/storage/, pif_sd.c pif_fat_locate.c) \
                  $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
FAT_LOCATE_DEP := $(addprefix $(ROOT)/include/storage/, pif_sd.h pif_fat_locate.h)
# littlefs on pif_nor_flash, on the flash of an MCU and on a medium written in place. littlefs is not part of pif,
# so this one is not in "run": give the directory it is in,
#   make -C test LFS_DIR=path/to/littlefs run-test_pif_littlefs
LITTLEFS_SRC := storage/test_pif_littlefs.c $(addprefix $(ROOT)/source/storage/, pif_littlefs.c pif_nor_flash.c) \
                $(addprefix $(ROOT)/source/communication/, pif_device_reg.c pif_spi.c) \
                $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c) \
                $(if $(LFS_DIR),$(LFS_DIR)/lfs.c $(LFS_DIR)/lfs_util.c)
LITTLEFS_DEP := $(NOR_FLASH_DEP) $(ROOT)/include/storage/pif_littlefs.h storage/int_flash_emu.h

# pif_PrintFormat() through pif_Printf(), with and without %f.
PRINTF_SRC := core/test_pif_printf.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
LOG_SRC := core/test_pif_log.c $(ROOT)/source/communication/pif_uart.c $(ROOT)/source/communication/pif_transport.c \
           $(addprefix $(ROOT)/source/core/, pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c pif_task.c pif_task_manager.c \
               pif_timer.c pif_timer_manager.c)
CRC_SRC := core/test_pif_crc.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
# test_pif_keypad.c includes pif_keypad.c itself to run the state machine of a key without the scheduler.
KEYPAD_SRC := input/test_pif_keypad.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
KEYPAD_DEP := $(ROOT)/source/input/pif_keypad.c $(ROOT)/include/input/pif_keypad.h
JOYSTICK_SRC := input/test_pif_joystick.c $(ROOT)/source/input/pif_joystick.c $(addprefix $(ROOT)/source/filter/, pif_noise_filter.c \
                    pif_noise_filter_int16.c) \
                $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
JOYSTICK_DEP := $(ROOT)/include/input/pif_joystick.h
# The NEC decoder of an infrared receiver, driven by the real main loop: the test gives the edges of the pin
# and the task raises the events.
VS1838B_SRC := input/test_pif_vs1838b.c $(ROOT)/source/input/pif_vs1838b.c \
               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
VS1838B_DEP := $(ROOT)/include/input/pif_vs1838b.h $(ROOT)/include/input/pif_key_hook.h
# The six keys of a menu, from whatever raises characters. The module holds no state beyond its keymap and
# starts no task; the core is linked because pif.c itself reaches the task manager, not because this does.
MENU_KEY_SRC := ui/test_pif_menu_key.c $(ROOT)/source/ui/pif_menu_key.c \
                $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
MENU_KEY_DEP := $(ROOT)/include/ui/pif_menu_key.h $(ROOT)/include/input/pif_key_hook.h
# The menu over them: a table of items, each holding the index of its parent. pif_menu_key.c is NOT linked:
# pifMenuControl takes that module's key enum and calls nothing of it, and the test holds that to be so.
MENU_CTRL_SRC := ui/test_pif_menu_control.c $(ROOT)/source/ui/pif_menu_control.c \
                 $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
MENU_CTRL_DEP := $(ROOT)/include/ui/pif_menu_control.h $(ROOT)/include/ui/pif_menu_key.h
# The screen of a menu as text, which whatever shows it reads. It knows nothing of pifMenuControl, so
# pif_menu_control.c is not linked: only the core, for pif_PrintFormat() and the instance IDs.
MENU_TEXT_SRC := ui/test_pif_menu_text.c $(ROOT)/source/ui/pif_menu_text.c \
                 $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
MENU_TEXT_DEP := $(ROOT)/include/ui/pif_menu_text.h
# pif_rtt and the TinyUSB binding of pif_usb_cdc on stand-ins of SEGGER_RTT.h and tusb.h in communication/fake,
# which the tests implement.
UART_PORT_SRC := $(ROOT)/source/communication/pif_uart.c $(ROOT)/source/communication/pif_transport.c                  $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_ring_buffer.c pif_task.c pif_task_manager.c)
RTT_SRC       := communication/test_pif_rtt.c $(ROOT)/source/communication/pif_rtt.c $(UART_PORT_SRC)
RTT_DEP       := $(ROOT)/include/communication/pif_rtt.h $(ROOT)/include/communication/pif_uart.h                  communication/fake/SEGGER_RTT.h
USB_CDC_SRC   := communication/test_pif_usb_cdc.c $(ROOT)/source/communication/pif_usb_cdc.c $(UART_PORT_SRC)
USB_CDC_DEP   := $(ROOT)/include/communication/pif_usb_cdc.h $(ROOT)/include/communication/pif_uart.h                  communication/fake/tusb.h
# test_pif_rtc.c includes pif_rtc.c itself to run the sync task directly, and plays the DS1302 at its pins.
RTC_SRC := rtc/test_pif_rtc.c $(ROOT)/source/rtc/pif_ds1302.c            $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c pif_task_manager.c)
RTC_DEP := $(ROOT)/source/rtc/pif_rtc.c $(addprefix $(ROOT)/include/rtc/, pif_rtc.h pif_ds1302.h)

.PHONY: all run clean $(addprefix run-, $(NAMES))

all: run

# One target per test, run in order, so make stops at the first failure.
run: $(addprefix run-, $(NAMES))

run-test_pif_bst_key8: run-test_pif_bst
run-test_pif_ring_buffer: run-test_pif_bst_key8
run-test_pif_ring_data: run-test_pif_ring_buffer
run-test_pif_ring_record: run-test_pif_ring_data
run-test_pif_sequence: run-test_pif_ring_record
run-test_pif_timer: run-test_pif_sequence
run-test_pif_pwm_gen: run-test_pif_timer
run-test_pif_collect_signal: run-test_pif_pwm_gen
run-test_pif_gpio: run-test_pif_collect_signal
run-test_pif_gpio_cs: run-test_pif_gpio
run-test_pif_gpio_cs_off: run-test_pif_gpio_cs
run-test_pif_can: run-test_pif_gpio_cs_off
run-test_pif_can_stream: run-test_pif_can
run-test_pif_device_reg: run-test_pif_can_stream
run-test_pif_ubx_ddc_stream: run-test_pif_device_reg
run-test_pif_gps: run-test_pif_ubx_ddc_stream
run-test_pif_gps_ublox: run-test_pif_gps
run-test_pif_spi_fd_stream: run-test_pif_gps_ublox
run-test_pif_transport: run-test_pif_spi_fd_stream
run-test_pif_transport_min: run-test_pif_transport
run-test_pif_pulse: run-test_pif_transport_min
run-test_pif_quad_encoder: run-test_pif_pulse
run-test_pif_sensor: run-test_pif_quad_encoder
run-test_pif_sensor_modulated: run-test_pif_sensor
run-test_pif_ms5611: run-test_pif_sensor_modulated
run-test_pif_hmc5883: run-test_pif_ms5611
run-test_pif_ak8963: run-test_pif_hmc5883
run-test_pif_gy86: run-test_pif_ak8963
run-test_pif_gy91: run-test_pif_gy86
run-test_pif_sen0252: run-test_pif_gy91
run-test_pif_rc522: run-test_pif_sen0252
run-test_pif_noise_filter: run-test_pif_rc522

run-test_pif_task_manager: run-test_pif_noise_filter
run-test_pif_solenoid: run-test_pif_task_manager
run-test_pif_solenoid_cs: run-test_pif_solenoid
run-test_pif_servo: run-test_pif_solenoid_cs
run-test_pif_servo_cs: run-test_pif_servo
run-test_pif_dshot: run-test_pif_servo_cs
run-test_pif_dshot_cs: run-test_pif_dshot
run-test_pif_dot_matrix: run-test_pif_dshot_cs
run-test_pif_fnd: run-test_pif_dot_matrix
run-test_pif_led: run-test_pif_fnd
run-test_pif_graphics: run-test_pif_led
run-test_pif_graphics_nofont: run-test_pif_graphics
run-test_pif_ssd1306: run-test_pif_graphics_nofont
run-test_pif_tft_lcd: run-test_pif_ssd1306
run-test_pif_modbus: run-test_pif_tft_lcd
run-test_pif_modbus_nolog: run-test_pif_modbus
run-test_pif_rc_serial: run-test_pif_modbus_nolog
run-test_pif_nor_flash: run-test_pif_rc_serial
run-test_pif_nor_flash_ext: run-test_pif_nor_flash
run-test_pif_nor_flash_fast: run-test_pif_nor_flash_ext
run-test_pif_spi: run-test_pif_nor_flash_fast
run-test_pif_sd_spi: run-test_pif_spi
run-test_pif_sd_sdio: run-test_pif_sd_spi
run-test_pif_fat_locate: run-test_pif_sd_sdio
run-test_pif_printf: run-test_pif_sd_sdio
run-test_pif_printf_nofloat: run-test_pif_printf
run-test_pif_ring_buffer_nolock: run-test_pif_printf_nofloat
run-test_pif_modbus_slave_min: run-test_pif_ring_buffer_nolock
run-test_pif_task_manager_nort: run-test_pif_modbus_slave_min
run-test_pif_crc: run-test_pif_task_manager_nort
run-test_pif_pid_control_cs: run-test_pif_crc
run-test_pif_motion_profile: run-test_pif_pid_control_cs
run-test_pif_sound_level: run-test_pif_motion_profile
run-test_pif_sound_tone: run-test_pif_sound_level
run-test_pif_crc_table: run-test_pif_sound_tone
run-test_pif_keypad: run-test_pif_crc_table
run-test_pif_joystick: run-test_pif_keypad
run-test_pif_joystick_min: run-test_pif_joystick
run-test_pif_vs1838b: run-test_pif_joystick_min
run-test_pif_vs1838b_min: run-test_pif_vs1838b
run-test_pif_menu_key: run-test_pif_vs1838b_min
run-test_pif_menu_control: run-test_pif_menu_key
run-test_pif_menu_control_min: run-test_pif_menu_control
run-test_pif_menu_control_list: run-test_pif_menu_control_min
run-test_pif_menu_control_edit: run-test_pif_menu_control_list
run-test_pif_menu_text: run-test_pif_menu_control_edit
run-test_pif_log: run-test_pif_menu_text
run-test_pif_log_cmd: run-test_pif_log
run-test_pif_encoding: run-test_pif_log_cmd
run-test_pif_rtc: run-test_pif_encoding
run-test_pif_rtt: run-test_pif_rtc
run-test_pif_usb_cdc: run-test_pif_rtt
run-test_pif_usb_cdc_tinyusb: run-test_pif_usb_cdc
run-test_pif_msp: run-test_pif_usb_cdc_tinyusb
run-test_pif_msp_v2: run-test_pif_msp
run-test_pif_msp_v2_table: run-test_pif_msp_v2
run-test_pif_multicore: run-test_pif_msp_v2_table
run-test_pif_log_mc: run-test_pif_multicore
run-test_pif_cs_mc: run-test_pif_log_mc

$(addprefix run-, $(NAMES)): run-%: $(BUILD)/%$(EXE)
	$(call RUN,$<)

$(BUILD)/test_pif_bst$(EXE): core/test_pif_bst.c $(ROOT)/source/core/pif_bst.c | $(BUILD)
	$(CC) $(CFLAGS) $(INC) $^ -o $@

$(BUILD)/test_pif_bst_key8$(EXE): core/test_pif_bst.c $(ROOT)/source/core/pif_bst.c | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_BST_KEY=8 $(INC) $^ -o $@

$(BUILD)/test_pif_ring_buffer$(EXE): core/test_pif_ring_buffer.c $(ROOT)/source/core/pif_ring_buffer.c \
                                    $(ROOT)/include/core/pif_ring_buffer.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_USE_RING_BUFFER_LOCK $(INC) $(filter %.c,$^) -o $@

$(BUILD)/test_pif_ring_data$(EXE): core/test_pif_ring_data.c $(ROOT)/source/core/pif_ring_data.c \
                                  $(ROOT)/include/core/pif_ring_data.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) $(filter %.c,$^) -o $@

$(BUILD)/test_pif_ring_record$(EXE): core/test_pif_ring_record.c $(ROOT)/source/core/pif_ring_record.c \
                                    $(ROOT)/include/core/pif_ring_record.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) $(filter %.c,$^) -o $@

$(BUILD)/test_pif_sequence$(EXE):core/test_pif_sequence.c $(ROOT)/source/core/pif_sequence.c \
                                 $(ROOT)/include/core/pif_sequence.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) $(filter %.c,$^) -o $@

$(BUILD)/test_pif_multicore$(EXE): $(MC_SRC) $(MC_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(MC_INC) $(MC_SRC) -o $@

$(BUILD)/test_pif_log_mc$(EXE): $(MC_LOG_SRC) $(MC_LOG_DEP) | $(BUILD)
	$(CC) $(CFLAGS) $(MC_INC) $(MC_LOG_SRC) -o $@

$(BUILD)/test_pif_timer$(EXE): $(TIMER_SRC) $(TIMER_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(TIMER_SRC) -o $@

$(BUILD)/test_pif_pwm_gen$(EXE): $(PWM_GEN_SRC) $(PWM_GEN_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(PWM_GEN_SRC) -o $@

$(BUILD)/test_pif_collect_signal$(EXE): $(CS_SRC) $(CS_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_COLLECT_SIGNAL -DPIF_COLLECT_SIGNAL_SEQUENCE $(INC) $(CS_SRC) -o $@

# The same test built for two cores, so the per-core buffers and the refusals of 7.1 are covered too.
$(BUILD)/test_pif_cs_mc$(EXE): $(CS_SRC) $(CS_MC_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_COLLECT_SIGNAL -DPIF_COLLECT_SIGNAL_SEQUENCE $(MC_INC) $(CS_SRC) -o $@

$(BUILD)/test_pif_gpio$(EXE): $(GPIO_SRC) $(GPIO_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(GPIO_SRC) -o $@

$(BUILD)/test_pif_gpio_cs$(EXE): $(GPIO_SRC) $(GPIO_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_COLLECT_SIGNAL -DPIF_COLLECT_SIGNAL_GPIO -DPIF_COLLECT_SIGNAL_UART $(INC) $(GPIO_SRC) \
		$(GPIO_CS_SRC) -o $@

# Without PIF_COLLECT_SIGNAL_GPIO the gpio stays out of the collector while the collector itself is built.
$(BUILD)/test_pif_gpio_cs_off$(EXE): $(GPIO_SRC) $(GPIO_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_COLLECT_SIGNAL $(INC) $(GPIO_SRC) $(GPIO_CS_SRC) -o $@

$(BUILD)/test_pif_can$(EXE): $(CAN_SRC) $(CAN_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(CAN_SRC) -o $@

$(BUILD)/test_pif_can_stream$(EXE): $(CAN_STREAM_SRC) $(CAN_STREAM_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(CAN_STREAM_SRC) -o $@

$(BUILD)/test_pif_device_reg$(EXE): $(DEVICE_REG_SRC) $(DEVICE_REG_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(DEVICE_REG_SRC) -o $@

$(BUILD)/test_pif_ubx_ddc_stream$(EXE): $(UBX_DDC_SRC) $(UBX_DDC_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(UBX_DDC_SRC) -o $@

$(BUILD)/test_pif_gps$(EXE): $(GPS_SRC) $(GPS_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(GPS_SRC) -o $@

$(BUILD)/test_pif_gps_ublox$(EXE): $(UBLOX_SRC) $(UBLOX_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(UBLOX_SRC) -o $@

$(BUILD)/test_pif_spi_fd_stream$(EXE): $(SPI_FD_SRC) $(SPI_FD_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SPI_FD_SRC) -o $@

# PIF_USE_UART_FLOW_CONTROL and PIF_USE_UART_DIRECTION put the flow control and the RS-485 direction of the UART in.
$(BUILD)/test_pif_transport$(EXE): $(TRANSPORT_SRC) $(TRANSPORT_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_UART_FLOW_CONTROL -DPIF_USE_UART_DIRECTION $(INC) $(TRANSPORT_SRC) -o $@

$(BUILD)/test_pif_transport_min$(EXE): $(TRANSPORT_SRC) $(TRANSPORT_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(TRANSPORT_SRC) -o $@

$(BUILD)/test_pif_pulse$(EXE): $(PULSE_SRC) $(ROOT)/include/sensor/pif_pulse.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(PULSE_SRC) -o $@

$(BUILD)/test_pif_quad_encoder$(EXE): $(QUAD_ENCODER_SRC) $(ROOT)/include/sensor/pif_quad_encoder.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(QUAD_ENCODER_SRC) -o $@

$(BUILD)/test_pif_sensor$(EXE): $(SENSOR_SRC) $(SENSOR_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SENSOR_SRC) -o $@

$(BUILD)/test_pif_sensor_modulated$(EXE): $(SENSOR_MODULATED_SRC) $(SENSOR_MODULATED_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SENSOR_MODULATED_SRC) -o $@

# The wait after the reset of a device is taken out: nothing advances the clock while a host test blocks.
$(BUILD)/test_pif_ms5611$(EXE): $(MS5611_SRC) $(MS5611_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_MS5611_RESET_DELAY_MS=0 $(INC) $(MS5611_SRC) -o $@

$(BUILD)/test_pif_hmc5883$(EXE): $(HMC5883_SRC) $(HMC5883_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(HMC5883_SRC) -o $@

# The waits of the reset and of a mode change are taken out: nothing advances the clock while a host
# test blocks.
$(BUILD)/test_pif_ak8963$(EXE): $(AK8963_SRC) $(AK8963_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_AK8963_RESET_DELAY_MS=0 -DPIF_AK8963_MODE_DELAY_US=0 \
		$(INC) $(AK8963_SRC) -o $@

$(BUILD)/test_pif_gy86$(EXE): $(GY86_SRC) $(GY86_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_MPU60X0_RESET_DELAY_MS=0 -DPIF_GY86_BYPASS_DELAY_MS=0 \
		-DPIF_MS5611_RESET_DELAY_MS=0 $(INC) $(GY86_SRC) -o $@

# The waits of the setup are taken out: nothing advances the clock while a host test blocks, so each power
# mode and each write to the magnetometer die is asked about once.
$(BUILD)/test_pif_sen0252$(EXE): $(SEN0252_SRC) $(SEN0252_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_BMX160_RESET_DELAY_MS=0 -DPIF_BMX160_PMU_TIMEOUT_MS=0 \
		-DPIF_BMX160_PMU_POLL_MS=0 -DPIF_BMX160_MAG_DELAY_MS=0 -DPIF_BMP388_RESET_DELAY_MS=0 \
		$(INC) $(SEN0252_SRC) -o $@
$(BUILD)/test_pif_gy91$(EXE): $(GY91_SRC) $(GY91_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_MPU6500_RESET_DELAY_MS=0 -DPIF_AK8963_RESET_DELAY_MS=0 \
		-DPIF_AK8963_MODE_DELAY_US=0 $(INC) $(GY91_SRC) -o $@


# The waits of the setup are taken out: nothing advances the clock while a host test blocks, so the device is
# asked once and the setup gives up if it is not ready.
$(BUILD)/test_pif_vl53l1x$(EXE): $(VL53L1X_SRC) $(VL53L1X_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_VL53L1X_BOOT_TIMEOUT_MS=0 -DPIF_VL53L1X_CALIBRATION_TIMEOUT_MS=0 \
		$(INC) $(VL53L1X_SRC) -o $@

# Every wait of the driver is taken out: nothing advances the clock while a host test blocks, so a wait that
# was left in would never end. What the driver does between the waits is what there is to test.
$(BUILD)/test_pif_pmw3901$(EXE): $(PMW3901_SRC) $(PMW3901_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_PMW3901_RESET_DELAY_MS=0 -DPIF_PMW3901_SETUP_WAIT1_MS=0 \
		-DPIF_PMW3901_SETUP_WAIT2_MS=0 -DPIF_PMW3901_TSRAD_US=0 -DPIF_PMW3901_TSCLK_NCS_US=0 \
		-DPIF_PMW3901_TSWW_US=0 -DPIF_PMW3901_TSRR_US=0 $(INC) $(PMW3901_SRC) -o $@

$(BUILD)/test_pif_rc522$(EXE): $(RC522_SRC) $(RC522_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(RC522_SRC) -o $@

$(BUILD)/test_pif_noise_filter$(EXE): $(NOISE_FILTER_SRC) $(NOISE_FILTER_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(NOISE_FILTER_SRC) -o $@

$(BUILD)/test_pif_sound_level$(EXE): $(SOUND_LEVEL_SRC) $(SOUND_LEVEL_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SOUND_LEVEL_SRC) -o $@

$(BUILD)/test_pif_sound_tone$(EXE): $(SOUND_TONE_SRC) $(SOUND_TONE_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SOUND_TONE_SRC) -o $@

$(BUILD)/test_pif_task_manager$(EXE): $(TASK_SRC) $(TASK_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_BLOCK_TIME -DPIF_USE_TASK_REALTIME $(INC) $(TASK_SRC) -o $@

$(BUILD)/test_pif_solenoid$(EXE): $(SOLENOID_SRC) $(ROOT)/include/actuator/pif_solenoid.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SOLENOID_SRC) -o $@

# The signals pull in pif_log.c and what it needs, as for test_pif_gpio_cs. The largest count
# checks the longest signal names.
$(BUILD)/test_pif_solenoid_cs$(EXE): $(SOLENOID_SRC) $(GPIO_CS_SRC) $(ROOT)/include/actuator/pif_solenoid.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_COLLECT_SIGNAL -DPIF_COLLECT_SIGNAL_SOLENOID -DPIF_COLLECT_SIGNAL_UART -DPIF_SOLENOID_MAX_COUNT=255 \
		$(INC) $(SOLENOID_SRC) $(GPIO_CS_SRC) -o $@

$(BUILD)/test_pif_servo$(EXE): $(SERVO_SRC) $(ROOT)/include/actuator/pif_servo.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SERVO_SRC) -o $@

# The signals pull in pif_log.c and what it needs, as for test_pif_solenoid_cs.
$(BUILD)/test_pif_servo_cs$(EXE): $(SERVO_SRC) $(GPIO_CS_SRC) $(ROOT)/include/actuator/pif_servo.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_COLLECT_SIGNAL -DPIF_COLLECT_SIGNAL_SERVO -DPIF_COLLECT_SIGNAL_UART \
		$(INC) $(SERVO_SRC) $(GPIO_CS_SRC) -o $@

$(BUILD)/test_pif_dshot$(EXE): $(DSHOT_SRC) $(ROOT)/include/actuator/motor/pif_dshot.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(DSHOT_SRC) -o $@

# The signals of the command queue, which pull in pif_log.c as for test_pif_servo_cs.
$(BUILD)/test_pif_dshot_cs$(EXE): $(DSHOT_SRC) $(GPIO_CS_SRC) $(ROOT)/include/actuator/motor/pif_dshot.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_COLLECT_SIGNAL -DPIF_COLLECT_SIGNAL_DSHOT -DPIF_COLLECT_SIGNAL_UART \
		$(INC) $(DSHOT_SRC) $(GPIO_CS_SRC) -o $@

# The channels of a controller on the collect signal without its VCD output, as a backend uses it.
PID_CS_SRC := control/test_pif_pid_control_cs.c               $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c               pif_task_manager.c) $(ROOT)/source/monitor/pif_collect_signal.c $(ROOT)/source/control/pif_pid_control.c
$(BUILD)/test_pif_pid_control_cs$(EXE): $(PID_CS_SRC) $(ROOT)/include/control/pif_pid_control.h 		$(ROOT)/include/monitor/pif_collect_signal.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_COLLECT_SIGNAL -DPIF_COLLECT_SIGNAL_NO_VCD -DPIF_COLLECT_SIGNAL_PID_CONTROL 		$(INC) $(PID_CS_SRC) -o $@

MOTION_PROFILE_SRC := control/test_pif_motion_profile.c $(addprefix $(ROOT)/source/core/, pif.c \
                      pif_obj_array.c pif_task.c pif_task_manager.c) $(ROOT)/source/control/pif_motion_profile.c
$(BUILD)/test_pif_motion_profile$(EXE): $(MOTION_PROFILE_SRC) $(ROOT)/include/control/pif_motion_profile.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(MOTION_PROFILE_SRC) -o $@

$(BUILD)/test_pif_dot_matrix$(EXE): $(DOT_MATRIX_SRC) $(ROOT)/include/display/pif_dot_matrix.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(DOT_MATRIX_SRC) -o $@

$(BUILD)/test_pif_fnd$(EXE): $(FND_SRC) $(ROOT)/include/display/pif_fnd.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(FND_SRC) -o $@

$(BUILD)/test_pif_led$(EXE): $(LED_SRC) $(ROOT)/include/display/pif_led.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(LED_SRC) -o $@

# The startup sequence waits for the charge pump of the panel, which no clock runs for on the host.
$(BUILD)/test_pif_ssd1306$(EXE): $(SSD1306_SRC) $(addprefix $(ROOT)/include/display/, pif_ssd1306.h pif_graphics.h) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_SSD1306_BEGIN_DELAY_MS=0 $(INC) $(SSD1306_SRC) -o $@

$(BUILD)/test_pif_graphics$(EXE): $(GRAPHICS_SRC) $(ROOT)/include/display/pif_graphics.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(GRAPHICS_SRC) -o $@

$(BUILD)/test_pif_tft_lcd$(EXE): $(TFT_LCD_SRC) $(ROOT)/include/display/pif_tft_lcd.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(TFT_LCD_SRC) -o $@

$(BUILD)/test_pif_max7456$(EXE): $(MAX7456_SRC) $(MAX7456_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(MAX7456_SRC) -o $@

# The same tests with the font of the library left out, where only a font of the application draws text.
$(BUILD)/test_pif_graphics_nofont$(EXE): $(GRAPHICS_SRC) $(ROOT)/include/display/pif_graphics.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_GRAPHICS_NO_DEFAULT_FONT $(INC) $(GRAPHICS_SRC) -o $@

$(BUILD)/test_pif_modbus$(EXE): $(MODBUS_SRC) $(MODBUS_DEP) | $(BUILD)
	$(CC) $(CFLAGS) $(MODBUS_SLAVE_ALL) $(INC) $(MODBUS_SRC) -o $@

$(BUILD)/test_pif_modbus_nolog$(EXE): $(MODBUS_SRC) $(MODBUS_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(MODBUS_SLAVE_ALL) $(INC) $(MODBUS_SRC) -o $@

$(BUILD)/test_pif_rc_serial$(EXE): $(RC_SERIAL_SRC) $(RC_SERIAL_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(RC_SERIAL_SRC) -o $@

$(BUILD)/test_pif_nor_flash$(EXE): $(NOR_FLASH_SRC) $(NOR_FLASH_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(NOR_FLASH_SRC) -o $@

# The same device past 16MB, where the extended address register names the bank.
$(BUILD)/test_pif_nor_flash_ext$(EXE): $(NOR_FLASH_SRC) $(NOR_FLASH_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_NOR_FLASH_EXTENDED_ADDRESS $(INC) $(NOR_FLASH_SRC) -o $@

# The same device on a bus faster than the plain read command is rated at, which is what makes the driver read
# with the fast read command: the clock is given, not the option, so this is the define working it out.
$(BUILD)/test_pif_nor_flash_fast$(EXE): $(NOR_FLASH_SRC) $(NOR_FLASH_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_NOR_FLASH_SPI_HZ=104000000UL $(INC) $(NOR_FLASH_SRC) -o $@

$(BUILD)/test_pif_fat_locate$(EXE): $(FAT_LOCATE_SRC) $(FAT_LOCATE_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(FAT_LOCATE_SRC) -o $@

$(BUILD)/test_pif_spi$(EXE): $(SPI_SRC) $(SPI_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SPI_SRC) -o $@

$(BUILD)/test_pif_sd_spi$(EXE): $(SD_SPI_SRC) $(SD_SPI_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SD_SPI_SRC) -o $@

$(BUILD)/test_pif_sd_sdio$(EXE): $(SD_SDIO_SRC) $(SD_SDIO_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(SD_SDIO_SRC) -o $@

# A module built with its least features, or with only some of the PIF_USE_ options, against the tests of the
# full one.
$(BUILD)/test_pif_printf$(EXE): $(PRINTF_SRC) $(ROOT)/include/core/pif.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_PRINTF_FLOAT $(INC) $(PRINTF_SRC) -o $@

$(BUILD)/test_pif_printf_nofloat$(EXE): $(PRINTF_SRC) $(ROOT)/include/core/pif.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(PRINTF_SRC) -o $@

$(BUILD)/test_pif_ring_buffer_nolock$(EXE): core/test_pif_ring_buffer.c $(ROOT)/source/core/pif_ring_buffer.c \
                                           $(ROOT)/include/core/pif_ring_buffer.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(filter %.c,$^) -o $@

$(BUILD)/test_pif_modbus_slave_min$(EXE): $(MODBUS_SRC) $(MODBUS_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_MODBUS_SLAVE_INPUT_REGISTERS -DPIF_USE_MODBUS_SLAVE_HOLDING_REGISTERS \
		$(INC) $(MODBUS_SRC) -o $@

$(BUILD)/test_pif_task_manager_nort$(EXE): $(TASK_SRC) $(TASK_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_BLOCK_TIME $(INC) $(TASK_SRC) -o $@

.PHONY: run-test_pif_littlefs
run-test_pif_littlefs: $(BUILD)/test_pif_littlefs$(EXE)
	$(call RUN,$<)

$(BUILD)/test_pif_littlefs$(EXE): $(LITTLEFS_SRC) $(LITTLEFS_DEP) | $(BUILD)
	$(if $(LFS_DIR),,$(error LFS_DIR has to name the directory of littlefs))
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_LITTLEFS -DLFS_NO_DEBUG -DLFS_NO_WARN -DLFS_NO_ERROR $(INC) -I$(LFS_DIR) $(LITTLEFS_SRC) -o $@

$(BUILD):
	$(call MKDIR,$(BUILD))

clean:
	$(call RMDIR,$(BUILD))

$(BUILD)/test_pif_crc$(EXE): $(CRC_SRC) $(ROOT)/include/core/pif.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(CRC_SRC) -o $@

$(BUILD)/test_pif_crc_table$(EXE): $(CRC_SRC) $(ROOT)/include/core/pif.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_CRC8_SMBUS_TABLE -DPIF_USE_CRC8_DVB_S2_TABLE $(INC) $(CRC_SRC) -o $@

# pif_msp without a transport or a timer: MSPv1 only, then with PIF_USE_MSP_V2, then with the CRC table.
MSP_SRC := protocol/test_pif_msp.c $(ROOT)/source/protocol/pif_msp.c $(ROOT)/source/communication/pif_transport.c $(addprefix $(ROOT)/source/core/, pif.c \
               pif_obj_array.c pif_ring_buffer.c pif_task.c pif_task_manager.c)
MSP_DEP := $(ROOT)/include/protocol/pif_msp.h
MSP_FLAGS := -DPIF_NO_LOG -DPIF_MSP_RECEIVE_TIMEOUT=0

$(BUILD)/test_pif_msp$(EXE): $(MSP_SRC) $(MSP_DEP) | $(BUILD)
	$(CC) $(CFLAGS) $(MSP_FLAGS) $(INC) $(MSP_SRC) -o $@

$(BUILD)/test_pif_msp_v2$(EXE): $(MSP_SRC) $(MSP_DEP) | $(BUILD)
	$(CC) $(CFLAGS) $(MSP_FLAGS) -DPIF_USE_MSP_V2 $(INC) $(MSP_SRC) -o $@

$(BUILD)/test_pif_msp_v2_table$(EXE): $(MSP_SRC) $(MSP_DEP) | $(BUILD)
	$(CC) $(CFLAGS) $(MSP_FLAGS) -DPIF_USE_MSP_V2 -DPIF_USE_CRC8_DVB_S2_TABLE $(INC) $(MSP_SRC) -o $@

$(BUILD)/test_pif_keypad$(EXE): $(KEYPAD_SRC) $(KEYPAD_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(KEYPAD_SRC) -o $@

$(BUILD)/test_pif_joystick$(EXE): $(JOYSTICK_SRC) $(JOYSTICK_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_JOYSTICK_KEY_HOOK $(INC) $(JOYSTICK_SRC) -o $@

# The same source without the key hook, which is what a product that reads the stick as an axis builds.
$(BUILD)/test_pif_joystick_min$(EXE): $(JOYSTICK_SRC) $(JOYSTICK_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(JOYSTICK_SRC) -o $@

$(BUILD)/test_pif_vs1838b$(EXE): $(VS1838B_SRC) $(VS1838B_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_VS1838B_RAW -DPIF_USE_VS1838B_KEY_HOOK $(INC) $(VS1838B_SRC) -o $@

# The same source with neither option, which is what a product that only reads the frames builds.
$(BUILD)/test_pif_vs1838b_min$(EXE): $(VS1838B_SRC) $(VS1838B_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(VS1838B_SRC) -o $@

$(BUILD)/test_pif_menu_key$(EXE): $(MENU_KEY_SRC) $(MENU_KEY_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(MENU_KEY_SRC) -o $@

$(BUILD)/test_pif_menu_control$(EXE): $(MENU_CTRL_SRC) $(MENU_CTRL_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_MENU_MEMORY -DPIF_USE_MENU_LIST -DPIF_USE_MENU_EDIT \
		$(INC) $(MENU_CTRL_SRC) -o $@

# The same source over the profiles that matter: none of the options, which is what a product builds unless
# it asks; the list alone, which is the shape of a panel of several rows; and the editor alone, which is the
# shape of a two-row display. Every test says which options it needs, so each build runs what it can. All
# eight combinations would say little more than these four, and cost twice over.
$(BUILD)/test_pif_menu_control_min$(EXE): $(MENU_CTRL_SRC) $(MENU_CTRL_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(MENU_CTRL_SRC) -o $@

$(BUILD)/test_pif_menu_control_list$(EXE): $(MENU_CTRL_SRC) $(MENU_CTRL_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_MENU_LIST $(INC) $(MENU_CTRL_SRC) -o $@

$(BUILD)/test_pif_menu_control_edit$(EXE): $(MENU_CTRL_SRC) $(MENU_CTRL_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_MENU_EDIT $(INC) $(MENU_CTRL_SRC) -o $@

$(BUILD)/test_pif_menu_text$(EXE): $(MENU_TEXT_SRC) $(MENU_TEXT_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(MENU_TEXT_SRC) -o $@

$(BUILD)/test_pif_rtc$(EXE): $(RTC_SRC) $(RTC_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(RTC_SRC) -o $@

$(BUILD)/test_pif_log$(EXE): $(LOG_SRC) $(ROOT)/include/core/pif_log.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) $(LOG_SRC) -o $@

$(BUILD)/test_pif_log_cmd$(EXE): $(LOG_SRC) $(ROOT)/include/core/pif_log.h | $(BUILD)
	$(CC) $(CFLAGS) -Wno-date-time -DPIF_LOG_COMMAND $(INC) $(LOG_SRC) -o $@

$(BUILD)/test_pif_encoding$(EXE): codec/test_pif_encoding.c $(ROOT)/source/codec/pif_encoding.c $(ROOT)/include/codec/pif_encoding.h | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) codec/test_pif_encoding.c $(ROOT)/source/codec/pif_encoding.c -o $@

$(BUILD)/test_pif_rtt$(EXE): $(RTT_SRC) $(RTT_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_SEGGER_RTT $(INC) -Icommunication/fake $(RTT_SRC) -o $@

$(BUILD)/test_pif_usb_cdc$(EXE): $(USB_CDC_SRC) $(USB_CDC_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG $(INC) $(USB_CDC_SRC) -o $@

$(BUILD)/test_pif_usb_cdc_tinyusb$(EXE): $(USB_CDC_SRC) $(USB_CDC_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DPIF_NO_LOG -DPIF_USE_TINYUSB $(INC) -Icommunication/fake $(USB_CDC_SRC) -o $@
