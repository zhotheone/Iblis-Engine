// Smooth motion (docs/ENGINE_SMOOTH.md; engine/patches/0692).
//
// The game steps its world 25 times a second and draws it once a step. This draws it again between steps, as often as
// the screen can show it, with every moving unit, and the view that follows the player, part of the way to where it
// will be at the next step. The steps themselves, and everything that reads a position outside drawing, are untouched.
//
// Motion "Predicted": a unit on a path is led along that path, as far as it went in the last step, so it is shown where
// it is and not a step late. "Smooth": it is shown on its way to where the last step put it, up to 40 ms late, and never
// anywhere it hasn't been. Either way the shown position never jumps: a new step bends the way from where it is shown.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

extern "C" int IBLIS_SDL_Requested();
int IBLIS_VideoValue(int option);   // D2Gfx/SRC/Window.cpp
int IBLIS_VSyncActive();

namespace
{
const int kOptionRate = 4, kOptionMotion = 5;   // IBLIS_FRAMERATE and IBLIS_MOTION (Source/Include/IblisPlatform.h)
enum { kPredicted, kSmooth, kOff };

const std::int64_t kMs = 1000000, kStep = 40 * kMs;   // the game's step
const double kJump = 160;                             // pixels in a step past which a unit was moved, not walked

struct Point
{
    double x, y;
};

struct Track
{
    unsigned int nType, nId, nTick, nSeen;
    Point tFrom, tTo;           // where it was shown at nStart, where it is to be at nEnd; in client pixels
    Point tGame;                // where the last step put it, in subtiles
    std::int64_t nStart, nEnd;
    double dSpeed;              // subtiles in a whole step
};

std::unordered_map<const void*, Track> gaTracks;
unsigned int gnTick, gnFrame;
std::int64_t gnTickTime;    // when the last step was due, by its own steady beat
std::int64_t gnNow;         // the frame being drawn: one time for all of it
std::int64_t gnNextDue, gnBegan, gnCost;
bool gbExtra, gbPaced;
thread_local bool gbDrawing;   // the server's threads ask for positions too

std::int64_t Now()
{
    return static_cast<std::int64_t>(SDL_GetTicksNS());
}

Point ToClient(Point t)
{
    return { 16 * (t.x - t.y), 8 * (t.x + t.y) };
}

Point At(const Track& t, std::int64_t nTime)
{
    // a late step is waited for a little further along the same way, then standing
    const double f = std::clamp(static_cast<double>(nTime - t.nStart) / static_cast<double>(t.nEnd - t.nStart), 0.0, 1.2);
    return { t.tFrom.x + (t.tTo.x - t.tFrom.x) * f, t.tFrom.y + (t.tTo.y - t.tFrom.y) * f };
}

// The display's refresh interval, asked for once a second: the window may be moved to another.
std::int64_t Refresh()
{
    static std::int64_t snAsked, snInterval = kMs * 1000 / 60;
    const std::int64_t nNow = Now();
    if (!snAsked || nNow - snAsked > 1000 * kMs)
    {
        snAsked = nNow;
        int nWindows = 0;
        SDL_Window** ppWindows = SDL_GetWindows(&nWindows);
        const SDL_DisplayMode* pMode = nWindows ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(ppWindows[0])) : nullptr;
        SDL_free(ppWindows);
        if (pMode && pMode->refresh_rate >= 20)
            snInterval = static_cast<std::int64_t>(1e9 / pMode->refresh_rate);
    }
    return snInterval;
}
}

extern "C" int IBLIS_SmoothActive()
{
    return IBLIS_SDL_Requested() && IBLIS_VideoValue(kOptionMotion) != kOff;
}

// The game has made a step.
extern "C" void IBLIS_SmoothTick()
{
    // The step is noticed late by up to a frame, differently each time. Its beat is 40 ms: follow that, and its drift slowly
    const std::int64_t nNow = Now(), nOff = nNow - (gnTickTime + kStep);
    gnTickTime = std::abs(nOff) > 30 * kMs ? nNow : gnTickTime + kStep + nOff / 10;
    ++gnTick;
    if (gaTracks.size() > 512)
        for (auto it = gaTracks.begin(); it != gaTracks.end();)
            it = gnTick - it->second.nSeen > 50 ? gaTracks.erase(it) : std::next(it);
}

// Is it time for another frame? Waits up to a millisecond when it isn't.
extern "C" int IBLIS_SmoothDue()
{
    static const int kaRates[] = { 0, 60, 120, 0 };
    const int nRate = IBLIS_VideoValue(kOptionRate);
    const bool bVSync = IBLIS_VSyncActive() != 0;
    std::int64_t nInterval = 0;   // unlimited
    if (kaRates[nRate & 3])
        nInterval = 1000 * kMs / kaRates[nRate & 3];
    else if (nRate == 0)
        nInterval = Refresh();
    const std::int64_t nNow = Now();
    // With VSync showing a frame waits for the screen. This only holds back a driver that doesn't wait (a hidden window)
    const bool bScreen = bVSync && nRate == 0;
    const std::int64_t nSlack = bScreen ? nInterval * 3 / 4 : bVSync ? std::min(nInterval, Refresh()) / 2 : 0;
    if (nInterval && nNow + nSlack < gnNextDue)
    {
        SDL_DelayNS(static_cast<Uint64>(std::min(gnNextDue - nSlack - nNow, kMs)));
        return 0;
    }
    gnNextDue += nInterval;
    if (bScreen || gnNextDue < nNow)   // VSync keeps the beat, or this frame is too late for it: from here
        gnNextDue = nNow + nInterval;
    return 1;
}

