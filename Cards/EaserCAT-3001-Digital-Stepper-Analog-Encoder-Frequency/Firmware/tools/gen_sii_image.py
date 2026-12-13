# PlatformIO pre-script: lib/soes-esi/eeprom.bin (or lib/soes/) -> src/sii_image.h.
# The image is cut after the category list's end marker (0xFFFF) and
# rounded up to 16 bytes; the build fails if the header CRC is wrong.
# The firmware rewrites a card's SII when its revision number differs from
# the image's, so the build also fails when:
# - the revision numbers in eeprom.bin, the ESI file and object 0x1018:03
#   (objectlist.c) differ;
# - the image changed but the revision did not (sii_image.lock holds the
#   last image's revision and checksum; raise RevisionNo in esi.json and
#   regenerate eeprom.bin, the ESI file and objectlist.c).
import hashlib
import os
import re
try:
    Import("env")  # noqa: F821 (PlatformIO)
    root = env["PROJECT_DIR"]  # noqa: F821
except NameError:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# the SII and ESI files: lib/soes-esi (EaserCAT 7000) or lib/soes (4000)
soes = next(d for d in (os.path.join(root, "lib", "soes-esi"), os.path.join(root, "lib", "soes"))
            if os.path.exists(os.path.join(d, "eeprom.bin")))
src = os.path.join(soes, "eeprom.bin")
dst = os.path.join(root, "src", "sii_image.h")
data = open(src, "rb").read()


def crc8(b):
    c = 0xFF
    for x in b:
        c ^= x
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if c & 0x80 else (c << 1) & 0xFF
    return c


if crc8(data[:14]) != data[14]:
    raise SystemExit("eeprom.bin: header CRC wrong")


def categories(data):
    """[(type, body)] from word 0x40 up to the end marker."""
    out, pos = [], 0x80  # categories start at word 0x40
    while True:
        if pos + 2 > len(data):
            raise SystemExit("eeprom.bin: no end of categories")
        kind = data[pos] | data[pos + 1] << 8
        if kind == 0xFFFF:
            return out
        words = data[pos + 2] | data[pos + 3] << 8
        out.append((kind, data[pos + 4:pos + 4 + 2 * words]))
        pos += 4 + 2 * words


CAT_STRINGS, CAT_TXPDO, CAT_RXPDO, CAT_DC = 10, 50, 51, 60
# SII data type codes (ETG.1000.6 / ETG.2010)
SII_TYPES = {"BOOL": 0x01, "SINT": 0x02, "INT": 0x03, "DINT": 0x04, "USINT": 0x05,
             "UINT": 0x06, "UDINT": 0x07, "REAL": 0x08, "LREAL": 0x11, "LINT": 0x15,
             "ULINT": 0x1B}


def esi_number(text):
    text = (text or "0").strip()
    return int(text[2:], 16) if text.startswith("#x") else int(text)


def from_esi(cats, esi_path):
    """The PDO (TxPdo/RxPdo) and DC (OpMode) categories from the ESI file, for those the
    image lacks: a master or a tool reading the SII then sees what the ESI says (SOES's
    EEPROM generator leaves them out). Strings are appended to the strings category."""
    import struct
    import xml.etree.ElementTree as ET
    have = {k for k, _ in cats}
    dev = ET.parse(esi_path).getroot().find("./Descriptions/Devices/Device")
    body = dict(cats).get(CAT_STRINGS, b"\0")
    strings = []
    pos = 1
    for _ in range(body[0]):
        strings.append(body[pos + 1:pos + 1 + body[pos]].decode("latin-1"))
        pos += 1 + body[pos]

    def string(text):
        if not text:
            return 0
        if text not in strings:
            strings.append(text)
        return strings.index(text) + 1

    added = []
    for tag, kind in (("TxPdo", CAT_TXPDO), ("RxPdo", CAT_RXPDO)):
        if kind in have:
            continue
        out = b""
        for pdo in dev.findall(tag):
            entries = pdo.findall("Entry")
            flags = (0x0001 if pdo.get("Mandatory") in ("1", "true") else 0) | \
                    (0x0010 if pdo.get("Fixed") in ("1", "true") else 0)
            sm = int(pdo.get("Sm")) if pdo.get("Sm") is not None else 0xFF
            out += struct.pack("<HBBBBH", esi_number(pdo.findtext("Index")), len(entries), sm, 0,
                               string(pdo.findtext("Name")), flags)
            for e in entries:
                dtype = (e.findtext("DataType") or "").strip()
                out += struct.pack("<HBBBBH", esi_number(e.findtext("Index")),
                                   esi_number(e.findtext("SubIndex")), string(e.findtext("Name")),
                                   SII_TYPES.get(dtype, 0), esi_number(e.findtext("BitLen")), 0)
        if out:
            added.append((kind, out))
    if CAT_DC not in have:
        out = b""
        for m in dev.findall("./Dc/OpMode"):
            assign = esi_number(m.findtext("AssignActivate"))
            s0 = m.find("CycleTimeSync0")
            s1 = m.find("CycleTimeSync1")
            s0f = int(s0.get("Factor")) if s0 is not None and s0.get("Factor") else (1 if assign else 0)
            s1f = int(s1.get("Factor")) if s1 is not None and s1.get("Factor") else 0
            shift0 = esi_number(m.findtext("ShiftTimeSync0"))
            shift1 = esi_number(m.findtext("ShiftTimeSync1"))
            out += struct.pack("<IIIhHhBB4x", esi_number(m.findtext("CycleTimeSync0")), shift0,
                               shift1, s1f, assign, s0f, string(m.findtext("Name")),
                               string(m.findtext("Desc")))
        if out:
            added.append((CAT_DC, out))
    if not added:
        return cats
    sbody = bytes([len(strings)]) + b"".join(bytes([len(t.encode("latin-1"))]) + t.encode("latin-1")
                                              for t in strings)
    cats = [(k, sbody if k == CAT_STRINGS else b) for k, b in cats]
    if CAT_STRINGS not in have:
        cats.insert(0, (CAT_STRINGS, sbody))
    for kind, b in added:
        print("sii_image.h: category %d added from %s (%d bytes)" % (kind, os.path.basename(esi_path), len(b)))
    return sorted(cats + added, key=lambda c: c[0])


