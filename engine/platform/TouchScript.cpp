// Iblis Engine: -testtouch FILE (a test switch, docs/TOUCH.md), as -testpad is for the gamepad: plays finger
// events and saves screenshots, so the touch interface is checked without a phone. One step a line, each run MS
// milliseconds after the one before; X and Y are fractions of the screen:
//     MS tap X Y | MS down X Y | MS move X Y | MS up X Y | MS key VK | MS text WORD | MS shot FILE.bmp | MS quit
//     MS down2 X Y | MS move2 X Y | MS up2 X Y      the same with a second finger
//     MS wait KEY[:INDEX]      until the interface's model holds that value (TouchUi.h), 20 s at most
//     MS wait interact KIND    until the context button offers that kind (1 talk, 2 use, ...)
#include "TouchUi.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" const char* IBLIS_CommandLine();
extern "C" void IBLIS_PadKey(int nVirtualKey, int bDown);

int TouchInteractKind();   // TouchControls.cpp

namespace
{
struct Step
{
    int nMs;
    std::string sWhat, sA, sB;
};
std::vector<Step> gaSteps;
size_t gnStep;
Uint64 gnLast;
bool gbLoaded;

void Load()
{
    gbLoaded = true;
    const char* p = std::strstr(IBLIS_CommandLine(), "-testtouch ");
    char szPath[512] = {};
    if (!p || std::sscanf(p + 11, "%511s", szPath) != 1)
        return;
    FILE* pFile = std::fopen(szPath, "r");
    if (!pFile)
        return;
    char szLine[1024];
    while (std::fgets(szLine, sizeof(szLine), pFile))
    {
        char szWhat[32] = {}, szA[512] = {}, szB[64] = {};
        int nMs = 0;
        if (std::sscanf(szLine, "%d %31s %511s %63s", &nMs, szWhat, szA, szB) >= 2)
            gaSteps.push_back({ nMs, szWhat, szA, szB });
    }
    std::fclose(pFile);
}

void Finger(Uint32 nType, float x, float y, int nFinger)
{
    SDL_Event e = {};
    e.type = nType;
    e.tfinger.touchID = 1;
    e.tfinger.fingerID = nFinger;
    e.tfinger.x = x;
    e.tfinger.y = y;
    SDL_PushEvent(&e);
}
}

// Once a present, before the frame is shown.
void TouchScriptStep(SDL_Renderer* pRenderer)
{
    if (!gbLoaded)
        Load();
    const Uint64 nNow = SDL_GetTicks();
    if (gnStep >= gaSteps.size() || nNow - gnLast < static_cast<Uint64>(gaSteps[gnStep].nMs))
        return;
    // "wait KEY[:INDEX]" stays until the game reports that value (TouchUi.cpp's), or "interact" (1 talk, 2 use, 3 take)
    // with the kind in its second word; after 20 seconds it goes on regardless
    if (gaSteps[gnStep].sWhat == "wait" && nNow - gnLast < 20000)
    {
        const std::string& k = gaSteps[gnStep].sA;
        const size_t nColon = k.find(':');
        const int n = k == "interact" ? TouchInteractKind() == std::atoi(gaSteps[gnStep].sB.c_str())
                                      : touchui::Int(k.substr(0, nColon).c_str(), nColon == k.npos ? 0 : std::atoi(k.c_str() + nColon + 1));
        if (!n)
            return;
    }
    gnLast = nNow;
    const Step& t = gaSteps[gnStep++];
    const float x = static_cast<float>(std::atof(t.sA.c_str())), y = static_cast<float>(std::atof(t.sB.c_str()));
    const int nFinger = t.sWhat.back() == '2' ? 2 : 1;
    const std::string sDoes = nFinger == 2 ? t.sWhat.substr(0, t.sWhat.size() - 1) : t.sWhat;
    if (sDoes == "tap" || sDoes == "down")
        Finger(SDL_EVENT_FINGER_DOWN, x, y, nFinger);
    if (sDoes == "move")
        Finger(SDL_EVENT_FINGER_MOTION, x, y, nFinger);
    if (sDoes == "tap" || sDoes == "up")
        Finger(SDL_EVENT_FINGER_UP, x, y, nFinger);
    if (t.sWhat == "key")
    {
        IBLIS_PadKey(std::atoi(t.sA.c_str()), 1);
        IBLIS_PadKey(std::atoi(t.sA.c_str()), 0);
    }
    if (t.sWhat == "text")
    {
        static std::string s;
        s = t.sA;
        SDL_Event e = {};
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.windowID = SDL_GetWindowID(SDL_GetRenderWindow(pRenderer));
        e.text.text = s.c_str();
        SDL_PushEvent(&e);
    }
    if (t.sWhat == "shot")
        if (SDL_Surface* pSurface = SDL_RenderReadPixels(pRenderer, nullptr))
        {
            SDL_SaveBMP(pSurface, t.sA.c_str());
            SDL_DestroySurface(pSurface);
        }
    if (t.sWhat == "quit")
        std::_Exit(0);
}
