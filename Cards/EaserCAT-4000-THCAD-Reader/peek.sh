#!/bin/bash
# peek.sh SYMBOL WORDS...: reads words of global symbols from the running card
# (no halt). STLINK=<usb location> picks the adapter; ENV= the build.
set -e
[ -n "$STLINK" ] || { echo "set STLINK=<usb location>"; exit 1; }
cd "$(dirname "$0")"
ELF=Firmware/.pio/build/${ENV:-genericSTM32F407VGT6}/firmware.elf
NM=~/.platformio/packages/toolchain-gccarmnoneeabi/bin/arm-none-eabi-nm
CMDS=""
while [ $# -ge 2 ]; do
  case "$1" in 0x*) A=$1;; *) A=0x$("$NM" "$ELF" | awk -v s="$1" '$3==s {print $1}');; esac
  CMDS="$CMDS echo \"$1 [read_memory $A 32 $2]\";"; shift 2
done
cd /tmp && openocd -c "source [find interface/stlink.cfg]; adapter usb location $STLINK; transport select hla_swd; source [find target/stm32f4x.cfg]; init; $CMDS shutdown" 2>&1 | grep -v -E '^(Info|Warn|Open On|Licensed|For bug|debug_level|none sep|srst_only|\s*$)' 
