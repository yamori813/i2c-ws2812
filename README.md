# I2C to WS2812 bridge

A PlatformIO firmware project that turns an NXP LPC810 microcontroller into an I2C-controlled WS2812 LED driver. It exposes I2C address `0x40`, accepts 21 bytes for seven LEDs in GRB format, and drives the LEDs through GPIO timing.

## Hardware

- NXP LPC810 (LPC81x) MCU
- Seven WS2812 LEDs
- I2C bus
- WS2812 data line: `PIO0_1`
- I2C SDA: `PIO0_0`
- I2C SCL: `PIO0_4`

## I2C protocol

The firmware operates as an I2C slave at address `0x40`.

Send exactly 21 bytes in this order:

```text
LED 1 G, LED 1 R, LED 1 B,
LED 2 G, LED 2 R, LED 2 B,
...
LED 7 G, LED 7 R, LED 7 B
```

After the complete buffer is received, the LPC810 refreshes all connected LEDs.

## Requirements

- [PlatformIO](https://platformio.org/)
- LPC810-compatible programmer
- I2C master device

## Build

```bash
git clone https://github.com/yamori813/i2c-ws2812.git
cd i2c-ws2812
pio run
```

To compile and upload:

```bash
pio run --target upload
```

The project uses:

- Platform: `nxplpc`
- Board: `lpc810`
- Toolchain: `gcc-arm-none-eabi@1.70201.0`
- CPU frequency: 30 MHz
- Custom linker script: `lpc810.ld`

## Project structure

```text
src/
  main.c       Clock, I2C, GPIO, and WS2812 control
  startup.c    Cortex-M0+ vector table and reset initialization

.github/
  workflows/
    ci.yml     PlatformIO build workflow

include/       Project headers
lib/           Private PlatformIO libraries
test/          Reserved for PlatformIO tests
platformio.ini PlatformIO and LPC810 build configuration
lpc810.ld      4 KB flash / 1 KB RAM memory layout
```

## How it works

`main()` initializes the LPC810 clock, pin routing, GPIO, and I2C slave peripheral. The I2C interrupt handler fills `led_buf`, a 21-byte GRB buffer. Once all bytes arrive, `ws2812_show()` disables interrupts and generates WS2812-compatible pulse timing on `PIO0_1` using inline assembly.

The linker places executable code and read-only data in 4 KB flash and initialized or zeroed data in 1 KB RAM.

## CI

The GitHub Actions workflow installs PlatformIO and runs:

```bash
platformio run
```

## Notes

- There are currently no source files in `include/`, `lib/`, or `test/`; their contents contain only PlatformIO template documentation.
- No unit tests are currently implemented.
- The firmware currently has a fixed LED count of seven.
