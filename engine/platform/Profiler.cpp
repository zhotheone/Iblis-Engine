// Iblis Engine: the frame profiler (docs/ENGINE_PROFILER.md). -perf shows where each frame's time goes, over the
// picture and in IblisPerf.txt beside the exe. Without it every function here returns at once.
//
// One section is timed at a time: entering one stops the one around it, so the sections add up to the whole.

#include <SDL3/SDL.h>

#include <cstring>
#include <string>

extern "C" const char* IBLIS_CommandLine();

namespace
{
// The numbers the game's patches pass (engine/patches/0682-profiler.patch)
enum { kIdle, kServer, kNetwork, kClient, kWorld, kPanels, kVideo, kPresent, kFiles, kSections };
const char* const kNames[kSections] = { "idle", "server", "network", "client", "world", "panels", "video", "present", "files" };
const Uint64 kSlowNs = SDL_MS_TO_NS(60);   // the game draws every 40 ms
const Uint64 kLogNs = SDL_NS_PER_SECOND * 5;

struct Totals
{
    Uint64 aSum[kSections] = {}, aWorst[kSections] = {};
    Uint64 nWorst = 0, nStart = 0;
    int nShown = 0, nGame = 0, nSlow = 0;
};

SDL_ThreadID gnThread;   // the thread that presents; the sound and file threads' reads aren't the frame's
int gnSection, gnLevel;
bool gbGameFrame;
Uint64 gnSince, gnFrameStart, gaFrame[kSections];
Uint64 gaPass[kSections];   // gaFrame as the game loop's last pass left it
Totals gtScreen, gtLog;
std::string gsLog;
char gszLines[3][160];

bool On()
{
    static const bool bOn = [] {
        for (const char* p = IBLIS_CommandLine(); p && (p = std::strstr(p, "-perf")) != nullptr; p += 5)
            if ((p == IBLIS_CommandLine() || p[-1] == ' ' || p[-1] == '\t') && (!p[5] || p[5] == ' ' || p[5] == '\t'))
                return true;
        return false;
    }();
    return bOn;
}

double Ms(Uint64 nNs)
{
    return nNs / 1e6;
}

void Switch(int nSection, Uint64 nNow)
{
    gaFrame[gnSection] += nNow - gnSince;
    gnSince = nNow;
    gnSection = nSection;
}

void Add(Totals& t, Uint64 nFrame)
{
    for (int i = 0; i < kSections; ++i)
    {
        t.aSum[i] += gaFrame[i];
        t.aWorst[i] = SDL_max(t.aWorst[i], gaFrame[i]);
    }
    t.nWorst = SDL_max(t.nWorst, nFrame);
    ++t.nShown;
    t.nGame += gbGameFrame;
    t.nSlow += nFrame > kSlowNs;
}

void Log(const char* szFormat, ...)
{
    char szText[256];
    va_list args;
    va_start(args, szFormat);
    SDL_vsnprintf(szText, sizeof(szText), szFormat, args);
    va_end(args);
    gsLog += szText;
}

void WriteLog()
{
    static SDL_IOStream* spFile = [] {
        const char* szBase = SDL_GetBasePath();
        return SDL_IOFromFile((std::string(szBase ? szBase : "") + "IblisPerf.txt").c_str(), "w");
    }();
    if (spFile)
    {
        SDL_WriteIO(spFile, gsLog.data(), gsLog.size());
        SDL_FlushIO(spFile);
    }
    gsLog.clear();
}
}

// Starts timing a section and returns the one it interrupts, to be entered again after it.
extern "C" int IBLIS_PerfEnter(int nSection)
{
    if (!On() || !gnThread || gnThread != SDL_GetCurrentThreadID())
        return kIdle;
    const int nOld = gnSection;
    Switch(nSection, SDL_GetTicksNS());
    return nOld;
}

// The game loop ends a pass. It doesn't sleep between ticks but goes round, yielding to other programs: a pass that
// had no tick to run and was short is that waiting, and counts as idle.
extern "C" void IBLIS_PerfPass(int bWorked)
{
    if (!On() || !gnThread)
        return;
    Switch(gnSection, SDL_GetTicksNS());
    Uint64 nPass = 0;
    for (int i = kServer; i < kSections; ++i)
        nPass += gaFrame[i] - gaPass[i];
    if (!bWorked && nPass < SDL_NS_PER_MS)
    {
        gaFrame[kIdle] += nPass;
        SDL_memcpy(gaFrame + kServer, gaPass + kServer, sizeof(gaFrame) - sizeof(gaFrame[0]));
    }
    SDL_memcpy(gaPass, gaFrame, sizeof(gaPass));
}

