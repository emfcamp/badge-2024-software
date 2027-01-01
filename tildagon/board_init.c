#include "st3m_imu.h"

#include "esp_rom_sys.h"
#include "esp_system.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/usb_serial_jtag_struct.h"
#include "usb.h"

#include "tildagon_power.h"
#include "tildagon_imu.h"

// This is the default startup handler for ESP32, does VFS and stuff
void boardctrl_startup(void);

// TODO put this in a header and get it in the include path somehow
void tildagon_usb_init(void);

// TODO put this in a header and get it in the include path somehow
// it exists in tildagon_i2c.h but including it here throws an error 
// (some #define not set correctly?)
void tildagon_i2c_init(void);

void tildagon_pins_init(void);

void tildagon_startup(void) 
{
    // call the micropy default startup - does VFS init on ESP32
    boardctrl_startup();
    
    tildagon_i2c_init();
    
    tildagon_pins_init();
    
    tildagon_power_init();
	
    tildagon_usb_init();

    tildagon_imu_init();

}

/**
 * @brief machine.bootloader(), replacing MicroPython's default which hangs.
 *
 * Swapping the USB PHY from OTG to the USB Serial/JTAG keeps D+ pulled up,
 * so the host never re-enumerates and can't reach the ROM bootloader. Drop
 * D+ briefly after the swap so it does.
 */
void tildagon_enter_bootloader(void)
{
#if MICROPY_HW_ENABLE_USBDEV
    // not needed (or available) in the USBJTAG variant
    usb_usj_mode();
#endif

    USB_SERIAL_JTAG.conf0.pad_pull_override = 1;
    USB_SERIAL_JTAG.conf0.dp_pullup = 0;
    esp_rom_delay_us(100 * 1000);
    USB_SERIAL_JTAG.conf0.dp_pullup = 1;
    USB_SERIAL_JTAG.conf0.pad_pull_override = 0;

    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}
