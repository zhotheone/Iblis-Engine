// Iblis Engine: the touch interface's full screens (docs/TOUCH.md): inventory, stash, cube, shop, mercenary, skill tree,
// character, waypoints and quest log, laid out for a phone held sideways and drawn at its resolution with the game's own
// art (its .dc6 files, read through the game's archives; nothing of it is in this repository).
//
// The game's own panels stay open underneath and do all the work. A screen shows their items by copying those parts of
// the game's frame, larger, to where a thumb reaches them, and a touch is a move or click of the game's mouse at the
// place it falls on in the game's own panel; so every rule (what fits where, what a shop buys, what a trade allows) is
// the game's. What a screen writes out itself (stats, skills, waypoints) the game hands over 25 times a second through
// IBLIS_TouchUiInt and IBLIS_TouchUiText (engine/patches/0652).
#include "TouchUi.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

extern "C" void* IBLIS_TouchReadFile(const char* szPath, unsigned int* pnSize);   // the game's (0652)
extern "C" void IBLIS_TouchFreeFile(void* pData);
extern "C" void IBLIS_TouchToCompendium();   // D2Client UI/inv.cpp (0661)
extern "C" void IBLIS_TouchIdentify();        // (0687)
extern "C" const char* IBLIS_TouchFontFolder();
extern "C" void IBLIS_PadKey(int nVirtualKey, int bDown);
extern "C" void IBLIS_PadMouseButton(int bRight, int bDown);
extern "C" void IBLIS_PadCursorTo(int nX, int nY, int nWidth, int nHeight);
extern "C" SDL_Texture* IBLIS_SDL_FrameTexture();
extern "C" void IBLIS_SDL_DrawHeldItem(int nX, int nY, float fScreenX, float fScreenY, float fScale);
#ifdef __ANDROID__
extern "C" SDL_Window* IblisWin_MainSdlWindow();
#endif

