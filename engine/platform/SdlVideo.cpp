// Iblis Engine: the SDL 3 video presenter (docs/ENGINE_SDL.md).
//
// The game still draws with its GDI renderer's software routines into its 8-bit frame (gdiCore.cpp). With -sdl,
// the renderer hands each finished frame here instead of to GDI's StretchBlt: the frame goes through the palette
// into an SDL texture and onto the game's own window, drawn by the GPU. The window is the one D2Gfx creates;
// SDL wraps it, and the game's message loop and input are unchanged. When the window isn't the frame's size
// (fullscreen, where the window covers the desktop and the menus' frame is 800x600), the frame is scaled to fit with
// its shape kept, and the mouse positions the window receives are moved into the frame's coordinates before the
// game sees them.
//
// Modern code with its own compiler options; the game's 2005 options and the link lists don't apply to it.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstring>
#include <cctype>
#include <vector>

extern "C" const char* IBLIS_CommandLine();
extern "C" void IBLIS_TouchRender(SDL_Renderer* pRenderer);
extern "C" int IBLIS_TouchHidesCursor();
// The look chosen in Video Options (Looks.cpp)
extern "C" void IBLIS_LookColors(std::uint32_t* pColors, int nCount);
extern "C" void IBLIS_LookDraw(SDL_Renderer* pRenderer, SDL_Texture* pScene, const SDL_FRect* pRect);
extern "C" void IBLIS_LookClose();
// The Ctrl+O screen's effects (Effects.cpp) and the text and cursor at the screen's resolution (HdText.cpp)
extern "C" int IBLIS_FxUpscale(SDL_Renderer* pRenderer, SDL_Texture* pScene, const SDL_FRect* pRect);
extern "C" void IBLIS_FxBegin(SDL_Renderer* pRenderer);
extern "C" void IBLIS_FxEnd(SDL_Renderer* pRenderer);
extern "C" void IBLIS_FxClose();
extern "C" const unsigned char* IBLIS_HdTextTake(const unsigned char* pPixels, int nWidth, int nHeight, const std::uint32_t* pColors, float fScale);
extern "C" void IBLIS_HdTextDraw(SDL_Renderer* pRenderer, const SDL_FRect* pFrame, int nWidth, const std::uint32_t* pColors);
extern "C" int IBLIS_HdCursorDraw(SDL_Renderer* pRenderer, const SDL_FRect* pFrame, int nFrameWidth, const std::uint32_t* pPixels, int nX, int nY, int nWidth, int nHeight);
extern "C" void IBLIS_HdTextClose();
// The frame profiler (Profiler.cpp)
extern "C" int IBLIS_PerfEnter(int nSection);
extern "C" void IBLIS_PerfPresented();
extern "C" void IBLIS_PerfDraw(SDL_Renderer* pRenderer);

namespace
{
SDL_Window* gpWindow;
SDL_Renderer* gpRenderer;
SDL_Texture* gpTexture;
int gnTextureWidth;
int gnTextureHeight;
HWND ghWindow;
WNDPROC gpfnNextProc;
SDL_FRect gtFrameRect;   // where the frame is in the window, in window pixels

// Whether the command line has the token -NAME or /NAME on its own (no value after it), case ignored.
bool HasArgument(const char* szName)
{
    const size_t nLength = std::strlen(szName);
    const char* p = IBLIS_CommandLine();   // the command line and the settings file's flags (Settings.cpp)
    if (!p)
        return false;
    while (*p)
    {
        while (*p == ' ' || *p == '\t')
            ++p;
        const char* pStart = p;
        while (*p && *p != ' ' && *p != '\t')
            ++p;
        if ((*pStart == '-' || *pStart == '/') && static_cast<size_t>(p - pStart - 1) == nLength)
        {
            bool bSame = true;
            for (size_t i = 0; i < nLength; ++i)
            {
                if (std::tolower(static_cast<unsigned char>(pStart[1 + i])) != szName[i])
                {
                    bSame = false;
                    break;
                }
            }
            if (bSame)
                return true;
        }
    }
    return false;
}

// Window pixels to frame pixels, clamped to the frame.
void WindowToFrame(int* pX, int* pY)
{
    if (gtFrameRect.w <= 0 || gtFrameRect.h <= 0)
        return;
    int nX = static_cast<int>((*pX - gtFrameRect.x) * gnTextureWidth / gtFrameRect.w);
    int nY = static_cast<int>((*pY - gtFrameRect.y) * gnTextureHeight / gtFrameRect.h);
    *pX = nX < 0 ? 0 : nX >= gnTextureWidth ? gnTextureWidth - 1 : nX;
    *pY = nY < 0 ? 0 : nY >= gnTextureHeight ? gnTextureHeight - 1 : nY;
}

// In front of SDL's window procedure (which passes every message on to the game's): mouse positions in the frame's
// coordinates, and the window's size left to the game.
LRESULT CALLBACK FrameMouseProc(HWND hWnd, UINT nMessage, WPARAM wParam, LPARAM lParam)
{
    // SDL fixes a window it doesn't see as resizable at its current size, through the window's minimum and maximum
    // track sizes, so D2Gfx couldn't size it for a new resolution. The game sizes its window itself.
    if (nMessage == WM_GETMINMAXINFO)
        return DefWindowProcA(hWnd, nMessage, wParam, lParam);
    if ((nMessage >= WM_MOUSEMOVE && nMessage <= WM_MBUTTONDBLCLK) || (nMessage >= WM_XBUTTONDOWN && nMessage <= WM_XBUTTONDBLCLK))
    {
        int nX = static_cast<short>(LOWORD(lParam));
        int nY = static_cast<short>(HIWORD(lParam));
        WindowToFrame(&nX, &nY);
        lParam = MAKELPARAM(nX, nY);
    }
    return CallWindowProcA(gpfnNextProc, hWnd, nMessage, wParam, lParam);
}

void PlaceFrame(int nWidth, int nHeight)
{
    int nWindowWidth = nWidth, nWindowHeight = nHeight;
    SDL_GetRenderOutputSize(gpRenderer, &nWindowWidth, &nWindowHeight);
    if (nWindowWidth == nWidth && nWindowHeight == nHeight)
    {
        gtFrameRect = { 0, 0, static_cast<float>(nWidth), static_cast<float>(nHeight) };
        SDL_SetTextureScaleMode(gpTexture, SDL_SCALEMODE_NEAREST);
        return;
    }
    // Whole frame, its shape kept, centred; scaled sharply (nearest pixel, edges smoothed).
    SDL_FRect tDst;
    if (static_cast<long long>(nWindowWidth) * nHeight >= static_cast<long long>(nWindowHeight) * nWidth)
    {
        tDst.h = static_cast<float>(nWindowHeight);
        tDst.w = static_cast<float>(nWindowHeight) * nWidth / nHeight;
    }
    else
    {
        tDst.w = static_cast<float>(nWindowWidth);
        tDst.h = static_cast<float>(nWindowWidth) * nHeight / nWidth;
    }
    tDst.x = (nWindowWidth - tDst.w) / 2;
    tDst.y = (nWindowHeight - tDst.h) / 2;
    gtFrameRect = tDst;
    SDL_SetTextureScaleMode(gpTexture, SDL_SCALEMODE_PIXELART);
}

// Keep the uploaded scene between ticks. Only the software cursor changes on intermediate presents.
SDL_Texture* gpScene;
SDL_Texture* gpHud;
SDL_FRect gtSceneRect;
std::uint32_t gaFrameColors[256];   // the last frame's, with the look on them
SDL_Texture* gpCursor;
unsigned char* gpBackground;
const unsigned char* gpCursorFrame;
const unsigned char* gpCursorColors;
int gnCursorOwner;

void ResetScene()
{
    gpScene = gpHud = nullptr;
    gpCursorFrame = gpCursorColors = nullptr;
    gnCursorOwner = 0;
    SDL_free(gpBackground);
    gpBackground = nullptr;
    if (gpCursor)
        SDL_DestroyTexture(gpCursor);
    gpCursor = nullptr;
}

bool MakeTexture(int nWidth, int nHeight)
{
    ResetScene();
    if (gpTexture)
        SDL_DestroyTexture(gpTexture);
    gpTexture = SDL_CreateTexture(gpRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, nWidth, nHeight);
    if (!gpTexture)
        return false;
    gnTextureWidth = nWidth;
    gnTextureHeight = nHeight;
    return true;
}
}

