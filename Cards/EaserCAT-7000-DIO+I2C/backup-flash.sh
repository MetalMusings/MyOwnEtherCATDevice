#!/bin/bash
# Saves the card's whole flash (1 MiB) to flash-before-<time>.bin. Halts the
# card while reading, then resets it (never "resume").
set -e
[ -n "$STLINK" ] || { echo "set STLINK=<usb location> (several ST-Links on this PC)"; exit 1; }
OUT=$(cd "$(dirname "$0")" && pwd)/flash-before-$(date +%Y%m%d-%H%M%S).bin
cd /tmp && openocd -c "source [find interface/stlink.cfg]; adapter usb location $STLINK; transport select hla_swd; source [find target/stm32f4x.cfg]; init; reset halt; dump_image $OUT 0x08000000 0x100000; reset run; shutdown" 2>&1 | grep -E "dumped|Error|error" || true
ls -l "$OUT"
