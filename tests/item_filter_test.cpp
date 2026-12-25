// The item filter's language (engine/platform/ItemFilter.cpp). It needs neither the game nor its files:
//   clang++ -std=c++17 tests/item_filter_test.cpp engine/platform/ItemFilter.cpp -o item_filter_test
//   cl /std:c++17 /EHsc tests\item_filter_test.cpp engine\platform\ItemFilter.cpp
// Given filters' paths, it also reads each, fails on a line it doesn't take, and times a run over an item.
#undef NDEBUG
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include "../engine/platform/ItemFilter.h"

static std::map<std::pair<int, int>, int> gaStats, gaPlayer;   // stat, layer
static int StatOf(void* pItem, int nStat, int nLayer)
{
    auto& t = pItem ? gaStats : gaPlayer;
    const auto it = t.find({ nStat, nLayer });
    return it == t.end() ? 0 : it->second;
}
static int PriceOf(void*) { return 1234; }

static const unsigned short* U(const char16_t* s) { return (const unsigned short*)s; }
static IblisFilterItem Item(const char* szCode, int nQuality, std::initializer_list<int> aTypes)
{
    IblisFilterItem t = {};
    strcpy(t.szCode, szCode);
    t.nQuality = nQuality;
    for (const int n : aTypes)
        t.aTypes[n] = 1;
    t.nTier = -1;
    t.nItemLevel = 40, t.nCharLevel = 30, t.nBaseLevel = 10;
    t.wszName = U(u"Thing"), t.wszBaseName = U(u"Base");
    t.pItem = &t, t.Stat = StatOf, t.Price = PriceOf;
    return t;
}

static IblisFilterResult gResult;
static std::string Text(const unsigned short* wsz)   // a colour code shows as ^digit, a line as |
{
    std::string s;
    for (; *wsz; ++wsz)
        if (*wsz == 0xFF)
            s += '^', ++wsz;
        else
            s += *wsz == '\n' ? '|' : (char)*wsz;
    return s;
}
static std::string Name(const std::string& sFilter, const IblisFilterItem& tItem, int nLevel = 0)
{
    const ItemFilter t = ItemFilterRead(sFilter);
    for (const std::string& s : t.aErrors)
        printf("%s\n", s.c_str());
    assert(t.aErrors.empty());
    ItemFilterRun(t, nLevel, tItem, gResult);
    return Text(gResult.wszName);
}
static bool Is(const std::string& sCondition, const IblisFilterItem& t, int nLevel = 0)
{
    return Name("ItemDisplay[" + sCondition + "]: yes\nItemDisplay[]: no", t, nLevel) == "yes";
}

