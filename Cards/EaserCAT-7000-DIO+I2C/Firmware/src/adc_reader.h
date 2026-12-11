// I2C voltage readers (ADS1014, MCP3221) read in the background.
//
// The transfers run on interrupts (the HAL's *_IT calls on Wire2's handle);
// adc_service() is called from the main loop and from the process data
// cycle, never from an interrupt. It finishes a transfer that is done and
// starts the next, so the cycle never waits for the bus: it takes the
// latest value read. Each value is updated about every 160 us with both
// units in use (one 2-byte read takes ~70 us at 400 kHz); the ADS1014
// itself converts 3300 times a second.
#pragma once
#include <stdint.h>

#define ADC_TYPE_NONE 0
#define ADC_TYPE_MCP3221 1
#define ADC_TYPE_ADS1014 2

struct AdcUnit {
  // set by the caller (from the settings objects)
  uint8_t want_type;
  uint8_t want_address;
  // the reader's own
  uint8_t type;          // what the unit is set up for
  uint8_t address;
  uint8_t step;          // next transfer: 0 config, 1 pointer, 2 read
  uint8_t ok;            // last transfer succeeded and a value is there
  uint8_t have_value;    // a value was read since the last setup
  int16_t raw;           // latest value
  uint32_t reads;        // values read
  uint32_t errors;       // failed transfers (each followed by a bus restart)
  uint32_t retry_us;     // micros() before which a failed unit is left alone
  uint32_t value_us;     // micros() of the latest value
};

extern AdcUnit adc_units[2];

void adc_begin(void);    // after Wire2.begin()
void adc_service(void);  // main loop and process data cycle only