namespace touchui
{
std::function<void(int)> gfnQuickBind;

namespace
{
// ---------------------------------------------------------------- what the game hands over
struct Model
{
    std::unordered_map<std::string, std::map<int, int>> aInts;
    std::unordered_map<std::string, std::map<int, Str>> aTexts;
};
Model gModel, gNext;
int gnAsk;
int gnGold;   // the number pad's amount
bool gbGoldTyped;
Uint64 gnModelMs;

Str gsTooltip;
Uint64 gnTooltipMs;

// ---------------------------------------------------------------- art
SDL_Renderer* gpR;
float gfW = 2400, gfH = 1080;

struct Sprite
{
    SDL_Texture* p = nullptr;
    int w = 0, h = 0;   // the art's own size
    int k = 1;          // the texture is this many times that
};

const SDL_Color* Palette()
{
    static SDL_Color aColors[256];
    static bool bLoaded;
    if (!bLoaded)
    {
        unsigned int nSize = 0;
        if (void* p = IBLIS_TouchReadFile("data\\global\\palette\\ACT1\\pal.dat", &nSize))
        {
            const Uint8* q = static_cast<const Uint8*>(p);
            for (int i = 0; i < 256 && nSize >= 768; ++i)
                aColors[i] = { q[i * 3 + 2], q[i * 3 + 1], q[i * 3], 255 };
            IBLIS_TouchFreeFile(p);
            bLoaded = true;
        }
    }
    return aColors;
}

struct Image
{
    int w = 0, h = 0;
    std::vector<SDL_Color> px;   // alpha 0 where the frame has none
};

// The frames of a .dc6 file: a 24-byte header, the frames' offsets, each a 32-byte header and its rows from the bottom
// up: 0x80 ends one, a byte above it skips, one below it copies that many. Anything out of bounds ends the frame.
std::vector<Image> LoadDc6(const char* szPath)
{
    std::vector<Image> aOut;
    unsigned int nSize = 0;
    void* pFile = IBLIS_TouchReadFile(szPath, &nSize);
    if (!pFile)
        return aOut;
    const Uint8* d = static_cast<const Uint8*>(pFile);
    auto I32 = [&](size_t o) { int v = 0; if (o + 4 <= nSize) std::memcpy(&v, d + o, 4); return v; };
    const SDL_Color* pPal = Palette();
    const int nFrames = std::clamp(I32(16) * I32(20), 0, 1024);
    for (int f = 0; f < nFrames; ++f)
    {
        const size_t o = static_cast<unsigned int>(I32(24 + 4 * f));
        Image im;
        im.w = std::clamp(I32(o + 4), 0, 1024);
        im.h = std::clamp(I32(o + 8), 0, 1024);
        im.px.assign(static_cast<size_t>(im.w) * im.h, SDL_Color{ 0, 0, 0, 0 });
        size_t q = o + 32, e = std::min<size_t>(nSize, q + static_cast<unsigned int>(I32(o + 28)));
        for (int x = 0, y = im.h - 1; q < e && y >= 0;)
        {
            const int b = d[q++];
            if (b == 0x80)
                x = 0, --y;
            else if (b & 0x80)
                x += b & 0x7F;
            else
                for (int i = 0; i < b && q < e; ++i, ++x, ++q)
                    if (x < im.w)
                        im.px[static_cast<size_t>(y) * im.w + x] = pPal[d[q]];
        }
        aOut.push_back(std::move(im));
    }
    IBLIS_TouchFreeFile(pFile);
    return aOut;
}

// The art twice as large, by super-xBR (Copyright (c) 2015 Hyllian, MIT; the shader, with its licence, is
// Shaders/edge-smoothing/xbr/shaders/super-xbr): new pixels are blended along the edge they lie on, not across it.
struct Px
{
    float c[4];   // the colours times alpha, and alpha: so a cut-out's edge takes nothing from the black around it
    float l;      // luma
};

// One new pixel, from the 4x4 around it: e is the one up and left of it, (cx, cy) a column's step, (rx, ry) a row's
Px XbrPixel(const std::vector<Px>& a, int w, int h, int ex, int ey, int cx, int cy, int rx, int ry, const float (&wp)[6])
{
    const Px* p[4][4];
    float l[4][4];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
        {
            int x = std::abs(ex + (c - 1) * cx + (r - 1) * rx), y = std::abs(ey + (c - 1) * cy + (r - 1) * ry);   // mirrored at the edges
            x = std::clamp(x < w ? x : 2 * (w - 1) - x, 0, w - 1);
            y = std::clamp(y < h ? y : 2 * (h - 1) - y, 0, h - 1);
            p[r][c] = &a[static_cast<size_t>(y) * w + x];
            l[r][c] = p[r][c]->l;
        }
    // the result never leaves the range of the middle four: all the same, it is them (most of a sheet of letters)
    if (!std::memcmp(p[1][1], p[1][2], sizeof(Px)) && !std::memcmp(p[1][1], p[2][1], sizeof(Px)) && !std::memcmp(p[1][1], p[2][2], sizeof(Px)))
        return *p[1][1];
    // how much the picture changes along one diagonal; bT: the other, the grid turned over
    auto Diagonal = [&](bool bT) {
        auto L = [&](int r, int c) { return l[r][bT ? 3 - c : c]; };
        auto D = [&](int r, int c, int r2, int c2) { return std::abs(L(r, c) - L(r2, c2)); };
        return wp[0] * (D(1, 1, 0, 2) + D(1, 1, 2, 0) + D(2, 2, 3, 1) + D(2, 2, 1, 3)) + wp[1] * (D(1, 2, 0, 3) + D(3, 0, 2, 1))
            + wp[2] * (D(2, 1, 0, 3) + D(3, 0, 1, 2)) + wp[3] * D(2, 1, 1, 2) + wp[4] * (D(2, 0, 0, 2) + D(3, 1, 1, 3))
            + wp[5] * (D(1, 0, 0, 1) + D(3, 2, 2, 3));
    };
    auto Straight = [&](bool bT) {   // the same down the columns; bT: along the rows
        auto D = [&](int r, int c, int r2, int c2) { return bT ? std::abs(l[c][r] - l[c2][r2]) : std::abs(l[r][c] - l[r2][c2]); };
        float f = 0;
        for (int c = 1; c < 3; ++c)
            f += wp[3] * D(1, c, 2, c) + wp[0] * (D(1, c, 0, c) + D(2, c, 3, c)) + wp[2] * (D(1, c, 3, c) + D(0, c, 2, c));
        return f;
    };
    const float d = Diagonal(false) - Diagonal(true), t = std::clamp(std::abs(d) / 0.6f, 0.0f, 1.0f), s = t * t * (3 - 2 * t);
    const bool bRows = Straight(false) >= Straight(true);
    constexpr float k1 = 0.129633f, k2 = 0.175068f / 2;
    Px o;
    for (int i = 0; i < 4; ++i)
    {
        auto C = [&](int r, int c) { return p[r][c]->c[i]; };
        const float e = C(1, 1), f = C(1, 2), g = C(2, 1), j = C(2, 2);
        const float fDiagonal = d >= 0 ? (0.5f + k1) * (e + j) - k1 * (C(0, 0) + C(3, 3)) : (0.5f + k1) * (f + g) - k1 * (C(3, 0) + C(0, 3));
        const float fOuter = bRows ? C(0, 1) + C(0, 2) + C(3, 1) + C(3, 2) : C(1, 0) + C(2, 0) + C(1, 3) + C(2, 3);
        const float v = s * fDiagonal + (1 - s) * ((0.25f + k2) * (e + f + g + j) - k2 * fOuter);
        o.c[i] = std::clamp(v, std::min({ e, f, g, j }), std::max({ e, f, g, j }));
    }
    o.l = 0.2126f * o.c[0] + 0.7152f * o.c[1] + 0.0722f * o.c[2];
    return o;
}

Image Twice(const Image& im)
{
    static const float k0[6] = { 2, 1, -1, 4, -1, 1 }, k1[6] = { 8, 0, 0, 0, 0, 0 }, k2[6] = { 1, 0, 2, 3, -2, 1 };
    const int w = im.w * 2, h = im.h * 2;
    std::vector<Px> a(im.px.size()), b(a.size() * 4), o(b.size());
    for (size_t i = 0; i < a.size(); ++i)
    {
        const SDL_Color c = im.px[i];
        const float f = c.a / 255.0f / 255.0f;
        a[i] = { { c.r * f, c.g * f, c.b * f, c.a / 255.0f }, (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) * f };
    }
    for (int y = 0; y < im.h; ++y)   // the art's own pixels, and between each four of them one
        for (int x = 0; x < im.w; ++x)
        {
            b[static_cast<size_t>(y) * 2 * w + x * 2] = a[static_cast<size_t>(y) * im.w + x];
            b[(static_cast<size_t>(y) * 2 + 1) * w + x * 2 + 1] = XbrPixel(a, im.w, im.h, x, y, 1, 0, 0, 1, k0);
        }
    o = b;
    for (int y = 0; y < h; ++y)      // the rest of the chequerboard
        for (int x = 1 - y % 2; x < w; x += 2)
            o[static_cast<size_t>(y) * w + x] = y % 2 ? XbrPixel(b, w, h, x, y - 1, -1, 1, 1, 1, k1) : XbrPixel(b, w, h, x - 1, y, 1, -1, 1, 1, k1);
    b.swap(o);
    Image out;
    out.w = w;
    out.h = h;
    out.px.resize(b.size());
    for (int y = 0; y < h; ++y)      // half a pixel back, to where the art was
        for (int x = 0; x < w; ++x)
        {
            const Px p = XbrPixel(b, w, h, x - 1, y - 1, 1, 0, 0, 1, k2);
            auto Byte = [](float f) { return static_cast<Uint8>(std::clamp(f, 0.0f, 1.0f) * 255 + 0.5f); };
            const float f = p.c[3] > 0.002f ? 1 / p.c[3] : 0;
            out.px[static_cast<size_t>(y) * w + x] = { Byte(p.c[0] * f), Byte(p.c[1] * f), Byte(p.c[2] * f), Byte(p.c[3]) };
        }
    return out;
}

Sprite MakeSprite(const Image& tArt, int nMost = 4)
{
    Sprite s{ nullptr, tArt.w, tArt.h };
    if (tArt.w <= 0 || tArt.h <= 0)
        return s;
    Image im = tArt;
    for (; s.k < nMost && im.w * im.h <= (s.k == 1 ? 1024 * 1024 : 256 * 256); s.k *= 2)   // icons and buttons four times, a sheet of letters twice
        im = Twice(im);
    s.p = SDL_CreateTexture(gpR, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, im.w, im.h);
    if (s.p)
    {
        SDL_UpdateTexture(s.p, nullptr, im.px.data(), im.w * 4);
        SDL_SetTextureBlendMode(s.p, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(s.p, SDL_SCALEMODE_LINEAR);
    }
    return s;
}

struct Frame
{
    Image im;   // until it is enlarged
    Sprite s;
};
bool gbEnlarged;   // one a frame, from when it is first drawn: a screen of icons at once would hold up the game
std::unordered_map<std::string, std::vector<Frame>> gaSprites;

SDL_FRect Texels(const Sprite& s, const SDL_FRect& r)   // a part of the art, in its texture
{
    const float k = float(s.k);
    return { r.x * k, r.y * k, r.w * k, r.h * k };
}

// "panel\x" is data\global\ui\panel\x.dc6. A file that isn't there is looked for once.
const Sprite* Find(const std::string& sFile, int nFrame)
{
    auto it = gaSprites.find(sFile);
    if (it == gaSprites.end())
    {
        std::vector<Frame> a;
        for (Image& im : LoadDc6(("data\\global\\ui\\" + sFile + ".dc6").c_str()))
            a.push_back({ std::move(im), {} });
        it = gaSprites.emplace(sFile, std::move(a)).first;
    }
    if (nFrame < 0 || nFrame >= static_cast<int>(it->second.size()))
        return nullptr;
    Frame& f = it->second[nFrame];
    if (!f.im.px.empty() && !gbEnlarged)
    {
        gbEnlarged = true;
        SDL_DestroyTexture(f.s.p);
        f.s = MakeSprite(f.im);
        f.im = {};
    }
    else if (!f.im.px.empty() && !f.s.p)
        f.s = MakeSprite(f.im, 1);   // as it is, until its turn
    return f.s.p ? &f.s : nullptr;
}

// The panels' stone, from the clear middle of the quest log's; bParchment: the same grain in a scroll's colours
Sprite& StoneSprite(bool bParchment)
{
    static Sprite s[2];
    Sprite& t = s[bParchment];
    if (!t.p)
    {
        const auto a = LoadDc6("data\\global\\ui\\menu\\questbackground.dc6");
        if (!a.empty() && a[0].w >= 256 && a[0].h >= 230)
        {
            Image im;
            im.w = 240;
            im.h = 180;
            for (int y = 0; y < im.h; ++y)
                for (int x = 0; x < im.w; ++x)
                {
                    SDL_Color c = a[0].px[static_cast<size_t>(y + 42) * a[0].w + x + 10];
                    if (bParchment)
                    {
                        const float l = std::clamp(((c.r + c.g + c.b) / 3.0f - 30) / 110.0f, 0.0f, 1.0f) * 0.55f + 0.3f;
                        c = { static_cast<Uint8>(126 + 92 * l), static_cast<Uint8>(104 + 88 * l), static_cast<Uint8>(66 + 80 * l), 255 };
                    }
                    im.px.push_back(c);
                }
            t = MakeSprite(im);
        }
    }
    return t;
}

// ---------------------------------------------------------------- fonts
constexpr float kTextScale = 1.42f;   // a label of size n has capitals about n * 0.9 high

struct Glyph
{
    int nFrame = 0, nWidth = 0;
};
struct FontData
{
    bool bTried = false;
    Sprite sheet;
    int nCell = 0, nCap = 0;   // a cell's height, a capital's
    std::vector<SDL_FRect> aCells;
    std::unordered_map<int, Glyph> aGlyphs;
};

FontData& LoadFont(Font eFont)
{
    static FontData s[FONT_COUNT];
    static const char* const kNames[FONT_COUNT] = { "font16", "font30", "fontformal11" };
    FontData& f = s[eFont];
    if (f.bTried)
        return f;
    f.bTried = true;
    const std::string sBase = std::string("data\\local\\font\\") + IBLIS_TouchFontFolder() + kNames[eFont];
    const auto a = LoadDc6((sBase + ".dc6").c_str());
    unsigned int nSize = 0;
    void* pTbl = IBLIS_TouchReadFile((sBase + ".tbl").c_str(), &nSize);
    if (a.empty() || !pTbl)
    {
        if (pTbl)
            IBLIS_TouchFreeFile(pTbl);
        return f;
    }
    // a 12-byte header, then 14 bytes a character: its code, width (byte 3), height (byte 4) and frame (byte 8)
    const Uint8* d = static_cast<const Uint8*>(pTbl);
    for (size_t o = 12; o + 14 <= nSize; o += 14)
    {
        const int nCode = d[o] | d[o + 1] << 8;
        f.aGlyphs[nCode] = { d[o + 8] | d[o + 9] << 8, d[o + 3] };
        if (nCode == 'A')
            f.nCap = d[o + 4];
    }
    IBLIS_TouchFreeFile(pTbl);
    Image sheet;
    sheet.w = 1024;
    int x = 0, y = 0, nRow = 0;
    for (const Image& im : a)
    {
        if (x + im.w + 1 > sheet.w)
            x = 0, y += nRow + 1, nRow = 0;
        f.aCells.push_back({ float(x), float(y), float(im.w), float(im.h) });
        x += im.w + 1;
        nRow = std::max(nRow, im.h);
        f.nCell = std::max(f.nCell, im.h);
    }
    sheet.h = y + nRow + 1;
    sheet.px.assign(static_cast<size_t>(sheet.w) * sheet.h, SDL_Color{ 0, 0, 0, 0 });
    for (size_t i = 0; i < a.size(); ++i)
        for (int py = 0; py < a[i].h; ++py)
            for (int px = 0; px < a[i].w; ++px)
            {
                // a letter's shades of grey as white of that strength, for a tint to colour
                const SDL_Color c = a[i].px[static_cast<size_t>(py) * a[i].w + px];
                const Uint8 l = static_cast<Uint8>(std::min(255, std::max({ c.r, c.g, c.b }) * 3 / 2));
                if (c.a)
                    sheet.px[(static_cast<size_t>(f.aCells[i].y) + py) * sheet.w + static_cast<size_t>(f.aCells[i].x) + px] = { 255, 255, 255, l };
            }
    f.sheet = MakeSprite(sheet);
    if (f.nCap <= 0)
        f.nCap = f.nCell * 2 / 3;
    return f;
}

const Glyph* FindGlyph(const FontData& f, int nCode)
{
    auto it = f.aGlyphs.find(nCode);
    if (it == f.aGlyphs.end())
        it = f.aGlyphs.find('?');
    return it == f.aGlyphs.end() ? nullptr : &it->second;
}

Color GameColor(int n)   // the game's text colours, after ÿc
{
    static const Color k[] = { kWhite, { 255, 92, 80 }, { 40, 226, 40 }, { 122, 138, 255 }, { 206, 182, 116 }, { 128, 128, 128 }, { 30, 30, 30 },
                               { 208, 194, 125 }, { 255, 168, 40 }, { 255, 255, 100 }, { 30, 140, 30 }, { 190, 80, 255 }, { 40, 200, 40 } };
    return n >= 0 && n < static_cast<int>(sizeof(k) / sizeof(k[0])) ? k[n] : kWhite;
}

// ---------------------------------------------------------------- the clicks a gesture turns into, one a pad poll
struct Step
{
    enum Kind
    {
        Move,      // the game's cursor to x, y
        MoveTo,    // ... to where szKey says, else to x, y (unless that is negative: then stop)
        Left,
        Right,
        Shift,     // a left click with Shift held
        KeyDown,   // x: the virtual key
        KeyUp,
        Held,      // wait for an item on the cursor, else stop
        IfHeld,    // stop when none is (after the swap had time to arrive)
        Wait
    } eKind;
    int x, y;
    const char* szKey;
};
std::deque<Step> gaSteps;
Uint64 gnStepMs;
int gnCursorX, gnCursorY;

void MoveNow(int x, int y)
{
    gnCursorX = x;
    gnCursorY = y;
    IBLIS_PadCursorTo(x, y, Int("frame", 0, 800), Int("frame", 1, 600));
}

void Queue(std::initializer_list<Step> a)
{
    if (gaSteps.empty())
        gnStepMs = SDL_GetTicks();
    gaSteps.insert(gaSteps.end(), a);
}
void DropSteps()   // and let go of a key they hold
{
    for (const Step& t : gaSteps)
        if (t.eKind == Step::KeyUp)
            IBLIS_PadKey(t.x, 0);
    gaSteps.clear();
}
Step MoveStep(int x, int y) { return { Step::Move, x, y, nullptr }; }
Step ToStep(const char* szKey, int x = -1, int y = -1) { return { Step::MoveTo, x, y, szKey }; }
Step Do(Step::Kind e) { return { e, 0, 0, nullptr }; }
Step WaitStep(int nMs) { return { Step::Wait, nMs, 0, nullptr }; }
Step KeyStep(bool bDown, int nKey) { return { bDown ? Step::KeyDown : Step::KeyUp, nKey, 0, nullptr }; }

// ---------------------------------------------------------------- the screen shown and what can be touched on it
enum class Screen
{
    None,
    Inventory,
    Stash,
    Cube,
    Shop,
    Mercenary,
    SkillTree,
    Character,
    Waypoints,
    Quests,
    Gold,
    Dialog,
    Page,   // a page a mod adds: the stats panel, the item filter, ... (0687)
    More    // the list of them
};
bool gbMore;

Screen Shown()
{
    if (SDL_GetTicks() - gnModelMs > 300)
        return Screen::None;
    if (Has("gold.max"))
        return Screen::Gold;
    if (Has("dialog") && !Int("var", 9))
        return Screen::Dialog;
    if (Has("page") && !Int("var", 9))
        return Screen::Page;
    if (Int("var", 12) && !Int("var", 9))   // before 8: the merchant's menu counts as open under the shop
        return Screen::Shop;
    if (Int("var", 9) || Int("var", 8) || Int("var", 23) || Int("var", 22) || Int("var", 5) || Int("var", 33))
        return Screen::None;
    if (gbMore)
        return Screen::More;
    if (Int("var", 20))
        return Screen::Waypoints;
    if (Int("var", 25))
        return Screen::Stash;
    if (Int("var", 26))
        return Screen::Cube;
    if (Int("var", 36))
        return Screen::Mercenary;
    if (Int("var", 4) && Int("tree.count"))
        return Screen::SkillTree;
    if (Int("var", 2))
        return Screen::Character;
    if (Int("var", 15))
        return Screen::Quests;
    return Int("var", 1) ? Screen::Inventory : Screen::None;
}

struct Hit
{
    SDL_FRect r;
    std::function<void()> fn;
};
struct Lens   // a part of the game's frame shown at r; a touch on it is the game's mouse there
{
    SDL_FRect r;
    float sx, sy, sw, sh;
    bool bItems;         // items to pick up and carry; otherwise a plain click
    const char* szWhere; // "bag", "stash", ...
};
std::vector<Hit> gaHits;
std::vector<Lens> gaLenses;
Screen geLast = Screen::None;

SDL_FingerID gnFinger;
bool gbFinger, gbDragging;
float gfDownX, gfDownY, gfX, gfY;
int gnDownX, gnDownY;       // where the finger went down, in the game's frame
int gnLensDown = -1;
std::string gsSelected;     // which lens the selected item is in
int gnSelX, gnSelY;
Uint64 gnTapMs;
int gnTreeSel = -1, gnWaySel = -1, gnWayAct = -1;
Str gsToast;
Uint64 gnToastMs;

bool In(const SDL_FRect& r, float x, float y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

void Tap(const SDL_FRect& r, std::function<void()> fn)
{
    gaHits.push_back({ r, std::move(fn) });
}

void AddLens(const SDL_FRect& r, float sx, float sy, float sw, float sh, bool bItems, const char* szWhere)
{
    FrameCopy(sx, sy, sw, sh, r);
    gaLenses.push_back({ r, sx, sy, sw, sh, bItems, szWhere });
}

int LensAt(float x, float y)
{
    for (size_t i = 0; i < gaLenses.size(); ++i)
        if (In(gaLenses[i].r, x, y))
            return static_cast<int>(i);
    return -1;
}

void ToFrame(const Lens& l, float x, float y, int* pX, int* pY)
{
    *pX = static_cast<int>(l.sx + std::clamp((x - l.r.x) / l.r.w, 0.0f, 0.999f) * l.sw);
    *pY = static_cast<int>(l.sy + std::clamp((y - l.r.y) / l.r.h, 0.0f, 0.999f) * l.sh);
}

void Toast(const char* sz)
{
    gsToast = Ascii(sz);
    gnToastMs = SDL_GetTicks();
}

// ---------------------------------------------------------------- what can be done with the selected item
bool Selected()
{
    return Has("hover") && !gsSelected.empty() && !Int("held");
}

// Pick the selected item up and put it down where szTo says; whatever comes back goes to the bag, or where it was
void Carry(const char* szTo)
{
    const int x = gnSelX, y = gnSelY;
    Queue({ MoveStep(x, y), Do(Step::Left), Do(Step::Held), ToStep(szTo, x, y), Do(Step::Left), WaitStep(350), Do(Step::IfHeld),
            ToStep("free.bag", x, y), Do(Step::Left) });
    gsSelected.clear();
}

void ClickSelected(Step::Kind e)
{
    Queue({ MoveStep(gnSelX, gnSelY), Do(e) });
    gsSelected.clear();
}

void DropSelected()
{
    // the world shows between the panels in the game's own frame, or left of the inventory when it alone is open
    const bool bLeft = Has("grid.stash") || Has("grid.cube") || Has("grid.shop");
    const int x = Int("frame", 0) * (bLeft ? 50 : 30) / 100, y = Int("frame", 1) * 2 / 5;
    Queue({ MoveStep(gnSelX, gnSelY), Do(Step::Left), Do(Step::Held), MoveStep(x, y), Do(Step::Left) });
    gsSelected.clear();
}

struct Action
{
    const char* szLabel;
    Color tMod;
    std::function<void()> fn;
};

// The selected item's actions, the likeliest first (a double tap does it)
std::vector<Action> Actions(Screen e)
{
    static const Color kWarm = { 255, 214, 140 }, kStoneMod = { 210, 206, 198 }, kDanger = { 255, 130, 110 };
    std::vector<Action> a;
    if (!Selected())
        return a;
    const bool bBag = gsSelected == "bag", bBody = gsSelected == "body";
    if (e == Screen::Shop)
    {
        if (gsSelected == "shop")
            a.push_back({ "Buy", kWarm, [] { ClickSelected(Step::Right); } });
        else if (bBag)
            a.push_back({ "Sell", kDanger, [] { Carry("shop.drop"); } });
        return a;
    }
    if (Int("hover.identify"))
        a.push_back({ "Identify", kWarm, [] { IBLIS_TouchIdentify(); gsSelected.clear(); } });
    if (e == Screen::Stash && bBag && Int("hover.compendium"))
        a.push_back({ "To Compendium", kWarm, [] { IBLIS_TouchToCompendium(); gsSelected.clear(); } });
    if (e == Screen::Stash)
        a.push_back(bBag ? Action{ "To Stash", kWarm, [] { Carry("free.stash"); } } : Action{ "To Bag", kWarm, [] { Carry("free.bag"); } });
    if (e == Screen::Cube)
        a.push_back(bBag ? Action{ "To Cube", kWarm, [] { Carry("free.cube"); } } : Action{ "To Bag", kWarm, [] { Carry("free.bag"); } });
    if (bBody)
        a.push_back({ "Unequip", kWarm, [] { Carry("free.bag"); } });
    else if (bBag && Int("hover.canequip") && (e == Screen::Inventory || e == Screen::Mercenary))
        a.push_back({ "Equip", kWarm, [] { Carry("free.body"); } });
    if (bBag && Int("hover.canuse"))
        a.push_back({ "Use", kWarm, [] { ClickSelected(Step::Right); } });
    if (bBag && Int("hover.canbelt"))
        a.push_back({ "To Belt", kStoneMod, [] { ClickSelected(Step::Shift); } });
    if (Int("hover.filler"))
        a.push_back({ "Socket", kStoneMod, [] {
            Queue({ MoveStep(gnSelX, gnSelY), Do(Step::Left) });
            gsSelected.clear();
            Toast("Tap the item with the socket");
        } });
    if (bBag || bBody)
        a.push_back({ "Drop", kDanger, [] { DropSelected(); } });
    return a;
}

// ---------------------------------------------------------------- pieces the screens share
const Color kLit = { 255, 214, 140 }, kPlain = { 200, 196, 188 };

void Slot(const SDL_FRect& r)
{
    Fill(r, { 12, 11, 10 }, 245);
    Outline(r, { 96, 84, 58 }, U(3));
}

void Close(float x, float y)
{
    const SDL_FRect r = { x - U(84), y, U(84), U(84) };
    Art("panel\\buysellbtn", 10, r, { 255, 120, 100 });
    Tap({ r.x - U(16), r.y - U(16), r.w + U(32), r.h + U(32) }, [] { gbMore = false; Ask(-1); });
}

void Rail(Screen e, float x, float w)
{
    struct Tab
    {
        const char* szLabel;
        const char* szArt;
        int nFrame, nVar;
        Screen eScreen;
    };
    const bool bWay = e == Screen::Waypoints;   // only the world opens it: elsewhere its place leads to the mods' pages
    const Tab kTabs[] = {
        { "Character", "panel\\minipanelbtn", 0, 2, Screen::Character }, { "Inventory", "panel\\minipanelbtn", 2, 1, Screen::Inventory },
        { "Mercenary", "Hireables\\AmazonIcon", 0, 36, Screen::Mercenary }, { "Skill Tree", "panel\\minipanelbtn", 4, 4, Screen::SkillTree },
        { "Quest Log", "panel\\minipanelbtn", 12, 15, Screen::Quests }, bWay ? Tab{ "Waypoints", "menu\\waygateicons", 0, 20, Screen::Waypoints } : Tab{ "More", "panel\\minipanelbtn", 10, 0, Screen::More } };
    const float h = (gfH - U(28)) / 6;
    for (int i = 0; i < 6; ++i)
    {
        const Tab& t = kTabs[i];
        const bool bOn = e == t.eScreen;
        const bool bCan = bOn || t.nVar != 36 || Int("merc") != 0;
        const SDL_FRect r = { x, U(14) + i * h, w, h - U(8) };
        Stone(r, bOn ? Color{ 255, 206, 128 } : bCan ? Color{ 150, 146, 140 } : Color{ 84, 82, 80 });
        Outline(r, bOn ? kGold : Color{ 74, 66, 50 }, U(bOn ? 4 : 3));
        const float s = U(76);
        Art(t.szArt, t.nFrame, { r.x + (r.w - s) / 2, r.y + U(18), s, s }, bCan ? Color{ 255, 255, 255 } : Color{ 110, 110, 110 });
        Label(FONT_BODY, 22, r.x + r.w / 2, r.y + r.h - U(26), Ascii(t.szLabel), bOn ? Color{ 255, 236, 190 } : bCan ? kWhite : kGrey, 0);
        const bool bBadge = (t.nVar == 2 && Int("char.points") > 0) || (t.nVar == 4 && Int("tree.points") > 0);
        if (bBadge && !bOn)
            Art("panel\\level", 0, { r.x + r.w - U(44), r.y + U(6), U(38), U(38) });
        const int nVar = t.nVar;
        Tap(r, [=] {
            if (bOn)
                return;
            gbMore = !nVar;
            if (!bCan)
                Toast("You have no mercenary");
            else if (nVar)
                Ask(nVar);
        });
    }
}

// The window, its title and the close button; returns the room under the title
SDL_FRect Window(const Str& sTitle, float x, float w)
{
    const SDL_FRect r = { x, U(14), w, gfH - U(28) };
    Panel(r);
    const float tw = TextWidth(FONT_TITLE, 40, sTitle);
    Label(FONT_TITLE, 40, x + U(92), r.y + U(58), sTitle, { 240, 204, 126 });
    Fill({ x + U(92), r.y + U(95), tw + U(60), U(3) }, { 120, 98, 58 });
    Close(x + w - U(18), r.y + U(14));
    return { x + U(38), r.y + U(112), w - U(76), r.h - U(146) };
}

void GoldLabel(float xRight, float y, int nGold)
{
    const Str s = Format("%d", nGold);
    Label(FONT_BODY, 30, xRight, y, s, kGold, 1);
    Art("panel\\goldcoinbtn", 0, { xRight - TextWidth(FONT_BODY, 30, s) - U(62), y - U(23), U(50), U(45) });
}

std::vector<Str> Wrap(Font eFont, float fSize, const Str& s, float fWidth)
{
    std::vector<Str> a;
    Str line, word;
    auto Flush = [&] {
        if (!word.empty())
        {
            const Str t = line.empty() ? word : line + u' ' + word;
            if (!line.empty() && TextWidth(eFont, fSize, t) > fWidth)
                a.push_back(line), line = word;
            else
                line = t;
            word.clear();
        }
    };
    for (char16_t c : s)
    {
        if (c == u' ' || c == u'\n')
            Flush();
        if (c == u'\n')
            a.push_back(line), line.clear();
        else if (c != u' ')
            word += c;
    }
    Flush();
    if (!line.empty())
        a.push_back(line);
    return a;
}

// The game's tooltip (the item or skill under its cursor) as large as r holds it. The game writes one from the bottom
// line up, so its lines come last first.
void Tooltip(const SDL_FRect& r, bool bDropFirst = false)
{
    if (gsTooltip.empty() || SDL_GetTicks() - gnTooltipMs > 250)
        return;
    std::vector<Str> aLines;
    std::vector<Color> aColors;
    Str s;
    std::vector<Str> aRaw;
    for (char16_t c : gsTooltip)
    {
        if (c == u'\n')
            aRaw.push_back(s), s.clear();
        else
            s += c;
    }
    aRaw.push_back(s);
    std::reverse(aRaw.begin(), aRaw.end());
    float fSize = 32;
    for (; fSize > 16; fSize -= 2)
    {
        aLines.clear();
        for (const Str& t : aRaw)
            for (const Str& u : Wrap(FONT_BODY, fSize, t, r.w - U(20)))
                aLines.push_back(u);
        if (aLines.size() * TextLine(FONT_BODY, fSize) <= r.h)
            break;
    }
    float y = r.y + TextLine(FONT_BODY, fSize) / 2;
    for (size_t i = bDropFirst ? 1 : 0; i < aLines.size() && y < r.y + r.h; ++i, y += TextLine(FONT_BODY, fSize))
        Label(FONT_BODY, fSize, r.x + r.w / 2, y, aLines[i], kWhite, 0);
}

void GridBox(const char* szKey, const char* szWhere, const SDL_FRect& r)
{
    Outline({ r.x - U(5), r.y - U(5), r.w + U(10), r.h + U(10) }, { 110, 94, 60 }, U(4));
    AddLens(r, float(Int(szKey, 0)), float(Int(szKey, 1)), float(Int(szKey, 2)), float(Int(szKey, 3)), true, szWhere);
    if (gsSelected == szWhere && Selected() && Has("hover.rect"))
    {
        const float kx = r.w / Int(szKey, 2, 1), ky = r.h / Int(szKey, 3, 1);
        Outline({ r.x + (Int("hover.rect", 0) - Int(szKey, 0)) * kx, r.y + (Int("hover.rect", 1) - Int(szKey, 1)) * ky, Int("hover.rect", 2) * kx,
                  Int("hover.rect", 3) * ky }, kGold, U(5));
    }
}

float FitCell(const char* szKey, float w, float h, float fMost)
{
    return std::min({ w / std::max(1, Int(szKey, 4)), h / std::max(1, Int(szKey, 5)), fMost });
}

// The right half of every item screen: the bag, the selected item's card, and what can be done with it
void BagSide(Screen e, const SDL_FRect& rSide)
{
    SDL_FRect r = rSide;
    if (Has("bag.tabs"))   // Items and Charms (engine/patches/0648)
    {
        const float h = U(84), w = h * Int("bag.tabs", 2) / Int("bag.tabs", 3, 1);
        AddLens({ r.x + (r.w - w) / 2, r.y, w, h }, float(Int("bag.tabs", 0)), float(Int("bag.tabs", 1)), float(Int("bag.tabs", 2)),
                float(Int("bag.tabs", 3)), false, "panel");
        r.y += h + U(6);
        r.h -= h + U(6);
    }
    const float c = FitCell("grid.bag", r.w - U(12), r.h * 0.62f, U(108));
    const float gw = c * Int("grid.bag", 4), gh = c * Int("grid.bag", 5);
    if (gw > 0)
        GridBox("grid.bag", "bag", { r.x + (r.w - gw) / 2, r.y + U(6), gw, gh });
    const float bh = U(92);
    const SDL_FRect card = { r.x, r.y + gh + U(28), r.w, r.h - gh - bh - U(48) };
    Fill(card, kDark, 214);
    Outline(card, { 84, 74, 50 }, U(3));
    const SDL_FRect inner = { card.x + U(14), card.y + U(12), card.w - U(28), card.h - U(24) };
    if (Int("held"))
    {
        Label(FONT_BODY, 30, r.x + r.w / 2, card.y + card.h * 0.38f, Ascii("Holding an item"), kGold, 0);
        Label(FONT_BODY, 26, r.x + r.w / 2, card.y + card.h * 0.62f, Ascii("Tap a slot to place it"), kWhite, 0);
    }
    else if (Int("targeting"))
        Label(FONT_BODY, 30, r.x + r.w / 2, card.y + card.h / 2, Ascii("Tap the item to use it on"), kGold, 0);
    else if (Selected())
        Tooltip(inner);
    else
    {
        Label(FONT_BODY, 26, r.x + r.w / 2, card.y + card.h * 0.38f, Ascii("Tap an item to look at it, drag to move it"), kGrey, 0);
        Label(FONT_BODY, 26, r.x + r.w / 2, card.y + card.h * 0.62f, Ascii(e == Screen::Stash ? "Double tap to stash or withdraw" : "Double tap for its first action"), kGrey, 0);
    }
    const auto a = Actions(e);
    const float by = r.y + r.h - bh, bw = a.empty() ? 0 : std::min(U(360), (r.w - U(12) * (a.size() - 1)) / a.size());
    float bx = r.x + (r.w - (bw + U(12)) * a.size() + U(12)) / 2;
    for (size_t i = 0; i < a.size(); ++i, bx += bw + U(12))
    {
        const SDL_FRect b = { bx, by, bw, bh };
        Button(b, Ascii(a[i].szLabel), a[i].tMod);
        Tap(b, a[i].fn);
    }
    if (Int("held") && Has("free.bag"))
    {
        const SDL_FRect b = { r.x + r.w / 2 - U(180), by, U(360), bh };
        Button(b, Ascii("Put in Bag"), kLit);
        Tap(b, [] { Queue({ ToStep("free.bag"), Do(Step::Left) }); });
    }
}

void DrawResists(const SDL_FRect& r)
{
    static const char* const kNames[4] = { "Fire", "Cold", "Light", "Poison" };
    static const Color kColors[4] = { { 255, 122, 70 }, { 120, 170, 255 }, { 250, 230, 90 }, { 110, 220, 90 } };
    for (int i = 0; i < 4; ++i)
    {
        const SDL_FRect b = { r.x + r.w * i / 4, r.y, r.w / 4 - U(6), r.h };
        Slot(b);
        Label(FONT_BODY, 22, b.x + b.w / 2, b.y + b.h * 0.29f, Ascii(kNames[i]), kColors[i], 0);
        const int n = Int("char.resist", i);
        Label(FONT_BODY, 28, b.x + b.w / 2, b.y + b.h * 0.70f, Format("%d%%", n), n < 0 ? kRed : n >= Int("char.resistmax", i, 75) ? kGold : kWhite, 0);
    }
}

// The doll: weapons at the sides, helm, armour and belt down the middle, as the slots' own rectangles in the game's
// panel, each copied at one scale
void Doll(Screen e, const SDL_FRect& area)
{
    Stone(area, { 255, 255, 255 }, true);
    Outline(area, { 92, 70, 40 }, U(5));
    // body places: 1 head 2 neck 3 torso 4 right arm 5 left arm 6 right ring 7 left ring 8 belt 9 feet 10 gloves
    struct Place
    {
        int nLoc, nCol;
        float y;   // in the game's pixels
    };
    const bool bMerc = e == Screen::Mercenary;
    static const Place kPlaces[] = { { 4, 0, 24 }, { 10, 0, 146 }, { 6, 1, 160 }, { 1, 2, 4 }, { 3, 2, 68 }, { 8, 2, 160 }, { 2, 3, 74 }, { 7, 3, 160 }, { 5, 4, 24 }, { 9, 4, 146 } };
    const float k = std::min(area.w / (5 * 62.0f), area.h / 208.0f);
    const float x0 = area.x + (area.w - 5 * 62 * k) / 2, y0 = area.y + (area.h - 204 * k) / 2;
    for (const Place& p : kPlaces)
    {
        const int w = Int("slot", p.nLoc * 4 + 2), h = Int("slot", p.nLoc * 4 + 3);
        if (w <= 0 || h <= 0)
            continue;
        const SDL_FRect r = { x0 + (p.nCol * 62 + (62 - w) / 2.0f) * k, y0 + p.y * k, w * k, h * k };
        Outline({ r.x - U(5), r.y - U(5), r.w + U(10), r.h + U(10) }, { 52, 42, 28 }, U(5));
        AddLens(r, float(Int("slot", p.nLoc * 4)), float(Int("slot", p.nLoc * 4 + 1)), float(w), float(h), true, "body");
        if (gsSelected == "body" && Selected() && gnSelX >= gaLenses.back().sx && gnSelX < gaLenses.back().sx + w && gnSelY >= gaLenses.back().sy
            && gnSelY < gaLenses.back().sy + h)
            Outline(r, kGold, U(5));
        if (!bMerc && (p.nLoc == 4 || p.nLoc == 5))
            for (int i = 0; i < 2; ++i)
            {
                const SDL_FRect t = { r.x + i * r.w / 2, r.y - 22 * k, r.w / 2 - U(3), 20 * k };
                const bool bOn = Int("inv.swap") == i;
                Stone(t, bOn ? kLit : Color{ 120, 116, 110 });
                Outline(t, { 60, 48, 30 }, U(3));
                Label(FONT_BODY, 26, t.x + t.w / 2, t.y + t.h / 2, Ascii(i ? "II" : "I"), bOn ? kWhite : kGrey, 0);
                if (!bOn)
                    Tap(t, [] { IBLIS_PadKey('W', 1); IBLIS_PadKey('W', 0); });
            }
    }
}

Str ClassLine()
{
    return Format("Level %d ", Int("char.level")) + Text("char.classname");
}

// ---------------------------------------------------------------- the screens
void DrawInventory(Screen e, float x, float w)
{
    const SDL_FRect r = Window(Ascii(e == Screen::Mercenary ? "Mercenary" : "Inventory & Equipment"), x, w);
    GoldLabel(x + w - U(140), U(70), Int("inv.gold"));
    if (e == Screen::Inventory && Int("inv.gold") > 0)
        Tap({ x + w - U(420), U(20), U(290), U(94) }, [] { Ask(-11); });
    const float lw = r.w * 0.47f;
    Doll(e, { r.x, r.y, lw, r.h - U(222) });
    const float y = r.y + r.h - U(206);
    Fill({ r.x, y, lw, U(206) }, kDark, 190);
    Outline({ r.x, y, lw, U(206) }, { 84, 74, 50 }, U(3));
    Label(FONT_BODY, 30, r.x + U(20), y + U(30), e == Screen::Mercenary ? Format("Level %d Mercenary", Int("merc.level")) : ClassLine(), kGold);
    const bool bMerc = e == Screen::Mercenary;   // he has no vitality or energy of his own
    const char* const kNames[4] = { "Str", "Dex", bMerc ? "Life" : "Vit", bMerc ? "Def" : "Ene" };
    const float bw = (lw - U(40)) / 2;
    Label(FONT_BODY, 22, r.x + U(12) + bw / 2, y + U(72), Ascii("Attributes"), kGrey, 0);
    Label(FONT_BODY, 22, r.x + U(28) + bw * 1.5f, y + U(72), Ascii("Resistances"), kGrey, 0);
    for (int i = 0; i < 4; ++i)
    {
        const SDL_FRect b = { r.x + U(12) + bw * i / 4, y + U(92), bw / 4 - U(6), U(100) };
        Slot(b);
        Label(FONT_BODY, 22, b.x + b.w / 2, b.y + b.h * 0.29f, Ascii(kNames[i]), kGrey, 0);
        const int n = bMerc && i > 1 ? Int(i == 2 ? "merc.life" : "merc.defense") : Int("char.stat", i);
        Label(FONT_BODY, 28, b.x + b.w / 2, b.y + b.h * 0.70f, Format("%d", n), n > Int("char.base", i, n) && !(bMerc && i > 1) ? kBlue : kWhite, 0);
    }
    DrawResists({ r.x + U(28) + bw, y + U(92), bw, U(100) });
    BagSide(e, { r.x + lw + U(28), r.y, r.w - lw - U(28), r.h });
}

// The game's gold dialog: 1 drops, 2 offers in a trade, 3 deposits, 4 withdraws
void DrawGold(float x, float w)
{
    static const char* const kTitles[5] = { "Drop Gold", "Drop Gold", "Offer Gold", "Deposit Gold", "Withdraw Gold" };
    const int nMax = Int("gold.max");
    const SDL_FRect r = Window(Ascii(kTitles[std::clamp(Int("gold.mode"), 0, 4)]), x + w * 0.2f, w * 0.6f);
    if (!gbGoldTyped)
        gnGold = nMax;
    const float lw = r.w * 0.40f, kw = (r.w - lw - U(30)) / 3, kh = r.h / 4;
    const SDL_FRect a = { r.x, r.y + U(10), lw, U(130) };
    Slot(a);
    Label(FONT_TITLE, 44, a.x + a.w / 2, a.y + a.h / 2, Format("%d", gnGold), kGold, 0);
    Label(FONT_BODY, 26, a.x + a.w / 2, a.y + a.h + U(40), Format("of %d", nMax), kGrey, 0);
    auto Key = [&](const SDL_FRect& b, const char* sz, Color c, std::function<void()> fn) {
        Button(b, Ascii(sz), c, true, true);
        Tap(b, std::move(fn));
    };
    Key({ r.x, r.y + kh + U(90), lw / 2 - U(6), kh * 0.6f }, "Half", kPlain, [nMax] { gnGold = nMax / 2; gbGoldTyped = true; });
    Key({ r.x + lw / 2 + U(6), r.y + kh + U(90), lw / 2 - U(6), kh * 0.6f }, "All", kPlain, [nMax] { gnGold = nMax; gbGoldTyped = true; });
    Key({ r.x, r.y + r.h - kh * 1.3f, lw, kh * 0.6f }, "OK", kLit, [] { Ask(-20); });
    Key({ r.x, r.y + r.h - kh * 0.6f, lw, kh * 0.6f }, "Cancel", { 255, 130, 110 }, [] { gnGold = -1; gbGoldTyped = true; Ask(-20); });
    static const char* const kKeys[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Clear", "0", "Back" };
    for (int i = 0; i < 12; ++i)
        Key({ r.x + lw + U(30) + (i % 3) * kw, r.y + (i / 3) * kh, kw - U(10), kh - U(12) }, kKeys[i], kPlain, [i, nMax] {
            const Sint64 n = gbGoldTyped ? gnGold : i == 11 ? nMax : 0;
            gnGold = i == 9 ? 0 : i == 11 ? static_cast<int>(n / 10) : static_cast<int>(std::min<Sint64>(n * 10 + (i == 10 ? 0 : i + 1), nMax));
            gbGoldTyped = true;
        });
}

void GoldButton(const SDL_FRect& r, const char* sz, bool bCan, int nAsk)
{
    Button(r, Ascii(sz), kPlain, bCan);
    if (bCan)
        Tap(r, [nAsk] { Ask(nAsk); });
}

// The framed stash (0661): its side tabs and the gold down the left, so that the grid or the tab's slots have the height
void DrawFramedStash(const SDL_FRect& left)
{
    const float g = U(12), cw = U(200), kt = cw / 80, top = float(Int("stash.top")), px = float(Int("frame", 2));
    const int nSides = Int("stash.sides"), nTabs = Int("stash.tabs");
    const float sx = px + (Int("stash.side") == 2 ? 320 : -80);
    float y = left.y + g;
    for (int i = 0; i < nSides; ++i, y += 24 * kt + g)
        AddLens({ left.x + g, y, cw, 24 * kt }, sx, top + 24 + 32 + i * 24, 80, 24, false, "panel");
    const float bh = U(80), by = left.y + left.h - 2 * (bh + g);
    Label(FONT_BODY, 24, left.x + g + cw / 2, by - U(58), Ascii("Stash gold"), kGrey, 0);
    Label(FONT_BODY, 26, left.x + g + cw / 2, by - U(24), Format("%d", Int("inv.stashgold")), kGold, 0);
    GoldButton({ left.x + g, by, cw, bh }, "Withdraw", Int("inv.stashgold") > 0, -14);
    GoldButton({ left.x + g, by + bh + g, cw, bh }, "Deposit", Int("inv.gold") > 0, -13);
    const SDL_FRect a = { left.x + cw + 2 * g, left.y + g, left.w - cw - 3 * g, left.h - 2 * g };
    if (Has("grid.stash"))
    {
        const float k = a.w / 320, th = nTabs * k;
        if (nTabs)
            AddLens({ a.x, a.y, a.w, th }, px, top, 320, float(nTabs), false, "panel");
        const float h = a.h - th - g, c = FitCell("grid.stash", a.w - g, h, U(150));
        const float gw = c * Int("grid.stash", 4), gh = c * Int("grid.stash", 5);
        GridBox("grid.stash", "stash", { a.x + (a.w - gw) / 2, a.y + th + g + (h - gh) / 2, gw, gh });
        return;
    }
    const float ph = Int("stash.view") ? 486.f : 462.f, k = std::min(a.w / 320, a.h / ph);   // without the panel's own gold, under it
    AddLens({ a.x + (a.w - 320 * k) / 2, a.y + (a.h - ph * k) / 2, 320 * k, ph * k }, px, top + nTabs, 320, ph, false, "panel");
#ifdef __ANDROID__
    if (Int("stash.view"))   // its search field
    {
        const SDL_FRect b = { left.x + g, by - U(180), cw, bh };
        Button(b, Ascii("Keys"), kPlain);
        Tap(b, [] { ToggleKeyboard(); });
    }
#endif
}

void DrawTwoGrids(Screen e, float x, float w)
{
    const bool bStash = e == Screen::Stash;
    const SDL_FRect r = Window(Ascii(bStash ? "Horadric Stash" : e == Screen::Cube ? "Horadric Cube" : "Trade"), x, w);
    GoldLabel(x + w - U(140), U(70), Int("inv.gold"));
    const float lw = r.w * 0.47f;
    const SDL_FRect left = { r.x, r.y, lw, r.h };
    const char* szGrid = bStash ? "grid.stash" : e == Screen::Cube ? "grid.cube" : "grid.shop";
    const char* szWhere = bStash ? "stash" : e == Screen::Cube ? "cube" : "shop";
    // the game's own panel at the left, 320 x 432
    const float px = float(Int("frame", 2)), py = float(Int("frame", 1) + Int("frame", 3) - 0x1E0);
    Fill(left, kDark, 200);
    Outline(left, { 84, 74, 50 }, U(3));
    if (bStash && Int("stash.side"))
        DrawFramedStash(left);
    else if (!Has(szGrid))
    {
        // a mod's tab without a plain grid (gems, runes): its whole panel, larger
        const float k = std::min((lw - U(20)) / 320, (r.h - U(20)) / 432);
        AddLens({ left.x + (lw - 320 * k) / 2, left.y + (r.h - 432 * k) / 2, 320 * k, 432 * k }, px, bStash ? float(Int("stash.top")) : py + 0x20, 320, 432, false, "panel");
    }
    else
    {
        float fTop = U(12), fBottom = U(12);
        const float ks = (lw - U(24)) / 320;
        if (bStash && Int("stash.pages"))
        {
            const int nTabs = Int("stash.tabs"), nTab = Int("stash.tab");
            AddLens({ left.x + U(12), left.y + fTop, 320 * ks, nTabs * ks }, px, float(Int("stash.top")), 320, float(nTabs), false, "panel");
            fTop += nTabs * ks + U(12);
            if (nTab >= 1 && nTab <= Int("stash.pages"))
            {
                // the shared pages' arrows (inv.cpp's INV_IblisOverStashArrow)
                AddLens({ left.x + (lw - 187 * ks) / 2, left.y + fTop, 187 * ks, 32 * ks }, px + 14, float(Int("stash.top") + 385), 187, 32, false, "panel");
                fTop += 32 * ks + U(12);
            }
        }
        else if (e == Screen::Shop)
        {
            const float h = 32 * ks;
            // the tabs over the grid
            AddLens({ left.x + U(12), left.y + U(12), 320 * ks, h }, px, float(Int(szGrid, 1) - 66), 320, 32, false, "panel");
            fTop += h + U(12);
        }
        if (e != Screen::Stash)
        {
            const float h = 40 * ks;   // the shop's buttons under it, the cube's transmute
            if (e == Screen::Shop)
                AddLens({ left.x + U(12), left.y + left.h - h - U(12), 320 * ks, h }, px, float(Int(szGrid, 1) + Int(szGrid, 3) + 28), 320, 40, false, "panel");
            else
            {
                const SDL_FRect b = { left.x + lw / 2 - U(200), left.y + left.h - U(116), U(400), U(96) };
                Button(b, Ascii("Transmute"), kLit);
                Tap(b, [] {
                    const int y = Int("frame", 1) + Int("frame", 3);
                    Queue({ MoveStep(Int("frame", 2) + 0x90 + 16, y - 0xBC - 16), Do(Step::Left) });
                });
            }
            fBottom += e == Screen::Shop ? h + U(12) : U(116);
        }
        else
        {
            const float bw = (lw - U(48)) / 2, y = left.y + left.h - U(104);
            Label(FONT_BODY, 26, left.x + lw / 2, y - U(28), Format("Stash gold: %d", Int("inv.stashgold")), kGold, 0);
            const SDL_FRect a = { left.x + U(16), y, bw, U(92) }, b = { left.x + U(32) + bw, y, bw, U(92) };
            GoldButton(a, "Withdraw Gold", Int("inv.stashgold") > 0, -14);
            GoldButton(b, "Deposit Gold", Int("inv.gold") > 0, -13);
            fBottom += U(150);
        }
        const float c = FitCell(szGrid, lw - U(32), r.h - fTop - fBottom, U(150));
        const float gw = c * Int(szGrid, 4), gh = c * Int(szGrid, 5);
        GridBox(szGrid, szWhere, { left.x + (lw - gw) / 2, left.y + fTop + (r.h - fTop - fBottom - gh) / 2, gw, gh });
    }
    BagSide(e, { r.x + lw + U(28), r.y, r.w - lw - U(28), r.h });
}

void DrawArrow(float x1, float y1, float x2, float y2, bool bLit)
{
    const Color c = bLit ? Color{ 226, 172, 72 } : Color{ 92, 82, 66 };
    const float t = U(6), m = y2 - U(20);
    auto V = [&](float x, float a, float b) { Fill({ x - t / 2, std::min(a, b), t, std::abs(b - a) }, c); };
    if (std::abs(x1 - x2) < 1)
        V(x1, y1, y2);
    else
    {
        V(x1, y1, m);
        Fill({ std::min(x1, x2) - t / 2, m - t / 2, std::abs(x2 - x1) + t, t }, c);
        V(x2, m, y2);
    }
    for (int i = 0; i < 4; ++i)
        Fill({ x2 - U(12) + i * U(3), y2 - U(12) + i * U(3), U(24) - i * U(6), U(3) }, c);
}

void SelectSkill(int nId, int x, int y)
{
    gnTreeSel = nId;
    Queue({ MoveStep(x, y) });
}

// A click with Ctrl (5 points) or Shift (20) held long enough for the game to see the key (0675)
void Bulk(int x, int y, int nKey)
{
    Queue({ MoveStep(x, y), KeyStep(true, nKey), Do(Step::Left), WaitStep(120), KeyStep(false, nKey) });
}

void DrawSkillTree(float x, float w)
{
    const SDL_FRect r = Window(Ascii("Skill Tree"), x, w);
    Label(FONT_BODY, 26, x + w - U(140), U(58), ClassLine(), kWhite, 1);
    Label(FONT_BODY, 26, x + w - U(140), U(94), Format("Skill points available: %d", Int("tree.points")), Int("tree.points") > 0 ? kGold : kGrey, 1);
    const float lw = r.w * 0.66f, th = U(76);
    const int nPage = Int("tree.page", 0, 1);
    for (int i = 0; i < 3; ++i)
    {
        Str s;
        for (int j = 0; j < 3; ++j)
            if (!Text("tree.tab", i * 3 + j).empty())
                s += (s.empty() ? Str() : Str(u" ")) + Text("tree.tab", i * 3 + j);
        const SDL_FRect t = { r.x + lw * i / 3, r.y, lw / 3 - U(6), th };
        const bool bOn = nPage == i + 1;
        Stone(t, bOn ? kLit : Color{ 120, 116, 110 });
        Outline(t, bOn ? kGold : Color{ 74, 66, 50 }, U(3));
        Label(FONT_BODY, 26, t.x + t.w / 2, t.y + t.h / 2, s, bOn ? kWhite : kGrey, 0);
        if (!bOn)
            Tap(t, [i] {
                gnTreeSel = -1;
                Queue({ MoveStep(Int("tree.tabx"), Int("tree.taby", i)), Do(Step::Left) });
            });
    }
    const SDL_FRect p = { r.x, r.y + th + U(6), lw, r.h - th - U(6) };
    Stone(p, { 255, 255, 255 }, true);
    Outline(p, { 92, 70, 40 }, U(5));
    const int n = Int("tree.count");
    const float ch = p.h / 6, cw = p.w / 3, s = std::min(U(96), ch * 0.72f);
    auto IconRect = [&](int i) {
        return SDL_FRect{ p.x + (Int("tree.col", i, 1) - 1) * cw + U(34), p.y + (Int("tree.row", i, 1) - 1) * ch + (ch - s) / 2 + U(6), s, s };
    };
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < n; ++k)
                if (Int("tree.req", i * 3 + j, -1) == Int("tree.id", k, -2))
                {
                    const SDL_FRect a = IconRect(k), b = IconRect(i);
                    DrawArrow(a.x + s / 2, a.y + s, b.x + s / 2, b.y - U(3), Int("tree.base", k) > 0);
                }
    int nSel = -1;
    for (int i = 0; i < n; ++i)
    {
        const SDL_FRect a = IconRect(i);
        const int nId = Int("tree.id", i), nBase = Int("tree.base", i), nBonus = Int("tree.bonus", i);
        const bool bSel = nId == gnTreeSel, bCan = Int("tree.can", i) != 0;
        if (bSel)
        {
            nSel = i;
            Fill({ a.x - U(12), a.y - U(12), a.w + U(24), a.h + U(24) }, { 255, 206, 96 }, 150);
        }
        Fill({ a.x - U(5), a.y - U(5), a.w + U(10), a.h + U(10) }, { 46, 34, 20 });
        SkillIcon(Int("char.class"), Int("tree.icon", i), a, false, nBase + nBonus > 0 || bCan ? Color{ 255, 255, 255 } : Color{ 120, 116, 112 });
        if (bSel || bCan)
            Outline(a, kGold, U(bSel ? 5 : 3));
        const float tx = a.x + a.w + U(16), fw = cw - a.w - U(56);
        const auto aName = Wrap(FONT_BODY, 26, Text("tree.name", i), fw);
        float ty = a.y + a.h / 2 - U(17) * aName.size();
        for (const Str& t : aName)
            Label(FONT_BODY, 26, tx, ty, t, kInk), ty += U(34);
        Label(FONT_BODY, 26, tx, ty, nBonus > 0 ? Format("%d (+%d)", nBase + nBonus, nBonus) : Format("(%d/%d)", nBase, Int("tree.max", i, 20)),
              nBonus > 0 ? Color{ 40, 48, 150 } : Color{ 104, 60, 20 });
        const int nx = Int("tree.x", i), ny = Int("tree.y", i);
        Tap({ a.x - U(12), a.y - U(12), cw - U(24), a.h + U(24) }, [=] { SelectSkill(nId, nx, ny); });
    }
    const SDL_FRect c = { r.x + lw + U(24), r.y, r.w - lw - U(24), r.h };
    Fill(c, kDark, 222);
    Outline(c, { 120, 98, 58 }, U(4));
    if (nSel < 0)
    {
        Label(FONT_BODY, 28, c.x + c.w / 2, c.y + c.h * 0.45f, Ascii("Tap a skill"), kGrey, 0);
        return;
    }
    const float is = U(110);
    SkillIcon(Int("char.class"), Int("tree.icon", nSel), { c.x + (c.w - is) / 2, c.y + U(20), is, is }, false);
    Outline({ c.x + (c.w - is) / 2, c.y + U(20), is, is }, kGold, U(4));
    Tooltip({ c.x + U(14), c.y + U(146), c.w - U(28), c.h - U(376) });
    const int nx = Int("tree.x", nSel), ny = Int("tree.y", nSel);
    const bool bCan = Int("tree.can", nSel) != 0;
    const SDL_FRect a = { c.x + U(20), c.y + c.h - U(216), c.w - U(40), U(96) }, b = { c.x + U(20), c.y + c.h - U(110), c.w - U(40), U(92) };
    const bool bFive = Int("bulk") && Int("tree.points") >= 5;   // Ctrl's five at a click (0675)
    const SDL_FRect a1 = { a.x, a.y, bFive ? a.w * 0.64f : a.w, a.h }, a5 = { a.x + a.w * 0.66f, a.y, a.w * 0.34f, a.h };
    Button(a1, Ascii("Assign Point (+)"), kLit, bCan);
    if (bCan)
        Tap(a1, [=] { Queue({ MoveStep(nx, ny), Do(Step::Left) }); });
    if (bFive)
    {
        Button(a5, Ascii("+5"), kLit, bCan);
        if (bCan)
            Tap(a5, [=] { Bulk(nx, ny, 0x11); });
    }
    const bool bBind = !Int("tree.passive", nSel) && Int("tree.base", nSel) + Int("tree.bonus", nSel) > 0;
    const int nId = Int("tree.id", nSel);
    Button(b, Ascii("Quick Bind"), kPlain, bBind);
    if (bBind)
        Tap(b, [=] { if (gfnQuickBind) gfnQuickBind(nId); });
}

void DrawCharacter(float x, float w)
{
    const SDL_FRect r = Window(Ascii("Character Attributes & Stats"), x, w);
    const int nPoints = Int("char.points");
    Label(FONT_BODY, 32, x + w - U(140), U(70), Format("Stat points remaining: %d", nPoints), nPoints > 0 ? kGold : kGrey, 1);
    const float c1 = r.w * 0.40f, c2 = r.w * 0.31f, c3 = r.w - c1 - c2 - U(40);
    // level and experience
    Label(FONT_BODY, 32, r.x + U(6), r.y + U(24), Text("char.name") + u"  " + ClassLine(), kWhite);
    const double dFrom = static_cast<unsigned int>(Int("char.exp", 2)), dTo = static_cast<unsigned int>(Int("char.exp", 1)), dNow = static_cast<unsigned int>(Int("char.exp"));
    const SDL_FRect bar = { r.x, r.y + U(54), c1, U(20) };
    Fill(bar, { 14, 12, 10 });
    Fill({ bar.x, bar.y, bar.w * static_cast<float>(dTo > dFrom ? std::clamp((dNow - dFrom) / (dTo - dFrom), 0.0, 1.0) : 1.0), bar.h }, { 206, 156, 66 });
    Outline(bar, { 96, 84, 58 }, U(3));
    Label(FONT_BODY, 24, r.x + U(6), r.y + U(98), dTo > 0 ? Format("XP: %.0f / %.0f", dNow, dTo) : Format("XP: %.0f", dNow), kGrey);
    // the attributes
    static const char* const kNames[4] = { "Strength", "Dexterity", "Vitality", "Energy" };
    const float y0 = r.y + U(126), fh = U(80), rh = (r.h - U(126) - fh - U(14)) / 4;
    for (int i = 0; i < 4; ++i)
    {
        const SDL_FRect a = { r.x, y0 + i * rh, c1, rh - U(12) };
        const int nNow = Int("char.stat", i), nBase = Int("char.base", i);
        Stone(a, { 255, 255, 255 }, true);
        Outline(a, { 92, 70, 40 }, U(5));
        const Str sName = Ascii(kNames[i]) + u": ";
        Label(FONT_TITLE, 38, a.x + U(28), a.y + a.h * 0.36f, sName, kInk);
        Label(FONT_TITLE, 38, a.x + U(28) + TextWidth(FONT_TITLE, 38, sName), a.y + a.h * 0.36f, Format("%d", nNow), nNow > nBase ? Color{ 36, 44, 160 } : nNow < nBase ? Color{ 160, 20, 10 } : kInk);
        Label(FONT_BODY, 26, a.x + U(28), a.y + a.h * 0.74f, nNow != nBase ? Format("Base: %d   %+d from items", nBase, nNow - nBase) : Format("Base: %d", nBase), { 96, 62, 26 });
        const float s = std::min(a.h - U(28), U(116));
        const SDL_FRect b = { a.x + a.w - s - U(20), a.y + (a.h - s) / 2, s, s };
        Stone(b, nPoints > 0 ? kLit : Color{ 110, 106, 100 });
        Outline(b, { 40, 30, 18 }, U(5));
        const Color tPlus = nPoints > 0 ? Color{ 255, 240, 200 } : Color{ 90, 86, 80 };
        Fill({ b.x + s * 0.24f, b.y + s * 0.44f, s * 0.52f, s * 0.12f }, tPlus);
        Fill({ b.x + s * 0.44f, b.y + s * 0.24f, s * 0.12f, s * 0.52f }, tPlus);
        if (nPoints > 0)
            Tap({ b.x - U(8), a.y, s + U(28), a.h }, [i] { Queue({ MoveStep(Int("char.plusx", i), Int("char.plusy", i)), Do(Step::Left) }); });
        for (int j = 0; j < 2; ++j)   // a mod's 5 and 20 points at a click
            if (Int("bulk") && nPoints >= (j ? 20 : 5))
            {
                const SDL_FRect d = { b.x - (j + 1) * (s + U(12)), b.y, s, s };
                Stone(d, kLit);
                Outline(d, { 40, 30, 18 }, U(5));
                Label(FONT_BODY, 32, d.x + s / 2, d.y + s / 2, Ascii(j ? "+20" : "+5"), { 255, 240, 200 }, 0);
                Tap({ d.x, a.y, s, a.h }, [i, j] { Bulk(Int("char.plusx", i), Int("char.plusy", i), j ? 0x10 : 0x11); });
            }
    }
    const SDL_FRect f = { r.x, r.y + r.h - fh, c1, fh };
    Slot(f);
    static const char* const kPools[3] = { "Life", "Mana", "Stamina" };
    static const char* const kKeys[3] = { "char.life", "char.mana", "char.stamina" };
    for (int i = 0; i < 3; ++i)
        Label(FONT_BODY, 26, f.x + f.w * (2 * i + 1) / 6, f.y + f.h / 2, Format("%s: %d/%d", kPools[i], Int(kKeys[i]), Int(kKeys[i], 1)), kWhite, 0);
    // combat
    const SDL_FRect m = { r.x + c1 + U(20), r.y, c2, r.h };
    Fill(m, kDark, 214);
    Outline(m, { 84, 74, 50 }, U(3));
    Label(FONT_BODY, 30, m.x + m.w / 2, m.y + U(34), Ascii("Combat Stats"), kGold, 0);
    struct Row
    {
        Str s, t;
    };
    std::vector<Row> a;
    static const char* const kHands[2] = { "Attack (right skill)", "Attack (left skill)" };
    for (int i = 1; i >= 0; --i)
        if (Int("char.rating", i))
            a.push_back({ Format("%s: %d", kHands[i], Int("char.rating", i)), Format("%d%% chance to hit the last monster", Int("char.hit", i)) });
    a.push_back({ Format("Defense: %d", Int("char.defense")), Int("char.behit") ? Format("%d%% chance to be hit", Int("char.behit")) : Str() });
    static const char* const kMore[9] = { "Faster Hit Recovery", "Faster Run/Walk", "Increased Attack Speed", "Faster Cast Rate", "Faster Block Rate",
                                          "Magic Find", "Gold Find", "Life Stolen per Hit", "Mana Stolen per Hit" };
    for (int i = 0; i < 9; ++i)
        a.push_back({ Format("%s: %d%%", kMore[i], Int("char.more", i)), Str() });
    float fUnits = 0;
    for (const Row& q : a)
        fUnits += q.t.empty() ? 1.0f : 1.7f;
    const float fRow = std::min(U(76), (m.h - U(76)) / fUnits);
    float y = m.y + U(66);
    for (size_t i = 0; i < a.size(); ++i)
    {
        const float h = fRow * (a[i].t.empty() ? 1.0f : 1.7f);
        if (i % 2)
            Fill({ m.x + U(8), y, m.w - U(16), h }, { 40, 37, 32 }, 160);
        Label(FONT_BODY, 26, m.x + U(22), y + (a[i].t.empty() ? h / 2 : h * 0.32f), a[i].s, kWhite);
        if (!a[i].t.empty())
            Label(FONT_BODY, 22, m.x + U(22), y + h * 0.74f, a[i].t, kGrey);
        y += h;
    }
    // resistances
    const SDL_FRect q = { m.x + m.w + U(20), r.y, c3, r.h };
    Fill(q, kDark, 214);
    Outline(q, { 84, 74, 50 }, U(3));
    Label(FONT_BODY, 30, q.x + q.w / 2, q.y + U(34), Ascii("Resistances"), kGold, 0);
    // the orbs' art in each element's colour
    static const Color kTints[4] = { { 255, 130, 60 }, { 90, 150, 255 }, { 255, 236, 90 }, { 110, 255, 90 } };
    static const int kOrbs[4] = { 0, 1, 3, 2 };
    static const char* const kResists[4] = { "Fire Resist", "Cold Resist", "Lightning Resist", "Poison Resist" };
    const float bh = U(92), eh = (q.h - U(76) - bh - U(24)) / 4;
    for (int i = 0; i < 4; ++i)
    {
        const float s = std::min(eh * 0.62f, U(110)), ry = q.y + U(66) + i * eh;
        Art("panel\\hlthmana", kOrbs[i], { q.x + U(22), ry + (eh - s) / 2, s, s }, kTints[i]);
        const int n = Int("char.resist", i);
        Label(FONT_BODY, 26, q.x + s + U(44), ry + eh * 0.34f, Ascii(kResists[i]) + u":", kWhite);
        const bool bMax = n >= Int("char.resistmax", i, 75);
        Label(FONT_BODY, 30, q.x + s + U(44), ry + eh * 0.66f, Format(bMax ? "%d%% (Max)" : "%d%%", n), n < 0 ? kRed : bMax ? kGold : kWhite);
    }
    const SDL_FRect b = { q.x + U(16), q.y + q.h - bh - U(16), q.w - U(32), bh };
    Button(b, Ascii("Mercenary"), kPlain, Int("merc") != 0);
    if (Int("merc"))
        Tap(b, [] { Ask(36); });
}

void DrawWaypoints(float x, float w)
{
    static const char* const kDifficulty[3] = { "Normal", "Nightmare", "Hell" };
    static const char* const kActs[5] = { "Act I", "Act II", "Act III", "Act IV", "Act V" };
    const SDL_FRect r = Window(Ascii("Waypoints"), x, w);
    Label(FONT_BODY, 28, x + w - U(140), U(70), Ascii(kDifficulty[std::clamp(Int("char.difficulty"), 0, 2)]), kWhite, 1);
    const int nAct = Int("way.act");
    if (nAct != gnWayAct)
        gnWayAct = nAct, gnWaySel = -1;
    const float tw = U(172);
    float tx = x + w - U(330) - tw * 5;
    for (int i = 0; i < 5; ++i, tx += tw)
    {
        const bool bOn = nAct == i, bOpen = Int("way.open", i) != 0;
        const SDL_FRect t = { tx, U(28), tw - U(10), U(84) };
        Stone(t, bOn ? kLit : bOpen ? Color{ 150, 146, 140 } : Color{ 70, 68, 66 });
        Outline(t, bOn ? kGold : Color{ 74, 66, 50 }, U(3));
        Label(FONT_BODY, 28, t.x + t.w / 2, t.y + t.h / 2, Ascii(kActs[i]), bOn ? kWhite : bOpen ? Color{ 200, 192, 176 } : kGrey, 0);
        if (bOpen && !bOn)
            Tap(t, [i] { Queue({ MoveStep(Int("way.tabx", i), Int("way.taby", i)), Do(Step::Left) }); });
    }
    const float lw = r.w * 0.5f;
    const SDL_FRect p = { r.x, r.y, r.w, r.h };
    Stone(p, { 255, 255, 255 }, true);
    Outline(p, { 92, 70, 40 }, U(5));
    int n = 0;
    while (n < 9 && !Text("way.name", n).empty())
        ++n;
    const float rh = (r.h - U(32)) / 9;
    for (int i = 0; i < n; ++i)
    {
        const SDL_FRect b = { r.x + U(18), r.y + U(16) + i * rh, lw - U(30), rh - U(8) };
        const bool bOn = Int("way.on", i) != 0, bHere = Int("way.here", i) != 0, bSel = gnWaySel == i;
        Stone(b, bSel ? kLit : bOn ? Color{ 130, 126, 120 } : Color{ 74, 72, 70 });
        Outline(b, bSel ? Color{ 255, 206, 96 } : Color{ 66, 56, 40 }, U(bSel ? 6 : 3));
        const float s = b.h - U(16);
        Art("menu\\waygateicons", bHere ? 0 : bOn ? 3 : 4, { b.x + U(10), b.y + U(8), s, s }, bOn && !bHere ? Color{ 120, 190, 255 } : Color{ 255, 255, 255 });
        Label(FONT_BODY, 30, b.x + s + U(34), b.y + b.h / 2, Text("way.name", i), bOn ? kWhite : kGrey);
        Label(FONT_BODY, 24, b.x + b.w - U(24), b.y + b.h / 2, Ascii(bHere ? "You are here" : bOn ? "Active" : "Locked"), bHere ? kGold : bOn ? Color{ 126, 196, 255 } : kGrey, 1);
        if (bOn)
            Tap(b, [i] { gnWaySel = i; });
    }
    const SDL_FRect c = { r.x + lw + U(14), r.y + U(24), r.w - lw - U(38), r.h - U(48) };
    // the act's quest medallions for a picture: the game has no view of each place
    static const int kIcons[5] = { 6, 6, 6, 3, 6 };
    const SDL_FRect pic = { c.x, c.y + U(56), c.w, c.h * 0.44f };
    Fill(pic, { 24, 19, 14 });
    const int nIcons = kIcons[std::clamp(nAct, 0, 4)], nPerRow = 3, nRows = (nIcons + 2) / 3;
    const float iw = std::min(pic.w / nPerRow, (pic.h / nRows) * 72 / 86);
    for (int i = 0; i < nIcons; ++i)
    {
        char szArt[32];
        std::snprintf(szArt, sizeof(szArt), "menu\\a%dq%d", nAct + 1, i + 1);
        const float ih = iw * 86 / 72;
        Art(szArt, 0, { pic.x + pic.w / 2 + (i % 3 - 1.5f) * iw * 1.25f + iw * 0.125f, pic.y + (pic.h - nRows * ih) / 2 + (i / 3) * ih, iw, ih }, { 255, 226, 176 });
    }
    Outline(pic, { 110, 84, 46 }, U(6));
    const bool bGo = gnWaySel >= 0 && gnWaySel < n && Int("way.on", gnWaySel) && !Int("way.here", gnWaySel);
    const SDL_FRect plaque = { c.x + c.w * 0.14f, c.y, c.w * 0.72f, U(84) };
    Button(plaque, gnWaySel >= 0 ? Text("way.name", gnWaySel) : Ascii("Choose a place"), kPlain);
    const float ty = pic.y + pic.h + U(58);
    Label(FONT_BODY, 26, c.x + c.w * 0.25f, ty, Ascii("Current location"), { 110, 74, 34 }, 0);
    Label(FONT_BODY, 32, c.x + c.w * 0.25f, ty + U(46), Text("way.herename"), kInk, 0);
    if (gnWaySel >= 0)
    {
        Label(FONT_BODY, 26, c.x + c.w * 0.75f, ty, Ascii("Destination"), { 110, 74, 34 }, 0);
        Label(FONT_BODY, 32, c.x + c.w * 0.75f, ty + U(46), Text("way.name", gnWaySel), kInk, 0);
        DrawArrow(c.x + c.w * 0.5f, ty - U(6), c.x + c.w * 0.5f, ty + U(50), true);
        if (Int("way.mlvl", gnWaySel) > 0)
            Label(FONT_BODY, 26, c.x + c.w * 0.5f, ty + U(110), Format("Monster level: %d", Int("way.mlvl", gnWaySel)), { 96, 62, 26 }, 0);
    }
    const SDL_FRect b = { c.x + c.w * 0.18f, c.y + c.h - U(132), c.w * 0.64f, U(124) };
    Button(b, Ascii("Teleport"), { 110, 160, 255 }, bGo, true);
    if (bGo)
        Tap(b, [] {
            Queue({ MoveStep(Int("way.x", gnWaySel), Int("way.y", gnWaySel)), Do(Step::Left) });
            gnWaySel = -1;
        });
}

// One of the game's small dialogs, over the view it belongs to and large enough for a thumb
void DrawDialog()
{
    const float sw = float(std::max(1, Int("dialog", 2))), sh = float(std::max(1, Int("dialog", 3)));
    const float k = std::min({ gfW * 0.80f / sw, gfH * 0.86f / sh, U(5) });
    const SDL_FRect r = { (gfW - sw * k) / 2, (gfH - sh * k) / 2, sw * k, sh * k };
    Fill({ 0, 0, gfW, gfH }, { 0, 0, 0 }, 150);
    Fill({ r.x - U(20), r.y - U(20), r.w + U(40), r.h + U(40) }, { 0, 0, 0 });
    AddLens(r, float(Int("dialog", 0)), float(Int("dialog", 1)), sw, sh, false, "dialog");
    Outline({ r.x - U(20), r.y - U(20), r.w + U(40), r.h + U(40) }, { 150, 122, 72 }, U(5));
    const SDL_FRect c = { r.x + r.w + U(36), r.y - U(20), U(92), U(92) };
    Art("panel\\buysellbtn", 10, c, { 255, 120, 100 });
    Tap({ c.x - U(12), c.y - U(12), c.w + U(24), c.h + U(24) }, [] { IBLIS_PadKey(0x1B, 1); IBLIS_PadKey(0x1B, 0); });
}

// The pages that open by a key alone (TEXT_IblisTouchPages, 0687), and what else has no button
void DrawMore(float x, float w)
{
    const SDL_FRect r = Window(Ascii("More"), x, w);
    static const char* const kNames[6] = { "", "Advanced Stats", "Statistics", "Item Filter", "Chronicle", "Loot Filter" };
    struct Entry
    {
        Str sLabel;
        std::function<void()> fn;
    };
    std::vector<Entry> a;
    for (int i = 1; i <= 'Z'; ++i)
        if (Int("pages", i))
            a.push_back({ i < 6 ? Ascii(kNames[i]) : Format("Mod page %c", i), [i] { Ask(-100 - i); } });
    a.push_back({ Ascii("Party"), [] { gbMore = false; Ask(22); } });
    a.push_back({ Ascii("Chat"), [] { gbMore = false; Ask(5); ToggleKeyboard(); } });
    const int nRows = std::max(4, (static_cast<int>(a.size()) + 1) / 2);
    const float bw = (r.w - U(24)) / 2, rh = r.h / nRows, bh = std::min(rh - U(20), U(150));
    for (size_t i = 0; i < a.size(); ++i)
    {
        const SDL_FRect b = { r.x + (i % 2) * (bw + U(24)), r.y + U(10) + (i / 2) * rh, bw, bh };
        Button(b, a[i].sLabel, kLit, true, true);
        Tap(b, a[i].fn);
    }
}

// One of them, from the game's frame: as large as fits, with buttons of its own at its right
void DrawPage()
{
    const float sw = float(std::max(1, Int("page", 2))), sh = float(std::max(1, Int("page", 3)));
    const float k = std::min((gfW - U(420)) / sw, (gfH - U(28)) / sh);
    const SDL_FRect r = { (gfW - sw * k) / 2, (gfH - sh * k) / 2, sw * k, sh * k };
    Fill({ 0, 0, gfW, gfH }, { 0, 0, 0 });
    Stone({ 0, 0, gfW, gfH }, { 44, 42, 40 });
    AddLens(r, float(Int("page", 0)), float(Int("page", 1)), sw, sh, false, "page");
    if (const int tw = Int("page.tabs"))
        AddLens({ r.x - tw * k, r.y + Int("page.tabs", 1) * k, tw * k, Int("page.tabs", 2) * k }, float(Int("page", 0) - tw),
                float(Int("page", 1) + Int("page.tabs", 1)), float(tw), float(Int("page.tabs", 2)), false, "page");
    const float bx = r.x + r.w + U(26);
    const SDL_FRect c = { bx, r.y + U(10), U(110), U(110) };
    Art("panel\\buysellbtn", 10, c, { 255, 120, 100 });
    Tap({ c.x - U(16), c.y - U(16), c.w + U(32), c.h + U(32) }, [] { Ask(-100); });
#ifdef __ANDROID__
    const SDL_FRect b = { bx, c.y + U(150), U(150), U(100) };   // for a page's search field
    Button(b, Ascii("Keys"), kPlain);
    Tap(b, [] { ToggleKeyboard(); });
#endif
}

void DrawQuests(float x, float w)
{
    const SDL_FRect r = Window(Ascii("Quest Log"), x, w);
    const float k = r.h / 432;
    const float px = float(Int("frame", 2)), py = float(Int("frame", 1) + Int("frame", 3) - 0x1C0);
    AddLens({ r.x, r.y, 320 * k, 432 * k }, px, py - 32, 320, 432, false, "panel");
    const SDL_FRect p = { r.x + 320 * k + U(24), r.y, r.w - 320 * k - U(24), r.h };
    Stone(p, { 255, 255, 255 }, true);
    Outline(p, { 92, 70, 40 }, U(5));
    Label(FONT_BODY, 28, p.x + p.w / 2, p.y + U(60), Ascii("Current quest"), { 110, 74, 34 }, 0);
    if (Text("quest").empty())
        Label(FONT_TITLE, 34, p.x + p.w / 2, p.y + U(130), Ascii("None in this act"), kInk, 0);
    float y = p.y + U(130);
    for (const Str& s : Wrap(FONT_TITLE, 38, Text("quest"), p.w - U(80)))
        Label(FONT_TITLE, 38, p.x + p.w / 2, y, s, kInk, 0), y += U(60);
    y += U(20);
    for (const Str& s : Wrap(FONT_BODY, 32, Text("quest", 1), p.w - U(100)))
        Label(FONT_BODY, 32, p.x + U(50), y, s, { 70, 46, 22 }), y += U(50);
}
}   // namespace

// ==================================================================================== shared with TouchControls.cpp
int Int(const char* szKey, int nIndex, int nDefault)
{
    const auto it = gModel.aInts.find(szKey);
    if (it == gModel.aInts.end())
        return nDefault;
    const auto jt = it->second.find(nIndex);
    return jt == it->second.end() ? nDefault : jt->second;
}

bool Has(const char* szKey) { return gModel.aInts.count(szKey) != 0; }

const Str& Text(const char* szKey, int nIndex)
{
    static const Str sNone;
    const auto it = gModel.aTexts.find(szKey);
    if (it == gModel.aTexts.end())
        return sNone;
    const auto jt = it->second.find(nIndex);
    return jt == it->second.end() ? sNone : jt->second;
}

Str Ascii(const char* sz)
{
    Str s;
    while (*sz)
        s += static_cast<unsigned char>(*sz++);
    return s;
}

Str Format(const char* szFormat, ...)
{
    char sz[256];
    va_list v;
    va_start(v, szFormat);
    std::vsnprintf(sz, sizeof(sz), szFormat, v);
    va_end(v);
    return Ascii(sz);
}

float U(float f) { return f * gfH / 1080; }

void BeginDraw(SDL_Renderer* pRenderer, float fWidth, float fHeight)
{
    if (gpR != pRenderer)   // a new window: the old one's textures went with it
        gaSprites.clear();
    gpR = pRenderer;
    gbEnlarged = false;
    gfW = fWidth;
    gfH = fHeight;
    SDL_SetRenderDrawBlendMode(gpR, SDL_BLENDMODE_BLEND);
}

void Fill(const SDL_FRect& r, Color c, Uint8 a)
{
    SDL_SetRenderDrawColor(gpR, c.r, c.g, c.b, a);
    SDL_RenderFillRect(gpR, &r);
}

void Outline(const SDL_FRect& r, Color c, float t, Uint8 a)
{
    t = std::max(1.0f, t);
    Fill({ r.x, r.y, r.w, t }, c, a);
    Fill({ r.x, r.y + r.h - t, r.w, t }, c, a);
    Fill({ r.x, r.y + t, t, r.h - 2 * t }, c, a);
    Fill({ r.x + r.w - t, r.y + t, t, r.h - 2 * t }, c, a);
}

void Art(const char* szFile, int nFrame, const SDL_FRect& r, Color m, Uint8 a)
{
    if (const Sprite* s = Find(szFile, nFrame))
    {
        SDL_SetTextureColorMod(s->p, m.r, m.g, m.b);
        SDL_SetTextureAlphaMod(s->p, a);
        SDL_RenderTexture(gpR, s->p, nullptr, &r);
    }
}

void SkillIcon(int nClass, int nFrame, const SDL_FRect& r, bool bRound, Color m)
{
    static const char* const kFiles[7] = { "Am", "So", "Ne", "Pa", "Ba", "Dr", "As" };
    // shortcut: a mod's own class shows the shared icons, until the game hands its icon file's name over too
    const std::string sFile = std::string("Spells\\") + (nClass >= 0 && nClass < 7 ? kFiles[nClass] : "") + "Skillicon";
    const Sprite* s = Find(sFile, nFrame);
    if (!s)
        return;
    SDL_SetTextureColorMod(s->p, m.r, m.g, m.b);
    SDL_SetTextureAlphaMod(s->p, 255);
    if (!bRound)
    {
        SDL_RenderTexture(gpR, s->p, nullptr, &r);
        return;
    }
    // a disc cut from the icon, inside its frame
    constexpr int n = 40;
    SDL_Vertex v[n + 1];
    int idx[n * 3];
    const SDL_FColor c = { m.r / 255.0f, m.g / 255.0f, m.b / 255.0f, 1 };
    v[0] = { { r.x + r.w / 2, r.y + r.h / 2 }, c, { 0.5f, 0.5f } };
    for (int i = 0; i < n; ++i)
    {
        const float a = 2 * 3.14159265f * i / n, cx = std::cos(a), cy = std::sin(a);
        v[i + 1] = { { v[0].position.x + cx * r.w / 2, v[0].position.y + cy * r.h / 2 }, c, { 0.5f + cx * 0.44f, 0.5f + cy * 0.44f } };
        idx[i * 3] = 0;
        idx[i * 3 + 1] = i + 1;
        idx[i * 3 + 2] = (i + 1) % n + 1;
    }
    SDL_SetTextureColorMod(s->p, 255, 255, 255);
    SDL_RenderGeometry(gpR, s->p, v, n + 1, idx, n * 3);
}

void Stone(const SDL_FRect& r, Color m, bool bParchment)
{
    const Sprite& s = StoneSprite(bParchment);
    if (!s.p)
    {
        Fill(r, bParchment ? Color{ 178, 154, 112 } : Color{ static_cast<Uint8>(m.r / 4), static_cast<Uint8>(m.g / 4), static_cast<Uint8>(m.b / 4) });
        return;
    }
    SDL_SetTextureColorMod(s.p, m.r, m.g, m.b);
    SDL_SetTextureAlphaMod(s.p, 255);
    // tiles, every other one mirrored so that their edges meet
    const float k = U(2.6f), tw = s.w * k, th = s.h * k;
    for (int j = 0; j * th < r.h; ++j)
        for (int i = 0; i * tw < r.w; ++i)
        {
            const float w = std::min(tw, r.w - i * tw), h = std::min(th, r.h - j * th);
            SDL_FRect src = { 0.5f, 0.5f, std::max(1.0f, w / k - 1), std::max(1.0f, h / k - 1) };
            if (i % 2)
                src.x = s.w - src.w - 0.5f;
            if (j % 2)
                src.y = s.h - src.h - 0.5f;
            src = Texels(s, src);
            const SDL_FRect d = { r.x + i * tw, r.y + j * th, std::min(w + 1, r.x + r.w - (r.x + i * tw)), std::min(h + 1, r.y + r.h - (r.y + j * th)) };
            const int nFlip = (i % 2 ? SDL_FLIP_HORIZONTAL : 0) | (j % 2 ? SDL_FLIP_VERTICAL : 0);
            SDL_RenderTextureRotated(gpR, s.p, &src, &d, 0, nullptr, static_cast<SDL_FlipMode>(nFlip));
        }
}

// A window: stone, with the gold braid the game's help screen has (corners, and strips between them)
void Panel(const SDL_FRect& r)
{
    Stone(r, { 118, 116, 114 });
    Outline(r, { 28, 25, 20 }, U(8));
    const Sprite* s = Find("menu\\helpborder", 0);
    if (!s || s->w < 200 || s->h < 200)
    {
        Outline(r, { 120, 98, 58 }, U(4));
        return;
    }
    SDL_SetTextureColorMod(s->p, 255, 255, 255);
    SDL_SetTextureAlphaMod(s->p, 255);
    const float k = U(1.9f), c = 56;
    for (int i = 0; i < 4; ++i)
    {
        const bool bR = i & 1, bB = i & 2;
        const SDL_FlipMode eFlip = static_cast<SDL_FlipMode>((bR ? SDL_FLIP_HORIZONTAL : 0) | (bB ? SDL_FLIP_VERTICAL : 0));
        const SDL_FRect corner = Texels(*s, { 0, 0, c, c }), d = { bR ? r.x + r.w - c * k : r.x, bB ? r.y + r.h - c * k : r.y, c * k, c * k };
        SDL_RenderTextureRotated(gpR, s->p, &corner, &d, 0, nullptr, eFlip);
    }
    for (int bFar = 0; bFar < 2; ++bFar)
    {
        for (float x = c * k; x < r.w - c * k; x += 128 * k)
        {
            const float w = std::min(128 * k, r.w - c * k - x);
            const SDL_FRect a = Texels(*s, { 72, 0, w / k, 14 }), d = { r.x + x, bFar ? r.y + r.h - 14 * k : r.y, w, 14 * k };
            SDL_RenderTextureRotated(gpR, s->p, &a, &d, 0, nullptr, bFar ? SDL_FLIP_VERTICAL : SDL_FLIP_NONE);
        }
        for (float y = c * k; y < r.h - c * k; y += 128 * k)
        {
            const float h = std::min(128 * k, r.h - c * k - y);
            const SDL_FRect a = Texels(*s, { 0, 100, 14, h / k }), d = { bFar ? r.x + r.w - 14 * k : r.x, r.y + y, 14 * k, h };
            SDL_RenderTextureRotated(gpR, s->p, &a, &d, 0, nullptr, bFar ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
        }
    }
}

// The menus' own stone button, its ends kept in shape
void Button(const SDL_FRect& r, const Str& s, Color m, bool bEnabled, bool bLit)
{
    const Sprite* p = r.w > r.h * 1.6f ? Find("FrontEnd\\MediumButtonBlank", 0) : nullptr;   // a square one is plain stone
    if (p)
    {
        const Color c = bEnabled ? m : Color{ 92, 90, 88 };
        SDL_SetTextureColorMod(p->p, c.r, c.g, c.b);
        SDL_SetTextureAlphaMod(p->p, 255);
        const float e = 22, d = std::round(std::min(e * r.h / p->h, r.w / 2)), x0 = std::round(r.x), x1 = std::round(r.x + r.w);   // whole pixels: no seams
        const SDL_FRect src[3] = { { 0, 0, e, float(p->h) }, { e, 0, p->w - 2 * e, float(p->h) }, { p->w - e, 0, e, float(p->h) } };
        const SDL_FRect dst[3] = { { x0, r.y, d, r.h }, { x0 + d, r.y, x1 - x0 - 2 * d, r.h }, { x1 - d, r.y, d, r.h } };
        for (int i = 0; i < 3; ++i)
        {
            const SDL_FRect t = Texels(*p, src[i]);
            SDL_RenderTexture(gpR, p->p, &t, &dst[i]);
        }
    }
    else
        Stone(r, bEnabled ? m : Color{ 92, 90, 88 }), Outline(r, { 122, 104, 66 }, U(4));
    float f = bLit ? 36.0f : 28.0f;
    while (f > 16 && TextWidth(FONT_BODY, f, s) > r.w - r.h * 0.7f)
        f -= 1;
    Label(FONT_BODY, f, r.x + r.w / 2, r.y + r.h / 2, s, bEnabled ? Color{ 255, 240, 206 } : Color{ 128, 124, 118 }, 0);
}

// fSize: the height of a cell of the font in 1080ths of the screen's
float TextWidth(Font eFont, float fSize, const Str& s)
{
    const FontData& f = LoadFont(eFont);
    if (!f.sheet.p)
        return U(fSize) * 0.6f * s.size();
    float w = 0;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == 0xFF && i + 2 < s.size() && s[i + 1] == u'c')
        {
            i += 2;
            continue;
        }
        if (const Glyph* g = FindGlyph(f, s[i]))
            w += g->nWidth;
    }
    return w * U(fSize) / f.nCell * kTextScale;
}

float TextLine(Font, float fSize) { return U(fSize) * 1.45f; }

void Label(Font eFont, float fSize, float x, float y, const Str& s, Color c, int nAlign)
{
    const FontData& f = LoadFont(eFont);
    const float w = TextWidth(eFont, fSize, s);
    x = std::round(nAlign < 0 ? x : nAlign ? x - w : x - w / 2);
    if (!f.sheet.p)
        return;
    const float k = U(fSize) / f.nCell * kTextScale;
    // letters stand on the cell's foot, as the game draws them: centre a capital on y
    const float top = std::round(y + f.nCap * k / 2 - f.nCell * k);
    const bool bShadow = c.r + c.g + c.b > 240;
    SDL_SetTextureAlphaMod(f.sheet.p, 255);
    for (int nPass = 0; nPass < 2; ++nPass)   // light text over its shadow; ink twice, for its thin strokes
    {
        float px = x;
        Color t = nPass || !bShadow ? c : Color{ 0, 0, 0 };
        const float o = nPass || !bShadow ? 0 : std::max(1.0f, U(2));
        SDL_SetTextureColorMod(f.sheet.p, t.r, t.g, t.b);
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == 0xFF && i + 2 < s.size() && s[i + 1] == u'c')
            {
                if (nPass)
                    t = GameColor(s[i + 2] - u'0'), SDL_SetTextureColorMod(f.sheet.p, t.r, t.g, t.b);
                i += 2;
                continue;
            }
            const Glyph* g = FindGlyph(f, s[i]);
            if (!g || g->nFrame >= static_cast<int>(f.aCells.size()))
                continue;
            const SDL_FRect &a = f.aCells[g->nFrame], src = Texels(f.sheet, a);
            const SDL_FRect d = { px + o, top + (f.nCell - a.h) * k + o, a.w * k, a.h * k };
            SDL_RenderTexture(gpR, f.sheet.p, &src, &d);
            px += g->nWidth * k;
        }
    }
}

