#include <Arduino.h>
#include <stdio.h>
extern "C" {
#include "ecat_slv.h"
#include "utypes.h"
};
_Objects Obj;

#include "extend32to64.h"
extend32to64 longTime;

#include "sii_provision.h"
#include "adc_reader.h"
extern uint8_t clock_from_crystal;  // clock.cpp

HardwareSerial Serial1(PA10, PA9);

uint8_t inputPin[] = {PD15, PD14, PD13, PD12, PD11, PD10,
                      PD9,  PD8,  PB15, PB14, PB13, PB12};
uint8_t outputPin[] = {PE10, PE9, PE8, PE7};

extern const uint32_t I2C_BUS_SPEED = 400000;

#include "Wire.h"
TwoWire Wire2(PB11, PB10);

#include "MyMCP3221.h"
MyMCP3221* mcp3221_1 = 0;
MyMCP3221* mcp3221_2 = 0;

#include "ADS1X15.h"
ADS1014* ads1014_1 = 0;
ADS1014* ads1014_2 = 0;

void ads1014_reset(ADS1014* ads) {
  ads->reset();
  ads->begin();
  ads->setGain(1);                  // 1=4.096V
  ads->setMode(0);                  // 0 continuous
  ads->setDataRate(6);              // Max for ads101x
  ads->readADC_Differential_0_1();  // This is the value we are interested in
}

#include <deque>
// Ohmic sensing on a voltage reader: the gap voltage between the torch and
// the work piece (THCLIP: 24 V through 2.4 kOhm once its relay has opened)
// falls on contact.
//
//  IDLE   wait for the gap voltage to rise above the limit (the relay open);
//         if it never does within OHMIC_NO_RISE_US of enable, report contact
//         (the torch touched before the relay opened) and set OHMIC_NO_RISE
//  SETUP  setupTime ms after the rise
//  PROBE  contact: below the limit, a drop from the voltage at the end of
//         SETUP, a drop between two new samples, or a drop within
//         OHMIC_WINDOW_US of samples
//  PULSE  sensed for pulseLength ms, then IDLE
// A reader error leaves the state alone (the last good value is kept); only
// enable going off resets it.
#define OHMIC_NO_RISE_US 100000u
#define OHMIC_WINDOW_US 2000u  // the old "3 cycles" at 1 ms; the card sees the latest sample once a cycle
#define OHMIC_C1 1     // below the limit
#define OHMIC_C2 2     // dropped from the reference
#define OHMIC_C3 4     // dropped between two samples
#define OHMIC_C4 8     // dropped within the window
#define OHMIC_NO_RISE 16  // gap voltage never rose after enable

class OhmicSensing {
 public:
  void handle(uint64_t now, bool valueOk, bool newSample, float inVoltage,
              float limitVoltage, float voltageDropLimit, uint32_t setupTime,
              uint16_t pulseLength, uint8_t enabled, uint8_t& sensed);

  enum OhmicStates { OHMIC_IDLE, OHMIC_SETUP, OHMIC_PROBE, OHMIC_PULSE };
  OhmicStates ohmicState = OHMIC_IDLE;
  uint32_t bits = 0;  // why the last contact was reported (OHMIC_C1...)

 private:
  void contact(uint64_t now, uint16_t pulseLength, uint8_t& sensed);
  bool wasEnabled = false;
  bool seenAbove = false;     // gap voltage above the limit since enable
  bool noRiseDone = false;
  uint64_t enabledAt = 0;
  uint64_t startTime = 0;
  uint64_t contactTime = 0;
  float refVoltage = 0;
  bool havePrev = false;
  float prevSample = 0;
  struct Sample { uint64_t t; float v; };
  std::deque<Sample> window;
};
OhmicSensing Ohm1;
OhmicSensing Ohm2;

void handleVoltageReader(float scale_in, float offset, float& outVoltage,
                         int32_t& outRaw, float& oldVoltage, float& oldRaw,
                         const AdcUnit& unit, uint8_t& readStat,
                         uint32_t& outStatus);
void lowpassFilter(float& oldLowPassGain,
                   uint32_t& oldLowpassFilterPoleFrequency,
                   float& oldLowPassFilteredVoltage,
                   uint32_t LowpassFilterPoleFrequency,
                   float LowPassFilterThresholdVoltage, float inVoltage,
                   float& outFilteredVoltage, float dt);

