// The better-diablo mod's cube recipes (Mods/better-diablo/patches/base/cubemain.patch.txt): the server transmutes the inputs
// of every enabled recipe that gives an item, and the result must be what the row says, alone in the cube. Then what must not
// work: a circlet doesn't craft. A Linux tool, built as tools/fuzz/server_fuzz.cpp is (a TOOLS entry, engine/linux.sh). Beside
// the program: Mods/better-diablo and Profiles/BD.txt naming it.
//     cube_recipes --mpq PATH...
#define main iblis_replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2Txt.h"
#include "D2TxtItems.h"
#include "D2ItemsWorld.h"
#include "D2CommonApi3.h"
#include "D2GameRecords.h"
#include "D2GameTypes.h"
#include <cstdlib>
#include <string>

extern std::string gsIblisCommandLine __asm__("gsIblisCommandLine");   // its mangled name here has the ABI tag user32.cpp's lacks
extern "C" int IBLIS_StatIdByName(const char* szStat);
int __stdcall STATLIST_UnitGetStatValue(D2UnitStrc* pUnit, int nStatId, unsigned short nLayer);
extern "C" int IBLIS_ItemRanges(D2UnitStrc* pItem, int nState, D2StatListStrc* pLo, D2StatListStrc* pHi);
D2UnitStrc* __fastcall D2GAME_CreateItemUnit(D2UnitStrc* pPlayer, int nItemId, D2GameStrc* pGame, int nSpawnTarget, int nQuality, int bNoSockets, int bNoEthereal, int nItemLevel, int bUseSeed, int dwSeed, int dwItemSeed);
int __fastcall D2GAME_PlaceItem(const char*, int, D2GameStrc*, D2UnitStrc*, int, int, int, int, int, D2InventoryStrc*);
int __fastcall PLRTRADE_HandleTradeButton(D2GameStrc* pGame, D2UnitStrc* pPlayer, unsigned short nButton, unsigned int nGold);
void __stdcall SUNIT_SetInteractInfo(D2UnitStrc* pUnit, int nInteractUnitType, int nInteractUnitGUID);
void __fastcall SUNIT_RemoveUnit(D2GameStrc* pGame, D2UnitStrc* pUnit);
D2UnitStrc* __stdcall INVENTORY_GetFirstItem(D2InventoryStrc* pInventory);
D2UnitStrc* __stdcall INVENTORY_GetNextItem(D2UnitStrc* pItem);
D2UnitStrc* __stdcall INVENTORY_RemoveItemFromInventory(D2InventoryStrc* pInventory, D2UnitStrc* pItem);
unsigned char __stdcall ITEMS_GetInvPage(D2UnitStrc* pItem);
void __stdcall ITEMS_SetInvPage(D2UnitStrc* pItem, unsigned char nPage);
void __stdcall ITEMS_SetItemFlag(D2UnitStrc* pItem, unsigned int dwFlag, int bSet);
void __stdcall ITEMS_SetSockets(D2UnitStrc* pItem, int nSockets);
int __stdcall ITEMS_GetSockets(D2UnitStrc* pItem);
unsigned char __stdcall ITEMS_GetMaxSockets(D2UnitStrc* pItem);
int __stdcall ITEMS_CheckItemTypeIdByItemId(int nItemId, int nItemType);
void __stdcall QUESTRECORD_SetQuestState(D2BitBufferStrc* pQuestRecord, int nQuest, int nState);
int __stdcall DATATBLS_GetItemIdFromItemCode(unsigned int dwCode);
D2ItemsTxt* __stdcall DATATBLS_GetItemsTxtRecord(int nItemId);
D2CubeMainTxt* __stdcall DATATBLS_GetCubemainTxtRecord(int nIndex);
int __fastcall DATATBLS_GetCubemainTxtRecordCount();
D2StatListStrc* __stdcall STATLIST_AllocStatList(D2PoolSystemStrc* pMemPool, unsigned int fFilter, unsigned int dwTimeout, int nUnitType, int nUnitGUID);
void __stdcall STATLIST_FreeStatList(D2StatListStrc* pStatList);
int __stdcall STATLIST_GetStatValue(D2StatListStrc* pStatList, int nStatId, unsigned short nLayer);
D2StatListStrc* __stdcall STATLIST_GetStatListFromUnitStateAndFlag(D2UnitStrc* pUnit, int nState, int nFlag);
extern "C" int IBLIS_ItemCorruption(D2UnitStrc* pItem, D2StatListStrc* pGiven);
void __stdcall STATLIST_SetUnitStat(D2UnitStrc* pUnit, int nStatId, int nValue, int nLayer);
void __fastcall SUNITDMG_ExecuteEvents(D2GameStrc* pGame, D2UnitStrc* pAttacker, D2UnitStrc* pDefender, int bMissile, D2DamageStrc* pDamage);
D2StatListStrc* __fastcall SKILLS_ApplyStateEffect(D2CurseStrc* pCurse);
int __stdcall ITEMS_SerializeItemToBitstream(D2UnitStrc* pItem, unsigned char* pBitstream, int nSize, int bServer, int bSaveItemInv, int bGamble);
D2UnitStrc* __fastcall ITEMS_CreateItemFromBitstream(D2GameStrc* pGame, D2ActiveRoomStrc* pRoom, unsigned char* pBitstream, unsigned int nBufferSize, int bCheckForHeader, D2ItemSaveStrc* pItemSave, unsigned int* pSize, unsigned int dwVersion);

