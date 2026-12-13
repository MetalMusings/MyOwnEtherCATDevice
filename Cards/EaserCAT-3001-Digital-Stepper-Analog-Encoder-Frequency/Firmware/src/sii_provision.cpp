// SII provisioning from the STM32: see sii_provision.h.
// Wiring (EaserCAT 3001, on the board): PB8 (U8.95) -> I2C_SCL, PB9 (U8.96)
// -> I2C_SDA of the 24LC32A U4 (pull-ups R20/R22, WP low via R23), PB12
// (U8.51) -> RESET_MCU = AX58100 RSTN (U1.57, also ESC_Pin_RSTN of the SOES
// HAL). The AX58100 is held in reset while the STM32 uses the EEPROM bus, so
// it (and a master) stays off it meanwhile; that it releases its EEPROM pins
// in reset is assumed, not yet tried on the card.
#include <Arduino.h>
#include <Wire.h>
#include "sii_provision.h"
#include "sii_image.h"

#ifndef SII_PIN_SDA // the pins may be set with -D (tests: unconnected pins)
#define SII_PIN_SDA PB9
#define SII_PIN_SCL PB8
#define SII_PIN_RST PB12
#endif
#define SII_EEPROM_ADDR 0x50 // 24LC32A, A0-A2 to GND
#define SII_CHUNK 16         // within a 32-byte page, within Wire's buffer
#define SII_BACKUP_LEN 4096  // 24LC32A: 32 kbit

volatile struct sii_status sii_prov;
uint8_t sii_backup[SII_BACKUP_LEN];

static TwoWire siiWire(SII_PIN_SDA, SII_PIN_SCL);

// Byte offsets in the SII header (ETG.1000.6 table 16).
#define SII_VENDOR 0x10
#define SII_PRODUCT 0x14
#define SII_REVISION 0x18

static uint32_t get32(const uint8_t *b)
{
    return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
}

