"""SII image for the EaserCAT 5000 (LAN9252 in Digital I/O mode, no MCU,
no mailbox) from its ESI file. Usage: gen_e5000_sii.py ESI OUT.bin"""
import struct, sys, xml.etree.ElementTree as ET

def num(t):
    t = t.strip()
    return int(t[2:], 16) if t.startswith("#x") else int(t)

def crc8(b):
    c = 0xFF
    for x in b:
        c ^= x
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if c & 0x80 else (c << 1) & 0xFF
    return c

esi, out = sys.argv[1:3]
dev = ET.parse(esi).getroot().find(".//Device")
ty = dev.find("Type")
vendor = num(ET.parse(esi).getroot().findtext("Vendor/Id"))
product, rev = num(ty.get("ProductCode")), num(ty.get("RevisionNo"))
cfg = bytes.fromhex(dev.findtext("Eeprom/ConfigData"))
size = num(dev.findtext("Eeprom/ByteSize"))

strings = []
def s(text):
    if not text:
        return 0
    if text not in strings:
        strings.append(text)
    return strings.index(text) + 1

hdr = bytearray(cfg.ljust(14, b"\0"))
hdr += bytes([crc8(hdr[:14]), 0])                       # words 0-7
hdr += struct.pack("<IIII", vendor, product, rev, 0)   # words 8-15 identity
hdr += bytes(16)                                         # 0x10-0x17 bootstrap mailbox
hdr += bytes(8)                                          # 0x18-0x1B standard mailbox: none
hdr += struct.pack("<H", 0)                              # 0x1C mailbox protocols: none
hdr = hdr.ljust(0x7C, b"\0")
hdr += struct.pack("<HH", size * 8 // 1024 - 1, 1)       # 0x3E size (KiBit-1), 0x3F version

cats = []
def cat(kind, body):
    if len(body) % 2:
        body += b"\0"
    cats.append(struct.pack("<HH", kind, len(body) // 2) + body)

group = s(dev.findtext("GroupType"))
gtype = s(ty.text)
name = s(dev.findtext("Name"))
general = struct.pack("<BBBB", group, 0, gtype, name) + bytes([0])   # groupIdx imgIdx orderIdx nameIdx res
general += bytes([0])            # CoE details: none
general += bytes([0, 0])         # FoE, EoE
general += bytes(3)              # SoE channels, DS402 channels, sysman class
general += bytes([0])            # flags
general += struct.pack("<h", 0)  # current on EBus
general += bytes(2)              # group idx copy / reserved
general += struct.pack("<H", 0x0011)  # physical ports: port0 MII=1, port1 MII=1
general = general.ljust(32, b"\0")

fmmu = bytes({"Outputs": 1, "Inputs": 2}[f.text] for f in dev.findall("Fmmu"))
sms = b""
smtypes = []
for sm in dev.findall("Sm"):
    t = {"Outputs": 3, "Inputs": 4}[sm.text]
    smtypes.append(t)
    sms += struct.pack("<HHBBBB", num(sm.get("StartAddress")), 1,
                       num(sm.get("ControlByte")), 0, int(sm.get("Enable", "0")), t)

def pdo(p):
    entries = p.findall("Entry")
    body = struct.pack("<HBBBBH", num(p.findtext("Index")), len(entries), num(p.get("Sm")),
                       0, s(p.findtext("Name")), 0)
    for e in entries:
        body += struct.pack("<HBBBBH", num(e.findtext("Index")), num(e.findtext("SubIndex")),
                            s(e.findtext("Name")), 0, num(e.findtext("BitLen")), 0)
    return body

# strings first so that indexes exist
tx = b"".join(pdo(p) for p in dev.findall("TxPdo"))
rx = b"".join(pdo(p) for p in dev.findall("RxPdo"))
sb = bytes([len(strings)]) + b"".join(bytes([len(x)]) + x.encode() for x in strings)
cat(10, sb)
cat(30, general)
cat(40, fmmu)
cat(41, sms)
cat(50, tx)
cat(51, rx)
img = bytes(hdr) + b"".join(cats) + b"\xff\xff"
img = img.ljust((len(img) + 15) // 16 * 16, b"\xff")
open(out, "wb").write(img)
print("%s: %d bytes, vendor %#x product %#x rev %#x, strings %r" % (out, len(img), vendor, product, rev, strings))
