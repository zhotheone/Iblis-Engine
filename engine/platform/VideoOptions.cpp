// Engine options for the renderer opened by Iblis-64's SDL presenter.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <SDL3/SDL.h>

static SDL_Window* VideoWindow(void* hWnd)
{
#ifdef __linux__
    SDL_Window* window = IblisWin_SdlWindow(static_cast<HWND>(hWnd));
#else
    SDL_Window* window = nullptr;
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    for (int i = 0; i < count; ++i)
    {
        if (SDL_GetPointerProperty(SDL_GetWindowProperties(windows[i]), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr) == hWnd)
        {
            window = windows[i];
            break;
        }
    }
    SDL_free(windows);
#endif
    return window;
}

extern "C" int IBLIS_SetDisplay(void* hWnd, int framed, int width, int height)
{
    SDL_Window* window = VideoWindow(hWnd);
    SDL_Rect old, bounds;
    if (!window || !SDL_GetWindowPosition(window, &old.x, &old.y) ||
        !SDL_GetWindowSize(window, &old.w, &old.h) ||
        !SDL_GetDisplayBounds(SDL_GetDisplayForWindow(window), &bounds))
        return 0;

    // Fullscreen and borderless both cover the desktop without changing its video mode.
    const bool bordered = !(SDL_GetWindowFlags(window) & SDL_WINDOW_BORDERLESS);
    const int w = framed ? width : bounds.w;
    const int h = framed ? height : bounds.h;
    if ((bordered == !!framed || SDL_SetWindowBordered(window, framed != 0)) &&
        SDL_SetWindowSize(window, w, h) &&
        SDL_SetWindowPosition(window, bounds.x + (bounds.w - w) / 2, bounds.y + (bounds.h - h) / 2))
        return 1;

    SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO, "Could not change display mode: %s", SDL_GetError());
    SDL_SetWindowBordered(window, bordered);
    SDL_SetWindowSize(window, old.w, old.h);
    SDL_SetWindowPosition(window, old.x, old.y);
    return 0;
}

extern "C" int IBLIS_SetVSync(void* hWnd, int enabled)
{
    SDL_Window* window = VideoWindow(hWnd);
    // One refresh interval on the current display. The game's tick clock stays independent.
    SDL_Renderer* renderer = window ? SDL_GetRenderer(window) : nullptr;
    if (renderer && SDL_SetRenderVSync(renderer, enabled ? 1 : SDL_RENDERER_VSYNC_DISABLED))
        return 1;
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Could not set VSync: %s", SDL_GetError());
    return 0;
}
