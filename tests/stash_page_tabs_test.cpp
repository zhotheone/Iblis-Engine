// A mod's "stashPageTabs" (engine/patches/0662) and the better-diablo mod's stash.
// MSVC x64: compile /std:c++17 /EHsc /MT and link with the game's Release objects and libraries, /SUBSYSTEM:CONSOLE.
// Run it from the repository's root.
#undef NDEBUG
#include <cassert>
#include "../engine/platform/Mods.cpp"

int main()
{
    assert(!IBLIS_ModStashPageTabs() && !IBLIS_ModSharedStashPages());
    auto pMod = std::make_unique<Mod>();
    pMod->sId = "better-diablo";
    pMod->sPath = "Mods/better-diablo/";
    ReadManifest(*pMod);
    const_cast<ModState&>(State()).aMods.push_back(std::move(pMod));
    assert(IBLIS_ModStashPageTabs() && IBLIS_ModSharedStashPages() == 9);
    return 0;
}
