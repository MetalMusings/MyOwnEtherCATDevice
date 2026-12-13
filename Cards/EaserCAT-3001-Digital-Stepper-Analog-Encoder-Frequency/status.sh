#!/bin/bash
# Reads the provisioning result (sii_prov) from the running card and saves
# the EEPROM as found (sii_backup, 4096 bytes) to eeprom-before-<time>.bin.
# Does not halt or reset the card. STLINK=<usb location> picks the adapter.
# ENV=sii_blank reads the blanking build's symbols.
set -e
[ -n "$STLINK" ] || { echo "set STLINK=<usb location> (several ST-Links on this PC)"; exit 1; }
cd "$(dirname "$0")"
ELF=Firmware/.pio/build/${ENV:-genericSTM32F407VGT6}/firmware.elf
NM=~/.platformio/packages/toolchain-gccarmnoneeabi/bin/arm-none-eabi-nm
addr() { "$NM" "$ELF" | awk -v s="$1" '$3==s {print "0x"$1}'; }
P=$(addr sii_prov); B=$(addr sii_backup)
OUT=$PWD/eeprom-before-$(date +%Y%m%d-%H%M%S).bin
LOC=${STLINK:+adapter usb location $STLINK;}
cd /tmp && openocd -c "source [find interface/stlink.cfg]; $LOC transport select hla_swd; source [find target/stm32f4x.cfg]; init; echo \"W [read_memory $P 32 10]\"; dump_image $OUT $B 4096; shutdown" 2>&1 |
    grep -E "^W |Error|error" | python3 -I -c '
import sys
w=[]
for line in sys.stdin:
    if line.startswith("W "): w += [int(x,16) for x in line.split()[1:]]
    else: print(line, end="")
if len(w) >= 5:
    names={0:"not run",1:"valid, nothing written",2:"written and verified",3:"blanked (test build)",-1:"no EEPROM answer",-2:"write failed",-3:"verify failed",-4:"not wired, nothing done",4:"other revision: rewritten, alias kept",5:"SII of another product, nothing written"}
    r = w[1]-(1<<32) if w[1]>>31 else w[1]
    print("magic ok" if w[0]==0x53494950 else "magic WRONG %08x" % w[0])
    print("result %d (%s), %d bytes written, %d ms, first bad %d" % (r, names.get(r,"?"), w[2], w[3], w[4]))
    b=b"".join(x.to_bytes(4,"little") for x in w[5:9]); print("first 16 bytes before:", b.hex(" "))
    if len(w) >= 10: print("revision before: %#x" % w[9])
'
echo "EEPROM as found: $OUT"
