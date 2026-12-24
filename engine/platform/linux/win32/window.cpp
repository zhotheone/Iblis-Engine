// The Linux build's windows, messages and input (docs/LINUX.md, L6): Win32's over SDL 3. A window the game creates
// is an SDL window; SDL's events become the window messages the game's window procedures handle (the mouse, the
// keys and their characters, focus, closing), queued and taken with PeekMessage and GetMessage as on Windows; the
// key and cursor queries read SDL's state. engine/platform/SdlVideo.cpp presents the game's frames into the window.
//
// A window's size is its client area's: the Linux build's windows have no frame the game sizes (AdjustWindowRectEx
// leaves a rectangle as it is), so a window made W x H has a W x H client.
#include "win32_internal.h"

#include <SDL3/SDL.h>

extern "C" int IBLIS_TouchHandleEvent(const SDL_Event* pEvent, int* pOutMouseX, int* pOutMouseY, int* pOutRightButton);

#include <deque>
#include <mutex>
#include <string>
#include <vector>

using namespace iblis_win32;

namespace
{
struct WindowClass
{
    std::string sName;
    WNDPROC pfnProc;
    UINT nStyle;
};

struct Window
{
    SDL_Window* pSdl = nullptr;
    WNDPROC pfnProc = nullptr;
    UINT nClassStyle = 0;
    LONG_PTR nUserData = 0;
    DWORD nStyle = 0, nExStyle = 0;
    DWORD nThread = 0;                 // the thread that made it (EnumThreadWindows)
};

std::mutex gLock;                      // the classes, the windows and the queue (PostMessage may come from any thread)
std::vector<WindowClass> gaClasses;
std::vector<Window*> gaWindows;
std::deque<MSG> gaQueue;
int gnCursorCount = 0;                 // ShowCursor's display count
LONG gnVirtualCursorX = 0;             // Virtual cursor pos for touch / Android SetCursorPos
LONG gnVirtualCursorY = 0;
bool gbHasVirtualCursor = false;

Window* Find(HWND h)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    for (Window* p : gaWindows)
        if ((HWND)p == h)
            return p;
    return nullptr;
}

Window* FindSdl(SDL_WindowID nId)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    for (Window* p : gaWindows)
        if (SDL_GetWindowID(p->pSdl) == nId)
            return p;
    return nullptr;
}

LRESULT Send(Window* p, UINT nMessage, WPARAM wParam, LPARAM lParam)
{
    return p && p->pfnProc ? p->pfnProc((HWND)p, nMessage, wParam, lParam) : 0;
}

void Post(HWND h, UINT nMessage, WPARAM wParam, LPARAM lParam)
{
    MSG t = {};
    t.hwnd = h;
    t.message = nMessage;
    t.wParam = wParam;
    t.lParam = lParam;
    t.time = GetTickCount();
    float x = 0, y = 0;
    SDL_GetGlobalMouseState(&x, &y);
    t.pt.x = (LONG)x;
    t.pt.y = (LONG)y;
    std::lock_guard<std::mutex> tGuard(gLock);
    gaQueue.push_back(t);
}