int main(int argc, char** argv)
{
    const IblisFilterItem tRune = Item("r24", 2, { 52, 53, 74 }), tGem = Item("gpy", 2, { 20, 53, 95, 101 });
    IblisFilterItem tAxe = Item("7wa", 4, { 28, 45, 46 }), tCap = Item("ci3", 6, { 37, 50, 75 });
    tAxe.nTier = 2, tAxe.nFlags = IBLIS_IF_ID | IBLIS_IF_ETH, tAxe.anPrefix[1] = 617;

    // no rule, one that hides, a name with a description, the order, comments
    assert(Name("", tRune) == "Thing" && !gResult.wszDesc[0]);
    assert(Name("ItemDisplay[r24]:", tRune).empty());
    assert(Name("ItemDisplay[]: {still told}", tRune).empty() && Text(gResult.wszDesc) == "still told");
    assert(Name("// ItemDisplay[r24]:\r\nnonsense\r\nItemDisplay[r24]: a%NAME%b // c\r\nItemDisplay[r24]: later", tRune) == "aThingb");

    // %CONTINUE% carries both on; a last rule with no braces has no description
    const std::string sCarry = "ItemDisplay[r24]: %RED%*%NAME%{one%NL%}%CONTINUE%\nItemDisplay[RUNE>20]: %NAME%!%CONTINUE%\n";
    assert(Name(sCarry + "ItemDisplay[]: %NAME%{%NAME%two}", tRune) == "^1*Thing!" && Text(gResult.wszDesc) == "one|two");
    assert(Name(sCarry, tRune) == "^1*Thing!" && Text(gResult.wszDesc) == "one");
    Name(sCarry + "ItemDisplay[]: %NAME%", tRune);
    assert(!gResult.wszDesc[0]);

    // conditions: AND binds before OR, ! takes the comparison or the brackets after it
    assert(Is("r01 OR r24 RUNE>23", tRune) && !Is("(r01 OR r24) RUNE<24", tRune) && Is("r24 AND !RUNE<24", tRune));
    assert(Is("!(r01 OR r02)", tRune) && !Is("!r24 OR r01", tRune) && Is("RUNE~20-24", tRune) && !Is("RUNE~1-23", tRune));
    assert(Is("GEM=5 GEMTYPE=6 GEMLEVEL>4", tGem) && !Is("GEM>0", tRune) && !Is("RUNE>0", tGem) && !Is("r24s", tRune));
    assert(!Is("GOLD<100", tRune) && !Is("RUNE<9", tGem) && !Is("GEM<9 OR GEMTYPE<9", tRune) && Is("!GOLD<100", tRune));
    assert(Is("WEAPON AXE ELT MAG ETH ID !NMAG 1H !2H WP1", tAxe) && !Is("ARMOR OR SWORD OR EXC OR SHOP", tAxe));
    assert(Is("CIRC ARMOR RARE", tCap) && !Is("HELM", tCap) && !Is("1H", tCap));
    assert(Is("PREFIX=617", tAxe) && Is("PREFIX~600-620", tAxe) && !Is("PREFIX=616", tAxe) && Is("!SUFFIX=617", tAxe));
    assert(Is("FILTLVL>1 CLVL=30 ILVL=40 GROUND AMAZON DIFF<1", tRune, 2) && !Is("MAPTIER<9", tRune) && Is("PRICE>1000", tRune));

    // stats, layers, sums and formulas
    gaStats = { { { 39, 0 }, 30 }, { { 41, 0 }, 10 }, { { 43, 0 }, 20 }, { { 45, 0 }, 40 }, { { 107, 54 }, 3 }, { { 188, 17 }, 2 },
                { { 204, 54 << 6 | 5 }, 1 }, { { 7, 0 }, 45 << 8 }, { { 17, 0 }, 200 } };
    gaPlayer = { { { 0, 0 }, 77 } };
    assert(Is("RES=10 FRES+CRES=50 SK54=3 TABSK17=2 CHSK54=5 LIFE=45 ED=200 MULTI107,54+MULTI188,17=5", tAxe));
    assert(Is("CHARSTAT0>76 $f(COUNT(FRES>25,LRES>25,PRES>25))=2 $f(max(1,min(FRES,99))/4)=7.5", tAxe));
    assert(Is("$f(max(1,min(FRES,99))/4==7.5) $f(if(FRES>=30,1,0)) $f(-FRES+31^1) $f((2+3)*2^3-4==36)", tAxe));
    assert(Name("Formula[X]: FRES*2+1/4\nItemDisplay[FORMULAX>60]: %FORMULAX% $f(LIFE-5)% %FRES%%PERCENT%", tAxe) == "60.25 40% 30%");
    assert(Name("ItemDisplay[]: 100% %ILVL% %nope% %gold%x", tRune) == "100% 40 %nope% ^4x");

    // aliases, in one another and in the output
    assert(Name("ItemDisplay[MINE]: TAG%NAME%\nAlias[MINE]: (LOW OR r24)\nAlias[LOW]: (r01 OR r02)\nAlias[TAG]: <%TAN%>", tRune) == "<^7>Thing");

    // %CL% and %CS% only between texts; a name has lines only where the game's has
    Name("ItemDisplay[]: x{%CL%%NAME%a%CL%%CL%b%CS%%NAME%%CS%c%CL%}", tRune);
    assert(Text(gResult.wszDesc) == "a|b c");
    assert(Name("ItemDisplay[]: a%NL%b", tRune) == "ab" && Name("ItemDisplay[]: a%NL%b", tAxe) == "a|b");

    // marks, sounds and notices, from rules past the deciding one too
    assert(Name("ItemDisplay[r24]: %DOT-0A%%NAME%\nItemDisplay[RUNE>9]: %BORDER-9b%%DOT-62%%SOUNDID-7%%TIER-1%no\nItemDisplay[RUNE>30]: %PX-01%", tRune) == "Thing");
    assert(gResult.nMarks == 2 && gResult.aMarks[0].nSize == 4 && gResult.aMarks[0].nColor == 0x9B && gResult.aMarks[1].nColor == 0x0A);
    assert(gResult.nSound == 7 && gResult.bNotify && gResult.nNotifyColor == -1);
    Name("ItemDisplay[]: %MAP%%NOTIFY-9%%TIER-1%x", tRune, 1);
    assert(gResult.bNotify && gResult.nNotifyColor == 9 && gResult.aMarks[0].nColor == 0x20);
    Name("ItemDisplay[]: %MAP%%TIER-1%x", tRune, 2);
    assert(!gResult.bNotify && gResult.nMarks == 1);

    // too long: cut, with no colour code cut in two
    std::string sLong;
    for (int i = 0; i < 300; ++i)
        sLong += "%RED%a";
    Name("ItemDisplay[]: " + sLong + "{" + sLong + "}", tRune);
    const std::string sCut = Text(gResult.wszName);
    assert(sCut.size() == 30 * 3 + 2 && sCut.compare(sCut.size() - 5, 5, "^1a^1") == 0);
    Name("ItemDisplay[]: x" + sLong, tRune);   // the limit falls in a code
    assert(Text(gResult.wszName).back() == 'a');
    std::string sDouble;
    for (int i = 0; i < 64; ++i)
        sDouble += "ItemDisplay[]: %NAME%%NAME%{%NAME%x%NAME%}%CONTINUE%\n";
    Name(sDouble, tRune);

    // what isn't understood is told, with its line, and only it is left out
    const ItemFilter tBad = ItemFilterRead("ItemDisplayFilterName[]: Some\nItemDisplay[BARARIAN]: a\nItemDisplay[(r24]: b\nItemDisplay[r24 >]: c\n"
        "ItemDisplay[FORMULAF]: d\nFormula[F]: FORMULAF\nAlias[A]: (A OR B)\nItemDisplay[A]: e\nItemDisplay[r24]: %DOT-zz%\nItemDisplay\nItemDisplay[r24]: ok\n"
        "ItemDisplay[" + std::string(5000, '(') + "]: f\nItemDisplay[" + std::string(5000, '!') + "r24]: g");
    assert(tBad.aErrors.size() == 9 && tBad.nRules == 1 && tBad.aLevels.size() == 1 && tBad.aErrors[1].compare(0, 7, "line 3:") == 0);
    ItemFilterRun(tBad, 0, tRune, gResult);
    assert(Text(gResult.wszName) == "ok");

    for (int i = 1; i < argc; ++i)
    {
        std::ifstream tFile(argv[i], std::ios::binary);
        const auto tStart = std::chrono::steady_clock::now();
        const ItemFilter t = ItemFilterRead(std::string(std::istreambuf_iterator<char>(tFile), {}));
        const auto tRead = std::chrono::steady_clock::now();
        for (int k = 0; k < 100; ++k)
            ItemFilterRun(t, k % 9, k & 1 ? tAxe : tRune, gResult);
        const std::chrono::duration<double, std::milli> fRead = tRead - tStart, fRun = std::chrono::steady_clock::now() - tRead;
        printf("%s: %d rules, %d levels, %d errors, read in %.0f ms, %.3f ms an item\n", argv[i], t.nRules, (int)t.aLevels.size(),
            (int)t.aErrors.size(), fRead.count(), fRun.count() / 100);
        for (const std::string& s : t.aErrors)
            printf("  %s\n", s.c_str());
        if (!t.nRules || !t.aErrors.empty())
            return 1;
    }
    puts("item filter: ok");
    return 0;
}
