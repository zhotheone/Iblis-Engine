// A mod's "stashPageTabs", slot tabs, stats panel and statistics (engine/patches/0661) and the better-diablo mod's stash.
// MSVC x64: compile /std:c++17 /EHsc /MT and link with the game's Release objects and libraries, /SUBSYSTEM:CONSOLE.
// Run it from the repository's root.
#undef NDEBUG
#include <cassert>
#include "../engine/platform/Mods.cpp"

int main()
{
    assert(!IBLIS_ModAdvancedStats() && !IBLIS_ModStatistics() && !IBLIS_ModStashPageTabs() && !IBLIS_ModSharedStashPages());
    auto pMod = std::make_unique<Mod>();
    pMod->sId = "better-diablo";
    pMod->sPath = "Mods/better-diablo/";
    ReadManifest(*pMod);
    const_cast<ModState&>(State()).aMods.push_back(std::move(pMod));
    assert(IBLIS_ModStashPageTabs() && IBLIS_ModSharedStashPages() == 9);
    assert(IBLIS_ModCharmInventory() && IBLIS_ModAdvancedStats() && IBLIS_ModStatistics());
    char szName[32], szCode[5];
    int nTab, aRect[4], aCount[4] = {};
    assert(IBLIS_ModAdvStashTab(-1, 0, 0) == 4 && !IBLIS_ModAdvStashTab(4, szName, sizeof(szName)));
    assert(IBLIS_ModAdvStashTab(2, szName, sizeof(szName)) && !strcmp(szName, "Bossing"));
    for (int i = 0; IBLIS_ModAdvStashSlot(i, szCode, &nTab, aRect); ++i)
    {
        ++aCount[nTab];
        assert(aRect[0] >= 18 && aRect[0] + aRect[2] <= 302 && aRect[1] >= 48 && aRect[1] + aRect[3] <= 281);   // over the cube's pane
        char szOther[5];
        int nOther, aOther[4];
        for (int k = 0; k < i; ++k)
        {
            IBLIS_ModAdvStashSlot(k, szOther, &nOther, aOther);
            assert(strcmp(szCode, szOther));   // one slot an item, none over another
            assert(nTab != nOther || aRect[0] >= aOther[0] + aOther[2] || aOther[0] >= aRect[0] + aRect[2]
                || aRect[1] >= aOther[1] + aOther[3] || aOther[1] >= aRect[1] + aRect[3]);
        }
    }
    // the statistics: two games, three kills of a boss in the first, another character's in Hell
    Statistics().bLoaded = true;   // not the player's own file
    Statistics().nSaved = GetTickCount();
    const auto Leave = [] { Statistics().fGame = 0; Statistics().aRun.clear(); };   // IBLIS_StatisticsLeave without its save
    IBLIS_StatisticsPlayed("A", 0, 60000, 0);
    IBLIS_StatisticsKill("A", 0, 156, 2);
    IBLIS_StatisticsPlayed("A", 0, 30000, 1);
    IBLIS_StatisticsKill("A", 0, 156, 0);
    IBLIS_StatisticsKill("A", 0, 156, 0);
    IBLIS_StatisticsKill("A", 0, 5, 1);
    Leave();
    IBLIS_StatisticsPlayed("A", 0, 20000, 0);
    IBLIS_StatisticsKill("A", 0, 156, 2);
    Leave();
    IBLIS_StatisticsPlayed("B", 2, 100000, 0);
    IBLIS_StatisticsKill("B", 2, 156, 2);
    int aRows[4][7], aTotals[4];
    const auto Is = [&](std::array<int, 7> a) { return std::equal(a.begin(), a.end(), aRows[0]); };
    assert(IBLIS_StatisticsRows("A", -1, aRows, 4) == 2 && Is({ 156, 4, 0, 2, 2, 20, 40 }) && aRows[1][0] == 5 && aRows[1][2] == 1);
    assert(IBLIS_StatisticsRows(0, -1, aRows, 4) == 2 && Is({ 156, 5, 0, 3, 3, 20, 60 }));
    assert(IBLIS_StatisticsRows(0, 2, aRows, 4) == 1 && Is({ 156, 1, 0, 1, 1, 100, 100 }) && !IBLIS_StatisticsRows("A", 2, aRows, 4));
    IBLIS_StatisticsTotals("A", -1, aTotals);
    assert(aTotals[0] == 110 && aTotals[1] == 2 && aTotals[2] == 1 && aTotals[3] == 100);
    assert(aCount[0] == 35 && aCount[1] == 33 && aCount[2] == 7 && aCount[3] == 7);
    return 0;
}
