// Link with the Windows Game Release objects and libraries as a console program.
// Run once without mods, then with -profile Journal (test-ui and its built DLL).
#include "../engine/include/IblisModApi.h"
#include <cassert>
#include <cstring>

extern int gnScreenWidth, gnScreenHeight;
extern "C" const char* IBLIS_ModProfile();
extern "C" IblisUiScreenFn IBLIS_ModScreenForKey(int, int*);
extern "C" int IBLIS_ModScreenKey(int, int);
extern "C" int IBLIS_ScreenOpen();
extern "C" int IBLIS_ScreenUnderMouse(int, int);
extern "C" int IBLIS_ChronicleScreenClick(int, int);

int main(int argc, char**)
{
    const bool active = argc > 1;
    assert(!strcmp(IBLIS_ModProfile(), active ? "Journal" : ""));
    assert(!IBLIS_ScreenOpen() && !IBLIS_ModScreenKey('K', 0));
    int panel = 7;
    assert(!IBLIS_ModScreenForKey('O', &panel) && !IBLIS_ModScreenKey('Q', 1) && panel == 7);
    assert((IBLIS_ModScreenForKey('L', &panel) != nullptr) == active && panel == (active ? 0 : 7));
    assert((IBLIS_ModScreenForKey('K', &panel) != nullptr) == active && panel == (active ? 1 : 7));
    assert((IBLIS_ModScreenKey('L', 1) != 0) == active);
    if (!active)
        return 0;
    gnScreenWidth = 800;
    gnScreenHeight = 600;
    // the stone screen: 640x476 at 80, 12, with a close button of its own
    assert(IBLIS_ScreenOpen() && IBLIS_ScreenUnderMouse(80, 12));
    assert(!IBLIS_ScreenUnderMouse(720, 12) && !IBLIS_ChronicleScreenClick(79, 12));
    assert(IBLIS_ChronicleScreenClick(700, 30) && !IBLIS_ScreenOpen());
    // the framed panel: 320x502 at 295, 25; the tabs' side is the world's until tabs are drawn there
    assert(IBLIS_ModScreenKey('K', 1) && IBLIS_ScreenUnderMouse(295, 25) && IBLIS_ScreenUnderMouse(614, 526));
    assert(!IBLIS_ScreenUnderMouse(615, 25) && !IBLIS_ScreenUnderMouse(295, 527) && !IBLIS_ScreenUnderMouse(290, 60));
    assert(IBLIS_ChronicleScreenClick(600, 30) && IBLIS_ScreenOpen());
    // one shortcut takes the other's place, and closes itself
    assert(IBLIS_ModScreenKey('L', 1) && IBLIS_ScreenUnderMouse(80, 12));
    assert(IBLIS_ModScreenKey('L', 1) && !IBLIS_ScreenOpen());
    assert(IBLIS_ModScreenKey('K', 1) && IBLIS_ModScreenKey(27, 0) && !IBLIS_ScreenOpen());
}