void FrameCopy(float sx, float sy, float sw, float sh, const SDL_FRect& r)
{
    if (SDL_Texture* p = IBLIS_SDL_FrameTexture())
    {
        SDL_ScaleMode eMode;
        SDL_GetTextureScaleMode(p, &eMode);
        SDL_SetTextureScaleMode(p, SDL_SCALEMODE_PIXELART);
        const SDL_FRect a = { sx, sy, sw, sh };
        SDL_RenderTexture(gpR, p, &a, &r);
        SDL_SetTextureScaleMode(p, eMode);
    }
}

void Ask(int nPanel) { gnAsk = nPanel; }

void ToggleKeyboard()
{
#ifdef __ANDROID__
    if (SDL_Window* pWin = IblisWin_MainSdlWindow())
    {
        if (SDL_TextInputActive(pWin))
            SDL_StopTextInput(pWin);
        else
            SDL_StartTextInput(pWin);
    }
#endif
}

bool ScreenOpen() { return Shown() != Screen::None; }

// The cursor is the finger's: the hand shows only while it carries an item over the game's own view
bool HidesCursor() { return ScreenOpen() || !Int("held"); }

void DrawScreen(float fLeft, float fRight)
{
    const Screen e = Shown();
    gaHits.clear();
    gaLenses.clear();
    if (e != geLast)
    {
        geLast = e;
        gsSelected.clear();
        DropSteps();
        gbDragging = gbFinger = false;
        gnTreeSel = gnWaySel = -1;
        gbGoldTyped = false;
        if (e != Screen::None)   // the game's cursor off whatever it was over
            MoveNow(Int("frame", 0, 800) / 2, 2);
    }
    if (e == Screen::None)
    {
        gbMore = false;
        return;
    }
    if (e == Screen::Dialog || e == Screen::Page)
    {
        e == Screen::Page ? DrawPage() : DrawDialog();
        return;
    }
    Fill({ 0, 0, gfW, gfH }, { 0, 0, 0 });
    Stone({ 0, 0, gfW, gfH }, { 44, 42, 40 });
    const float x = fLeft + U(14), rw = U(196), w = fRight - U(14) - rw - U(10) - x;
    Rail(e, x + w + U(10), rw);
    switch (e)
    {
    case Screen::Inventory:
    case Screen::Mercenary: DrawInventory(e, x, w); break;
    case Screen::Stash:
    case Screen::Cube:
    case Screen::Shop: DrawTwoGrids(e, x, w); break;
    case Screen::SkillTree: DrawSkillTree(x, w); break;
    case Screen::Character: DrawCharacter(x, w); break;
    case Screen::Waypoints: DrawWaypoints(x, w); break;
    case Screen::Quests: DrawQuests(x, w); break;
    case Screen::Gold: DrawGold(x, w); break;
    case Screen::More: DrawMore(x, w); break;
    default: break;
    }
    if (Int("held"))
    {
        // the item in hand, as large as the bag shows it, where the finger is or last was
        float k = 3;
        for (const Lens& l : gaLenses)
            if (!std::strcmp(l.szWhere, "bag"))
                k = l.r.w / l.sw;
        IBLIS_SDL_DrawHeldItem(gnCursorX, gnCursorY, gfX, gfY, k);
    }
    if (!gsToast.empty() && SDL_GetTicks() - gnToastMs < 2500)
    {
        const float tw = TextWidth(FONT_BODY, 30, gsToast) + U(80);
        const SDL_FRect r = { (gfW - tw) / 2, gfH - U(210), tw, U(84) };
        Fill(r, kDark, 240);
        Outline(r, kGold, U(4));
        Label(FONT_BODY, 30, r.x + r.w / 2, r.y + r.h / 2, gsToast, kWhite, 0);
    }
}

