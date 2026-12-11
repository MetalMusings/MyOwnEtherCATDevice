// THCAD frequency in hardware: see thcad_counter.h.
// TIM2 CH1 on PA0 (AF1), input capture into a ring buffer by DMA1 stream 5
// channel 3 (TIM2_CH1's request on the STM32F407). Registers are used
// directly; the Arduino core does not use TIM2 or this DMA stream.
#include <Arduino.h>
#include "thcad_counter.h"

#define RING 4096u              // time stamps; at most ~200 k/s come in
#define MAX_WINDOW_S 0.015f     // longer windows may have wrapped the ring
#define FREERUN_WINDOW_S 0.001f // without DC
#define NO_EDGE_ZERO_MS 51000u  // as before: 0 Hz after one timer wrap without edges

volatile struct thcad_status thcad;

static volatile uint32_t ring[RING];
static uint32_t prev_pos;      // ring position at the end of the last window
static uint32_t ref_time;      // time stamp the next window starts from
static bool have_ref;
static uint32_t last_poll;     // TIM2 time of the last freerun window
static uint32_t last_edge_ms;
static volatile uint32_t sync0_pos;
static float freq;

static inline uint32_t ring_pos(void)
{
    // NDTR counts down from RING; the next write goes to RING - NDTR.
    return (RING - DMA1_Stream5->NDTR) % RING;
}

static uint32_t timer_clock(void)
{
    // APB1 timers run at twice PCLK1 when APB1 is divided.
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
    return (RCC->CFGR & RCC_CFGR_PPRE1_2) ? 2 * pclk1 : pclk1;
}

static void set_prescaler(uint32_t edges)
{
    uint32_t bits = edges == 8 ? 3 : edges == 4 ? 2 : edges == 2 ? 1 : 0;
    TIM2->CCER &= ~TIM_CCER_CC1E; // also resets the input prescaler
    TIM2->CCMR1 = (TIM2->CCMR1 & ~TIM_CCMR1_IC1PSC) | (bits << TIM_CCMR1_IC1PSC_Pos);
    TIM2->CCER |= TIM_CCER_CC1E;
    thcad.prescaler = edges;
    have_ref = false; // time stamps before and after are not comparable
}

void thcad_begin(void)
{
    thcad.magic = 0x54484344;
    thcad.timer_hz = timer_clock();

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_DMA1EN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;

    // PA0: alternate function 1 (TIM2_CH1_ETR), no pull (U1 drives it).
    GPIOA->MODER = (GPIOA->MODER & ~GPIO_MODER_MODER0) | GPIO_MODER_MODER0_1;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPDR0;
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~0xFu) | 1u;

    // TIM2: free-running 32-bit counter at the timer clock.
    TIM2->CR1 = 0;
    TIM2->PSC = 0;
    TIM2->ARR = 0xFFFFFFFF;
    TIM2->EGR = TIM_EGR_UG;
    // CH1 input capture from TI1, rising edge, filter fCK_INT N=8 (pulses
    // shorter than ~0.1 us at 84 MHz are ignored), DMA request per capture.
    TIM2->CCMR1 = (1u << TIM_CCMR1_CC1S_Pos) | (3u << TIM_CCMR1_IC1F_Pos);
    TIM2->CCER = 0; // rising edge
    TIM2->DIER = TIM_DIER_CC1DE;

    // DMA1 stream 5, channel 3: TIM2->CCR1 to the ring, 32 bit, circular.
    DMA1_Stream5->CR = 0;
    while (DMA1_Stream5->CR & DMA_SxCR_EN) {
    }
    DMA1->HIFCR = DMA_HIFCR_CTCIF5 | DMA_HIFCR_CHTIF5 | DMA_HIFCR_CTEIF5 |
                  DMA_HIFCR_CDMEIF5 | DMA_HIFCR_CFEIF5;
    DMA1_Stream5->PAR = (uint32_t)&TIM2->CCR1;
    DMA1_Stream5->M0AR = (uint32_t)ring;
    DMA1_Stream5->NDTR = RING;
    DMA1_Stream5->FCR = 0; // direct mode
    DMA1_Stream5->CR = (3u << DMA_SxCR_CHSEL_Pos) | (2u << DMA_SxCR_MSIZE_Pos) |
                       (2u << DMA_SxCR_PSIZE_Pos) | DMA_SxCR_MINC | DMA_SxCR_CIRC |
                       (2u << DMA_SxCR_PL_Pos);
    DMA1_Stream5->CR |= DMA_SxCR_EN;

    prev_pos = ring_pos();
    set_prescaler(1);
    TIM2->CR1 = TIM_CR1_CEN;
    last_poll = TIM2->CNT;
    last_edge_ms = millis();
}

// Edges per time stamp from the frequency: at most ~160 k time stamps a
// second, with hysteresis.
static void range(float f)
{
    uint32_t p = thcad.prescaler;
    if (p < 8 && f / p > 160000.0f)
        p *= 2;
    else if (p > 1 && f / (p / 2) < 120000.0f)
        p /= 2;
    if (p != thcad.prescaler) {
        set_prescaler(p);
        thcad.ranges++;
    }
}

// Closes a window at ring position pos (the next free slot).
static void window(uint32_t pos)
{
    uint32_t n = (pos + RING - prev_pos) % RING;
    if (n == 0) {
        if (millis() - last_edge_ms > NO_EDGE_ZERO_MS)
            freq = 0;
        return;
    }
    last_edge_ms = millis();
    uint32_t t = ring[(pos + RING - 1) % RING];
    prev_pos = pos;
    if (have_ref) {
        uint32_t dt = t - ref_time;
        if (dt > 0 && dt < (uint32_t)(MAX_WINDOW_S * thcad.timer_hz)) {
            freq = (float)(n * thcad.prescaler) * ((float)thcad.timer_hz / (float)dt);
            thcad.windows++;
            thcad.last_n = n;
            thcad.last_dt = dt;
            thcad.frequency = freq;
        } else {
            thcad.restarts++;
        }
    } else {
        thcad.restarts++;
    }
    ref_time = t;
    have_ref = true;
    range(freq);
}

void thcad_sync0_isr(void)
{
    sync0_pos = ring_pos();
}

void thcad_update_sync0(void)
{
    window(sync0_pos);
    last_poll = TIM2->CNT;
}

void thcad_poll(void)
{
    uint32_t now = TIM2->CNT;
    if (now - last_poll < (uint32_t)(FREERUN_WINDOW_S * thcad.timer_hz))
        return;
    last_poll = now;
    window(ring_pos());
}

float thcad_frequency(void)
{
    return freq;
}