#define bitset(byte, nbit) ((byte) |= (1 << (nbit)))
#define bitclear(byte, nbit) ((byte) &= ~(1 << (nbit)))
#define bitflip(byte, nbit) ((byte) ^= (1 << (nbit)))
#define bitcheck(byte, nbit) ((byte) & (1 << (nbit)))

extern "C" uint32_t ESC_SYNC0cycletime(void);

// Synchronisation. Without DC (free run) loop() polls the ESC as before; with
// DC each SYNC0 starts one process data cycle (sync0Handler only notes it,
// loop() does the work: no ESC access in the interrupt).
#define SYNC0_PIN PC3
// Shortest SYNC0 cycle accepted. A process data cycle takes ~0.19 ms (the
// LAN9252's SPI; the I2C reads run in the background): at 250 us nearly every
// SYNC0 starts one, at 125 us every second one (regularly, 250 us apart).
#define SYNC0_MIN_NS 125000u
#define SYNC0_MAX_NS 100000000u // longest (the low-pass filter's time step)
#define SYNC0_LOST_US 5000      // no SYNC0 for this long: poll as without DC

volatile byte serveIRQ = 0;
volatile uint32_t irqMicros = 0;  // micros() at the last SYNC0

// Counters for a debugger (openocd: the symbol "sync_stats").
struct sync_stats_t {
  uint32_t magic;          // 0x53594E43 "SYNC"
  uint32_t sync0;          // SYNC0 interrupts
  uint32_t dig_sync0;      // process data cycles after a SYNC0
  uint32_t dc_polls;       // polls while DC is on but SYNC0 is missing
  uint32_t cycle_ns;       // SYNC0 cycle time accepted
  uint32_t rejected_ns;    // last SYNC0 cycle time refused
  uint32_t clock_xtal;     // 1 when the clock comes from the crystal
  uint32_t inputs_us;      // time of the last cb_get_inputs (I2C reads included)
  uint32_t inputs_us_max;  // the longest
  uint32_t step_us;        // time between the last two cb_get_inputs
  uint32_t step_us_max;    // the longest
  float filter_dt;         // time step the low-pass filters used last (s)
  uint32_t adc_reads[2];   // values read per unit (adc_reader)
  uint32_t adc_errors[2];  // failed transfers per unit
  uint32_t ale_us, dig_us, poll_us;  // last AL event read, DIG_process, ecat_slv_poll
  uint32_t ale_max, dig_max, poll_max;
  uint32_t outputs_us, outputs_max;  // cb_set_outputs
  uint32_t sync0_skipped;  // SYNC0s already old when the card was free
};
volatile struct sync_stats_t sync_stats;

void cb_set_outputs(void)  // Get Master outputs, slave inputs, first operation
{
  uint32_t t0 = micros();
  // Update digital output pins
  for (int i = 0; i < sizeof(outputPin); i++)
    digitalWrite(outputPin[i], bitcheck(Obj.Output4, i) ? HIGH : LOW);
  uint32_t took = micros() - t0;
  sync_stats.outputs_us = took;
  if (took > sync_stats.outputs_max) sync_stats.outputs_max = took;
}

float oldLowPassGain_1 = 0, oldLowPassGain_2 = 0;
float oldLowPassFilteredVoltage_1 = 0, oldLowPassFilteredVoltage_2 = 0;
uint32_t oldLowpassFilterPoleFrequency_1 = 0,
         oldLowpassFilterPoleFrequency_2 = 0;

