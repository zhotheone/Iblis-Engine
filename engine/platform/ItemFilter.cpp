// The item filter (docs/MODDING.md, "Item filter"): reads and runs filters in Project Diablo 2's filter language. Rules
// are tried in order: "ItemDisplay[conditions]: name{description}". The first that matches decides, unless it has
// %CONTINUE%, whose name and description the next ones see as %NAME%. Marks, sounds and notices come from every rule that
// matches. Only the client's text and automap change: no item, drop or packet does.
#include "ItemFilter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>
#include <tuple>

namespace
{
typedef std::u16string Text;

enum Op
{
    OP_CONST, OP_CODE, OP_QUALITY, OP_FLAG, OP_WHERE, OP_TIER, OP_CLASS, OP_GROUP, OP_VALUE, OP_AFFIX,
    OP_NOT, OP_AND, OP_OR, OP_LT, OP_GT, OP_LE, OP_GE, OP_EQ, OP_NE, OP_BETWEEN,
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_POW, OP_CALL
};
enum Value
{
    V_STAT, V_STATS_LEAST, V_CHARSTAT, V_CHARGES, V_ED, V_FOOLS, V_CLVL, V_ILVL, V_QLVL, V_ALVL, V_CRAFTALVL, V_REROLLALVL,
    V_DIFF, V_MAPID, V_FILTLVL, V_PRICE, V_GOLD, V_RUNE, V_GEMLEVEL, V_GEMTYPE, V_MAXSOCKETS, V_WIDTH, V_HEIGHT, V_AREA,
    V_SPEED, V_RANGE, V_BLOCK, V_REQLVL, V_REQSTR, V_REQDEX, V_UPLVL, V_UPSTR, V_UPDEX, V_MINDMG, V_MAXDMG, V_BASEDMG, V_ZERO
};
enum Call
{
    C_IF, C_AND, C_OR, C_XOR, C_NOT, C_COUNT, C_EXP, C_LN, C_FLOOR, C_CEIL, C_ROUND, C_MIN, C_MAX, C_MOD, C_AVERAGE, C_SQRT,
    C_POW, C_ABS, C_SIGN
};
const char* const kCalls[] = { "IF", "AND", "OR", "XOR", "NOT", "COUNT", "EXP", "LN", "FLOOR", "CEIL", "ROUND", "MIN", "MAX",
    "MOD", "AVERAGE", "SQRT", "POW", "ABS", "SIGN" };

struct Node
{
    int nOp, a = 0, b = 0;
    double f = 0;
    std::vector<int> aArgs;
};

enum Piece
{
    P_TEXT, P_COLOR, P_NAME, P_BASENAME, P_NL, P_CL, P_CS, P_VALUE, P_RUNENAME, P_GEMLEVEL, P_GEMTYPE, P_CODE
};
struct Part
{
    int nKind, nArg = 0;
    Text sText = Text();
};
struct Rule
{
    int nCondition = -1;   // a node, -1 always
    bool bContinue = false, bDesc = false;
    std::vector<Part> aName, aDesc;
    std::vector<IblisFilterMark> aMarks;
    int nSound = 0, nNotifyColor = -1, nTier = 99;
    bool bNotify = true;
};
}   // namespace

struct ItemFilterProgram
{
    std::vector<Node> aNodes;   // each once, however many rules have it: an item's run works each out once
    std::vector<Rule> aRules;
};

