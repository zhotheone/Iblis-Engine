// The better-diablo mod's Colossal Ancients: the five Summit Stones open the portal in Act V alone, and not once the altar was used
// (engine/patches/0686); the altar wakes the three; each phase comes with its life; the last to fall alone drops, a jewel of its own
// among it, and takes the guards along; the stones drop from their act bosses in Hell alone. A Linux tool, built and run as
// tests/cube_recipes_test.cpp is. --last N: which Ancient falls last (0 Talic, 1 Madawc, 2 Korlic); --drops: the stones instead.
//     colossal [--last N | --drops] [--seed N] --mpq PATH...
#define main iblis_replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2Txt.h"
#include "D2TxtItems.h"
#include "D2ItemsWorld.h"
#include "D2DataTbls.h"
#include "D2GameTypes.h"
#include <string>

extern std::string gsIblisCommandLine __asm__("gsIblisCommandLine");
extern D2DataTablesStrc* sgptDataTables;
int __stdcall FOG_GetLinkIndex(D2TxtLinkStrc* pLink, const char* szText, int bLogError);
extern "C" int IBLIS_ColossalAltarOperate(D2GameStrc* pGame, D2UnitStrc* pAltar);
int __stdcall STATLIST_UnitGetStatValue(D2UnitStrc* pUnit, int nStatId, unsigned short nLayer);
void __stdcall STATLIST_SetUnitStat(D2UnitStrc* pUnit, int nStatId, int nValue, int nLayer);
int __stdcall STATLIST_GetMaxLifeFromUnit(D2UnitStrc* pUnit);
D2UnitStrc* __fastcall D2GAME_CreateItemUnit(D2UnitStrc* pPlayer, int nItemId, D2GameStrc* pGame, int nSpawnTarget, int nQuality, int bNoSockets, int bNoEthereal, int nItemLevel, int bUseSeed, int dwSeed, int dwItemSeed);
int __fastcall D2GAME_PlaceItem(const char*, int, D2GameStrc*, D2UnitStrc*, int, int, int, int, int, D2InventoryStrc*);
int __fastcall PLRTRADE_HandleTradeButton(D2GameStrc* pGame, D2UnitStrc* pPlayer, unsigned short nButton, unsigned int nGold);
void __fastcall SUNITDMG_KillMonster(D2GameStrc* pGame, D2UnitStrc* pDefender, D2UnitStrc* pAttacker, int bCheckNoTC);
void __stdcall SUNIT_SetInteractInfo(D2UnitStrc* pUnit, int nInteractUnitType, int nInteractUnitGUID);
void __fastcall SUNIT_RemoveUnit(D2GameStrc* pGame, D2UnitStrc* pUnit);
D2UnitStrc* __stdcall INVENTORY_GetFirstItem(D2InventoryStrc* pInventory);
D2UnitStrc* __stdcall INVENTORY_GetNextItem(D2UnitStrc* pItem);
D2UnitStrc* __stdcall INVENTORY_RemoveItemFromInventory(D2InventoryStrc* pInventory, D2UnitStrc* pItem);
unsigned char __stdcall ITEMS_GetInvPage(D2UnitStrc* pItem);
void __stdcall ITEMS_SetInvPage(D2UnitStrc* pItem, unsigned char nPage);
void __stdcall ITEMS_SetItemFlag(D2UnitStrc* pItem, unsigned int dwFlag, int bSet);
int __stdcall DATATBLS_GetItemIdFromItemCode(unsigned int dwCode);

int __stdcall STATES_CheckState(D2UnitStrc* pUnit, int nState);
void __stdcall STATES_ToggleState(D2UnitStrc* pUnit, int nState, int bSet);