// The low-pass filters' time step: the SYNC0 cycle times the SYNC0s since the
// last call with DC, else the time since the last call (free run: as fast as
// the loop goes).
static float filterTimeStep(uint32_t now) {
  static uint32_t last = 0;
  static bool have = false;
  uint32_t step = now - last;
  last = now;
  if (have) {
    sync_stats.step_us = step;
    if (step > sync_stats.step_us_max) sync_stats.step_us_max = step;
  }
  // SYNC0s since the last cycle: more than one when SYNC0 is faster than a
  // cycle and some were skipped (loop())
  static uint32_t lastSync0 = 0;
  uint32_t nSync0 = sync_stats.sync0 - lastSync0;
  lastSync0 = sync_stats.sync0;
  float dt;
  if (ESCvar.dcsync && sync_stats.cycle_ns && have && nSync0 >= 1 && nSync0 <= 1000)
    dt = 1.0e-9f * sync_stats.cycle_ns * nSync0;
  else if (have)
    dt = 1.0e-6f * step;
  else
    dt = 0.001f;
  have = true;
  if (dt > 0.1f) dt = 0.1f;  // after a pause (state change): no jump
  sync_stats.filter_dt = dt;
  return dt;
}

void cb_get_inputs(void)  // Set Master inputs, slave outputs, last operation
{
  uint32_t t0 = micros();
  float dt = filterTimeStep(t0);
  static float validData0_1 = 0.0, validVoltage0_1 = 0.0;
  static float validData0_2 = 0.0, validVoltage0_2 = 0.0;
  uint8_t stat_1, stat_2;

  for (int i = 0; i < sizeof(inputPin); i++)
    Obj.Input12 = digitalRead(inputPin[i]) == HIGH ? bitset(Obj.Input12, i)
                                                   : bitclear(Obj.Input12, i);

  // ms after the gap voltage rose (the relay is open once it has risen)
  uint32_t setupTime1 = Obj.Settings_Unit1.OhmicSensingSetupTime == 0
                           ? 10
                           : Obj.Settings_Unit1.OhmicSensingSetupTime;
  uint32_t setupTime2 = Obj.Settings_Unit2.OhmicSensingSetupTime == 0
                           ? 10
                           : Obj.Settings_Unit2.OhmicSensingSetupTime;
  uint16_t pulseTime1 = Obj.Settings_Unit1.OhmicSensingPulseLength < 3
                           ? 5
                           : Obj.Settings_Unit1.OhmicSensingPulseLength;
  uint16_t pulseTime2 = Obj.Settings_Unit2.OhmicSensingPulseLength < 3
                           ? 5
                           : Obj.Settings_Unit2.OhmicSensingPulseLength;

  adc_units[0].want_type = Obj.Settings_Unit1.I2C_devicetype;
  adc_units[0].want_address = Obj.Settings_Unit1.I2C_address;
  adc_units[1].want_type = Obj.Settings_Unit2.I2C_devicetype;
  adc_units[1].want_address = Obj.Settings_Unit2.I2C_address;
  adc_service();  // takes a finished read, starts the next: never waits
  handleVoltageReader(Obj.In_Unit1.VoltageScale, Obj.In_Unit1.VoltageOffset,
                      Obj.Out_Unit1.CalculatedVoltage, Obj.Out_Unit1.RawData,
                      validVoltage0_1, validData0_1, adc_units[0], stat_1,
                      Obj.Out_Unit1.Status);
  handleVoltageReader(Obj.In_Unit2.VoltageScale, Obj.In_Unit2.VoltageOffset,
                      Obj.Out_Unit2.CalculatedVoltage, Obj.Out_Unit2.RawData,
                      validVoltage0_2, validData0_2, adc_units[1], stat_2,
                      Obj.Out_Unit2.Status);
  for (int i = 0; i < 2; i++) {
    sync_stats.adc_reads[i] = adc_units[i].reads;
    sync_stats.adc_errors[i] = adc_units[i].errors;
  }

  lowpassFilter(oldLowPassGain_1, oldLowpassFilterPoleFrequency_1,
                oldLowPassFilteredVoltage_1,
                Obj.Settings_Unit1.LowpassFilterPoleFrequency,
                Obj.In_Unit1.LowPassFilterThresholdVoltage,
                Obj.Out_Unit1.CalculatedVoltage,
                Obj.Out_Unit1.LowpassFilteredVoltage, dt);
  lowpassFilter(oldLowPassGain_2, oldLowpassFilterPoleFrequency_2,
                oldLowPassFilteredVoltage_2,
                Obj.Settings_Unit2.LowpassFilterPoleFrequency,
                Obj.In_Unit2.LowPassFilterThresholdVoltage,
                Obj.Out_Unit2.CalculatedVoltage,
                Obj.Out_Unit2.LowpassFilteredVoltage, dt);

  // ohmic sensing on new samples only for the drop conditions
  static uint32_t lastReads[2];
  bool new1 = adc_units[0].reads != lastReads[0];
  bool new2 = adc_units[1].reads != lastReads[1];
  lastReads[0] = adc_units[0].reads;
  lastReads[1] = adc_units[1].reads;
  uint64_t now64 = longTime.extendTime(micros());  // every cycle: no wrap missed
  Ohm1.handle(now64, stat_1 == 0, new1, Obj.Out_Unit1.CalculatedVoltage,
              Obj.In_Unit1.OhmicSensingVoltageLimit,
              Obj.In_Unit1.OhmicSensingVoltageDrop, setupTime1, pulseTime1,
              Obj.In_Unit1.EnableOhmicSensing,
              Obj.Out_Unit1.OhmicSensingSensed);
  Ohm2.handle(now64, stat_2 == 0, new2, Obj.Out_Unit2.CalculatedVoltage,
              Obj.In_Unit2.OhmicSensingVoltageLimit,
              Obj.In_Unit2.OhmicSensingVoltageDrop, setupTime2, pulseTime2,
              Obj.In_Unit2.EnableOhmicSensing,
              Obj.Out_Unit2.OhmicSensingSensed);
  // Diagnostics (as before): unit 2's sensing state and contact reasons in
  // the raw data outputs
  Obj.Out_Unit1.RawData = (int)Ohm2.ohmicState;
  Obj.Out_Unit2.RawData = (int)Ohm2.bits;
  if (Ohm1.bits & OHMIC_NO_RISE) Obj.Out_Unit1.Status |= 1u << 27;
  if (Ohm2.bits & OHMIC_NO_RISE) Obj.Out_Unit2.Status |= 1u << 27;
  uint32_t took = micros() - t0;
  sync_stats.inputs_us = took;
  if (took > sync_stats.inputs_us_max) sync_stats.inputs_us_max = took;
}