bool Finger(Uint32 nType, SDL_FingerID nFinger, float x, float y)
{
    if (geLast == Screen::None || !ScreenOpen())
        return false;
    if (nType == SDL_EVENT_FINGER_DOWN)
    {
        if (gbFinger)
            return true;
        gbFinger = true;
        gbDragging = false;
        gnFinger = nFinger;
        gfDownX = gfX = x;
        gfDownY = gfY = y;
        gnLensDown = LensAt(x, y);
        if (gnLensDown >= 0 && gaSteps.empty())
        {
            ToFrame(gaLenses[gnLensDown], x, y, &gnDownX, &gnDownY);
            MoveNow(gnDownX, gnDownY);   // the game's tooltip, at once
        }
        return true;
    }
    if (!gbFinger || nFinger != gnFinger)
        return true;
    gfX = x;
    gfY = y;
    const bool bItems = gnLensDown >= 0 && gnLensDown < static_cast<int>(gaLenses.size()) && gaLenses[gnLensDown].bItems;
    const int nLens = LensAt(x, y);
    if (nType == SDL_EVENT_FINGER_MOTION)
    {
        if (bItems && !gbDragging && !Int("targeting") && gaSteps.empty() && std::hypot(x - gfDownX, y - gfDownY) > U(34))
        {
            gbDragging = true;
            gsSelected.clear();
            if (!Int("held"))   // lift what the finger went down on
                Queue({ MoveStep(gnDownX, gnDownY), Do(Step::Left) });
        }
        else if (gbDragging && gaSteps.empty() && nLens >= 0 && gaLenses[nLens].bItems)
        {
            int nX, nY;
            ToFrame(gaLenses[nLens], x, y, &nX, &nY);
            MoveNow(nX, nY);
        }
        return true;
    }
    gbFinger = false;
    if (gbDragging)
    {
        gbDragging = false;
        int nX = gnDownX, nY = gnDownY;   // let go of outside every slot: back where it was
        if (nLens >= 0 && gaLenses[nLens].bItems)
            ToFrame(gaLenses[nLens], x, y, &nX, &nY);
        Queue({ Do(Step::Held), MoveStep(nX, nY), Do(Step::Left) });
        return true;
    }
    if (gnLensDown >= 0)
    {
        if (nLens != gnLensDown || !gaSteps.empty())
            return true;
        const Lens& l = gaLenses[nLens];
        if (!l.bItems || Int("held") || Int("targeting"))
        {
            Queue({ MoveStep(gnDownX, gnDownY), Do(Step::Left) });
            gsSelected.clear();
            return true;
        }
        const Uint64 nNow = SDL_GetTicks();
        const bool bAgain = gsSelected == l.szWhere && nNow - gnTapMs < 450 && std::abs(gnSelX - gnDownX) < 29 && std::abs(gnSelY - gnDownY) < 29;
        gsSelected = l.szWhere;
        gnSelX = gnDownX;
        gnSelY = gnDownY;
        gnTapMs = nNow;
        const auto a = bAgain ? Actions(Shown()) : std::vector<Action>();
        if (!a.empty() && Shown() != Screen::Shop)   // never buy or sell by a double tap
            a[0].fn();
        return true;
    }
    for (size_t i = gaHits.size(); i-- > 0;)
        if (In(gaHits[i].r, x, y) && In(gaHits[i].r, gfDownX, gfDownY))
        {
            const auto fn = gaHits[i].fn;
            fn();
            break;
        }
    return true;
}