namespace
{
D2GameStrc* gpGame;
D2UnitStrc* gpPlayer;
const replay::Functions* gpF;
int gnBad, gnLast, gnSeed = 1234;
bool gbDrops;
const char* const aszJewels[3][2] = { { "Talic's Ember", "Talic's Fury" }, { "Madawc's Spark", "Madawc's Flight" }, { "Korlic's Rime", "Korlic's Bulwark" } };

void Check(bool bOk, const char* szWhat, int n)
{
    gnBad += !bOk;
    printf("%s%s: %d\n", bOk ? "" : "BAD ", szWhat, n);
}

const char* UniqueName(D2UnitStrc* p)
{
    return p && p->pItemData->dwQualityNo == 7 && (int)p->pItemData->dwFileIndex >= 0 ? sgptDataTables->pUniqueItemsTxt[p->pItemData->dwFileIndex].szName : "";
}

int CubeItems(bool bRemove)
{
    int n = 0;
    for (D2UnitStrc *p = INVENTORY_GetFirstItem(gpPlayer->pInventory), *pNext; p; p = pNext)
    {
        pNext = INVENTORY_GetNextItem(p);
        if (ITEMS_GetInvPage(p) != 3)
            continue;
        ++n;
        if (bRemove)
        {
            INVENTORY_RemoveItemFromInventory(gpPlayer->pInventory, p);
            SUNIT_RemoveUnit(gpGame, p);
        }
    }
    return n;
}

// the five stones transmuted: how many items are left in the cube
int Stones()
{
    CubeItems(true);
    int nPut = 0;
    for (char c = '1'; c <= '5'; ++c)
    {
        const char szCode[5] = { 's', 's', c, ' ', 0 };
        D2UnitStrc* p = D2GAME_CreateItemUnit(gpPlayer, DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)szCode), gpGame, 4, 2, 1, 1, 99, 1, c, c * 77);
        ITEMS_SetItemFlag(p, 0x10, 1);
        ITEMS_SetInvPage(p, 3);
        nPut += D2GAME_PlaceItem("colossal", 0, gpGame, gpPlayer, p->dwUnitId, 0, 0, 1, 1, 0) != 0;
    }
    Check(nPut == 5, "stones put in", nPut);
    SUNIT_SetInteractInfo(gpPlayer, 4, 1);
    PLRTRADE_HandleTradeButton(gpGame, gpPlayer, 0x18, 0);
    return CubeItems(false);
}

D2UnitStrc* Object(int nClass)
{
    for (int i = 0; i < 4000; ++i)
        if (D2UnitStrc* p = gpF->SUNIT_GetServerUnit(gpGame, 2, i))
            if ((int)p->dwClassId == nClass)
                return p;
    return 0;
}

int Monsters(const char* szId, D2UnitStrc** ppLast = 0)
{
    const int nClass = FOG_GetLinkIndex(sgptDataTables->pMonStatsLinker, szId, 0);
    int n = 0;
    for (int i = 0; i < 4000; ++i)
        if (D2UnitStrc* p = gpF->SUNIT_GetServerUnit(gpGame, 1, i))
            if ((int)p->dwClassId == nClass && p->dwAnimMode != 0 && p->dwAnimMode != 12)
            {
                ++n;
                if (ppLast)
                    *ppLast = p;
            }
    return n;
}

int Guards() { return Monsters("colbarbwhirl") + Monsters("colbarbthrow") + Monsters("colbarbfrenzy"); }

// a lethal hit's kill: at once, or when the leap or whirlwind it is in ends
void Kill(D2UnitStrc* p)
{
    if (STATES_CheckState(p, 54))
        STATES_ToggleState(p, 92, 1);
    else
        SUNITDMG_KillMonster(gpGame, p, gpPlayer, 1);
}

void Ticks(int n)
{
    while (n--)
    {
        STATLIST_SetUnitStat(gpPlayer, 7, 8000 << 8, 0);
        STATLIST_SetUnitStat(gpPlayer, 6, 8000 << 8, 0);
        gpF->GAME_UpdateProgress(gpGame);
    }
}

// what lies on the ground: jewels of the Ancient nKind, and all items
int Ground(int nKind, int* pnAll)
{
    int n = 0;
    *pnAll = 0;
    for (int i = 0; i < 8000; ++i)
        if (D2UnitStrc* p = gpF->SUNIT_GetServerUnit(gpGame, 4, i))
            if (p->dwAnimMode == 3 || p->dwAnimMode == 5)
            {
                ++*pnAll;
                n += !strcmp(UniqueName(p), aszJewels[nKind][0]) || !strcmp(UniqueName(p), aszJewels[nKind][1]);
            }
    return n;
}

void Enter(int nAct, int nLevel)
{
    gpGame = Level4Game(*gpF, 2, gnSeed, 4);
    if (!gpGame->pAct[nAct])
        gpGame->pAct[nAct] = gpF->DUNGEON_AllocAct(nAct, gpGame->dwInitSeed, 0, gpGame, 2, gpGame->pMemoryPool, gpF->DUNGEON_GetTownLevelIdFromActNo(nAct), 0, 0);
    int nX = 0, nY = 0;
    D2ActiveRoomStrc* pRoom = gpF->DUNGEON_FindActSpawnLocationEx(gpGame->pAct[nAct], nLevel, 0, &nX, &nY, 2);
    D2ClientStrc* pClient = gpF->ClientAddToGame(gpGame, 300 + nAct, 1, "Summit", "", 0, 0, 0, 0);
    gpF->D2GAME_SAVE_GetUnitDataFromFile(gpGame, pClient, "Summit", 0, &gpPlayer, 0, 0, 0);
    gpF->CLIENTS_SpawnPlayer(pClient, gpPlayer, gpGame, pRoom, nX, nY);
    Ticks(5);
}