uint16_t dc_checker(void);
void ESC_interrupt_enable(uint32_t mask);
void ESC_interrupt_disable(uint32_t mask);
void sync0Handler(void);

static esc_cfg_t config = {
    .user_arg = NULL,
    .use_interrupt = 1,
    .watchdog_cnt = 150,
    .set_defaults_hook = NULL,
    .pre_state_change_hook = NULL,
    .post_state_change_hook = NULL,
    .application_hook = NULL,
    .safeoutput_override = NULL,
    .pre_object_download_hook = NULL,
    .post_object_download_hook = NULL,
    .rxpdo_override = NULL,
    .txpdo_override = NULL,
    .esc_hw_interrupt_enable = ESC_interrupt_enable,
    .esc_hw_interrupt_disable = ESC_interrupt_disable,
    .esc_hw_eep_handler = NULL,
    .esc_check_dc_handler = dc_checker,
};

void setup(void) {
  sii_provision();  // first: before the LAN9252 is used
  Serial1.begin(115200);
  Serial1.printf("SII: result %ld, %lu bytes written, %lu ms\n", (long)sii_prov.result,
                 (unsigned long)sii_prov.written, (unsigned long)sii_prov.ms);
  Serial1.printf("Clock: %s, %lu Hz\n", clock_from_crystal ? "crystal" : "internal",
                 (unsigned long)SystemCoreClock);
  sync_stats.magic = 0x53594E43;
  sync_stats.clock_xtal = clock_from_crystal;

  for (int i = 0; i < sizeof(inputPin); i++)
    pinMode(inputPin[i], INPUT_PULLDOWN);
  for (int i = 0; i < sizeof(outputPin); i++) {
    pinMode(outputPin[i], OUTPUT);
    digitalWrite(outputPin[i], LOW);
  }
  // Debug leds
  pinMode(PB4, OUTPUT);
  pinMode(PB5, OUTPUT);
  pinMode(PB6, OUTPUT);
  pinMode(PB7, OUTPUT);
  digitalWrite(PB4, LOW);
  digitalWrite(PB5, LOW);
  digitalWrite(PB6, LOW);
  digitalWrite(PB7, LOW);

  Wire2.begin();
  Wire2.setClock(I2C_BUS_SPEED);
  adc_begin();

#ifdef ECAT
  ecat_slv_init(&config);
#endif

#if 0  // Uncomment for commissioning tests
// #define only one of the below
#define ADS1xxx
#undef ADC_MCP3221
   digitalWrite(outputPin[0], HIGH); // All four output leds should go high
   digitalWrite(outputPin[1], HIGH);
   digitalWrite(outputPin[2], HIGH);
   digitalWrite(outputPin[3], HIGH);
#ifdef ADC_MCP3221
   mcp3221 = new MyMCP3221(0x48, &Wire2);
#endif
#ifdef ADS1xxx
   ads1014_1 = new ADS1014(0x48, &Wire2);
   ads1014_reset(ads1014_1);
#endif
   while (1) // Search I2C bus for devices
   {
      int nDevices = 0;
      for (int i2caddr = 1; i2caddr < 127; i2caddr++)
      {
         Wire2.beginTransmission(i2caddr);
         int stat = Wire2.endTransmission();
         if (stat == 0)
         {
            Serial1.printf("I2C device found at address 0x%02x\n", i2caddr);
            nDevices++;
         }
      }
      if (!nDevices)
         Serial1.printf("No devices\n");
#ifdef ADC_MCP3221
      Serial1.printf("I2C status=%d rawdata=%d ", mcp3221->ping(), mcp3221->getData());
#endif
#ifdef ADS1xxx
      //     else Serial1.printf("I2C status=%d rawdata=%d pin0=%d pin1=%d\n", ads1014.isConnected() ? 0 : -1, ads1014.readADC_Differential_0_1(), ads1014.readADC(0), ads1014.readADC(1));
      //    Serial1.println(ads1014.toVoltage(ads1014.readADC_Differential_0_1()), 5);
      for (int i = 0; i < 10; i++)
         Serial1.println(ads1014_1->getValue());
      int dummy = 0;
      uint32_t then = micros();
      for (int i = 0; i < 1000; i++)
         dummy += ads1014_1->getValue();
      uint32_t now = micros();
      Serial1.printf("1000 I2C readings take %d microseconds\n", now - then);
      Serial1.println(ads1014_1->toVoltage(ads1014_1->getValue()), 4);
#endif
      for (int i = 0; i < 12; i++)
         Serial1.printf("%u", digitalRead(inputPin[i]));
      Serial1.println();
      delay(1000);
   }
#endif
}

