// Link instead of replay/cases.o. Use a clean Grail profile with d2resurrected.
#define main replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include <cassert>
#include "D2CommonApi.h"
#include "D2LangApi.h"
#include "D2Unicode.h"

struct IblisLootItem
{
    unsigned int code, type;
    int quality, sockets, tier, gold, amount, quest;
};

struct IblisLootBase { unsigned int code, type; };
struct IblisLootStyle { int color; char sound[64], label[64]; };

extern "C" {
extern std::string gsIblisCommandLine;
int IBLIS_LootFilterStyle(const IblisLootItem*, IblisLootStyle*);
int IBLIS_LootEdNewProfile();
void IBLIS_LootEdDeleteProfile(int);
int IBLIS_LootEdNewRule(int);
int IBLIS_LootEdItemCategory(const IblisLootBase*);
int IBLIS_LootEdItemOn(int, int, const IblisLootBase*);
void IBLIS_LootEdToggleItem(int, int, const IblisLootBase*, const IblisLootBase*, int);
void IBLIS_LootEdToggleCategory(int, int, int, const IblisLootBase*, int);
int IBLIS_LootEdRuleStyle(int, int, IblisLootStyle*, int);
int IBLIS_LootEdProfileCount();
void IBLIS_LootEdSelect(int);
int IBLIS_ShowItemsToggle();
int IBLIS_HolyGrail();
int IBLIS_ModAdvStashSlotCount();
int IBLIS_ModMapCount();
int IBLIS_ModMapOfItem(unsigned int);
int IBLIS_ModMapLevel(int, int);
int IBLIS_ModMapNoImmune(int nLevel);
const char* IBLIS_ModMapBoss(int);
const char* IBLIS_ModMapTreasure(int, int*);
unsigned int IBLIS_ModMapAtlas(unsigned int, int);
int IBLIS_ModMapAtlasBonus(unsigned int);
const char* IBLIS_ModMapEndless(int, int*);
int IBLIS_ModMapDeepest(unsigned int, int);
void IBLIS_ModStartCharacterState(unsigned int);
int IBLIS_ModShowItemInfo(int);
int IBLIS_ModEvent(const char*);
int IBLIS_ModRotw();
int IBLIS_TerrorZonesEnabled();
int IBLIS_ModStatAdvDisplay(int);
int IBLIS_StashSelectTab(D2GameStrc*, D2UnitStrc*, int);
int IBLIS_StashAdvDeposit(D2GameStrc*, D2UnitStrc*, int, unsigned int);
int IBLIS_StashAdvWithdraw(D2GameStrc*, D2UnitStrc*, int);
int IBLIS_GiveItemFlat(D2GameStrc*, D2UnitStrc*, const char*, int, int, const char*, const int*,
    const char*, const int*, int, const char*, int, int, int);
}
int __fastcall ITEMMODE_RemoveStoredItem(D2GameStrc*, D2UnitStrc*, int, int*, int, int, D2InventoryStrc*, int);
int __stdcall DATATBLS_GetItemIdFromItemCode(unsigned int);

