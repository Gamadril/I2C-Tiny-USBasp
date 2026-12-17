/* Name: main.c
 * Project: i2c-tiny-usb
 * Author: Till Harbaum
 * Copyright: (c) 2005 by Till Harbaum <till@harbaum.org>
 * License: GPL
 */

#include <string.h>

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#include <avr/wdt.h>

#include <util/delay.h>

#include "usb.h"
#include "def.h"       // usbtiny config and USB port macros

/* commands from USB, must e.g. match command ids in kernel driver */
#define CMD_ECHO       0
#define CMD_GET_FUNC   1
#define CMD_SET_DELAY  2
#define CMD_GET_STATUS 3

#define CMD_I2C_IO     4
#define CMD_I2C_BEGIN  1  // flag for I2C_IO
#define CMD_I2C_END    2  // flag for I2C_IO

/* linux kernel flags */
#define I2C_M_RD       0x01

/* functionality reported to the kernel (linux/i2c.h) */
#define I2C_FUNC_I2C                        0x00000001
#define I2C_FUNC_SMBUS_QUICK                0x00010000
#define I2C_FUNC_SMBUS_BYTE                 0x00060000
#define I2C_FUNC_SMBUS_BYTE_DATA            0x00180000
#define I2C_FUNC_SMBUS_WORD_DATA            0x00600000
#define I2C_FUNC_SMBUS_PROC_CALL            0x00800000
#define I2C_FUNC_SMBUS_WRITE_BLOCK_DATA     0x02000000
#define I2C_FUNC_SMBUS_I2C_BLOCK            0x0c000000
#define I2C_FUNC_SMBUS_WRITE_BLOCK_DATA_PEC 0x80000000

const unsigned long func PROGMEM = I2C_FUNC_I2C |
                                   I2C_FUNC_SMBUS_QUICK |
                                   I2C_FUNC_SMBUS_BYTE |
                                   I2C_FUNC_SMBUS_BYTE_DATA |
                                   I2C_FUNC_SMBUS_WORD_DATA |
                                   I2C_FUNC_SMBUS_PROC_CALL |
                                   I2C_FUNC_SMBUS_WRITE_BLOCK_DATA |
                                   I2C_FUNC_SMBUS_WRITE_BLOCK_DATA_PEC |
                                   I2C_FUNC_SMBUS_I2C_BLOCK;

/* ------------------------------------------------------------------------- */
#define DEFAULT_DELAY 10  // default 10us (100khz)
static unsigned short clock_delay  = DEFAULT_DELAY;
static unsigned short clock_delay2 = DEFAULT_DELAY/2;

static unsigned short expected;
static unsigned char saved_cmd;

#define I2C_PORT   PORTB
#define I2C_PIN    PINB
#define I2C_DDR    DDRB
#define I2C_SDA    _BV(4)
#define I2C_SCL    _BV(5)

/* open drain emulation: high = input with pullup, low = output driven low */
static void i2c_io_set_sda(byte_t hi) {
  if(hi) {
    I2C_DDR  &= ~I2C_SDA;    // high -> input
    I2C_PORT |=  I2C_SDA;    // with pullup
  } else {
    I2C_PORT &= ~I2C_SDA;    // pullup off first, never drive high
    I2C_DDR  |=  I2C_SDA;    // low -> output
  }
}

static byte_t i2c_io_get_sda(void) {
  return(I2C_PIN & I2C_SDA);
}

static void i2c_io_set_scl(byte_t hi) {
  _delay_loop_2(clock_delay2);
  if(hi) {
    I2C_DDR &= ~I2C_SCL;          // port is input
    I2C_PORT |= I2C_SCL;          // enable pullup

    // clock stretching: wait while pin is pulled low by client
    // ponytail: no timeout, a stuck bus is recovered by the 1s watchdog reset
    while(!(I2C_PIN & I2C_SCL));
  } else {
    I2C_PORT &= ~I2C_SCL;         // pullup off first, never drive high
    I2C_DDR |= I2C_SCL;           // port is output
  }
  _delay_loop_2(clock_delay);
}

static void i2c_init(void) {
  i2c_io_set_sda(1);
  I2C_DDR &= ~I2C_SCL;            // port is input
  I2C_PORT |= I2C_SCL;            // enable pullup

  /* no bytes to be expected */
  expected = 0;
}

/* clock HI, delay, then LO */
static void i2c_scl_toggle(void) {
  i2c_io_set_scl(1);
  i2c_io_set_scl(0);
}

/* i2c start condition */
static void i2c_start(void) {
  i2c_io_set_sda(0);
  i2c_io_set_scl(0);
}

/* i2c repeated start condition */
static void i2c_repstart(void) {
  /* scl, sda may not be high */
  i2c_io_set_sda(1);
  i2c_io_set_scl(1);

  i2c_io_set_sda(0);
  i2c_io_set_scl(0);
}

/* i2c stop condition */
static void i2c_stop(void) {
  i2c_io_set_sda(0);
  i2c_io_set_scl(1);
  i2c_io_set_sda(1);
}

static byte_t i2c_put_u08(byte_t b) {
  int8_t i;

  for (i=7;i>=0;i--) {
    i2c_io_set_sda(b & (1<<i));
    i2c_scl_toggle();           // clock HI, delay, then LO
  }

  i2c_io_set_sda(1);            // leave SDA HI
  i2c_io_set_scl(1);            // clock back up

  b = i2c_io_get_sda();         // get the ACK bit
  i2c_io_set_scl(0);

  return(b == 0);               // return ACK value
}