cats = categories(data)
esi_files = sorted(f for f in os.listdir(soes) if f.endswith(".xml"))
if len(esi_files) == 1:
    cats = from_esi(cats, os.path.join(soes, esi_files[0]))
image = bytearray(data[:0x80])
for kind, b in cats:
    if len(b) % 2:
        b += b"\0"
    image += bytes([kind & 0xFF, kind >> 8, (len(b) // 2) & 0xFF, (len(b) // 2) >> 8]) + b
image += b"\xff\xff"
image += b"\xff" * (-len(image) % 16)
image = bytes(image)
lines = ["// Generated from %s by tools/gen_sii_image.py." % os.path.relpath(src, root).replace(os.sep, "/"),
         "#pragma once", "#include <stdint.h>",
         "static const uint16_t SII_IMAGE_LEN = %d;" % len(image),
         "static const uint8_t SII_IMAGE[%d] = {" % len(image)]
for i in range(0, len(image), 16):
    lines.append("  " + ", ".join("0x%02x" % b for b in image[i:i + 16]) + ",")
lines.append("};")
text = "\n".join(lines) + "\n"

def check_revision(image):
    """The build's checks on the revision number (see the top of this file)."""
    revision = int.from_bytes(image[0x18:0x1C], "little")
    found = {"eeprom.bin": revision}
    if len(esi_files) == 1:
        import xml.etree.ElementTree as ET
        dev = ET.parse(os.path.join(soes, esi_files[0])).getroot().find(
            "./Descriptions/Devices/Device/Type")
        found[esi_files[0]] = esi_number(dev.get("RevisionNo"))
    olist = os.path.join(soes, "objectlist.c")
    if os.path.exists(olist):
        m = re.search(r"acName1018_03\s*,\s*(\w+)", open(olist).read())
        if m:
            found["objectlist.c 0x1018:03"] = int(m.group(1), 0)
    if len(set(found.values())) > 1:
        raise SystemExit("revision numbers differ: " +
                         ", ".join("%s %#x" % kv for kv in found.items()))
    lock = os.path.join(root, "sii_image.lock")
    digest = hashlib.sha256(image).hexdigest()
    old = open(lock).read().split() if os.path.exists(lock) else []
    if len(old) == 4 and int(old[1], 0) == revision and old[3] != digest:
        raise SystemExit("SII image changed but its revision (%#x) did not: cards would keep "
                         "their old SII. Raise RevisionNo in esi.json and regenerate eeprom.bin, "
                         "the ESI file and objectlist.c (or delete sii_image.lock if no card "
                         "carries the old image)." % revision)
    new = "revision %#x sha256 %s\n" % (revision, digest)
    if not os.path.exists(lock) or open(lock).read() != new:
        open(lock, "w").write(new)
        print("sii_image.lock: revision %#x" % revision)


check_revision(image)
if not os.path.exists(dst) or open(dst).read() != text:
    open(dst, "w").write(text)
print("sii_image.h: %d bytes" % len(image))
