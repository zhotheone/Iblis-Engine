// The better-diablo mod's skill synergies, D2R 3.4's (Mods/better-diablo/patches/base/skills.patch.txt): what 20 points in one
// skill add to another at level 20, on the server's own functions, and to the hits of the Assassin's and Druid's summons. A Linux
// tool, built and run as tests/cube_recipes_test.cpp is.
//     synergies --mpq PATH...
#define main iblis_replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2DataTbls.h"
#include "D2Txt.h"
#include <string>

extern std::string gsIblisCommandLine __asm__("gsIblisCommandLine");
extern D2DataTablesStrc* sgptDataTables;
int __stdcall FOG_GetLinkIndex(D2TxtLinkStrc* pLink, const char* szText, int bLogError);
int __stdcall STATLIST_UnitGetStatValue(D2UnitStrc* pUnit, int nStatId, unsigned short nLayer);
int __stdcall SKILLS_GetMaxPhysDamage(D2UnitStrc* pUnit, int nSkillId, int nSkillLevel, int bAddWeaponDamage);
int __stdcall SKILLS_GetMaxElemDamage(D2UnitStrc* pUnit, int nSkillId, int nSkillLevel, int bMastery);
int __stdcall SKILLS_EvaluateSkillFormula(D2UnitStrc* pUnit, unsigned int nCalc, int nSkillId, int nSkillLevel);
void __fastcall D2GAME_SetSkills(D2UnitStrc* pUnit, int nSkillId, int nSkillLevel, int bRemove);
int __fastcall D2GAME_SetSummonPassiveStats(D2GameStrc* pGame, D2UnitStrc* pUnit, D2UnitStrc* pPet, int nSkillId, int nSkillLevel, int nItemLevel);
D2UnitStrc* __fastcall D2GAME_CreateMissile(D2GameStrc* pGame, D2UnitStrc* pOwner, int nSkillId, int nSkillLevel, int nMissile, int nX, int nY);

