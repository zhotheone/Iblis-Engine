// Text and the cursor at the screen's resolution (docs/ENGINE_EFFECTS.md; engine/patches/0446).
//
// The game draws its text into its 8-bit frame, which is then enlarged to the screen. With "HD text" on, each letter
// drawn is noted with what was under it (D2Gdi's gdiCore.cpp). When the frame is shown, a letter whose pixels are all
// still there, so that nothing was drawn over it, is taken out of the frame again and drawn over the enlarged picture,
// where the game put it, from an outline font: Fonts\\heading.ttf for the game's small capitals, Fonts\\text.ttf for the
// rest. A letter the outline font lacks (another alphabet) is the game's own, enlarged smoothly. Any letter with
// something over it stays as it was, so the order things are drawn in needs no care.
#include <SDL3/SDL.h>
#ifdef _WIN32
#define NOMINMAX
#endif
#include <windows.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

extern "C" int IBLIS_FxHdText();
extern "C" int IBLIS_FxHdCursor();
extern "C" int IBLIS_FontFrame(const void* pCelFile, int nChar);   // D2Win/Src/D2WinFont.cpp: -1 when it has none
extern "C" int IBLIS_FontChar(const void* pCelFile, int nFrame);

namespace
{
struct Shape   // a letter as the font has it, cut to its pixels
{
    int nLeft = 0, nTop = 0, nWidth = 0, nHeight = 0;   // from where it is drawn
    std::vector<unsigned char> aPixels;                 // the font's colors, 0 where there is nothing
    const void* pFont = nullptr;
    int nFrame = 0;
};
struct Placed   // drawn into this frame
{
    const Shape* pShape;
    int nX, nY;
    size_t nPixels;   // in gaUnder and gaWrote
};
struct Letter   // to draw over the picture
{
    const Shape* pShape;
    int nX, nY;
    std::uint32_t nColor;
};

std::map<std::pair<const void*, int>, Shape> gaShapes;
std::vector<Placed> gaPlaced;
std::vector<unsigned char> gaUnder, gaWrote, gaClean;
std::vector<Letter> gaLetters;
std::vector<int> gaWriter;   // the last letter drawn at each pixel, 1 up

const int kAtlas = 2048;
SDL_Renderer* gpOwner;
SDL_Texture* gpAtlas;
SDL_Texture* gpCursorTexture;
struct Spot
{
    SDL_FRect tRect;   // in the atlas
    int nX, nY;        // from the letter's top left, in screen pixels
};
std::map<const Shape*, Spot> gaSpots;
float gfSpotScale;
int gnShelfX, gnShelfY, gnShelfHeight;

int Light(std::uint32_t c)
{
    return 3 * (c >> 16 & 255) + 5 * (c >> 8 & 255) + 2 * (c & 255);   // 0 to 2550
}

// A picture with see-through parts, fScale times its size: smooth (Catmull-Rom), with its outline sharp again. A pixel
// is the center of its square, and the result has a border of kBorder pixels.
const int kBorder = 2;
void Enlarge(const std::uint32_t* pIn, int nWidth, int nHeight, float fScale, std::vector<std::uint32_t>* paOut, int* pnWidth, int* pnHeight)
{
    const int nOutWidth = static_cast<int>(std::ceil(nWidth * fScale)) + 2 * kBorder;
    const int nOutHeight = static_cast<int>(std::ceil(nHeight * fScale)) + 2 * kBorder;
    paOut->assign(static_cast<size_t>(nOutWidth) * nOutHeight, 0);
    const auto Weights = [](float t, float* w)
    {
        w[0] = ((-0.5f * t + 1) * t - 0.5f) * t;
        w[1] = (1.5f * t - 2.5f) * t * t + 1;
        w[2] = ((-1.5f * t + 2) * t + 0.5f) * t;
        w[3] = (0.5f * t - 0.5f) * t * t;
    };
    const float fSharp = std::max(1.0f, fScale * 0.8f);
    for (int y = 0; y < nOutHeight; ++y)
    {
        const float fY = (y - kBorder + 0.5f) / fScale - 0.5f, fRow = std::floor(fY);
        float aRow[4];
        Weights(fY - fRow, aRow);
        for (int x = 0; x < nOutWidth; ++x)
        {
            const float fX = (x - kBorder + 0.5f) / fScale - 0.5f, fColumn = std::floor(fX);
            float aColumn[4], a[4] = {};
            Weights(fX - fColumn, aColumn);
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                {
                    const int nX = static_cast<int>(fColumn) - 1 + i, nY = static_cast<int>(fRow) - 1 + j;
                    if (nX < 0 || nY < 0 || nX >= nWidth || nY >= nHeight)
                        continue;
                    const std::uint32_t c = pIn[nY * nWidth + nX];
                    const float f = aRow[j] * aColumn[i] * (c >> 24) / 255;
                    a[0] += f;
                    a[1] += f * (c >> 16 & 255);
                    a[2] += f * (c >> 8 & 255);
                    a[3] += f * (c & 255);
                }
            const float fAlpha = std::min(1.0f, (a[0] - 0.5f) * fSharp + 0.5f);
            if (fAlpha <= 0 || a[0] <= 0)
                continue;
            std::uint32_t c = static_cast<std::uint32_t>(fAlpha * 255 + 0.5f);
            for (int k = 1; k < 4; ++k)
                c = c << 8 | static_cast<std::uint32_t>(std::max(0.0f, std::min(255.0f, a[k] / a[0] + 0.5f)));
            (*paOut)[static_cast<size_t>(y) * nOutWidth + x] = c;
        }
    }
    *pnWidth = nOutWidth;
    *pnHeight = nOutHeight;
}

struct Outline
{
    std::vector<unsigned char> aFile;
    stbtt_fontinfo tInfo;
    bool bTried = false, bUsable = false;
};
Outline gaOutlines[2];   // the headings', the text's

Outline* OutlineOf(int i)
{
    Outline& t = gaOutlines[i];
    if (!t.bTried)
    {
        t.bTried = true;
        char szPath[MAX_PATH];
        const DWORD nLength = GetModuleFileNameA(nullptr, szPath, MAX_PATH);
        std::string sPath(szPath, nLength < MAX_PATH ? nLength : 0);
        sPath.resize(sPath.find_last_of("\\/") + 1);   // npos + 1 is 0
        sPath += i ? "Fonts\\text.ttf" : "Fonts\\heading.ttf";
        const HANDLE hFile = CreateFileA(sPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            const DWORD nSize = GetFileSize(hFile, nullptr);
            DWORD nRead = 0;
            if (nSize > 12 && nSize < 64 << 20)
            {
                t.aFile.resize(nSize);
                t.bUsable = ReadFile(hFile, t.aFile.data(), nSize, &nRead, nullptr) && nRead == nSize
                    && stbtt_GetFontOffsetForIndex(t.aFile.data(), 0) >= 0
                    && stbtt_InitFont(&t.tInfo, t.aFile.data(), stbtt_GetFontOffsetForIndex(t.aFile.data(), 0));
            }
            CloseHandle(hFile);
        }
    }
    return t.bUsable ? &t : nullptr;
}

const Shape* ShapeOf(const void* pFont, int nChar)
{
    const auto it = gaShapes.find({ pFont, IBLIS_FontFrame(pFont, nChar) });
    return it != gaShapes.end() && it->second.nWidth ? &it->second : nullptr;
}

// The letter from the outline font: as high as the game's capitals, on the game's line, its middle where the game's is,
// and no wider than the game's by more than a pixel, for the spacing. False when the font hasn't it.
bool FromOutline(const Shape& t, float fScale, std::vector<std::uint32_t>* paOut, int* pnWidth, int* pnHeight, int* pnX, int* pnY)
{
    const Shape* pCapital = ShapeOf(t.pFont, 'H');
    const Shape* pTall = ShapeOf(t.pFont, 'h');
    const Shape* pLow = ShapeOf(t.pFont, 'x');
    const int nChar = IBLIS_FontChar(t.pFont, t.nFrame);
    if (!pCapital || !pTall || !pLow || nChar <= ' ')
        return false;
    // in small capitals an h is as high as an x
    const Outline* pOutline = OutlineOf(pTall->nHeight > pLow->nHeight + 1);
    const int nGlyph = pOutline ? stbtt_FindGlyphIndex(&pOutline->tInfo, nChar) : 0;
    const int nCapital = pOutline ? stbtt_FindGlyphIndex(&pOutline->tInfo, 'H') : 0;
    int x0, y0, x1, y1, cx0, cy0, cx1, cy1;
    if (!nGlyph || !nCapital || !stbtt_GetGlyphBox(&pOutline->tInfo, nGlyph, &x0, &y0, &x1, &y1)
        || !stbtt_GetGlyphBox(&pOutline->tInfo, nCapital, &cx0, &cy0, &cx1, &cy1) || cy1 <= 0 || x1 <= x0)
        return false;
    const float fY = pCapital->nHeight * fScale / cy1;
    const float fX = std::min(fY, (t.nWidth + 1) * fScale / (x1 - x0));
    const float fLeft = (t.nWidth * fScale - (x1 - x0) * fX) / 2 - x0 * fX;   // the outline's origin, from the shape's
    const float fLine = (pCapital->nTop + pCapital->nHeight - t.nTop) * fScale;
    const float fShiftX = fLeft - std::floor(fLeft), fShiftY = fLine - std::floor(fLine);
    int nLeft, nTop, nRight, nBottom;
    stbtt_GetGlyphBitmapBoxSubpixel(&pOutline->tInfo, nGlyph, fX, fY, fShiftX, fShiftY, &nLeft, &nTop, &nRight, &nBottom);
    ++nRight;   // for the second strike below
    *pnWidth = nRight - nLeft;
    *pnHeight = nBottom - nTop;
    if (*pnWidth <= 0 || *pnHeight <= 0)
        return false;
    std::vector<unsigned char> aCover(static_cast<size_t>(*pnWidth) * *pnHeight);
    stbtt_MakeGlyphBitmapSubpixel(&pOutline->tInfo, aCover.data(), *pnWidth, *pnHeight, *pnWidth, fX, fY, fShiftX, fShiftY, nGlyph);
    paOut->resize(aCover.size());
    // light text on dark: its thin strokes need some help. The text's font has no bold: it is struck again to the right
    const bool bText = pOutline == &gaOutlines[1];
    for (size_t i = aCover.size(); i-- > 0;)
    {
        const float f = aCover[i] + (bText && i % *pnWidth ? 0.45f * aCover[i - 1] : 0);
        (*paOut)[i] = static_cast<std::uint32_t>(255 * std::pow(std::min(1.0f, f / 255), 0.7f) + 0.5f) << 24 | 0xFFFFFF;
    }
    *pnX = static_cast<int>(std::floor(fLeft)) + nLeft;
    *pnY = static_cast<int>(std::floor(fLine)) + nTop;
    return true;
}

SDL_Texture* Picture(SDL_Renderer* pRenderer, int nWidth, int nHeight)
{
    SDL_Texture* p = SDL_CreateTexture(pRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, nWidth, nHeight);
    if (p)
    {
        SDL_SetTextureBlendMode(p, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(p, SDL_SCALEMODE_NEAREST);
    }
    return p;
}

void Own(SDL_Renderer* pRenderer)
{
    if (gpOwner == pRenderer)
        return;
    gpOwner = pRenderer;
    gpAtlas = gpCursorTexture = nullptr;
    gaSpots.clear();
}

// Where a letter is in the atlas, enlarged into it the first time. pColors: the game's colors, for its shades.
const Spot* SpotOf(const Shape& t, float fScale, const std::uint32_t* pColors)
{
    if (gfSpotScale != fScale)
    {
        gaSpots.clear();
        gfSpotScale = fScale;
    }
    const auto it = gaSpots.find(&t);
    if (it != gaSpots.end())
        return &it->second;
    int nBrightest = 0;
    for (const unsigned char c : t.aPixels)
        if (c)
            nBrightest = std::max(nBrightest, Light(pColors[c]));
    if (nBrightest < 300)
        return nullptr;   // the screen is faded out: not now
    if (!gpAtlas && !(gpAtlas = Picture(gpOwner, kAtlas, kAtlas)))
        return nullptr;
    // in shades of white, which the letter's color is multiplied with
    std::vector<std::uint32_t> aIn(t.aPixels.size()), aOut;
    int nWidth, nHeight, nX = -kBorder, nY = -kBorder;
    if (!FromOutline(t, fScale, &aOut, &nWidth, &nHeight, &nX, &nY))
    {
        for (size_t i = 0; i < aIn.size(); ++i)
            if (const unsigned char c = t.aPixels[i])
                aIn[i] = 0xFF000000u | 0x10101u * static_cast<std::uint32_t>(255 * Light(pColors[c]) / nBrightest);
        Enlarge(aIn.data(), t.nWidth, t.nHeight, fScale, &aOut, &nWidth, &nHeight);
    }
    if (gaSpots.empty())
        gnShelfX = gnShelfY = gnShelfHeight = 0;
    if (gnShelfX + nWidth > kAtlas)
    {
        gnShelfX = 0;
        gnShelfY += gnShelfHeight;
        gnShelfHeight = 0;
    }
    if (nWidth > kAtlas || gnShelfY + nHeight > kAtlas)
    {
        // shortcut: a full atlas starts again next frame, evict single letters if a language's fonts need more
        gfSpotScale = 0;
        return nullptr;
    }
    const SDL_Rect tRect = { gnShelfX, gnShelfY, nWidth, nHeight };
    SDL_UpdateTexture(gpAtlas, &tRect, aOut.data(), nWidth * 4);
    gnShelfX += nWidth + 1;
    gnShelfHeight = std::max(gnShelfHeight, nHeight + 1);
    Spot& tSpot = gaSpots[&t];
    tSpot = { { float(tRect.x), float(tRect.y), float(nWidth), float(nHeight) }, nX, nY };
    return &tSpot;
}
}

// ---- for the renderer (D2Gdi/Src/gdiCore.cpp) ----

// The fonts are read again: what was kept of the old ones goes.
extern "C" void IBLIS_HdTextForget()
{
    gaPlaced.clear();
    gaLetters.clear();
    gaSpots.clear();
    gaShapes.clear();
}

// A new frame is begun.
extern "C" void IBLIS_HdTextFrame()
{
    gaPlaced.clear();
    gaUnder.clear();
    gaWrote.clear();
}

extern "C" int IBLIS_HdTextKnown(const void* pFont, int nFrame)
{
    return gaShapes.count({ pFont, nFrame }) != 0;
}

// A font's letter: nSize x nSize pixels it was drawn into at (nOriginX, nOriginY).
extern "C" void IBLIS_HdTextShape(const void* pFont, int nFrame, const unsigned char* pPixels, int nSize, int nOriginX, int nOriginY)
{
    Shape& t = gaShapes[{ pFont, nFrame }];
    t.pFont = pFont;
    t.nFrame = nFrame;
    int nLeft = nSize, nTop = nSize, nRight = 0, nBottom = 0;
    for (int y = 0; y < nSize; ++y)
        for (int x = 0; x < nSize; ++x)
            if (pPixels[y * nSize + x])
            {
                nLeft = std::min(nLeft, x);
                nRight = std::max(nRight, x + 1);
                nTop = std::min(nTop, y);
                nBottom = y + 1;
            }
    if (nLeft >= nRight)
        return;   // a space
    t.nLeft = nLeft - nOriginX;
    t.nTop = nTop - nOriginY;
    t.nWidth = nRight - nLeft;
    t.nHeight = nBottom - nTop;
    for (int y = nTop; y < nBottom; ++y)
        t.aPixels.insert(t.aPixels.end(), pPixels + y * nSize + nLeft, pPixels + y * nSize + nRight);
}

// The letter is about to be drawn at (nX, nY) of the frame, and has been (bDrawn).
extern "C" void IBLIS_HdTextLetter(const void* pFont, int nFrame, int nX, int nY, const unsigned char* pPixels, int nWidth, int nHeight, int bDrawn)
{
    static bool sbNoted;
    const Shape& t = gaShapes[{ pFont, nFrame }];
    if (!bDrawn)
    {
        nX += t.nLeft;
        nY += t.nTop;
        sbNoted = t.nWidth && nX >= 0 && nY >= 0 && nX + t.nWidth <= nWidth && nY + t.nHeight <= nHeight;
        if (!sbNoted)
            return;
        gaPlaced.push_back({ &t, nX, nY, gaUnder.size() });
    }
    else if (!sbNoted)
        return;
    const Placed& tPlaced = gaPlaced.back();
    std::vector<unsigned char>& a = bDrawn ? gaWrote : gaUnder;
    for (int y = 0; y < t.nHeight; ++y)
    {
        const unsigned char* pRow = pPixels + static_cast<size_t>(tPlaced.nY + y) * nWidth + tPlaced.nX;
        a.insert(a.end(), pRow, pRow + t.nWidth);
    }
}

// ---- for the presenter (SdlVideo.cpp) ----

// The finished frame without the letters that are to be drawn over it; the frame itself when there are none.
extern "C" const unsigned char* IBLIS_HdTextTake(const unsigned char* pPixels, int nWidth, int nHeight, const std::uint32_t* pColors, float fScale)
{
    gaLetters.clear();
    if (gaPlaced.empty() || gaWrote.size() != gaUnder.size() || fScale <= 1.01f || !IBLIS_FxHdText())
        return pPixels;
    const size_t nSize = static_cast<size_t>(nWidth) * nHeight;
    for (const Placed& p : gaPlaced)
        if (p.nX + p.pShape->nWidth > nWidth || p.nY + p.pShape->nHeight > nHeight)
            return pPixels;   // the frame's size changed since
    if (gaWriter.size() != nSize)
        gaWriter.assign(nSize, 0);
    // A letter is whole when each of its pixels is as it, or a letter drawn later (its own text over a shadow), left it
    const auto Each = [&](int i, auto f)
    {
        const Placed& p = gaPlaced[i];
        for (int y = 0, k = 0; y < p.pShape->nHeight; ++y)
            for (int x = 0; x < p.pShape->nWidth; ++x, ++k)
                if (p.pShape->aPixels[k])
                    f(static_cast<size_t>(p.nY + y) * nWidth + p.nX + x, p.nPixels + k);
    };
    const int nPlaced = static_cast<int>(gaPlaced.size());
    for (int i = 0; i < nPlaced; ++i)
        Each(i, [&](size_t n, size_t) { gaWriter[n] = i + 1; });
    std::vector<char> aWhole(nPlaced, 1);
    for (int i = nPlaced - 1; i >= 0; --i)
        Each(i, [&](size_t n, size_t k)
        {
            if (gaWriter[n] == i + 1 ? pPixels[n] != gaWrote[k] : !aWhole[gaWriter[n] - 1])
                aWhole[i] = 0;
        });
    gaClean.assign(pPixels, pPixels + nSize);
    for (int i = nPlaced - 1; i >= 0; --i)
    {
        const Placed& p = gaPlaced[i];
        // the letter's color: of its shades the bright ones count most, or the dark ones of a dark letter (a button's)
        double aSum[4] = {};
        long long nLighter = 0;
        Each(i, [&](size_t, size_t k) { nLighter += Light(pColors[gaWrote[k]]) - Light(pColors[gaUnder[k]]); });
        Each(i, [&](size_t n, size_t k)
        {
            if (aWhole[i])
                gaClean[n] = gaUnder[k];
            gaWriter[n] = 0;
            const std::uint32_t c = pColors[gaWrote[k]];
            const double f = std::pow(nLighter < 0 ? 2560 - Light(c) : Light(c), 3);
            aSum[0] += f;
            aSum[1] += f * (c >> 16 & 255);
            aSum[2] += f * (c >> 8 & 255);
            aSum[3] += f * (c & 255);
        });
        if (aWhole[i])
        {
            std::uint32_t nColor = 0;
            for (int j = 1; j < 4 && aSum[0] > 0; ++j)
                nColor = nColor << 8 | static_cast<std::uint32_t>(aSum[j] / aSum[0]);
            gaLetters.push_back({ p.pShape, p.nX, p.nY, nColor });
        }
    }
    std::reverse(gaLetters.begin(), gaLetters.end());
    return gaClean.data();
}

// The letters taken out of the frame, over the picture at pFrame; the frame is nWidth pixels wide.
extern "C" void IBLIS_HdTextDraw(SDL_Renderer* pRenderer, const SDL_FRect* pFrame, int nWidth, const std::uint32_t* pColors)
{
    if (gaLetters.empty())
        return;
    Own(pRenderer);
    const float fScale = pFrame->w / nWidth;
    for (const Letter& t : gaLetters)
    {
        const Spot* p = SpotOf(*t.pShape, fScale, pColors);
        if (!p)
            continue;
        const SDL_FRect tTo = { std::floor(pFrame->x + t.nX * fScale + 0.5f) + p->nX, std::floor(pFrame->y + t.nY * fScale + 0.5f) + p->nY, p->tRect.w, p->tRect.h };
        SDL_SetTextureColorMod(gpAtlas, t.nColor >> 16 & 255, t.nColor >> 8 & 255, t.nColor & 255);
        SDL_RenderTexture(pRenderer, gpAtlas, &p->tRect, &tTo);
    }
}

// The cursor, with an item it holds: a part of the frame at (nX, nY), 0 where there is none of it. False when it isn't
// drawn here.
extern "C" int IBLIS_HdCursorDraw(SDL_Renderer* pRenderer, const SDL_FRect* pFrame, int nFrameWidth, const std::uint32_t* pPixels, int nX, int nY, int nWidth, int nHeight)
{
    const float fScale = pFrame->w / nFrameWidth;
    const int kSize = 1024;
    if (fScale <= 1.01f || !IBLIS_FxHdCursor() || nWidth * fScale + 8 > kSize || nHeight * fScale + 8 > kSize)
        return 0;
    Own(pRenderer);
    if (!gpCursorTexture && !(gpCursorTexture = Picture(pRenderer, kSize, kSize)))
        return 0;
    static std::vector<std::uint32_t> saOut;
    int nOutWidth, nOutHeight;
    Enlarge(pPixels, nWidth, nHeight, fScale, &saOut, &nOutWidth, &nOutHeight);
    const SDL_Rect tRect = { 0, 0, nOutWidth, nOutHeight };
    SDL_UpdateTexture(gpCursorTexture, &tRect, saOut.data(), nOutWidth * 4);
    const SDL_FRect tFrom = { 0, 0, float(nOutWidth), float(nOutHeight) };
    const SDL_FRect tTo = { std::floor(pFrame->x + nX * fScale + 0.5f) - kBorder, std::floor(pFrame->y + nY * fScale + 0.5f) - kBorder, tFrom.w, tFrom.h };
    SDL_RenderTexture(pRenderer, gpCursorTexture, &tFrom, &tTo);
    return 1;
}

extern "C" void IBLIS_HdTextClose()
{
    gpOwner = nullptr;
}
