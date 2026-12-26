// Link with the Linux game objects instead of entry.o and run beside these fixtures:
// Mods/grail (its manifest has "chronicle": {"holyGrail": true}), Profiles/Valid.txt (grail), Profiles/Broken.txt (grail then missing).
// Run once each with the argument Absent, Broken and Valid. State loads once per process.
#include <cassert>
#include <string>

extern "C" {
extern std::string gsIblisCommandLine;
const char* IBLIS_ModProfile();
int IBLIS_HolyGrail();
int IBLIS_ModMenuAvailable();
int IBLIS_ModMenuOpen();
int IBLIS_ModMenuProfile();
const char* IBLIS_ModMenuProfileName(int);
const char* IBLIS_ModMenuStatus();
int IBLIS_ModMenuRowState(int);
int IBLIS_ModMenuToggle(int);
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const std::string profile = argv[1];
    gsIblisCommandLine = "Game -profile " + profile;
    const bool valid = profile == "Valid";
    assert(IBLIS_ModProfile() == (valid ? profile : std::string()));
    assert(IBLIS_HolyGrail() == valid);
    assert(IBLIS_ModMenuAvailable());
    IBLIS_ModMenuOpen();
    const int selected = IBLIS_ModMenuProfile();
    if (profile == "Absent")
        assert(selected == 0);
    else
        assert(IBLIS_ModMenuProfileName(selected) == profile);
    if (profile == "Broken")
    {
        assert(*IBLIS_ModMenuStatus());
        assert(IBLIS_ModMenuRowState(1) == 3);
        IBLIS_ModMenuToggle(1);
    }
    assert(!*IBLIS_ModMenuStatus());
}