void loop(void) {
#ifdef ECAT
  adc_service();
  if (serveIRQ && sync_stats.cycle_ns &&
      micros() - irqMicros > sync_stats.cycle_ns / 2000) {
    // A SYNC0 that came while the last cycle was still running: wait for the
    // next one, so the cycles keep in step with SYNC0. When SYNC0 is faster
    // than a cycle (~0.2 ms on the LAN9252's SPI), every second (third...)
    // SYNC0 starts one, at regular intervals.
    serveIRQ = 0;
    sync_stats.sync0_skipped++;
  }
  if (serveIRQ) {
    // DC: one process data cycle per SYNC0. The AL event is read here, not
    // in the interrupt: an SPI transfer there would cut into one of ours.
    serveIRQ = 0;
    uint32_t t0 = micros();
    uint16_t alEvent = ESC_ALeventread();
    uint32_t t1 = micros();
    DIG_process(alEvent, DIG_PROCESS_WD_FLAG | DIG_PROCESS_OUTPUTS_FLAG |
                             DIG_PROCESS_APP_HOOK_FLAG | DIG_PROCESS_INPUTS_FLAG);
    uint32_t t2 = micros();
    sync_stats.dig_sync0++;
    ecat_slv_poll();
    uint32_t t3 = micros();
    sync_stats.ale_us = t1 - t0;
    sync_stats.dig_us = t2 - t1;
    sync_stats.poll_us = t3 - t2;
    if (t1 - t0 > sync_stats.ale_max) sync_stats.ale_max = t1 - t0;
    if (t2 - t1 > sync_stats.dig_max) sync_stats.dig_max = t2 - t1;
    if (t3 - t2 > sync_stats.poll_max) sync_stats.poll_max = t3 - t2;
  }
  // Without DC poll every turn; with DC only when SYNC0 has stopped. Signed:
  // a SYNC0 after micros() was read gives a small negative age.
  int32_t sinceSync0 = (int32_t)(micros() - irqMicros);
  if (!ESCvar.dcsync || sinceSync0 > SYNC0_LOST_US) {
    if (ESCvar.dcsync) {
      sync_stats.dc_polls++;
      // keep the age short of wrapping (2^31 us is 36 minutes without SYNC0,
      // after which it would read as negative and polling would stop)
      noInterrupts();
      if ((int32_t)(micros() - irqMicros) > SYNC0_LOST_US) irqMicros = micros() - SYNC0_LOST_US - 1;
      interrupts();
    }
    ecat_slv();
  }
#endif
}