void Fight()
{
    static const char* const aszIds[3] = { "colossal1", "colossal2", "colossal3" };
    Enter(4, 141);
    D2UnitStrc* pAltar = Object(583);
    Check(pAltar && Object(584) && Object(585) && Object(586) && !Object(546) && !Object(547), "the summit's altar and statues", pAltar != 0);
    if (!pAltar)
        return;
    Check(Stones() == 0 && Object(60), "Act V: stones left, a portal", CubeItems(false));
    Check(IBLIS_ColossalAltarOperate(gpGame, pAltar) == 1, "the altar", 1);
    Ticks(60);
    D2UnitStrc* ap[3] = {};
    for (int i = 0; i < 3; ++i)
        Check(Monsters(aszIds[i], &ap[i]) == 1, aszIds[i], ap[i] ? STATLIST_GetMaxLifeFromUnit(ap[i]) >> 8 : 0);
    if (!ap[0] || !ap[1] || !ap[2])
        return;
    Check(Stones() == 5, "after the altar: stones left", CubeItems(false));
    Check(IBLIS_ColossalAltarOperate(gpGame, pAltar) == 0, "the altar again", 0);
    Ticks(700);
    Check(Guards() > 0, "guards called", Guards());
    for (int i = 0; i < 3; ++i)
    {
        STATLIST_SetUnitStat(ap[i], 6, STATLIST_GetMaxLifeFromUnit(ap[i]) / 2, 0);
        Ticks(40);
        const int nHalf = STATLIST_UnitGetStatValue(ap[i], 210, 0);
        STATLIST_SetUnitStat(ap[i], 6, STATLIST_GetMaxLifeFromUnit(ap[i]) / 5, 0);
        Ticks(40);
        Check(nHalf == 1 && STATLIST_UnitGetStatValue(ap[i], 210, 0) == 2, "phases at half and a fifth of its life", nHalf * 10 + STATLIST_UnitGetStatValue(ap[i], 210, 0));
    }
    Ticks(400);
    int nAll = 0;
    for (int i = 1; i <= 3; ++i)
    {
        const int nKind = (gnLast + i) % 3;
        Ground(nKind, &nAll);
        Check(!nAll, "on the ground before the last falls", nAll);
        Kill(ap[nKind]);
        if (i < 3)
        {
            Ticks(150);
            D2UnitStrc* pLast = ap[gnLast];
            const int nPercent = STATLIST_UnitGetStatValue(pLast, 6, 0) / (STATLIST_GetMaxLifeFromUnit(pLast) / 100);
            Check(nPercent >= (i == 1 ? 65 : 95), "the last one's life after a brother fell, percent", nPercent);
        }
    }
    Ticks(150);
    Check(Ground(gnLast, &nAll) == 1 && nAll >= 4, "the last one's jewels", Ground(gnLast, &nAll));
    printf("items %d\n", nAll);
    Check(Guards() == 0, "guards left", Guards());
    Check(Stones() == 5, "after the fight: stones left", CubeItems(false));
}

