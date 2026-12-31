# PIF

PIF (Platform-independent framework) is a portable C framework for embedded systems.

It helps you keep business logic and reusable modules independent from MCU/board-specific code.

**Manual and API reference: https://slowlybarefoot.github.io/pif/**

## TL;DR

- Keep platform code thin.
- Put reusable logic in PIF modules.
- Connect both sides with `sig*`, `act*`, and `evt*` callbacks.
- Drive periodic signals (for example 1 ms tick) and run tasks in your main loop.

## 5-Minute Quick Start

### 1. Add PIF to your build

Include these directories in your project:

- `include/`
- `source/`

Optionally, for the GPL-3.0 module (MSPv2 over MSPv1):

- `gpl/include/`
- `gpl/source/`

Using any file under `gpl/` makes your firmware subject to the GPL-3.0. See [License](#license).

Native MSPv2 (`$X` frames) needs no GPL module: `PIF_USE_MSP_V2` adds it to the BSD-3-Clause `pif_msp`. Use
`gpl/` `pif_msp_v2` only for MSPv2 over MSPv1, and never together with `PIF_USE_MSP_V2`.

### 2. Create your config header

Start from `include/pif_conf_temp.h` and create `pif_conf.h` in your include path.

Enable only the macros you need for your target. Each module is built with its least features, and a `PIF_USE_`
macro puts one more in: `PIF_USE_PRINTF_FLOAT` for `%f` in the log, `PIF_USE_UART_FLOW_CONTROL` for flow control,
the `PIF_USE_MODBUS_SLAVE_` macros for the functions a Modbus slave answers, and so on. The template lists them all.

### 3. Implement platform hooks

Provide platform-specific functions used by selected modules, such as:

- high-resolution timer callback
- GPIO access callbacks
- communication transport callbacks (UART/SPI/I2C, etc.)

### 4. Initialize core

Split the startup into two parts, as the examples in [pif-example](https://github.com/SlowlyBarefoot/pif-example) do:

- `port_main.c` holds everything that depends on the board: the HAL or Arduino calls, the `act*` callbacks and
  the interrupt handlers. `portSetup()` starts PIF and the objects that touch the hardware.
- `app_main.c` holds the application. `appSetup()` uses only PIF objects, so it moves to another board unchanged.
- `app_port.h` is shared by both: the sizes and the objects that the port makes and the application uses.

`app_port.h`:

```c
#ifndef APP_PORT_H
#define APP_PORT_H

#include "core/pif_task_manager.h"
#include "display/pif_led.h"

#define TASK_SIZE       4

extern PifLed g_led_l;

uint32_t actTimer1us();

BOOL portSetup();
BOOL appSetup();

#endif
```

`port_main.c`:

```c
#include "app_port.h"

PifLed g_led_l;

uint32_t actTimer1us()
{
    return platform_micros();                       // Free-running 1 us counter of the board
}

static void actLedLState(PifId id, uint32_t state)
{
    (void)id;
    platform_write_led(state & 1);                  // Drive the LED pin
}

BOOL portSetup()
{
    if (!pifTaskManager_Init(TASK_SIZE, 0)) return FALSE;

    if (!pifLed_Init(&g_led_l, PIF_ID_AUTO, 1, actLedLState)) return FALSE;
    return TRUE;
}
```

`app_main.c`:

```c
#include "app_port.h"

BOOL appSetup()
{
    if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;     // Blink every 500 ms
    pifLed_SBlinkOn(&g_led_l, 1 << 0);
    return TRUE;
}
```

### 5. Drive periodic signals and tasks

`main()` starts PIF, which runs `portSetup()` and then `appSetup()`, then runs the tasks forever. When either
setup fails, `pif_Init()` ends PIF again and returns FALSE:

```c
#include "app_port.h"

int main(void)
{
    // Board and clock initialization of the platform

    if (!pif_Init(actTimer1us, portSetup, appSetup)) return -1;

    while (1) {
        pifTaskManager_Loop();
    }
    return 0;
}
```

The time base of PIF advances with `pif_sigTimer1ms()`, called every 1 ms, usually from a timer interrupt in
`port_main.c`. A `PifTimerManager` gets its tick there too:

```c
void platform_timer_1ms_interrupt(void)
{
    pif_sigTimer1ms();
    // pifTimerManager_sigTick(&g_timer_1ms);       // When the board has a PifTimerManager
}
```

## Build and Integration Examples

This repository does not include a single official build script because integration is usually done from your firmware project.

### GCC (manual compile) example

Use this when you want a quick local compile test:

```bash
gcc -std=c11 -Iinclude -c source/core/pif.c -o build/pif.o
```

To compile with more modules, add additional source files from `source/`:

```bash
gcc -std=c11 -Iinclude \
  -c source/core/pif.c \
  -c source/core/pif_task.c \
  -c source/storage/pif_nor_flash.c
```

### CMake integration example

In your firmware project `CMakeLists.txt`, add PIF as a library:

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_firmware C)

set(PIF_ROOT ${CMAKE_CURRENT_LIST_DIR}/third_party/pif)

file(GLOB_RECURSE PIF_SOURCES
    ${PIF_ROOT}/source/*.c
)

add_library(pif STATIC ${PIF_SOURCES})
target_include_directories(pif PUBLIC
    ${PIF_ROOT}/include
)

# Your target
add_executable(app src/main.c)
target_link_libraries(app PRIVATE pif)
```

If you want faster build times, replace `GLOB_RECURSE` with an explicit source list for only the modules you use.

### Optional: littlefs

`storage/pif_littlefs` puts [littlefs](https://github.com/littlefs-project/littlefs) (BSD-3-Clause) on a medium that is read, programmed and erased in blocks of one size. littlefs is not bundled with PIF. To use it, add its `lfs.c` and `lfs_util.c` to your build, put `lfs.h` on the include path, and define `PIF_USE_LITTLEFS` in `pif_conf.h`. Without that macro `pif_littlefs.c` compiles to nothing, so the `GLOB_RECURSE` build above works with or without littlefs.

`pifLittlefs_Init()` takes an area of a medium through three functions and the geometry of the area, so `pif_littlefs` is tied to no driver of its own: an SPI NOR flash driven by `storage/pif_nor_flash`, the flash of the MCU, a QSPI flash driven by the HAL of the vendor, an FRAM, an SD card. The header has both examples, the three one-liners over `pif_nor_flash` and a worked one on the flash of an MCU, with what to watch for there: an area the linker keeps free of code, an erase that runs from RAM or with the interrupts off on a device of one bank, and the some 10,000 erases a page of it takes.

Which storage module fits which media:

| Media | Module |
| --- | --- |
| MCU internal flash, one record such as a settings image | `pif_flash` |
| MCU internal flash, files | `pif_littlefs` over the flash driver of the vendor |
| SPI NOR flash, files | `pif_nor_flash` + `pif_littlefs` (past 16MB with `PIF_USE_NOR_FLASH_EXTENDED_ADDRESS`, above 50MHz with `PIF_USE_NOR_FLASH_FAST_READ`) |
| SD / microSD card | `pif_sd` + `pif_sd_spi` (SPI mode) or `pif_sd_sdio` (SD mode, an SDIO/SDMMC peripheral) |

`storage/pif_sd` is the card as its clients see it: 512-byte sectors, read and written the same whichever bus
the card is wired to. One of the two bus modules fills it in, and a client keeps only the `PifSd *`. SPI mode
needs no more than an SPI port and a chip select; SD mode gives four data lines and a CRC the peripheral checks
by itself, so it is both faster and safer where the board wires it.

## Integration Model

PIF sits between platform code and application code.

1. Platform -> PIF: `sig*` functions (signals/ticks/inputs).
2. PIF -> Platform: callback pointers.
3. Application -> PIF: public API calls.
4. PIF -> Application: `evt*` callbacks.

Callback naming conventions:

- `act*`: PIF requests an action from platform/app code.
- `evt*`: PIF notifies an event.

## Project Layout

- `include/`: public headers grouped by domain (BSD-3-Clause)
- `source/`: implementation files grouped by domain (BSD-3-Clause)
- `gpl/include/`, `gpl/source/`: modules licensed under GPL-3.0-or-later, with the same domain layout
- `LICENSES/`: full license texts referenced by the SPDX headers

Representative domains:

- `core`, `control`, `monitor`, `codec`, `communication`, `protocol`, `sensor`, `input`, `storage`, `rtc`
- `display`, `sound`, `gps`, `filter`, `interpreter`
- `rc`, `actuator`
- `actuator/motor` (`pif_dshot`), `display/osd` (`pif_max7456`), `sensor/rfid` (`pif_rc522`)

## Coding Conventions Used in PIF

Since C has no built-in member visibility, PIF uses naming rules:

- `__name`: private/internal field (do not access outside owner module)
- `_name`: externally read-only field (do not modify directly)

## Example Project

Working example:

- https://github.com/SlowlyBarefoot/pif-example

## Upstream References and Credits

Some modules were influenced by these projects.

### Input

- vs1838b: the NEC infrared frame, written from the published frame timing and not from other code

### Interpreter

- basic: https://github.com/jwillia3/BASIC (Jerry Williams Jr)

### Protocol

- crsf: TBS CRSF protocol specification, https://github.com/tbs-fpv/tbs-crsf-spec (written from the specification)
- ibus: https://github.com/bmelink/IBusBM
- msp: https://github.com/multiwii/baseflight
- msp v2 (`PIF_USE_MSP_V2` of `pif_msp`): MSPv2 protocol specification, https://github.com/iNavFlight/inav/wiki/MSP-V2 (written from the specification)
- sbus: https://github.com/zendes/SBUS
- sumd: https://github.com/Benoit3/Sumd-for-Arduino
- spektrum: https://github.com/SpektrumRC/SRXL2

### Sensor

- bmp280: https://github.com/MartinL1/BMP280_DEV
- bmp280 reference: https://github.com/multiwii/baseflight
- pmw3901: Pimoroni `pmw3901-python`, https://github.com/pimoroni/pmw3901-python, for the initialization sequence PixArt publishes no meaning for; see `THIRD_PARTY_NOTICES.md`
- rc522: NXP MFRC522 data sheet and the ISO/IEC 14443-3 Type A anticollision loop (written from the specifications)
- vl53l1x: ST VL53L1X ultra lite driver (STSW-IMG009), https://www.st.com/en/embedded-software/stsw-img009.html, for the device constants ST publishes nowhere else; see `THIRD_PARTY_NOTICES.md`

### Sound

- buzzer: https://github.com/multiwii/baseflight

### Math and Filter

These modules are written from published formulas, not from other code:

- pif_math (sin, cos, acos polynomials): M. Abramowitz and I. A. Stegun, "Handbook of Mathematical Functions", 4.3.97, 4.4.46
- pif_biquad_filter: R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter coefficients"
- pif_encoding (base-128 varint, zigzag): Protocol Buffers encoding documentation, https://protobuf.dev/programming-guides/encoding/
- pif_sdft: E. Jacobsen and R. Lyons, "The Sliding DFT", IEEE Signal Processing Magazine, 2003
- pif_ahrs: R. Mahony, T. Hamel and J.-M. Pflimlin, "Nonlinear Complementary Filters on the Special Orthogonal Group", IEEE Transactions on Automatic Control, 2008
- pif_pid_control (derivative on measurement, anti-windup by clamping and back-calculation, feedforward): K. J. Åström and T. Hägglund, "Advanced PID Control", ISA, 2006
- pif_motion_profile (trapezoidal profile, replanned from a moving state): L. Biagiotti and C. Melchiorri, "Trajectory Planning for Automatic Machines and Robots", Springer, 2008

## Tools

- `tools/gen_docs.sh`, `tools/gen_docs.cmd` (Windows): build the manual with Doxygen into `docs/build/html`. See `docs/README.md` for how to write pages.

- `tools/gen_huffman_table.py`: generates a `PifHuffmanCode` table for `pif_huffman` from sample files that look like the data to compress. Every byte value gets a code of at most 16 bits.

  ```bash
  tools/gen_huffman_table.py -n g_log_huffman -o log_huffman.c log1.bin log2.bin
  ```

## License

PIF uses two licenses, separated by directory:

| Directory | License |
| --- | --- |
| `include/`, `source/` | BSD-3-Clause (`LICENSE`) |
| `gpl/` | GPL-3.0-or-later (`gpl/LICENSE`) |

Every source file starts with an `SPDX-License-Identifier` line. Files under `include/` and `source/` never include headers from `gpl/`.

- To keep your firmware under BSD-3-Clause terms only, leave `gpl/include` and `gpl/source` out of your build.
- If you build any file from `gpl/`, the resulting firmware must be distributed under the GPL-3.0.

Because `gpl/include` mirrors the domain folders of `include/`, the include strings stay the same (for example `#include "protocol/pif_msp_v2.h"`); only the include path `-Igpl/include` has to be added.

Third-party code and its notices are listed in `THIRD_PARTY_NOTICES.md`.

### License boundary check

`tools/check_license_boundary.sh` checks that every source file has an SPDX line, that `include/` and `source/` stay BSD-3-Clause, that `gpl/` stays GPL-3.0-or-later, and that no file under `include/` or `source/` includes a header that exists only under `gpl/include`. Run it before committing, or enable the bundled pre-commit hook once per clone:

```bash
git config core.hooksPath .githooks
```