namespace
{
D2GameStrc* gpGame;
D2UnitStrc* gpPlayer;
int gnBad;

// The cube's items; bRemove empties it
int CubeItems(D2UnitStrc** ppLast, bool bRemove = false)
{
    int n = 0;
    for (D2UnitStrc *p = INVENTORY_GetFirstItem(gpPlayer->pInventory), *pNext; p; p = pNext)
    {
        pNext = INVENTORY_GetNextItem(p);
        if (ITEMS_GetInvPage(p) != 3)
            continue;
        ++n;
        if (ppLast)
            *ppLast = p;
        if (bRemove)
        {
            INVENTORY_RemoveItemFromInventory(gpPlayer->pInventory, p);
            SUNIT_RemoveUnit(gpGame, p);
        }
    }
    return n;
}

int Tier(int nId)   // 0 normal, 1 exceptional, 2 elite
{
    const D2ItemsTxt* p = DATATBLS_GetItemsTxtRecord(nId);
    return p->dwCode == p->dwNormCode ? 0 : p->dwCode == p->dwUberCode ? 1 : 2;
}

D2UnitStrc* Put(int nId, int nQuality, int nSockets = 0)
{
    static unsigned int nSeed = 7;
    memset(gpGame->dwUniqueFlags, 0, sizeof(gpGame->dwUniqueFlags));   // each unique again
    nSeed = nSeed * 1103515245 + 12345;
    D2UnitStrc* p = D2GAME_CreateItemUnit(gpPlayer, nId, gpGame, 4, nQuality, 1, 1, 110, 1, nSeed, nSeed ^ 0x5A5A5A5A);
    if (!p)
        return 0;
    if ((int)p->pItemData->dwQualityNo != nQuality)
    {
        SUNIT_RemoveUnit(gpGame, p);
        return 0;
    }
    if (nSockets)
    {
        ITEMS_SetItemFlag(p, 0x800, 1);
        ITEMS_SetSockets(p, nSockets);
    }
    ITEMS_SetItemFlag(p, 0x10, 1);
    ITEMS_SetInvPage(p, 3);
    if (D2GAME_PlaceItem("cube_recipes", 0, gpGame, gpPlayer, p->dwUnitId, 0, 0, 1, 1, 0))
        return p;
    SUNIT_RemoveUnit(gpGame, p);
    return 0;
}

void Transmute()
{
    SUNIT_SetInteractInfo(gpPlayer, 4, 1);   // a cube is open
    PLRTRADE_HandleTradeButton(gpGame, gpPlayer, 0x18, 0);
}

// The inputs of a row; the first is an item of base nBase
bool Fill(const D2CubeMainTxt* pCube, int nBase, D2UnitStrc** ppFirst)
{
    CubeItems(0, true);
    for (int i = 0; i < 7; ++i)
    {
        const D2CubeInputItem& t = pCube->pInputItem[i];
        if (!(t.wInputFlags & 3))
            continue;
        if (t.wInputFlags & 0x40)   // a unique by name (1.14d's Stone of Jordan rows)
            return false;
        int nId = i ? (int)t.wItem : nBase;
        if (i && !(t.wInputFlags & 1))
            for (nId = 0; !ITEMS_CheckItemTypeIdByItemId(nId, t.wItem) || !DATATBLS_GetItemsTxtRecord(nId)->nSpawnable;)
                if (!DATATBLS_GetItemsTxtRecord(++nId))
                    return false;
        for (int n = t.nQuantity > 1 ? t.nQuantity : 1; n; --n)
        {
            const int nQuality = t.nQuality ? t.nQuality : ITEMS_CheckItemTypeIdByItemId(nId, 58) ? 4 : 2;   // 58: a jewel
            D2UnitStrc* p = Put(nId, nQuality, (t.wInputFlags & 8) ? 1 : 0);
            if (!p)
                return false;
            if (!i)
                *ppFirst = p;
        }
    }
    return true;
}

// What the popup makes red (0685): of a changed item the stats its corruption gave, all of them on it, and its sockets only if it
// got them so. A new rare is corrupted as well (0689), a charm made anew only marked.
bool GivenFits(D2UnitStrc* p, bool bNone, bool bNew)
{
    D2StatListStrc* pGiven = STATLIST_AllocStatList(p->pMemoryPool, 0, 0, 4, p->dwUnitId);
    D2StatListStrc* pOwn = STATLIST_GetStatListFromUnitStateAndFlag(p, 0, 0x40);   // enhanced damage and defense are in no total
    bool bFits = IBLIS_ItemCorruption(p, pGiven) != 0;
    int nGiven = 0;
    for (int i = 0; i < 359; ++i)   // 1.14d's stats
    {
        if (!STATLIST_GetStatValue(pGiven, i, 0))
            continue;
        ++nGiven;
        bFits = bFits && (STATLIST_GetStatValue(pOwn, i, 0) || STATLIST_UnitGetStatValue(p, i, 0));
    }
    bFits = bFits && (nGiven > 0 || STATLIST_UnitGetStatValue(p, IBLIS_StatIdByName("item_corruption"), 0) > 0) == !bNone
        && (bNew ? !STATLIST_GetStatValue(pGiven, 194, 0) || ITEMS_GetSockets(p) > 0 : (STATLIST_GetStatValue(pGiven, 194, 0) != 0) == (ITEMS_GetSockets(p) > 0));
    STATLIST_FreeStatList(pGiven);
    return bFits;
}

// A corrupted item's stats are the same after a save (0689: 1.14d's thorns a level has bits for 31 eighths alone)
bool SavesWhole(D2UnitStrc* p)
{
    static unsigned char aBytes[4096];
    const int nSize = ITEMS_SerializeItemToBitstream(p, aBytes, sizeof(aBytes), 1, 1, 0);
    D2ItemSaveStrc tSave;
    unsigned int nUsed = 0;
    ITEMS_GetCompactItemDataFromBitstream(aBytes, nSize, 1, &tSave, 0x60);
    D2UnitStrc* pBack = ITEMS_CreateItemFromBitstream(gpGame, 0, aBytes, nSize, 1, &tSave, &nUsed, 0x60);
    bool bSame = pBack != 0;
    for (const char* sz : { "item_healafterhit", "item_curse_resistance", "item_corrupt_thorns_perlevel", "item_corruption", "item_corrupted" })
        bSame = bSame && STATLIST_UnitGetStatValue(p, IBLIS_StatIdByName(sz), 0) == STATLIST_UnitGetStatValue(pBack, IBLIS_StatIdByName(sz), 0);
    if (pBack)
        SUNIT_RemoveUnit(gpGame, pBack);
    return bSame;
}

// Worldstone Shards: the shares of sockets and of rares each kind of item gets, that an item is corrupted once, and that each
// modifier of the kind comes up. nHoles: sockets it has before.
void Corruption()
{
    struct { const char* szCode, * szShard; int nQuality, nSock, nRare, nLow, nHigh, nHoles; } const aKinds[] =
    {
        { "uar ", "wss ", 2, 50, 50, 1, 3 }, { "7cr ", "wss ", 2, 50, 50, 2, 4 }, { "7gd ", "wss ", 2, 50, 50, 3, 6 }, { "uar ", "wss ", 7, 25, 25, 1, 3 },
        { "7gd ", "wss ", 7, 25, 25, 3, 6 }, { "rin ", "wss ", 4, 0, 25, 0, 0 }, { "ulg ", "wss ", 2, 0, 50, 0, 0 }, { "cm1 ", "tws ", 7, 0, 0, 0, 0 },
        { "uar ", "wss ", 7, 0, 25, 1, 1, 1 }, { "7gd ", "wss ", 7, 0, 25, 1, 1, 1 }, { "bkf ", "wss ", 2, 0, 50, 0, 0 },   // the last: a throwing knife
        { "uit ", "wss ", 7, 25, 25, 1, 3 }, { "uhm ", "wss ", 7, 25, 25, 1, 3 }, { "lbt ", "wss ", 7, 0, 25 }, { "lgl ", "wss ", 7, 0, 25 },
        { "lbl ", "wss ", 7, 0, 25 }, { "amu ", "wss ", 4, 0, 25 },
    };
    const int N = 1000;
    const int nCorrupted = IBLIS_StatIdByName("item_corrupted"), nShard = DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)"wss ");
    for (const auto& t : aKinds)
    {
        const int nId = DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)t.szCode);
        int nMade = 0, nSock = 0, nRare = 0, nMagic = 0, nWrong = 0, nUnseen = 0;
        int aSeen[512] = {};
        for (int i = 0; i < N; ++i)
        {
            CubeItems(0, true);
            if (!Put(nId, t.nQuality, t.nHoles) || !Put(DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)t.szShard), 2))
                continue;
            ++nMade;
            Transmute();
            D2UnitStrc* p = 0;
            if (CubeItems(&p) != 1 || (int)p->dwClassId != nId || STATLIST_UnitGetStatValue(p, nCorrupted, 0) != 1)
            {
                ++nWrong;
                continue;
            }
            const int nQuality = p->pItemData->dwQualityNo, nHoles = ITEMS_GetSockets(p);
            const int nNumber = STATLIST_UnitGetStatValue(p, IBLIS_StatIdByName("item_corruption"), 0);
            const bool bMarked = t.nQuality == 2 && nQuality == 2 && !t.nSock;   // a white item that takes no sockets
            nWrong += !GivenFits(p, nQuality == 4 && t.nQuality == 7 || bMarked, nQuality != t.nQuality || t.nHoles) || !SavesWhole(p);
            ++aSeen[nNumber & 511];
            nRare += nQuality == 6;
            nMagic += nQuality == 4;
            nSock += nQuality == t.nQuality && nHoles && !t.nHoles;
            nWrong += nQuality == t.nQuality && nHoles && (nHoles < t.nLow || nHoles > t.nHigh);
            if (i < 20 && t.szShard[0] == 'w')   // a second shard does nothing
                nWrong += !Put(nShard, 2) || (Transmute(), CubeItems(0) != 2);
        }
        const auto Off = [&](int n, int nPercent) { return abs(n * 100 - nMade * nPercent) > nMade * 6; };
        for (int r = 0; t.nQuality != 2 && r < DATATBLS_GetCubemainTxtRecordCount(); ++r)
        {
            const D2CubeMainTxt* pRow = DATATBLS_GetCubemainTxtRecord(r);
            if (pRow->nEnabled && pRow->pOutputItem[0].nType == 5 && pRow->nValue && (pRow->nParam & 8) && pRow->pInputItem[1].wItem == nShard
                && pRow->pOutputItem[0].pParam[3].nMod >= 0 && pRow->pOutputItem[0].pParam[1].nMod != pRow->pOutputItem[0].pParam[3].nMod
                && !(pRow->nParam & 3) && ITEMS_CheckItemTypeIdByItemId(nId, pRow->pInputItem[0].wItem))
                nUnseen += !aSeen[pRow->pOutputItem[0].pParam[3].nModMin & 511];
        }
        const int bBad = nMade < N / 2 || nWrong || nUnseen > 1 || Off(nSock, t.nSock) || Off(nRare, t.nRare) || (t.szShard[0] == 't' && Off(nMagic, 20));
        gnBad += bBad;
        printf("%scorrupt %squality %d: %d, sockets %d, rare %d, magic %d, wrong %d, never given %d\n", bBad ? "BAD " : "", t.szCode, t.nQuality, nMade, nSock, nRare, nMagic, nWrong, nUnseen);
    }
    // a white item with sockets isn't corrupted, nor a runeword
    for (const int bRuneword : { 0, 1 })
    {
        CubeItems(0, true);
        D2UnitStrc* p = Put(DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)"uar "), 2, 1);
        if (p && bRuneword)
            ITEMS_SetItemFlag(p, 0x4000000, 1);
        const int bPut = p && Put(nShard, 2);
        Transmute();
        const int bBad = !bPut || CubeItems(0) != 2 || STATLIST_UnitGetStatValue(p, nCorrupted, 0);
        gnBad += bBad;
        printf("%s%s refused\n", bBad ? "BAD not " : "", bRuneword ? "runeword" : "white item with sockets");
    }
    CubeItems(0, true);
}

