#include "extend32to64.h"

// The step since the last call, modulo 2^32, is right across a wrap. (The old
// version added the wrap twice: after the first wrap every call jumped
// 2^32 us forward, so every time comparison was true at once.)
int64_t extend32to64::extendTime(uint32_t in)
{
#ifdef ARDUINO
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
#endif
    uint32_t step = in - lastIn;
    lastIn = in;
    total += step;
    int64_t t = total;
#ifdef ARDUINO
    __set_PRIMASK(primask);
#endif
    return t;
}
