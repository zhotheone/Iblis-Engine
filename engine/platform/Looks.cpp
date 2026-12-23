// Looks: color profiles for the whole game, with a glow and darker corners (docs/ENGINE_SETTINGS.md, "Looks";
// engine/patches/0445). Every color the game shows comes from a palette of 256, so a look is worked out on the
// palette, not on each pixel: it costs nothing a frame and gives the same picture under every renderer. The glow
// (bloom) and the corners (vignette) are drawn over the scene by SDL's renderer.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" float IBLIS_FxBloom();      // the player's own, on the Ctrl+O screen (Effects.cpp)
extern "C" float IBLIS_FxVignette();

namespace
{
struct Look
{
    std::string sName;
    float fBrightness = 1, fContrast = 1, fSaturation = 1, fGamma = 1;   // gamma above 1 lightens the dark parts
    float aShadows[3] = { 1, 1, 1 }, aHighlights[3] = { 1, 1, 1 };       // red, green, blue of the dark and the light parts
    float fBloom = 0, fVignette = 0;                                     // 0 to 1
    std::vector<std::uint8_t> aTable;                                    // a lookup table's picture (LUT): red, green, blue
    int nTable = 0;                                                      // its size: this many squares of this size, side by side
};

std::vector<Look> gaLooks;
int gnLook;

SDL_Renderer* gpTargetsOf;
SDL_Texture* gpGlow[3];   // the scene at a quarter of the screen, its bright parts, and those blurred at a sixteenth
SDL_Texture* gpVignette;
int gnGlowWidth, gnGlowHeight;

float Clamp(float f, float fLow, float fHigh)
{
    return f < fLow ? fLow : f > fHigh ? fHigh : f;
}

// One line of a looks list: "Name: word numbers, ...", a word left out keeping its neutral value. False when it isn't one.
bool ReadLook(const std::string& sLine, Look* pLook)
{
    const size_t nColon = sLine.find(':');
    if (sLine[0] == '#' || nColon == std::string::npos || nColon == 0)
        return false;
    *pLook = Look();
    for (size_t i = 0; i < nColon && pLook->sName.size() < 24; ++i)
        if (static_cast<unsigned char>(sLine[i]) >= ' ' && static_cast<unsigned char>(sLine[i]) < 0x7F)
            pLook->sName += sLine[i];
    const char* p = sLine.c_str() + nColon + 1;
    while (*p)
    {
        while (*p && !std::isalpha(static_cast<unsigned char>(*p)))
            ++p;
        std::string sWord;
        while (std::isalpha(static_cast<unsigned char>(*p)))
            sWord += static_cast<char>(std::tolower(static_cast<unsigned char>(*p++)));
        float a[3] = {};
        int n = 0;
        for (char* pEnd; n < 3; ++n, p = pEnd)
        {
            a[n] = std::strtof(p, &pEnd);
            if (pEnd == p)
                break;
            if (!std::isfinite(a[n]))
                a[n] = 1;
        }
        if (!n)
            continue;
        if (sWord == "brightness") pLook->fBrightness = Clamp(a[0], 0.2f, 4);
        else if (sWord == "contrast") pLook->fContrast = Clamp(a[0], 0.2f, 4);
        else if (sWord == "saturation") pLook->fSaturation = Clamp(a[0], 0, 4);
        else if (sWord == "gamma") pLook->fGamma = Clamp(a[0], 0.2f, 4);
        else if (sWord == "bloom") pLook->fBloom = Clamp(a[0], 0, 1);
        else if (sWord == "vignette") pLook->fVignette = Clamp(a[0], 0, 1);
        else if (n == 3 && (sWord == "shadows" || sWord == "highlights"))
            for (int i = 0; i < 3; ++i)
                (sWord == "shadows" ? pLook->aShadows : pLook->aHighlights)[i] = Clamp(a[i], 0, 4);
    }
    return !pLook->sName.empty();
}

// The engine's own, in the same words a player's Looks.txt uses.
const char* const gaBuiltIn[] = {
    "Vivid: saturation 1.35, contrast 1.1, brightness 1.08",
    "Bright: gamma 1.3, brightness 1.1, saturation 1.05",
    "Warm: shadows 1.05 0.98 0.9, highlights 1.12 1.02 0.86, saturation 1.05",
    "Cold: shadows 0.86 0.98 1.18, highlights 0.92 1 1.12, saturation 0.9",
    "Gothic: saturation 0.6, contrast 1.2, brightness 1.1, shadows 0.9 0.95 1.1, vignette 0.45",
    "Cinematic: shadows 0.8 1 1.18, highlights 1.14 1.02 0.86, contrast 1.12, bloom 0.25, vignette 0.35",
    "Glow: bloom 0.6, brightness 1.05, saturation 1.1",
    "Dream: bloom 0.8, gamma 1.15, saturation 0.9, highlights 1.05 1 1.05",
    "Hellfire: shadows 1.2 0.85 0.8, highlights 1.18 0.98 0.8, contrast 1.12, saturation 1.1, bloom 0.3",
    "Emerald: shadows 0.85 1.12 0.95, highlights 0.95 1.08 0.95",
    "Desert: shadows 1.1 1 0.8, highlights 1.12 1.04 0.8, saturation 0.85, gamma 1.1",
    "Faded: saturation 0.55, contrast 0.88, gamma 1.12",
    "Sepia: saturation 0, shadows 1.12 0.95 0.75, highlights 1.15 1 0.78",
    "Noir: saturation 0, contrast 1.35, brightness 1.1, vignette 0.5",
};

// Looks.txt: the player's own, one a line
void ReadLines(const std::string& sPath)
{
    Look tLook;
    const HANDLE hFile = CreateFileA((sPath + "Looks.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return;
    std::string sText(65536, '\0');
    DWORD nRead = 0;
    if (!ReadFile(hFile, &sText[0], static_cast<DWORD>(sText.size()), &nRead, nullptr))
        nRead = 0;
    CloseHandle(hFile);
    sText.resize(nRead);
    for (size_t nAt = 0; nAt < sText.size() && gaLooks.size() < 100; )
    {
        size_t nEnd = sText.find_first_of("\r\n", nAt);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        if (nEnd > nAt && ReadLook(sText.substr(nAt, nEnd - nAt), &tLook))
            gaLooks.push_back(tLook);
        nAt = nEnd + 1;
    }
}

// The lookup tables ReShade and D2GL use, as looks: Looks\\NAME.png beside the game, N squares of N x N side by side
// (1024 x 32, 256 x 16), red to the right, green down, blue from square to square.
void ReadTables(const std::string& sFolder)
{
    WIN32_FIND_DATAA tFind;
    const HANDLE hFind = FindFirstFileA((sFolder + "*.png").c_str(), &tFind);
    if (hFind == INVALID_HANDLE_VALUE)
        return;
    std::vector<std::string> aNames;
    do
        aNames.push_back(tFind.cFileName);
    while (FindNextFileA(hFind, &tFind));
    FindClose(hFind);
    std::sort(aNames.begin(), aNames.end());
    for (const std::string& sName : aNames)
    {
        const HANDLE hFile = CreateFileA((sFolder + sName).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hFile == INVALID_HANDLE_VALUE)
            continue;
        const DWORD nSize = GetFileSize(hFile, nullptr);
        std::vector<char> aData(nSize < (16u << 20) ? nSize : 0);
        DWORD nRead = 0;
        const bool bRead = !aData.empty() && ReadFile(hFile, aData.data(), nSize, &nRead, nullptr) && nRead == nSize;
        CloseHandle(hFile);
        SDL_Surface* pFile = bRead ? SDL_LoadPNG_IO(SDL_IOFromConstMem(aData.data(), aData.size()), true) : nullptr;
        SDL_Surface* p = pFile ? SDL_ConvertSurface(pFile, SDL_PIXELFORMAT_RGB24) : nullptr;
        SDL_DestroySurface(pFile);
        if (p && p->h >= 2 && p->h <= 128 && p->w == p->h * p->h && gaLooks.size() < 200)
        {
            Look tLook;
            tLook.sName = sName.substr(0, std::min<size_t>(sName.size() - 4, 24));
            tLook.nTable = p->h;
            for (int y = 0; y < p->h; ++y)
            {
                const std::uint8_t* pRow = static_cast<const std::uint8_t*>(p->pixels) + y * p->pitch;
                tLook.aTable.insert(tLook.aTable.end(), pRow, pRow + 3 * p->w);
            }
            gaLooks.push_back(tLook);
        }
        SDL_DestroySurface(p);
    }
}

std::uint32_t FromTable(const Look& tLook, std::uint32_t nColor)
{
    const int n = tLook.nTable;
    float aAt[3];
    int aLow[3];
    for (int k = 0; k < 3; ++k)
    {
        aAt[k] = float(nColor >> (16 - 8 * k) & 255) * (n - 1) / 255;
        aLow[k] = std::min(static_cast<int>(aAt[k]), n - 2);
        aAt[k] -= aLow[k];
    }
    float a[3] = {};
    for (int i = 0; i < 8; ++i)
    {
        const int r = aLow[0] + (i & 1), g = aLow[1] + (i >> 1 & 1), b = aLow[2] + (i >> 2);
        const float f = (i & 1 ? aAt[0] : 1 - aAt[0]) * (i & 2 ? aAt[1] : 1 - aAt[1]) * (i & 4 ? aAt[2] : 1 - aAt[2]);
        for (int k = 0; k < 3; ++k)
            a[k] += f * tLook.aTable[3 * (g * n * n + b * n + r) + k];
    }
    std::uint32_t c = nColor >> 24;
    for (const float f : a)
        c = c << 8 | static_cast<std::uint32_t>(f + 0.5f);
    return c;
}

const std::vector<Look>& Looks()
{
    if (!gaLooks.empty())
        return gaLooks;
    gaLooks.emplace_back();
    gaLooks[0].sName = "Off";
    Look tLook;
    for (const char* szLine : gaBuiltIn)
        if (ReadLook(szLine, &tLook))
            gaLooks.push_back(tLook);
    char szPath[MAX_PATH];
    const DWORD nLength = GetModuleFileNameA(nullptr, szPath, MAX_PATH);
    std::string sPath(szPath, nLength < MAX_PATH ? nLength : 0);
    sPath.resize(sPath.find_last_of("\\/") + 1);   // npos + 1 is 0
    ReadLines(sPath);
    ReadTables(sPath + "Looks\\");   // after the lines: a table added doesn't move them
    return gaLooks;
}

SDL_Texture* Target(int nWidth, int nHeight)
{
    SDL_Texture* p = SDL_CreateTexture(gpTargetsOf, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, nWidth, nHeight);
    if (p)
        SDL_SetTextureScaleMode(p, SDL_SCALEMODE_LINEAR);
    return p;
}

void DrawBloom(SDL_Renderer* pRenderer, SDL_Texture* pScene, const SDL_FRect& tRect, float fStrength)
{
    const int nWidth = static_cast<int>(tRect.w) / 4, nHeight = static_cast<int>(tRect.h) / 4;
    if (nWidth < 16 || nHeight < 16)
        return;
    if (nWidth != gnGlowWidth || nHeight != gnGlowHeight)
    {
        for (SDL_Texture*& p : gpGlow)
        {
            if (p)
                SDL_DestroyTexture(p);
            p = nullptr;
        }
        gnGlowWidth = nWidth;
        gnGlowHeight = nHeight;
        gpGlow[0] = Target(nWidth, nHeight);
        gpGlow[1] = Target(nWidth, nHeight);
        gpGlow[2] = Target(nWidth / 4, nHeight / 4);
    }
    if (!gpGlow[0] || !gpGlow[1] || !gpGlow[2])
        return;   // no render targets: the look's colors alone

    SDL_Texture* pTarget = SDL_GetRenderTarget(pRenderer);   // the effects' (Effects.cpp), or none for the window
    SDL_ScaleMode nMode = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(pScene, &nMode);
    SDL_SetTextureScaleMode(pScene, SDL_SCALEMODE_LINEAR);
    SDL_SetRenderTarget(pRenderer, gpGlow[0]);
    SDL_RenderTexture(pRenderer, pScene, nullptr, nullptr);
    SDL_SetTextureScaleMode(pScene, nMode);
    // the scene times itself: what is bright stays, what is dim goes
    SDL_SetRenderTarget(pRenderer, gpGlow[1]);
    SDL_SetTextureBlendMode(gpGlow[0], SDL_BLENDMODE_NONE);
    SDL_RenderTexture(pRenderer, gpGlow[0], nullptr, nullptr);
    SDL_SetTextureBlendMode(gpGlow[0], SDL_BLENDMODE_MOD);
    SDL_RenderTexture(pRenderer, gpGlow[0], nullptr, nullptr);
    // blurred: four copies a little apart, at a sixteenth, drawn back up smoothly
    SDL_SetRenderTarget(pRenderer, gpGlow[2]);
    SDL_SetRenderDrawColor(pRenderer, 0, 0, 0, 255);
    SDL_RenderClear(pRenderer);
    SDL_SetTextureBlendMode(gpGlow[1], SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(gpGlow[1], 0.25f, 0.25f, 0.25f);
    const float fSmallWidth = static_cast<float>(nWidth / 4), fSmallHeight = static_cast<float>(nHeight / 4);
    for (int i = 0; i < 4; ++i)
    {
        const SDL_FRect tCopy = { i & 1 ? 0.75f : -0.75f, i & 2 ? 0.75f : -0.75f, fSmallWidth, fSmallHeight };
        SDL_RenderTexture(pRenderer, gpGlow[1], nullptr, &tCopy);
    }
    SDL_SetRenderTarget(pRenderer, pTarget);
    SDL_SetTextureBlendMode(gpGlow[2], SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(gpGlow[2], fStrength, fStrength, fStrength);
    SDL_RenderTexture(pRenderer, gpGlow[2], nullptr, &tRect);
}

void DrawVignette(SDL_Renderer* pRenderer, const SDL_FRect& tRect, float fStrength)
{
    if (!gpVignette)
    {
        std::uint32_t a[64 * 64];
        for (int i = 0; i < 64 * 64; ++i)
        {
            const float x = (i % 64 - 31.5f) / 31.5f, y = (i / 64 - 31.5f) / 31.5f;
            const float f = Clamp((std::sqrt(x * x + y * y) - 0.55f) / 0.86f, 0, 1);   // 1 in the corners
            a[i] = static_cast<std::uint32_t>(255 * f * f * (3 - 2 * f)) << 24;
        }
        gpVignette = SDL_CreateTexture(pRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 64, 64);
        if (!gpVignette)
            return;
        SDL_UpdateTexture(gpVignette, nullptr, a, 64 * 4);
        SDL_SetTextureScaleMode(gpVignette, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(gpVignette, SDL_BLENDMODE_BLEND);
    }
    SDL_SetTextureAlphaModFloat(gpVignette, fStrength);
    SDL_RenderTexture(pRenderer, gpVignette, nullptr, &tRect);
}
}

extern "C" int IBLIS_LookCount()
{
    return static_cast<int>(Looks().size());
}

extern "C" const char* IBLIS_LookName(int nLook)
{
    return nLook >= 0 && nLook < IBLIS_LookCount() ? Looks()[nLook].sName.c_str() : "";
}

extern "C" void IBLIS_LookSet(int nLook)
{
    gnLook = nLook >= 0 && nLook < IBLIS_LookCount() ? nLook : 0;
}

// The look on nCount colors, 0xAARRGGBB; black stays black and the look that is off changes nothing.
extern "C" void IBLIS_LookColors(std::uint32_t* pColors, int nCount)
{
    if (!gnLook)
        return;
    const Look& tLook = Looks()[gnLook];
    for (int i = 0; i < nCount; ++i)
    {
        if (tLook.nTable)
        {
            pColors[i] = FromTable(tLook, pColors[i]);
            continue;
        }
        float a[3] = { float(pColors[i] >> 16 & 255) / 255, float(pColors[i] >> 8 & 255) / 255, float(pColors[i] & 255) / 255 };
        const float fLight = 0.3f * a[0] + 0.4f * a[1] + 0.3f * a[2];   // blue counts more than to the eye: the mana orb stays readable in grey
        std::uint32_t c = pColors[i] >> 24;
        for (int k = 0; k < 3; ++k)
        {
            float f = Clamp(fLight + (a[k] - fLight) * tLook.fSaturation, 0, 1);
            f *= tLook.aShadows[k] + (tLook.aHighlights[k] - tLook.aShadows[k]) * fLight;
            f = std::pow(f, 1 / tLook.fGamma) * tLook.fBrightness;
            f *= std::pow(Clamp(f, 0.001f, 1) / 0.17f, tLook.fContrast - 1);   // about the game's own middle, which is dark
            c = c << 8 | static_cast<std::uint32_t>(Clamp(f, 0, 1) * 255 + 0.5f);
        }
        pColors[i] = c;
    }
}

// The look's glow and corners, over the scene just drawn at tRect.
extern "C" void IBLIS_LookDraw(SDL_Renderer* pRenderer, SDL_Texture* pScene, const SDL_FRect* pRect)
{
    const Look& tLook = Looks()[gnLook];
    const float fBloom = std::fmax(tLook.fBloom, IBLIS_FxBloom()), fVignette = std::fmax(tLook.fVignette, IBLIS_FxVignette());
    if (!pScene || (fBloom <= 0 && fVignette <= 0))
        return;
    if (gpTargetsOf != pRenderer)
    {
        gpTargetsOf = pRenderer;
        gpGlow[0] = gpGlow[1] = gpGlow[2] = gpVignette = nullptr;
        gnGlowWidth = gnGlowHeight = 0;
    }
    if (fBloom > 0)
        DrawBloom(pRenderer, pScene, *pRect, fBloom);
    if (fVignette > 0)
        DrawVignette(pRenderer, *pRect, fVignette);
}

// The renderer is going, and its textures with it.
extern "C" void IBLIS_LookClose()
{
    gpTargetsOf = nullptr;
}
