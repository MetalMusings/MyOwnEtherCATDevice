#ifndef EXTEND32TO64
#define EXTEND32TO64

#include <stdint.h>
#ifdef ARDUINO
#include <Arduino.h>
#endif

// Extends a 32-bit microsecond counter (micros(), wraps every 71.6 minutes)
// to 64 bits. Call it at least once per wrap period. Safe to call from both
// an interrupt and the main loop.
class extend32to64
{
public:
    int64_t extendTime(uint32_t in);

private:
    uint32_t lastIn = 0;
    int64_t total = 0;
};
#endif