void sync0Handler(void) {
  // Registers of this MCU only: no ESC access here.
  irqMicros = micros();
  sync_stats.sync0++;
  serveIRQ = 1;
}

// SOES calls this on the way to SAFEOP: with DC the mask has SYNC0, without
// DC not. Only DC uses an interrupt (the SYNC0 pin).
void ESC_interrupt_enable(uint32_t mask) {
  if (mask & ESCREG_ALEVENT_DC_SYNC0) {
    ESC_ALeventmaskwrite(ESC_ALeventmaskread() | ESCREG_ALEVENT_SM2);
    irqMicros = micros();
    attachInterrupt(digitalPinToInterrupt(SYNC0_PIN), sync0Handler, RISING);
    // LAN9252 interrupt pin driver push-pull active high, and enabled
    uint32_t bits = 0x00000111;
    ESC_write(0x54, &bits, 4);
    bits = 0x00000001;
    ESC_write(0x5c, &bits, 4);
  }
}

void ESC_interrupt_disable(uint32_t mask) {
  if (mask & (ESCREG_ALEVENT_DC_SYNC0 | ESCREG_ALEVENT_SM2)) {
    detachInterrupt(digitalPinToInterrupt(SYNC0_PIN));
    serveIRQ = 0;
    ESC_ALeventmaskwrite(ESC_ALeventmaskread() & ~ESCREG_ALEVENT_SM2);
    uint32_t bits = 0x00000000;
    ESC_write(0x5c, &bits, 4);
  }
}

// The master asks for DC: accept a SYNC0 cycle the card can follow, refuse
// anything else with a clear AL error.
uint16_t dc_checker(void) {
  uint32_t ns = ESC_SYNC0cycletime();
  if (ns < SYNC0_MIN_NS || ns > SYNC0_MAX_NS) {
    sync_stats.rejected_ns = ns;
    return ALERR_DCINVALIDSYNCCFG;
  }
  sync_stats.cycle_ns = ns;
  ESCvar.dcsync = 1;
  return 0;
}

// The latest value the background reader has (adc_reader.cpp); a unit
// that failed keeps its last good value, status bit set, until it reads again.
void handleVoltageReader(float scale_in, float offset, float& outVoltage,
                         int32_t& outRaw, float& oldVoltage, float& oldRaw,
                         const AdcUnit& unit, uint8_t& readStat,
                         uint32_t& outStatus) {
  float scale = scale_in;
  if (scale == 0.0) scale = 1.0;
  int stat = 1, data0 = 0;

  if (unit.want_type == ADC_TYPE_NONE) {  // Not configured.
    readStat = 0;
    outStatus = 0;
    outVoltage = offset;
    outRaw = 0;
    return;
  }
  if (unit.type == unit.want_type && unit.ok && unit.have_value) {
    stat = 0;
    data0 = unit.raw;
  }
  if (stat == 0) {                        // Read good value
    outVoltage = scale * data0 + offset;  //
    outRaw = data0;                       // Raw voltage, read by ADC
    oldVoltage = outVoltage;
    oldRaw = data0;
  } else {  // No good value (yet): the last one
    outVoltage = oldVoltage;
    outRaw = oldRaw;
  }
  readStat = stat;
  outStatus = (unit.errors & 0x07FFFFFF) + (stat << 28);  // Put status as bits 28-31, the lower are
                                           // number of failed transfers (each a bus restart)
}

