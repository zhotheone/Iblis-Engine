// engine/platform/Smooth.cpp with a made-up clock: a unit walks a path with corners, landing on each as the game does, and stops, the steps noticed late
// by a different time each, as in a game. The shown position must move evenly, without jumps, and not pass the end.
// clang++ -std=c++17 -I<SDL3's include> tests/smooth_test.cpp <SDL3's library> -o smooth_test
#include <SDL3/SDL.h>
static Uint64 gnFake = 1000000000ull;
static Uint64 FakeTicks() { return gnFake; }
static void FakeDelay(Uint64 n) { gnFake += n; }
#define SDL_GetTicksNS FakeTicks
#define SDL_DelayNS FakeDelay
#include "../engine/platform/Smooth.cpp"
#include <cstdio>

static int gnRate, gnMotion, gbVSync, gnFailed;
extern "C" int IBLIS_SDL_Requested() { return 1; }
int IBLIS_VideoValue(int option) { return option == kOptionRate ? gnRate : option == kOptionMotion ? gnMotion : 0; }
int IBLIS_VSyncActive() { return gbVSync; }

static void Check(bool b, const char* szWhat)
{
    if (!b)
        ++gnFailed;
    std::printf("%s %s\n", b ? "ok  " : "FAIL", szWhat);
}

static void Walk(int nMotion, double dRefresh)
{
    gnMotion = nMotion;
    gaTracks.clear();
    const unsigned short aPath[] = { 130, 100, 131, 101, 132, 101, 132, 120 };
    Point t = { 100.5, 100.5 };
    const double dSpeed = 0.55;   // subtiles a step: a fast run
    int nAt = 0, nSteps = 0, nUnit;
    std::int64_t nNextStep = gnFake + kStep;
    double dLastX = 0, dLastY = 0, dMost = 0, dLate = 0, dPast = 0, dBack = 0;
    int nFrames = 0, nStill = 0, nMoving = 0;
    for (int nFrame = 0; nFrame < 144 * 5; ++nFrame)
    {
        gnFake += static_cast<Uint64>(1e9 / dRefresh);
        if (static_cast<std::int64_t>(gnFake) >= nNextStep)   // noticed up to a frame late
        {
            nNextStep += kStep;
            double dLeft = nSteps++ ? dSpeed : 0;
            while (dLeft > 0 && nAt < 4)
            {
                const double dX = aPath[2 * nAt] + 0.5 - t.x, dY = aPath[2 * nAt + 1] + 0.5 - t.y, d = std::hypot(dX, dY);
                if (d <= dLeft) { t = { aPath[2 * nAt] + 0.5, aPath[2 * nAt + 1] + 0.5 }; ++nAt; dLeft = 0; }   // as the game
                else { t.x += dX / d * dLeft; t.y += dY / d * dLeft; dLeft = 0; }
            }
            IBLIS_SmoothTick();
        }
        IBLIS_SmoothDraw(1);
        const Point tReal = ToClient(t);
        int nX = static_cast<int>(tReal.x), nY = static_cast<int>(tReal.y);
        IBLIS_SmoothPosition(&nUnit, 0, 1, unsigned(t.x * 65536), unsigned(t.y * 65536), aPath + 2 * nAt, 4 - nAt, &nX, &nY);
        IBLIS_SmoothDraw(0);
        const Point tEnd = ToClient({ 132.5, 120.5 });
        dPast = std::max(dPast, nY - tEnd.y);
        if (nFrames++ > 30)
        {
            const double d = std::hypot(nX - dLastX, nY - dLastY);
            dMost = std::max(dMost, d);
            if (nAt < 3) dBack = std::max(dBack, dLastX - nX);
            if (nAt == 0) { ++nMoving; nStill += d == 0; dLate += tReal.x - nX; }
        }
        dLastX = nX; dLastY = nY;
    }
    const double dEven = dSpeed * std::hypot(16, 8) / 0.040 / dRefresh;   // pixels a frame
    std::printf("motion %d at %.0f Hz: even %.2f px a frame, most %.2f, still frames %d of %d, past the end %.1f, behind the last step %.1f px\n",
        nMotion, dRefresh, dEven, dMost, nStill, nMoving, dPast, dLate / nMoving);
    Check(nAt == 4, "the walk ends");
    Check(dBack <= 1, "not pulled back");
    Check(dMost < 2 * dEven + 1.5, "no jumps");
    Check(dPast <= 1, "not past the end");
    Check(dLastX == std::floor(ToClient(t).x + 0.5) && dLastY == std::floor(ToClient(t).y + 0.5), "stands where it is");
    Check(nMotion == kSmooth ? dLate > 0 : dLate <= 0, "Predicted isn't late, Smooth never ahead");
}

static double Rate(int nRate, int bVSync)   // frames a second the pacing lets through
{
    gnRate = nRate; gbVSync = bVSync; gnNextDue = 0;
    const Uint64 nStart = gnFake;
    int n = 0;
    while (gnFake - nStart < 1000000000ull)
        if (IBLIS_SmoothDue()) { ++n; gnFake += 2000000; }
    return n;
}

int main()
{
    Walk(kPredicted, 144); Walk(kSmooth, 144); Walk(kPredicted, 60); Walk(kSmooth, 60);
    const double d60 = Rate(1, 0), d120 = Rate(2, 0), dMax = Rate(3, 0), dScreen = Rate(0, 0);
    std::printf("paced: %.0f %.0f %.0f %.0f\n", d60, d120, dMax, dScreen);
    Check(d60 >= 59 && d60 <= 61 && d120 >= 119 && d120 <= 121, "60 and 120 without VSync");
    Check(dMax > 450 && dScreen >= 59 && dScreen <= 61, "unlimited, and the screen's (60 when unknown)");
    return gnFailed != 0;
}
