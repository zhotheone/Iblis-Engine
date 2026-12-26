// Link instead of entry.o. Run from a clean fixture with Profiles/Grail.txt listing one mod whose
// manifest has "showLevelInfo": true.
#include <cassert>
#include <string>

extern "C" {
extern std::string gsIblisCommandLine;
int IBLIS_LevelInfoModCount();
int IBLIS_ModShowItemInfo(int);
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const std::string mode = argv[1];
    assert(mode == "stock" || mode == "flag" || mode == "grail");
    gsIblisCommandLine = mode == "grail" ? "Game -profile Grail" : mode == "flag" ? "Game -levelinfo" : "Game";
    assert(IBLIS_LevelInfoModCount() == (mode == "grail" ? 1 : mode == "flag" ? 0 : -1));
    assert(IBLIS_ModShowItemInfo(0) == (mode != "stock"));
    assert(!IBLIS_ModShowItemInfo(1));
}