namespace
{
// ---- names ----
struct Named { const char* szName; int nOp, a, b; };
// Item groups by itemtypes.txt row (1.14d's), as Project Diablo 2 names them. HELM leaves the circlets out.
const std::map<std::string, std::vector<int>>& Groups()
{
    static const std::map<std::string, std::vector<int>> aGroups = {
        { "ARMOR", { 50 } }, { "WEAPON", { 45 } }, { "MISC", { 52 } }, { "CLASS", { 59 } },
        { "HELM", { 37 } }, { "EQ1", { 37 } }, { "CHEST", { 3 } }, { "EQ2", { 3 } }, { "SHIELD", { 51 } }, { "EQ3", { 51 } },
        { "GLOVES", { 16 } }, { "EQ4", { 16 } }, { "BOOTS", { 15 } }, { "EQ5", { 15 } }, { "BELT", { 19 } }, { "EQ6", { 19 } },
        { "CIRC", { 75 } }, { "EQ7", { 75 } },
        { "AXE", { 28 } }, { "WP1", { 28 } }, { "MACE", { 29, 31, 36 } }, { "WP2", { 29, 31, 36 } }, { "SWORD", { 30 } },
        { "WP3", { 30 } }, { "DAGGER", { 32 } }, { "WP4", { 32 } }, { "THROWING", { 38, 42, 43, 44 } },
        { "WP5", { 38, 42, 43, 44 } }, { "JAV", { 44 } }, { "WP6", { 44 } }, { "SPEAR", { 33 } }, { "WP7", { 33 } },
        { "POLEARM", { 34 } }, { "WP8", { 34 } }, { "BOW", { 27 } }, { "WP9", { 27 } }, { "XBOW", { 35 } }, { "WP10", { 35 } },
        { "STAFF", { 26 } }, { "WP11", { 26 } }, { "WAND", { 25 } }, { "WP12", { 25 } }, { "SCEPTER", { 24 } },
        { "WP13", { 24 } }, { "CLUB", { 29 } }, { "TMACE", { 36 } }, { "HAMMER", { 31 } },
        { "DRU", { 72 } }, { "CL1", { 72 } }, { "BAR", { 71 } }, { "CL2", { 71 } }, { "DIN", { 70 } }, { "CL3", { 70 } },
        { "NEC", { 69 } }, { "CL4", { 69 } }, { "SIN", { 67 } }, { "CL5", { 67 } }, { "SOR", { 68 } }, { "CL6", { 68 } },
        { "ZON", { 60 } }, { "CL7", { 60 } },
        { "JEWELRY", { 10, 12 } }, { "CHARM", { 13 } }, { "QUIVER", { 5, 6 } } };
    return aGroups;
}
const Named kFlags[] = {
    { "INF", OP_QUALITY, 1, 0 }, { "SUP", OP_QUALITY, 3, 0 }, { "MAG", OP_QUALITY, 4, 0 }, { "SET", OP_QUALITY, 5, 0 },
    { "RARE", OP_QUALITY, 6, 0 }, { "UNI", OP_QUALITY, 7, 0 }, { "CRAFT", OP_QUALITY, 8, 0 }, { "NMAG", OP_QUALITY, 0, 0 },
    { "ID", OP_FLAG, IBLIS_IF_ID, 0 }, { "ETH", OP_FLAG, IBLIS_IF_ETH, 0 }, { "RW", OP_FLAG, IBLIS_IF_RW, 0 },
    { "GEMMED", OP_FLAG, IBLIS_IF_GEMMED, 0 }, { "1H", OP_FLAG, 0, IBLIS_IF_TWOHAND }, { "2H", OP_FLAG, IBLIS_IF_TWOHAND, 0 },
    { "NORM", OP_TIER, 0, 0 }, { "EXC", OP_TIER, 1, 0 }, { "ELT", OP_TIER, 2, 0 },
    { "GROUND", OP_WHERE, IBLIS_IF_GROUND, 0 }, { "INVENTORY", OP_WHERE, IBLIS_IF_INVENTORY, 0 },
    { "CUBE", OP_WHERE, IBLIS_IF_CUBE, 0 }, { "STASH", OP_WHERE, IBLIS_IF_STASH, 0 }, { "EQUIPPED", OP_WHERE, IBLIS_IF_EQUIPPED, 0 },
    { "MERC", OP_WHERE, IBLIS_IF_MERC, 0 }, { "SHOP", OP_WHERE, IBLIS_IF_SHOP, 0 },
    { "AMAZON", OP_CLASS, 0, 0 }, { "SORCERESS", OP_CLASS, 1, 0 }, { "NECROMANCER", OP_CLASS, 2, 0 }, { "PALADIN", OP_CLASS, 3, 0 },
    { "BARBARIAN", OP_CLASS, 4, 0 }, { "DRUID", OP_CLASS, 5, 0 }, { "ASSASSIN", OP_CLASS, 6, 0 } };
// The numbers: OP_VALUE's a, and its b (a stat: the row of itemstatcost.txt)
const Named kValues[] = {
    { "ILVL", 0, V_ILVL, 0 }, { "ALVL", 0, V_ALVL, 0 }, { "CRAFTALVL", 0, V_CRAFTALVL, 0 }, { "REROLLALVL", 0, V_REROLLALVL, 0 },
    { "QLVL", 0, V_QLVL, 0 }, { "CLVL", 0, V_CLVL, 0 }, { "DIFF", 0, V_DIFF, 0 }, { "MAPID", 0, V_MAPID, 0 },
    { "FILTLVL", 0, V_FILTLVL, 0 }, { "PRICE", 0, V_PRICE, 0 }, { "SELLPRICE", 0, V_PRICE, 0 }, { "GOLD", 0, V_GOLD, 0 },
    { "RUNE", 0, V_RUNE, 0 }, { "RUNENUM", 0, V_RUNE, 0 }, { "GEM", 0, V_GEMLEVEL, 0 }, { "GEMLEVEL", 0, V_GEMLEVEL, 0 },
    { "GEMTYPE", 0, V_GEMTYPE, 0 }, { "MAXSOCKETS", 0, V_MAXSOCKETS, 0 }, { "MAXSOCK", 0, V_MAXSOCKETS, 0 },
    { "WIDTH", 0, V_WIDTH, 0 }, { "HEIGHT", 0, V_HEIGHT, 0 }, { "AREA", 0, V_AREA, 0 }, { "WPNSPD", 0, V_SPEED, 0 },
    { "RANGE", 0, V_RANGE, 0 }, { "BASEBLOCK", 0, V_BLOCK, 0 }, { "LVLREQ", 0, V_REQLVL, 0 }, { "REQLVL", 0, V_REQLVL, 0 },
    { "REQSTR", 0, V_REQSTR, 0 }, { "REQDEX", 0, V_REQDEX, 0 }, { "UPLVL", 0, V_UPLVL, 0 }, { "UPSTR", 0, V_UPSTR, 0 },
    { "UPDEX", 0, V_UPDEX, 0 }, { "MINDMG", 0, V_MINDMG, 0 }, { "MAXDMG", 0, V_MAXDMG, 0 },
    { "BASEMINONEH", 0, V_BASEDMG, 0 }, { "BASEMAXONEH", 0, V_BASEDMG, 1 }, { "BASEMINTWOH", 0, V_BASEDMG, 2 },
    { "BASEMAXTWOH", 0, V_BASEDMG, 3 }, { "BASEMINTHROW", 0, V_BASEDMG, 4 }, { "BASEMAXTHROW", 0, V_BASEDMG, 5 },
    { "ED", 0, V_ED, 0 }, { "FOOLS", 0, V_FOOLS, 0 }, { "RES", 0, V_STATS_LEAST, 39 }, { "MAXRES", 0, V_STATS_LEAST, 40 },
    { "ALLATTRIB", 0, V_STATS_LEAST, 0 }, { "MAPTIER", 0, V_ZERO, 0 },
    { "SOCK", 0, V_STAT, 194 }, { "SOCKETS", 0, V_STAT, 194 }, { "QTY", 0, V_STAT, 70 }, { "DEF", 0, V_STAT, 31 },
    { "EDEF", 0, V_STAT, 16 }, { "EDAM", 0, V_STAT, 17 }, { "AR", 0, V_STAT, 19 }, { "ARPER", 0, V_STAT, 119 },
    { "FRES", 0, V_STAT, 39 }, { "LRES", 0, V_STAT, 41 }, { "CRES", 0, V_STAT, 43 }, { "PRES", 0, V_STAT, 45 },
    { "FRW", 0, V_STAT, 96 }, { "IAS", 0, V_STAT, 93 }, { "FCR", 0, V_STAT, 105 }, { "FHR", 0, V_STAT, 99 },
    { "FBR", 0, V_STAT, 102 }, { "STR", 0, V_STAT, 0 }, { "DEX", 0, V_STAT, 2 }, { "LIFE", 0, V_STAT, 7 },
    { "MANA", 0, V_STAT, 9 }, { "MFIND", 0, V_STAT, 80 }, { "GFIND", 0, V_STAT, 79 }, { "MAEK", 0, V_STAT, 138 },
    { "DTM", 0, V_STAT, 114 }, { "REPLIFE", 0, V_STAT, 74 }, { "REPAIR", 0, V_STAT, 252 }, { "ALLSK", 0, V_STAT, 127 },
    { "MAXDUR", 0, V_STAT, 73 } };
// The colours: the game's text colour, and the palette's for a mark in it. The four Project Diablo 2 adds are the nearest.
const Named kColors[] = {
    { "WHITE", 0, 0, 0x20 }, { "RED", 0, 1, 0x62 }, { "GREEN", 0, 2, 0x84 }, { "BLUE", 0, 3, 0x97 }, { "GOLD", 0, 4, 0x53 },
    { "GRAY", 0, 5, 0x1D }, { "BLACK", 0, 6, 0x21 }, { "TAN", 0, 7, 0x5A }, { "ORANGE", 0, 8, 0x60 }, { "YELLOW", 0, 9, 0x6D },
    { "DARK_GREEN", 0, 10, 0x77 }, { "PURPLE", 0, 11, 0x9B }, { "CORAL", 0, 1, 0x62 }, { "SAGE", 0, 2, 0x84 },
    { "TEAL", 0, 3, 0x9F }, { "LIGHT_GRAY", 0, 5, 0x1D } };

template <size_t N> const Named* Find(const Named (&aNames)[N], const std::string& s)
{
    for (const Named& t : aNames)
        if (s == t.szName)
            return &t;
    return nullptr;
}

std::string Upper(std::string s)
{
    for (char& c : s)
        c = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    return s;
}
bool Digit(char c) { return c >= '0' && c <= '9'; }
bool Word(char c) { return Digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

std::string Trim(const std::string& s)
{
    const size_t n = s.find_first_not_of(" \t"), nEnd = s.find_last_not_of(" \t");
    return n == std::string::npos ? "" : s.substr(n, nEnd - n + 1);
}

// ---- reading conditions and formulas ----
struct Reader
{
    ItemFilterProgram& tProgram;
    const std::map<std::string, std::string>& aFormulas;
    std::map<std::tuple<int, int, int, double>, int>& aHave;
    std::string s = std::string();
    size_t i = 0;
    int nDepth = 0;   // brackets and formulas in one another

    struct Deeper
    {
        int& n;
        explicit Deeper(int& nDepth) : n(nDepth)
        {
            if (++n > 200)
            {
                --n;
                throw std::runtime_error("too many brackets in one another");
            }
        }
        ~Deeper() { --n; }
    };

    int Add(int nOp, int a = 0, int b = 0, double f = 0)
    {
        const bool bOwn = nOp == OP_BETWEEN || nOp == OP_CALL;   // its values are set after
        const auto it = bOwn ? aHave.end() : aHave.find({ nOp, a, b, f });
        if (it != aHave.end())
            return it->second;
        if (!bOwn)
            aHave[{ nOp, a, b, f }] = (int)tProgram.aNodes.size();
        Node t;
        t.nOp = nOp, t.a = a, t.b = b, t.f = f;
        tProgram.aNodes.push_back(t);
        return (int)tProgram.aNodes.size() - 1;
    }
    void Space() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i; }
    bool Take(const char* sz)
    {
        const size_t n = strlen(sz);
        if (s.compare(i, n, sz) != 0)
            return false;
        i += n;
        return true;
    }
    std::string Ident()
    {
        const size_t n = i;
        while (i < s.size() && Word(s[i]))
            ++i;
        return s.substr(n, i - n);
    }
    bool TakeWord(const char* sz)
    {
        const size_t n = i;
        if (Ident() == sz)
            return true;
        i = n;
        return false;
    }
    [[noreturn]] void Fail(const std::string& sWhat) { throw std::runtime_error(sWhat); }
    void Close()
    {
        Space();
        if (!Take(")"))
            Fail(i < s.size() ? "\")\" expected before \"" + s.substr(i, 20) + "\"" : "\")\" is missing");
    }

    // A number's name, -1 when it is none
    int Number(const std::string& sName)
    {
        if (const Named* p = Find(kValues, sName))
            return Add(OP_VALUE, p->a, p->b);
        size_t n = sName.size();
        while (n && Digit(sName[n - 1]))
            --n;
        if (n == sName.size() || sName.size() - n > 5)
            return -1;
        const std::string sKind = sName.substr(0, n);
        const int nRow = atoi(sName.c_str() + n);
        // a stat's layer goes with it: 512 rows of itemstatcost.txt at most
        const struct { const char* szKind; int nStat; } aLayered[] = { { "SK", 107 }, { "OS", 97 }, { "CLSK", 83 }, { "TABSK", 188 } };
        for (const auto& t : aLayered)
            if (sKind == t.szKind)
                return nRow > 0xFFFF ? -1 : Add(OP_VALUE, V_STAT, t.nStat | nRow << 9);
        if (sKind == "STAT")
            return Add(OP_VALUE, nRow < 512 ? V_STAT : V_ZERO, nRow);
        if (sKind == "CHARSTAT")
            return Add(OP_VALUE, nRow < 512 ? V_CHARSTAT : V_ZERO, nRow);
        if (sKind == "CHSK")
            return Add(OP_VALUE, nRow < 1024 ? V_CHARGES : V_ZERO, nRow);
        if (sKind == "MULTI" && i < s.size() && s[i] == ',')
        {
            ++i;
            const std::string sLayer = Ident();
            const int nLayer = atoi(sLayer.c_str());
            if (sLayer.empty() || nRow >= 512 || nLayer > 0xFFFF)
                Fail("MULTI needs a stat and its layer, as MULTI107,54");
            return Add(OP_VALUE, V_STAT, nRow | nLayer << 9);
        }
        return -1;
    }

    // What both have: numbers, names, $f() and a formula's name
    int Atom(bool bFormula)
    {
        Space();
        if (i < s.size() && (Digit(s[i]) || s[i] == '-' || s[i] == '.'))
        {
            // an item's code may start with a digit
            size_t n = i + (s[i] == '-');
            while (n < s.size() && (Digit(s[n]) || s[n] == '.'))
                ++n;
            if (n > i + (s[i] == '-') && (bFormula || n >= s.size() || !Word(s[n])))
            {
                const double f = atof(s.substr(i, n - i).c_str());
                i = n;
                return Add(OP_CONST, 0, 0, f);
            }
            if (s[i] == '-')
                Fail("a number is expected after \"-\"");
        }
        if (Take("$f("))
        {
            Deeper tDeeper(nDepth);
            const int n = Compare();
            Close();
            return n;
        }
        const std::string sName = Ident();
        if (sName.empty())
            Fail(i < s.size() ? "unexpected \"" + s.substr(i, 20) + "\"" : "a condition is missing at the end");
        if (sName == "TRUE" || sName == "FALSE")
            return Add(OP_CONST, 0, 0, sName == "TRUE");
        if (bFormula)
            for (int n = 0; n < (int)(sizeof(kCalls) / sizeof(kCalls[0])); ++n)
                if (Upper(sName) == kCalls[n] && (Space(), Take("(")))
                    return CallOf(n);
        if (const Named* p = Find(kFlags, sName))
            return Add(p->nOp, p->a, p->b);
        const auto itGroup = Groups().find(sName);
        if (itGroup != Groups().end())
        {
            const int n = Add(OP_GROUP, itGroup->first == "HELM" || itGroup->first == "EQ1", (int)std::distance(Groups().begin(), itGroup));
            tProgram.aNodes[n].aArgs = itGroup->second;
            return n;
        }
        if (sName == "PREFIX" || sName == "SUFFIX" || sName == "AUTOMOD")
            return Add(OP_AFFIX, sName == "PREFIX" ? 0 : sName == "SUFFIX" ? 1 : 2);
        if (sName.compare(0, 7, "FORMULA") == 0)
        {
            const auto it = aFormulas.find(sName.substr(7));
            if (it != aFormulas.end())
            {
                Deeper tDeeper(nDepth);
                const std::string sOuter = s;
                const size_t nOuter = i;
                s = it->second, i = 0;
                const int n = Compare();
                Space();
                if (i < s.size())
                    Fail("unexpected \"" + s.substr(i, 20) + "\" in the formula");
                s = sOuter, i = nOuter;
                return n;
            }
        }
        const int nNumber = Number(sName);
        if (nNumber >= 0)
            return nNumber;
        // an item's code: 3 or 4 letters and digits; what this game doesn't have matches nothing
        if (sName.size() == 3 || sName.size() == 4)
        {
            unsigned int nCode = 0;
            for (size_t n = 0; n < sName.size(); ++n)
                if (sName[n] >= 'A' && sName[n] <= 'Z')
                    Fail("\"" + sName + "\" isn't a condition");
                else
                    nCode |= (unsigned int)(unsigned char)sName[n] << (8 * n);
            return Add(OP_CODE, (int)nCode);
        }
        Fail("\"" + sName + "\" isn't a condition");
    }

    // ---- formulas ----
    int CallOf(int nCall)
    {
        Deeper tDeeper(nDepth);
        std::vector<int> aArgs;
        do
            aArgs.push_back(Compare());
        while (Space(), Take(","));
        Close();
        const size_t nNeeded = nCall == C_IF ? 3 : nCall == C_MOD || nCall == C_POW ? 2 : 1;
        if (aArgs.size() < nNeeded)
            Fail(std::string(kCalls[nCall]) + " needs " + std::to_string(nNeeded) + " values");
        const int n = Add(OP_CALL, nCall);
        tProgram.aNodes[n].aArgs = aArgs;
        return n;
    }
    int Factor()
    {
        Space();
        Deeper tDeeper(nDepth);
        int n;
        if (i < s.size() && s[i] == '!' && s.compare(i, 2, "!=") != 0)
        {
            ++i;
            const int nInner = Factor();
            return Add(OP_NOT, nInner);
        }
        if (i + 1 < s.size() && s[i] == '-' && !Digit(s[i + 1]))
        {
            ++i;
            const int nZero = Add(OP_CONST), nInner = Factor();
            return Add(OP_SUB, nZero, nInner);
        }
        if (Take("("))
        {
            n = Compare();
            Close();
        }
        else
            n = Atom(true);
        Space();
        if (Take("^"))
        {
            const int nPower = Factor();
            return Add(OP_POW, n, nPower);
        }
        return n;
    }
    int Term()
    {
        int n = Factor();
        for (;;)
        {
            Space();
            const int nOp = Take("*") ? OP_MUL : Take("/") ? OP_DIV : -1;
            if (nOp < 0)
                return n;
            const int nRight = Factor();
            n = Add(nOp, n, nRight);
        }
    }
    int Sum()
    {
        int n = Term();
        for (;;)
        {
            Space();
            const int nOp = Take("+") ? OP_ADD : Take("-") ? OP_SUB : -1;
            if (nOp < 0)
                return n;
            const int nRight = Term();
            n = Add(nOp, n, nRight);
        }
    }
    int Comparison()
    {
        Space();
        return Take("==") ? OP_EQ : Take("!=") ? OP_NE : Take("<=") ? OP_LE : Take(">=") ? OP_GE : Take("<") ? OP_LT
            : Take(">") ? OP_GT : Take("=") ? OP_EQ : -1;
    }
    int Compare()
    {
        const int n = Sum(), nOp = Comparison();
        if (nOp < 0)
            return n;
        const int nRight = Sum();
        return Add(nOp, n, nRight);
    }

    // ---- conditions ----
    int Unary()
    {
        Space();
        Deeper tDeeper(nDepth);
        if (Take("!"))
        {
            const int nInner = Unary();
            return Add(OP_NOT, nInner);
        }
        int n;
        if (Take("("))
        {
            n = Or();
            Close();
        }
        else
            n = Atom(false);
        while (Space(), Take("+"))
        {
            const int nRight = Atom(false);
            n = Add(OP_ADD, n, nRight);
        }
        if (Take("~"))
        {
            const int nLow = Atom(false);
            Space();
            if (!Take("-"))
                Fail("\"~\" needs two numbers, as ILVL~1-20");
            const int nHigh = Atom(false), nBetween = Add(OP_BETWEEN, n);
            tProgram.aNodes[nBetween].aArgs = { nLow, nHigh };
            return nBetween;
        }
        const int nOp = Comparison();
        if (nOp < 0)
            return n;
        const int nRight = Atom(false);
        return Add(nOp, n, nRight);
    }
    int And()
    {
        int n = Unary();
        for (;;)
        {
            Space();
            const size_t nAt = i;
            if (i >= s.size() || s[i] == ')' || TakeWord("OR"))
            {
                i = nAt;
                return n;
            }
            TakeWord("AND");
            const int nRight = Unary();
            n = Add(OP_AND, n, nRight);
        }
    }
    int Or()
    {
        int n = And();
        while (Space(), TakeWord("OR"))
        {
            const int nRight = And();
            n = Add(OP_OR, n, nRight);
        }
        return n;
    }
    int All(bool bFormula)
    {
        const int n = bFormula ? Compare() : Or();
        Space();
        if (i < s.size())
            Fail("unexpected \"" + s.substr(i, 20) + "\"");
        return n;
    }
};

// ---- reading a rule's output ----
// UTF-8, or byte by byte (an ANSI file)
Text Wide(const std::string& s)
{
    Text sOut;
    bool bUtf8 = true;
    for (size_t i = 0; i < s.size() && bUtf8;)
    {
        const unsigned char c = (unsigned char)s[i];
        const int n = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        unsigned int nChar = n > 0 ? c & (0x3F >> n) : c;
        bUtf8 = n >= 0 && i + (size_t)n < s.size();
        for (int k = 1; bUtf8 && k <= n; ++k)
        {
            bUtf8 = ((unsigned char)s[i + k] & 0xC0) == 0x80;
            nChar = nChar << 6 | ((unsigned char)s[i + k] & 0x3F);
        }
        i += n + 1;
        sOut += (char16_t)(nChar > 0xFFFF ? '?' : nChar);   // the game's fonts have no more
    }
    if (!bUtf8)
    {
        sOut.clear();
        for (const char c : s)
            sOut += (char16_t)(unsigned char)c;
    }
    for (char16_t& c : sOut)
        if (c == 0xFF)
            c = 'y';   // it starts a colour code
    return sOut;
}

void PartText(std::vector<Part>& aParts, const std::string& s)
{
    if (s.empty())
        return;
    if (aParts.empty() || aParts.back().nKind != P_TEXT)
        aParts.push_back({ P_TEXT });
    std::string sText;
    for (const char c : s)
        sText += c == '\t' ? std::string("  ") : std::string(1, c);
    aParts.back().sText += Wide(sText);
}

int Hex(const std::string& s)
{
    char* pEnd = nullptr;
    const long n = strtol(s.c_str(), &pEnd, 16);
    return s.empty() || s.size() > 2 || *pEnd ? -1 : (int)n;
}

void ReadOutput(Reader& tReader, const std::string& s, Rule& tRule)
{
    std::vector<Part>* pParts = &tRule.aName;
    int nMarkColor = 0x20;   // %MAP% without a colour has the text's
    std::string sText;
    const auto Flush = [&] { PartText(*pParts, sText); sText.clear(); };
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '{' && pParts == &tRule.aName)
        {
            Flush();
            tRule.bDesc = true;
            pParts = &tRule.aDesc;
            continue;
        }
        if (s[i] == '}' && pParts == &tRule.aDesc)
        {
            Flush();
            pParts = &tRule.aName;
            continue;
        }
        if (s.compare(i, 3, "$f(") == 0)
        {
            Flush();
            tReader.s = s, tReader.i = i;
            const int nNode = tReader.Atom(false);
            pParts->push_back({ P_VALUE, nNode });
            i = tReader.i - 1;
            continue;
        }
        const size_t nEnd = s[i] == '%' ? s.find('%', i + 1) : std::string::npos;
        if (nEnd == std::string::npos)
        {
            sText += s[i];
            continue;
        }
        const std::string sKey = Upper(s.substr(i + 1, nEnd - i - 1));
        const size_t nDash = sKey.find('-');
        const std::string sKind = sKey.substr(0, nDash), sArg = nDash == std::string::npos ? "" : sKey.substr(nDash + 1);
        const Named* pColor = Find(kColors, sKey);
        const struct { const char* szKey; int nKind; } aPlain[] = { { "NAME", P_NAME }, { "BASENAME", P_BASENAME }, { "NL", P_NL },
            { "CL", P_CL }, { "CS", P_CS }, { "RUNENAME", P_RUNENAME }, { "GEMLEVEL", P_GEMLEVEL }, { "GEMTYPE", P_GEMTYPE },
            { "CODE", P_CODE } };
        const struct { const char* szKey; int nSize; } aMarks[] = { { "PX", 1 }, { "DOT", 2 }, { "MAP", 3 }, { "BORDER", 4 } };
        int nPlain = -1, nSize = 0;
        for (const auto& t : aPlain)
            if (sKey == t.szKey)
                nPlain = t.nKind;
        for (const auto& t : aMarks)
            if (sKind == t.szKey)
                nSize = t.nSize;
        if (pColor || nPlain >= 0)
        {
            Flush();
            pParts->push_back({ pColor ? P_COLOR : nPlain, pColor ? pColor->a : 0 });
            if (pColor)
                nMarkColor = pColor->b;
        }
        else if (sKey == "CONTINUE")
            tRule.bContinue = true;
        else if (nSize)
        {
            const int nColor = sArg.empty() ? nMarkColor : Hex(sArg);
            if (nColor < 0)
                tReader.Fail("%" + sKey + "% has no colour of the palette (00 to FF)");
            tRule.aMarks.push_back({ nSize, nColor });
        }
        else if (sKind == "SOUNDID" && !sArg.empty())
            tRule.nSound = atoi(sArg.c_str());
        else if (sKind == "TIER" && !sArg.empty())
            tRule.nTier = atoi(sArg.c_str());
        else if (sKind == "NOTIFY" && !sArg.empty())
        {
            static const int aColors[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 2, 0, 6, 0 };
            tRule.bNotify = sArg != "DEAD";
            if (tRule.bNotify && Hex(sArg) >= 0 && Hex(sArg) < 16)
                tRule.nNotifyColor = aColors[Hex(sArg)];
        }
        else if (sKey == "PERCENT")
            sText += '%';
        else
        {
            // %a number's name%; else the sign is text and what follows is read on
            int nNode = -1;
            const bool bName = !sKey.empty() && std::all_of(sKey.begin(), sKey.end(), [](char c) { return Word(c) || c == ','; });
            if (bName && sKey.compare(0, 7, "FORMULA") == 0)
            {
                tReader.s = sKey, tReader.i = 0;
                nNode = tReader.Atom(true);
            }
            else if (bName)
            {
                tReader.s = sKey, tReader.i = 0;
                const std::string sName = tReader.Ident();
                nNode = tReader.Number(sName);
            }
            if (nNode < 0)
            {
                sText += '%';
                continue;
            }
            Flush();
            pParts->push_back({ P_VALUE, nNode });
        }
        i = nEnd;
    }
    Flush();
}