// SDL's scancodes as Windows' virtual-key codes
int VirtualKey(SDL_Scancode n)
{
    if (n >= SDL_SCANCODE_A && n <= SDL_SCANCODE_Z)
        return 'A' + (n - SDL_SCANCODE_A);
    if (n >= SDL_SCANCODE_1 && n <= SDL_SCANCODE_9)
        return '1' + (n - SDL_SCANCODE_1);
    if (n >= SDL_SCANCODE_F1 && n <= SDL_SCANCODE_F12)
        return 0x70 + (n - SDL_SCANCODE_F1);
    if (n >= SDL_SCANCODE_KP_1 && n <= SDL_SCANCODE_KP_9)
        return 0x61 + (n - SDL_SCANCODE_KP_1);
    switch (n)
    {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return 0x0D;
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_AC_BACK: return 0x1B;
    case SDL_SCANCODE_BACKSPACE: return 0x08;
    case SDL_SCANCODE_TAB: return 0x09;
    case SDL_SCANCODE_SPACE: return 0x20;
    case SDL_SCANCODE_MINUS: return 0xBD;
    case SDL_SCANCODE_EQUALS: return 0xBB;
    case SDL_SCANCODE_LEFTBRACKET: return 0xDB;
    case SDL_SCANCODE_RIGHTBRACKET: return 0xDD;
    case SDL_SCANCODE_BACKSLASH: return 0xDC;
    case SDL_SCANCODE_SEMICOLON: return 0xBA;
    case SDL_SCANCODE_APOSTROPHE: return 0xDE;
    case SDL_SCANCODE_GRAVE: return 0xC0;
    case SDL_SCANCODE_COMMA: return 0xBC;
    case SDL_SCANCODE_PERIOD: return 0xBE;
    case SDL_SCANCODE_SLASH: return 0xBF;
    case SDL_SCANCODE_CAPSLOCK: return 0x14;
    case SDL_SCANCODE_PRINTSCREEN: return 0x2C;
    case SDL_SCANCODE_SCROLLLOCK: return 0x91;
    case SDL_SCANCODE_PAUSE: return 0x13;
    case SDL_SCANCODE_INSERT: return 0x2D;
    case SDL_SCANCODE_HOME: return 0x24;
    case SDL_SCANCODE_PAGEUP: return 0x21;
    case SDL_SCANCODE_DELETE: return 0x2E;
    case SDL_SCANCODE_END: return 0x23;
    case SDL_SCANCODE_PAGEDOWN: return 0x22;
    case SDL_SCANCODE_RIGHT: return 0x27;
    case SDL_SCANCODE_LEFT: return 0x25;
    case SDL_SCANCODE_DOWN: return 0x28;
    case SDL_SCANCODE_UP: return 0x26;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 0x90;
    case SDL_SCANCODE_KP_DIVIDE: return 0x6F;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x6A;
    case SDL_SCANCODE_KP_MINUS: return 0x6D;
    case SDL_SCANCODE_KP_PLUS: return 0x6B;
    case SDL_SCANCODE_KP_0: return 0x60;
    case SDL_SCANCODE_KP_PERIOD: return 0x6E;
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return 0x11;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return 0x10;
    case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return 0x12;
    case SDL_SCANCODE_LGUI: return 0x5B;
    case SDL_SCANCODE_RGUI: return 0x5C;
    default: return 0;
    }
}

// Keys and mouse buttons SendInput holds down (the engine's controller): Windows counts them as down until released
bool gaInjectedDown[256] = {};

// Whether a virtual key is down now (GetKeyState, GetAsyncKeyState)
bool KeyDown(int nKey)
{
    if (nKey > 0 && nKey < 256 && gaInjectedDown[nKey])
        return true;
    SDL_MouseButtonFlags nButtons = SDL_GetMouseState(nullptr, nullptr);
    switch (nKey)
    {
    case 0x01: return nButtons & SDL_BUTTON_LMASK;
    case 0x02: return nButtons & SDL_BUTTON_RMASK;
    case 0x04: return nButtons & SDL_BUTTON_MMASK;
    case 0x05: return nButtons & SDL_BUTTON_X1MASK;
    case 0x06: return nButtons & SDL_BUTTON_X2MASK;
    }
    int nCount = 0;
    const bool* aDown = SDL_GetKeyboardState(&nCount);
    const auto fDown = [&](SDL_Scancode n) { return n < nCount && aDown[n]; };
    switch (nKey)
    {
    case 0xA0: return fDown(SDL_SCANCODE_LSHIFT);
    case 0xA1: return fDown(SDL_SCANCODE_RSHIFT);
    case 0xA2: return fDown(SDL_SCANCODE_LCTRL);
    case 0xA3: return fDown(SDL_SCANCODE_RCTRL);
    case 0xA4: return fDown(SDL_SCANCODE_LALT);
    case 0xA5: return fDown(SDL_SCANCODE_RALT);
    }
    for (int n = 0; n < nCount; ++n)
        if (aDown[n] && VirtualKey((SDL_Scancode)n) == nKey)
            return true;
    return false;
}

WPARAM MouseFlags()
{
    const SDL_MouseButtonFlags nButtons = SDL_GetMouseState(nullptr, nullptr);
    const SDL_Keymod nMod = SDL_GetModState();
    WPARAM n = 0;
    if (nButtons & SDL_BUTTON_LMASK) n |= MK_LBUTTON;
    if (nButtons & SDL_BUTTON_RMASK) n |= MK_RBUTTON;
    if (nButtons & SDL_BUTTON_MMASK) n |= MK_MBUTTON;
    if (gaInjectedDown[0x01]) n |= MK_LBUTTON;
    if (gaInjectedDown[0x02]) n |= MK_RBUTTON;
    if (gaInjectedDown[0x04]) n |= MK_MBUTTON;
    if (gaInjectedDown[0x10]) n |= MK_SHIFT;
    if (gaInjectedDown[0x11]) n |= MK_CONTROL;
    if (nMod & SDL_KMOD_SHIFT) n |= MK_SHIFT;
    if (nMod & SDL_KMOD_CTRL) n |= MK_CONTROL;
    return n;
}