// The game draws a frame of its own (not a repeat of the last one for VSync), in this level.
extern "C" void IBLIS_PerfGameFrame(int nLevel)
{
    gbGameFrame = true;
    gnLevel = nLevel;
}

// A frame is on the screen: the time since the one before it is counted, and logged when it was long.
extern "C" void IBLIS_PerfPresented()
{
    if (!On())
        return;
    const Uint64 nNow = SDL_GetTicksNS();
    if (!gnThread)
    {
        gnThread = SDL_GetCurrentThreadID();
        gnSince = gnFrameStart = gtScreen.nStart = gtLog.nStart = nNow;
        return;
    }
    Switch(gnSection, nNow);
    const Uint64 nFrame = nNow - gnFrameStart;
    Add(gtScreen, nFrame);
    Add(gtLog, nFrame);
    if (nFrame > kSlowNs)
    {
        Log("%9.2f s  slow frame %.0f ms, level %d:", nNow / 1e9, Ms(nFrame), gnLevel);
        for (int i = 0; i < kSections; ++i)
            if (gaFrame[i] >= SDL_NS_PER_MS)
                Log(" %s %.0f", kNames[i], Ms(gaFrame[i]));
        Log("\n");
    }

    if (nNow - gtScreen.nStart >= SDL_NS_PER_SECOND)
    {
        const Totals& t = gtScreen;
        const double fSeconds = (nNow - t.nStart) / 1e9;
        SDL_snprintf(gszLines[0], sizeof(gszLines[0]), "game %.0f fps, shown %.0f, longest %.0f ms, slow %d", t.nGame / fSeconds,
            t.nShown / fSeconds, Ms(t.nWorst), t.nSlow);
        for (int nLine = 1; nLine < 3; ++nLine)   // each section's longest time in one frame
        {
            gszLines[nLine][0] = 0;
            for (int i = nLine == 1 ? kServer : kPanels; i < (nLine == 1 ? int(kPanels) : int(kSections)); ++i)
            {
                const size_t n = SDL_strlen(gszLines[nLine]);
                SDL_snprintf(gszLines[nLine] + n, sizeof(gszLines[nLine]) - n, "%s %.1f  ", kNames[i], Ms(t.aWorst[i]));
            }
        }
        gtScreen = Totals();
        gtScreen.nStart = nNow;
    }
    if (nNow - gtLog.nStart >= kLogNs)
    {
        const Totals& t = gtLog;
        const double fSeconds = (nNow - t.nStart) / 1e9;
        Log("%9.2f s  level %d, game %.1f fps, shown %.1f, longest %.0f ms, slow %d; ms a second/longest:", nNow / 1e9, gnLevel,
            t.nGame / fSeconds, t.nShown / fSeconds, Ms(t.nWorst), t.nSlow);
        for (int i = kServer; i < kSections; ++i)
            Log(" %s %.0f/%.1f", kNames[i], Ms(t.aSum[i]) / fSeconds, Ms(t.aWorst[i]));
        Log("\n");
        WriteLog();
        gtLog = Totals();
        gtLog.nStart = nNow;
    }
    SDL_memset(gaFrame, 0, sizeof(gaFrame));
    SDL_memset(gaPass, 0, sizeof(gaPass));
    gbGameFrame = false;
    gnFrameStart = nNow;
}

extern "C" void IBLIS_PerfDraw(SDL_Renderer* pRenderer)
{
    if (!On() || !gszLines[0][0])
        return;
    int nWidth = 0, nHeight = 0;
    SDL_GetCurrentRenderOutputSize(pRenderer, &nWidth, &nHeight);
    const float fScale = float(SDL_max(1, nHeight / 720));
    float fOldX, fOldY;
    SDL_GetRenderScale(pRenderer, &fOldX, &fOldY);
    SDL_SetRenderScale(pRenderer, fScale, fScale);
    const SDL_FRect tBack = { 4, 4, 440, 38 };
    SDL_SetRenderDrawColor(pRenderer, 0, 0, 0, 255);
    SDL_RenderFillRect(pRenderer, &tBack);
    SDL_SetRenderDrawColor(pRenderer, 255, 255, 255, 255);
    for (int i = 0; i < 3; ++i)
        SDL_RenderDebugText(pRenderer, 8, 8 + 11.0f * i, gszLines[i]);
    SDL_SetRenderScale(pRenderer, fOldX, fOldY);
}
