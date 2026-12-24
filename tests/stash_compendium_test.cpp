// A mod's "stashCompendium" (engine/patches/0664) and the better-diablo mod's item types.
// MSVC x64: compile /std:c++17 /EHsc /MT and link with the game's Release objects and libraries, /SUBSYSTEM:CONSOLE.
// Run it from the repository's root. It writes Chronicle.json in the save folder.
#undef NDEBUG
#include <cassert>
#include "../engine/platform/Mods.cpp"

int main()
{
    char szText[64];
    assert(!IBLIS_ModCompendiumTypes() && !IBLIS_ModCompendiumType(0, -1, szText, sizeof(szText)));
    assert(!IBLIS_ChronicleRecord(1, "The Gnasher", "The Gnasher", "Test", "") && !IBLIS_ChronicleHas(1, "The Gnasher"));   // no record without a mod
    auto pMod = std::make_unique<Mod>();
    pMod->sId = "better-diablo";
    pMod->sPath = "Mods/better-diablo/";
    ReadManifest(*pMod);
    const_cast<ModState&>(State()).aMods.push_back(std::move(pMod));
    assert(IBLIS_ModCompendiumTypes() == 15 && !IBLIS_ModChronicle() && !IBLIS_HolyGrail());
    assert(IBLIS_ModCompendiumType(0, -1, szText, sizeof(szText)) && !strcmp(szText, "Helms"));
    assert(IBLIS_ModCompendiumType(8, 1, szText, sizeof(szText)) && !strcmp(szText, "h2h"));
    assert(!IBLIS_ModCompendiumType(8, 2, szText, sizeof(szText)) && !IBLIS_ModCompendiumType(15, -1, szText, sizeof(szText)));
    // the record is kept without a Chronicle, and a set item and a unique of one name are two entries
    assert(IBLIS_ChronicleRecord(1, "The Gnasher", "The Gnasher", "Test", "") && !IBLIS_ChronicleRecord(1, "The Gnasher", "", "", ""));
    assert(IBLIS_ChronicleHas(1, "The Gnasher") && !IBLIS_ChronicleHas(0, "The Gnasher") && IBLIS_ChronicleFound(1) == 1);
    Chronicle().bLoaded = false;   // read again from the file
    assert(IBLIS_ChronicleHas(1, "The Gnasher"));
    return 0;
}