namespace
{
enum { ELEM, PHYS, CALC1, CALC2, LENGTH, AURA4 };
// What 20 points of the second skill add: percent of the damage (ELEM, PHYS), or to the formula's value
const struct { const char *szSkill, *szFrom; int nKind, nAdds; } aSynergies[] =
{
    { "Nova", "Static Field", ELEM, 100 }, { "Thunder Storm", "Static Field", ELEM, 140 }, { "Blaze", "Warmth", ELEM, 120 }, { "Blaze", "Fire Wall", ELEM, 0 },
    { "Inferno", "Warmth", ELEM, 320 }, { "Chilling Armor", "Frozen Armor", ELEM, 180 },
    { "Power Strike", "Charged Strike", ELEM, 280 }, { "Charged Strike", "Lightning Strike", ELEM, 280 }, { "Lightning Strike", "Power Strike", ELEM, 220 },
    { "Lightning Strike", "Lightning Fury", ELEM, 0 }, { "Exploding Arrow", "Fire Arrow", ELEM, 280 }, { "Plague Javelin", "Poison Javelin", ELEM, 280 },
    { "Guided Arrow", "Multiple Shot", CALC1, 240 }, { "Bone Spear", "Teeth", ELEM, 160 }, { "Bone Spirit", "Bone Wall", ELEM, 160 },
    { "Holy Bolt", "Blessed Hammer", ELEM, 1000 }, { "Holy Bolt", "Fist of the Heavens", ELEM, 1000 }, { "Holy Fire", "Resist Fire", ELEM, 420 }, { "Holy Fire", "Salvation", ELEM, 200 },
    { "Find Item", "Find Potion", CALC1, 20 }, { "Frenzy", "Increased Stamina", LENGTH, 200 }, { "Grim Ward", "Find Potion", AURA4, -100 },
    { "Berserk", "Battle Orders", CALC1, 200 }, { "Berserk", "Howl", CALC1, 200 }, { "Berserk", "Shout", CALC1, 0 },
    { "Raven", "Summon Spirit Wolf", PHYS, 240 }, { "Raven", "Summon Fenris", PHYS, 240 }, { "Raven", "Summon Grizzly", PHYS, 240 }, { "Plague Poppy", "Rabies", ELEM, 200 },
    { "Rabies", "Plague Poppy", ELEM, 400 }, { "Molten Boulder", "Volcano", PHYS, 240 }, { "Volcano", "Molten Boulder", PHYS, 320 }, { "Shock Wave", "Maul", PHYS, 200 },
    { "Twister", "Arctic Blast", CALC2, 40 }, { "Armageddon", "Volcano", PHYS, 360 }, { "Armageddon", "Volcano", ELEM, 280 },
    { "Fire Claws", "Eruption", ELEM, 440 }, { "Arctic Blast", "Hurricane", ELEM, 300 },
    { "Fire Trauma", "Shock Field", ELEM, 220 }, { "Fire Trauma", "Death Sentry", ELEM, 0 }, { "Shock Field", "Lightning Sentry", ELEM, 340 }, { "Charged Bolt Sentry", "Fire Trauma", ELEM, 180 },
    { "Wake of Fire Sentry", "Fire Trauma", ELEM, 200 }, { "Lightning Sentry", "Shock Field", ELEM, 360 }, { "Inferno Sentry", "Fire Trauma", ELEM, 360 }, { "Inferno Sentry", "Wake of Fire Sentry", ELEM, 360 },
    { "Blade Sentinel", "Blade Fury", PHYS, 200 }, { "Blade Fury", "Blade Shield", PHYS, 200 }, { "Blade Shield", "Blade Sentinel", PHYS, 200 },
};
int gnBad;

int Skill(const char* szName)
{
    const int nSkill = FOG_GetLinkIndex(sgptDataTables->pSkillsLinker, szName, 0);
    if (nSkill <= 0)
        printf("BAD no skill %s\n", szName), ++gnBad;
    return nSkill;
}

int Value(D2UnitStrc* p, int nSkill, int nKind)
{
    const D2SkillsTxt& t = sgptDataTables->pSkillsTxt[nSkill];
    return nKind == ELEM ? SKILLS_GetMaxElemDamage(p, nSkill, 20, 0) : nKind == PHYS ? SKILLS_GetMaxPhysDamage(p, nSkill, 20, 0)
        : SKILLS_EvaluateSkillFormula(p, nKind == CALC1 ? t.dwCalc[0] : nKind == CALC2 ? t.dwCalc[1] : nKind == LENGTH ? t.dwAuraLenCalc : t.dwAuraStatCalc[3], nSkill, 20);
}

void Check(const char* szSkill, const char* szFrom, int nKind, int nBefore, int nAfter, int nAdds, int nRounding = 2)
{
    const int nGot = nKind == ELEM || nKind == PHYS ? nBefore ? int(((long long)nAfter - nBefore) * 100 / nBefore) : -1 : nAfter - nBefore;
    const int nSlack = nKind == ELEM || nKind == PHYS ? nRounding : 0;   // whole points of damage are rounded down
    const bool bOk = nBefore > -1000000 && nGot >= nAdds - nSlack && nGot <= nAdds;
    gnBad += !bOk;
    printf("%s %s from %s: %d -> %d, %+d (%+d)\n", bOk ? "ok " : "BAD", szSkill, szFrom, nBefore, nAfter, nGot, nAdds);
}

void CaseSynergies(const replay::Functions& f)
{
    if (!Level2(f))
        return;
    f.DATATBLS_LoadAllTxts(0, 1, 0);
    int nX = 0, nY = 0;
    D2UnitStrc* pPlayer;
    D2GameStrc* pGame = Level4Game(f, 2, 1234, 4);
    D2ActiveRoomStrc* pRoom = f.DUNGEON_FindActSpawnLocationEx(pGame->pAct[0], 2, 0, &nX, &nY, 2);
    D2ClientStrc* pClient = f.ClientAddToGame(pGame, 300, 1, "Syn", "", 0, 0, 0, 0);
    f.D2GAME_SAVE_GetUnitDataFromFile(pGame, pClient, "Syn", 0, &pPlayer, 0, 0, 0);
    f.CLIENTS_SpawnPlayer(pClient, pPlayer, pGame, pRoom, nX, nY);

    for (const auto& t : aSynergies)
    {
        const int nSkill = Skill(t.szSkill), nFrom = Skill(t.szFrom);
        const int nBefore = Value(pPlayer, nSkill, t.nKind);
        D2GAME_SetSkills(pPlayer, nFrom, 20, 1);
        const int nAfter = Value(pPlayer, nSkill, t.nKind);
        D2GAME_SetSkills(pPlayer, nFrom, 0, 1);
        Check(t.szSkill, t.szFrom, t.nKind, nBefore, nAfter, t.nAdds);
    }

    // the missiles that hit: the blade of Blade Sentinel is the player's, the poison of Poison Creeper the creeper's
    static const struct { const char *szSkill, *szFrom, *szMissile, *szPet; int nStat, nAdds; } aMissiles[] =
        { { "Nova", "Static Field", "nova", 0, 51, 100 }, { "Thunder Storm", "Static Field", "thunderstorm1", 0, 51, 140 },
          { "Blade Sentinel", "Blade Fury", "blade creeper", 0, 22, 200 }, { "Plague Poppy", "Rabies", "plague vines trail", "plaguepoppy", 58, 200 } };
    for (const auto& t : aMissiles)
    {
        const int nSkill = Skill(t.szSkill), nFrom = Skill(t.szFrom), nMissile = FOG_GetLinkIndex(sgptDataTables->pMissilesLinker, t.szMissile, 0);
        int aValue[2] = { -1, -1 };
        for (int i = 0; i < 2; ++i)
        {
            D2GAME_SetSkills(pPlayer, nFrom, i ? 20 : 0, 1);
            D2UnitStrc* pOwner = pPlayer;
            if (t.szPet)
            {
                pOwner = 0;
                for (int n = 0; n < 400 && !pOwner; ++n)
                    pOwner = f.D2GAME_SpawnMonster(pGame, pRoom, nX + n % 20 - 10, nY + n / 20 - 10, FOG_GetLinkIndex(sgptDataTables->pMonStatsLinker, t.szPet, 0), 1, -1, 0);
                if (!pOwner)
                    break;
                D2GAME_SetSummonPassiveStats(pGame, pPlayer, pOwner, nSkill, 20, 0);
            }
            if (D2UnitStrc* pMissile = D2GAME_CreateMissile(pGame, pOwner, nSkill, 20, nMissile, nX, nY))
                aValue[i] = STATLIST_UnitGetStatValue(pMissile, t.nStat, 0);
        }
        D2GAME_SetSkills(pPlayer, nFrom, 0, 1);
        Check(t.szMissile, t.szFrom, ELEM, aValue[0], aValue[1], t.nAdds, 4);   // the blade also has a share of the weapon's damage, which stays
    }
    printf("%d checked, %d bad\n%s\n", int(sizeof(aSynergies) / sizeof(aSynergies[0]) + sizeof(aMissiles) / sizeof(aMissiles[0])), gnBad, gnBad ? "FAILED" : "ok");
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
    static const Case tCase = { "synergies", CaseSynergies, 1 };
    gpCase = &tCase;
    return replay::Start(1, RunCase);
}
