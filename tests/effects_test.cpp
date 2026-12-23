// The Ctrl+O screen's effects on a real OpenGL context: each preset of the Shaders folder beside the program compiles,
// and gives the picture it was given, upright and enlarged; FXAA and the sharpening keep a flat picture and change an
// edge; an SDL drawing after them is as before them. Built with Effects.cpp, Portable.cpp and the platform layer's Win32 calls, and
// run with SDL_RENDER_DRIVER=opengl or opengles2 (docs/ENGINE_EFFECTS.md, "What was checked").
#include "../engine/platform/Effects.cpp"

extern "C" int IBLIS_TouchEnabled() { return 0; }

static int gnFailed;
static void Check(bool b, const char* szWhat)
{
    if (!b)
        ++gnFailed;
    if (!b)
        std::printf("FAILED %s %s\n", szWhat, gsStatus.c_str());
}

static const int kWidth = 160, kHeight = 120, kScreenWidth = 480, kScreenHeight = 360;

static std::vector<int> Read(SDL_Renderer* r, const char* szFile)
{
    std::vector<int> a;
    SDL_Surface* p = SDL_RenderReadPixels(r, nullptr);
    if (!p)
        return a;
    if (szFile)
        SDL_SavePNG(p, szFile);
    for (int y = 0; y < p->h; ++y)
        for (int x = 0; x < p->w; ++x)
        {
            Uint8 c[3];
            SDL_ReadSurfacePixel(p, x, y, &c[0], &c[1], &c[2], nullptr);
            a.insert(a.end(), c, c + 3);
        }
    SDL_DestroySurface(p);
    return a;
}

static double Differ(const std::vector<int>& a, const std::vector<int>& b)
{
    double f = 0;
    if (a.size() != b.size() || a.empty())
        return 999;
    for (size_t i = 0; i < a.size(); ++i)
        f += std::abs(a[i] - b[i]);
    return f / a.size();
}

int main(int argc, char** argv)
{
    if (!SDL_Init(SDL_INIT_VIDEO))
        return std::printf("no video: %s\n", SDL_GetError()), 2;
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_WARN);   // a shader's own errors
#ifdef _WIN32
    // as SdlVideo.cpp has it: SDL around a window that isn't its own
    WNDCLASSA tClass = {};
    tClass.lpfnWndProc = DefWindowProcA;
    tClass.lpszClassName = "effects";
    RegisterClassA(&tClass);
    SDL_PropertiesID nProps = SDL_CreateProperties();
    SDL_SetPointerProperty(nProps, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER,
        CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "effects", "", WS_POPUP, 0, 0, kScreenWidth, kScreenHeight, nullptr, nullptr, nullptr, nullptr));
    SDL_SetBooleanProperty(nProps, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
    SDL_Window* pWindow = SDL_CreateWindowWithProperties(nProps);
#else
    SDL_Window* pWindow = SDL_CreateWindow("effects", kScreenWidth, kScreenHeight, SDL_WINDOW_HIDDEN);
#endif
    SDL_Renderer* r = pWindow ? SDL_CreateRenderer(pWindow, SDL_GetHint(SDL_HINT_RENDER_DRIVER) ? nullptr : "opengl") : nullptr;
    if (!r || !Ready(r))
        return std::printf("no OpenGL: %s\n", SDL_GetError()), 2;
    std::printf("%s, %s, GLSL %d\n", SDL_GetRendererName(r), reinterpret_cast<const char*>(gl.GetString(GL_VERSION)), gnGlVersion);
    // red to the right, green down, a white block at the top left, a dark disc: no two sides alike
    std::vector<Uint32> aPixels(kWidth * kHeight);
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x)
            aPixels[y * kWidth + x] = x < 40 && y < 24 ? 0xFFFFFFFF : (x - 100) * (x - 100) + (y - 70) * (y - 70) < 900 ? 0xFF101040 :
                0xFF000040u | static_cast<Uint32>(x * 200 / kWidth) << 16 | static_cast<Uint32>(y * 200 / kHeight) << 8;
    SDL_Texture* pScene = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, kWidth, kHeight);
    SDL_UpdateTexture(pScene, nullptr, aPixels.data(), kWidth * 4);
    const SDL_FRect tAll = { 0, 0, kScreenWidth, kScreenHeight };
    gbLoaded = true;   // not the player's own settings, and nothing kept
    std::memset(gaValues, 0, sizeof(gaValues));
    const auto Frame = [&](const char* szFile)
    {
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        IBLIS_FxBegin(r);
        const int bUpscaled = IBLIS_FxUpscale(r, pScene, &tAll);
        if (!bUpscaled)
            SDL_RenderTexture(r, pScene, nullptr, &tAll);
        IBLIS_FxEnd(r);
        // SDL draws on: a green square in the corner
        const SDL_FRect tCorner = { kScreenWidth - 20, 0, 20, 20 };
        SDL_SetRenderDrawColor(r, 0, 255, 0, 255);
        SDL_RenderFillRect(r, &tCorner);
        const std::vector<int> a = Read(r, szFile);
        SDL_RenderPresent(r);
        const int* p = a.size() ? &a[(5 * kScreenWidth + kScreenWidth - 10) * 3] : nullptr;
        Check(p && p[0] < 3 && p[1] > 252 && p[2] < 3, "drawing after the effects");
        return a;
    };
    const std::vector<int> aPlain = Frame(nullptr);
    Check(!Presets().empty(), "presets found");
    for (const std::string& s : Presets())
    {
        gsPreset = s;
        gsStatus.clear();
        const std::string sFile = argc > 1 ? std::string(argv[1]) + "/" + s.substr(s.find_last_of('\\') + 1) + ".png" : "";
        Frame(nullptr);
        const std::vector<int> a = Frame(sFile.empty() ? nullptr : sFile.c_str());
        const double f = Differ(a, aPlain);
        const bool bCrt = s.find("crt") != std::string::npos;   // these darken the lines between the rows
        std::printf("%-50s %.1f %s\n", s.c_str(), f, gsStatus.c_str());
        Check(gsStatus.empty() && f > 0.01 && f < (bCrt ? 60 : 12), s.c_str());
    }
    gsPreset.clear();
    gaValues[FX_FXAA] = 3;
    double f = Differ(Frame(nullptr), aPlain);
    Check(f > 0.01 && f < 3, "FXAA");
    gaValues[FX_FXAA] = 0;
    gaValues[FX_SHARPEN] = 50, gaValues[FX_SHARPEN_LIMIT] = 35, gaValues[FX_SHARPEN_RADIUS] = 10;
    f = Differ(Frame(nullptr), aPlain);
    Check(f > 0.01 && f < 3, "sharpen");
    gaValues[FX_SHARPEN] = 0;
    Check(Differ(Frame(nullptr), aPlain) == 0, "all off is the plain picture");
    std::printf("%d failed\n", gnFailed);
    return gnFailed != 0;
}