// SDL 3 presents the game: the engine's default renderer (since 2026-12-05; -sdl still names it). -3dfx (Glide), -d3d
// or -opengl picks that 1.14d renderer instead, and -nosdl 1.14d's own choice, even with -sdl in IblisEngine.ini.
extern "C" int IBLIS_SDL_Requested()
{
    static int nRequested = -1;
    if (nRequested < 0)
        nRequested = !HasArgument("nosdl") && !HasArgument("d3d") && !HasArgument("3dfx") && !HasArgument("opengl") ? 1 : 0;
    return nRequested;
}

// -w, -window or -windowed: the game's own windowed switches.
extern "C" int IBLIS_SDL_WindowedRequested()
{
    return HasArgument("w") || HasArgument("window") || HasArgument("windowed");
}

// The desktop's size, for a fullscreen frame drawn at the display's own resolution.
extern "C" int IBLIS_SDL_GetDesktopSize(int* pWidth, int* pHeight)   // the game's 32-bit long (D2_LONG)
{
    if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO))
        return 0;
#ifdef __ANDROID__
    if (gpRenderer)
    {
        int rw = 0, rh = 0;
        if (SDL_GetRenderOutputSize(gpRenderer, &rw, &rh) && rw > 0 && rh > 0)
        {
            if (rw < rh) { int tmp = rw; rw = rh; rh = tmp; }
            *pWidth = rw;
            *pHeight = rh;
            return 1;
        }
    }
#endif
    const SDL_DisplayMode* pMode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    if (!pMode)
        return 0;
    int w = pMode->w;
    int h = pMode->h;
#ifdef __ANDROID__
    if (w < h) { int tmp = w; w = h; h = tmp; }
#endif
    *pWidth = w;
    *pHeight = h;
    return 1;
}

extern "C" int IBLIS_SDL_Open(void* hWnd, int nWidth, int nHeight)
{
    if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO))
        return 0;
#ifdef __linux__
    gpWindow = IblisWin_SdlWindow(static_cast<HWND>(hWnd));   // the Linux build's windows are SDL's (win32/window.cpp)
#else
    SDL_PropertiesID nProps = SDL_CreateProperties();
    SDL_SetPointerProperty(nProps, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, hWnd);
    // SDL can't make a window that isn't its own fit for OpenGL later
    SDL_SetBooleanProperty(nProps, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
    gpWindow = SDL_CreateWindowWithProperties(nProps);
    SDL_DestroyProperties(nProps);
#endif
    if (!gpWindow)
        return 0;
    // OpenGL, which the effects' shaders need (Effects.cpp), unless SDL_RENDER_DRIVER names another; else SDL's choice
    const char* szDriver = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
#ifndef __ANDROID__
    if (!szDriver || !*szDriver)
        gpRenderer = SDL_CreateRenderer(gpWindow, "opengl");
#endif
    if (!gpRenderer)
        gpRenderer = SDL_CreateRenderer(gpWindow, nullptr);
    if (!gpRenderer || !MakeTexture(nWidth, nHeight))
        return 0;
    SDL_SetRenderDrawColor(gpRenderer, 0, 0, 0, 255);
    PlaceFrame(nWidth, nHeight);
    ghWindow = static_cast<HWND>(hWnd);
    gpfnNextProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(ghWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(FrameMouseProc)));
    return 1;
}

extern "C" void IBLIS_SDL_Resize(int nWidth, int nHeight)
{
    if (gpRenderer)
        MakeTexture(nWidth, nHeight);
}