void lowpassFilter(float& oldLowPassGain,
                   uint32_t& oldLowpassFilterPoleFrequency,
                   float& oldLowPassFilteredVoltage,
                   uint32_t LowpassFilterPoleFrequency,
                   float LowPassFilterThresholdVoltage, float inVoltage,
                   float& outFilteredVoltage, float dt) {
  // Low pass filter. See lowpass in linuxcnc doc. The gain follows the
  // time step dt (s): the pole frequency holds whatever the cycle time.
  float gain = 1 - expf(-2.0f * (float)M_PI * LowpassFilterPoleFrequency * dt);
  oldLowPassGain = gain;
  oldLowpassFilterPoleFrequency = LowpassFilterPoleFrequency;
  if (inVoltage < LowPassFilterThresholdVoltage)
    outFilteredVoltage = inVoltage;  // Just forward
  else
    outFilteredVoltage = oldLowPassFilteredVoltage +
                         (inVoltage - oldLowPassFilteredVoltage) * gain;
  oldLowPassFilteredVoltage = outFilteredVoltage;
}

void OhmicSensing::contact(uint64_t now, uint16_t pulseLength, uint8_t& sensed) {
  sensed = 1;
  if (pulseLength != 0) {  // timed pulse; 0: as long as the contact lasts
    contactTime = now;
    ohmicState = OHMIC_PULSE;
  }
}

void OhmicSensing::handle(uint64_t now, bool valueOk, bool newSample,
                          float inVoltage, float limitVoltage,
                          float voltageDropLimit, uint32_t setupTime,
                          uint16_t pulseLength, uint8_t enabled,
                          uint8_t& sensed) {
  if (!enabled) {
    ohmicState = OHMIC_IDLE;
    wasEnabled = false;
    sensed = 0;
    return;
  }
  if (!wasEnabled) {  // enable came on
    wasEnabled = true;
    enabledAt = now;
    seenAbove = false;
    noRiseDone = false;
    bits = 0;
    ohmicState = OHMIC_IDLE;
  }
  if (ohmicState == OHMIC_PULSE) {  // runs its time, reader errors or not
    if (now - contactTime < (uint64_t)pulseLength * 1000) {
      sensed = 1;
      return;
    }
    ohmicState = OHMIC_IDLE;
  }
  sensed = 0;
  if (!valueOk) return;  // no new information: keep the state
  if (inVoltage > limitVoltage) seenAbove = true;
  bool drops = fabsf(voltageDropLimit) > 1e-3f;

  switch (ohmicState) {
    case OHMIC_IDLE:
      if (inVoltage > limitVoltage) {
        ohmicState = OHMIC_SETUP;
        startTime = now;
      } else if (!seenAbove && !noRiseDone && now - enabledAt > OHMIC_NO_RISE_US) {
        // the gap voltage never came: in contact before the relay opened
        // (or no gap voltage at all: relay, converter, wiring)
        noRiseDone = true;
        bits = OHMIC_C1 | OHMIC_NO_RISE;
        contact(now, pulseLength, sensed);
      }
      break;
    case OHMIC_SETUP:
      if (now - startTime >= (uint64_t)setupTime * 1000) {
        ohmicState = OHMIC_PROBE;
        startTime = now;
        refVoltage = inVoltage;  // the voltage at the end of setup
        havePrev = false;
        window.clear();
      }
      break;
    case OHMIC_PROBE: {
      if (now - startTime > 30000000) {  // Go to IDLE after 30 seconds
        ohmicState = OHMIC_IDLE;
        break;
      }
      uint32_t c = 0;
      if (inVoltage <= limitVoltage) c |= OHMIC_C1;
      if (drops && refVoltage - inVoltage >= voltageDropLimit) c |= OHMIC_C2;
      if (newSample) {
        if (drops && havePrev && prevSample - inVoltage >= voltageDropLimit) c |= OHMIC_C3;
        prevSample = inVoltage;
        havePrev = true;
        window.push_back({now, inVoltage});
        while (now - window.front().t > OHMIC_WINDOW_US) window.pop_front();
        if (drops && window.front().v - window.back().v >= voltageDropLimit) c |= OHMIC_C4;
      }
      if (c) {
        bits = c;
        contact(now, pulseLength, sensed);
      }
      break;
    }
    default:
      break;
  }
}