// ---- running ----
struct Run
{
    const ItemFilterProgram& tProgram;
    const IblisFilterItem& tItem;
    int nLevel;
    std::vector<double> aDone = std::vector<double>(tProgram.aNodes.size(), NAN);   // by node
    int nPrice = -1;
    unsigned int nCode = 0;

    int Stat(int nStat, int nLayer)
    {
        const int n = tItem.Stat ? tItem.Stat(tItem.pItem, nStat, nLayer) : 0;
        return nStat >= 6 && nStat <= 11 ? n >> 8 : n;   // life, mana and stamina are in 256ths
    }
    // The level its affixes are rolled at (ITEMMODS: the base's level, and its magic level)
    int AffixLevel(int nItemLevel)
    {
        const int nBase = tItem.nBaseLevel;
        const int n = std::max(std::min(nItemLevel, 99), nBase);
        const int nAffix = tItem.nMagicLevel > 0 ? n + tItem.nMagicLevel : n < 99 - nBase / 2 ? n - nBase / 2 : 2 * n - 99;
        return std::min(std::max(nAffix, 1), 99);
    }
    int Rune() const
    {
        const char* sz = tItem.szCode;
        return tItem.aTypes[74] && sz[0] == 'r' && Digit(sz[1]) && Digit(sz[2]) ? atoi(sz + 1) : 0;
    }
    // 1 chipped ... 5 perfect; 1 amethyst, 2 diamond, 3 emerald, 4 ruby, 5 sapphire, 6 topaz, 7 skull
    int Gem(bool bType) const
    {
        for (int n = bType ? 96 : 91; tItem.aTypes[20] && n <= (bType ? 102 : 95); ++n)
            if (tItem.aTypes[n])
                return n - (bType ? 95 : 90);
        return 0;
    }
    double ValueOf(int nValue, int b)
    {
        switch (nValue)
        {
        case V_STAT: return Stat(b & 511, b >> 9);
        case V_STATS_LEAST:
        {
            // all resistances (39, 41, 43, 45), their maximums (40 ...), or all attributes (0 to 3): the least of them
            int n = Stat(b, 0);
            for (int k = 1; k < 4; ++k)
                n = std::min(n, Stat(b + k * (b ? 2 : 1), 0));
            return n;
        }
        case V_CHARSTAT:
        {
            const int n = tItem.Stat ? tItem.Stat(nullptr, b, 0) : 0;
            return b >= 6 && b <= 11 ? n >> 8 : n;
        }
        case V_CHARGES:
            for (int n = 63; n > 0; --n)
                if (Stat(204, b << 6 | n))
                    return n;
            return 0;
        case V_ED: return Stat(tItem.aTypes[45] ? 17 : 16, 0);
        case V_FOOLS: return Stat(218, 0) > 0 && Stat(224, 0) > 0;
        case V_CLVL: return tItem.nCharLevel;
        case V_ILVL: return tItem.nItemLevel;
        case V_QLVL: return tItem.nBaseLevel;
        case V_ALVL: return AffixLevel(tItem.nItemLevel);
        case V_CRAFTALVL: return AffixLevel(tItem.nCharLevel / 2 + tItem.nItemLevel / 2);
        case V_REROLLALVL: return AffixLevel(tItem.nQuality == 6 ? tItem.nCharLevel * 2 / 5 + tItem.nItemLevel * 2 / 5 : tItem.nItemLevel);
        case V_DIFF: return tItem.nDifficulty;
        case V_MAPID: return tItem.nArea;
        case V_FILTLVL: return nLevel;
        case V_PRICE:
            if (nPrice < 0)
                nPrice = tItem.Price ? std::max(tItem.Price(tItem.pItem), 0) : 0;
            return nPrice;
        case V_GOLD: return Stat(14, 0);
        case V_RUNE: return Rune();
        case V_GEMLEVEL: return Gem(false);
        case V_GEMTYPE: return Gem(true);
        case V_MAXSOCKETS: return tItem.nMaxSockets;
        case V_WIDTH: return tItem.nWidth;
        case V_HEIGHT: return tItem.nHeight;
        case V_AREA: return tItem.nWidth * tItem.nHeight;
        case V_SPEED: return tItem.nSpeed;
        case V_RANGE: return tItem.nRange;
        case V_BLOCK: return tItem.nBlock;
        case V_REQLVL: return tItem.nReqLevel;
        case V_REQSTR: return tItem.nReqStr;
        case V_REQDEX: return tItem.nReqDex;
        case V_UPLVL: return tItem.nUpLevel;
        case V_UPSTR: return tItem.nUpStr;
        case V_UPDEX: return tItem.nUpDex;
        case V_MINDMG: return tItem.nMinDamage;
        case V_MAXDMG: return tItem.nMaxDamage;
        case V_BASEDMG: return tItem.anBase[b];
        }
        return 0;
    }
    double CallOf(const Node& t)
    {
        const auto Arg = [&](size_t n) { return Eval(t.aArgs[n]); };
        double f = 0;
        switch (t.a)
        {
        case C_IF: return Arg(0) ? Arg(1) : Arg(2);
        case C_AND:
            for (const int n : t.aArgs)
                if (!Eval(n))
                    return 0;
            return 1;
        case C_OR:
            for (const int n : t.aArgs)
                if (Eval(n))
                    return 1;
            return 0;
        case C_XOR:
        case C_COUNT:
            for (const int n : t.aArgs)
                f += Eval(n) != 0;
            return t.a == C_COUNT ? f : (int)f & 1;
        case C_NOT: return !Arg(0);
        case C_EXP: return exp(Arg(0));
        case C_LN: return Arg(0) > 0 ? log(Arg(0)) : 0;
        case C_FLOOR: return floor(Arg(0));
        case C_CEIL: return ceil(Arg(0));
        case C_ROUND: return round(Arg(0));
        case C_MIN:
        case C_MAX:
            f = Arg(0);
            for (size_t n = 1; n < t.aArgs.size(); ++n)
                f = t.a == C_MIN ? std::min(f, Arg(n)) : std::max(f, Arg(n));
            return f;
        case C_MOD: return Arg(1) ? fmod(Arg(0), Arg(1)) : 0;
        case C_AVERAGE:
            for (const int n : t.aArgs)
                f += Eval(n);
            return f / (double)t.aArgs.size();
        case C_SQRT: return sqrt(std::max(Arg(0), 0.0));
        case C_POW: return pow(Arg(0), Arg(1));
        case C_ABS: return fabs(Arg(0));
        case C_SIGN: f = Arg(0); return (f > 0) - (f < 0);
        }
        return 0;
    }
    static bool Is(int nOp, double a, double b)
    {
        return nOp == OP_LT ? a < b : nOp == OP_GT ? a > b : nOp == OP_LE ? a <= b : nOp == OP_GE ? a >= b : nOp == OP_NE ? a != b : a == b;
    }
    double Eval(int nNode)
    {
        if (std::isnan(aDone[nNode]))
            aDone[nNode] = WorkOut(nNode);
        return aDone[nNode];
    }
    double WorkOut(int nNode)
    {
        const Node& t = tProgram.aNodes[nNode];
        switch (t.nOp)
        {
        case OP_CONST: return t.f;
        case OP_CODE: return (unsigned int)t.a == nCode;
        case OP_QUALITY: return t.a ? tItem.nQuality == t.a || (t.a == 8 && tItem.nQuality == 9) : tItem.nQuality <= 3;
        case OP_FLAG: return t.b ? tItem.aTypes[45] && !(tItem.nFlags & t.b) : (tItem.nFlags & t.a) != 0;
        case OP_WHERE: return tItem.nWhere == t.a;
        case OP_TIER: return tItem.nTier == t.a;
        case OP_CLASS: return tItem.nClass == t.a;
        case OP_GROUP:
            for (const int n : t.aArgs)
                if (tItem.aTypes[n])
                    return !(t.a && tItem.aTypes[75]);
            return 0;
        case OP_VALUE: return ValueOf(t.a, t.b);
        case OP_AFFIX: return 0;
        case OP_NOT: return !Eval(t.a);
        case OP_AND: return Eval(t.a) && Eval(t.b);
        case OP_OR: return Eval(t.a) || Eval(t.b);
        case OP_ADD: return Eval(t.a) + Eval(t.b);
        case OP_SUB: return Eval(t.a) - Eval(t.b);
        case OP_MUL: return Eval(t.a) * Eval(t.b);
        case OP_DIV: { const double f = Eval(t.b); return f ? Eval(t.a) / f : 0; }
        case OP_POW: return pow(Eval(t.a), Eval(t.b));
        case OP_CALL: return CallOf(t);
        }
        // the comparisons: any of an item's prefixes or suffixes may be the one
        const Node& tLeft = tProgram.aNodes[t.a];
        const bool bBetween = t.nOp == OP_BETWEEN;
        const double fLow = Eval(bBetween ? t.aArgs[0] : t.b), fHigh = bBetween ? Eval(t.aArgs[1]) : 0;
        if (tLeft.nOp == OP_AFFIX)
        {
            const int* pAffix = tLeft.a == 0 ? tItem.anPrefix : tLeft.a == 1 ? tItem.anSuffix : &tItem.nAutoAffix;
            for (int k = 0; k < (tLeft.a == 2 ? 1 : 3); ++k)
                if (pAffix[k] && (bBetween ? pAffix[k] >= fLow && pAffix[k] <= fHigh : Is(t.nOp, pAffix[k], fLow)))
                    return 1;
            return 0;
        }
        const double f = Eval(t.a);
        // GOLD<100 is of gold only, RUNE<10 of runes, GEM<3 of gems, and MAPTIER of maps, which this game hasn't
        if (tLeft.nOp == OP_VALUE && !f && (tLeft.a == V_GOLD || tLeft.a == V_RUNE || tLeft.a == V_GEMLEVEL || tLeft.a == V_GEMTYPE || tLeft.a == V_ZERO))
            return 0;
        return bBetween ? f >= fLow && f <= fHigh : Is(t.nOp, f, fLow);
    }
};

