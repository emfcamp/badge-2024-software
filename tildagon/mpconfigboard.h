#ifndef MICROPY_HW_BOARD_NAME
#ifdef TILDAGON_USB_JTAG_DEBUG
#define MICROPY_HW_BOARD_NAME               "Tildagon (USB-JTAG debug)"
#else
#define MICROPY_HW_BOARD_NAME               "Tildagon"
#endif
#endif
#define MICROPY_HW_MCU_NAME                 "ESP32S3"

#define MICROPY_HW_USB_VID                  (0x16D0)
#define MICROPY_HW_USB_PID                  (0x120E)
#define MICROPY_HW_USB_MANUFACTURER_STRING  "Electromagnetic Field"
#define MICROPY_HW_USB_PRODUCT_FS_STRING    "TiLDAGON"

// Enable UART REPL for modules that have an external USB-UART and don't use native USB.
#define MICROPY_HW_ENABLE_UART_REPL         (1)

#define MICROPY_HW_I2C0_SCL                 (9)
#define MICROPY_HW_I2C0_SDA                 (8)

#define MICROPY_PY_TILDAGON_I2C             (1)

void tildagon_startup(void);

void tildagon_enter_bootloader(void);
#define MICROPY_BOARD_ENTER_BOOTLOADER(nargs, args) tildagon_enter_bootloader()

#define MICROPY_BOARD_STARTUP tildagon_startup