// The palette layer (Source/Include/IblisD1Level.h; docs/MODDING.md, "Diablo I tile layer"): a Diablo I level's
// pillars are drawn into the game's frame, and the layer keeps its own copy of what it wrote there and of each pixel's
// Diablo I colour. Presenting, a pixel that still holds what the layer wrote is shown in the level's palette (its
// cycling ranges turned one step per 50 ms, Diablo I's tick), every other pixel in the game's. A lit pillar's pixel is
// written as its lit colour's nearest in Diablo II's palette: a sprite or panel drawn over it that happens to write
// the same index then shows as near enough the same colour, and a blend over it (a portal's glow) mixes a Diablo II
// colour. Written as Diablo I's index, such pixels showed as specks of the level's colours (the owner, 2026-12-09).
namespace
{
struct D1Layer
{
    bool bFrame = false;
    int nWidth = 0, nHeight = 0;
    std::vector<unsigned char> aCopy, aMask;
    std::vector<unsigned char> aD1;              // a pixel's Diablo I colour index (unlit where aMask is 2)
    std::vector<unsigned char> aLevel;           // a pixel's light, 0 (full) to 15, when drawn by IBLIS_D1BlitLit (0137)
    const unsigned char* pLight = nullptr;       // the level's 16 x 256 light tables, for those pixels
    unsigned char aRgb[768];
    int aCycle[4][2];
    int nCycles = 0;
    const unsigned char* pToD2 = nullptr;   // each of the level's colours' nearest in Diablo II's palette (0098)
};
D1Layer gtD1;
}

extern "C" int IBLIS_D1PaletteActive()
{
    return IBLIS_SDL_Requested() && !HasArgument("hudlayer");
}

// engine/patches/0303: with SDL presenting, the software renderer blends the light across every lit floor and wall
// block, as Glide and Direct3D do; -steplight keeps 1.14d's GDI and DirectDraw light, which steps at the blocks' edges
extern "C" int IBLIS_SmoothLight()
{
    return IBLIS_SDL_Requested() && !HasArgument("steplight");
}

// engine/patches/0670: -titlescreen keeps 1.14d's title screen, which waits for a click before the main menu
extern "C" int IBLIS_TitleScreen()
{
    return HasArgument("titlescreen");
}

extern "C" void IBLIS_D1Begin(int nWidth, int nHeight, const unsigned char* pRgb, const int (*pCycle)[2], int nCycles)
{
    if (nWidth <= 0 || nHeight <= 0 || !pRgb)
        return;
    const size_t nSize = static_cast<size_t>(nWidth) * nHeight;
    if (gtD1.aMask.size() != nSize)
    {
        gtD1.aMask.assign(nSize, 0);
        gtD1.aCopy.assign(nSize, 0);
        gtD1.aLevel.assign(nSize, 0);
        gtD1.aD1.assign(nSize, 0);
    }
    else
        std::memset(gtD1.aMask.data(), 0, nSize);
    gtD1.nWidth = nWidth;
    gtD1.nHeight = nHeight;
    std::memcpy(gtD1.aRgb, pRgb, 768);
    gtD1.nCycles = nCycles < 0 ? 0 : (nCycles > 4 ? 4 : nCycles);
    for (int i = 0; i < gtD1.nCycles; ++i)
    {
        gtD1.aCycle[i][0] = pCycle[i][0];
        gtD1.aCycle[i][1] = pCycle[i][1];
    }
    gtD1.bFrame = true;
}

extern "C" void IBLIS_D1ToD2(const unsigned char* pToD2)
{
    gtD1.pToD2 = pToD2;
}

// The level's light tables (16 x 256, Diablo I's light 0 full to 15 black), for IBLIS_D1BlitLit's pixels (0137)
extern "C" void IBLIS_D1Light(const unsigned char* pLight)
{
    gtD1.pLight = pLight;
}

// A pixel's colour index as it shows: through its light where IBLIS_D1BlitLit drew it unlit (mask 2), else as kept
static inline unsigned char D1Lit(size_t n)
{
    return gtD1.aMask[n] == 2 && gtD1.pLight ? gtD1.pLight[256 * gtD1.aLevel[n] + gtD1.aD1[n]] : gtD1.aD1[n];
}

// Before the game blends a see-through box (a ground label's dark box, a hover's) into the frame: the level's pixels
// in it, which the frame holds in Diablo I's colour indexes, become their nearest Diablo II colour and leave the layer,
// so the blend (Diablo II's tables, made for its own palette) darkens the right colour instead of a stranger's
// (engine/patches/0098; D2Gdi's GDI_DrawBox)
extern "C" void IBLIS_D1Flatten(unsigned char* pPixels, int nWidth, int nLeft, int nTop, int nRight, int nBottom)
{
    if (!gtD1.bFrame || !gtD1.pToD2 || !pPixels || nWidth != gtD1.nWidth)
        return;
    if (nLeft < 0) nLeft = 0;
    if (nTop < 0) nTop = 0;
    if (nRight > gtD1.nWidth) nRight = gtD1.nWidth;
    if (nBottom > gtD1.nHeight) nBottom = gtD1.nHeight;
    for (int y = nTop; y < nBottom; ++y)
        for (int x = nLeft; x < nRight; ++x)
        {
            const size_t n = static_cast<size_t>(y) * gtD1.nWidth + x;
            if (gtD1.aMask[n] && gtD1.aCopy[n] == pPixels[n])
            {
                pPixels[n] = gtD1.pToD2[D1Lit(n)];
                gtD1.aMask[n] = 0;
            }
        }
}

