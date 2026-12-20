// The Linux build's program entry (docs/LINUX.md): Windows' command line made from the arguments, then the game's
// WinMain. (A separate file: the replay runner has its own main.)
#include "win32_internal.h"

#ifdef __ANDROID__
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <string>

extern "C" {
extern std::string gsIblisCommandLine;
int WinMain(void* hInstance, void* hPrevInstance, char* szCmdLine, int nShow);
HMODULE GetModuleHandleA(LPCSTR);
}

int main(int argc, char** argv)
{
#ifdef __ANDROID__
    // Android: prefer /sdcard/IblisEngine (user-accessible in any file manager once All Files Access is granted),
    // falling back to the app's external or internal storage directory.
    std::string sDataDir;
    const char* kSharedDir = "/sdcard/IblisEngine";
    mkdir(kSharedDir, 0755);
    if (access(kSharedDir, R_OK | W_OK) == 0)
    {
        sDataDir = kSharedDir;
    }
    else
    {
        const char* szDir = SDL_GetAndroidExternalStoragePath();
        if (!szDir || !*szDir)
            szDir = SDL_GetAndroidInternalStoragePath();
        if (szDir && *szDir)
            sDataDir = szDir;
    }
    if (!sDataDir.empty())
    {
        mkdir(sDataDir.c_str(), 0755);
        chdir(sDataDir.c_str());
        setenv("IBLIS_DATA_DIR", sDataDir.c_str(), 1);
        std::string sReg = sDataDir + "/registry.txt";
        setenv("IBLIS_REGISTRY", sReg.c_str(), 0);
    }
    // We handle touch-to-mouse conversion ourselves in window.cpp / TouchControls.cpp so touches on
    // the virtual thumbstick and skill buttons never leak through as world clicks.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
#endif
    // GetCommandLineA: the program's Windows path, quoted, then its arguments as given
    char a[MAX_PATH];
    GetModuleFileNameA(nullptr, a, sizeof(a));
    std::string sArgs;
    for (int i = 1; i < argc; ++i)
    {
        sArgs += (i > 1 ? " " : "");
        sArgs += argv[i];
    }
#ifdef __ANDROID__
    if (sArgs.find("-controller") == std::string::npos)
        sArgs += (sArgs.empty() ? "" : " ") + std::string("-controller -autogold");
#endif
    gsIblisCommandLine = std::string("\"") + a + "\"" + (sArgs.empty() ? "" : " " + sArgs);
    static std::string gsArgs;
    gsArgs = sArgs;
    return WinMain(GetModuleHandleA(nullptr), nullptr, &gsArgs[0], 1);
}
