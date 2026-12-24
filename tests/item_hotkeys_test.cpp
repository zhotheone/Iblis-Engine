// A mod's "itemHotkeys" and "itemCounts" (engine/patches/0661).
// MSVC x64: compile /std:c++17 /EHsc /MT and link with the game's Release objects and libraries, /SUBSYSTEM:CONSOLE.
#undef NDEBUG
#include <cassert>
#include "../engine/platform/Mods.cpp"

int main()
{
    int nKeys = 0, nAction = 0;
    assert(ParseItemHotkey("ctrl+shift+right", "cubeStack", &nKeys, &nAction) && nKeys == 14 && nAction == 6);
    assert(ParseItemHotkey("shift+left", "identify", &nKeys, &nAction) && nKeys == 4 && nAction == 1);
    assert(ParseItemHotkey("ctrl+right", "drop", &nKeys, &nAction) && nKeys == 10 && nAction == 7);
    for (const char* szBad : { "", "left", "right", "ctrl", "ctrl+shift", "ctrl+left+right", "ctrl+ctrl+left", "left+left+ctrl", "alt+left", "ctrl+left+" })
        assert(!ParseItemHotkey(szBad, "drop", &nKeys, &nAction));
    assert(!ParseItemHotkey("ctrl+left", "sell", &nKeys, &nAction));

    assert(!IBLIS_ModItemHotkey(0, &nKeys) && !IBLIS_ModItemCount(0x206B6274));
    auto pMod = std::make_unique<Mod>();
    pMod->aItemHotkeys = { { 4, 1 }, { 8, 3 } };
    pMod->aItemCounts = { "tbk" };
    const_cast<ModState&>(State()).aMods.push_back(std::move(pMod));
    assert(IBLIS_ModItemHotkey(1, &nKeys) == 3 && nKeys == 8 && !IBLIS_ModItemHotkey(2, &nKeys));
    assert(IBLIS_ModItemCount(0x206B6274) && !IBLIS_ModItemCount(0x206B6269));   // 'tbk ', 'ibk '
    return 0;
}