// One frame of a DC6 (pDc6: the file) drawn as the game draws it: its bottom row at nY + offset y, its left column at
// nX + offset x, rows stored bottom first; each pixel through pTable, clipped to the rectangle.
extern "C" void IBLIS_D1Blit(const unsigned char* pDc6, int nFrame, int nX, int nY, const unsigned char* pTable, int nLeft, int nTop, int nRight, int nBottom)
{
    if (!gtD1.bFrame || !pDc6)
        return;
    int aHead[6];
    std::memcpy(aHead, pDc6, sizeof(aHead));
    if (nFrame < 0 || nFrame >= aHead[4] * aHead[5])
        return;
    unsigned int nOffset;
    std::memcpy(&nOffset, pDc6 + 24 + 4 * nFrame, 4);
    int aFrame[8];
    std::memcpy(aFrame, pDc6 + nOffset, sizeof(aFrame));
    const int nW = aFrame[1], nH = aFrame[2], nLength = aFrame[7];
    const unsigned char* p = pDc6 + nOffset + 32;
    const unsigned char* pEnd = p + nLength;
    if (nLeft < 0) nLeft = 0;
    if (nTop < 0) nTop = 0;
    if (nRight > gtD1.nWidth) nRight = gtD1.nWidth;
    if (nBottom > gtD1.nHeight) nBottom = gtD1.nHeight;
    const int x0 = nX + aFrame[3];
    int y = nY + aFrame[4];
    int x = x0;
    (void)nW;
    (void)nH;
    while (p < pEnd)
    {
        const unsigned char b = *p++;
        if (b == 0x80)
        {
            --y;
            x = x0;
        }
        else if (b & 0x80)
            x += b & 0x7F;
        else
        {
            for (int i = 0; i < b && p < pEnd; ++i, ++x)
            {
                const unsigned char c = *p++;
                if (x >= nLeft && x < nRight && y >= nTop && y < nBottom)
                {
                    const size_t n = static_cast<size_t>(y) * gtD1.nWidth + x;
                    gtD1.aCopy[n] = gtD1.aD1[n] = pTable ? pTable[c] : c;
                    gtD1.aMask[n] = 1;
                }
            }
        }
    }
}

// A square's piece drawn as IBLIS_D1Blit draws one, but kept unlit, each pixel with its own light (engine/patches/0137):
// the light of the square's four corners (aIntensity: Diablo II's light grid there, 255 full, top, right, bottom and left
// corner), blended by where the pixel lies over the square's diamond (whose top corner is at nTopX, nTopY; a pillar's
// pixels above it take its far edge's), and made Diablo I's 16 levels. So the light changes across a square, as Diablo
// II's own floors are lit, instead of in steps at the squares' edges. The frame holds the unlit index; presenting, a
// pixel that still holds it is shown through its light in the level's palette.
// Diablo I's masks for a see-through wall (render.cpp): each 32 x 32 block's rows top first, a row's leftmost pixel its
// top bit, 1 drawn. A wall's blocks above the floor take WallMask, a checkerboard; the bottom block's halves, where the
// wall stands on the floor, LeftMask and RightMask when the piece's SOL says it is an arch's (its bits 0x70 1 or 3 the
// left, 2 or 3 the right): solid below the floor diamond's edge, checkered above it.
static const std::uint32_t kD1WallMask[32] = {
    0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555,
    0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555,
    0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555,
    0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555, 0xAAAAAAAA, 0x55555555 };
static const std::uint32_t kD1LeftMask[32] = {
    0xAAAAAAAB, 0x5555555F, 0xAAAAAABF, 0x555555FF, 0xAAAAABFF, 0x55555FFF, 0xAAAABFFF, 0x5555FFFF,
    0xAAABFFFF, 0x555FFFFF, 0xAABFFFFF, 0x55FFFFFF, 0xABFFFFFF, 0x5FFFFFFF, 0xBFFFFFFF, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };
static const std::uint32_t kD1RightMask[32] = {
    0xEAAAAAAA, 0xF5555555, 0xFEAAAAAA, 0xFF555555, 0xFFEAAAAA, 0xFFF55555, 0xFFFEAAAA, 0xFFFF5555,
    0xFFFFEAAA, 0xFFFFF555, 0xFFFFFEAA, 0xFFFFFF55, 0xFFFFFFEA, 0xFFFFFFF5, 0xFFFFFFFE, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };

// pFrame: for a see-through piece (engine/patches/0173), the game's frame (rows gtD1.nWidth apart) to write its pixels
// into, through pMaskLeft and pMaskRight (the square's left and right halves' masks, aligned to its blocks, null drawn
// whole); null to draw them all (the caller drew it into the frame).
static void D1BlitLit(const unsigned char* pDc6, int nFrame, int nX, int nY, int nTopX, int nTopY, const int* aIntensity,
                      int nLeft, int nTop, int nRight, int nBottom, unsigned char* pFrame = nullptr,
                      const std::uint32_t* pMaskLeft = nullptr, const std::uint32_t* pMaskRight = nullptr)
{
    if (!gtD1.bFrame || !pDc6 || !aIntensity)
        return;
    int aHead[6];
    std::memcpy(aHead, pDc6, sizeof(aHead));
    if (nFrame < 0 || nFrame >= aHead[4] * aHead[5])
        return;
    unsigned int nOffset;
    std::memcpy(&nOffset, pDc6 + 24 + 4 * nFrame, 4);
    int aFrame[8];
    std::memcpy(aFrame, pDc6 + nOffset, sizeof(aFrame));
    const int nLength = aFrame[7];
    const unsigned char* p = pDc6 + nOffset + 32;
    const unsigned char* pEnd = p + nLength;
    if (nLeft < 0) nLeft = 0;
    if (nTop < 0) nTop = 0;
    if (nRight > gtD1.nWidth) nRight = gtD1.nWidth;
    if (nBottom > gtD1.nHeight) nBottom = gtD1.nHeight;
    const int x0 = nX + aFrame[3];
    int y = nY + aFrame[4];
    int x = x0;
    while (p < pEnd)
    {
        const unsigned char b = *p++;
        if (b == 0x80)
        {
            --y;
            x = x0;
        }
        else if (b & 0x80)
            x += b & 0x7F;
        else
        {
            for (int i = 0; i < b && p < pEnd; ++i, ++x)
            {
                const unsigned char c = *p++;
                const std::uint32_t* pMask = x < nTopX ? pMaskLeft : pMaskRight;
                if (x >= nLeft && x < nRight && y >= nTop && y < nBottom
                    && (!pMask || ((pMask[(y - nTopY) & 31] >> (31 - ((x - nTopX) & 31))) & 1)))
                {
                    // the pixel over the square: u along its top-right edge, v along its top-left, each 0 to 1
                    const int dx = x - nTopX, dy = y - nTopY;
                    float u = (dx + 2.0f * dy) / 64.0f, v = (2.0f * dy - dx) / 64.0f;
                    u = u < 0 ? 0 : (u > 1 ? 1 : u);
                    v = v < 0 ? 0 : (v > 1 ? 1 : v);
                    const float fLight = (1 - u) * (1 - v) * aIntensity[0] + u * (1 - v) * aIntensity[1] + u * v * aIntensity[2]
                        + (1 - u) * v * aIntensity[3];
                    int nLevel = static_cast<int>((255.0f - fLight) * 15.0f / 255.0f + 0.5f);
                    nLevel = nLevel < 0 ? 0 : (nLevel > 15 ? 15 : nLevel);
                    const size_t n = static_cast<size_t>(y) * gtD1.nWidth + x;
                    gtD1.aD1[n] = c;
                    gtD1.aLevel[n] = static_cast<unsigned char>(nLevel);
                    gtD1.aMask[n] = 2;
                    // into the frame (pFrame), the lit colour's nearest Diablo II colour; else the caller drew the
                    // unlit index there
                    const unsigned char nWritten = pFrame && gtD1.pToD2
                        ? gtD1.pToD2[gtD1.pLight ? gtD1.pLight[256 * nLevel + c] : c] : c;
                    gtD1.aCopy[n] = nWritten;
                    if (pFrame)
                        pFrame[n] = nWritten;
                }
            }
        }
    }
}

