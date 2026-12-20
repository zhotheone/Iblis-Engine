// Link instead of replay/cases.o. Use a clean Grail profile with holy-grail and ukrainian.
// strings/uk.json contains {"@10001":"Максимальна витривалість","@10002":"%s"}.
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

extern "C" {
extern std::string gsIblisCommandLine;
int IBLIS_LootFilterShows(const IblisLootItem*);
int IBLIS_LootEdProfileCount();
void IBLIS_LootEdSelect(int);
int IBLIS_ShowItemsToggle();
int IBLIS_HolyGrail();
int IBLIS_ModAdvStashSlotCount();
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
    assert(IBLIS_LootEdProfileCount() == 2);
    IblisLootItem axe = {' xah', ' exa', 2};
    IBLIS_LootEdSelect(1);
    assert(!IBLIS_LootFilterShows(&axe));
    axe.sockets = 1;
    assert(IBLIS_LootFilterShows(&axe));
    axe.sockets = 0;
    axe.quest = 1;
    assert(IBLIS_LootFilterShows(&axe));
    IBLIS_LootEdSelect(0);
    IblisLootItem pile = {' dlg', 'dlog', 2, 0, 0, 1, 999};
    assert(!IBLIS_LootFilterShows(&pile));
    pile.amount = 1000;
    assert(IBLIS_LootFilterShows(&pile));
    IBLIS_LootEdSelect(-1);
    assert(D2LANG_GetStringFromTblIndex(10001)->wChar == 0x41C);
    assert(D2LANG_GetStringByReferenceString("ModStr5d")[0] == 0x41C);
    assert(D2LANG_GetStringFromTblIndex(10002)->wChar != '%');

    f.DATATBLS_LoadAllTxts(0, 1, 0);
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
    assert(first(rune) && !IBLIS_StashAdvDeposit(game, player, 1, first(rune)->dwUnitId));
    assert(IBLIS_StashSelectTab(game, player, 8));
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
