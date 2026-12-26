// The frame profiler (engine/platform/Profiler.cpp): time goes to the section it was spent in, a short pass of the game
// loop without work counts as idle, and a slow frame is logged. Built with SDL 3 and Profiler.cpp alone:
//     clang++ -std=c++17 -ISDL3/include tests/profiler_test.cpp engine/platform/Profiler.cpp SDL3/lib/libSDL3.a -ldl -lm
// It takes 6 seconds (the log is written every 5) and saves the overlay as profiler_test.bmp.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <string>

extern "C" const char* IBLIS_CommandLine() { return "Game -perf"; }
extern "C" int IBLIS_PerfEnter(int nSection);
extern "C" void IBLIS_PerfPass(int bWorked);
extern "C" void IBLIS_PerfGameFrame(int nLevel);
extern "C" void IBLIS_PerfPresented();
extern "C" void IBLIS_PerfDraw(SDL_Renderer* pRenderer);

static int gnFailed;

static void Check(bool bOk, const char* szWhat)
{
    std::printf("%s %s\n", bOk ? "ok  " : "FAIL", szWhat);
    gnFailed += !bOk;
}

int main()
{
    IBLIS_PerfPresented();
    for (int i = 0; i < 145; ++i)
    {
        const int nOld = IBLIS_PerfEnter(1);
        SDL_DelayPrecise(SDL_MS_TO_NS(i == 20 ? 90 : 5));
        const int nInner = IBLIS_PerfEnter(8);   // files, inside the server's time
        SDL_DelayPrecise(SDL_MS_TO_NS(2));
        IBLIS_PerfEnter(nInner);
        IBLIS_PerfEnter(nOld);
        IBLIS_PerfPass(1);
        const Uint64 nEnd = SDL_GetTicksNS() + SDL_MS_TO_NS(33);
        while (SDL_GetTicksNS() < nEnd)   // waiting for the next tick
        {
            const int n = IBLIS_PerfEnter(2);
            SDL_DelayPrecise(20000);
            IBLIS_PerfEnter(n);
            IBLIS_PerfPass(0);
        }
        IBLIS_PerfGameFrame(7);
        IBLIS_PerfPresented();
    }

    size_t nSize = 0;
    char* szLog = (char*)SDL_LoadFile((std::string(SDL_GetBasePath()) + "IblisPerf.txt").c_str(), &nSize);
    Check(szLog != nullptr, "the log is written");
    if (!szLog)
        return 1;
    std::printf("%s", szLog);
    const char* szSlow = std::strstr(szLog, "slow frame ");
    Check(szSlow && std::strstr(szSlow, "level 7: idle 3") && std::strstr(szSlow, " server 9") && std::strstr(szSlow, " files 2"), "the slow frame, with its parts");
    const char* szSum = std::strstr(szLog, "ms a second/longest:");
    double fServer = 0, fNetwork = 0, fTop = 0;
    if (szSum)
        std::sscanf(szSum, "ms a second/longest: server %lf/%lf network %lf/", &fServer, &fTop, &fNetwork);
    Check(fServer > 100 && fServer < 180, "the server's time a second");
    Check(szSum && fNetwork < 10, "waiting isn't the network's time");

    SDL_Surface* pSurface = SDL_CreateSurface(1920, 1080, SDL_PIXELFORMAT_XRGB8888);
    SDL_Renderer* pRenderer = SDL_CreateSoftwareRenderer(pSurface);
    SDL_SetRenderDrawColor(pRenderer, 40, 70, 40, 255);
    SDL_RenderClear(pRenderer);
    IBLIS_PerfDraw(pRenderer);
    SDL_RenderPresent(pRenderer);
    SDL_SaveBMP(pSurface, "profiler_test.bmp");
    return gnFailed != 0;
}
