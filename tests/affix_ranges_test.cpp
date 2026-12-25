// A mod's "affixRanges" (engine/patches/0661): items of every base and quality, of every crafting recipe and every
// runeword, made by the server's own code; each stat they rolled must lie in the range IBLIS_ItemRanges gives for it, and the rolls must reach
// both ends of most ranges. A Linux tool, built as tools/fuzz/server_fuzz.cpp is (a TOOLS entry, engine/linux.sh).
//     affix_ranges --mpq PATH... [--samples N]
#define main iblis_replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2TxtItems.h"
#include "D2ItemsWorld.h"
#include <map>
#include <tuple>
#include <cstdlib>

extern "C" int IBLIS_ItemRanges(D2UnitStrc* pItem, int nState, D2StatListStrc* pLo, D2StatListStrc* pHi);
D2UnitStrc* __fastcall D2GAME_CreateItemUnit(D2UnitStrc* pPlayer, int nItemId, D2GameStrc* pGame, int nSpawnTarget, int nQuality, int bNoSockets, int bNoEthereal, int nItemLevel, int bUseSeed, int dwSeed, int dwItemSeed);
D2StatListStrc* __stdcall STATLIST_GetStatListFromUnitStateAndFlag(D2UnitStrc* pUnit, int nState, int nFlag);
D2StatListStrc* __stdcall STATLIST_AllocStatList(D2PoolSystemStrc* pMemPool, unsigned int fFilter, unsigned int dwTimeout, int nUnitType, int nUnitGUID);
void __stdcall STATLIST_FreeStatList(D2StatListStrc* pStatList);
int __stdcall STATLIST_GetStatValue(D2StatListStrc* pStatList, int nStatId, unsigned short nLayer);
int __stdcall D2COMMON_11269_CopyStats(D2StatListStrc* pStatList, int nStatId, D2StatStrc* pBuffer, int nBufferSize);
void __stdcall ITEMS_SetItemFlag(D2UnitStrc* pItem, unsigned int dwFlag, int bSet);
int __stdcall ITEMS_CheckItemFlag(D2UnitStrc* pItem, unsigned int dwFlag, int nLine, const char* szFile);
void __stdcall ITEMMODS_AddCraftPropertyList(D2UnitStrc* pItem, D2PropertyStrc* pProperty, int nUnused);
D2CubeMainTxt* __stdcall DATATBLS_GetCubemainTxtRecord(int nIndex);
int __fastcall DATATBLS_GetCubemainTxtRecordCount();
D2RuneDataTbl* __fastcall DATATBLS_GetRuneDataTables();
unsigned char __stdcall ITEMS_GetMaxSockets(D2UnitStrc* pItem);
void __stdcall ITEMS_SetSockets(D2UnitStrc* pItem, int nSockets);
void __stdcall UNITS_ChangeAnimMode(D2UnitStrc* pUnit, int nMode);
int __fastcall D2GAME_ITEMSOCKET_PlaceItem(D2GameStrc* pGame, D2UnitStrc* pUnit, int nSocketFillerGUID, int nItemGUID, int* bPlaced, int bRefresh, int bResetCursorItem, int bCheckMode, int bRecharge);
int __stdcall ITEMS_CheckItemTypeIdByItemId(int nItemId, int nItemType);
D2ItemsTxt* __stdcall DATATBLS_GetItemsTxtRecord(int nItemId);

int gnSamples = 12;