// A character SDL typed (UTF-8) in Windows-1252, the game's code page; 0 for one it has no place for
std::vector<unsigned char> ToCp1252(const char* sz)
{
    static const unsigned short aHigh[32] = {0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030,
                                             0x0160, 0x2039, 0x0152, 0, 0x017D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D,
                                             0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};
    std::vector<unsigned char> a;
    const unsigned char* p = (const unsigned char*)sz;
    while (*p)
    {
        unsigned int c = *p++;
        if (c >= 0xC0)
        {
            const int nMore = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            c &= 0x3F >> nMore;
            for (int i = 0; i < nMore && (*p & 0xC0) == 0x80; ++i)
                c = (c << 6) | (*p++ & 0x3F);
        }
        if (c < 0x80 || (c >= 0xA0 && c <= 0xFF))
            a.push_back((unsigned char)c);
        else
            for (int i = 0; i < 32; ++i)
                if (aHigh[i] == c)
                    a.push_back((unsigned char)(0x80 + i));
    }
    return a;
}

// SDL's waiting events, as window messages on the queue
void Pump()
{
    if (!SDL_WasInit(SDL_INIT_VIDEO))
        return;
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
        Window* p = nullptr;
        switch (e.type)
        {
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        {
            int nMx = 0, nMy = 0, nAction = 0;
            if (IBLIS_TouchHandleEvent(&e, &nMx, &nMy, &nAction))
                break;
            {
                std::lock_guard<std::mutex> tGuard(gLock);
                p = gaWindows.empty() ? nullptr : gaWindows.back();
            }
            if (!p)
                break;
            // Keep virtual cursor in sync so GetCursorPos / SendInput click at the exact touched/hovered spot
            {
                POINT tSc = { nMx, nMy };
                ClientToScreen((HWND)p, &tSc);
                gnVirtualCursorX = tSc.x;
                gnVirtualCursorY = tSc.y;
                gbHasVirtualCursor = true;
            }
            if (nAction == 2)   // LOOK (hover-only): move cursor to inspect tooltips without clicking
            {
                Post((HWND)p, WM_MOUSEMOVE, MouseFlags(), MAKELPARAM(nMx, nMy));
                break;
            }
            if (nAction == 3)   // Synthetic complete LMB tap-click (e.g. quick tap in left thumbstick zone)
            {
                Post((HWND)p, WM_MOUSEMOVE, MouseFlags(), MAKELPARAM(nMx, nMy));
                Post((HWND)p, WM_LBUTTONDOWN, MouseFlags() | MK_LBUTTON, MAKELPARAM(nMx, nMy));
                Post((HWND)p, WM_LBUTTONUP, MouseFlags(), MAKELPARAM(nMx, nMy));
                break;
            }
            const bool bRight = (nAction == 1);
            if (e.type == SDL_EVENT_FINGER_DOWN)
            {
                static Uint64 snLastTapMs = 0;
                static int snLastTapX = 0, snLastTapY = 0;
                UINT nDownMsg = bRight ? WM_RBUTTONDOWN : WM_LBUTTONDOWN;
                if (!bRight)
                {
                    const Uint64 nNow = SDL_GetTicks();
                    const int dx = nMx - snLastTapX;
                    const int dy = nMy - snLastTapY;
                    if ((p->nClassStyle & CS_DBLCLKS) && (nNow - snLastTapMs) <= 380 && (dx * dx + dy * dy) <= 44 * 44)
                    {
                        nDownMsg = WM_LBUTTONDBLCLK;
                        snLastTapMs = 0;
                    }
                    else
                    {
                        snLastTapMs = nNow;
                        snLastTapX = nMx;
                        snLastTapY = nMy;
                    }
                }
                Post((HWND)p, WM_MOUSEMOVE, MouseFlags(), MAKELPARAM(nMx, nMy));
                Post((HWND)p, nDownMsg, MouseFlags() | (bRight ? MK_RBUTTON : MK_LBUTTON), MAKELPARAM(nMx, nMy));
            }
            else if (e.type == SDL_EVENT_FINGER_MOTION)
            {
                Post((HWND)p, WM_MOUSEMOVE, MouseFlags() | (bRight ? MK_RBUTTON : MK_LBUTTON), MAKELPARAM(nMx, nMy));
            }
            else
            {
                Post((HWND)p, WM_MOUSEMOVE, MouseFlags(), MAKELPARAM(nMx, nMy));
                Post((HWND)p, bRight ? WM_RBUTTONUP : WM_LBUTTONUP, MouseFlags(), MAKELPARAM(nMx, nMy));
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            if ((p = FindSdl(e.motion.windowID)))
            {
                gbHasVirtualCursor = false;
                Post((HWND)p, WM_MOUSEMOVE, MouseFlags(), MAKELPARAM((int)e.motion.x, (int)e.motion.y));
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        {
            if (!(p = FindSdl(e.button.windowID)))
                break;
            const bool bDown = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            UINT nBase;
            switch (e.button.button)
            {
            case SDL_BUTTON_LEFT: nBase = WM_LBUTTONDOWN; break;
            case SDL_BUTTON_RIGHT: nBase = WM_RBUTTONDOWN; break;
            case SDL_BUTTON_MIDDLE: nBase = WM_MBUTTONDOWN; break;
            default: nBase = 0; break;
            }
            if (!nBase)
                break;
            // Windows' double click: the second press within the double-click time, for a class that asks for it
            const UINT nMessage = !bDown ? nBase + 1 : (p->nClassStyle & CS_DBLCLKS) && e.button.clicks % 2 == 0 ? nBase + 2 : nBase;
            Post((HWND)p, nMessage, MouseFlags(), MAKELPARAM((int)e.button.x, (int)e.button.y));
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            if ((p = FindSdl(e.wheel.windowID)))
            {
                float x = 0, y = 0;
                SDL_GetGlobalMouseState(&x, &y);
                const short nDelta = (short)(e.wheel.y * 120);
                Post((HWND)p, WM_MOUSEWHEEL, MouseFlags() | ((WPARAM)(WORD)nDelta << 16), MAKELPARAM((int)x, (int)y));
            }
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        {
            if (!(p = FindSdl(e.key.windowID)))
                break;
            const int nKey = VirtualKey(e.key.scancode);
            if (!nKey)
                break;
            const bool bDown = e.type == SDL_EVENT_KEY_DOWN;
            const bool bAlt = (e.key.mod & SDL_KMOD_ALT) || nKey == 0x79;   // Alt held, or F10: Windows' system keys
            LPARAM lParam = 1 | ((LPARAM)(e.key.scancode & 0xFF) << 16);
            if (!bDown)
                lParam |= (LPARAM)0xC0000000u;
            else if (e.key.repeat)
                lParam |= (LPARAM)0x40000000;
            if (bAlt)
                lParam |= (LPARAM)0x20000000;
            Post((HWND)p, bDown ? (bAlt ? WM_SYSKEYDOWN : WM_KEYDOWN) : (bAlt ? WM_SYSKEYUP : WM_KEYUP), (WPARAM)nKey, lParam);
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
            if ((p = FindSdl(e.text.windowID)))
                for (unsigned char c : ToCp1252(e.text.text))
                    Post((HWND)p, WM_CHAR, c, 1);
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if ((p = FindSdl(e.window.windowID)))
            {
                const bool bActive = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
                Post((HWND)p, WM_ACTIVATEAPP, bActive, 0);
                Post((HWND)p, WM_ACTIVATE, bActive ? 1 : 0, 0);
                Post((HWND)p, bActive ? WM_SETFOCUS : WM_KILLFOCUS, 0, 0);
            }
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if ((p = FindSdl(e.window.windowID)))
                Post((HWND)p, WM_CLOSE, 0, 0);
            break;
        default:
            break;
        }
    }
}

bool Matches(const MSG& t, HWND h, UINT nMin, UINT nMax)
{
    if (t.message == WM_QUIT)
        return true;
    if (h && t.hwnd != h)
        return false;
    return (!nMin && !nMax) || (t.message >= nMin && t.message <= nMax);
}

bool Take(MSG* pMsg, HWND h, UINT nMin, UINT nMax, bool bRemove)
{
    Pump();
    std::lock_guard<std::mutex> tGuard(gLock);
    for (auto it = gaQueue.begin(); it != gaQueue.end(); ++it)
        if (Matches(*it, h, nMin, nMax))
        {
            *pMsg = *it;
            if (bRemove)
                gaQueue.erase(it);
            return true;
        }
    return false;
}
}

extern "C" {

SDL_Window* IblisWin_SdlWindow(HWND h)
{
    Window* p = Find(h);
    return p ? p->pSdl : nullptr;
}

SDL_Window* IblisWin_MainSdlWindow()
{
    std::lock_guard<std::mutex> tGuard(gLock);
    return gaWindows.empty() ? nullptr : gaWindows.back()->pSdl;
}

ATOM RegisterClassA(const WNDCLASSA* p)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    gaClasses.push_back(WindowClass{p->lpszClassName ? p->lpszClassName : "", p->lpfnWndProc, p->style});
    return (ATOM)gaClasses.size();
}

BOOL UnregisterClassA(LPCSTR szName, HINSTANCE)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    for (auto it = gaClasses.begin(); it != gaClasses.end(); ++it)
        if (szName && it->sName == szName)
        {
            gaClasses.erase(it);
            return TRUE;
        }
    return FALSE;
}

HWND CreateWindowExA(DWORD nExStyle, LPCSTR szClass, LPCSTR szTitle, DWORD nStyle, int x, int y, int nWidth, int nHeight,
                     HWND hParent, HMENU hMenu, HINSTANCE hInstance, void* pParam)
{
    if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO))
    {
        SetError(ERROR_NOT_SUPPORTED);
        return nullptr;
    }
    Window* p = new Window;
    p->nThread = GetCurrentThreadId();
    {
        std::lock_guard<std::mutex> tGuard(gLock);
        for (const WindowClass& t : gaClasses)
            if (szClass && t.sName == szClass)
            {
                p->pfnProc = t.pfnProc;
                p->nClassStyle = t.nStyle;
            }
    }
    p->nStyle = nStyle;
    p->nExStyle = nExStyle;
    const int w = nWidth > 0 ? nWidth : 800, h = nHeight > 0 ? nHeight : 600;
#ifdef __ANDROID__
    p->pSdl = SDL_CreateWindow(szTitle ? szTitle : "", w, h, SDL_WINDOW_FULLSCREEN);
#else
    p->pSdl = SDL_CreateWindow(szTitle ? szTitle : "", w, h, SDL_WINDOW_HIDDEN | ((nStyle & WS_POPUP) ? SDL_WINDOW_BORDERLESS : 0));
#endif
    if (!p->pSdl)
    {
        delete p;
        SetError(ERROR_NOT_SUPPORTED);
        return nullptr;
    }
#ifndef __ANDROID__
    if (x != (int)0x80000000 && y != (int)0x80000000)
        SDL_SetWindowPosition(p->pSdl, x, y);
    SDL_StartTextInput(p->pSdl);
#endif
    {
        std::lock_guard<std::mutex> tGuard(gLock);
        gaWindows.push_back(p);
    }
    CREATESTRUCTA tCreate = {pParam, hInstance, hMenu, hParent, h, w, y, x, (LONG)nStyle, szTitle, szClass, nExStyle};
    Send(p, WM_CREATE, 0, (LPARAM)&tCreate);
    if (nStyle & WS_VISIBLE)
        SDL_ShowWindow(p->pSdl);
    return (HWND)p;
}