// Whether the machine has time for frames between the steps.
extern "C" int IBLIS_SmoothAffordable()
{
    if (gnCost < 30 * kMs)
        return 1;
    gnCost -= gnCost / 200;   // try again by and by
    return 0;
}

// Around one of the frame loop's draws; bExtra: the game has made no step since the last.
extern "C" void IBLIS_SmoothBegin(int bExtra)
{
    gbExtra = bExtra != 0;
    gbPaced = true;
    gnBegan = Now();
}

extern "C" void IBLIS_SmoothEnd()
{
    gbExtra = gbPaced = false;
    gnCost += (Now() - gnBegan - gnCost) / 8;
}

extern "C" int IBLIS_SmoothExtra()
{
    return gbExtra;
}

extern "C" int IBLIS_SmoothPaced()
{
    return gbPaced;
}

// Around the drawing of the world, by whatever asked for it.
extern "C" void IBLIS_SmoothDraw(int bDrawing)
{
    gbDrawing = bDrawing && IBLIS_SmoothActive();
    if (gbDrawing)
    {
        gnNow = Now();
        ++gnFrame;
    }
}

extern "C" int IBLIS_SmoothDrawing()
{
    return gbDrawing;
}

// Where to show a unit. nGameX and nGameY: where it is, in 65536ths of a subtile; *pX and *pY: the same in the game's
// client pixels, and the answer. pPoints: the nPoints points (x, y) left of its path, 0 when it has none or stands.
extern "C" void IBLIS_SmoothPosition(const void* pPath, unsigned int nType, unsigned int nId, unsigned int nGameX,
    unsigned int nGameY, const unsigned short* pPoints, int nPoints, int* pX, int* pY)
{
    const Point tGame = { nGameX / 65536.0, nGameY / 65536.0 };
    const Point tExact = ToClient(tGame);
    if (std::abs(tExact.x - *pX) > 2 || std::abs(tExact.y - *pY) > 2)
        return;   // put somewhere else on purpose
    const auto tFound = gaTracks.try_emplace(pPath);
    Track& t = tFound.first->second;
    const unsigned int nSince = gnTick - t.nTick;
    if (tFound.second || t.nType != nType || t.nId != nId || nSince > 2)
    {
        t = { nType, nId, gnTick, gnTick, tExact, tExact, tGame, gnNow, gnNow + 1, 0 };
    }
    else if (nSince)
    {
        const double dX = tGame.x - t.tGame.x, dY = tGame.y - t.tGame.y;
        const Point tMoved = ToClient({ dX, dY });
        if (std::hypot(tMoved.x, tMoved.y) > kJump * nSince)
            t = { nType, nId, gnTick, gnTick, tExact, tExact, tGame, gnNow, gnNow + 1, 0 };
        else
        {
            Point tNext = tGame;
            if (IBLIS_VideoValue(kOptionMotion) == kPredicted)
            {
                // As far again, along its path. The game ends a step on each point of a path, losing what was left of
                // the step: a short step onto one isn't the unit's speed, and the next is not to be led past one.
                const auto Centre = [](double f) { return std::abs(f - std::floor(f) - 0.5) < 0.001; };
                const double dMoved = std::hypot(dX, dY) / nSince;
                if (dMoved > t.dSpeed || !Centre(tGame.x) || !Centre(tGame.y))
                    t.dSpeed = dMoved;
                for (int i = 0; i < nPoints; ++i)
                {
                    const double dToX = pPoints[2 * i] + 0.5 - tGame.x, dToY = pPoints[2 * i + 1] + 0.5 - tGame.y;
                    const double dTo = std::hypot(dToX, dToY);
                    if (dTo < 0.001)
                        continue;   // it stands on this one
                    const double f = std::min(1.0, t.dSpeed / dTo);
                    tNext = { tGame.x + dToX * f, tGame.y + dToY * f };
                    break;
                }
            }
            t.tFrom = At(t, gnNow);
            t.tTo = ToClient(tNext);
            t.tGame = tGame;
            t.nStart = gnNow;
            t.nEnd = std::max(gnTickTime + kStep, gnNow + 10 * kMs);
            t.nTick = gnTick;
        }
    }
    t.nSeen = gnTick;
    const Point tShown = At(t, gnNow);
    *pX = static_cast<int>(std::floor(tShown.x + 0.5));
    *pY = static_cast<int>(std::floor(tShown.y + 0.5));
}