// Text with what %CL% and %CS% leave for the character after them
struct Writer
{
    Text s;
    char16_t cLast = 0, cPending = 0;   // the last character shown; a line or space to come
    void Char(char16_t c)
    {
        if (cPending)
        {
            const char16_t cWas = cPending;
            cPending = 0;
            if (cLast && cLast != '\n' && c != '\n' && !(cWas == ' ' && (cLast == ' ' || c == ' ')))
                s += cWas, cLast = cWas;
        }
        s += c;
        cLast = c;
    }
    void Color(int nColor)
    {
        s += (char16_t)0xFF;
        s += u'c';
        s += (char16_t)('0' + nColor);
    }
    void Add(const Text& sText)
    {
        for (size_t i = 0; i < sText.size(); ++i)
            if (sText[i] == 0xFF && i + 2 < sText.size() && sText[i + 1] == 'c')
            {
                s.append(sText, i, 3);   // a colour: nothing is shown yet
                i += 2;
            }
            else
                Char(sText[i]);
    }
    Text Done()
    {
        if (cPending && cLast && cLast != '\n')
            s += cPending;
        return s;
    }
};

Text NumberText(double f)
{
    char sz[64];
    snprintf(sz, sizeof(sz), "%.2f", std::max(std::min(f, 2147483647.0), -2147483648.0));
    std::string s = sz;
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.')
        s.pop_back();
    return Wide(s);
}