extern "C" void IBLIS_D1BlitLit(const unsigned char* pDc6, int nFrame, int nX, int nY, int nTopX, int nTopY, const int* aIntensity,
                                int nLeft, int nTop, int nRight, int nBottom)
{
    D1BlitLit(pDc6, nFrame, nX, nY, nTopX, nTopY, aIntensity, nLeft, nTop, nRight, nBottom);
}

// As IBLIS_D1BlitLit, but written into the game's frame too, each pixel its lit colour's nearest Diablo II colour
// (engine/patches/0307). 0 when the frame isn't the one the layer covers: the caller draws the piece itself then.
extern unsigned char* gpSurfaceBits;
extern int gnRenderWidth, gnRenderHeight;
extern "C" int IBLIS_D1BlitLitFrame(const unsigned char* pDc6, int nFrame, int nX, int nY, int nTopX, int nTopY, const int* aIntensity,
                                    int nLeft, int nTop, int nRight, int nBottom)
{
    if (!gtD1.bFrame || !gtD1.pToD2 || !gpSurfaceBits || gnRenderWidth != gtD1.nWidth || gnRenderHeight != gtD1.nHeight)
        return 0;
    D1BlitLit(pDc6, nFrame, nX, nY, nTopX, nTopY, aIntensity, nLeft, nTop, nRight, nBottom, gpSurfaceBits);
    return 1;
}

// A see-through piece (engine/patches/0173): as IBLIS_D1BlitLit, but through Diablo I's masks, written straight into the
// game's frame too; the pixels a mask leaves out keep what was drawn there before. nArches 0: a pillar above the floor,
// WallMask; else a floor piece, its left half through LeftMask if nArches has 1, its right through RightMask if it has 2.
// 0 when the frame isn't the one the layer covers.
extern "C" int IBLIS_D1BlitLitSeeThrough(const unsigned char* pDc6, int nFrame, int nX, int nY, int nTopX, int nTopY, const int* aIntensity,
                                         int nLeft, int nTop, int nRight, int nBottom, int nArches)
{
    if (!gtD1.bFrame || !gpSurfaceBits || gnRenderWidth != gtD1.nWidth || gnRenderHeight != gtD1.nHeight)
        return 0;
    if (!nArches)
        D1BlitLit(pDc6, nFrame, nX, nY, nTopX, nTopY, aIntensity, nLeft, nTop, nRight, nBottom, gpSurfaceBits, kD1WallMask, kD1WallMask);
    else
        D1BlitLit(pDc6, nFrame, nX, nY, nTopX, nTopY, aIntensity, nLeft, nTop, nRight, nBottom, gpSurfaceBits,
                  (nArches & 1) ? kD1LeftMask : nullptr, (nArches & 2) ? kD1RightMask : nullptr);
    return 1;
}

// The game's colours, and the level's for the pixels its pillars still hold.
static void D1Colours(std::uint32_t* pD1)
{
    unsigned char aRgb[768];
    std::memcpy(aRgb, gtD1.aRgb, 768);
    const unsigned int nStep = static_cast<unsigned int>(SDL_GetTicks() / 50);
    for (int i = 0; i < gtD1.nCycles; ++i)
    {
        const int nFirst = gtD1.aCycle[i][0], nCount = gtD1.aCycle[i][1] - nFirst + 1;
        for (int k = 0; k < nCount; ++k)
            std::memcpy(aRgb + 3 * (nFirst + k), gtD1.aRgb + 3 * (nFirst + (k + nStep) % nCount), 3);
    }
    for (int c = 0; c < 256; ++c)
        pD1[c] = 0xFF000000u | (aRgb[3 * c] << 16) | (aRgb[3 * c + 1] << 8) | aRgb[3 * c + 2];
    IBLIS_LookColors(pD1, 256);
}

// A frame's palette indexes as colours into a locked texture: where the palette layer covers it (IBLIS_D1Begin, the
// same size), the pixels still holding what the layer wrote in the level's colours, all others in the game's.
static void WriteFrame(const unsigned char* pPixels, int nWidth, int nHeight, const std::uint32_t* pColors, void* pBits, int nPitch)
{
    const bool bD1 = gtD1.bFrame && gtD1.nWidth == nWidth && gtD1.nHeight == nHeight;
    gtD1.bFrame = false;
    std::uint32_t aD1[256];
    if (bD1)
        D1Colours(aD1);
    for (int y = 0; y < nHeight; ++y)
    {
        const size_t nRow = static_cast<size_t>(y) * nWidth;
        const unsigned char* pSrc = pPixels + nRow;
        std::uint32_t* pDst = reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(pBits) + static_cast<size_t>(y) * nPitch);
        if (bD1)
        {
            const unsigned char* pMask = gtD1.aMask.data() + nRow;
            const unsigned char* pCopy = gtD1.aCopy.data() + nRow;
            for (int x = 0; x < nWidth; ++x)
                pDst[x] = pMask[x] && pCopy[x] == pSrc[x] ? aD1[D1Lit(nRow + x)] : pColors[pSrc[x]];
            continue;
        }
        for (int x = 0; x < nWidth; ++x)
            pDst[x] = pColors[pSrc[x]];
    }
}