namespace
{
struct Seen { int nLo, nHi, nLeast, nMost, nCount; };
std::map<std::tuple<int, int, int, int>, Seen> gUnique;   // quality, row, stat, layer
int gnItems[10], gnStats[10], gnIn[10], gnNone[10], gnOut[10], gnNoRange[10], gnWeak[10];

void Check(D2UnitStrc* pItem, int nState = 0)   // a runeword counts as quality 2
{
    const int q = nState ? 2 : pItem->pItemData->dwQualityNo, nRow = pItem->pItemData->dwFileIndex;
    ITEMS_SetItemFlag(pItem, 0x10, 1);
    ++gnItems[q];
    D2StatListStrc* pLo = STATLIST_AllocStatList(pItem->pMemoryPool, 0, 0, 4, pItem->dwUnitId);
    D2StatListStrc* pHi = STATLIST_AllocStatList(pItem->pMemoryPool, 0, 0, 4, pItem->dwUnitId);
    D2StatListStrc* pHas = STATLIST_GetStatListFromUnitStateAndFlag(pItem, nState, 0x40);
    if (!IBLIS_ItemRanges(pItem, 0, pLo, pHi))
        ++gnNoRange[q];
    else if (pHas)
        for (int nStat = 0; nStat < 359; ++nStat)
        {
            D2StatStrc aStats[64];
            const int n = D2COMMON_11269_CopyStats(pHas, nStat, aStats, 64);
            for (int i = 0; i < n; ++i)
            {
                const int v = aStats[i].nValue, nLayer = aStats[i].nLayer;
                const int nLo = STATLIST_GetStatValue(pLo, nStat, nLayer), nHi = STATLIST_GetStatValue(pHi, nStat, nLayer);
                ++gnStats[q];
                if (!nLo && !nHi)
                {
                    ++gnNone[q];
                    static std::map<std::pair<int, int>, int> aSaid;
                    if (!aSaid[{q, nStat}]++)
                        printf("none q %d class %d row %d stat %d layer %d = %d\n", q, pItem->dwClassId, nRow, nStat, nLayer, v);
                }
                else if (v < nLo && (nStat == 17 || nStat == 18))
                    ++gnWeak[q];   // one of two enhanced damage affixes on a weak weapon became +1 to maximum damage
                else if (v > nHi && (nStat == 22 || nStat == 24 || nStat == 160) && v <= nHi + 2)
                    ++gnWeak[q];   // and this is that 1
                else if (v < nLo || v > nHi)
                {
                    if (gnOut[q]++ < 25)
                        printf("OUT q %d class %d row %d stat %d layer %d = %d not in %d..%d\n", q, pItem->dwClassId, nRow, nStat, nLayer, v, nLo, nHi);
                }
                else
                {
                    ++gnIn[q];
                    if ((q == 7 || q == 5) && nLo != nHi)
                    {
                        Seen& s = gUnique.insert({ std::make_tuple(q, nRow, nStat, nLayer), Seen{ nLo, nHi, v, v, 0 } }).first->second;
                        s.nLeast = std::min(s.nLeast, v);
                        s.nMost = std::max(s.nMost, v);
                        ++s.nCount;
                    }
                }
            }
        }
    STATLIST_FreeStatList(pLo);
    STATLIST_FreeStatList(pHi);
}

void CaseRanges(const replay::Functions& f)
{
    if (!Level2(f))
        return;
    f.DATATBLS_LoadAllTxts(0, 1, 0);
    unsigned int nSeed = 1;
    int nItemsTxt = 0;
    while (DATATBLS_GetItemsTxtRecord(nItemsTxt))
        ++nItemsTxt;
    for (int s = 0; s < gnSamples; ++s)
    {
        D2GameStrc* pGame = Level4Game(f, 2, 1000 + s, 0);
        int nX = 0, nY = 0;
        D2ActiveRoomStrc* pRoom = pGame && pGame->pAct[0] ? f.DUNGEON_FindActSpawnLocationEx(pGame->pAct[0], 2, 0, &nX, &nY, 2) : 0;
        D2UnitStrc* pMonster = pRoom ? f.D2GAME_SpawnMonster(pGame, pRoom, nX, nY, 2, 1, -1, 0) : 0;
        if (!pMonster)
            continue;
        auto fMake = [&](int nId, int q)
        {
            nSeed = nSeed * 1103515245 + 12345;
            return D2GAME_CreateItemUnit(pMonster, nId, pGame, 4, q, 0, 0, 99, 1, nSeed, nSeed ^ 0x5A5A5A5A);
        };
        for (int nId = 0; nId < nItemsTxt; ++nId)
            for (int q = 3; q <= 8; ++q)
                if (q != 8)
                    if (D2UnitStrc* pItem = fMake(nId, q))
                        if ((int)pItem->pItemData->dwQualityNo == q)
                            Check(pItem);
        for (int i = 0; i < DATATBLS_GetCubemainTxtRecordCount(); ++i)
        {
            D2CubeMainTxt* pCube = DATATBLS_GetCubemainTxtRecord(i);
            if (!pCube->nEnabled || pCube->pOutputItem[0].nQuality != 8)
                continue;
            for (int nId = 0; nId < nItemsTxt; ++nId)
            {
                const D2CubeInputItem& tIn = pCube->pInputItem[0];
                if ((tIn.wInputFlags & 1) ? nId != tIn.wItem : !ITEMS_CheckItemTypeIdByItemId(nId, tIn.wItem))
                    continue;
                D2UnitStrc* pItem = fMake(nId, 8);
                if (!pItem || pItem->pItemData->dwQualityNo != 8)
                    continue;
                for (int j = 0; j < 5; ++j)
                {
                    const D2CubeParam& tParam = pCube->pOutputItem[0].pParam[j];
                    D2PropertyStrc tProperty = { tParam.nMod, tParam.nModParam, tParam.nModMin, tParam.nModMax };
                    if (tParam.nMod >= 0)
                        ITEMMODS_AddCraftPropertyList(pItem, &tProperty, 1);
                }
                Check(pItem);
            }
        }
        const D2RuneDataTbl* pWords = DATATBLS_GetRuneDataTables();
        for (int i = 0; i < pWords->nRunesTxtRecordCount; ++i)
        {
            const D2RunesTxt& tWord = pWords->pRunesTxt[i];
            int nRunes = 0;
            while (nRunes < 6 && tWord.nRune[nRunes] > 0)
                ++nRunes;
            D2UnitStrc* pItem = 0;
            for (int nId = 0; tWord.nComplete && nRunes && nId < nItemsTxt; ++nId)
                if (ITEMS_CheckItemTypeIdByItemId(nId, tWord.wIType[0]) && (pItem = fMake(nId, 2)) != 0)
                {
                    if (pItem->pItemData->dwQualityNo == 2 && ITEMS_GetMaxSockets(pItem) >= nRunes)
                        break;
                    pItem = 0;
                }
            if (!pItem)
                continue;
            ITEMS_SetItemFlag(pItem, 0x810, 1);
            ITEMS_SetSockets(pItem, nRunes);
            for (int j = 0; j < nRunes; ++j)
                if (D2UnitStrc* pRune = fMake(tWord.nRune[j], 2))
                {
                    int bPlaced = 0;
                    ITEMS_SetItemFlag(pRune, 0x10, 1);
                    UNITS_ChangeAnimMode(pRune, 4);   // on the cursor
                    D2GAME_ITEMSOCKET_PlaceItem(pGame, 0, pRune->dwUnitId, pItem->dwUnitId, &bPlaced, 0, 0, 0, 0);
                }
            if (ITEMS_CheckItemFlag(pItem, 0x4000000, 0, ""))
                Check(pItem, 171);
        }
        f.SrvFreeGame(gnLevel4Guid, pGame);
    }
    int nBoth = 0, nEnough = 0;
    for (const auto& t : gUnique)
        if (t.second.nCount >= 4 * (t.second.nHi - t.second.nLo + 1))
        {
            ++nEnough;
            if (t.second.nLeast == t.second.nLo && t.second.nMost == t.second.nHi)
                ++nBoth;
        }
    int nBad = 0;
    for (int q = 2; q <= 8; ++q)
    {
        printf("quality %d items %d stats %d in %d none %d OUT %d weak %d; items without ranges %d\n", q, gnItems[q], gnStats[q], gnIn[q], gnNone[q], gnOut[q], gnWeak[q], gnNoRange[q]);
        nBad += gnOut[q] + gnNoRange[q];
    }
    printf("unique and set ranges sampled enough %d, both ends rolled %d\n%s\n", nEnough, nBoth, nBad ? "FAILED" : "ok");
}
}

int main(int argc, char** argv)
{
    for (int i = 1; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--mpq"))
            gMpqs.push_back(argv[i + 1]);
        else if (!strcmp(argv[i], "--samples"))
            gnSamples = atoi(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    static const Case tCase = { "ranges", CaseRanges, 1 };
    gpCase = &tCase;
    return replay::Start(1, RunCase);
}