Text GameText(const unsigned short* wsz)
{
    Text s;
    for (; wsz && *wsz; ++wsz)
        s += (char16_t)*wsz;
    return s;
}

// The text the parts make, %NAME% being sBefore
Text Write(Run& tRun, const std::vector<Part>& aParts, const Text& sBefore, bool bLines)
{
    static const char* const aszLevels[] = { "", "Chipped", "Flawed", "Normal", "Flawless", "Perfect" };
    static const char* const aszTypes[] = { "", "Amethyst", "Diamond", "Emerald", "Ruby", "Sapphire", "Topaz", "Skull" };
    Writer t;
    for (const Part& tPart : aParts)
    {
        switch (tPart.nKind)
        {
        case P_TEXT: t.Add(tPart.sText); break;
        case P_COLOR: t.Color(tPart.nArg); break;
        case P_NAME: t.Add(sBefore); break;
        case P_BASENAME: t.Add(GameText(tRun.tItem.wszBaseName)); break;
        case P_NL: if (bLines) t.Char('\n'); break;
        case P_CL: if (bLines) t.cPending = '\n'; break;
        case P_CS: if (!t.cPending) t.cPending = ' '; break;
        case P_VALUE: t.Add(NumberText(tRun.Eval(tPart.nArg))); break;
        case P_GEMLEVEL: t.Add(Wide(aszLevels[tRun.Gem(false)])); break;
        case P_GEMTYPE: t.Add(Wide(aszTypes[tRun.Gem(true)])); break;
        case P_CODE: t.Add(Wide(tRun.tItem.szCode)); break;
        case P_RUNENAME:
        {
            Text s = GameText(tRun.tItem.wszBaseName);
            if (s.size() > 5 && s.compare(s.size() - 5, 5, u" Rune") == 0)
                s.resize(s.size() - 5);
            t.Add(s);
            break;
        }
        }
        if (t.s.size() > 4096)
            break;   // rules that repeat %NAME% double it
    }
    return t.Done();
}

