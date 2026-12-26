// The bestiary's chances (IBLIS_LootTable) against the game's own drops, rolled many times over.
// Link in place of replay/cases.o and pass the same --mpq arguments as the drops replay. IBLIS_TEST_PART=0..5 runs one
// of the treasures below; run them at the same time.
#define main replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2Txt.h"
#include "D2MonsterIds.h"
#include "IblisLoot.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <map>

extern int gnVirtualPlayerCount;
void __stdcall STATLIST_SetUnitStat(D2UnitStrc* pUnit, int nStatId, int nValue, int nLayer);
void __fastcall SUNIT_RemoveUnit(D2GameStrc* pGame, D2UnitStrc* pUnit);
int __stdcall ITEMS_GetItemQuality(D2UnitStrc* pItem);
int __stdcall ITEMS_GetFileIndex(D2UnitStrc* pItem);

struct Part { int nMonster, nDifficulty, nRank, nSuper, nPlayers; };
static const Part gaParts[] = {
    { MONSTER_ANDARIEL, 2, 0, -1, 1 },   // seven picks, quality bonuses
    { MONSTER_ANDARIEL, 0, 3, -1, 1 },   // her quest drop
    { MONSTER_MEPHISTO, 1, 0, -1, 8 },   // eight players: the limit of six items cuts in
    { 2, 0, 0, -1, 1 },                  // an ordinary zombie
    { 2, 2, 1, -1, 1 },                  // a champion: its level picks the class
    { 45, 2, 0, 6, 1 },    // the Countess's treasure: negative picks, runes
};