BOOL EnumThreadWindows(DWORD nThread, WNDENUMPROC pfnEnum, LPARAM lParam)
{
    std::vector<HWND> aFound;   // copied first: the callback may destroy them (Mods.cpp's restart)
    {
        std::lock_guard<std::mutex> tGuard(gLock);
        for (Window* p : gaWindows)
            if (p->nThread == nThread)
                aFound.push_back((HWND)p);
    }
    for (HWND h : aFound)
        if (!pfnEnum(h, lParam))
            break;
    return TRUE;
}

BOOL DestroyWindow(HWND h)
{
    Window* p = Find(h);
    if (!p)
        return FALSE;
    Send(p, WM_DESTROY, 0, 0);
    {
        std::lock_guard<std::mutex> tGuard(gLock);
        for (auto it = gaWindows.begin(); it != gaWindows.end(); ++it)
            if (*it == p)
            {
                gaWindows.erase(it);
                break;
            }
    }
    SDL_DestroyWindow(p->pSdl);
    delete p;
    return TRUE;
}

LRESULT DefWindowProcA(HWND h, UINT nMessage, WPARAM wParam, LPARAM)
{
    if (nMessage == WM_CLOSE)
        DestroyWindow(h);
    else if (nMessage == WM_SYSKEYDOWN && wParam == 0x73)   // Alt+F4
        Post(h, WM_CLOSE, 0, 0);
    return 0;
}

