# Third-Party Notices

PIF is licensed under BSD-3-Clause, except for the `gpl/` directory, which is
licensed under GPL-3.0-or-later. Some files contain or are derived from code
written by others. This file lists that code, its origin and its license.
Full license texts are in `LICENSES/`.

## GPL-3.0-or-later code (`gpl/`)

The module below contains code derived from a GPL-3.0 flight controller
project. It lives under `gpl/` and is distributed under GPL-3.0-or-later.

| File | Derived from |
| --- | --- |
| `gpl/source/protocol/pif_msp_v2.c` | Betaflight `msp_serial.c` |

`pif_gps`, `pif_gps_nmea` and `pif_gps_ublox` used to be in this list, as modules
derived from Betaflight / Cleanflight / Baseflight `gps.c` and
`gps_conversion.c` and from Baseflight `mw.c`. They were dropped and written
again from NMEA 0183 and from the u-blox UBX protocol specification - the
layout of a sentence with its comma separated fields and its exclusive or
checksum, the field tables of GGA, GLL, GNS, GSV, RMC, TXT, VTG and ZDA, the
`ddmm.mmmm` of a coordinate and the 1852 m of a nautical mile, the UBX frame
with its two sync characters and its 8 bit Fletcher checksum, the class and
message IDs, and the field tables of NAV-POSLLH, NAV-PVT, NAV-SOL, NAV-STATUS,
NAV-SVINFO, NAV-TIMEUTC and NAV-VELNED are the protocols, not code - and they
now live under `include/gps/` and `source/gps/` as BSD-3-Clause. `pif_gps_nmea`
was under `gpl/` only because it depends on `pif_gps`.

`pif_max7456` used to be in this list, as a module derived from Betaflight
`max7456.c`. It was dropped and written again from the MAX7456 datasheet -
the register map, the bit fields, the addressing of the display and character
memories, the auto-increment run and the escape that ends it, the brightness
levels and the waits the chip asks for are the device, not code - and now
lives under `include/display/osd/` and `source/display/osd/` as BSD-3-Clause.

`pif_hmc5883`, `pif_ms5611` and `pif_gy86` used to be in this list, as modules
derived from Baseflight `drv_hmc5883l.c`, `drv_ms5611.c` and `drv_mpu.c`. They
were dropped and written again from the HMC5883L, MS5611-01BA and MPU-6050
datasheets - the register maps and command sets, the gains in LSb per Gauss,
the self test with its bias currents and its nominal levels, the CRC-4 of the
calibration PROM with the example sequence of the datasheet, the conversion
times, the first and second order compensation, and the auxiliary I2C bus of
the MPU-6050 with its bypass and its slave registers are the devices, not code
- and they now live under `include/sensor/` and `source/sensor/` as
BSD-3-Clause. `pif_gy86` was under `gpl/` only because it depends on the other
two.

`pif_dshot` used to be in this list, as a module derived from Betaflight
`dshot.c`, `dshot_command.c`, `dshot_dpwm.c` and `dshot_bitbang_decode.c`. It
was dropped and written again from the DShot, bidirectional DShot and EDT
protocol - the frame and its crc, the bit and pulse timings, the GCR symbols,
the eRPM and EDT encodings and the pauses an ESC wants around a command are
protocol, not code - and now lives under `include/actuator/motor/` and
`source/actuator/motor/` as BSD-3-Clause.

Upstream projects and copyright holders:

- Betaflight - https://github.com/betaflight/betaflight
  Copyright (C) Betaflight and Cleanflight contributors. GPL-3.0-or-later.
- Cleanflight - https://github.com/cleanflight/cleanflight
  Copyright (C) Cleanflight contributors. GPL-3.0-or-later.
- Baseflight - https://github.com/multiwii/baseflight
  Copyright (C) Baseflight contributors. GPL-3.0.
- MultiWii - https://github.com/multiwii/multiwii-firmware
  Copyright (C) MultiWii contributors. GPL-3.0.

## Permissive third-party code (`include/`, `source/`)

### BMI270 configuration file

- File: `source/sensor/imu/pif_bmi270.c` (`maximum_fifo_config_file`)
- Origin: Bosch Sensortec BMI270 Sensor API,
  https://github.com/boschsensortec/BMI270_SensorAPI
- License: BSD-3-Clause

```
Copyright (c) 2020 Bosch Sensortec GmbH. All rights reserved.

BSD-3-Clause

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

### VL53L1X device constants

- Files: `include/sensor/range/pif_vl53l1x.h`, `source/sensor/range/pif_vl53l1x.c`
- Origin: ST VL53L1X ultra lite driver (STSW-IMG009),
  https://www.st.com/en/embedded-software/stsw-img009.html
- License: BSD-3-Clause (`LICENSES/BSD-3-Clause.txt`)
- Copyright (c) STMicroelectronics

ST publishes no register map for the VL53L1X: the datasheet describes the part
but not the registers it is driven through. The register addresses, the
configuration block the device has to be given before it can range, the
settings and the timing budget tables of the two distance modes, and the table
that turns the status of the device into a range status therefore come from
that driver. The driver itself - its structure, its task, its error handling
and everything else in these two files - is written for PIF.

### PMW3901 initialization sequence

- Files: `source/sensor/flow/pif_pmw3901.c`
- Origin: Pimoroni `pmw3901-python`,
  https://github.com/pimoroni/pmw3901-python
- License: MIT (`LICENSES/MIT.txt`)
- Copyright (c) 2018 Pimoroni Ltd.

PixArt publishes no meaning for the registers a PMW3901 has to be given before
it can see anything: the datasheet names them performance optimisation and
leaves it there. The three register lists `pifPmw3901_Init()` writes, the two
reads that choose between the branches of them, the arithmetic on the two
registers one branch writes back, and the waits between them therefore come
from that library. The register map, the motion burst and its fields, and the
driver itself - its structure, its bus handling, its timing, its task and its
error handling - are written for PIF from the PMW3901 datasheet.

### DPS310 driver

- Files: `include/sensor/baro/pif_dps310.h`, `source/sensor/baro/pif_dps310.c`
- Origin: Infineon DPS310 Pressure Sensor Arduino library,
  https://github.com/Infineon/DPS310-Pressure-Sensor
- License: MIT (`LICENSES/MIT.txt`)
- Copyright (c) 2017 Infineon Technologies AG

### BASIC interpreter

- Files: `include/interpreter/pif_basic.h`, `source/interpreter/pif_basic.c`
- Origin: https://github.com/jwillia3/BASIC
- License: MIT (`LICENSES/MIT.txt`)
- Copyright 2011 Jerry Williams Jr
