# i2c-tiny-usbasp

Fork of the [i2c-tiny-usb](https://github.com/harbaum/I2C-Tiny-USB) project for use on [USBasp](https://www.fischl.de/usbasp/) hardware.

## Notes

Tested on a cheap (atmega8 based) USBasp V2 board which is available on many selling portals.

This repository contains only the modified firmware with [usbtiny](https://dicks.home.xs4all.nl/avr/usbtiny/) stack.
`firmware/firmware.hex` is a precompiled version you can use to flash your USBasp board.

Modifications done:
- removed all usb stacks excepting usbtiny
- updated usbtiny stack (v1.7) with fast CRC enabled
- two LEDs configured for "USB OK" and "USB TX" notifications
- updated LED on/off control in usbtiny
- removed attiny45 code
- updated USB D+ D- pins to fit USBasp hardware (D+ is PB1, D- is PB0)
- updated I2C pins to fit USBasp hardware (SCL is PB5, SDA is PB4)
- removed all makefiles excepting one for USBasp with atmega8
- updated Makefile to use python3 for check.py
- updated usbtiny makefile to build firmware.hex instead of main.hex
- `make flash` will flash without building, `make fuses` writes the fuses
- data NAK on I2C writes is reported to the host and aborts the transfer

## Compiling the firmware

- Install AVR GCC toolchain. Under Ubuntu/Debian you can use following command: `sudo apt install avr-libc binutils-avr gcc-avr avrdude make`
- clone this repository and change working directory in terminal to `firmware` subfolder
- run `make` to build

## Uploading the firmware

Easiest way to program the USBasp board with the i2c-tiny-usb firmware is to use another USBasp board.

- Bridge the JP2 `Self program` pins of the target USBasp device
- Connect another USBasp device (as programmer) to the target board
- Put the programmer USBasp into USB port of your PC
- run `make fuses` once from `firmware` subfolder to set the fuses of the target USBasp (external 12 MHz crystal)
- run `make flash` from `firmware` subfolder to flash firmware.hex to the target USBasp
- remove JP2 `Self program` bridge

![](images/connection.png)


## Pinout

![](images/isp10.png)

### Pull-ups

The firmware enables the internal pull-ups of the atmega8 on SDA (PB4) and SCL (PB5). They pull to 5 V and are
too weak (30-50 kOhm) for reliable operation. I2C modules and target circuits usually have pull-ups already.
Only when I2C devices are connected directly without their own pull-ups, add pull-ups (e.g. 4.7 kOhm) from SDA
and SCL to VCC on the USBasp board, e.g. soldered directly to the MCU pins:

![](images/pullup.jpg)

The firmware only pulls the lines low, it never drives them high.
With pull-ups to 3.3 V in the target circuit normally no level shifter is needed.
On most USBasp boards the 3.3 V jumper only switches the VCC pin of the ISP header, while the MCU stays at 5 V.

## Testing (Linux)

- Connect the flashed USBasp device to your linux machine
- install `i2c-tools` package (e.g. `sudo apt install i2c-tools`)
- run `i2cdetect -l`, i2c-tiny-usb interface should be listed

![](images/i2cdetect.png)
