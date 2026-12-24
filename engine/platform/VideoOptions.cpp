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

// Save the position in SDL's primary-first list. Display IDs only last for the current session.
extern "C" int IBLIS_MonitorCount()
{
    if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO))
        return 1;
    int count = 0;
    SDL_free(SDL_GetDisplays(&count));
    return count > 0 ? count : 1;
}

static SDL_DisplayID Monitor(int index)
{
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    const SDL_DisplayID id = ids && index >= 0 && index < count ? ids[index] : 0;
    SDL_free(ids);
    return id;
}

extern "C" const char* IBLIS_MonitorName(int index)
{
    static char name[40];
    SDL_Rect bounds;
    const SDL_DisplayID id = Monitor(index);
    if (!id || !SDL_GetDisplayBounds(id, &bounds))
        return "Primary";
    SDL_snprintf(name, sizeof(name), "%d%s %dx%d", index + 1, index ? "" : " (Primary)", bounds.w, bounds.h);
    return name;
}

static bool WindowRect(SDL_DisplayID id, bool framed, int width, int height, SDL_Rect& rect)
{
    if (!id || !SDL_GetDisplayBounds(id, &rect))
        return false;
    if (framed)
    {
        SDL_Rect work;
        if (SDL_GetDisplayUsableBounds(id, &work))
            rect = work;
        width = SDL_min(width, rect.w);
        height = SDL_min(height, rect.h);
        rect.x += (rect.w - width) / 2;
        rect.y += (rect.h - height) / 2;
        rect.w = width;
        rect.h = height;
    }
    return true;
}

extern "C" int IBLIS_MonitorRect(int index, int framed, int* x, int* y, int* width, int* height)
{
    SDL_Rect rect;
    if (!WindowRect(Monitor(index), framed != 0, *width, *height, rect))
        return 0;
    *x = rect.x;
    *y = rect.y;
    *width = rect.w;
    *height = rect.h;
    return 1;
}

extern "C" int IBLIS_SetDisplay(void* hWnd, int framed, int width, int height, int monitor)
{
    SDL_Window* window = VideoWindow(hWnd);
    const SDL_DisplayID id = Monitor(monitor);
    SDL_Rect old, rect;
    if (!window || !id || !SDL_GetWindowPosition(window, &old.x, &old.y) ||
        !SDL_GetWindowSize(window, &old.w, &old.h))
        return 0;

    // Fullscreen and borderless both cover the desktop without changing its video mode.
    const bool bordered = !(SDL_GetWindowFlags(window) & SDL_WINDOW_BORDERLESS);
    if (bordered != !!framed && !SDL_SetWindowBordered(window, framed != 0))
        return 0;
    // The title bar and borders take their DPI from the monitor the window is on.
    if (framed && SDL_GetDisplayForWindow(window) != id)
    {
        const int center = SDL_WINDOWPOS_CENTERED_DISPLAY(id);
        SDL_SetWindowPosition(window, center, center);
        SDL_SyncWindow(window);
    }
    int top = 0, left = 0, bottom = 0, right = 0;
    if (framed)
        SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right);
    if (WindowRect(id, framed != 0, width + left + right, height + top + bottom, rect) &&
        SDL_SetWindowSize(window, rect.w - left - right, rect.h - top - bottom) &&
        SDL_SetWindowPosition(window, rect.x + left, rect.y + top) &&
        SDL_SyncWindow(window) && SDL_GetDisplayForWindow(window) == id)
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