// Whether anything shows of it
bool Shown(const Text& s)
{
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == 0xFF)
            i += 2;
        else if (s[i] != ' ' && s[i] != '\n')
            return true;
    return false;
}

// Into the game's buffer: at most nSize - 1 characters, no colour code cut
void Store(const Text& s, unsigned short* wszOut, size_t nSize)
{
    size_t n = std::min(s.size(), nSize - 1);
    for (size_t k = 1; k <= 2 && n < s.size() && k <= n; ++k)
        if (s[n - k] == 0xFF)
            n -= k;
    for (size_t i = 0; i < n; ++i)
        wszOut[i] = (unsigned short)s[i];
    wszOut[n] = 0;
}
}   // namespace

ItemFilter ItemFilterRead(const std::string& sFile)
{
    ItemFilter tFilter;
    const auto pProgram = std::make_shared<ItemFilterProgram>();
    std::map<std::string, std::string> aAliases, aFormulas;
    struct Line { int nLine; std::string sConditions, sOutput; };
    std::vector<Line> aLines;
    std::map<int, std::string> aErrors;
    const auto Error = [&](int nLine, const std::string& sWhat) { aErrors[nLine] = sWhat; };

    size_t nAt = sFile.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    for (int nLine = 1; nAt < sFile.size(); ++nLine)
    {
        size_t nEnd = sFile.find('\n', nAt);
        if (nEnd == std::string::npos)
            nEnd = sFile.size();
        std::string s = sFile.substr(nAt, nEnd - nAt);
        nAt = nEnd + 1;
        if (!s.empty() && s.back() == '\r')
            s.pop_back();
        s = Trim(s.substr(0, s.find("//")));
        const size_t nOpen = s.find('['), nClose = s.find("]:");
        const std::string sKind = s.substr(0, nOpen);
        if (sKind != "ItemDisplay" && sKind != "Alias" && sKind != "Formula" && sKind != "ItemDisplayFilterName")
            continue;   // no rule: the language's way with comments
        if (nOpen == std::string::npos || nClose == std::string::npos)
        {
            Error(nLine, sKind + "[...]: is expected");
            continue;
        }
        const std::string sKey = s.substr(nOpen + 1, nClose - nOpen - 1), sValue = Trim(s.substr(nClose + 2));
        if (sKind == "ItemDisplay")
            aLines.push_back({ nLine, sKey, sValue });
        else if (sKind == "Alias")
            aAliases[Trim(sKey)] = sValue;
        else if (sKind == "Formula")
            aFormulas[Trim(sKey)] = sValue;
        else if (tFilter.aLevels.size() < 12)
            tFilter.aLevels.push_back(sValue);
        else
            Error(nLine, "a filter has 12 levels at most");
    }

    // An alias's text goes in its name's place, everywhere
    struct Expander
    {
        const std::map<std::string, std::string>& aAliases;
        size_t nLeft = 1 << 18;
        std::string Of(const std::string& s, int nDepth)
        {
            std::string sOut;
            for (size_t i = 0; i < s.size();)
            {
                size_t n = i;
                while (n < s.size() && Word(s[n]))
                    ++n;
                if (n == i)
                {
                    sOut += s[i++];
                    continue;
                }
                const std::string sWord = s.substr(i, n - i);
                const auto it = aAliases.find(sWord);
                if (it != aAliases.end() && (nDepth > 16 || it->second.size() > nLeft))
                    throw std::runtime_error("the alias " + sWord + " has itself in it, or is too long");
                if (it != aAliases.end())
                    nLeft -= it->second.size();
                sOut += it == aAliases.end() ? sWord : Of(it->second, nDepth + 1);
                i = n;
            }
            return sOut;
        }
    };
    // The same conditions are read once
    std::map<std::string, int> aRead;
    std::map<std::tuple<int, int, int, double>, int> aHave;
    for (const Line& tLine : aLines)
    {
        try
        {
            Rule tRule;
            Expander tExpander{ aAliases };
            const std::string sConditions = tExpander.Of(tLine.sConditions, 0), sOutput = tExpander.Of(tLine.sOutput, 0);
            Reader tReader{ *pProgram, aFormulas, aHave };
            if (!Trim(sConditions).empty())
            {
                const auto it = aRead.find(sConditions);
                tReader.s = sConditions;
                tRule.nCondition = it != aRead.end() ? it->second : (aRead[sConditions] = tReader.All(false));
            }
            ReadOutput(tReader, sOutput, tRule);
            pProgram->aRules.push_back(tRule);
        }
        catch (const std::exception& tError)
        {
            Error(tLine.nLine, tError.what());
        }
    }
    for (const auto& t : aErrors)
        tFilter.aErrors.push_back("line " + std::to_string(t.first) + ": " + t.second);
    tFilter.nRules = (int)pProgram->aRules.size();
    tFilter.pProgram = pProgram;
    return tFilter;
}