static byte_t i2c_get_u08(byte_t last) {
  int8_t i;
  byte_t b = 0;

  i2c_io_set_sda(1);            // make sure pullups are activated
  i2c_io_set_scl(0);            // clock LOW

  for(i=7;i>=0;i--) {
    i2c_io_set_scl(1);          // clock HI
    b <<= 1;
    if(i2c_io_get_sda()) b |= 1;
    i2c_io_set_scl(0);          // clock LO
  }

  i2c_io_set_sda(last);         // NAK on last byte, ACK otherwise
  i2c_scl_toggle();             // clock pulse
  i2c_io_set_sda(1);            // leave with SDA HI

  return b;                     // return received byte
}

/* ------------------------------------------------------------------------- */

/* the 8 byte SETUP packet as sent by the kernel driver */
struct i2c_cmd {
  unsigned char type;
  unsigned char cmd;
  unsigned short flags;
  unsigned short addr;
  unsigned short len;
};

#define STATUS_IDLE          0
#define STATUS_ADDRESS_ACK   1
#define STATUS_ADDRESS_NAK   2

static byte_t status = STATUS_IDLE;

static byte_t i2c_do(struct i2c_cmd *cmd) {
  byte_t addr;

  /* normal 7bit address */
  addr = ( cmd->addr << 1 );
  if (cmd->flags & I2C_M_RD )
    addr |= 1;

  if(cmd->cmd & CMD_I2C_BEGIN)
    i2c_start();
  else
    i2c_repstart();

  // send DEVICE address
  if(!i2c_put_u08(addr)) {
    status = STATUS_ADDRESS_NAK;
    expected = 0;
    i2c_stop();
  } else {
    status = STATUS_ADDRESS_ACK;
    expected = cmd->len;
    saved_cmd = cmd->cmd;

    /* check if transfer is already done (or failed) */
    if((cmd->cmd & CMD_I2C_END) && !expected)
      i2c_stop();
  }

  /* more data to be expected? */
  return(((cmd->flags & I2C_M_RD) && cmd->len)?0xff:0x00);
}

/*---------------------------------------------------------------------------*/
/* usb setup                                                                 */
/*---------------------------------------------------------------------------*/
extern	byte_t	usb_setup ( byte_t data[8] )
{
  switch(data[1]) {

  case CMD_ECHO: // echo (for transfer reliability testing)
    data[0] = data[2];
    data[1] = data[3];
    return 2;

  case CMD_GET_FUNC:
    memcpy_P(data, &func, sizeof(func));
    return sizeof(func);

  case CMD_SET_DELAY:
    /* The delay function used delays 4 system ticks per cycle. */
    /* This gives 1/3us at 12Mhz per cycle. The delay function is */
    /* called twice per clock edge and thus four times per full cycle. */
    /* Thus it is called one time per edge with the full delay */
    /* value and one time with the half one. Resulting in */
    /* 2 * n * 1/3 + 2 * 1/2 n * 1/3 = n us. */
    clock_delay = *(unsigned short*)(data+2);
    if(!clock_delay) clock_delay = 1;
    clock_delay2 = clock_delay/2;
    if(!clock_delay2) clock_delay2 = 1;
    break;

  case CMD_I2C_IO:
  case CMD_I2C_IO + CMD_I2C_BEGIN:
  case CMD_I2C_IO                 + CMD_I2C_END:
  case CMD_I2C_IO + CMD_I2C_BEGIN + CMD_I2C_END:
    // these are only allowed as class transfers
    return i2c_do((struct i2c_cmd*)data);

  case CMD_GET_STATUS:
    data[0] = status;
    return 1;
  }

  return 0;  // reply len
}

/*---------------------------------------------------------------------------*/
/* usb read                                                                  */
/*---------------------------------------------------------------------------*/
extern	byte_t	usb_in ( byte_t* data, byte_t len )
{
  byte_t i;

  if(status == STATUS_ADDRESS_ACK) {
    if(len > expected)
      len = expected;

    // consume bytes
    for(i=0;i<len;i++) {
      expected--;
      *data++ = i2c_get_u08(expected == 0);
    }

    // end transfer on last byte
    if((saved_cmd & CMD_I2C_END) && !expected)
      i2c_stop();

  } else {
    memset(data, 0, len);
  }
  return len;
}

/*---------------------------------------------------------------------------*/
/* usb write                                                                 */
/*---------------------------------------------------------------------------*/
extern	void	usb_out ( byte_t* data, byte_t len )
{
  byte_t i, err=0;

  if(status != STATUS_ADDRESS_ACK)
    return;

  if(len > expected)
    len = expected;

  // consume bytes
  for(i=0;i<len && !err;i++) {
    expected--;
    if(!i2c_put_u08(*data++))
      err = 1;
  }

  if(err) {
    // slave NAKed data: abort, host driver reports -ENXIO
    status = STATUS_ADDRESS_NAK;
    expected = 0;
    i2c_stop();
  } else if((saved_cmd & CMD_I2C_END) && !expected) {
    // end transfer on last byte
    i2c_stop();
  }
}

/* ------------------------------------------------------------------------- */

int	main(void) {
  wdt_enable(WDTO_1S);

  i2c_init();

  /* clear usb ports */
  USB_OUT &= (byte_t)~USB_MASK;

  /* make usb data lines outputs */
  USB_DDR |= USB_MASK;

  /* USB Reset by device only required on Watchdog Reset */
  _delay_loop_2(40000);   // ~13ms at 12MHz

  /* make usb data lines inputs */
  USB_DDR &= ~USB_MASK;

  usb_init();             // also enables interrupts

  for(;;) {	/* main event loop */
    wdt_reset();
    usb_poll();
  }
}

/* ------------------------------------------------------------------------- */
