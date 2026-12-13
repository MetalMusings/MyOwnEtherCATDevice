#include "spi.hpp"
// #include <Arduino.h>
#include <SPI.h>


// SPI1 to the LAN9252 (mode 0). SPI.begin()/beginTransaction() set the
// peripheral up; the bytes go at register level (SPI.transfer() spent ~2.8 us
// per byte, a loop waiting out each byte ~0.57 us, this one ~0.2 us at 40 MHz).
// After the EaserCAT 3000's spi_utils.cpp (AX58100).

char SCS = ESC_GPIO_Pin_CS;

static GPIO_TypeDef *csPort = nullptr;
static uint32_t csMask = 0;

void spi_setup(void)
{
  SPI.begin();
  pinMode(SCS, OUTPUT);
  csPort = digitalPinToPort(SCS);
  csMask = digitalPinToBitMask(SCS);
  spi_unselect(0);
  delay(100);
  SPI.beginTransaction(SPISettings(SPIX_ESC_SPEED, MSBFIRST, SPI_MODE0));
}

void spi_select (int8_t board)
{
    // Soft CSN
    #if SCS_ACTIVE_POLARITY == SCS_LOW
    if (csPort) csPort->BSRR = csMask << 16;
    else digitalWrite(SCS, LOW);
    #endif
}

void spi_unselect (int8_t board)
{
    // Soft CSN
    #if SCS_ACTIVE_POLARITY == SCS_LOW
    if (csPort) csPort->BSRR = csMask;
    else digitalWrite(SCS, HIGH);
    #endif
}

// The next byte goes out while the last one comes in (two in flight: the
// SPI's transmit buffer and its shift register), so the bytes follow each
// other at the wire speed. With two in flight an interrupt between them could
// overrun the receive register, so interrupts are off for the call: every call
// here is 7 bytes or less (~2 us at 40 MHz).
static void spi_loop(const uint8_t *tx, uint8_t *rx, uint16_t n)
{
    SPI_TypeDef *s = SPIX_ESC;
    uint16_t sent = 0, got = 0;
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    while (got < n) {
        if (sent < n && (s->SR & SPI_SR_TXE) && sent - got < 2) {
            *(volatile uint8_t *)&s->DR = tx ? tx[sent] : DUMMY_BYTE;
            sent++;
        }
        if (s->SR & SPI_SR_RXNE) {
            uint8_t b = *(volatile uint8_t *)&s->DR;
            if (rx) rx[got] = b;
            got++;
        }
    }
    while (s->SR & SPI_SR_BSY) {}
    __set_PRIMASK(primask);
}

void write (int8_t board, uint8_t *data, uint8_t size)
{
    spi_loop(data, nullptr, size);
}

void read (int8_t board, uint8_t *result, uint8_t size)
{
    spi_loop(nullptr, result, size);
}

void spi_bidirectionally_transfer (int8_t board, uint8_t *result, uint8_t *data, uint8_t size)
{
    spi_loop(data, result, size);
}