// What the new stats do (0689): life at a hit, and a curse cut short, by 75 in a hundred at most
void NewStats(const replay::Functions& f)
{
    int nX = 0, nY = 0;
    D2ActiveRoomStrc* pRoom = f.DUNGEON_FindActSpawnLocationEx(gpGame->pAct[0], 2, 0, &nX, &nY, 2);   // no blow lands in town
    D2UnitStrc* pMonster = 0;
    for (int i = 0; i < 400 && !pMonster; ++i)
        pMonster = f.D2GAME_SpawnMonster(gpGame, pRoom, nX + i % 20 - 10, nY + i / 20 - 10, 5, 1, -1, 0);
    STATLIST_SetUnitStat(gpPlayer, 7, 1000 << 8, 0);
    STATLIST_SetUnitStat(gpPlayer, 6, 100 << 8, 0);
    STATLIST_SetUnitStat(gpPlayer, IBLIS_StatIdByName("item_healafterhit"), 5, 0);
    for (int bMissile = 0; pMonster && bMissile < 2; ++bMissile)
    {
        D2DamageStrc tHit;
        memset(&tHit, 0, sizeof(tHit));
        tHit.wResultFlags = 1;
        tHit.dwHitFlags = 0x20;   // a missile that carries the weapon's damage
        SUNITDMG_ExecuteEvents(gpGame, gpPlayer, pMonster, bMissile, &tHit);
    }
    const int nLife = STATLIST_UnitGetStatValue(gpPlayer, 6, 0) >> 8;
    printf("%slife after two hits of 5: %d of 100\n", !pMonster || nLife != 110 ? ++gnBad, "BAD " : "", nLife);
    for (const int nGiven : { 0, 20, 90 })
    {
        STATLIST_SetUnitStat(gpPlayer, IBLIS_StatIdByName("item_curse_resistance"), nGiven, 0);
        D2CurseStrc tCurse;
        memset(&tCurse, 0, sizeof(tCurse));
        tCurse.pUnit = tCurse.pTarget = gpPlayer;
        tCurse.nSkill = 66;   // Amplify Damage
        tCurse.nSkillLevel = 1 + nGiven;
        tCurse.nDuration = 1000;
        tCurse.nState = 9;
        const bool bGiven = SKILLS_ApplyStateEffect(&tCurse) != 0;
        const int nWant = 1000 - 10 * (nGiven < 75 ? nGiven : 75);
        printf("%scurse of 1000 frames with %d: %d\n", !bGiven || tCurse.nDuration != nWant ? ++gnBad, "BAD " : "", nGiven, tCurse.nDuration);
    }
}

