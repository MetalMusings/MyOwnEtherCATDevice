#include <Arduino.h>
#include <Wire.h>
#include "adc_reader.h"

extern TwoWire Wire2;
extern const uint32_t I2C_BUS_SPEED;

AdcUnit adc_units[2];

// ADS1014 config register: start, AIN0-AIN1, +-4.096 V, continuous,
// 3300 SPS, comparator as the library leaves it (traditional, active high,
// not latching, disabled). The same value ADS1X15::_requestADC writes for
// ads1014_reset()'s settings.
static const uint16_t ADS_CONFIG = 0x8000 | 0x0000 | 0x0200 | 0x0000 | (6 << 5) | 0x0008 | 0x0003;

#define XFER_TIMEOUT_US 2000  // a 2-byte read takes ~70 us
#define RETRY_US 2000         // a failed unit is tried again after this (ohmic sensing waits for it)

static I2C_HandleTypeDef* hi2c;
static int8_t current = -1;   // unit with a transfer in progress
static uint8_t current_step;
static uint32_t started_us;
static uint8_t next_unit;
static uint32_t busy_since;   // micros() when the bus was first seen busy, 0 = not
uint32_t adc_last_error;      // HAL error code << 8 | step, of the last failure (debugger)
static uint8_t txbuf[3];
static uint8_t rxbuf[2];

void adc_begin(void) {
  hi2c = Wire2.getHandle();
  for (auto& u : adc_units) u = AdcUnit{};
}

static void restart_bus(void) {
  // ends any transfer and puts the peripheral back to a known state
  Wire2.end();
  Wire2.begin();
  Wire2.setClock(I2C_BUS_SPEED);
}

static void failed(AdcUnit& u, uint32_t code) {
  adc_last_error = code << 8 | u.step;
  u.errors++;
  u.ok = 0;
  u.step = 0;  // set it up again
  u.retry_us = micros() + RETRY_US;
  restart_bus();
}

static void finish(void) {
  AdcUnit& u = adc_units[current];
  current = -1;
  if (hi2c->ErrorCode != HAL_I2C_ERROR_NONE) {
    failed(u, hi2c->ErrorCode);
    return;
  }
  switch (current_step) {
    case 0:
      u.step = 1;
      break;
    case 1:
      u.step = 2;
      break;
    default: {
      uint16_t v = (uint16_t)rxbuf[0] << 8 | rxbuf[1];
      if (u.type == ADC_TYPE_ADS1014)
        u.raw = (int16_t)v >> 4;  // 12 bits, left aligned, signed
      else
        u.raw = v & 0x0FFF;       // MCP3221: 12 bits, right aligned
      u.ok = 1;
      u.have_value = 1;
      u.reads++;
      u.value_us = micros();
    }
  }
}

static bool start(int i) {
  AdcUnit& u = adc_units[i];
  if (u.want_type != u.type || u.want_address != u.address) {
    u.type = u.want_type;
    u.address = u.want_address;
    u.step = 0;
    u.ok = 0;
    u.have_value = 0;
    u.retry_us = micros();
  }
  if (u.type != ADC_TYPE_ADS1014 && u.type != ADC_TYPE_MCP3221) return false;
  if ((int32_t)(micros() - u.retry_us) < 0) return false;
  if (u.type == ADC_TYPE_MCP3221 && u.step < 2) u.step = 2;  // nothing to set up
  // Busy for a few us after a transfer (the stop condition); a bus held
  // busy would make the HAL wait 25 ms: wait here, fail after a while.
  if (__HAL_I2C_GET_FLAG(hi2c, I2C_FLAG_BUSY)) {
    if (!busy_since) busy_since = micros() | 1;
    else if (micros() - busy_since > XFER_TIMEOUT_US) {
      busy_since = 0;
      failed(u, 0x1000);
    }
    return false;
  }
  busy_since = 0;
  uint16_t dev = (uint16_t)u.address << 1;
  HAL_StatusTypeDef st;
  current_step = u.step;
  switch (u.step) {
    case 0:  // config register
      txbuf[0] = 0x01;
      txbuf[1] = ADS_CONFIG >> 8;
      txbuf[2] = ADS_CONFIG & 0xFF;
      st = HAL_I2C_Master_Transmit_IT(hi2c, dev, txbuf, 3);
      break;
    case 1:  // pointer to the conversion register: reads need no pointer after this
      txbuf[0] = 0x00;
      st = HAL_I2C_Master_Transmit_IT(hi2c, dev, txbuf, 1);
      break;
    default:
      st = HAL_I2C_Master_Receive_IT(hi2c, dev, rxbuf, 2);
  }
  if (st != HAL_OK) {
    failed(u, 0x2000 | st);
    return false;
  }
  current = i;
  started_us = micros();
  return true;
}

void adc_service(void) {
  if (current >= 0) {
    if (HAL_I2C_GetState(hi2c) != HAL_I2C_STATE_READY) {
      if (micros() - started_us > XFER_TIMEOUT_US) {
        int8_t i = current;
        current = -1;
        failed(adc_units[i], 0x4000);
      }
      return;
    }
    finish();
  }
  // next unit in turn; the other one if this one has nothing to do
  for (int k = 0; k < 2; k++) {
    int i = next_unit;
    if (start(i)) {
      next_unit ^= 1;
      return;
    }
    if (busy_since) return;  // same unit again once the bus is free
    next_unit ^= 1;
  }
}