// Called with the cursor-free indexed surface, before the game draws its cursor.
extern "C" void IBLIS_SDL_SaveScene(int owner, const unsigned char* pixels, int w, int h, const unsigned char* colors)
{
    gnCursorOwner = 0;
    gpScene = nullptr;
    if (!owner || !gpRenderer || !pixels || w != gnTextureWidth || h != gnTextureHeight)
        return;
    const size_t size = static_cast<size_t>(w) * h;
    if (!gpBackground)
        gpBackground = static_cast<unsigned char*>(SDL_malloc(size));
    if (!gpCursor)
    {
        gpCursor = SDL_CreateTexture(gpRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (gpCursor)
            SDL_SetTextureBlendMode(gpCursor, SDL_BLENDMODE_BLEND);
    }
    if (!gpBackground || !gpCursor)
        return;
    std::memcpy(gpBackground, pixels, size);
    gpCursorFrame = pixels;
    gpCursorColors = colors;
    gnCursorOwner = owner;
}

extern "C" int IBLIS_SDL_RestoreScene(int owner, unsigned char* pixels)
{
    if (!gpScene || !owner || owner != gnCursorOwner || pixels != gpCursorFrame)
        return 0;
    std::memcpy(pixels, gpBackground, static_cast<size_t>(gnTextureWidth) * gnTextureHeight);
    return 1;
}

// Upload only the rows touched by the cursor (including a held item), with untouched pixels transparent; the rows, or
// false when it touches none.
static bool UploadCursorLayer(int* pTop, int* pEnd)
{
    const int w = gnTextureWidth, h = gnTextureHeight;
    int top = 0, end = h;
    while (top < h && !std::memcmp(gpBackground + top*w, gpCursorFrame + top*w, w))
        ++top;
    if (top == h)
        return false;
    while (!std::memcmp(gpBackground + (end-1)*w, gpCursorFrame + (end-1)*w, w))
        --end;
    SDL_Rect rows = { 0, top, w, end - top };
    void* bits;
    int pitch;
    if (!SDL_LockTexture(gpCursor, &rows, &bits, &pitch))
        return false;
    std::uint32_t colors[256];
    std::memcpy(colors, gpCursorColors, sizeof(colors));
    IBLIS_LookColors(colors, 256);
    for (int y = top; y < end; ++y)
    {
        auto* dst = reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(bits) + (y-top)*pitch);
        for (int x = 0; x < w; ++x)
        {
            const int i = y*w + x;
            dst[x] = gpCursorFrame[i] == gpBackground[i] ? 0 : colors[gpCursorFrame[i]] | 0xFF000000u;
        }
    }
    SDL_UnlockTexture(gpCursor);
    *pTop = top;
    *pEnd = end;
    return true;
}

// The cursor at the screen's resolution, from the pixels it changed (Effects' "HD cursor").
static bool DrawHdCursor()
{
    const int w = gnTextureWidth, h = gnTextureHeight;
    int left = w, top = h, right = 0, bottom = 0;
    for (int y = 0; y < h; ++y)
    {
        const unsigned char* a = gpBackground + y*w;
        const unsigned char* b = gpCursorFrame + y*w;
        if (!std::memcmp(a, b, w))
            continue;
        int first = 0, last = w - 1;
        while (a[first] == b[first])
            ++first;
        while (a[last] == b[last])
            --last;
        left = first < left ? first : left;
        right = last + 1 > right ? last + 1 : right;
        top = y < top ? y : top;
        bottom = y + 1;
    }
    if (left >= right)
        return true;
    std::uint32_t colors[256];
    std::memcpy(colors, gpCursorColors, sizeof(colors));
    IBLIS_LookColors(colors, 256);
    static std::vector<std::uint32_t> pixels;
    pixels.assign(static_cast<size_t>(right - left) * (bottom - top), 0);
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
            if (gpCursorFrame[y*w + x] != gpBackground[y*w + x])
                pixels[(y - top) * (right - left) + x - left] = colors[gpCursorFrame[y*w + x]] | 0xFF000000u;
    return IBLIS_HdCursorDraw(gpRenderer, &gtFrameRect, w, pixels.data(), left, top, right - left, bottom - top) != 0;
}

static void DrawCursorLayer()
{
    const int w = gnTextureWidth, h = gnTextureHeight;
    int top, end;
    if (DrawHdCursor())
        return;
    if (!UploadCursorLayer(&top, &end))
        return;
    const SDL_FRect src = { 0, float(top), float(w), float(end-top) };
    const SDL_FRect dst = { gtFrameRect.x, gtFrameRect.y + gtFrameRect.h*top/h, gtFrameRect.w, gtFrameRect.h*(end-top)/h };
    SDL_SetTextureScaleMode(gpCursor, SDL_SCALEMODE_NEAREST);
    SDL_RenderTexture(gpRenderer, gpCursor, &src, &dst);
}

// The touch interface's screens (TouchUi.cpp): the game's frame, without its cursor, and the item the cursor holds,
// drawn fScale times its size about a point of the screen
extern "C" SDL_Texture* IBLIS_SDL_FrameTexture()
{
    return gpHud ? gpHud : gpScene;
}

extern "C" void IBLIS_SDL_DrawHeldItem(int nX, int nY, float fScreenX, float fScreenY, float fScale)
{
    int top, end;
    if (!gnCursorOwner || !UploadCursorLayer(&top, &end))
        return;
    const SDL_FRect src = { float(nX - 60), float(top), 120, float(end - top) };
    const SDL_FRect dst = { fScreenX - 60 * fScale, fScreenY + (top - nY) * fScale, 120 * fScale, (end - top) * fScale };
    SDL_SetTextureScaleMode(gpCursor, SDL_SCALEMODE_NEAREST);
    SDL_RenderTexture(gpRenderer, gpCursor, &src, &dst);
}

