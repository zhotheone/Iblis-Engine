// The experience a second shown above the experience bar (engine/patches/0669).
//     c++ -I x64/tree/Source/Include tests/xp_rate_test.cpp -o xp_rate_test && ./xp_rate_test
#undef NDEBUG
#include <assert.h>
#include "IblisXpRate.h"

int main()
{
    static IblisXpRateStrc t;
    assert(IBLIS_XpRate(&t, 0, 3000000000u) == 0);   // joining with experience is no gain
    unsigned int nExp = 3000000000u, nTick = 0;
    for (; nTick < 25 * 200; ++nTick, nExp += 400)
        IBLIS_XpRate(&t, nTick, nExp);
    assert(IBLIS_XpRate(&t, nTick, nExp) == 10000);
    assert(IBLIS_XpRate(&t, nTick, nExp) == 10000);   // paused
    for (int i = 0; i < 25 * 30; ++i)
        IBLIS_XpRate(&t, ++nTick, nExp);
    const unsigned int nHalf = IBLIS_XpRate(&t, nTick, nExp);
    assert(nHalf > 4500 && nHalf < 5500);   // half of the last minute idle
    for (int i = 0; i < 25 * 31; ++i)
        IBLIS_XpRate(&t, ++nTick, nExp);
    assert(IBLIS_XpRate(&t, nTick, nExp) == 0);
    assert(IBLIS_XpRate(&t, nTick + 25, nExp - 5000) == 0);   // died
    assert(IBLIS_XpRate(&t, nTick + 50, nExp - 4000) == 1000);
    assert(IBLIS_XpRate(&t, 1, 3500000000u) == 0);   // another game
}