LRESULT CallWindowProcA(WNDPROC pfnProc, HWND h, UINT nMessage, WPARAM wParam, LPARAM lParam)
{
    return pfnProc ? pfnProc(h, nMessage, wParam, lParam) : 0;
}

LRESULT SendMessageA(HWND h, UINT nMessage, WPARAM wParam, LPARAM lParam) { return Send(Find(h), nMessage, wParam, lParam); }

BOOL PostMessageA(HWND h, UINT nMessage, WPARAM wParam, LPARAM lParam)
{
    Post(h, nMessage, wParam, lParam);
    return TRUE;
}

BOOL PeekMessageA(MSG* pMsg, HWND h, UINT nMin, UINT nMax, UINT nRemove) { return Take(pMsg, h, nMin, nMax, nRemove & PM_REMOVE) ? TRUE : FALSE; }

BOOL GetMessageA(MSG* pMsg, HWND h, UINT nMin, UINT nMax)
{
    while (!Take(pMsg, h, nMin, nMax, true))
    {
        if (SDL_WasInit(SDL_INIT_VIDEO))
            SDL_WaitEventTimeout(nullptr, 10);
        else
            Sleep(10);
    }
    return pMsg->message == WM_QUIT ? FALSE : TRUE;
}

// The characters of Enter, Backspace, Tab and Escape, which SDL's text input doesn't give (the rest come from it)
BOOL TranslateMessage(const MSG* p)
{
    if (p->message == WM_KEYDOWN && (p->wParam == 0x0D || p->wParam == 0x08 || p->wParam == 0x09 || p->wParam == 0x1B))
    {
        Post(p->hwnd, WM_CHAR, p->wParam, p->lParam);
        return TRUE;
    }
    return FALSE;
}