extern "C" void IBLIS_SDL_PresentScene()
{
    const int nPerf = IBLIS_PerfEnter(6);
    SDL_SetRenderDrawColor(gpRenderer, 0, 0, 0, 255);
    SDL_RenderClear(gpRenderer);
    IBLIS_FxBegin(gpRenderer);
    if (!IBLIS_FxUpscale(gpRenderer, gpScene, &gtSceneRect))
        SDL_RenderTexture(gpRenderer, gpScene, nullptr, &gtSceneRect);
    IBLIS_LookDraw(gpRenderer, gpScene, &gtSceneRect);
    if (gpHud)
        SDL_RenderTexture(gpRenderer, gpHud, nullptr, &gtFrameRect);
    IBLIS_FxEnd(gpRenderer);
    IBLIS_HdTextDraw(gpRenderer, &gtFrameRect, gnTextureWidth, gaFrameColors);
    if (gnCursorOwner && !IBLIS_TouchHidesCursor())
        DrawCursorLayer();
    IBLIS_TouchRender(gpRenderer);
    IBLIS_PerfDraw(gpRenderer);
    IBLIS_PerfEnter(7);
    SDL_RenderPresent(gpRenderer);
    IBLIS_PerfEnter(nPerf);
    IBLIS_PerfPresented();
#ifndef __linux__   // the Linux and Android window layer (win32/window.cpp) takes its input from this queue
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
#endif
}

// The frame: nWidth x nHeight palette indexes, rows packed; pColors: 256 entries of blue, green, red, unused
// (Windows' RGBQUAD, which is SDL's XRGB8888 in memory).
extern "C" void IBLIS_SDL_Present(const unsigned char* pPixels, int nWidth, int nHeight, const unsigned char* pColors)
{
    if (!gpRenderer || !pPixels)
        return;
    if ((nWidth != gnTextureWidth || nHeight != gnTextureHeight) && !MakeTexture(nWidth, nHeight))
        return;

    if (gnCursorOwner)
        pPixels = gpBackground;
    std::uint32_t aColors[256];
    std::memcpy(aColors, pColors, sizeof(aColors));
    IBLIS_LookColors(aColors, 256);
    std::memcpy(gaFrameColors, aColors, sizeof(aColors));
    PlaceFrame(nWidth, nHeight);
    pPixels = IBLIS_HdTextTake(pPixels, nWidth, nHeight, aColors, gtFrameRect.w / nWidth);
    void* pBits;
    int nPitch;
    if (!SDL_LockTexture(gpTexture, nullptr, &pBits, &nPitch))
        return;
    WriteFrame(pPixels, nWidth, nHeight, aColors, pBits, nPitch);
    SDL_UnlockTexture(gpTexture);

    gpScene = gpTexture;
    gpHud = nullptr;
    gtSceneRect = gtFrameRect;
    IBLIS_SDL_PresentScene();
}

// -hudlayer (docs/ENGINE_HUD_LAYER.md): the world frame, drawn at its own size, under the HUD frame (the game's own,
// -hud's 600 rows) scaled to the same rectangle. The HUD frame's pixels that still hold the world's scaled-down copy
// (pBase) are see-through; the others are the HUD's. The mouse keeps mapping to the HUD frame.
extern "C" void IBLIS_SDL_PresentLayers(const unsigned char* pWorld, int nWorldWidth, int nWorldHeight,
                                        const unsigned char* pHud, const unsigned char* pBase, int nWidth, int nHeight,
                                        const unsigned char* pColors)
{
    static SDL_Texture* spWorld;
    static int snWorldWidth, snWorldHeight;
    if (!gpRenderer || !pWorld || !pHud || !pBase)
        return;
    if ((nWidth != gnTextureWidth || nHeight != gnTextureHeight) && !MakeTexture(nWidth, nHeight))
        return;
    if (!spWorld || nWorldWidth != snWorldWidth || nWorldHeight != snWorldHeight)
    {
        if (spWorld)
            SDL_DestroyTexture(spWorld);
        spWorld = SDL_CreateTexture(gpRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, nWorldWidth, nWorldHeight);
        if (!spWorld)
            return;
        snWorldWidth = nWorldWidth;
        snWorldHeight = nWorldHeight;
    }
    if (gnCursorOwner)
        pHud = gpBackground;
    static SDL_Texture* spHud;   // the HUD frame with an alpha channel (gpTexture stays the plain frame's)
    static int snHudWidth, snHudHeight;
    if (!spHud || nWidth != snHudWidth || nHeight != snHudHeight)
    {
        if (spHud)
            SDL_DestroyTexture(spHud);
        spHud = SDL_CreateTexture(gpRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, nWidth, nHeight);
        if (!spHud)
            return;
        SDL_SetTextureBlendMode(spHud, SDL_BLENDMODE_BLEND);
        snHudWidth = nWidth;
        snHudHeight = nHeight;
    }

    std::uint32_t aColors[256];
    std::memcpy(aColors, pColors, sizeof(aColors));
    IBLIS_LookColors(aColors, 256);
    std::memcpy(gaFrameColors, aColors, sizeof(aColors));
    PlaceFrame(nWidth, nHeight);
    pHud = IBLIS_HdTextTake(pHud, nWidth, nHeight, aColors, gtFrameRect.w / nWidth);
    void* pBits;
    int nPitch;
    if (!SDL_LockTexture(spWorld, nullptr, &pBits, &nPitch))
        return;
    WriteFrame(pWorld, nWorldWidth, nWorldHeight, aColors, pBits, nPitch);   // a world zoom's (0419) in its own colours too
    SDL_UnlockTexture(spWorld);
    if (!SDL_LockTexture(spHud, nullptr, &pBits, &nPitch))
        return;
    for (int y = 0; y < nHeight; ++y)
    {
        const size_t nRow = static_cast<size_t>(y) * nWidth;
        std::uint32_t* pDst = reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(pBits) + static_cast<size_t>(y) * nPitch);
        for (int x = 0; x < nWidth; ++x)
        {
            const unsigned char c = pHud[nRow + x];
            pDst[x] = c == pBase[nRow + x] ? 0 : (aColors[c] | 0xFF000000u);
        }
    }
    SDL_UnlockTexture(spHud);

    SDL_SetTextureScaleMode(spHud, gtFrameRect.w == nWidth ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_PIXELART);
    // The world centred on the HUD's rectangle, one HUD pixel covering nNum / nDen world pixels as in the game
    // (IblisResolution.h's IBLIS_HudLayerScale): it fills the screen, and the HUD fits in it (by its width on a 5:4
    // screen, the world showing above and below).
    float fNum = static_cast<float>(nWorldHeight), fDen = static_cast<float>(nHeight);
    if (static_cast<long long>(nWorldWidth) * nHeight < static_cast<long long>(nWorldHeight) * nWidth)
    {
        fNum = static_cast<float>(nWorldWidth);
        fDen = static_cast<float>(nWidth);
    }
    const float fScale = gtFrameRect.w / nWidth * fDen / fNum;   // screen pixels per world pixel
    // the world drawn at the screen's size (-hudlayer) is smoothed; one scaled up (a place's world zoom, 0419) keeps its
    // pixels sharp, as the classic zoom's frame does
    SDL_SetTextureScaleMode(spWorld, fScale > 1.01f ? SDL_SCALEMODE_PIXELART : SDL_SCALEMODE_LINEAR);
    SDL_FRect tWorld;
    tWorld.w = nWorldWidth * fScale;
    tWorld.h = nWorldHeight * fScale;
    tWorld.x = gtFrameRect.x + (gtFrameRect.w - tWorld.w) / 2;
    tWorld.y = gtFrameRect.y + (gtFrameRect.h - tWorld.h) / 2;
    gpScene = spWorld;
    gpHud = spHud;
    gtSceneRect = tWorld;
    IBLIS_SDL_PresentScene();
}

