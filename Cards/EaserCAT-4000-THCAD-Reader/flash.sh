#!/bin/bash
# Flash the card through an ST-Link (STLINK=<usb location> picks one).
# Ends with a reset: never "resume"
# after openocd ran a flash or verify routine, it leaves code in the RAM.
[ -n "$STLINK" ] || { echo "set STLINK=<usb location> (several ST-Links on this PC)"; exit 1; }
F=${1:-$(cd "$(dirname "$0")" && pwd)/Firmware/.pio/build/${ENV:-genericSTM32F407VGT6}/firmware.bin}
[ -r "$F" ] || { echo "no such file: $F"; exit 1; }
case "$F" in /*) ;; *) F="$PWD/$F";; esac
cd /tmp && openocd -c "source [find interface/stlink.cfg]; ${STLINK:+adapter usb location $STLINK;} transport select hla_swd; source [find target/stm32f4x.cfg]; init; reset halt; echo [flash write_image erase $F 0x08000000]; echo [verify_image $F 0x08000000]; reset run; shutdown" 2>&1 | grep -E 'wrote|verified|Error|error'
