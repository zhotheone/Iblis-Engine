// The better-diablo mod's Heralds and Sunder charms (engine/patches/0679): kills in a corrupted zone bring Heralds as often as the
// zone's curve says, named and dropping by their tier; Latent charms come from them alone; each becomes its Renewed charm in the
// cube; and what a charm takes from the resistances is the same after a save. A Linux tool, built and run as
// tests/cube_recipes_test.cpp is.
//     heralds --mpq PATH...
#define main iblis_replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2Txt.h"
#include "D2TxtItems.h"
#include "D2ItemsWorld.h"
#include "D2DataTbls.h"
#include <string>

#include "D2GameTypes.h"
extern std::string gsIblisCommandLine __asm__("gsIblisCommandLine");
extern D2DataTablesStrc* sgptDataTables;
int __stdcall FOG_GetLinkIndex(D2TxtLinkStrc* pLink, const char* szText, int bLogError);
extern "C" int IBLIS_HeraldState(int bHerald);
extern "C" int IBLIS_TerrorHeraldChance(int nDifficulty, int nTier, int nKills);
extern "C" const wchar_t* IBLIS_HeraldTierName(int nNameSeed);
extern "C" int MONSTERUNIQUE_IblisHeraldTier(D2GameStrc* pGame);
extern "C" void MONSTERUNIQUE_IblisHeraldKill(D2GameStrc* pGame, D2UnitStrc* pDefender, D2UnitStrc* pAttacker);
int __stdcall STATLIST_UnitGetStatValue(D2UnitStrc* pUnit, int nStatId, unsigned short nLayer);
void __stdcall STATLIST_SetUnitStat(D2UnitStrc* pUnit, int nStatId, int nValue, int nLayer);
int __stdcall STATES_CheckState(D2UnitStrc* pUnit, int nState);
D2UnitStrc* __fastcall D2GAME_CreateItemUnit(D2UnitStrc* pPlayer, int nItemId, D2GameStrc* pGame, int nSpawnTarget, int nQuality, int bNoSockets, int bNoEthereal, int nItemLevel, int bUseSeed, int dwSeed, int dwItemSeed);
int __fastcall D2GAME_PlaceItem(const char*, int, D2GameStrc*, D2UnitStrc*, int, int, int, int, int, D2InventoryStrc*);
int __fastcall PLRTRADE_HandleTradeButton(D2GameStrc* pGame, D2UnitStrc* pPlayer, unsigned short nButton, unsigned int nGold);
void __fastcall SUNITDMG_CalculateTotalDamage(D2GameStrc* pGame, D2UnitStrc* pAttacker, D2UnitStrc* pDefender, D2DamageStrc* pDamage);
void __stdcall SUNIT_SetInteractInfo(D2UnitStrc* pUnit, int nInteractUnitType, int nInteractUnitGUID);
void __fastcall SUNIT_RemoveUnit(D2GameStrc* pGame, D2UnitStrc* pUnit);
D2UnitStrc* __stdcall INVENTORY_GetFirstItem(D2InventoryStrc* pInventory);
D2UnitStrc* __stdcall INVENTORY_GetNextItem(D2UnitStrc* pItem);
D2UnitStrc* __stdcall INVENTORY_RemoveItemFromInventory(D2InventoryStrc* pInventory, D2UnitStrc* pItem);
unsigned char __stdcall ITEMS_GetInvPage(D2UnitStrc* pItem);
void __stdcall ITEMS_SetInvPage(D2UnitStrc* pItem, unsigned char nPage);
void __stdcall ITEMS_SetItemFlag(D2UnitStrc* pItem, unsigned int dwFlag, int bSet);
int __stdcall DATATBLS_GetItemIdFromItemCode(unsigned int dwCode);
int __stdcall ITEMS_SerializeItemToBitstream(D2UnitStrc* pItem, unsigned char* pBitstream, int nSize, int bServer, int bSaveItemInv, int bGamble);
int __stdcall ITEMS_DecodeItemFromBitstream(D2UnitStrc* pItem, unsigned char* pBitstream, int nSize, int bCheckForHeader, int* pSocketedItemCount, unsigned int dwVersion, int* pFail);

