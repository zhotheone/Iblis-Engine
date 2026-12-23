// Linux smoke test with SDL_VIDEODRIVER=dummy and the same SDL as tools/linux_build.sh.
// Compile with VideoOptions.cpp, Looks.cpp, SdlVideo.cpp, Effects.cpp and HdText.cpp, using engine/platform/linux/include.
#include <windows.h>
#include <SDL3/SDL.h>
#include <cassert>

// Only the presenter runs here. The dummy window has no game window procedure.
LONG_PTR SetWindowLongPtrA(HWND, int, LONG_PTR) { return 0; }
LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM) { return 0; }
LRESULT CallWindowProcA(WNDPROC, HWND, UINT, WPARAM, LPARAM) { return 0; }
BOOL ClientToScreen(HWND, POINT*) { return 1; }
extern "C" const char* IBLIS_CommandLine() { return ""; }
unsigned char* gpSurfaceBits;
int gnRenderWidth, gnRenderHeight;
extern "C" int IBLIS_SDL_Open(void*, int, int);
extern "C" void IBLIS_SDL_Close();
extern "C" void IBLIS_SDL_Resize(int, int);
extern "C" void IBLIS_SDL_SaveScene(int, const unsigned char*, int, int, const unsigned char*);
extern "C" int IBLIS_SDL_RestoreScene(int, unsigned char*);
extern "C" void IBLIS_SDL_PresentScene();
extern "C" void IBLIS_SDL_Present(const unsigned char*, int, int, const unsigned char*);
extern "C" int IBLIS_SetDisplay(void*, int, int, int);
extern "C" int IBLIS_SetVSync(void*, int);
extern "C" int IBLIS_LookCount();
extern "C" const char* IBLIS_LookName(int);
extern "C" void IBLIS_LookSet(int);
extern "C" void IBLIS_LookColors(unsigned int*, int);
extern "C" void IBLIS_TouchRender(SDL_Renderer*) {}
extern "C" int IBLIS_FontFrame(const void*, int) { return -1; }
extern "C" int IBLIS_FontChar(const void*, int) { return -1; }
extern "C" int IBLIS_TouchHidesCursor() { return 0; }
extern "C" DWORD GetModuleFileNameA(HMODULE, char*, DWORD) { return 0; }
HANDLE CreateFileA(LPCSTR, DWORD, DWORD, SECURITY_ATTRIBUTES*, DWORD, DWORD, HANDLE) { return INVALID_HANDLE_VALUE; }   // no Looks.txt
BOOL ReadFile(HANDLE, void*, DWORD, LPDWORD, void*) { return 0; }
BOOL CloseHandle(HANDLE) { return 1; }
DWORD GetFileSize(HANDLE, LPDWORD) { return 0; }
HANDLE FindFirstFileA(LPCSTR, WIN32_FIND_DATAA*) { return INVALID_HANDLE_VALUE; }   // no Shaders or Looks folder
BOOL FindNextFileA(HANDLE, WIN32_FIND_DATAA*) { return 0; }
BOOL FindClose(HANDLE) { return 1; }
LONG RegOpenKeyExA(HKEY, LPCSTR, DWORD, DWORD, HKEY*) { return 2; }   // nothing kept: every effect at its default
LONG RegCreateKeyExA(HKEY, LPCSTR, DWORD, LPSTR, DWORD, DWORD, void*, HKEY*, LPDWORD) { return 2; }
LONG RegQueryValueExA(HKEY, LPCSTR, LPDWORD, LPDWORD, BYTE*, LPDWORD) { return 2; }
LONG RegSetValueExA(HKEY, LPCSTR, DWORD, DWORD, const BYTE*, DWORD) { return 2; }
LONG RegCloseKey(HKEY) { return 0; }
extern "C" int _stricmp(const char* a, const char* b) { return SDL_strcasecmp(a, b); }
extern "C" int IBLIS_TouchEnabled() { return 0; }
extern "C" int IBLIS_FxCount();
extern "C" int IBLIS_FxValue(int);
extern "C" const char* IBLIS_FxName(int);
extern "C" void IBLIS_FxSet(int, int);
extern "C" int IBLIS_FxHdText();
extern "C" void IBLIS_HdTextFrame();
extern "C" void IBLIS_HdTextShape(const void*, int, const unsigned char*, int, int, int);
extern "C" void IBLIS_HdTextLetter(const void*, int, int, int, const unsigned char*, int, int, int);
extern "C" const unsigned char* IBLIS_HdTextTake(const unsigned char*, int, int, const unsigned int*, float);

