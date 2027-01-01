#!/bin/bash
set -e -o pipefail

source ~/.profile

. /opt/esp/entrypoint.sh
cd /firmware/micropython/ports/esp32

merge() {
    python -m esptool --chip esp32s3 -b 460800 merge_bin -o "$2" --flash_mode dio --flash_size 8MB --flash_freq 80m 0x0 "$1"/bootloader/bootloader.bin 0x8000 "$1"/partition_table/partition-table.bin 0xd000 "$1"/ota_data_initial.bin 0x10000 "$1"/micropython.bin
}

merge build-tildagon merged-firmware.bin
if [ -d build-tildagon-USBJTAG ]; then
    merge build-tildagon-USBJTAG merged-firmware-usbjtag.bin
fi
