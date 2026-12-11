#pragma once
#include <stdint.h>

// The THCAD's frequency on PA0 (THCAD_CTR, from the RS-485 receiver U1),
// measured in hardware: TIM2 channel 1 time-stamps the input's rising edges
// (every 1st, 2nd, 4th or 8th edge, chosen from the frequency) and DMA puts
// the time stamps in a ring buffer, so the CPU does nothing per edge. A
// window's frequency is the number of edges between its last time stamp and
// the previous window's last time stamp, divided by the time between the two
// (reciprocal counting: the resolution is one timer tick, ~12 ns, at any
// frequency, and no edge falls between windows).
//
// Windows: with DC, one per SYNC0 (thcad_sync0_isr() marks the end in the
// interrupt, thcad_update_sync0() computes it in the main loop); without
// DC, thcad_poll() makes one whenever at least 1 ms has passed.

struct thcad_status {
    uint32_t magic;     // 0x54484344 "THCD"
    uint32_t timer_hz;  // TIM2's clock
    uint32_t prescaler; // edges per time stamp: 1, 2, 4 or 8
    uint32_t windows;   // windows with a new frequency
    uint32_t restarts;  // windows thrown away (first, prescaler change, too long)
    uint32_t ranges;    // prescaler changes
    uint32_t last_n;    // time stamps in the last window
    uint32_t last_dt;   // timer ticks in the last window
    float frequency;    // Hz
};

extern volatile struct thcad_status thcad;

void thcad_begin(void);
void thcad_sync0_isr(void);   // in the SYNC0 interrupt: registers only
void thcad_update_sync0(void); // in loop() after a SYNC0
void thcad_poll(void);         // in loop() without DC
float thcad_frequency(void);