static void Check()
{
    const auto& f = gFunctions;
    assert(Level2(f));
    f.DATATBLS_LoadAllTxts(0, 1, 0);
    const Part& t = gaParts[atoi(getenv("IBLIS_TEST_PART") ? getenv("IBLIS_TEST_PART") : "0")];
    gnVirtualPlayerCount = t.nPlayers;
    const auto* pTables = f.sgtDataTables;
    const D2MonStatsTxt& tMonster = pTables->pMonStatsTxt[t.nMonster];
    const int nTC = t.nSuper >= 0 ? pTables->pSuperUniquesTxt[t.nSuper].wTC[t.nDifficulty] : tMonster.wTreasureClass[t.nDifficulty][t.nRank];
    const int nLevel = tMonster.nLevel[t.nDifficulty] + (t.nSuper >= 0 ? 3 : t.nRank == 1 ? 2 : 0);
    static IblisLoot aLoot[2048];
    const auto tStart = std::chrono::steady_clock::now();
    const int nLoot = IBLIS_LootTable(nTC, t.nDifficulty && !(tMonster.nMonStatsFlags[0] & 0x44) ? nLevel : 0, nLevel, t.nDifficulty,
        t.nPlayers, 0, 0, aLoot, 2048);
    printf("tc %d level %d: %d rows in %.1f ms\n", nTC, nLevel, nLoot,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count());
    assert(nLoot > 0);
    for (int i = 0; i < nLoot; ++i)
        assert(aLoot[i].fChance > 0 && aLoot[i].fChance <= 1.000001 && (!i || aLoot[i].fChance <= aLoot[i - 1].fChance));
    for (int i = 0; i < nLoot; ++i)   // the stash's drop chances (0661, a base item's 0683) are the same
    {
        IblisLootSource tSource = { nTC, t.nDifficulty && !(tMonster.nMonStatsFlags[0] & 0x44) ? nLevel : 0, nLevel, t.nDifficulty };
        IBLIS_LootChances(aLoot[i].nKind, aLoot[i].nRow, t.nPlayers, &tSource, 1);
        assert(fabs(tSource.fChance - aLoot[i].fChance) < 1e-9);
    }

    std::map<std::pair<int, int>, int> aSeen;
    int nKills = 0;
    const int nWanted = 60000;
    for (unsigned int nSeed = 1; nKills < nWanted; ++nSeed)   // new games: the floor fills up
    {
        D2GameStrc* pGame = Level4Game(f, t.nDifficulty, nSeed);
        assert(pGame && pGame->pAct[0]);
        pGame->nGameType = 3;   // single player: the players setting counts, ladder uniques drop
        int nX = 0, nY = 0;
        D2ActiveRoomStrc* pRoom = f.DUNGEON_FindActSpawnLocationEx(pGame->pAct[0], 2, 0, &nX, &nY, 2);
        D2UnitStrc* pMonster = pRoom ? f.D2GAME_SpawnMonster(pGame, pRoom, nX, nY, t.nMonster, 1, -1, 0) : 0;
        if (pMonster)
        {
            STATLIST_SetUnitStat(pMonster, 12, nLevel, 0);
            for (int k = 0; k < 400 && nKills < nWanted; ++k, ++nKills)
            {
                D2UnitStrc* apItems[32] = {};
                int nDropped = 0;
                memset(pGame->dwUniqueFlags, 0, sizeof(pGame->dwUniqueFlags));   // each unique drops once a game
                f.ITEMS_DropTreasureClassById(pGame, pMonster, 0, nTC, 0, nLevel, 0, apItems, &nDropped, 6);
                std::map<std::pair<int, int>, int> aOnce;
                for (int i = 0; i < nDropped; ++i)
                {
                    aOnce[{0, (int)apItems[i]->dwClassId}] = 1;
                    const int nQuality = ITEMS_GetItemQuality(apItems[i]);
                    if ((nQuality == 7 || nQuality == 5) && ITEMS_GetFileIndex(apItems[i]) >= 0)
                        aOnce[{nQuality == 7 ? 1 : 2, ITEMS_GetFileIndex(apItems[i])}] = 1;
                    SUNIT_RemoveUnit(pGame, apItems[i]);
                }
                for (const auto& tOne : aOnce)
                    ++aSeen[tOne.first];
            }
        }
        f.SrvFreeGame(gnLevel4Guid, pGame);
    }
    int nTested = 0, nBad = 0;
    double afSum[3] = {}, anSeen[3] = {};
    for (int i = 0; i < nLoot; ++i)
    {
        const auto it = aSeen.find({aLoot[i].nKind, aLoot[i].nRow});
        const double fSeen = it == aSeen.end() ? 0 : it->second, fWant = aLoot[i].fChance * nKills;
        if (it != aSeen.end())
            aSeen.erase(it);
        afSum[aLoot[i].nKind] += fWant;
        anSeen[aLoot[i].nKind] += fSeen;
        if (fWant < 25)
            continue;
        ++nTested;
        const double fOff = (fSeen - fWant) / sqrt(fWant * (1 - aLoot[i].fChance) + 1e-9);
        if (i < 8 || fabs(fOff) > 4.5)
            printf("%s kind %d row %d: %.4f%% computed, %.4f%% rolled (%.1f sigma)\n", fabs(fOff) > 4.5 ? "BAD" : "ok ", aLoot[i].nKind, aLoot[i].nRow,
                100 * aLoot[i].fChance, 100 * fSeen / nKills, fOff);
        nBad += fabs(fOff) > 4.5;
    }
    for (int k = 0; k < 3; ++k)   // the rare ones together
    {
        const double fOff = afSum[k] > 0 ? (anSeen[k] - afSum[k]) / sqrt(afSum[k]) : 0;
        printf("kind %d: %.1f computed, %.0f rolled (%.1f sigma)\n", k, afSum[k], anSeen[k], fOff);
        nBad += fabs(fOff) > 5;
    }
    for (const auto& tLeft : aSeen)
        printf("BAD kind %d row %d dropped %d times, not in the table\n", tLeft.first.first, tLeft.first.second, tLeft.second);
    nBad += (int)aSeen.size();
    printf("%d kills, %d rows tested one by one, %d bad\n", nKills, nTested, nBad);
    fflush(stdout);
    if (nBad)
        abort();
}

int main(int argc, char** argv)
{
    for (int i = 1; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--mpq"))
            gMpqs.push_back(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    return replay::Start(1, Check);
}
