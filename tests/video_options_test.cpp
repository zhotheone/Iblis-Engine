// Linux smoke test with SDL_VIDEODRIVER=dummy and the same SDL as tools/linux_build.sh.
// Compile with VideoOptions.cpp and SdlVideo.cpp, using engine/platform/linux/include.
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
extern "C" SDL_Window* IblisWin_SdlWindow(void* window)
{
    return static_cast<SDL_Window*>(window);
}

int main()
{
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
    IBLIS_SDL_Close();
    SDL_DestroyWindow(window);
    SDL_Quit();
}