LRESULT DispatchMessageA(const MSG* p) { return p->message == WM_QUIT ? 0 : Send(Find(p->hwnd), p->message, p->wParam, p->lParam); }

void PostQuitMessage(int nCode) { Post(nullptr, WM_QUIT, (WPARAM)nCode, 0); }

BOOL ShowWindow(HWND h, int nShow)
{
    Window* p = Find(h);
    if (!p)
        return FALSE;
    const bool bWas = !(SDL_GetWindowFlags(p->pSdl) & SDL_WINDOW_HIDDEN);
    if (nShow == 0)   // SW_HIDE
        SDL_HideWindow(p->pSdl);
    else if (nShow == 6 || nShow == 2 || nShow == 7)   // SW_MINIMIZE, SW_SHOWMINIMIZED, SW_SHOWMINNOACTIVE
        SDL_MinimizeWindow(p->pSdl);
    else
    {
        SDL_ShowWindow(p->pSdl);
        if (nShow == 9)   // SW_RESTORE
            SDL_RestoreWindow(p->pSdl);
    }
    return bWas;
}

BOOL UpdateWindow(HWND h) { return Find(h) != nullptr; }

BOOL SetWindowPos(HWND h, HWND, int x, int y, int w, int nHeight, UINT nFlags)
{
    Window* p = Find(h);
    if (!p)
        return FALSE;
#ifndef __ANDROID__
    if (!(nFlags & 0x0002))   // SWP_NOMOVE
        SDL_SetWindowPosition(p->pSdl, x, y);
    if (!(nFlags & 0x0001) && w > 0 && nHeight > 0)   // SWP_NOSIZE
        SDL_SetWindowSize(p->pSdl, w, nHeight);
#endif
    if (nFlags & 0x0040)   // SWP_SHOWWINDOW
        SDL_ShowWindow(p->pSdl);
    if (nFlags & 0x0080)   // SWP_HIDEWINDOW
        SDL_HideWindow(p->pSdl);
    return TRUE;
}

BOOL MoveWindow(HWND h, int x, int y, int w, int nHeight, BOOL) { return SetWindowPos(h, nullptr, x, y, w, nHeight, 0); }

LONG_PTR SetWindowLongPtrA(HWND h, int nIndex, LONG_PTR nValue)
{
    Window* p = Find(h);
    if (!p)
        return 0;
    LONG_PTR nOld = 0;
    switch (nIndex)
    {
    case GWLP_WNDPROC: nOld = (LONG_PTR)p->pfnProc; p->pfnProc = (WNDPROC)nValue; break;
    case GWLP_USERDATA: nOld = p->nUserData; p->nUserData = nValue; break;
    case GWL_STYLE: nOld = p->nStyle; p->nStyle = (DWORD)nValue; break;
    case GWL_EXSTYLE: nOld = p->nExStyle; p->nExStyle = (DWORD)nValue; break;
    default: break;
    }
    return nOld;
}

LONG_PTR GetWindowLongPtrA(HWND h, int nIndex)
{
    Window* p = Find(h);
    if (!p)
        return 0;
    switch (nIndex)
    {
    case GWLP_WNDPROC: return (LONG_PTR)p->pfnProc;
    case GWLP_USERDATA: return p->nUserData;
    case GWL_STYLE: return p->nStyle;
    case GWL_EXSTYLE: return p->nExStyle;
    default: return 0;
    }
}