// HD text: a letter is taken out of the frame when all of it is still there, and left when something covers a part
static void TestHdText()
{
    const int kWidth = 16;
    static unsigned char aShape[kWidth * kWidth], aFrame[kWidth * kWidth];
    static unsigned int aColors[256];
    for (int i = 0; i < 256; ++i)
        aColors[i] = 0xFF000000u | 0x10101u * i;
    aShape[4 * kWidth + 4] = aShape[5 * kWidth + 4] = 200;
    IBLIS_HdTextShape(aShape, 1, aShape, kWidth, 4, 5);
    const auto Draw = [&](int nX)
    {
        IBLIS_HdTextLetter(aShape, 1, nX, 8, aFrame, kWidth, kWidth, 0);
        aFrame[7 * kWidth + nX] = aFrame[8 * kWidth + nX] = 200;
        IBLIS_HdTextLetter(aShape, 1, nX, 8, aFrame, kWidth, kWidth, 1);
    };
    SDL_memset(aFrame, 9, sizeof(aFrame));
    IBLIS_HdTextFrame();
    Draw(3);
    Draw(10);
    aFrame[8 * kWidth + 10] = 50;   // drawn over the second
    assert(IBLIS_HdTextTake(aFrame, kWidth, kWidth, aColors, 2) == aFrame);   // off
    for (int i = 0; i < IBLIS_FxCount(); ++i)
        if (!SDL_strcmp(IBLIS_FxName(i), "HD text"))
            IBLIS_FxSet(i, 1);
    assert(IBLIS_FxHdText());
    const unsigned char* p = IBLIS_HdTextTake(aFrame, kWidth, kWidth, aColors, 2);
    assert(p[7 * kWidth + 3] == 9 && p[8 * kWidth + 3] == 9);
    assert(p[7 * kWidth + 10] == 200 && p[8 * kWidth + 10] == 50);
    assert(aFrame[7 * kWidth + 3] == 200);
    IBLIS_HdTextFrame();
}
extern "C" SDL_Window* IblisWin_SdlWindow(void* window)
{
    return static_cast<SDL_Window*>(window);
}

int main()
{
    TestHdText();
    assert(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("Video options", 800, 600, SDL_WINDOW_BORDERLESS);
    assert(window);
    assert(!IBLIS_SetVSync(window, 1));
    assert(IBLIS_SDL_Open(window, 800, 600));
    SDL_Renderer* renderer = SDL_GetRenderer(window);
    assert(renderer);
    int interval = -1;
    assert(IBLIS_SetVSync(window, 1));
    assert(SDL_GetRenderVSync(renderer, &interval) && interval == 1);
    SDL_Rect desktop;
    assert(SDL_GetDisplayBounds(SDL_GetDisplayForWindow(window), &desktop));
    assert(IBLIS_SetDisplay(window, 0, 800, 600));
    assert(SDL_SyncWindow(window));
    int width, height;
    assert(SDL_GetWindowSize(window, &width, &height) && width == desktop.w && height == desktop.h);
    if (SDL_strcmp(SDL_GetCurrentVideoDriver(), "dummy") != 0)
    {
        assert(IBLIS_SetDisplay(window, 1, 800, 600));
        assert(SDL_SyncWindow(window));
        assert(!(SDL_GetWindowFlags(window) & SDL_WINDOW_BORDERLESS));
        assert(SDL_GetWindowSize(window, &width, &height) && width == 800 && height == 600);
        assert(IBLIS_SetDisplay(window, 0, 800, 600));
        assert(SDL_GetWindowFlags(window) & SDL_WINDOW_BORDERLESS);
    }
    assert(SDL_SetWindowSize(window, 1024, 768));
    assert(SDL_SyncWindow(window));
    assert(SDL_GetRenderVSync(renderer, &interval) && interval == 1);
    assert(IBLIS_SetVSync(window, 0));
    assert(SDL_GetRenderVSync(renderer, &interval) && interval == 0);
    static unsigned char pixels[800*600];
    static unsigned char colors[256*4];
    colors[4] = 255;
    IBLIS_SDL_SaveScene(1, pixels, 800, 600, colors);
    pixels[0] = 1;
    IBLIS_SDL_Present(pixels, 800, 600, colors);
    assert(!IBLIS_SDL_RestoreScene(2, pixels));
    assert(IBLIS_SDL_RestoreScene(1, pixels) && pixels[0] == 0);
    pixels[sizeof(pixels)-1] = 1;
    IBLIS_SDL_PresentScene();
    IBLIS_SDL_Resize(640, 480);
    int w, h;
    assert(SDL_GetWindowSize(window, &w, &h) && w == 1024 && h == 768);
    assert(!IBLIS_SDL_RestoreScene(1, pixels));
    // the looks: off changes nothing, black stays black, Noir is grey, and each can be drawn
    int noir = 0;
    for (int look = 0; look < IBLIS_LookCount(); ++look)
    {
        IBLIS_LookSet(look);
        unsigned int a[3] = { 0xFF000000u, 0xFF804020u, 0xFFFFFFFFu };
        IBLIS_LookColors(a, 3);
        assert(a[0] == 0xFF000000u && a[1] >> 24 == 255);
        assert(look ? a[1] != 0 : a[1] == 0xFF804020u && a[2] == 0xFFFFFFFFu);
        if (!SDL_strcmp(IBLIS_LookName(look), "Noir"))
            noir = (a[1] >> 16 & 255) == (a[1] & 255) && (a[1] >> 8 & 255) == (a[1] & 255);
        IBLIS_SDL_Present(pixels, 640, 480, colors);
        assert(!SDL_GetRenderTarget(renderer));
    }
    assert(noir && IBLIS_LookCount() >= 10);
    IBLIS_LookSet(-1);
    IBLIS_SDL_Close();
    SDL_DestroyWindow(window);
    SDL_Quit();
}