static void Check()
{
    const auto& f = gFunctions;
    assert(Level2(f));
    assert(IBLIS_HolyGrail() && IBLIS_ShowItemsToggle());
    assert(IBLIS_ModShowItemInfo(0) && IBLIS_ModShowItemInfo(1));
    assert(IBLIS_ModEvent("pandemonium") && IBLIS_ModRotw() && IBLIS_TerrorZonesEnabled());
    // the maps of the manifest (0454); this harness has no merged tables, so the levels' ids aren't asked
    int nChance = 0;
    assert(IBLIS_ModMapCount() == 10 && IBLIS_ModMapOfItem(' xah') == -1 && IBLIS_ModMapOfItem(' xam') == -1);
    for (int nMap = 0; nMap < 10; ++nMap)
        assert(IBLIS_ModMapOfItem(nMap < 9 ? ' 1am' + (nMap << 16) : ' 0am') == nMap && *IBLIS_ModMapBoss(nMap)
            && (!nMap || strcmp(IBLIS_ModMapBoss(nMap), IBLIS_ModMapBoss(nMap - 1))));
    assert(!IBLIS_ModMapBoss(10) && !IBLIS_ModMapLevel(10, 0) && !IBLIS_ModMapLevel(0, 4));
    assert(!strcmp(IBLIS_ModMapTreasure(3, &nChance), "Maps 1") && nChance == 800);
    // the atlas: kept once a map, 5 percent each
    IBLIS_ModStartCharacterState(1);
    assert(!IBLIS_ModMapAtlasBonus(1) && IBLIS_ModMapAtlas(1, 2) == 4 && IBLIS_ModMapAtlas(1, 2) == 4);
    assert(IBLIS_ModMapAtlas(1, 6) == 68 && IBLIS_ModMapAtlasBonus(1) == 10);
    // the endless map, and the deepest of its depths: only a deeper one is kept, and the atlas stays as it was
    int perDepth[4] = {};
    assert(!IBLIS_ModMapEndless(5, perDepth) && !IBLIS_ModMapEndless(10, perDepth) && !strcmp(IBLIS_ModMapEndless(6, perDepth), "Map Depths"));
    assert(perDepth[0] == 15 && perDepth[1] == 8 && perDepth[2] == 2 && perDepth[3] == 10);
    assert(!IBLIS_ModMapDeepest(1, 0) && IBLIS_ModMapDeepest(1, 12) == 12 && IBLIS_ModMapDeepest(1, 5) == 12 && IBLIS_ModMapDeepest(1, 0) == 12);
    assert(IBLIS_ModMapAtlas(1, -1) == 68);
    assert(IBLIS_LootEdProfileCount() == 2);
    IblisLootStyle style;
    IblisLootItem axe = {' xah', ' exa', 2};
    IBLIS_LootEdSelect(1);
    assert(!IBLIS_LootFilterStyle(&axe, &style));
    axe.sockets = 1;
    assert(IBLIS_LootFilterStyle(&axe, &style));
    axe.sockets = 0;
    axe.quest = 1;
    assert(IBLIS_LootFilterStyle(&axe, &style));
    IBLIS_LootEdSelect(0);
    IblisLootItem pile = {' dlg', 'dlog', 2, 0, 0, 1, 999};
    assert(!IBLIS_LootFilterStyle(&pile, &style));
    pile.amount = 1000;
    assert(IBLIS_LootFilterStyle(&pile, &style));
    // one base item of a rule, by itself and out of its category; the rule's color and text (0445)
    IBLIS_LootEdNewProfile();
    const int mine = IBLIS_LootEdProfileCount() - 1;
    IBLIS_LootEdSelect(mine);
    const int rule = IBLIS_LootEdNewRule(mine);
    const IblisLootBase bases[3] = {{' xah', ' exa'}, {' exa', ' exa'}, {' xa2', ' exa'}};
    IBLIS_LootEdToggleItem(mine, rule, &bases[0], bases, 3);
    assert(IBLIS_LootEdItemOn(mine, rule, &bases[0]) == 1 && !IBLIS_LootEdItemOn(mine, rule, &bases[1]));
    IBLIS_LootEdToggleItem(mine, rule, &bases[0], bases, 3);
    assert(!IBLIS_LootEdItemOn(mine, rule, &bases[0]));
    IBLIS_LootEdToggleCategory(mine, rule, IBLIS_LootEdItemCategory(&bases[0]), bases, 3);
    for (const IblisLootBase& base : bases)
        assert(IBLIS_LootEdItemOn(mine, rule, &base));
    IBLIS_LootEdToggleItem(mine, rule, &bases[1], bases, 3);
    assert(IBLIS_LootEdItemOn(mine, rule, &bases[0]) && !IBLIS_LootEdItemOn(mine, rule, &bases[1]) && IBLIS_LootEdItemOn(mine, rule, &bases[2]));
    IblisLootStyle wanted = {11, "", "* %name% *"};
    assert(IBLIS_LootEdRuleStyle(mine, rule, &wanted, 1));
    assert(IBLIS_LootFilterStyle(&axe, &style) && style.color == 11 && !strcmp(style.label, wanted.label));
    IblisLootItem other = {' exa', ' exa', 2};
    assert(IBLIS_LootFilterStyle(&other, &style) && style.color == -1 && !style.label[0]);
    IBLIS_LootEdDeleteProfile(mine);
    IBLIS_LootEdSelect(-1);

    f.DATATBLS_LoadAllTxts(0, 1, 0);
    // Restless Crypt: magic (37); Forsaken Moor: cold (43), in every run; the Throne of Ash and a level of no map: none
    assert(IBLIS_ModMapNoImmune(IBLIS_ModMapLevel(0, 0)) == 37 && IBLIS_ModMapNoImmune(IBLIS_ModMapLevel(7, 0)) == 43
        && IBLIS_ModMapNoImmune(IBLIS_ModMapLevel(7, 3)) == 43 && !IBLIS_ModMapNoImmune(IBLIS_ModMapLevel(6, 0))
        && !IBLIS_ModMapNoImmune(1) && !IBLIS_ModMapNoImmune(0));
    auto game = Level4Game(f, 0, 1, 4);
    assert(game);
    auto client = f.ClientAddToGame(game, 1, 0, "Replay", "", 0, 0, 0, 0);
    D2UnitStrc* player = nullptr;
    assert(client && !f.D2GAME_SAVE_GetUnitDataFromFile(game, client, "Replay", 0, &player, 0, 0, 0));
    assert(player && IBLIS_ModAdvStashSlotCount() == 88);
    assert(IBLIS_ModStatAdvDisplay(93) == 2);
    const int rune = DATATBLS_GetItemIdFromItemCode(' 10r');
    const int second = DATATBLS_GetItemIdFromItemCode(' 20r');
    auto first = [&](int id) -> D2UnitStrc* {
        for (auto p = INVENTORY_GetFirstItem(player->pInventory); p; p = INVENTORY_GetNextItem(p))
        {
            auto item = INVENTORY_UnitIsItem(p);
            if (item && item->dwClassId == id)
                return item;
        }
        return nullptr;
    };
    for (int i = 0; i < 3; ++i)
        assert(IBLIS_GiveItemFlat(game, player, "r01", 1, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0));
    assert(first(rune) && !IBLIS_StashAdvDeposit(game, player, 0, 0));
    assert(IBLIS_StashSelectTab(game, player, 9));   // personal, 5 shared, maps, gems, materials, runes
    assert(IBLIS_StashAdvDeposit(game, player, 1, first(rune)->dwUnitId) && first(rune));
    assert(IBLIS_StashAdvDeposit(game, player, 2, first(rune)->dwUnitId) && !first(rune));
    assert(!IBLIS_StashAdvWithdraw(game, player, 256));
    assert(IBLIS_StashAdvWithdraw(game, player, 55) == 1 && first(rune));
    assert(IBLIS_StashAdvWithdraw(game, player, 0x10000 | 55) == 2);
    int status = 0;
    assert(ITEMMODE_RemoveStoredItem(game, player, first(rune)->dwUnitId, &status, 1, 0, 0, 0));
    assert(IBLIS_StashAdvDeposit(game, player, 0, 0));
    assert(IBLIS_StashAdvDeposit(game, player, 2, first(rune)->dwUnitId));
    int filled = 0;
    while (filled < 40 && IBLIS_GiveItemFlat(game, player, "r02", 1, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0))
        ++filled;
    assert(filled && !IBLIS_StashAdvWithdraw(game, player, 0x10000 | 55));
    assert(first(second) && IBLIS_StashAdvDeposit(game, player, 1, first(second)->dwUnitId));
    assert(IBLIS_StashAdvWithdraw(game, player, 0x10000 | 55) == 1);
    assert(IBLIS_StashAdvDeposit(game, player, 2, first(second)->dwUnitId));
    assert(IBLIS_StashAdvWithdraw(game, player, 0x10000 | 55) == 2);
    assert(IBLIS_StashAdvWithdraw(game, player, 0x10000 | 56) == filled - 3);
    assert(IBLIS_StashSelectTab(game, player, 0));
    f.SrvFreeGame(gnLevel4Guid, game);
}

int main(int argc, char** argv)
{
    gsIblisCommandLine = "Game -profile Grail -showitemstoggle";
    for (int i = 1; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--mpq"))
            gMpqs.push_back(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    return replay::Start(1, Check);
}