void Tick()
{
    if (gaSteps.empty())
        return;
    const Step t = gaSteps.front();
    const Uint64 nNow = SDL_GetTicks(), nFor = nNow - gnStepMs;
    auto Next = [&] { gaSteps.pop_front(); gnStepMs = nNow; };
    switch (t.eKind)
    {
    case Step::Move:
        MoveNow(t.x, t.y);
        Next();
        break;
    case Step::MoveTo:
        if (Has(t.szKey))
            MoveNow(Int(t.szKey, 0), Int(t.szKey, 1));
        else if (t.x >= 0)
            MoveNow(t.x, t.y);
        else
        {
            gaSteps.clear();
            break;
        }
        Next();
        break;
    case Step::Left:
    case Step::Right:
    case Step::Shift:
        if (nFor < 60)   // the game has to have seen the cursor there
            break;
        if (t.eKind == Step::Shift)
            IBLIS_PadKey(0x10, 1);
        IBLIS_PadMouseButton(t.eKind == Step::Right, 1);
        IBLIS_PadMouseButton(t.eKind == Step::Right, 0);
        if (t.eKind == Step::Shift)
            IBLIS_PadKey(0x10, 0);
        Next();
        break;
    case Step::KeyDown:
    case Step::KeyUp:
        IBLIS_PadKey(t.x, t.eKind == Step::KeyDown);
        Next();
        break;
    case Step::Held:
        if (Int("held"))
            Next();
        else if (nFor > 900)
            gaSteps.clear();
        break;
    case Step::IfHeld:
        if (Int("held"))
            Next();
        else
            gaSteps.clear();
        break;
    case Step::Wait:
        if (nFor >= static_cast<Uint64>(t.x))
            Next();
        break;
    }
}
}   // namespace touchui

