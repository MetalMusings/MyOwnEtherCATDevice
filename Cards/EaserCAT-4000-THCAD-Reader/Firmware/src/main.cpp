#include <Arduino.h>
#include <stdio.h>
extern "C"
{
#include "ecat_slv.h"
#include "utypes.h"
};
_Objects Obj;

#include "sii_provision.h"
HardwareSerial Serial1(PA10, PA9);

#include "thcad_counter.h"
// The THCAD's frequency is measured in hardware on PA0 (THCAD_CTR): see
// thcad_counter.h. The old per-edge capture interrupt on PA2 is gone (PA2 is
// not connected on the card).

volatile uint16_t ALEventIRQ; // AL event read in loop() after a SYNC0

void cb_set_outputs(void) // Get Master outputs, slave inputs, first operation
{
   ; // Do nothing, we get Scale though.
}

void cb_get_inputs(void) // Set Master inputs, slave outputs, last operation
{
   Obj.Velocity = Obj.Scale * thcad_frequency();
}

void ESC_interrupt_enable(uint32_t mask);
void ESC_interrupt_disable(uint32_t mask);
uint16_t dc_checker(void);
void sync0Handler(void);

static esc_cfg_t config =
    {
        .user_arg = NULL,
        .use_interrupt = 1, // with DC: SYNC0 drives DIG_process; without: loop() polls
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

#define SYNC0_PIN PC3
#define SYNC0_MIN_NS 125000u   // SYNC0 cycle times accepted by dc_checker()
#define SYNC0_MAX_NS 10000000u // (thcad_counter's ring holds 15 ms)
#define SYNC0_LOST_US 5000     // no SYNC0 for this long: poll as without DC

volatile byte serveIRQ = 0;
volatile uint32_t irqMicros = 0; // micros() at the last SYNC0

// Counters for a debugger (openocd: read the symbol "sync_stats").
struct sync_stats_t {
   uint32_t magic;        // 0x53594E43 "SYNC"
   uint32_t sync0;        // SYNC0 interrupts
   uint32_t dig_sync0;    // DIG_process runs after a SYNC0
   uint32_t dc_polls;     // polls while DC is on but SYNC0 is missing (should stay 0 in OP)
   uint32_t cycle_ns;     // SYNC0 cycle time accepted
   uint32_t rejected_ns;  // last SYNC0 cycle time refused
   uint32_t clock_xtal;   // 1 when the clock comes from the crystal
};
volatile struct sync_stats_t sync_stats;
extern uint8_t clock_from_crystal; // clock.cpp

volatile uint32_t globalIRQ = 0;
void globalInt(void)
{
   globalIRQ++;
}

void setup(void)
{
   sii_provision(); // first: before the LAN9252 is used
   Serial1.begin(115200);
   Serial1.printf("SII: result %ld, %lu bytes written, %lu ms, first bytes before %02x %02x %02x %02x\n",
                  (long)sii_prov.result, (unsigned long)sii_prov.written, (unsigned long)sii_prov.ms,
                  sii_prov.before[0], sii_prov.before[1], sii_prov.before[2], sii_prov.before[3]);
   sync_stats.magic = 0x53594E43;
   sync_stats.clock_xtal = clock_from_crystal;
   Serial1.printf("Clock: %s, %lu Hz\n", clock_from_crystal ? "crystal" : "internal", (unsigned long)SystemCoreClock);

   thcad_begin();
   ecat_slv_init(&config);
   attachInterrupt(digitalPinToInterrupt(PC0), globalInt, RISING);
}

void loop(void)
{
   if (serveIRQ)
   {
      // DC: one process data cycle per SYNC0. The AL event is read here, not
      // in the interrupt: an SPI transfer there would cut into one of ours.
      serveIRQ = 0;
      thcad_update_sync0();
      ALEventIRQ = ESC_ALeventread();
      DIG_process(ALEventIRQ, DIG_PROCESS_WD_FLAG | DIG_PROCESS_OUTPUTS_FLAG |
                                  DIG_PROCESS_APP_HOOK_FLAG | DIG_PROCESS_INPUTS_FLAG);
      sync_stats.dig_sync0++;
      ecat_slv_poll();
   }
   // Without DC (free run) poll every turn; with DC only when SYNC0 has
   // stopped. Signed: a SYNC0 that comes after micros() was read gives a
   // small negative age, not a long silence.
   int32_t sinceSync0 = (int32_t)(micros() - irqMicros);
   if (!ESCvar.dcsync || sinceSync0 > SYNC0_LOST_US)
   {
      if (ESCvar.dcsync) {
        sync_stats.dc_polls++;
        // keep the age short of wrapping (2^31 us is 36 minutes without SYNC0,
        // after which it would read as negative and polling would stop)
        noInterrupts();
        if ((int32_t)(micros() - irqMicros) > SYNC0_LOST_US) irqMicros = micros() - SYNC0_LOST_US - 1;
        interrupts();
      }
      thcad_poll();
      ecat_slv();
   }
}

void sync0Handler(void)
{
   // Registers of this MCU only: no ESC access here.
   irqMicros = micros();
   thcad_sync0_isr();
   sync_stats.sync0++;
   serveIRQ = 1;
}

// SOES calls this on the way to SAFEOP: with DC the mask has SYNC0 and SM2,
// without DC only SM2. Only DC uses an interrupt (the SYNC0 pin); without DC
// loop() polls, as before.
void ESC_interrupt_enable(uint32_t mask)
{
   if (mask & ESCREG_ALEVENT_DC_SYNC0)
   {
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

void ESC_interrupt_disable(uint32_t mask)
{
   if (mask & (ESCREG_ALEVENT_DC_SYNC0 | ESCREG_ALEVENT_SM2))
   {
      detachInterrupt(digitalPinToInterrupt(SYNC0_PIN));
      serveIRQ = 0;
      ESC_ALeventmaskwrite(ESC_ALeventmaskread() & ~ESCREG_ALEVENT_SM2);
      uint32_t bits = 0x00000000;
      ESC_write(0x5c, &bits, 4);
   }
}

extern "C" uint32_t ESC_SYNC0cycletime(void);

// The master asks for DC: accept a SYNC0 cycle the measurement and the
// loop can follow, refuse anything else with a clear AL error.
uint16_t dc_checker(void)
{
   uint32_t ns = ESC_SYNC0cycletime();
   if (ns < SYNC0_MIN_NS || ns > SYNC0_MAX_NS)
   {
      sync_stats.rejected_ns = ns;
      return ALERR_DCINVALIDSYNCCFG;
   }
   sync_stats.cycle_ns = ns;
   ESCvar.dcsync = 1;
   return 0;
}