namespace
{
D2GameStrc* gpGame;
D2UnitStrc* gpPlayer;
int gnBad;

struct Charm { const char* szName; int nSunder, nResist, nLow, nHigh, nRenewed; const char* aszWith[5]; };
const Charm aCharms[] =
{
    { "Cold Rupture", 187, 43, -90, -70, -70, { "r17 ", "gpb ", "wss " } }, { "Flame Rift", 189, 39, -90, -70, -70, { "r16 ", "gpr ", "wss " } },
    { "Crack of the Heavens", 190, 41, -90, -70, -70, { "r19 ", "gpy ", "wss " } }, { "Rotting Fissure", 191, 45, -90, -70, -70, { "r18 ", "gpg ", "wss " } },
    { "Bone Break", 192, 36, -20, -10, -10, { "r21 ", "gpv ", "wss " } }, { "Black Cleft", 193, 37, -65, -45, -45, { "r23 ", "gpw ", "wss ", "wss ", "wss " } },
};

void Bad(const char* szWhat, const char* szOf, int n)
{
    ++gnBad;
    printf("BAD %s: %s (%d)\n", szOf, szWhat, n);
}

const char* UniqueName(D2UnitStrc* p)
{
    return p && p->pItemData->dwQualityNo == 7 && (int)p->pItemData->dwFileIndex >= 0 ? sgptDataTables->pUniqueItemsTxt[p->pItemData->dwFileIndex].szName : "";
}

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

D2UnitStrc* Make(const char* szCode)
{
    static unsigned int nSeed = 7;
    nSeed = nSeed * 1103515245 + 12345;
    return D2GAME_CreateItemUnit(gpPlayer, DATATBLS_GetItemIdFromItemCode(*(const unsigned int*)szCode), gpGame, 4, 2, 1, 1, 99, 1, nSeed, nSeed ^ 0x5A5A5A5A);
}

bool ToCube(D2UnitStrc* p)
{
    ITEMS_SetItemFlag(p, 0x10, 1);
    ITEMS_SetInvPage(p, 3);
    return D2GAME_PlaceItem("heralds", 0, gpGame, gpPlayer, p->dwUnitId, 0, 0, 1, 1, 0) != 0;
}

// The item written as a save has it and read into another of its base: every stat the same
void CheckSaved(D2UnitStrc* pItem)
{
    static unsigned char aBits[0x400];
    memset(aBits, 0, sizeof(aBits));
    ITEMS_SetItemFlag(pItem, 0x10, 1);
    const int nSize = ITEMS_SerializeItemToBitstream(pItem, aBits, sizeof(aBits), 1, 1, 0);
    D2UnitStrc* pRead = Make("wss ");
    int nSocketed = 0, nFail = 1;
    ITEMS_DecodeItemFromBitstream(pRead, aBits, sizeof(aBits), 1, &nSocketed, 96, &nFail);
    if (!nSize || nFail || strcmp(UniqueName(pRead), UniqueName(pItem)))
        Bad("not read back", UniqueName(pItem), nSize);
    for (int i = 0; i < sgptDataTables->nItemStatCostTxtRecordCount; ++i)
        if (sgptDataTables->pItemStatCostTxt[i].nSaveBits && STATLIST_UnitGetStatValue(pRead, i, 0) != STATLIST_UnitGetStatValue(pItem, i, 0))
        {
            printf("stat %d was %d, read %d\n", i, STATLIST_UnitGetStatValue(pItem, i, 0), STATLIST_UnitGetStatValue(pRead, i, 0));
            Bad("a stat changed in the save", UniqueName(pItem), i);
        }
    SUNIT_RemoveUnit(gpGame, pRead);
}

void CaseHeralds(const replay::Functions& f)
{
    if (!Level2(f))
        return;
    f.DATATBLS_LoadAllTxts(0, 1, 0);
    gpGame = Level4Game(f, 2, 1234, 4);
    int nX = 0, nY = 0;
    D2ActiveRoomStrc* pRoom = f.DUNGEON_FindActSpawnLocationEx(gpGame->pAct[0], 2, 0, &nX, &nY, 2);   // Blood Moor, zone 0
    D2ClientStrc* pClient = f.ClientAddToGame(gpGame, 300, 1, "Herald", "", 0, 0, 0, 0);
    f.D2GAME_SAVE_GetUnitDataFromFile(gpGame, pClient, "Herald", 0, &gpPlayer, 0, 0, 0);
    f.CLIENTS_SpawnPlayer(pClient, gpPlayer, gpGame, pRoom, nX, nY);
    D2UnitStrc* pMonster = f.D2GAME_SpawnMonster(gpGame, pRoom, nX + 5, nY, 5, 1, -1, 0);
    const int nTC = FOG_GetLinkIndex(sgptDataTables->pTreasureClassExLinker, "PD2 Latent Sunder", 0);

    // the kills: no Herald in the first 40, then as many as the curve's sum says
    const int nKills = 1500;
    double fExpected = 0;
    for (int i = 1; i <= nKills; ++i)
        fExpected += IBLIS_TerrorHeraldChance(2, 1, i) / 10000.0;
    if (IBLIS_TerrorHeraldChance(2, 1, 40) || IBLIS_TerrorHeraldChance(1, 1, 500) || IBLIS_TerrorHeraldChance(2, 1, 300) <= 0)
        Bad("the chance", "curve", IBLIS_TerrorHeraldChance(2, 1, 40));
    for (int i = 0; i < nKills; ++i)
        MONSTERUNIQUE_IblisHeraldKill(gpGame, pMonster, gpPlayer);
    D2UnitStrc* pHerald = 0;
    for (int t = 0; t < 140; ++t)
    {
        STATLIST_SetUnitStat(gpPlayer, 7, 8000 << 8, 0);
        STATLIST_SetUnitStat(gpPlayer, 6, 8000 << 8, 0);
        f.GAME_UpdateProgress(gpGame);
    }
    int nHeralds = 0;
    for (int i = 0; i < 4000; ++i)
        if (D2UnitStrc* p = f.SUNIT_GetServerUnit(gpGame, 1, i))
            if (STATES_CheckState(p, IBLIS_HeraldState(1)))
            {
                ++nHeralds;
                pHerald = p;
                if (p->pMonsterData->wNameSeed != 0xFFE1 || !IBLIS_HeraldTierName(p->pMonsterData->wNameSeed))
                    Bad("its name", "Herald", p->pMonsterData->wNameSeed);
            }
    printf("%d kills: %d Heralds, %.1f expected\n", nKills, nHeralds, fExpected);
    if (nHeralds < fExpected * 0.5 || nHeralds > fExpected * 1.5)
        Bad("how many", "Heralds", nHeralds);
    if (!pHerald)
        return;
    for (int nTier = 1; nTier <= 6; ++nTier)
    {
        if (MONSTERUNIQUE_IblisHeraldTier(gpGame) != (nTier > 5 ? 5 : nTier))
            Bad("after its death", "tier", nTier);
        MONSTERUNIQUE_IblisHeraldKill(gpGame, pHerald, gpPlayer);
    }

    // each charm's stat: a monster immune to its element (120) takes 5% of the damage with it, none without
    for (const Charm& t : aCharms)
    {
        STATLIST_SetUnitStat(pMonster, t.nResist, 120, 0);
        int anDamage[2];
        for (int i = 0; i < 2; ++i)
        {
            STATLIST_SetUnitStat(gpPlayer, t.nSunder, i * 300, 0);
            D2DamageStrc tDamage = {};
            int& nDamage = t.nResist == 36 ? tDamage.dwPhysDamage : t.nResist == 37 ? tDamage.dwMagDamage : t.nResist == 39 ? tDamage.dwFireDamage
                : t.nResist == 41 ? tDamage.dwLtngDamage : t.nResist == 43 ? tDamage.dwColdDamage : tDamage.dwPoisDamage;
            nDamage = 100000;
            tDamage.dwPoisLen = 100;
            tDamage.dwDamageRate = 1024;
            SUNITDMG_CalculateTotalDamage(gpGame, gpPlayer, pMonster, &tDamage);
            anDamage[i] = nDamage;
        }
        printf("%s: %d of 100000 on an immune monster, %d with the charm\n", t.szName, anDamage[0], anDamage[1]);
        if (anDamage[0] > 0 || anDamage[1] < 4000 || anDamage[1] > 6000)
            Bad("its damage", t.szName, anDamage[1]);
        STATLIST_SetUnitStat(gpPlayer, t.nSunder, 0, 0);
        STATLIST_SetUnitStat(pMonster, t.nResist, 0, 0);
    }

    // the charms: none from a plain monster; from a Herald, each kind
    D2UnitStrc* apItems[8] = {};
    int nDropped = 0;
    for (int i = 0; i < 200; ++i)
        f.ITEMS_DropTreasureClassById(gpGame, pMonster, gpPlayer, nTC, 0, 88, 1, apItems, &nDropped, 8);
    if (nTC <= 0 || nDropped)
        Bad("drops Latent charms", "a plain monster", nDropped);
    int nTried = 0;
    for (const Charm& t : aCharms)
        for (int nTimes = 0, i = 0; nTimes < 25 && i < 6000; ++i)
        {
            nDropped = 0;
            f.ITEMS_DropTreasureClassById(gpGame, pHerald, gpPlayer, nTC, 0, 88, 1, apItems, &nDropped, 8);
            D2UnitStrc* p = nDropped ? apItems[0] : 0;
            if (!p || strcmp(UniqueName(p), (std::string("Latent ") + t.szName).c_str()))
            {
                if (p)
                    SUNIT_RemoveUnit(gpGame, p);
                continue;
            }
            ++nTimes;
            const int nPenalty = STATLIST_UnitGetStatValue(p, t.nResist, 0);
            if (STATLIST_UnitGetStatValue(p, t.nSunder, 0) != 300 || nPenalty < t.nLow || nPenalty > t.nHigh)
                Bad("its stats", UniqueName(p), nPenalty);
            CheckSaved(p);
            CubeItems(0, true);
            SUNIT_RemoveUnit(gpGame, p);

            // Renewed: the Latent one made again as a cube item, as a drop lies on the ground
            D2UnitStrc* pIn = Make("cm3 ");
            unsigned int nRow = 0;
            while ((int)nRow < sgptDataTables->nUniqueItemsTxtRecordCount && strcmp(sgptDataTables->pUniqueItemsTxt[nRow].szName, (std::string("Latent ") + t.szName).c_str()))
                ++nRow;
            pIn->pItemData->dwQualityNo = 7;
            pIn->pItemData->dwFileIndex = nRow;
            bool bIn = ToCube(pIn);
            for (const char* szWith : t.aszWith)
                if (szWith)
                    bIn = ToCube(Make(szWith)) && bIn;
            SUNIT_SetInteractInfo(gpPlayer, 4, 1);
            PLRTRADE_HandleTradeButton(gpGame, gpPlayer, 0x18, 0);
            D2UnitStrc* pOut = 0;
            if (!bIn || CubeItems(&pOut) != 1 || strcmp(UniqueName(pOut), (std::string("Renewed ") + t.szName).c_str()))
            {
                Bad("not Renewed", t.szName, CubeItems(0));
                continue;
            }
            ++nTried;
            int nStats = 0;
            for (int s = 0; s < sgptDataTables->nItemStatCostTxtRecordCount; ++s)
                nStats += s != t.nSunder && s != t.nResist && STATLIST_UnitGetStatValue(pOut, s, 0) && sgptDataTables->pItemStatCostTxt[s].nSaveBits;
            if (STATLIST_UnitGetStatValue(pOut, t.nSunder, 0) != 300 || STATLIST_UnitGetStatValue(pOut, t.nResist, 0) != t.nRenewed || nStats < 5)
                Bad("its stats", UniqueName(pOut), nStats);
            CheckSaved(pOut);
            CubeItems(0, true);
        }
    printf("Renewed %d, bad %d\n%s\n", nTried, gnBad, gnBad || nTried != 150 ? "FAILED" : "ok");
}
}

int main(int argc, char** argv)
{
    gsIblisCommandLine = "Game -profile BD -terrorzone 0";
    for (int i = 1; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--mpq"))
            gMpqs.push_back(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    static const Case tCase = { "heralds", CaseHeralds, 1 };
    gpCase = &tCase;
    return replay::Start(1, RunCase);
}
