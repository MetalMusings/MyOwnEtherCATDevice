#pragma once
#include <stdint.h>

// Writes the slave's SII image into the ESC's I2C EEPROM when the EEPROM
// is blank or its header CRC is wrong, and rewrites it when it holds this
// product's SII (same vendor id and product code) with another revision
// number, keeping the station alias. Another product's SII is never
// written. Call first in setup(), before the
// ESC is initialised. The LAN9252 is held in reset (~RST on SII_PIN_RST)
// while the STM32 uses the EEPROM bus, then released; it loads the new
// image itself. tools/gen_sii_image.py fails the build when the image
// changes without a new revision number.

enum sii_result : int32_t {
    SII_NOT_RUN = 0,
    SII_VALID = 1,        // header CRC fine: nothing written
    SII_WRITTEN = 2,      // written and read back equal
    SII_BLANKED = 3,      // test build: EEPROM made blank, nothing else
    SII_UPDATED = 4,      // other revision: rewritten (alias kept), read back equal
    SII_FOREIGN = 5,      // another product's SII: nothing written
    SII_NO_EEPROM = -1,   // no acknowledge at the EEPROM's address
    SII_WRITE_FAILED = -2,
    SII_VERIFY_FAILED = -3,
    SII_NOT_WIRED = -4,   // no pull-ups on the pins: not wired to the EEPROM
};

struct sii_status {
    uint32_t magic;        // 0x53494950 "SIIP" when filled in
    int32_t result;        // enum sii_result
    uint32_t written;      // bytes written
    uint32_t ms;           // time taken
    uint32_t first_bad;    // first differing offset on SII_VERIFY_FAILED
    uint8_t before[16];    // the EEPROM's first 16 bytes as found
    uint32_t revision_before; // revision number found (valid header only)
};

extern volatile struct sii_status sii_prov;
// The EEPROM as found (SII_BACKUP_LEN bytes), for openocd's dump_image.
extern uint8_t sii_backup[];

void sii_provision(void);