// A cinematic's frame (GDICORE_OpenSmackCutscene, 32-bit BGRX as BinkCopyToBuffer's type 2 writes it): scaled to fit
// the window with its shape kept, centred on black, smoothly (the movies are video, not pixel art).
extern "C" void IBLIS_SDL_PresentMovie(const unsigned char* pPixels, int nWidth, int nHeight)
{
    gnCursorOwner = 0;
    static SDL_Texture* spMovie;
    static int snWidth, snHeight;
    if (!gpRenderer || !pPixels || nWidth <= 0 || nHeight <= 0)
        return;
    if (!spMovie || nWidth != snWidth || nHeight != snHeight)
    {
        if (spMovie)
            SDL_DestroyTexture(spMovie);
        spMovie = SDL_CreateTexture(gpRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, nWidth, nHeight);
        if (!spMovie)
            return;
        SDL_SetTextureScaleMode(spMovie, SDL_SCALEMODE_LINEAR);
        snWidth = nWidth;
        snHeight = nHeight;
    }
    SDL_UpdateTexture(spMovie, nullptr, pPixels, nWidth * 4);
    int nWindowWidth = nWidth, nWindowHeight = nHeight;
    SDL_GetRenderOutputSize(gpRenderer, &nWindowWidth, &nWindowHeight);
    SDL_FRect tDst;
    if (static_cast<long long>(nWindowWidth) * nHeight >= static_cast<long long>(nWindowHeight) * nWidth)
    {
        tDst.h = static_cast<float>(nWindowHeight);
        tDst.w = static_cast<float>(nWindowHeight) * nWidth / nHeight;
    }
    else
    {
        tDst.w = static_cast<float>(nWindowWidth);
        tDst.h = static_cast<float>(nWindowWidth) * nHeight / nWidth;
    }
    tDst.x = (nWindowWidth - tDst.w) / 2;
    tDst.y = (nWindowHeight - tDst.h) / 2;
    SDL_SetRenderDrawColor(gpRenderer, 0, 0, 0, 255);
    SDL_RenderClear(gpRenderer);
    SDL_RenderTexture(gpRenderer, spMovie, nullptr, &tDst);
    SDL_RenderPresent(gpRenderer);
}

// A frame position to the screen position SetCursorPos takes (the game warps the cursor in fullscreen).
extern "C" void IBLIS_SDL_FrameToScreen(int* pX, int* pY)
{
    if (!ghWindow || gnTextureWidth <= 0 || gnTextureHeight <= 0)
        return;
    POINT tPoint;
    tPoint.x = static_cast<LONG>(gtFrameRect.x + (*pX + 0.5f) * gtFrameRect.w / gnTextureWidth);
    tPoint.y = static_cast<LONG>(gtFrameRect.y + (*pY + 0.5f) * gtFrameRect.h / gnTextureHeight);
    ClientToScreen(ghWindow, &tPoint);
    *pX = tPoint.x;
    *pY = tPoint.y;
}

// A frame position to the window's client pixels, which the window procedure above turns back into the same frame
// position: for the mouse messages the game sends itself (UI_SendMouseMove), which would otherwise be scaled twice.
extern "C" void IBLIS_SDL_FrameToWindow(int* pX, int* pY)
{
    if (!ghWindow || gnTextureWidth <= 0 || gnTextureHeight <= 0)
        return;
    *pX = static_cast<int>(gtFrameRect.x + (*pX + 0.5f) * gtFrameRect.w / gnTextureWidth);
    *pY = static_cast<int>(gtFrameRect.y + (*pY + 0.5f) * gtFrameRect.h / gnTextureHeight);
}

extern "C" void IBLIS_SDL_Close()
{
    if (ghWindow && gpfnNextProc)
        SetWindowLongPtrA(ghWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(gpfnNextProc));
    ghWindow = nullptr;
    gpfnNextProc = nullptr;
    ResetScene();
    if (gpTexture)
        SDL_DestroyTexture(gpTexture);
    IBLIS_LookClose();
    IBLIS_FxClose();
    IBLIS_HdTextClose();
    if (gpRenderer)
        SDL_DestroyRenderer(gpRenderer);
#ifndef __linux__   // on Linux the window is the game's, and goes with DestroyWindow
    if (gpWindow)
        SDL_DestroyWindow(gpWindow);
#endif
    gpTexture = nullptr;
    gpRenderer = nullptr;
    gpWindow = nullptr;
    gnTextureWidth = gnTextureHeight = 0;
}