static uint8_t crc8(const uint8_t *b, int n)
{
    uint8_t c = 0xFF;
    for (int i = 0; i < n; i++) {
        c ^= b[i];
        for (int k = 0; k < 8; k++)
            c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
    return c;
}

static bool eeprom_read(uint16_t addr, uint8_t *buf, uint16_t len)
{
    while (len > 0) {
        uint8_t n = len > SII_CHUNK ? SII_CHUNK : len;
        siiWire.beginTransmission(SII_EEPROM_ADDR);
        siiWire.write((uint8_t)(addr >> 8));
        siiWire.write((uint8_t)addr);
        if (siiWire.endTransmission(false) != 0)
            return false;
        if (siiWire.requestFrom((uint8_t)SII_EEPROM_ADDR, n) != n)
            return false;
        for (uint8_t i = 0; i < n; i++)
            buf[i] = siiWire.read();
        addr += n;
        buf += n;
        len -= n;
    }
    return true;
}

// Waits for the EEPROM's internal write cycle (max 5 ms) by polling for
// an acknowledge.
static bool eeprom_wait(void)
{
    uint32_t t0 = millis();
    while (millis() - t0 < 20) {
        siiWire.beginTransmission(SII_EEPROM_ADDR);
        if (siiWire.endTransmission() == 0)
            return true;
    }
    return false;
}

static bool eeprom_write(uint16_t addr, const uint8_t *buf, uint16_t len)
{
    while (len > 0) {
        uint8_t n = len > SII_CHUNK ? SII_CHUNK : len;
        siiWire.beginTransmission(SII_EEPROM_ADDR);
        siiWire.write((uint8_t)(addr >> 8));
        siiWire.write((uint8_t)addr);
        siiWire.write(buf, n);
        if (siiWire.endTransmission() != 0 || !eeprom_wait())
            return false;
        addr += n;
        buf += n;
        len -= n;
    }
    return true;
}

static int32_t provision(void)
{
    if (!eeprom_read(0, sii_backup, SII_BACKUP_LEN))
        return SII_NO_EEPROM;
    for (int i = 0; i < 16; i++)
        sii_prov.before[i] = sii_backup[i];

#ifdef SII_TEST_BLANK
    // Test build: make the EEPROM look factory-new, then stop.
    static uint8_t blank[SII_CHUNK];
    memset(blank, 0xFF, sizeof blank);
    for (uint16_t a = 0; a < SII_BACKUP_LEN; a += SII_CHUNK)
        if (!eeprom_write(a, blank, SII_CHUNK))
            return SII_WRITE_FAILED;
    sii_prov.written = SII_BACKUP_LEN;
    return SII_BLANKED;
#else
    // What to write: the image, with the card's station alias (word 4)
    // kept when the SII is rewritten for a new revision.
    static uint8_t image[SII_IMAGE_LEN];
    memcpy(image, SII_IMAGE, SII_IMAGE_LEN);
    bool update = false;
    if (crc8(sii_backup, 14) == sii_backup[14]) {
        sii_prov.revision_before = get32(sii_backup + SII_REVISION);
        if (get32(sii_backup + SII_VENDOR) != get32(image + SII_VENDOR) ||
            get32(sii_backup + SII_PRODUCT) != get32(image + SII_PRODUCT))
            return SII_FOREIGN;
        if (get32(sii_backup + SII_REVISION) == get32(image + SII_REVISION))
            return SII_VALID;
        image[8] = sii_backup[8];
        image[9] = sii_backup[9];
        image[14] = crc8(image, 14);
        update = true;
    }
    if (!eeprom_write(0, image, SII_IMAGE_LEN))
        return SII_WRITE_FAILED;
    sii_prov.written = SII_IMAGE_LEN;
    static uint8_t check[SII_IMAGE_LEN];
    if (!eeprom_read(0, check, SII_IMAGE_LEN))
        return SII_VERIFY_FAILED;
    for (uint16_t i = 0; i < SII_IMAGE_LEN; i++)
        if (check[i] != image[i]) {
            sii_prov.first_bad = i;
            return SII_VERIFY_FAILED;
        }
    return update ? SII_UPDATED : SII_WRITTEN;
#endif
}

// True when both bus lines have their external pull-ups, i.e. the STM32
// is wired to the EEPROM: the 2 kohm pull-ups beat the pins' own ~40 kohm
// pull-downs. Unwired pins read low, and the I2C block is never started
// on floating lines.
static bool wired(void)
{
    pinMode(SII_PIN_SDA, INPUT_PULLDOWN);
    pinMode(SII_PIN_SCL, INPUT_PULLDOWN);
    delayMicroseconds(50);
    bool high = digitalRead(SII_PIN_SDA) && digitalRead(SII_PIN_SCL);
    pinMode(SII_PIN_SDA, INPUT);
    pinMode(SII_PIN_SCL, INPUT);
    return high;
}

void sii_provision(void)
{
    uint32_t t0 = millis();
    sii_prov.magic = 0;
    sii_prov.written = 0;
    sii_prov.first_bad = 0;
    sii_prov.revision_before = 0;

    // Hold the AX58100 in reset: it then leaves the EEPROM bus alone and
    // its link stays down, so no master reads the SII meanwhile.
    pinMode(SII_PIN_RST, OUTPUT_OPEN_DRAIN);
    digitalWrite(SII_PIN_RST, LOW);
    delay(2);

    // Checked with the AX58100 in reset, so that its own EEPROM load at
    // power-up cannot make a line read low. A card without the wires is
    // left alone (pulling an unconnected reset pin does nothing).
    if (!wired()) {
        sii_prov.result = SII_NOT_WIRED;
    } else {
        siiWire.begin();
        siiWire.setClock(400000);
        sii_prov.result = provision();
        siiWire.end();
    }

    // Let go of the bus and the reset; the pull-ups take over and the
    // AX58100 loads the EEPROM (up to 70 ms to an operational PDI; setup()
    // waits 100 ms before ecat_slv_init()).
    pinMode(SII_PIN_SDA, INPUT);
    pinMode(SII_PIN_SCL, INPUT);
    pinMode(SII_PIN_RST, INPUT);
    sii_prov.ms = millis() - t0;
    sii_prov.magic = 0x53494950;
}