// ==================================================================================== the game's side (0652)
extern "C" int IBLIS_TouchEnabled();

extern "C" void IBLIS_TouchUiInt(const char* szKey, int nIndex, int nValue)
{
    touchui::gNext.aInts[szKey][nIndex] = nValue;
}

extern "C" void IBLIS_TouchUiText(const char* szKey, int nIndex, const void* pText)
{
    if (pText)
        touchui::gNext.aTexts[szKey][nIndex] = static_cast<const char16_t*>(pText);
}

extern "C" void IBLIS_TouchUiBegin()
{
    touchui::gNext = touchui::Model();
}

extern "C" int IBLIS_TouchUiEnd()
{
    // a shop takes an item dropped anywhere on its shelves
    if (touchui::gNext.aInts.count("grid.shop"))
    {
        auto& a = touchui::gNext.aInts["grid.shop"];
        touchui::gNext.aInts["shop.drop"] = { { 0, a[0] + a[2] / 2 }, { 1, a[1] + a[3] / 2 } };
    }
    std::swap(touchui::gModel, touchui::gNext);
    touchui::gnModelMs = SDL_GetTicks();
    const int n = touchui::gnAsk;
    touchui::gnAsk = 0;
    return n;
}

extern "C" int IBLIS_TouchUiGold() { return touchui::gnGold; }

extern "C" int IBLIS_TouchUiTooltip(const void* pText, int)
{
    if (!IBLIS_TouchEnabled() || !touchui::ScreenOpen())
        return 0;
    touchui::gsTooltip = static_cast<const char16_t*>(pText);
    touchui::gnTooltipMs = SDL_GetTicks();
    return 1;
}