void ItemFilterRun(const ItemFilter& tFilter, int nLevel, const IblisFilterItem& tItem, IblisFilterResult& tResult)
{
    tResult = IblisFilterResult();
    tResult.nNotifyColor = -1;
    Text sName = GameText(tItem.wszName), sDesc;
    if (tFilter.pProgram)
    {
        Run tRun{ *tFilter.pProgram, tItem, nLevel };
        for (int i = 0; i < 4 && tItem.szCode[i] && tItem.szCode[i] != ' '; ++i)
            tRun.nCode |= (unsigned int)(unsigned char)tItem.szCode[i] << (8 * i);
        // a name has lines of its own only where the game's has
        const bool bLines = (tItem.nFlags & IBLIS_IF_RW) || tItem.nWhere == IBLIS_IF_SHOP || ((tItem.nFlags & IBLIS_IF_ID) && tItem.nQuality > 3);
        bool bDecided = false;
        for (const Rule& tRule : tFilter.pProgram->aRules)
        {
            const bool bSigns = !tRule.aMarks.empty() || tRule.nSound;
            if ((bDecided && !bSigns) || (tRule.nCondition >= 0 && !tRun.Eval(tRule.nCondition)))
                continue;
            for (const IblisFilterMark& tMark : tRule.aMarks)
            {
                bool bHave = false;
                for (int i = 0; i < tResult.nMarks; ++i)
                    bHave = bHave || tResult.aMarks[i].nSize == tMark.nSize;
                if (!bHave && tResult.nMarks < 4)
                    tResult.aMarks[tResult.nMarks++] = tMark;
            }
            if (!tRule.aMarks.empty() && tRule.bNotify && nLevel <= tRule.nTier && !tResult.bNotify)
                tResult.bNotify = 1, tResult.nNotifyColor = tRule.nNotifyColor;
            if (tRule.nSound && !tResult.nSound)
                tResult.nSound = tRule.nSound;
            if (bDecided)
                continue;
            sName = Write(tRun, tRule.aName, sName, bLines);
            if (tRule.bDesc)
                sDesc = Write(tRun, tRule.aDesc, sDesc, true);
            else if (!tRule.bContinue)
                sDesc.clear();
            bDecided = !tRule.bContinue;
        }
        std::sort(tResult.aMarks, tResult.aMarks + tResult.nMarks, [](const IblisFilterMark& a, const IblisFilterMark& b) { return a.nSize > b.nSize; });
    }
    while (!sDesc.empty() && sDesc.back() == '\n')
        sDesc.pop_back();
    if (Shown(sName))
        Store(sName, tResult.wszName, IBLIS_IF_NAME - 4);   // the game puts the item's colour before it
    if (Shown(sDesc))
        Store(sDesc, tResult.wszDesc, IBLIS_IF_DESC);
}