BOOL GetClientRect(HWND h, RECT* pRect)
{
    Window* p = Find(h);
    int w = 800, nHeight = 600;
    if (p)
        SDL_GetWindowSize(p->pSdl, &w, &nHeight);
    SetRect(pRect, 0, 0, w, nHeight);
    return p != nullptr;
}

BOOL GetWindowRect(HWND h, RECT* pRect)
{
    Window* p = Find(h);
    int x = 0, y = 0, w = 800, nHeight = 600;
    if (p)
    {
        SDL_GetWindowPosition(p->pSdl, &x, &y);
        SDL_GetWindowSize(p->pSdl, &w, &nHeight);
    }
    SetRect(pRect, x, y, x + w, y + nHeight);
    return p != nullptr;
}

BOOL ClientToScreen(HWND h, POINT* pPoint)
{
    Window* p = Find(h);
    int x = 0, y = 0;
    if (p)
        SDL_GetWindowPosition(p->pSdl, &x, &y);
    pPoint->x += x;
    pPoint->y += y;
    return p != nullptr;
}

BOOL ScreenToClient(HWND h, POINT* pPoint)
{
    Window* p = Find(h);
    int x = 0, y = 0;
    if (p)
        SDL_GetWindowPosition(p->pSdl, &x, &y);
    pPoint->x -= x;
    pPoint->y -= y;
    return p != nullptr;
}

BOOL AdjustWindowRectEx(RECT*, DWORD, BOOL, DWORD) { return TRUE; }
BOOL IsWindow(HWND h) { return Find(h) != nullptr; }
BOOL IsWindowVisible(HWND h)
{
    Window* p = Find(h);
    return p && !(SDL_GetWindowFlags(p->pSdl) & SDL_WINDOW_HIDDEN);
}
BOOL IsIconic(HWND h)
{
    Window* p = Find(h);
    return p && (SDL_GetWindowFlags(p->pSdl) & SDL_WINDOW_MINIMIZED);
}

HWND SetFocus(HWND h)
{
    Window* p = Find(h);
    if (p)
        SDL_RaiseWindow(p->pSdl);
    return h;
}

BOOL SetForegroundWindow(HWND h)
{
    SetFocus(h);
    return TRUE;
}

int GetSystemMetrics(int n)
{
    if (n != 0 && n != 1 && n != 16 && n != 17 && n != 78 && n != 79)   // the screen's (and the work area's) size
        return 0;
    int w = 1920, h = 1080;
    if (SDL_WasInit(SDL_INIT_VIDEO) || SDL_InitSubSystem(SDL_INIT_VIDEO))
        if (const SDL_DisplayMode* pMode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay()))
        {
            w = pMode->w;
            h = pMode->h;
        }
    return n % 2 == 0 ? w : h;
}

int ShowCursor(BOOL bShow)
{
    gnCursorCount += bShow ? 1 : -1;
    if (SDL_WasInit(SDL_INIT_VIDEO))
    {
        if (gnCursorCount >= 0)
            SDL_ShowCursor();
        else
            SDL_HideCursor();
    }
    return gnCursorCount;
}

BOOL GetCursorPos(POINT* pPoint)
{
    if (gbHasVirtualCursor)
    {
        pPoint->x = gnVirtualCursorX;
        pPoint->y = gnVirtualCursorY;
        return TRUE;
    }
    float x = 0, y = 0;
    if (SDL_WasInit(SDL_INIT_VIDEO))
        SDL_GetGlobalMouseState(&x, &y);
    pPoint->x = (LONG)x;
    pPoint->y = (LONG)y;
    return TRUE;
}

BOOL SetCursorPos(int x, int y)
{
    gnVirtualCursorX = x;
    gnVirtualCursorY = y;
    gbHasVirtualCursor = true;
    if (SDL_WasInit(SDL_INIT_VIDEO))
    {
        SDL_WarpMouseGlobal((float)x, (float)y);
        if (HWND h = GetActiveWindow())
        {
            POINT tPt = { x, y };
            ScreenToClient(h, &tPt);
            Post(h, WM_MOUSEMOVE, MouseFlags(), MAKELPARAM(tPt.x, tPt.y));
        }
    }
    return TRUE;
}

// The window with the keyboard's focus, else the first the game made
HWND GetActiveWindow(void)
{
    if (SDL_WasInit(SDL_INIT_VIDEO))
        if (SDL_Window* pFocus = SDL_GetKeyboardFocus())
            if (Window* p = FindSdl(SDL_GetWindowID(pFocus)))
                return (HWND)p;
    std::lock_guard<std::mutex> tGuard(gLock);
    return gaWindows.empty() ? nullptr : (HWND)gaWindows.front();
}