void Drops()
{
    Enter(0, 1);
    Check(Stones() == 5 && !Object(60), "Act I: stones left", CubeItems(false));
    CubeItems(true);
    // before the bosses' rolls: each Rainbow Facet drops once a game
    int nOurs = 0, nUnique = 0;
    for (int i = 0; i < 300; ++i)
        if (D2UnitStrc* p = D2GAME_CreateItemUnit(gpPlayer, DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)"jew "), gpGame, 4, 7, 1, 1, 99, 1, i * 7919, i * 104729))
        {
            nUnique += *UniqueName(p) != 0;
            nOurs += *UniqueName(p) && strcmp(UniqueName(p), "Rainbow Facet");
            SUNIT_RemoveUnit(gpGame, p);
        }
    Check(!nOurs && nUnique, "random unique jewels, none the Ancients'", nUnique);
    int nX = 0, nY = 0;
    D2ActiveRoomStrc* pRoom = gpF->DUNGEON_FindActSpawnLocationEx(gpGame->pAct[0], 2, 0, &nX, &nY, 2);
    D2UnitStrc* pMonster = gpF->D2GAME_SpawnMonster(gpGame, pRoom, nX + 5, nY, 5, 1, -1, 0);
    STATLIST_SetUnitStat(pMonster, 12, 110, 0);   // the Ancients' level: what they drop is of it
    static const char* const aszBoss[5] = { "Andariel", "Duriel", "Mephisto", "Diablo", "Baal" };
    static const char* const aszDiff[3] = { "", " (N)", " (H)" };
    const int nRolls = 1200;
    D2UnitStrc* apItems[8];
    for (int q = 0; q < 2; ++q)
        for (int d = 0; d < 3; ++d)
            for (int b = 0; b < 5; ++b)
            {
                const std::string sClass = std::string(aszBoss[b]) + (q ? "q" : "") + aszDiff[d];
                const int nTC = FOG_GetLinkIndex(sgptDataTables->pTreasureClassExLinker, sClass.c_str(), 0);
                const char szCode[5] = { 's', 's', (char)('1' + b), ' ', 0 };
                const int nStone = DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)szCode), nFirst = DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)"ss1 ");
                int nWith = 0, nOther = 0;
                for (int i = 0; i < nRolls && nTC > 0; ++i)
                {
                    int nDropped = 0, bWith = 0;
                    gpF->ITEMS_DropTreasureClassById(gpGame, pMonster, gpPlayer, nTC, 0, 99, 1, apItems, &nDropped, 8);
                    for (int k = 0; k < nDropped; ++k)
                    {
                        const int nId = apItems[k]->dwClassId;
                        bWith |= nId == nStone;
                        nOther += nId != nStone && nId >= nFirst && nId < nFirst + 5;
                        SUNIT_RemoveUnit(gpGame, apItems[k]);
                    }
                    nWith += bWith;
                }
                const double fPercent = nWith * 100.0 / nRolls;
                const bool bOk = nTC > 0 && !nOther && (d < 2 ? !nWith : fPercent > 4 && fPercent < 32);
                gnBad += !bOk;
                printf("%s%s: a stone in %.1f%% of kills\n", bOk ? "" : "BAD ", sClass.c_str(), fPercent);
            }
    // Andariel, plain, champion or unique, drops as for her quest at every kill; Duriel only for it
    for (int d = 0; d < 3; ++d)
    {
        const D2MonStatsTxt& tAndariel = sgptDataTables->pMonStatsTxt[156];
        const D2MonStatsTxt& tDuriel = sgptDataTables->pMonStatsTxt[211];
        const int nQuest = FOG_GetLinkIndex(sgptDataTables->pTreasureClassExLinker, (std::string("Andarielq") + aszDiff[d]).c_str(), 0);
        Check(nQuest > 0 && tAndariel.wTreasureClass[d][0] == nQuest && tAndariel.wTreasureClass[d][1] == nQuest && tAndariel.wTreasureClass[d][2] == nQuest
            && tAndariel.wTreasureClass[d][3] == nQuest && tDuriel.wTreasureClass[d][0] != tDuriel.wTreasureClass[d][3], "Andariel's class is her quest's", nQuest);
    }
    // each Ancient's class gives its two jewels, about evenly; a random unique jewel is none of them
    static const char* const aszTC[3] = { "Summit Talic Jewel", "Summit Madawc Jewel", "Summit Korlic Jewel" };
    for (int j = 0; j < 3; ++j)
    {
        int an[2] = {}, nWrong = 0;
        const int nTC = FOG_GetLinkIndex(sgptDataTables->pTreasureClassExLinker, aszTC[j], 0);
        for (int i = 0; i < 200; ++i)
        {
            int nDropped = 0;
            gpF->ITEMS_DropTreasureClassById(gpGame, pMonster, gpPlayer, nTC, 0, 99, 1, apItems, &nDropped, 8);
            D2UnitStrc* p = nDropped ? apItems[0] : 0;
            const int k = !strcmp(UniqueName(p), aszJewels[j][0]) ? 0 : !strcmp(UniqueName(p), aszJewels[j][1]) ? 1 : -1;
            if (k < 0) ++nWrong; else ++an[k];
            if (p)
                SUNIT_RemoveUnit(gpGame, p);
        }
        Check(!nWrong && an[0] > 70 && an[1] > 70, aszTC[j], an[0]);
    }
}

void CaseColossal(const replay::Functions& f)
{
    if (!Level2(f))
        return;
    f.DATATBLS_LoadAllTxts(0, 1, 0);
    gpF = &f;
    if (gbDrops)
        Drops();
    else
        Fight();
    printf("%s\n", gnBad ? "FAILED" : "ok");
}
}

int main(int argc, char** argv)
{
    gsIblisCommandLine = "Game -profile BD";
    for (int i = 1; i < argc; ++i)
        if (!strcmp(argv[i], "--drops"))
            gbDrops = true;
        else if (i + 1 < argc && !strcmp(argv[i], "--mpq"))
            gMpqs.push_back(argv[i + 1]);
        else if (i + 1 < argc && !strcmp(argv[i], "--last"))
            gnLast = atoi(argv[i + 1]);
        else if (i + 1 < argc && !strcmp(argv[i], "--seed"))
            gnSeed = atoi(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    static const Case tCase = { "colossal", CaseColossal, 1 };
    gpCase = &tCase;
    return replay::Start(1, RunCase);
}
