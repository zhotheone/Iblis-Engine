// Mana Burn with a mod's "manaBurnFix" (engine/patches/0681): a melee hit drains the modifier's part once, a monster's own drain
// stays, and the monster heals by what it drained. With --stock (no mod) the drain is 1.14d's, 256 times as much. A Linux tool,
// built and run as tests/cube_recipes_test.cpp is.
//     mana_burn [--stock] --mpq PATH...
#define main iblis_replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2DataTbls.h"
#include "D2GameTypes.h"
#include <string>

extern std::string gsIblisCommandLine __asm__("gsIblisCommandLine");
int __stdcall STATLIST_UnitGetStatValue(D2UnitStrc* pUnit, int nStatId, unsigned short nLayer);
void __stdcall STATLIST_SetUnitStat(D2UnitStrc* pUnit, int nStatId, int nValue, int nLayer);
void __fastcall MONSTERUNIQUE_InitializeUMod(D2UnitStrc* pUnit, int nUMod, int bUnique);
void __fastcall SUNITDMG_FillDamageValues(D2GameStrc* pGame, D2UnitStrc* pAttacker, D2UnitStrc* pDefender, D2DamageStrc* pDamage, int nWeapon, unsigned char nSrcDam);
void __fastcall SUNITDMG_ExecuteEvents(D2GameStrc* pGame, D2UnitStrc* pAttacker, D2UnitStrc* pDefender, int bMissile, D2DamageStrc* pDamage);

namespace
{
bool gbStock;

void CaseManaBurn(const replay::Functions& f)
{
    if (!Level2(f))
        return;
    f.DATATBLS_LoadAllTxts(0, 1, 0);
    int nBad = 0, nX = 0, nY = 0;
    D2UnitStrc* pPlayer;
    D2GameStrc* pGame = Level4Game(f, 2, 1234, 4);
    D2ActiveRoomStrc* pRoom = f.DUNGEON_FindActSpawnLocationEx(pGame->pAct[0], 2, 0, &nX, &nY, 2);
    D2ClientStrc* pClient = f.ClientAddToGame(pGame, 300, 1, "Burn", "", 0, 0, 0, 0);
    f.D2GAME_SAVE_GetUnitDataFromFile(pGame, pClient, "Burn", 0, &pPlayer, 0, 0, 0);
    f.CLIENTS_SpawnPlayer(pClient, pPlayer, pGame, pRoom, nX, nY);

    static const struct { int nClass, bUnique; } aCases[] = { { 5, 1 }, { 5, 0 }, { 38, 1 } };   // zombie, its minion, wraith1
    for (const auto& t : aCases)
    {
        D2UnitStrc* p = 0;
        for (int i = 0; i < 400 && !p; ++i)   // a free place near the player
            p = f.D2GAME_SpawnMonster(pGame, pRoom, nX + i % 20 - 10, nY + i / 20 - 10, t.nClass, 1, -1, 0);
        if (!p || !pPlayer)
        {
            printf("FAILED: monster %d %s, player %s\n", t.nClass, p ? "made" : "not made", pPlayer ? "made" : "not made");
            return;
        }
        if (t.nClass == 38)   // the drain its attack gives it (monstats.txt El1), as MonsterEval.cpp sets it for the blow
        {
            STATLIST_SetUnitStat(p, 62, 100, 0);
            STATLIST_SetUnitStat(p, 63, 300, 0);
        }
        const int nOwnMin = STATLIST_UnitGetStatValue(p, 62, 0), nOwnMax = STATLIST_UnitGetStatValue(p, 63, 0), nMagic = STATLIST_UnitGetStatValue(p, 37, 0);
        MONSTERUNIQUE_InitializeUMod(p, 25, t.bUnique);
        const int nBurnMin = (STATLIST_UnitGetStatValue(p, 62, 0) - nOwnMin) >> 8, nBurnMax = (STATLIST_UnitGetStatValue(p, 63, 0) - nOwnMax) >> 8;
        const int nScale = gbStock ? 256 : 1;
        int nLow = 0x7FFFFFFF, nHigh = 0;
        for (int i = 0; i < 2000; ++i)
        {
            D2DamageStrc tDamage;
            memset(&tDamage, 0, sizeof(tDamage));
            SUNITDMG_FillDamageValues(pGame, p, pPlayer, &tDamage, 0, 128);
            nLow = tDamage.dwManaLeech < nLow ? tDamage.dwManaLeech : nLow;
            nHigh = tDamage.dwManaLeech > nHigh ? tDamage.dwManaLeech : nHigh;
        }
        const int nWantLow = (nOwnMin + nBurnMin * nScale) << 8, nWantHigh = (nOwnMax + nBurnMax * nScale) << 8;
        const int nResist = STATLIST_UnitGetStatValue(p, 37, 0) - nMagic;

        // a hit's drain on a player with 1000 mana, and the healing of a monster short of life
        STATLIST_SetUnitStat(pPlayer, 7, 8000 << 8, 0);
        STATLIST_SetUnitStat(pPlayer, 6, 8000 << 8, 0);
        STATLIST_SetUnitStat(pPlayer, 9, 1000 << 8, 0);
        STATLIST_SetUnitStat(pPlayer, 8, 1000 << 8, 0);
        STATLIST_SetUnitStat(p, 7, 9000 << 8, 0);
        STATLIST_SetUnitStat(p, 6, 100 << 8, 0);
        D2DamageStrc tHit;
        memset(&tHit, 0, sizeof(tHit));
        SUNITDMG_FillDamageValues(pGame, p, pPlayer, &tHit, 0, 128);
        tHit.wResultFlags = 1;
        const int nDrain = tHit.dwManaLeech;
        SUNITDMG_ExecuteEvents(pGame, p, pPlayer, 0, &tHit);
        const int nLost = (1000 << 8) - STATLIST_UnitGetStatValue(pPlayer, 8, 0), nHealed = STATLIST_UnitGetStatValue(p, 6, 0) - (100 << 8);
        const int nWantLost = nDrain < 1000 << 8 ? nDrain : 1000 << 8;
        const bool bOk = nBurnMin > 0 && nLow >= nWantLow && nLow < nWantLow + (4 * nScale << 8) && nHigh <= nWantHigh
            && nHigh > nWantHigh - (4 * nScale << 8) && nResist == (t.bUnique ? 20 : 0) && nLost == nWantLost && nHealed == nWantLost;
        nBad += !bOk;
        printf("%s monster %d unique %d level %d: own %d-%d burn %d-%d, a hit %d-%d, magic resistance +%d, drained %d of 1000, healed %d\n",
            bOk ? "ok " : "BAD", t.nClass, t.bUnique, STATLIST_UnitGetStatValue(p, 12, 0), nOwnMin, nOwnMax, nBurnMin, nBurnMax, nLow >> 8, nHigh >> 8,
            nResist, nLost >> 8, nHealed >> 8);
    }
    printf("%s\n", nBad ? "FAILED" : "ok");
}
}

int main(int argc, char** argv)
{
    gsIblisCommandLine = "Game -profile BD";
    for (int i = 1; i < argc; ++i)
        if (!strcmp(argv[i], "--stock"))
        {
            gbStock = true;
            gsIblisCommandLine = "Game";
        }
        else if (!strcmp(argv[i], "--mpq") && i + 1 < argc)
            gMpqs.push_back(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    static const Case tCase = { "mana_burn", CaseManaBurn, 1 };
    gpCase = &tCase;
    return replay::Start(1, RunCase);
}