// A virtual key's scan code (MAPVK_VK_TO_VSC): SDL's, as the key messages' lParam carries it
UINT MapVirtualKeyA(UINT nCode, UINT nMapType)
{
    if (nMapType != MAPVK_VK_TO_VSC || !nCode)
        return 0;
    for (int n = 0; n < SDL_SCANCODE_COUNT; ++n)
        if (VirtualKey((SDL_Scancode)n) == (int)nCode)
            return (UINT)(n & 0xFF);
    return 0;
}

// Input made by the program (the engine's controller): the messages the mouse and keyboard would give the active
// window, queued with SDL's own; a key or button held this way counts as down for GetKeyState until released.
// KEYEVENTF_UNICODE types a character (WM_CHAR, code page 1252).
UINT SendInput(UINT nInputs, INPUT* pInputs, int nSize)
{
    static_assert(sizeof(INPUT) == 40, "Windows x64's INPUT");
    if (nSize != (int)sizeof(INPUT) || !pInputs)
        return 0;
    HWND h = GetActiveWindow();
    if (!h)
        return 0;
    for (UINT i = 0; i < nInputs; ++i)
    {
        const INPUT& t = pInputs[i];
        if (t.type == INPUT_MOUSE)
        {
            static const struct { DWORD nFlag; int nKey; UINT nMessage; } kButtons[] = {
                {MOUSEEVENTF_LEFTDOWN, 0x01, WM_LBUTTONDOWN}, {MOUSEEVENTF_LEFTUP, 0x01, WM_LBUTTONUP},
                {MOUSEEVENTF_RIGHTDOWN, 0x02, WM_RBUTTONDOWN}, {MOUSEEVENTF_RIGHTUP, 0x02, WM_RBUTTONUP},
                {MOUSEEVENTF_MIDDLEDOWN, 0x04, WM_MBUTTONDOWN}, {MOUSEEVENTF_MIDDLEUP, 0x04, WM_MBUTTONUP}};
            POINT tPoint;
            GetCursorPos(&tPoint);
            ScreenToClient(h, &tPoint);
            for (const auto& b : kButtons)
                if (t.mi.dwFlags & b.nFlag)
                {
                    gaInjectedDown[b.nKey] = b.nMessage == WM_LBUTTONDOWN || b.nMessage == WM_RBUTTONDOWN || b.nMessage == WM_MBUTTONDOWN;
                    Post(h, b.nMessage, MouseFlags(), MAKELPARAM(tPoint.x, tPoint.y));
                }
        }
        else if (t.type == INPUT_KEYBOARD)
        {
            const bool bUp = (t.ki.dwFlags & KEYEVENTF_KEYUP) != 0;
            if (t.ki.dwFlags & KEYEVENTF_UNICODE)
            {
                if (!bUp && t.ki.wScan && t.ki.wScan < 0x100)
                    Post(h, WM_CHAR, t.ki.wScan, 1);
                continue;
            }
            const int nKey = t.ki.wVk;
            if (nKey <= 0 || nKey >= 256)
                continue;
            gaInjectedDown[nKey] = !bUp;
            const bool bAlt = nKey == 0x12 || nKey == 0x79 || KeyDown(0x12);   // Alt held, or F10: the system keys
            LPARAM lParam = 1 | ((LPARAM)(t.ki.wScan ? t.ki.wScan : MapVirtualKeyA(nKey, MAPVK_VK_TO_VSC)) << 16);
            if (bUp)
                lParam |= (LPARAM)0xC0000000u;
            if (bAlt && nKey != 0x12)
                lParam |= (LPARAM)0x20000000;
            Post(h, bUp ? (bAlt ? WM_SYSKEYUP : WM_KEYUP) : (bAlt ? WM_SYSKEYDOWN : WM_KEYDOWN), (WPARAM)nKey, lParam);
        }
    }
    return nInputs;
}

short GetAsyncKeyState(int nKey) { return SDL_WasInit(SDL_INIT_VIDEO) && KeyDown(nKey) ? (short)0x8000 : 0; }

short GetKeyState(int nKey)
{
    if (!SDL_WasInit(SDL_INIT_VIDEO))
        return 0;
    short n = KeyDown(nKey) ? (short)0x8000 : 0;
    const SDL_Keymod nMod = SDL_GetModState();
    if ((nKey == 0x14 && (nMod & SDL_KMOD_CAPS)) || (nKey == 0x90 && (nMod & SDL_KMOD_NUM)) || (nKey == 0x91 && (nMod & SDL_KMOD_SCROLL)))
        n |= 1;   // toggled
    return n;
}

} // extern "C"