void CaseCube(const replay::Functions& f)
{
    if (!Level2(f))
        return;
    f.DATATBLS_LoadAllTxts(0, 1, 0);
    gpGame = Level4Game(f, 2, 1234, 4);
    int nX = 0, nY = 0;
    D2ActiveRoomStrc* pRoom = f.DUNGEON_FindActSpawnLocationEx(gpGame->pAct[0], 1, 0, &nX, &nY, 2);
    D2ClientStrc* pClient = f.ClientAddToGame(gpGame, 300, 1, "Cube", "", 0, 0, 0, 0);
    f.D2GAME_SAVE_GetUnitDataFromFile(gpGame, pClient, "Cube", 0, &gpPlayer, 0, 0, 0);
    f.CLIENTS_SpawnPlayer(pClient, gpPlayer, gpGame, pRoom, nX, nY);
    const int nRows = DATATBLS_GetCubemainTxtRecordCount();
    int nDone = 0, nTried = 0, nSkipped = 0, nItemsTxt = 0, nCrafted = 0, nNoRange = 0;
    while (DATATBLS_GetItemsTxtRecord(nItemsTxt))
        ++nItemsTxt;
    for (int r = 0; r < nRows; ++r)
    {
        const D2CubeMainTxt* pCube = DATATBLS_GetCubemainTxtRecord(r);
        const D2CubeOutputItem& tOut = pCube->pOutputItem[0];
        const D2CubeInputItem& tIn = pCube->pInputItem[0];
        if (!pCube->nEnabled || pCube->nOp || tOut.nType < 5 || (tOut.nType == 5 && pCube->nValue))   // the last: Corruption
            continue;
        int nMade = 0;
        for (int nId = 0; nId < nItemsTxt; ++nId)
        {
            const D2ItemsTxt* pTxt = DATATBLS_GetItemsTxtRecord(nId);
            if ((tIn.wInputFlags & 1) ? tIn.wItem != 0xFFFF && nId != tIn.wItem   // 0xFFFF: any item
                                      : !pTxt->nSpawnable || !ITEMS_CheckItemTypeIdByItemId(nId, tIn.wItem))
                continue;
            const int nTier = Tier(nId);
            if (((tIn.wInputFlags & 0x100) && nTier) || ((tIn.wInputFlags & 0x200) && nTier != 1) || nMade == 6)
                continue;
            D2UnitStrc* pFirst = 0;
            if (!Fill(pCube, nId, &pFirst))
                continue;
            if ((tOut.nType == 255 || tOut.nType == 254) && (tOut.wItemFlags & 2) && !ITEMS_GetMaxSockets(pFirst))
                continue;
            ++nMade;
            ++nTried;
            const int nQuality = pFirst->pItemData->dwQualityNo, nFile = pFirst->pItemData->dwFileIndex;
            Transmute();
            D2UnitStrc* pLast = 0;
            const int n = CubeItems(&pLast);
            const char* szBad = 0;
            if (n != 1 || !pLast)
                szBad = "not one item";
            else if (tOut.nQuality && (int)pLast->pItemData->dwQualityNo != tOut.nQuality)
                szBad = "quality";
            else if ((tOut.wItemFlags & 1) && ((int)pLast->pItemData->dwQualityNo != nQuality || (int)pLast->pItemData->dwFileIndex != nFile))
                szBad = "another item";
            else if ((tOut.wItemFlags & 0x80) && Tier(pLast->dwClassId) != 1)
                szBad = "not exceptional";
            else if ((tOut.wItemFlags & 0x100) && Tier(pLast->dwClassId) != 2)
                szBad = "not elite";
            else if (tOut.nType == 252 && pLast->dwClassId != tOut.wBaseItemId)
                szBad = "another base";
            else if (tOut.nType == 255 && !(tOut.wItemFlags & 0x180) && (int)pLast->dwClassId != nId)
                szBad = "another base";
            else if (tOut.nQuality == 8)
            {
                D2StatListStrc* pLo = STATLIST_AllocStatList(pLast->pMemoryPool, 0, 0, 4, pLast->dwUnitId);
                D2StatListStrc* pHi = STATLIST_AllocStatList(pLast->pMemoryPool, 0, 0, 4, pLast->dwUnitId);
                ITEMS_SetItemFlag(pLast, 0x10, 1);
                ++nCrafted;
                if (!IBLIS_ItemRanges(pLast, 0, pLo, pHi))
                    ++nNoRange;
                STATLIST_FreeStatList(pLo);
                STATLIST_FreeStatList(pHi);
            }
            if (szBad)
            {
                ++gnBad;
                printf("BAD row %d item %.4s: %s (%d in the cube, quality %d class %.4s)\n", r, (const char*)&pTxt->dwCode, szBad, n,
                       pLast ? (int)pLast->pItemData->dwQualityNo : -1, pLast ? (const char*)&DATATBLS_GetItemsTxtRecord(pLast->dwClassId)->dwCode : "-");
            }
        }
        if (nMade)
            ++nDone;
        else
        {
            ++nSkipped;
            printf("row %d not tried (no input could be made)\n", r);
        }
    }
    Corruption();
    NewStats(f);
    // The cow portal in Hell for a character that killed the Cow King there (quest 4's flag 10), and Baal (40's 0)
    CubeItems(0, true);
    QUESTRECORD_SetQuestState(gpPlayer->pPlayerData->pQuestData[2], 4, 10);
    QUESTRECORD_SetQuestState(gpPlayer->pPlayerData->pQuestData[2], 40, 0);
    const int nCows = Put(DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)"leg "), 2) && Put(DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)"tbk "), 2);
    Transmute();
    printf("%scow portal: %d items left\n", !nCows || CubeItems(0) ? ++gnBad, "BAD " : "", CubeItems(0));
    // A blood helm's inputs with a circlet: nothing happens
    const char* const aszCirclet[] = { "ci0 ", "jew ", "r08 ", "gpr " };
    CubeItems(0, true);
    for (int i = 0; i < 4; ++i)
        if (!Put(DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)aszCirclet[i]), i < 2 ? 4 : 2))
            printf("BAD circlet input %d\n", i), ++gnBad;
    Transmute();
    if (CubeItems(0) != 4)
        printf("BAD a circlet crafts\n"), ++gnBad;
    // An item whose random affixes fit a second recipe has no ranges: a few may, not a recipe's every item
    if (!nCrafted || nNoRange * 20 > nCrafted)
        ++gnBad;
    printf("crafted %d, without ranges %d\n", nCrafted, nNoRange);
    printf("rows %d done %d not tried %d transmutes %d bad %d\n%s\n", nRows, nDone, nSkipped, nTried, gnBad, gnBad || nRows < 400 ? "FAILED" : "ok");
}
}

int main(int argc, char** argv)
{
    gsIblisCommandLine = "Game -profile BD";
    for (int i = 1; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--mpq"))
            gMpqs.push_back(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    static const Case tCase = { "cube", CaseCube, 1 };
    gpCase = &tCase;
    return replay::Start(1, RunCase);
}
