/* Iblis Engine: the native mod interface (docs/ARCHITECTURE.md section 4; docs/MODDING.md, "Native mods").
 *
 * A native mod is a DLL in the mod's folder, named by its manifest:
 *     "native": { "library": "native\\mymod.dll", "interface": 1 }
 * The engine loads it after the profile's mods are read, in load order, and calls its one export:
 *     IBLIS_MOD_EXPORT int IblisModInit(const IblisEngine* pEngine);
 * which registers the mod's behaviours by name and returns IBLIS_MOD_INTERFACE as the mod was built with it. *pEngine
 * stays valid while the game runs, so the mod may keep the pointer. A
 * library that is missing, has no IblisModInit, or was built for another interface stops the game with a message
 * naming the mod.
 *
 * Mods reach the engine only through these functions and plain structs, never through the game's own structures:
 * those are still being named and reshaped, and a mod built against them would break with every change. A struct's
 * first field is its size, so the engine can add fields at the end without breaking a mod built against an older
 * header; a field the engine removes or changes means a new interface number.
 *
 * The header is plain C so a mod can be written in C, C++ or anything that can export a C function. */
#ifndef IBLIS_MOD_API_H
#define IBLIS_MOD_API_H

#define IBLIS_MOD_INTERFACE 1

#if defined(_WIN32)
#define IBLIS_MOD_EXPORT __declspec(dllexport)
#else
#define IBLIS_MOD_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* "place.enter": a player has come into a place a mod adds (manifest "places", "onEnter": the behaviour's name).
 * Called on the server, once per arrival. */
typedef struct IblisPlaceEvent
{
    int nSize;                  /* sizeof(IblisPlaceEvent) as the engine has it */
    int nLevelId;               /* the place's level */
    int nPreviousLevelId;       /* where the player came from (0 when he starts there) */
    unsigned int nPlayerId;     /* the player's unit id */
    const char* szPlayerName;
    const char* szLevelName;    /* the place's levels.txt Name */
} IblisPlaceEvent;
typedef void (*IblisPlaceEnterFn)(const IblisPlaceEvent* pEvent);

/* The kinds: "place.enter", "level.generate", "level.populate", "monster.ai", "skill.cast", "skill.damage", "missile.move",
 * "item.use", "item.requirement", "monster.drop", "object.operate", "quest.event", "automap.draw", "combat.hit",
 * "level.fixture", "cube.transmute", "worn.effect", "worn.item", "ui.screen", "ui.panel". */

/* Icons for the framed panel's controls. */
enum
{
    IBLIS_UI_NONE,
    IBLIS_UI_FILTER, IBLIS_UI_GEM,      /* Icon: 24x24 */
    IBLIS_UI_ACCEPT, IBLIS_UI_CANCEL,   /* Icon: 34x34 */
    IBLIS_UI_COIN, IBLIS_UI_SEARCH      /* Field */
};

/* One item card: a name plaque over a framed picture. */
typedef struct IblisUiCard
{
    int nSize;                          /* sizeof(IblisUiCard), set by the mod */
    const char* szName;                 /* UTF-8, on one or two lines */
    const char* szPicture;              /* data\global\items\<this>.dc6 without the extension, or null */
    int lit;                            /* 1 gold and in colour, 0 grey and dimmed */
    int marked;                         /* 1 a red gem between the plaque and the picture */
} IblisUiCard;

/* "ui.screen": register an uppercase letter for Ctrl+letter (except O). Called once per drawn frame
 * while open. Return 1 to keep the screen open or 0 to close. Controls use the 640x476 stone panel's
 * top-left origin. The mod owns its state and strings. The engine retains no pointers to these controls.
 * "ui.panel": the same, in a 320x502 scrollwork frame with room for side tabs to its left; the origin is the frame's
 * top left. Both kinds share the shortcuts. The controls after Pager are made for the panel and, but for SideTabs, work
 * on both. */
typedef struct IblisUi
{
    int nSize;
    void (*Title)(const char* szText);
    void (*Label)(int x, int y, int width, const char* szText, int color);
    int (*Button)(int x, int y, const char* szText);             /* 128x35, returns 1 on activation */
    int (*Tab)(int x, int y, const char* szText, int selected);  /* 128x35 */
    int (*Input)(int x, int y, char* text, int capacity, const char* hint); /* 169x26, returns 1 on edit */
    int (*Grid)(int x, int y, int cellWidth, int columns, const char* const* labels, int count, int selected);
    /* Grid rows are 32 high. Returns clicked index or -1. Pager returns the new zero-based page. */
    int (*Pager)(int x, int y, int page, int pages);           /* 384x35 */
    int (*SideTabs)(int y, const char* const* labels, int count, int selected); /* ui.panel only: 24 a tab + 40. Clicked index or -1 */
    int (*Cells)(int x, int y, int columns, const char* const* labels, int count, int selected); /* 24x24 each. Clicked index or -1 */
    void (*Pane)(int x, int y, int width, int height);         /* gold-rimmed marble: draw it before what goes on it */
    int (*Card)(int x, int y, const IblisUiCard* card);        /* 90x150, returns 1 on activation */
    int (*Icon)(int x, int y, int icon, int lit);              /* returns 1 on activation */
    void (*Progress)(int x, int y, int width, int value, int total); /* 24 high: "3% (15/425)" */
    void (*Field)(int x, int y, int width, int icon, const char* szText); /* 20 high */
    int (*Search)(int x, int y, int width, char* text, int capacity, const char* hint); /* 20 high, returns 1 on edit */
    int (*Pages)(int x, int y, int page, int pages);           /* 101x24 arrows. Returns the new zero-based page */
} IblisUi;
typedef int (*IblisUiScreenFn)(const IblisUi* ui);

/* "level.generate": the layout of a Diablo I place (manifest "places", "d1": { "generate": the behaviour's name,
 * "param": any text for it }), made when the place is first needed in a game, on the server and on each client
 * alike, so it must depend only on what the request gives it. The engine fills the request's first part and the
 * buffers; the behaviour writes the size, every square's pillar and SOL, and where the place's exits stand. 1 when it
 * made the level; 0 stops the game naming the mod. */
typedef struct IblisLevelExit
{
    int nExit;                  /* which of the place's "exits" (0 the first) */
    int nX, nY;                 /* the square it stands on (from the level's top corner) */
} IblisLevelExit;

#define IBLIS_LEVEL_MAX 256     /* squares across and down */
#define IBLIS_LEVEL_EXITS 16

typedef struct IblisLevelRequest
{
    int nSize;                  /* sizeof(IblisLevelRequest) as the engine has it */
    int nLevelId;
    const char* szLevelName;
    const char* szParam;        /* the place's "param", or "" */
    unsigned int nGameSeed;     /* the game's seed: every level of a game is made from it */
    /* written by the behaviour */
    int nWidth, nHeight;        /* squares, at most IBLIS_LEVEL_MAX */
    unsigned short* pPillars;   /* nWidth * nHeight, rows top first: the pillar (a frame of the place's cel files), 0xFFFF none */
    unsigned char* pSol;        /* the same squares' SOL: 1 blocks walking, 2 sight, 4 missiles */
    int nExits;                 /* at most IBLIS_LEVEL_EXITS */
    IblisLevelExit aExits[IBLIS_LEVEL_EXITS];
    unsigned char* pTrans;      /* the same squares' see-through region (Diablo I's dTransVal), 0 none, zeroed: walls with
                                   SOL 8 in a region the player sees into are drawn see-through (engine/patches/0173) */
    /* since engine/patches/0309 (check nSize covers them): the level's megatiles (Diablo I's dungeon[][], 2 x 2
     * squares each, from the square 16, 16, as Diablo lays them), for its automap.draw behaviour; nMegaWidth 0 none */
    unsigned char* pMegatiles;  /* IBLIS_LEVEL_MAX / 2 squared bytes, zeroed, rows by x: [x * nMegaHeight + y] */
    int nMegaWidth, nMegaHeight;
} IblisLevelRequest;
typedef int (*IblisLevelGenerateFn)(IblisLevelRequest* pRequest);

/* "monster.ai": a monster's thinking, for monsters whose monstats AI names a monai.txt row a mod adds (one past
 * Diablo II's 148) with the behaviour's name. Called on the server each time the monster is ready for its next
 * action, with what it knows; the behaviour gives one command through IblisEngine's Ai functions (a call that
 * gives none idles the monster for 10 frames). Positions are sub-tiles (a Diablo I square is 2 x 2). */
typedef struct IblisMonster
{
    int nSize;                  /* sizeof(IblisMonster) as the engine has it */
    unsigned int nUnitId;
    const char* szClass;        /* its monstats Id */
    int nLevelId;
    int nDifficulty;            /* 0 normal, 1 nightmare, 2 hell */
    int nX, nY;
    int nMode;                  /* its monster mode (0 death, 1 neutral, 2 walk, 3 get hit, 4 attack 1 ...) */
    int nHitPoints, nMaxHitPoints;
    unsigned int nTargetId;     /* 0: no target in sight */
    int nTargetX, nTargetY;
    int nTargetDistance;        /* in sub-tiles */
    int bInMeleeRange;
    int bGettingHit;
    int aParams[8];             /* monstats aip1 to aip8 for the difficulty */
    int* pMemory;               /* three ints kept with the monster for its behaviour (0 when it appears) */
    int nOriginX, nOriginY;     /* the level's top corner in sub-tiles (its squares, as a Diablo I grid's, count from here) */
    unsigned int nSeed;         /* the game's seed, as the level's generator and populate behaviours got it */
    /* engine/patches/0383: the nearest living player on its level, seen or not (Diablo's M_Enemy keeps its enemy's
     * square whether the monster sees him or not), his unit id (0: none) and position in sub-tiles. Check nSize
     * before reading them. */
    unsigned int nEnemyId;
    int nEnemyX, nEnemyY;
} IblisMonster;
typedef void (*IblisMonsterAiFn)(const IblisMonster* pMonster);

/* "level.populate": the monsters of a place (manifest "places", "populate": the behaviour's name), planned once
 * per game on the server when the place's first room is filled; the engine places each in its room as the rooms are
 * filled, as Diablo II populates its own. Squares are from the level's top corner, as a Diablo I grid's. */
typedef struct IblisSpawn
{
    const char* szMonster;      /* a monstats Id; the text must outlive the call (a string literal or the mod's own) */
    int nX, nY;                 /* the square */
} IblisSpawn;

#define IBLIS_POPULATE_MAX 1024

typedef struct IblisPopulateRequest
{
    int nSize;
    int nLevelId;
    const char* szLevelName;
    const char* szParam;        /* the place's "d1" "param", or "" */
    unsigned int nGameSeed;
    int nDifficulty;
    /* written by the behaviour */
    int nSpawns;                /* at most IBLIS_POPULATE_MAX */
    IblisSpawn* pSpawns;        /* the engine's buffer */
} IblisPopulateRequest;
typedef int (*IblisLevelPopulateFn)(IblisPopulateRequest* pRequest);

/* Monster modes for AiAttack */
#define IBLIS_MODE_ATTACK1 4
#define IBLIS_MODE_ATTACK2 5
#define IBLIS_MODE_CAST 7
#define IBLIS_MODE_SKILL1 8
#define IBLIS_MODE_SKILL2 9

/* A skill.cast behaviour, registered under a skills.txt row's skill name (case-blind), runs on the server when a cast
 * of that skill lands, in place of the row's srvdofunc (its start function, missile and client side stay the row's).
 * It gives its commands through IblisEngine's Skill functions while it runs; it returns 1 when the cast did
 * something. Units are named by type (IBLIS_UNIT_...) and id. Positions are sub-tiles. */
#define IBLIS_UNIT_PLAYER 0
#define IBLIS_UNIT_MONSTER 1
typedef struct IblisSkillCast
{
    int nSize;                  /* sizeof(IblisSkillCast) as the engine fills it */
    const char* szSkill;        /* the row's skill name, as the game keeps it (lower case) */
    int nSkillId, nSkillLevel;
    int nCasterType;
    unsigned int nCasterId;
    int nX, nY;                 /* the caster */
    int nTargetType;            /* -1 when the cast has no target unit; 4 (an item) when it runs for the item the player chose */
    unsigned int nTargetId;
    int nTargetX, nTargetY;     /* the target unit's position, or the point cast at */
    int nLevelId, nDifficulty;
    int nLife, nMaxLife, nMana, nMaxMana;   /* the caster's, in whole points */
    int nCharLevel, nStrength, nDexterity, nEnergy, nVitality;
    unsigned int nSeed;         /* a draw from the caster's seed */
    const char* szCasterClass;  /* playerclass.txt code for a player (lower case), monstats Id for a monster */
    /* engine/patches/0354: the game's seed (as a level.generate's nGameSeed) and the caster's level's origin in
     * sub-tiles (as an object.operate's nOriginX, nOriginY), so a behaviour finds its own state for a level's objects.
     * Check nSize before reading them. */
    unsigned int nGameSeed;
    int nOriginX, nOriginY;
} IblisSkillCast;
typedef int (*IblisSkillCastFn)(const IblisSkillCast* pCast);

/* A skill.damage behaviour, registered as "damage:<skills.txt skill name>" (case-blind; engine/patches/0313), works out
 * the skill's elemental damage range wherever the game does (its missiles' hits on the server, its description and
 * missiles on the clients), in place of the row's EMin/EMax, their levels and EDmgSymPerCalc. It fills nMin and nMax
 * in 256ths of a point and returns 1, or returns 0 to leave the row's own. Every side must get the same from the
 * same caster, so it may read only what the struct holds. The game picks the hit's damage between the two as for any
 * skill, and adds an elemental mastery's bonus after. */
typedef struct IblisSkillDamage
{
    int nSize;                  /* sizeof(IblisSkillDamage) as the engine fills it */
    const char* szSkill;        /* the row's skill name, as the game keeps it */
    int nSkillId, nSkillLevel;
    int nCasterType;            /* IBLIS_UNIT_..., -1 without a caster (a description with no unit) */
    int nCharLevel, nStrength, nDexterity, nEnergy, nVitality;   /* the caster's, items and states included */
    int nMin, nMax;             /* out, in 256ths */
    /* engine/patches/0314: bRoll 1 when the server makes one missile of the skill or rolls one hit of it: the behaviour
     * may roll that damage itself, as nMin = nMax, from nRollSeed (its own number for each missile or hit) or nCastSeed
     * (the same for every missile one cast makes at once, for a spell that rolls once a cast, as Diablo's Nova); bRoll 0
     * for the range. Rolling changes no other draw of the game's. Check nSize before reading them. */
    int bRoll;
    unsigned int nRollSeed;
    unsigned int nCastSeed;
} IblisSkillDamage;
typedef int (*IblisSkillDamageFn)(IblisSkillDamage* pDamage);

/* A combat.hit behaviour, named by a place's "hitRule" (engine/patches/0316), gives the chance (0 to 100) that an
 * attack on the server in that place lands (and, with bBlock, that it is blocked: 0317), in place of Diablo II's attack rating against defense: a player's or a
 * monster's melee or missile attack on a player or a monster (the to-hit roll before block and dodge). It gets both
 * units' numbers and Diablo II's own chance, sets nChance and returns 1, or returns 0 to leave Diablo II's. */
typedef struct IblisHitChance
{
    int nSize;                  /* sizeof(IblisHitChance) as the engine fills it */
    int nLevelId;               /* the attacker's level */
    int bMissile;               /* a missile's hit (an arrow, a bolt) rather than a melee blow */
    int nAttackerType;          /* IBLIS_UNIT_PLAYER or IBLIS_UNIT_MONSTER */
    const char* szAttackerClass;    /* a player's playerclass.txt name (a mod's class's own), a monster's monstats Id */
    int nAttackerLevel, nAttackerDexterity, nAttackerStrength, nAttackerEnergy;
    int nAttackerAttackRating;  /* its tohit stat (a player's items and skills; a monster's monstats A1TH) */
    int nAttackerToHitPercent;  /* item_tohit_percent and the skill's own bonus */
    int nDefenderType;
    const char* szDefenderClass;
    int nDefenderLevel, nDefenderDexterity;
    int nDefenderArmorClass;    /* its armorclass stat (items' and monsters' defense, without Dexterity's part) */
    int nDefenderDefense;       /* Diablo II's whole defense against this attack */
    int nDistance;              /* between them, in Diablo I squares (two sub-tiles), the larger of across and down */
    int nChance;                /* in: Diablo II's chance; out: the mod's */
    /* engine/patches/0317: bBlock 1 when the behaviour is asked for the defender's chance to block the attack, which
     * has landed (Diablo II's block chance in nChance, already cut to a third while the player moves; 0 for a unit
     * that can't block); then nDefenderMode is its mode (a player's PLRMODE: 1 standing, 5 in town, 7 and 8 attacking,
     * 2, 3 and 6 walking or running...) and nDefenderHands what it holds: 1 a shield, 2 a staff, 4 one one-handed
     * weapon and nothing else, 8 nothing in either hand. Check nSize before reading them. */
    int bBlock;
    int nDefenderMode;
    int nDefenderHands;
    /* engine/patches/0318: bDamage 1 when a player's melee blow on a monster has landed and its physical damage is
     * worked out (D2Game SUNITDMG_FillDamageValues). nDamagePhase 0, before Diablo II's bonuses: set nChance 0 to drop
     * Diablo II's +50 % for a blunt weapon against undead (1 keeps it). nDamagePhase 1, after them and Diablo II's
     * critical and deadly strikes: nPhysDamage (256ths) may be changed, nRollSeed being a number of this blow's own.
     * nWeaponKinds: 1 a sword or a dagger in either hand, 2 a mace, club or hammer. Check nSize before reading them. */
    int bDamage;
    int nDamagePhase;
    int nPhysDamage;
    int nWeaponKinds;
    unsigned int nRollSeed;
    /* engine/patches/0319: bRecovery 1 when a hit that landed on the defender asks whether it is hit back (Diablo II's
     * hit recovery, D2Game SUNITDMG_ExecuteMissileDamage): nPhysDamage is the hit's whole damage (256ths), nChance the
     * chance it is (0 never, 100 always). The attacker may be none (nAttackerType -1). Diablo II's exceptions stand
     * first: a frozen unit, poison alone, a monster with no hit mode; a stunned one is always hit back. */
    int bRecovery;
    /* engine/patches/0323: with bDamage, nDamagePhase 2, before Diablo II rolls a player's melee blow on a monster: the
     * behaviour may give the blow's whole base damage itself (nPhysDamage, 256ths, returning 1 with nChance 1), in
     * place of Diablo II's roll, its bonuses (Strength, enhanced damage) and its critical strikes; phase 1 still follows.
     * It gets the base damage of the weapons in his hands (items.txt, summed; 0 with none), his whole minimum and
     * maximum damage (the mindamage and maxdamage stats: those plus the items' flat damage, Diablo II's 1 to 2 with no
     * weapon) and his items' enhanced damage percent (item_maxdamage_percent); nWeaponKinds adds 4 a staff, 8 any
     * weapon, 16 a shield, 32 a bow; nRollSeed is the blow's own. Since engine/patches/0324 it is asked the same with
     * bMissile for a player's arrow (a missile of his Attack) as it hits a monster, its physical damage only (no phase
     * 0 or 1 follows). */
    int nWeaponMin, nWeaponMax;
    int nDamageMin, nDamageMax;
    int nDamagePercent;
    /* engine/patches/0377: the enhanced damage percent of the weapons in his hands themselves (each one's
     * item_maxdamage_percent, summed), which Diablo II keeps on the weapon and folds into nDamageMin and nDamageMax
     * rather than nDamagePercent. Check nSize before reading it. */
    int nWeaponPercent;
    /* engine/patches/0378: bSpell 1 when the chance is asked for a monster's missile that Diablo II doesn't roll (a
     * spell's, with no missiles.txt ToHit) on a player, or for a trap's: bTrap 1 for a trap a mod set off (0330), whose
     * missile strikes monsters as well (the defender then a monster). bMagic 1 when the missile's damage has an element
     * (Diablo I's magic missiles, against its arrows). The attacker's nAttackerType is the monster's (a trap's level is
     * its caster level); nDefenderArmorClass is the defender's armorclass stat. Check nSize before reading them. */
    int bSpell;
    int bTrap;
    int bMagic;
} IblisHitChance;
typedef int (*IblisHitChanceFn)(IblisHitChance* pHit);

/* A skill.summon behaviour, registered as "summon:<skills.txt skill name>" (case-blind; engine/patches/0379), gives the pet
 * a summon skill of Diablo II's golem kind (srvdofunc 56) makes its own numbers, worked out from the caster, after
 * Diablo II's: it fills what it gives (0 leaves Diablo II's) and returns 1. Diablo I's golem (SpawnGolem). */
typedef struct IblisSummon
{
    int nSize;                  /* sizeof(IblisSummon) as the engine fills it */
    const char* szSkill;        /* the row's name, as the game keeps it */
    int nSkillLevel;
    int nCharLevel;             /* the caster's */
    int nMaxMana;               /* the caster's, whole points */
    int nLife;                  /* out: whole points */
    int nArmorClass, nToHit;    /* out */
    int nMinDamage, nMaxDamage; /* out: whole points */
} IblisSummon;
typedef int (*IblisSummonFn)(IblisSummon* pSummon);

/* A missile.move behaviour, registered under a missiles.txt row's name (case-blind), runs every frame of each such
 * missile after the row's own do function, on the server and on each client: each side flies its own copy of a cast's
 * missiles, so a behaviour must decide from what both sides share (nSeed, the start and aim, the age, its memory), and
 * anything it draws from elsewhere makes the sides disagree. Commands through IblisEngine's Missile functions. */
typedef struct IblisMissile
{
    int nSize;                  /* sizeof(IblisMissile) as the engine fills it */
    int bServer;                /* 1 on the server (hits count there), 0 on a client (drawing only) */
    const char* szMissile;      /* the row's name, as the game keeps it (lower case) */
    int nAge, nFrames;          /* frames flown, and its range in frames */
    int nX, nY;                 /* where it is, in sub-tiles */
    int nStartX, nStartY;       /* where it was first seen */
    int nAimX, nAimY;           /* where it was first headed */
    int nTargetX, nTargetY;     /* where it is headed now */
    int nOwnerType;             /* IBLIS_UNIT_..., -1 without an owner */
    unsigned int nOwnerId;
    int nSkillLevel;
    unsigned int nSeed;         /* the same on every side: from the missile, its start and its aim */
    int* pMemory;               /* eight ints kept with this missile on this side, 0 at its first frame */
    int bFirst;                 /* its first frame here */
    /* since engine/patches/0322 (check nSize covers it): its owner's level (a player's character level, a monster's
     * level as its side knows it), 0 without an owner, for a missile whose doing grows with its caster (Diablo's
     * Guardian lasting longer, Apocalypse hitting harder) */
    int nOwnerLevel;
    /* since engine/patches/0623 (check nSize covers it): on the server, the most life in whole points of the monster whose death
     * left the missile (states.txt DeathMissile), 0 for any other */
    int nDeadLife;
} IblisMissile;

/* A unit a missile found (MissileFindUnits) */
typedef struct IblisFoundUnit
{
    int nUnitType;              /* IBLIS_UNIT_PLAYER or IBLIS_UNIT_MONSTER */
    unsigned int nUnitId;
    int nX, nY;                 /* in sub-tiles */
} IblisFoundUnit;
typedef void (*IblisMissileMoveFn)(const IblisMissile* pMissile);
/* A missile.stop behaviour (engine/patches/0298), registered as a missile.move one and called the same way, runs once on the server as
 * the missile ends by itself: on what it hit (after its missile.hit), at a wall, or at the end of its range; not when MissileEnd ended it. */

/* A missile.hit behaviour, registered under a missiles.txt row's name, runs on the server when such a missile hits a unit (it
 * landed: not one missed or blocked), after its damage is done (engine/patches/0296). The Skill commands act for the missile's
 * owner, with its skill and level. */
typedef struct IblisMissileHit
{
    int nSize;                  /* sizeof(IblisMissileHit) as the engine fills it */
    const char* szMissile;
    int nX, nY;                 /* the missile, in sub-tiles */
    int nOwnerType;
    unsigned int nOwnerId;
    int nOwnerLevel, nSkillLevel;
    int nTargetType;            /* IBLIS_UNIT_PLAYER or IBLIS_UNIT_MONSTER */
    unsigned int nTargetId;
    int nTargetX, nTargetY;
    int nDamage;                /* the life it cost, in whole points */
    int bKilled;                /* it died of it */
    /* since engine/patches/0298 (check nSize covers it): the missile's pMemory as its missile.move behaviour left it, NULL when
     * it has none or hasn't run yet */
    int* pMemory;
} IblisMissileHit;
typedef void (*IblisMissileHitFn)(const IblisMissileHit* pHit);

/* An arrow.land behaviour (engine/patches/0600), registered under a states.txt state's name, runs on the server where a player in that
 * state lands a shot: a missile of his that carries his weapon's damage (missiles.txt SrcDamage), on each unit it hits, and where it
 * ends when that hit nothing (a wall, its range, a missile.move behaviour's end). The Skill commands act for the player; SkillAs
 * names the skill they use. */
typedef struct IblisArrowLand
{
    int nSize;                  /* sizeof(IblisArrowLand) as the engine fills it */
    const char* szMissile;
    int nX, nY;                 /* in sub-tiles: what it hit, or where it ended */
    unsigned int nOwnerId;      /* the player */
    int nTargetType;            /* what it hit (IBLIS_UNIT_...), -1 for nothing */
    unsigned int nTargetId;
} IblisArrowLand;
typedef void (*IblisArrowLandFn)(const IblisArrowLand* pLand);

/* An item.use behaviour, registered under an item's code (items.txt's code, case-blind), runs on the server when a
 * player uses such an item (a right click in the inventory), before the game's own use. It returns 0 to leave the
 * use to the game, 1 when the item is used up (it goes), 2 when it is not used (it stays, and the user says he
 * can't). Commands through IblisEngine's Item functions, for the user. */
typedef struct IblisItemUse
{
    int nSize;                  /* sizeof(IblisItemUse) as the engine fills it */
    const char* szCode;         /* the item's code (lower case as the table has it, no trailing spaces) */
    int nItemLevel, nQuality;
    int nSkillId;               /* the first skill the item names (its item_singleskill stat's parameter), or -1 */
    const char* szUserClass;    /* the user's playerclass.txt code */
    unsigned int nUserId;
    int nDifficulty;
    const char* szSkill;        /* nSkillId's skills.txt name ("" without one); came after the first item.use */
} IblisItemUse;
typedef int (*IblisItemUseFn)(const IblisItemUse* pUse);

/* An item.requirement behaviour, registered as "requirement:<item code>", runs on the client when an item of that code
 * is shown (its tooltip): given the item and the player looking at it, it fills the stat a requirement is in
 * (itemstatcost.txt row: 1 energy), the value and a label ("Required Magic") and returns 1; the engine shows
 * "<label>: <value>", red when the player's base stat is below it. Refusing the item is the mod's own (its item.use
 * or skill.cast), unless it sets bEnforced (engine/patches/0357): then the requirement is one of the item's own, as
 * Strength and Dexterity are (ITEMS_CheckRequirements, asked on the client and the server, with the player's whole
 * stat): below it the item can't be equipped, gives none of its stats and is drawn red, and the line is red by the
 * whole stat too. Fields after szLabel are there when nSize covers them. */
typedef struct IblisItemRequirement
{
    int nSize;
    const char* szCode;
    int nQuality;
    int nSkillId;               /* the skill its item_singleskill names, or -1 */
    const char* szSkill;        /* that skill's skills.txt name, or "" */
    int nSkillLevel;            /* the player's base level in it */
    const char* szUserClass;    /* the player's playerclass.txt code */
    int nStat, nValue;          /* filled by the behaviour */
    char szLabel[48];
    int nChargedSkillId;        /* engine/patches/0357: its first charged skill (item_charged_skill), or -1 */
    const char* szChargedSkill; /* that skill's skills.txt name, or "" */
    int bEnforced;              /* set by the behaviour: the item is unusable below the requirement (above) */
} IblisItemRequirement;
typedef int (*IblisItemRequirementFn)(IblisItemRequirement* pReq);

/* An object.operate behaviour, registered under an objects.txt row's Name (case-blind), runs on the server when a player
 * operates an object of that row (a click on it), before the row's OperateFn (engine/patches/0103). It answers 0 to
 * let the row's OperateFn run as before, 1 when it handled the use. While it runs, IblisEngine's Object commands act on
 * the object: its mode, items and gold dropped at it, a monster made beside it. */
typedef struct IblisObjectOperate
{
    int nSize;
    const char* szObject;       /* its objects.txt Name */
    unsigned int nObjectId;
    int nX, nY;                 /* its subtile */
    int nLevelId, nDifficulty;
    int nMode;                  /* 0 neutral, 1 operating, 2 opened (objects' modes NU, OP, ON) */
    const char* szUserClass;    /* the player's playerclass.txt code */
    unsigned int nUserId;
    unsigned int nSeed;         /* a draw from the object's region seed, for the behaviour's own rolls */
    int nOriginX, nOriginY;     /* the level's top corner in sub-tiles, as IblisMonster's */
    unsigned int nGameSeed;     /* the game's seed, as the level's generator and populate behaviours got it */
} IblisObjectOperate;
typedef int (*IblisObjectOperateFn)(const IblisObjectOperate* pOperate);

/* One of the operating player's items, for an object behaviour (engine/patches/0112) */
typedef struct IblisUserItem
{
    unsigned int nItemId;
    int nPlace;           /* 0 worn, 1 inventory, 2 belt, 3 elsewhere (cube, stash) */
    int nBodyLocation;    /* bodylocs.txt row when worn */
    char szCode[5];       /* its base code, trailing spaces taken off */
    int nQuality;
    int bIdentified;
    int nWidth, nHeight;  /* its inventory cells (engine/patches/0114) */
} IblisUserItem;

/* monster.drop: what a monster killed in a place drops, in place of its treasure class (engine/patches/0089; a
 * place's "drop" names the behaviour). Called on the server as the monster dies. The behaviour writes gold and at most
 * one item and returns 1 when that is the drop (nothing included); 0 leaves the monster to its treasure class. Names
 * are the tables' own: a base's code ("dsw"), a magicprefix.txt or magicsuffix.txt Name, a uniqueitems.txt index. */
#define IBLIS_QUALITY_NORMAL 2
#define IBLIS_QUALITY_MAGIC 4
#define IBLIS_QUALITY_RARE 6      /* engine/patches/0286: szPrefix and szSuffix each name up to three, a tab between them */
#define IBLIS_QUALITY_UNIQUE 7
typedef struct IblisMonsterDrop
{
    int nSize;
    const char* szMonster;      /* its monstats Id */
    int nLevel;                 /* its level, the difficulty's included */
    int nBaseLevel;             /* its monstats Level (normal difficulty's) */
    int nDifficulty;            /* 0 normal, 1 nightmare, 2 hell */
    int bUnique;                /* a unique or superunique monster */
    int nLevelId;
    unsigned int nSeed;         /* from the monster's own seed: the same game drops the same */
    /* written by the behaviour */
    int nGold;                  /* gold to drop, 0 for none */
    const char* szItem;         /* the item's base code, null for none; the text must outlive the call */
    int nItemLevel;             /* 0: the monster's level */
    int nQuality;               /* IBLIS_QUALITY_..., 0 for normal */
    const char* szPrefix;       /* a magic item's prefix and suffix (null for none: one of them at least) */
    const char* szSuffix;
    const char* szUnique;       /* a unique item's uniqueitems.txt index */
    /* a charged skill on the item, as a Diablo staff's spell (engine/patches/0090): a skills.txt name (null for none,
     * as a mod built before these fields leaves it), its level and its charges */
    const char* szChargedSkill;
    int nChargedLevel;
    int nCharges;
    /* engine/patches/0338 (nSize tells): the player who killed the monster, or whose minion did (StateRead's id), 0
     * when no player did; for a behaviour whose drop follows a player's quests (Diablo's SpawnItem making the Brain in
     * place of a monster's roll once Adria has the Black Mushroom). Not set when a quest behaviour asks for a drop. */
    unsigned int nPlayerId;
} IblisMonsterDrop;
typedef int (*IblisMonsterDropFn)(IblisMonsterDrop* pDrop);

/* "quest.event": something a quest may care about happened in a game (docs/QUESTS.md Q2; engine/patches/0117). Called
 * on the server for every quest.event behaviour the mods register, in load order, whatever the place: a mod's quest
 * code keeps its own state (StateRead, StateWrite) and decides what each event means. nEvent says which: */
#define IBLIS_QUEST_ENTER 1     /* the player came into nLevelId from nPreviousLevelId (not sent for the level a game starts
                                   him in); nExit is the exit of a Diablo I place ("exits", its "exit" number) he took out
                                   of nPreviousLevelId, or -1 (a waypoint, a portal, a way in, Diablo II's own exits) */
#define IBLIS_QUEST_KILL 2      /* a monster died at nX, nY: szMonster, bUnique, nSuperUnique; nPlayerId is the player who
                                   killed it (or whose minion did), 0 when no player did */
#define IBLIS_QUEST_PICKUP 3    /* the player picked up an item from the ground (szItem, nUnitId) */
#define IBLIS_QUEST_DROP 4      /* the player dropped an item from his cursor; it lies at nX, nY */
#define IBLIS_QUEST_USE 5       /* the player uses an item (a right click in his inventory), before anything else
                                   handles it, and whether or not the use then does anything */
#define IBLIS_QUEST_OBJECT 6    /* the player operates an object (szObject, nUnitId) at nX, nY, before its own code runs */
#define IBLIS_QUEST_TALK 7      /* the player talks to a monster that can be talked to (szMonster, nUnitId: a town's
                                   people), before Diablo II's own talk; QuestTalkTaken keeps that from starting */
#define IBLIS_QUEST_JOIN 8      /* the player is in the game, his character and its state loaded (once a game, 0139):
                                   the time to send him his quest log (QuestLogSet) */
#define IBLIS_QUEST_MENU 9      /* the player chose in Diablo's store box (QuestMenuShow, 0154): nUnitId the menu's id,
                                   nExit the row chosen, -1 for Esc; or a row of the mod's in a townsperson's menu
                                   (the manifest's "npcMenus", 0540): szMonster and nUnitId him, nExit the row */
#define IBLIS_QUEST_TRADE 10    /* the player bought an item of the stock the mod gave him at a trader (TradeAdd,
                                   engine/patches/0290): nUnitId the trader, nExit the item's tag */
typedef struct IblisQuestEvent
{
    int nSize;
    int nEvent;                 /* IBLIS_QUEST_... */
    unsigned int nPlayerId;     /* the player's unit id (StateRead, StateWrite), 0 for a kill by no player */
    const char* szPlayerName;   /* "" when nPlayerId is 0 */
    int nDifficulty;            /* 0 normal, 1 nightmare, 2 hell */
    int nLevelId;               /* where it happened */
    int nPreviousLevelId;       /* ENTER */
    int nExit;                  /* ENTER, else -1 */
    const char* szMonster;      /* KILL: its monstats Id; "" otherwise */
    int bUnique;                /* KILL: a unique or superunique monster */
    int nSuperUnique;           /* KILL: its superuniques.txt row, -1 for none */
    unsigned int nUnitId;       /* KILL the monster, PICKUP DROP USE the item, OBJECT the object; 0 otherwise */
    const char* szItem;         /* PICKUP DROP USE: the item's base code ("bkd2"); "" otherwise */
    const char* szObject;       /* OBJECT: its objects.txt Name; "" otherwise */
    int nX, nY;                 /* the sub-tile it happened at (the unit's, or the player's) */
    int nOriginX, nOriginY;     /* the level's top corner in sub-tiles: a Diablo I square is ((nX - nOriginX) / 2, ...) */
    /* since engine/patches/0130 (nSize tells): the player's class (its playerclass.txt Code, "" for none) and level */
    const char* szPlayerClass;
    int nPlayerLevel;
    /* since engine/patches/0161: the game's seed, from which its levels are made (a level.generate's nGameSeed) */
    unsigned int nGameSeed;
    /* since engine/patches/0339: for a drop, the sub-tile the player clicked to drop it (Diablo's InvPutItem checks the
     * cursor's square, not where the item lands: the Rune Bomb on the Hive's mound); since 0345 for a pickup, the
     * sub-tile the item lay on; for any other event, nX and nY */
    int nTargetX, nTargetY;
} IblisQuestEvent;
typedef void (*IblisQuestEventFn)(const IblisQuestEvent* pEvent);

/* An object.label behaviour, registered as "label:<objects.txt Name>" (case-blind; engine/patches/0355), runs on the
 * client wherever an object of that row is named (its hover label, a Diablo I info box), every time it is: given the
 * object, where it is and the local player's class, it may write another name to szOut (nOut bytes, Windows-1252) and
 * a Diablo II text colour to *pnColor (1 red, -1 to keep the label's own) and return 1; 0 keeps the engine's name. It
 * must be quick and must not change the game: it may only read what a mod keeps. */
typedef struct IblisObjectLabel
{
    int nSize;                  /* sizeof(IblisObjectLabel) as the engine fills it */
    const char* szObject;       /* its objects.txt Name */
    int nLevelId;
    unsigned int nGameSeed;     /* the game's seed, as for level.generate */
    int nDifficulty;
    int nX, nY;                 /* the object's sub-tile */
    int nOriginX, nOriginY;     /* the level's top corner in sub-tiles: a Diablo I square is ((nX - nOriginX) / 2, ...) */
    const char* szPlayerClass;  /* the local player's playerclass.txt code, "" for none */
    const char* szName;         /* the engine's own name for it ("Closed Door", "Sarcophagus") */
    char* szOut;                /* out */
    int nOut;
    int* pnColor;               /* out */
} IblisObjectLabel;
typedef int (*IblisObjectLabelFn)(const IblisObjectLabel* pLabel);

/* "automap.draw": a Diablo I place's own map, in place of Diablo II's automap (manifest "places", "d1": { "automap":
 * the behaviour's name }; engine/patches/0309). Called on the client every frame the local player is in the place
 * with bDraw 0, to mark what he sees; and when the automap is open, again with bDraw 1, to draw the map with DrawLine
 * and SetPixel. Colours are the place's own palette indexes (Diablo I's): the engine draws each as its nearest
 * Diablo II colour. */
typedef struct IblisAutomap
{
    int nSize;                  /* sizeof(IblisAutomap) as the engine has it */
    int nLevelId;
    unsigned int nGameSeed;     /* the game's seed, as for level.generate */
    int bDraw;                  /* 0: look (the player's sight); 1: draw the map */
    int nX256, nY256;           /* the local player's square, in 256ths, from the level's top corner */
    int nDir;                   /* his facing, Diablo I's: 0 S, 1 SW, 2 W, 3 NW, 4 N, 5 NE, 6 E, 7 SE */
    int nLeft, nTop, nRight, nBottom;   /* bDraw 1: the screen area the map is drawn in, centred on the player */
    void (*DrawLine)(int nX1, int nY1, int nX2, int nY2, int nColor);
    void (*SetPixel)(int nX, int nY, int nColor);
    const char* szParam;        /* the place's "d1" "param" */
    int nWidth, nHeight;        /* the level as its level.generate made it: squares */
    const unsigned short* pPillars;   /* per square, rows top first: the pillar, 0xFFFF none */
    const unsigned char* pSol;  /* per square: SOL (2 blocks sight) */
    const unsigned char* pMegatiles;  /* its megatiles, [x * nMegaHeight + y], or null */
    int nMegaWidth, nMegaHeight;
    /* since engine/patches/0397 (check nSize covers them), bDraw 0 only: what Diablo's DoVision lights (BFLAG_LIT), so
     * the engine draws a monster only where it is lit (Diablo's DrawMonsterHelper; outside towns, Infravision aside).
     * Fill pSeen (nWidth * nHeight, rows top first) with 1 for each square lit and 0 for the rest, from the local
     * player's square and each of pViewers (nViewers squares, x then y: the other players in the level), nRadius
     * squares (Diablo's _pLightRad, the local player's). Left untouched, every monster is drawn. */
    unsigned char* pSeen;
    int nRadius;
    int nViewers;
    const int* pViewers;
    /* since engine/patches/0629 (check nSize covers them): the local player's unit id, as a missile's nOwnerId, and the
     * level's top corner in sub-tiles (a square is 2 x 2: ((nX - nOriginX) / 2, (nY - nOriginY) / 2)), so what a missile
     * of his shows on this client can be marked on his map */
    unsigned int nPlayerId;
    int nOriginX, nOriginY;
} IblisAutomap;
typedef void (*IblisAutomapFn)(const IblisAutomap* pMap);

/* "level.fixture": asked when a fixture (manifest "fixtures", its "ask": the behaviour's name; docs/MODDING.md,
 * "Fixtures"; engine/patches/0500) is about to be put in a game, once, as its room fills on the server: nPacks comes in
 * as the manifest's packs of guards and may be changed (0 to 16). It returns 1, or 0 to leave the whole fixture out of
 * this game. Which players are in the game is the mod's to know (its quest.event joins). */
typedef struct IblisFixtureAsk
{
    int nSize;                  /* sizeof(IblisFixtureAsk) as the engine has it */
    const char* szFixture;      /* the fixture's "id" */
    int nLevelId, nDifficulty;
    unsigned int nGameSeed;     /* IblisQuestEvent's */
    int nPacks;
} IblisFixtureAsk;
typedef int (*IblisLevelFixtureFn)(IblisFixtureAsk* pAsk);

/* "cube.transmute" (engine/patches/0504): a player pressed Transmute in the Horadric Cube. Every one the mods registered
 * is asked on the server, by name, before Diablo II's own recipes are looked at. It gets the cube's items; CubeItemIsA
 * tells their types; CubeTemper makes the result and uses the cube's items up. It returns 1 when it has dealt with the
 * press (made something, or refused), 0 to leave it to the next and to Diablo II's recipes. */
#define IBLIS_QUALITY_RARE 6
#define IBLIS_QUALITY_CRAFTED 8
#define IBLIS_QUALITY_TEMPERED 9
typedef struct IblisCubeItem
{
    unsigned int nItemId;
    char szCode[5];             /* its base code, trailing spaces taken off */
    int nQuality;
    int nItemLevel;
    int bIdentified;
    int nSocketed;              /* the items in its sockets */
} IblisCubeItem;
typedef struct IblisCubeUse
{
    int nSize;                  /* sizeof(IblisCubeUse) as the engine fills it */
    unsigned int nPlayerId;     /* StateRead's id */
    int nPlayerLevel;
    int nDifficulty;
    unsigned int nGameSeed;     /* IblisQuestEvent's */
    unsigned int nSeed;         /* a draw of the player's own, for the behaviour's rolls */
    int nItems;
    const IblisCubeItem* aItems;
} IblisCubeUse;
typedef int (*IblisCubeTransmuteFn)(const IblisCubeUse* pUse);

/* What CubeTemper makes of a rare item in the cube: a copy of it (its base, defense, durability, etherealness, sockets
 * and what is in them, name and class skills) of another quality, keeping nAffixes of its affixes picked at random and
 * rolled again, each value's lowest raised by nFloorPercent of its range, and with szProperties added. */
typedef struct IblisTemper
{
    int nSize;                  /* sizeof(IblisTemper) */
    unsigned int nItemId;
    int nQuality;               /* IBLIS_QUALITY_TEMPERED */
    int nAffixes;               /* at most this many of its affixes are kept */
    int nFloorPercent;          /* 0 to 100 */
    int nItemLevel;             /* the new item's level, 0 to keep it */
    /* properties.txt codes with the values they take: "addxp=10;mag%=-10;gethit-skill:Poison Nova=25,20" (after a colon
     * the property's parameter, a skill's name or a number; after "=" its min, and its max after a comma) */
    const char* szProperties;
    /* since engine/patches/0529 */
    int bJewelSocket;           /* 1 gives an item whose base can't hold sockets (a ring, an amulet, a belt) one, for a jewel only */
} IblisTemper;

/* "worn.effect" (engine/patches/0505): registered as "worn:<an itemstatcost.txt Stat>", it is asked on the server when
 * something happens to a player whose worn items give him that stat: his blows, the blows he takes, his blocks, kills and
 * potions, and his death. nEffect is the stat's value, so one behaviour can tell a mod's effects apart. */
#define IBLIS_WORN_HIT 1        /* he damages a unit, by a blow, a missile or a skill: nPercent scales the damage */
#define IBLIS_WORN_STRUCK 2     /* a unit damages him: nPercent scales it */
#define IBLIS_WORN_BLOCK 3      /* he blocks a unit's blow or missile */
#define IBLIS_WORN_KILL 4       /* he, or his minion, kills a monster */
#define IBLIS_WORN_POTION 5     /* he drinks a potion: nPercent scales the life it gives, bKeep 1 leaves the potion */
#define IBLIS_WORN_DEATH 6      /* he dies, his items still on him */
#define IBLIS_WORN_BLOCKCHANCE 7    /* his chance to block a blow or missile is about to be rolled: nPercent is the chance
                                     * itself, in and out (Diablo II's items can't keep a negative block bonus) */
#define IBLIS_WORN_SWITCH 8     /* he has changed to his other set of weapons (engine/patches/0606) */
#define IBLIS_WORN_CAST 9       /* he is about to pay for a skill that costs mana, his target the other unit if he has one: nDamage is the
                                 * cost in 256ths, and nPercent scales it (engine/patches/0527) */
#define IBLIS_WORN_SECOND 10    /* a second has passed, the wearer alive (0527) */
#define IBLIS_WORN_SWING 11     /* his plain attack's blow is about to fall, his target the other unit if there is one: with a bow never (0624) */

typedef struct IblisWornEffect
{
    int nSize;                  /* sizeof(IblisWornEffect) as the engine fills it */
    int nEvent;                 /* IBLIS_WORN_... */
    int nEffect;                /* the stat's value */
    unsigned int nPlayerId;
    unsigned int nFrame;        /* the game's frame, 25 a second */
    unsigned int nSeed;         /* a draw for the behaviour's rolls, for IBLIS_WORN_POTION only, 0 otherwise */
    int nLife, nMaxLife, nMana, nMaxMana;   /* the player's, in 256ths */
    int nTargetType;            /* the other unit (IBLIS_UNIT_...), -1 for none */
    unsigned int nTargetId;
    int nTargetLife, nTargetMaxLife;        /* its, in 256ths */
    int bTargetFleeing;         /* it runs in terror (Howl, Terror, an item that makes monsters flee) */
    int bTargetCursed;
    int bTargetGreat;           /* a champion, a unique, a superunique or a boss */
    int bMissile;               /* HIT and STRUCK: not a melee blow */
    int nDamage;                /* HIT and STRUCK: the whole damage about to be dealt, in 256ths */
    int nPercent;               /* in: 100 (BLOCKCHANCE: the chance); out */
    int bKeep;                  /* POTION: out */
    int* pMemory;               /* eight ints kept for this player and stat while the game runs, 0 at first */
    /* since engine/patches/0292 (check nSize covers them) */
    int bTargetUndead, bTargetDemon;        /* what kind of monster the other unit is */
    /* since engine/patches/0527 (check nSize covers them) */
    int bNight;                 /* it is night in his act, as Diablo II's clock has it */
    int bAtOnce;                /* POTION: out, 1 has a potion that heals over time give all its life now */
} IblisWornEffect;
typedef void (*IblisWornEffectFn)(IblisWornEffect* pEffect);
/* "worn.item" (engine/patches/0292): as worn.effect, and named alike, but asked once for each different value of the stat
 * among the items he wears, nEffect being that value (worn.effect's is their sum): one stat can then hold a different effect in
 * each worn item. Each value has its own pMemory. An item that is broken gives none. */

struct IblisGiveItem;          /* defined after IblisEngine: named here for C, where a parameter list would keep them to itself */
struct IblisUserItemInfo;

typedef struct IblisEngine
{
    int nSize;                  /* sizeof(IblisEngine) as the engine has it */
    int nInterface;             /* IBLIS_MOD_INTERFACE as the engine has it */
    const char* szEngineVersion;
    const char* szModId;        /* the mod being initialised */

    /* A line in ModLog.txt (with -modlog), under the mod's id. */
    void (*Log)(const char* szLine);
    /* A behaviour, by kind ("place.enter") and name ("<mod id>.<name>" by convention). 1, or 0 when another mod has
     * the name (the report lists both) or the kind is unknown. */
    int (*Register)(const char* szKind, const char* szName, void* pfnBehaviour);
    /* A level's id by its levels.txt Name, or -1 (the tables load after the mods: call it from a behaviour). */
    int (*LevelIdByName)(const char* szName);
    /* A file from the profile's mods (the last mod in the load order that has it wins), its size in *pnSize; null
     * when no mod has it. The bytes stay while the game runs. */
    const void* (*ReadFile)(const char* szPath, unsigned int* pnSize);

    /* The commands of a monster.ai behaviour, for the monster it is called for (outside that call they do nothing
     * and return 0). Each returns 1 when the monster took the command. The first command given is the one done. */
    int (*AiAttack)(int nMode);                         /* at its target, in that mode (IBLIS_MODE_...) */
    int (*AiApproach)(int bRun);                        /* walk or run to its target */
    int (*AiWalkTo)(int nX, int nY, int bRun);
    int (*AiFlee)(int nDistance);                       /* away from its target */
    int (*AiIdle)(int nFrames);                         /* stand (25 frames a second) */
    int (*AiSkill)(const char* szSkill, int bAtTarget, int nX, int nY);   /* a skills.txt skill, by its name */
    int (*AiRandom)(int nRange);                        /* 0 to nRange - 1 from the monster's own seed */

    /* The commands of a skill.cast behaviour, for the cast it is called for (outside it they do nothing and return
     * 0). Each returns 1 when done. Damage goes only to units hostile to the caster. */
    int (*SkillMissile)(const char* szMissile, int nX, int nY, int nTargetX, int nTargetY);   /* a missiles.txt row, the caster's, with the skill and its level */
    int (*SkillHit)(int nUnitType, unsigned int nUnitId, int nPercent);   /* the skill's own damage (its row), nPercent of it */
    int (*SkillDamage)(int nUnitType, unsigned int nUnitId, int nAmount, const char* szElement);   /* phys, fire, ltng, mag or cold */
    int (*SkillHeal)(int nUnitType, unsigned int nUnitId, int nLife, int nMana);   /* added, up to the maximum */
    int (*SkillMove)(int nX, int nY);                    /* the caster, to the nearest free spot there; without the fade of a long journey for a `warp` skill (0631) */
    int (*SkillState)(int nUnitType, unsigned int nUnitId, const char* szState, int nFrames, const char* szStat, int nValue);
                                                         /* a states.txt state for nFrames (0: until removed), with an itemstatcost stat at nValue while it lasts (szStat null for none) */
    int (*SkillRandom)(int nRange);                      /* 0 to nRange - 1 from the caster's seed */
    /* a states.txt state for nFrames with several itemstatcost stats ("strength=30;dexterity=22"); when it ends,
     * szAfterState (null for none) for nAfterFrames with the same stats negated; as the last of them ends the unit
     * loses nEndLifeCost life, never below 1 */
    int (*SkillStates)(int nUnitType, unsigned int nUnitId, const char* szState, int nFrames, const char* szStats,
                       const char* szAfterState, int nAfterFrames, int nEndLifeCost);

    /* The commands of a missile.move behaviour, for the missile it is called for, on its side. */
    int (*MissileTurn)(int nX, int nY);                  /* head for that point, at its speed */
    int (*MissileEnd)(void);                             /* gone after this frame (as if it hit nothing) */
    int (*MissileSpawn)(const char* szMissile, int nX, int nY, int nTargetX, int nTargetY);   /* another, on this side, its owner's, same skill and level */
    /* the nearest living player or monster (its owner too) within nRadius sub-tiles of the missile on either axis, as
     * this side knows them: 1 and its type (IBLIS_UNIT_*), id and position, or 0; any pointer may be null */
    int (*MissileFindUnit)(int nRadius, int* pnUnitType, unsigned int* pnUnitId, int* pnX, int* pnY);

    /* A unit's life and most life, in whole points, on the server: from a skill.cast behaviour, or from a missile.move
     * behaviour on the server's side, where the Skill commands act for the missile's owner with the missile's skill
     * and level (on a client's side they do nothing and return 0) */
    int (*SkillUnitLife)(int nUnitType, unsigned int nUnitId, int* pnLife, int* pnMaxLife);

    /* Up to nMax (at most 64) living players and monsters within nRadius sub-tiles of the missile on either axis, as
     * its side knows them, nearest first: nMask 1 for players, 2 for monsters, 3 for both; bSkipOwner leaves its owner
     * out. Returns how many it wrote to aUnits. */
    int (*MissileFindUnits)(int nRadius, int nMask, int bSkipOwner, IblisFoundUnit* aUnits, int nMax);

    /* The caster (or a server missile's owner) pays nLife life for the skill, never going below 1; on the server */
    int (*SkillLifeCost)(int nLife);

    /* The commands of an item.use behaviour, for the user: a skill's base level (0 if he hasn't it), and learning or
     * raising a skill to a level (a book of Diablo's) */
    int (*ItemUserSkillLevel)(int nSkillId);
    int (*ItemUserSetSkill)(int nSkillId, int nLevel);

    /* The user's base value of an itemstatcost.txt stat (0 strength, 1 energy, 2 dexterity, 3 vitality, ...), for a
     * requirement such as a Diablo book's Magic */
    int (*ItemUserStat)(int nStatId);

    /* A player's skill.cast behaviour can aim the skill at one of his items: SkillTargetItem shows his item cursor
     * (frame nCursor of the shop cursors) over his opened inventory; when he clicks an item the behaviour runs again,
     * with nTargetType 4 and the item's id, and reads and changes that item's base stats (layer 0 for most; a charged
     * skill's, stat 204, is the skill's id << 6 | its level, its value charges | most charges << 8; since
 * engine/patches/0358 it goes in the item's stat list of flag 0x40, where Diablo II keeps charged skills, so the save
 * keeps it, even on a normal item, and the client is told it whole: one the item lacked, or fewer most charges) */
    int (*SkillTargetItem)(int nCursor);
    int (*SkillItemStat)(int nStatId, int nLayer);
    int (*SkillItemStats)(int nStatId, int* anLayers, int* anValues, int nMax);
    int (*SkillSetItemStat)(int nStatId, int nLayer, int nValue);

    /* A skills.txt row's id by its skill name (case-blind; "darkening:Firebolt"), or -1; on either side */
    int (*SkillIdByName)(const char* szSkill);

    /* From a skill.cast behaviour on the server: an object's trap (a chest's or a door's, as Diablo II sets them off;
     * 0 none, -1 no such object), setting it (0 disarms it), and the monster level of the caster's area. A skill whose
     * row has TargetItem is cast at the object clicked (nTargetType 2), as Telekinesis is */
    int (*SkillObjectTrap)(unsigned int nObjectId);
    int (*SkillObjectSetTrap)(unsigned int nObjectId, int nTrap);
    int (*SkillAreaLevel)(void);

    /* From a skill.cast behaviour: the frames a unit's state has left (0 without it), so a cast can add its time to a
     * running one, as Hellfire's Search does */
    int (*SkillStateLeft)(int nUnitType, unsigned int nUnitId, const char* szState);
    /* From a skill.cast behaviour run for an item the player chose (nTargetType 4): destroys that item, as Diablo's
     * Repair does when the item's most durability reaches 0; 1 when it went (engine/patches/0069) */
    int (*SkillDestroyItem)(void);
    /* A mod's own bytes kept with a character, one block per difficulty (0 normal, 1 nightmare, 2 hell), by the mod's id
     * (szModId) and the player's unit id (engine/patches/0072, docs/QUESTS.md Q1). They are read from
     * "<name>.<mod id>.state" beside the character's .d2s when he is loaded, and written there when Diablo II saves him;
     * the .d2s stays 1.14d's. In a TCP/IP or open game it travels with his save (0531), if the two are under 16 KB together.
     * StateRead copies up to nMax bytes and returns the block's size (0: none yet, -1: no such player); StateWrite replaces the block (at most 65536 bytes) and returns 1 */
    int (*StateRead)(const char* szModId, unsigned int nPlayerId, int nDifficulty, void* pBuffer, int nMax);
    int (*StateWrite)(const char* szModId, unsigned int nPlayerId, int nDifficulty, const void* pData, int nSize);
    /* From an item.use behaviour: the user's life, most life, mana and most mana in whole points (any pointer may be
     * null), and a heal of life and mana added up to the most, as a Diablo potion heals (engine/patches/0095) */
    int (*ItemUserLife)(int* pnLife, int* pnMaxLife, int* pnMana, int* pnMaxMana);
    int (*ItemUserHeal)(int nLife, int nMana);
    /* From an object.operate behaviour (engine/patches/0103): the object's mode (0 neutral, 1 operating: its OP frames
     * play, then the game goes on as for its own barrels; 2 opened), and whether it can be clicked again; an item or
     * gold dropped beside it, as a monster.drop's IblisMonsterDrop describes one (nGold, szItem, nItemLevel, nQuality,
     * the affixes or unique, a charged skill); a monstats Id made beside it (Diablo's sarcophagus skeleton). Each
     * returns 1 when done. */
    int (*ObjectSetMode)(int nMode, int bSelectable);
    int (*ObjectDrop)(const IblisMonsterDrop* pDrop);
    int (*ObjectSpawnMonster)(const char* szMonster);
    /* From an object.operate behaviour on a Diablo I level (engine/patches/0107): a square's pillar (a frame of the
     * level's pillars, 0xFFFF none) and its SOL bits (1 walking, 2 sight, 4 missiles), as Diablo's ObjSetMicro
     * changes a piece (a door opened or closed); the collision of its four sub-tiles follows, and every player of the
     * game sees it drawn (they share the engine's copy of the level). Squares count from the level's corner, as
     * IblisObjectOperate's nOriginX/Y and a populate's. ObjectSquareTaken: 1 when a player, a monster or a corpse
     * stands on the square. */
    int (*ObjectSetSquare)(int nSquareX, int nSquareY, int nPillar, int nSol);
    int (*ObjectSquareTaken)(int nSquareX, int nSquareY);
    /* From an object.operate behaviour, the player who operated it (engine/patches/0112): the ItemUser commands act on
     * him as for an item's use; UserItems lists his items (up to nMax; the count of all); UserTargetItem makes one the
     * item the Skill item commands read and change (SkillItemStat, SkillItemStats, SkillSetItemStat, SkillDestroyItem:
     * durability, defense, damage, a charged skill's charges); UserAddStat adds to one of his base stats (an
     * itemstatcost.txt id, whole points), as a Diablo shrine changes them. Since engine/patches/0341 these act for an
     * item.use behaviour's user as well (a Diablo elixir). */
    int (*UserItems)(IblisUserItem* aItems, int nMax);
    int (*UserTargetItem)(unsigned int nItemId);
    int (*UserAddStat)(int nStatId, int nDelta);
    /* From an object.operate behaviour, more for the operating player (engine/patches/0114): one of his items
     * identified, as a scroll does; him moved to a square of his Diablo I level (the nearest free place to it); a skill
     * cast by him as an item's effect (no cost, no need to know it: a Diablo shrine's Mana Shield or Nova); gold added
     * up to what he can carry (returns the gold added); since engine/patches/0540 less than 0 is gold spent, what he
     * carries first and then his stash's, as a shop takes it (returns the gold spent, 0 when he hasn't enough). */
    int (*UserIdentifyItem)(unsigned int nItemId);
    int (*UserTeleport)(int nSquareX, int nSquareY);
    int (*UserCastSkill)(int nSkillId, int nSkillLevel);
    int (*UserGold)(int nGold);
    /* From an object.operate behaviour on a Diablo I level (engine/patches/0116): the object standing on a square, its
     * room filled, back to neutral and usable (its collision as its row has it), as a Diablo shrine refills the level's
     * chests; 1 when one was there */
    int (*ObjectReset)(int nSquareX, int nSquareY);
    /* From a quest.event or place.enter behaviour, for the game it was called in (engine/patches/0118; docs/QUESTS.md
     * Q3). ExitSet: a Diablo I place's exit (its "exits" number) leads to nTargetLevelId from now on (it must have an
     * exit leading back), or is closed (0), or is as the manifest says again (-1); it opens within a second, or at once
     * if a player is in either place. Closing applies to an exit not yet opened in the game: an open pair stays.
     * WayInSet: a place's way in ("from") opens (1), stays shut (0), or is as the manifest says ("fromOpen", -1); it
     * opens beside the next player who is in its level. Since engine/patches/0515, 2 keeps it shut but showing: the
     * place's "wayInShut" object stands where the way in will, and opening it (1) puts the way in there in its place,
     * once the object has played its operating frames when it is playing them. An open way in stays open when
     * asked for 2. Each returns 1 when done, 0 when called outside such a
     * behaviour or for a level that isn't such a place. */
    int (*ExitSet)(int nLevelId, int nExit, int nTargetLevelId);
    int (*WayInSet)(int nPlaceLevelId, int nOpen);
    /* From a quest.event behaviour, for its game (engine/patches/0121; docs/QUESTS.md Q3). Squares count from the corner
     * of the level the event happened in, as IblisQuestEvent's nOriginX/Y, and must be near where it happened (in its
     * room or one beside it). QuestDrop: gold and an item, as a monster.drop answers, made on the free place nearest the
     * square (Diablo's quest items where a monster fell: the Butcher's cleaver). QuestSpawnMonster: a monstats Id made
     * there. QuestSound: a sounds.txt row (its Sound name) played to the event's player, as Diablo's quest speech and
     * sounds; 0 when the game has no client with the sounds loaded (a game server). Each returns 1 when done. Since
     * engine/patches/0342 a QuestDrop on a square out of reach (no room in play near the event) is kept for the game and
     * made when a room on the square fills or a later quest event reaches it (Diablo's quest items laid as a level loads),
     * and returns 1. */
    int (*QuestDrop)(const IblisMonsterDrop* pDrop, int nSquareX, int nSquareY);
    int (*QuestSpawnMonster)(const char* szMonster, int nSquareX, int nSquareY);
    int (*QuestSound)(const char* szSound);
    /* From a quest.event behaviour (engine/patches/0130; docs/QUESTS.md Q6): QuestTalkTaken, during a talk event, keeps
     * Diablo II's own talk with that monster from starting (the mod answers instead); QuestText shows a string (its key,
     * from the mods' strings) to the event's player in the game's scrolling talk box, with a sounds.txt row as its
     * speech (null for none), as Diablo's quest texts are shown. The text is wrapped to the box; a first line of digits
     * is its scroll rate (Diablo II's own talk strings start so), 60 otherwise. Each returns 1 when done. */
    int (*QuestTalkTaken)(void);
    int (*QuestText)(const char* szStringKey, const char* szSound);
    /* engine/patches/0131: QuestText as Diablo shows it in a place with Diablo's quest box (manifest "uiArt"
     * "questTextBox", "questTextFont", "questTextFontTable"): Diablo's parchment box, its font, scrolling at nSpeed
     * (Diablo's text table's txtspd, 1 to 9; 0 for 5), closed by a click or Esc as Diablo's is. Elsewhere it is
     * QuestText. Returns 1 when sent. */
    int (*QuestScroll)(const char* szStringKey, const char* szSound, int nSpeed);
    /* engine/patches/0139, from a quest.event behaviour: a line of the event's player's quest log, Diablo's (manifest
     * "uiArt" "questLog" ...) in a place that has it: the quest's name (a string key), its place among the lines
     * (Diablo's quest number), whether it shows (Diablo's active quests in the log), and the text a click on it
     * replays in Diablo's quest box (a string key, its speech, its scroll speed as QuestScroll's; null for none). A
     * line is known by its name; sending it again changes it. Returns 1 when sent. */
    int (*QuestLogSet)(const char* szQuestKey, int nOrder, int bShown, const char* szTextKey, const char* szSound, int nSpeed);
    /* engine/patches/0140, from a quest.event behaviour: in level nLevelId of the event's game, every monster of
     * monstats Id szFrom becomes szTo where it stands, now and whenever that level's rooms are filled later in the
     * game (szTo null: as before), as Diablo's Wounded Townsman becomes the Slain Townsman. For the game, not a player.
     * Returns 1 when kept. */
    int (*QuestMonsterSwap)(int nLevelId, const char* szFrom, const char* szTo);
    /* engine/patches/0148, from a quest.event behaviour: one of the "squareSets" of the place drawn from a map at
     * nLevelId goes in (1) or out (0), as Diablo's TownOpenHive and TownOpenGrave put other pieces on Tristram's
     * squares: its squares take the set's pillars and SOL (the map's again when out), drawn and walked so at once, and
     * the game's players are told. A map place is one in the whole process, so the last word holds for every game in
     * it: a mod sets each set it uses when a player joins. Returns 1 when sent, 0 for no such place or set. */
    int (*QuestSquares)(int nLevelId, const char* szSet, int bIn);
    /* engine/patches/0154, from a quest.event behaviour: Diablo's store box (stores.cpp) for the event's player, in a
     * place whose mod names its art ("uiArt" "storeBox" and the rest, docs/MODDING.md). QuestMenuLine sets row nRow
     * (0 to 23) of the next menu, as AddSText and AddSLine: a string key (null for none), its x, flags
     * (IBLIS_MENU_...) and a value shown right-aligned (-1 for none; a row not centred). QuestMenuShow shows the rows
     * set since the last show as menu nMenu (its id comes back with the choice), big (DrawQTextBack's box) or small, with
     * row nSelected chosen (-1: the first that can be). QuestMenuClose closes it. The player's choice comes back as an
     * IBLIS_QUEST_MENU event. Each returns 1 when sent. */
    int (*QuestMenuLine)(int nRow, const char* szKey, int nX, int nFlags, int nValue);
    int (*QuestMenuShow)(int nMenu, int bBig, int nSelected);
    int (*QuestMenuClose)(void);
    /* engine/patches/0156, from a quest.event behaviour: how many items of base code szCode the event's player has
     * (worn, carried, in the belt or elsewhere), as Diablo's PlrHasItem; with bTake one of them is taken away, as
     * RemoveInvItem (Cain taking the Staff of Lazarus). */
    int (*QuestPlayerItem)(const char* szCode, int bTake);
    /* engine/patches/0161, from a quest.event behaviour: square (nSquareX, nSquareY) of Diablo I level nLevelId (a
     * generated place, or one drawn from a map) in the event's game takes a pillar (0xFFFF none) and SOL bits, as
     * Diablo's quest code changes a level's pieces when a way opens (Lazarus's death opening the pentagram on level 15).
     * Squares count from that level's corner. The change goes into the engine's copy of the level for the game's seed,
     * which drawing and collision read, so every game of the process with that seed has it, as a door opened by
     * ObjectSetSquare; the collision of the level's rooms in play follows at once, the others' when they come into
     * play. A level not made yet in the process is made first. A mod puts the squares in again when a player enters
     * (a game made later starts from the level as generated). Returns 1 when done. */
    int (*QuestLevelSquare)(int nLevelId, int nSquareX, int nSquareY, int nPillar, int nSol);
    /* engine/patches/0169, from a quest.event behaviour: the mods' cinematic szName ("cinematics" in a manifest: its
     * movies, played in turn) for the event's player, and with bLeave the game then left, as Save and Exit leaves it
     * (Diablo's ending after Diablo's death: DoEnding's movies, then the menu). A movie that can't be read is
     * skipped. Returns 1 when sent. */
    int (*QuestCinematic)(const char* szName, int bLeave);
    /* engine/patches/0174, from a quest.event behaviour: Diablo's ending after Diablo's death (monster.cpp M_DiabloDeath,
     * M_DoDeath, PrepDoEnding). Every other monster of the level where the event happened dies where it stands, with no
     * item and no experience (a player's own summons are kept); then each player of the game stops taking input, his
     * view moves toward square (nSquareX, nSquareY) one square a tick (50 ms, Diablo's) on each axis, and after nTicks
     * ticks (Diablo: 140) the mods' cinematic szName plays and he leaves the game, as QuestCinematic with bLeave.
     * Returns 1 plus the monsters that died, 0 when not done (no such cinematic, or the event has no unit). */
    int (*QuestEnding)(int nSquareX, int nSquareY, int nTicks, const char* szCinematic);
    /* engine/patches/0175, from an object.operate behaviour: a sounds.txt row (its Sound name) played at the object for
     * every player of the game in its level, positioned where the object stands, as Diablo's PlaySfxLoc plays an
     * object's sound (a lever, a door, a chest). Returns 1 when sent, 0 for no such sound. */
    int (*ObjectSound)(const char* szSound);
    /* engine/patches/0180, from a quest.event behaviour, for Diablo's store box: QuestMenuText sets a row as
     * QuestMenuLine does but with its own text (up to 95 characters, the box's font: an item's name, its price line).
     * QuestMenuScroll makes the next menu a list that scrolls, as stores.cpp's stextscrl: its first item's row (stextup)
     * and its last's (stextdown), the first item shown (stextsval) and how many there are (storenumh), with Diablo's
     * slider ("uiArt" "storeSlider", TextSlid.CEL). At the first item's row Up asks for the items before
     * (IBLIS_MENU_SCROLL_UP comes back as the row), at the last Down for those after, Page Up and Page Down for four; the
     * behaviour shows the list from its new first item with QuestMenuShow's row -2, which keeps the chosen row. A click on
     * an item's other rows chooses it, and in such a list the row 22 ("Back") is chosen by a click though not choosable. */
    int (*QuestMenuText)(int nRow, const char* szText, int nX, int nFlags, int nValue);
    int (*QuestMenuScroll)(int nUpRow, int nDownRow, int nFirst, int nCount);
    /* engine/patches/0181, from a quest.event behaviour: an item put in the event's player's inventory, as Diablo's
     * stores sell one (StoreAutoPlace): where it fits, or nothing made and 0 when it doesn't (Diablo's "no room"). */
    int (*QuestGiveItem)(const struct IblisGiveItem* pItem);
    /* engine/patches/0198, for the player an object.operate or quest.event behaviour acts for (as UserItems): one of his
     * items' level, prefix and suffix (each its row's Name, and for each of the row's mods the value the item has of the
     * mod's first stat, in whole points, with the row's range: a mod can work back to the value Diablo rolled), its
     * unique (uniqueitems.txt index), durability, defense, quantity and first charged skill; 0 when he has no such item. UserGoldRoom: the
     * gold he has room for (Diablo II's limit for his level, less what he carries), as Diablo's StoreGoldFit asks before
     * a sale. */
    int (*UserItemInfo)(unsigned int nItemId, struct IblisUserItemInfo* pInfo);
    int (*UserGoldRoom)(void);
    /* engine/patches/0301, for the same player: one of his items recharged, its charged skills full, as Diablo II's own
     * recharge does (its client told); 1 when a charge was added. Diablo's Adria recharging a staff. */
    int (*UserRechargeItem)(unsigned int nItemId);
    /* engine/patches/0327, from a skill.cast behaviour: the caster (a player) opens a town portal, as his scroll of Town
     * Portal does (none in a town or a level that prevents one; his earlier one closes); 1 when it opened. Diablo's Town
     * Portal spell. */
    int (*SkillTownPortal)(void);
    /* engine/patches/0329, from an object.operate or quest.event behaviour (or a skill.cast's player): a mod string (its
     * key) shown over the player's head for his own eyes, as Diablo II shows a unit's overhead chat; one byte a
     * letter. Diablo's messages ("You feel stronger."). 1 when sent. */
    int (*UserMessage)(const char* szStringKey);
    /* engine/patches/0330, from an object.operate behaviour: a trap set off by the operating player. Diablo II's own
     * unseen trap monster (trap-firebolt, as its trapped chests make one) appears on a square of his Diablo I level
     * (counted from its corner, as IblisObjectOperate's nOriginX/Y) at character level nCasterLevel, casts the skills.txt
     * skill szSkill at level nSkillLevel at him, and goes nFrames later. Diablo's trapped chests and wall traps (a
     * skill.damage behaviour can read the level as the caster's). 1 when cast. */
    int (*ObjectTrap)(const char* szSkill, int nSkillLevel, int nCasterLevel, int nSquareX, int nSquareY, int nFrames);
    /* engine/patches/0331, from an object.operate behaviour: the object bursts, as Diablo's exploding barrels do. Each
     * living player and monster within nRadius sub-tiles of it takes damage of szElement ("phys", "fire", "ltng",
     * "cold") between the players' or the monsters' range, whole points, rolled on the object's seed, with no roll to
     * hit; then every other object of its objects.txt row near it, still unused, is operated by the same player (its
     * own object.operate behaviour runs, so a barrel sets off the next). Call it after ObjectSetMode, so a burst
     * coming back finds this one used. 1 when done. */
    int (*ObjectBurst)(int nRadius, int nPlayerMin, int nPlayerMax, int nMonsterMin, int nMonsterMax, const char* szElement);
    /* engine/patches/0332, from an object.operate behaviour (or a skill.cast's player): one of the player's items in
     * his inventory or belt (an IblisUserItem's nItemId) is made again as the base szCode where it lies, as Diablo II's
     * Transmogrify makes its own: a normal item of its level and seed, in its cells or belt slot (elsewhere if they're
     * taken); only a base of the same inventory size. Diablo's Eldritch shrine turning his potions into Rejuvenation.
     * 1 when done. */
    int (*UserItemSetBase)(unsigned int nItemId, const char* szCode);
    /* engine/patches/0333, from an object.operate behaviour (or a skill.cast's player): experience for the player. A gain
     * as a kill's (his levels as Diablo II gives them); a loss straight off his experience, down to 0, no level lost
     * (Diablo's Glowing shrine). His experience is ItemUserStat(13). 1 when done. */
    int (*UserExperience)(int nDelta);
    /* engine/patches/0335, from a quest.event behaviour: in level nLevelId of the event's game, every monster of monstats
     * Id szMonster that isn't dying or dead dies where it stands, with no killer (no experience); its treasure drops when
     * bDrop. Diablo's M_StartKill(i, -1): Lachdanan laid to rest once he has the Golden Elixir. Only the monsters there
     * now. Returns how many died. */
    int (*QuestMonsterKill)(int nLevelId, const char* szMonster, int bDrop);
    /* engine/patches/0337, from a quest.event behaviour for a drop (IBLIS_QUEST_DROP): the dropped item goes from the
     * ground once the event is done, for every player, as Diablo's InvPutItem uses up a quest item put where it acts
     * (Hellfire's Rune Bomb dropped at the Hive's entrance: nothing is placed). Returns 1 when it will go, 0 outside a
     * drop event. */
    int (*QuestItemRemove)(void);
    /* engine/patches/0340, from a quest.event behaviour: in level nLevelId of the event's game, every monster of monstats
     * Id szMonster that isn't dying or dead has its base stat nStat (an itemstatcost.txt row: 31 armour, 6 and 7 life
     * and maximum life in 256ths, 37 magic resistance and the rest) set to nValue (IBLIS_STAT_SET), raised by it
     * (IBLIS_STAT_ADD), made nValue percent of itself (IBLIS_STAT_PERCENT) or set to its own base stat nValue
     * (IBLIS_STAT_COPY: its life to its maximum). Diablo's monster_some_crypt: Na-Krul weakened once his tomes are read.
     * Only the monsters there now. Returns how many changed. */
    int (*QuestMonsterStat)(int nLevelId, const char* szMonster, int nStat, int nValue, int nOp);
    /* engine/patches/0343, from a quest.event behaviour: in level nLevelId of the event's game, every monster of monstats
     * Id szMonster goes, unseen and with nothing dropped, now and whenever that level's rooms are filled later in the
     * game, as Diablo's InitTowners leaves a townsperson out (Lester once he has given his reward, the Wounded Townsman
     * once the Butcher is dead). For the game, not a player. QuestMonsterSwap(level, monster, monster) puts it back.
     * Returns 1 when kept. */
    int (*QuestMonsterRemove)(int nLevelId, const char* szMonster);
    /* engine/patches/0344, from a quest.event behaviour: QuestSound played nTicks later (Diablo's game ticks, 50 ms each;
     * up to 0xFFFF), as Diablo's sfxdelay holds a line after the player comes into a level (PlayDungMsgs). The client
     * holds it; 0 plays it now. Returns 1 when sent. */
    int (*QuestSoundLater)(const char* szSound, int nTicks);
    /* engine/patches/0345, from a quest.event behaviour: an item kept between games for every character, as Hellfire
     * keeps the Cornerstone of the World's item in the registry. QuestItemKeep writes the ground item nItemId of the
     * event's game (with its socketed items) as szKey (letters, digits, - _ .) in the save folder, or that there is none
     * when nItemId is 0; returns 1 when written. QuestItemLay makes the item kept as szKey on a Diablo I square of the
     * event's level (as QuestDrop counts them, exactly there), at once or when that square's room fills: its unit id when
     * made now, 1 when kept for its room, 0 when none is kept. A pickup event's nTargetX, nTargetY are where the item lay
     * (0345). */
    int (*QuestItemKeep)(const char* szKey, unsigned int nItemId);
    int (*QuestItemLay)(const char* szKey, int nSquareX, int nSquareY);
    /* engine/patches/0346, from a quest.event behaviour: a missiles.txt row (its name) made by the game on a Diablo I
     * square of the event's level (as QuestDrop counts them), still, owned by the event's player (else its unit), and
     * sent to every client (Hellfire's Rune Bomb: MIS_HIVEEXP at the Hive's four squares). Returns 1 when made. */
    int (*QuestMissile)(const char* szMissile, int nSquareX, int nSquareY);
    /* engine/patches/0347, from a quest.event behaviour: a picture shown to the event's player over his view, as
     * Diablo's 640 x 352 view, until he clicks or presses a key (Hellfire's Cathedral Map: doom_init). szKey is a
     * "uiArt" key of the place's mod starting "picture" (at most 15 characters), naming its art. Returns 1 when sent. */
    int (*QuestPicture)(const char* szKey);
    /* engine/patches/0348, from a quest.event behaviour: an object (its objects.txt Name) made on a Diablo I square of
     * the event's level (as QuestDrop counts them), at once or when that square's room fills, as Diablo's ObjChangeMap
     * adds the doors and lights of the part of a level it opens. Returns 1 when made or kept. */
    int (*QuestObjectAdd)(const char* szObject, int nSquareX, int nSquareY);
    /* engine/patches/0351, from a quest.event behaviour: the unit id the item kept as szKey was made as in the event's
     * game by QuestItemLay, at once or as its room filled; 0 while it is not made. Diablo II lays an item on the nearest
     * free sub-tile, so it may lie squares from where it was asked for: its pickup event's nUnitId tells it. Since 0351
     * an item picked up into the inventory, belt or a hand sends a pickup event too, with nTargetX, nTargetY where it
     * lay. */
    unsigned int (*QuestItemLaid)(const char* szKey);
    /* engine/patches/0359, from a combat.hit behaviour asked a player's blow's damage (bDamage, phases 1 and 2): his
     * whole value of an itemstatcost.txt stat, by its Stat name (a mod's own item stat, as Diablo's Jester's); 0 for a
     * stat that isn't there, and outside such a call. */
    int (*HitAttackerStat)(const char* szStat);
    /* engine/patches/0360, from the same call: life (256ths of a point) taken from that player by his own blow, what he
     * has less nLife when he has more, else 1 life left (Hellfire's "of peril"); 1 when taken. */
    int (*HitAttackerLoseLife)(int nLife);
    /* engine/patches/0361, from a combat.hit behaviour asked a player's blow's damage in phase 1: with bDo 0, 1 when the
     * monster it lands on can be copied (no unique, superunique, champion or boss); with bDo 1, the same, and a copy of
     * it (its monstats row, full life) is made on the nearest free place beside it after the blow (Hellfire's
     * Doppelganger's). */
    int (*HitDefenderClone)(int bDo);
    /* engine/patches/0362, from the same call: once the hit is done, each weapon in the player's hands with the item stat
     * szMark loses its own value of it from its enhanced damage (kept in the save, its client told), and one whose
     * enhanced damage would come to nBreak or below crumbles (Hellfire's "of decay"). 1 when asked. */
    int (*HitAttackerWeaponDecay)(const char* szMark, int nBreak);
    /* engine/patches/0379, from a skill.cast behaviour: the base stat szStat (an itemstatcost.txt row's name) of the unit
     * raised by nDelta, never below 0, kept in a player's save as the row says; the new value, or -1 (Hellfire's
     * Reflect adds its charges). */
    int (*SkillAddStat)(int nUnitType, unsigned int nUnitId, const char* szStat, int nDelta);
    /* engine/patches/0379, from a combat.hit behaviour asked for a monster's melee blow on a player (bDamage 1 with
     * nDamagePhase 3; the defender the player): his stat szStat (his items' and states' included), -1 for none;
     * his base stat raised by nDelta (the new value, never below 0); and nDamage (256ths) of physical damage sent back
     * to the monster once the blow is worked out, as Diablo II's thorns do, which can kill it (Hellfire's Reflect).
     * Since engine/patches/0384 HitDefenderStat (and HitAttackerStat) also answer while the behaviour is asked for a
     * hit's chance (neither bBlock, bDamage nor bRecovery): Hellfire's armour against demons and undead. */
    int (*HitDefenderStat)(const char* szStat);
    int (*HitDefenderAddStat)(const char* szStat, int nDelta);
    int (*HitReflect)(int nDamage);
    /* engine/patches/0385, on the client: the path of a file of the local character's own beside his save,
     * "<save folder><name>.<szSuffix>" (by convention "<mod id>.<name>"), in szPath (nMax bytes); 1, or 0 with no
     * character yet. The mod reads and writes it itself: client data kept between games (Diablo's automap). */
    int (*ClientCharacterFile)(const char* szSuffix, char* szPath, int nMax);
    /* engine/patches/0386, from an object.operate behaviour: ObjectTrap aimed as Diablo's Obj_Trap aims a wall trap:
     * at the operating player when he stands within one Diablo I square of square nTargetX, nTargetY (what the trap
     * watches), else at that square itself. 1 when cast. */
    int (*ObjectTrapAt)(const char* szSkill, int nSkillLevel, int nCasterLevel, int nSquareX, int nSquareY, int nFrames,
                        int nTargetX, int nTargetY);
    /* engine/patches/0393, from a skill.cast behaviour: a unit's stat (an itemstatcost.txt row's name; its items' and
     * states' included), -1 for no such unit or stat; and what a monster is: its monstats.txt row's Id in *pszClass
     * (when asked) and IBLIS_MONSTER_* flags, -1 for a unit that isn't a monster (Hellfire's Berserk passes over
     * uniques, Diablo, a player's golem and the magic-immune). */
    int (*SkillUnitStat)(int nUnitType, unsigned int nUnitId, const char* szStat);
    int (*SkillUnitMonster)(int nUnitType, unsigned int nUnitId, const char** pszClass);
    /* engine/patches/0429, from a monster.ai behaviour: the animation of a mode (IBLIS_MODE_...) played once facing
     * nX, nY, with no target and so no blow (a missile the row's Miss column gives the mode still goes): the one command
     * of that think, 0 when the monster has no such mode. AiState sets a states.txt state on the monster or takes it off
     * (it has no end of its own) and is no command: "invis" isn't drawn, makes no sound and, in a place a mod adds,
     * can't be picked with the cursor. Diablo's Hidden, mages and fire demons fade in and out with the two. */
    int (*AiAnimate)(int nMode, int nX, int nY);
    int (*AiState)(const char* szState, int bSet);
    /* engine/patches/0435: a loaded mod's setting (its manifest's "settings", turned on and off on the Mods screen and
     * kept in IblisEngine.ini as -modsetting MOD:ID=on|off), szKey "MOD:ID": 1 on, 0 off (also when the file its
     * "needs" names isn't found), -1 no such mod or setting. Read where it matters, each time: a change the Mods
     * screen applies holds at once. In a game with several players the server's reading is the game's. */
    int (*ModSetting)(const char* szKey);
    /* engine/patches/0504, from a cube.transmute behaviour: whether an item in the cube is of an itemtypes.txt Code
     * ("armo", "weap", "belt"), as the table nests them; and the tempering of one. CubeTemper returns 1 when the new
     * item is in the cube and everything that was in it is gone, 0 (nothing changed) when it couldn't be made: the item
     * isn't a rare in the cube with an affix, or szProperties names a property or skill the tables don't have. */
    int (*CubeItemIsA)(unsigned int nItemId, const char* szTypeCode);
    int (*CubeTemper)(const IblisTemper* pTemper);
    /* engine/patches/0505, from a worn.effect behaviour: life and mana (256ths) added to the player, up to his most;
     * the other unit stunned for nFrames (as Diablo II's own stun: not a boss, nor one that can't be); the worn item
     * that gives the stat destroyed. Each returns 1 when done. */
    int (*WornHeal)(int nLife, int nMana);
    int (*WornStun)(int nFrames);
    int (*WornDestroy)(void);
    /* engine/patches/0510, from a quest.event behaviour: in level nLevelId of the event's game, every character of
     * monstats Id szMonster whose AI is NpcStationary leaves as 1.14d's Izual's spirit does: after nFrames (25 a second; time
     * for a QuestText, which isn't a talk of the game's own), once nobody is talking with him, he plays his death mode (his art's own fading), killable or not, and the level's players hear szSound (a
     * sounds.txt row, or null). Nothing drops and no kill is counted. Only those there now. Returns how many. */
    int (*QuestMonsterLeave)(int nLevelId, const char* szMonster, const char* szSound, int nFrames);
    /* engine/patches/0511, from a quest.event behaviour: the mod's quest szQuest (its "id" in the manifest's "questLog")
     * on the event's player's quest log, Diablo II's own: its state (IBLIS_PANEL_...), what the page says of it
     * (szTextKey, a string key, at most 299 characters; null for nothing, or when done for the game's own line), what the page's last message button shows
     * again and the speech it plays (szLastKey a string key, szLastSound a sounds.txt row; null for none), and, with
     * bTell, the quest log button by the player's portrait, as when one of the game's own quests moves on. Send every
     * quest at IBLIS_QUEST_JOIN; the client keeps them for the game. Returns 1 when sent. Since engine/patches/0521 szQuest
     * may be a shipped quest of the manifest's "questLog" too, by its picture ("a4q3", Terror's End): with IBLIS_PANEL_ACTIVE szTextKey
     * takes the place of the page's text while that quest is under way, with any other state the game's own is back; its
     * state and its message button stay the game's. */
    int (*QuestPanelSet)(const char* szQuest, int nState, const char* szTextKey, const char* szLastKey, const char* szLastSound, int bTell);
    /* engine/patches/0290, from a quest.event behaviour: a mod's townsperson sells in Diablo II's own trade window. The
     * stock is the event's player's own and is there while the window is: TradeBegin empties it for the person nNpcId (a
     * monster of the mod's that can be talked to; 0 for Diablo II's own traders, or while he trades already); TradeAdd
     * puts an item in it (1 when it was made and fits), as a monster.drop behaviour writes one (nGold isn't used), the
     * same item from the same nSeed, so the stock can be given again each time; TradeOpen opens the window. Diablo II's
     * own code sells it at its own price (an npc.txt row for the monster, or Charsi's without), buys the player's items
     * and repairs them. An item bought leaves the stock (not with IBLIS_TRADE_ALWAYS) and comes back as an
     * IBLIS_QUEST_TRADE event with its nTag, during which TradeAdd may put another in its place. */
    int (*TradeBegin)(unsigned int nNpcId);
    int (*TradeAdd)(const struct IblisMonsterDrop* pItem, unsigned int nSeed, int nTag, int nFlags);
    int (*TradeOpen)(int nFlags);
    /* engine/patches/0292, from a worn.effect or worn.item behaviour: 0 to nRange - 1 from the player's seed; a stat (an
     * itemstatcost.txt row's name) of his, or with bTarget of the other unit's, as the game keeps it; a skill cast as Diablo
     * II casts an item's own, for nothing, at the other unit or (bAtTarget 0) round the player; mana (256ths) taken, 0 and none
     * taken when he has less; from a worn.item behaviour only, charges given back to the item's charged skills, returning how
     * many; and as he kills a monster that isn't a champion or a unique, the monster raised to fight for him for a minute, as
     * Diablo II's "Reanimate As" does it, or dropping once more by its place's monster.drop. */
    int (*WornRandom)(int nRange);
    int (*WornStat)(const char* szStat, int bTarget);
    int (*WornCast)(const char* szSkill, int nLevel, int bAtTarget);
    int (*WornSpendMana)(int nMana);
    int (*WornRecharge)(int nCharges);
    int (*WornRaise)(void);
    int (*WornDropAgain)(void);
    /* the same: life (256ths) taken, never his last point; 1 with a weapon in hand plus 2 while the skill he uses is a weapon's
     * (Attack, or one whose skills.txt row asks for a kind of item; at rest, the skill under his left button); and from a worn.item behaviour, nAdd (or less) on the worn
     * weapon's enhanced damage, up to nMost, the weapon destroyed at nBreak or below: what it has now */
    int (*WornLoseLife)(int nLife);
    int (*WornWeapon)(void);
    int (*WornEnhance)(int nAdd, int nMost, int nBreak);
    /* engine/patches/0292: whether the caster of a skill.cast behaviour (on the server), or the owner of a missile.move
     * behaviour's missile (on either side), wears an item whose stat szStat is nValue */
    int (*SkillWears)(const char* szStat, int nValue);
    int (*MissileOwnerWears)(const char* szStat, int nValue);
    /* engine/patches/0293, from a missile.move behaviour: the nearest missile of missiles.txt row szMissile within nRadius
     * sub-tiles of this one, of the same owner, on its side; 1 when there is one, with the point it is headed for */
    int (*MissileFindMissile)(const char* szMissile, int nRadius, int* pnTargetX, int* pnTargetY);
    /* engine/patches/0294, from a skill.cast behaviour, or a missile.move one on the server: charges the caster (the missile's
     * owner) holds and shows as the Assassin's charge-up skills do, counted by the stat that the states.txt row szState names.
     * nAdd is added, at most nMost held, all lasting nFrames from the last one gained; below 0 it spends them; 0 only asks.
     * The count then; -1 when there is no such state, or the unit hasn't the skill szSkill (null: not asked) */
    int (*SkillCharges)(const char* szState, const char* szSkill, int nAdd, int nMost, int nFrames);
    /* engine/patches/0517, from a quest.event behaviour: whether a state of one of Diablo II's own quests is set for the
     * event's player in the game's difficulty. nQuest is the quest's number in his save (27 Hell's Forge), nState 0 to 15
     * (0 the reward taken, 1 the reward waiting, 13 its goal reached: IBLIS_QUESTSTATE_...). */
    int (*QuestStateRead)(int nQuest, int nState);
    /* engine/patches/0600: the skill (skills.txt name) and level the Skill commands use from here to the end of the behaviour that asks;
     * level 0 for the acting unit's own. Returns the level, 0 when there is no such skill or he hasn't it. */
    int (*SkillAs)(const char* szSkill, int nLevel);
    /* engine/patches/0604, from a worn.item or worn.effect behaviour: 1 while the wearer uses the skill szSkill (skills.txt name) */
    int (*WornSkill)(const char* szSkill);
    /* engine/patches/0522, from a quest.event behaviour: in level nLevelId of the event's game, every living monster of monstats Id
     * szMonster gets the state szState (states.txt) for good, or with bSet 0 loses it: the tint of a character made with
     * QuestSpawnMonster, as a fixture's "state" is of one made with the level. Returns how many. */
    int (*QuestMonsterState)(int nLevelId, const char* szMonster, const char* szState, int bSet);
    /* engine/patches/0606, from a worn.effect or worn.item behaviour, for the player: a states.txt state for nFrames (0 ends it) with
     * stats as SkillStates takes them (null for none); the frames it has left; its end put off by nAdd frames, to at most nMost
     * from now, and what it has left then; an overlay.txt picture once on him, or on the other unit */
    int (*WornState)(const char* szState, int nFrames, const char* szStats);
    int (*WornStateLeft)(const char* szState);
    int (*WornStateLonger)(const char* szState, int nAdd, int nMost);
    int (*WornOverlay)(const char* szOverlay, int bTarget);
    /* engine/patches/0523, from a quest.event behaviour. QuestRise: every object of objects.txt Name szObject whose InitFn is
     * 200 rises, for the event's game, as a player comes near it (docs/MODDING.md); asked again for each new game.
     * QuestTreasure: the event's monster (KILL) drops a treasure class (treasureclassex.txt) as well, with no pick of it
     * nothing. QuestPanelTitle: the title of the mod's quest szQuest on the event's player's quest log from now on, for the
     * game. Each returns 1 when done. Since the same patch QuestSpawnMonster also takes a superuniques.txt name, made with
     * its minions, once a game as Diablo II has it. */
    int (*QuestRise)(const char* szObject);
    int (*QuestTreasure)(const char* szTreasureClass);
    int (*QuestPanelTitle)(const char* szQuest, const char* szTitleKey);
    /* engine/patches/0608, from a skill.cast behaviour: the caster's enemies within nRange sub-tiles of him that stand in nParts of the 64
     * parts of a circle, its middle towards nX, nY, with no wall between, are blinded for nFrames as Dim Vision blinds, by its
     * rules (bosses aren't, the difficulty shortens it). Returns how many. */
    int (*SkillBlindFront)(int nX, int nY, int nRange, int nParts, int nFrames);
    /* engine/patches/0610, from a skill.cast behaviour: the unit's state szState ends nFrames sooner, at the soonest next frame (a state
     * that follows it, as SkillStates' second, keeps its own time). Returns the frames left of it, 0 when it hasn't the state. */
    int (*SkillStateSooner)(int nUnitType, unsigned int nUnitId, const char* szState, int nFrames);
    /* engine/patches/0527, from a worn.effect or worn.item behaviour. WornCharm: the other unit, a monster, fights for the wearer for
     * nFrames, as Mind Blast wins one over (by its rules: not a boss, a champion or a unique). WornNear: a states.txt state for nFrames, with
     * stats as SkillStates takes them, on every enemy of the wearer's within nRange sub-tiles. Returns how many. */
    int (*WornCharm)(int nFrames);
    int (*WornNear)(int nRange, const char* szState, int nFrames, const char* szStats);
    /* engine/patches/0612, from a skill.cast behaviour: Diablo II's Taunt on every enemy within nRange sub-tiles of the caster that he sees,
     * by the skill's own row (aurafilter, auratargetstate, aurastat1 to 6). Returns how many are taunted. */
    int (*SkillTauntAround)(int nRange);
    /* engine/patches/0613, from a skill.cast or a missile.hit behaviour. SkillShieldHit: the blow of the shield the caster holds, as Smite's,
     * nPercent more than its own, wherever the unit is: the damage in whole points, 0 without a shield. SkillNextEnemy: the enemy Chain
     * Lightning would go to next from (nX, nY), within nRange sub-tiles, having struck nLastId: 1 and which and where, or 0. */
    int (*SkillShieldHit)(int nUnitType, unsigned int nUnitId, int nPercent);
    int (*SkillNextEnemy)(int nX, int nY, int nRange, unsigned int nLastId, int* pnUnitType, unsigned int* pnUnitId, int* pnX, int* pnY);
    /* engine/patches/0614, from a missile.move behaviour, once (its first frame): the missile is thrown in an arc, drawn higher on its way
     * from where it is to where it is headed, nPixels at the middle. Only a picture's: what it does and strikes stays on the ground. 1 on a client,
     * 0 on the server, which draws nothing. */
    int (*MissileLob)(int nPixels);
    /* engine/patches/0615, from a worn.effect or worn.item behaviour: 1 while he holds in either hand an item of the itemtypes.txt kind
     * szCode names ("staf"), or of one that is of it */
    int (*WornItemType)(const char* szCode);
    /* engine/patches/0618, from a worn.effect, worn.item or skill.cast behaviour, for the wearer or the caster. HeldCharges: the first charged
     * skill with nSpend charges left on the item of the itemtypes.txt kind szType ("staf") he holds in either hand; nSpend of them are taken
     * (0 only asks). Its skills.txt name in lower case, its level, and the charges left; -1 without one. OwnSkillLevel: his level in a skill,
     * what he wears counted, 0 without it. CastAs: another skill cast by him as an item's own is, for nothing, whether he has it or not, at a place
     * in sub-tiles or, with bAtTarget from a worn behaviour, at the other unit: 1 when it was cast, 0 for one no item can cast (ItemEffect). */
    int (*HeldCharges)(const char* szType, int nSpend, char* szSkill, int nSkillSize, int* pnLevel);
    int (*OwnSkillLevel)(const char* szSkill);
    int (*CastAs)(const char* szSkill, int nLevel, int bAtTarget, int nX, int nY);
    /* engine/patches/0620, from a skill.cast behaviour. SkillFront: the caster's enemies in sight within nRange sub-tiles of him and nParts 64ths of a
     * circle about the way to (nX, nY), the nearest first; how many. SkillPalmHit: a blow of his bare hands, whatever he holds, with the damage of his
     * gloves (0288), nPercent more than its own and nToHit percent more to hit: -1 when it misses, else its damage in whole points.
     * WornWears: from a worn.effect or worn.item behaviour, 1 while he wears anywhere an item of the itemtypes.txt kind szCode names ("tors"). */
    int (*SkillFront)(int nX, int nY, int nRange, int nParts, IblisFoundUnit* aUnits, int nMax);
    int (*SkillPalmHit)(int nUnitType, unsigned int nUnitId, int nPercent, int nToHit);
    int (*WornWears)(const char* szCode);
    /* engine/patches/0540, from a quest.event behaviour, for its player. UserTravel: he goes to a level, in his act or another, as by a waypoint; 0 is
     * home, the town of the act he first travelled to a mod's level from. While he is in that level his save keeps that act, so his next game
     * starts there. From an OBJECT event only for an object with no code of its own (OperateFn 0). UserRespec: all his skill and stat points
     * back, as Akara gives them, her quest untouched. Each returns 1 when done. */
    int (*UserTravel)(int nLevelId);
    int (*UserRespec)(void);
    /* engine/patches/0541, from a quest.event behaviour. QuestMonsterKind: of a KILL's monster, Diablo II's own flags (IBLIS_KIND_...).
     * QuestMonstersLeft: how many monsters are left in a level of the event's game, counted as the Den of Evil counts them, -1 while part of
     * it hasn't been seen. UserMessageText: UserMessage with the mod's own words (Windows-1252, at most 255). And in Diablo II's own places
     * QuestMenuShow shows its rows (0 to 7) in the menu of the townsperson the player talks to, after a row of "npcMenus" with "list": true;
     * QuestMenuClose ends that talk. */
    int (*QuestMonsterKind)(void);
    int (*QuestMonstersLeft)(int nLevelId);
    int (*UserMessageText)(const char* szText);
    /* engine/patches/0624, from a worn.effect or worn.item behaviour asked for IBLIS_WORN_SWING: the same swing also strikes the nearest enemy to either
     * side of the way he strikes (between 17 and 90 degrees off it) that a melee blow reaches, never the one he aims at: each rolled to hit for itself,
     * nToHit percent more likely, for nPercent (1 to 100) of what the weapon does. Returns how many it was swung at, 0 to 2. */
    int (*WornSideBlows)(int nPercent, int nToHit);
    /* engine/patches/0628, from a player's skill.cast behaviour: the dead player nearest (nX, nY), within nRange sub-tiles of it, in the caster's level and no
     * enemy of his, who hasn't left for town yet, stands up where he fell, with nLifePercent of his life and nManaPercent of his mana, the things and the
     * experience of the body he left there his again. Never a hardcore one. With none there, the caster's own dead mercenary comes back beside him, for
     * nothing, with nLifePercent of his life. 1 and who and where he is (any pointer may be null), or 0 with no one to raise. */
    int (*SkillRaise)(int nX, int nY, int nRange, int nLifePercent, int nManaPercent, int* pnUnitType, unsigned int* pnUnitId, int* pnX, int* pnY);
    /* engine/patches/0632, from a skill.cast behaviour: those an aura of the caster's would reach within nRange sub-tiles, never the caster himself: by the
     * skill's own aurafilter, or with none as Might's (his party, their mercenaries and pets; no one in town). How many, and who and where they are */
    int (*SkillAllies)(int nRange, IblisFoundUnit* aUnits, int nMax);
} IblisEngine;
#define IBLIS_KIND_CHAMPION 4
#define IBLIS_KIND_UNIQUE 8
#define IBLIS_KIND_MINION 16
#define IBLIS_QUESTSTATE_DONE 0
#define IBLIS_QUESTSTATE_REWARD 1
#define IBLIS_QUESTSTATE_GOAL 13
#define IBLIS_PANEL_NOTYET 0    /* not begun: the picture dark, nothing said */
#define IBLIS_PANEL_ACTIVE 1
#define IBLIS_PANEL_FINISHING 2 /* done just now: the picture burns to stone when the player next looks, then it is DONE */
#define IBLIS_PANEL_DONE 3
#define IBLIS_TRADE_ALWAYS 1       /* TradeAdd: never runs out, as Diablo II's potions */
#define IBLIS_TRADE_GAMBLE 2       /* TradeAdd, TradeOpen: unidentified, at Diablo II's gambling price */
#define IBLIS_TRADE_REPAIR 1       /* TradeOpen: he repairs too */
#define IBLIS_MONSTER_UNIQUE 1     /* SkillUnitMonster (0393): a superunique or a unique */
#define IBLIS_MONSTER_CHAMPION 2
#define IBLIS_MONSTER_MINION 4
#define IBLIS_MONSTER_PLAYERS 8    /* a player's own: his pet or summon */
#define IBLIS_STAT_SET 0
#define IBLIS_STAT_ADD 1
#define IBLIS_STAT_PERCENT 2
#define IBLIS_STAT_COPY 3
/* UserItemInfo's item (0198) */
typedef struct IblisItemAffix
{
    char szName[32];            /* "" when none */
    int abHas[3];               /* the mod is there */
    int anValue[3], anMin[3], anMax[3];
} IblisItemAffix;
typedef struct IblisUserItemInfo
{
    int nSize;                  /* sizeof(IblisUserItemInfo) as the mod has it: set before the call */
    int nItemLevel;
    IblisItemAffix tPrefix, tSuffix;
    char szUnique[32];          /* "" when not a unique */
    int nDurability, nMaxDurability;   /* 0 for an item without */
    int nDefense;
    int nQuantity;
    int nChargedSkill, nChargedLevel, nCharges, nMaxCharges;   /* its first charged skill (skills.txt row), or -1 */
} IblisUserItemInfo;
/* QuestGiveItem's item (0181): a base by code, its level and quality (IBLIS_QUALITY_NORMAL or _MAGIC), and for a magic
 * one its prefix and suffix by name (as IblisMonsterDrop's), each with the value Diablo rolled and the range it rolled
 * in (aPrefixRoll: value, min, max): each of the affix's properties takes its own range's value at that place (the
 * value at min gives the property's min, at max its max), so an affix whose properties are Diablo's numbers gets
 * Diablo's value. A roll whose min and max are both 0 leaves the game's own roll. A charged skill (a Diablo staff's
 * spell) with its charges and most charges; identified or not. */
typedef struct IblisGiveItem
{
    int nSize;                  /* sizeof(IblisGiveItem) as the mod has it */
    const char* szItem;
    int nItemLevel;
    int nQuality;
    const char* szPrefix;       /* or null */
    int aPrefixRoll[3];
    const char* szSuffix;
    int aSuffixRoll[3];
    int bIdentified;
    const char* szChargedSkill; /* or null */
    int nChargedLevel, nCharges, nMaxCharges;
} IblisGiveItem;
#define IBLIS_MENU_CENTRED 1
#define IBLIS_MENU_CHOOSABLE 2
#define IBLIS_MENU_LINE 4      /* a line drawn across the box at the row (AddSLine) */
#define IBLIS_MENU_LOWER 8     /* the row 6 pixels lower (OffsetSTextY(row, 6): a list's "Back"; engine/patches/0180) */
#define IBLIS_MENU_SCROLL_UP -2        /* an IBLIS_QUEST_MENU row: a list that scrolls asks for its item before (0180) */
#define IBLIS_MENU_SCROLL_DOWN -3      /* ... the item after */
#define IBLIS_MENU_SCROLL_PAGE_UP -4   /* ... four before */
#define IBLIS_MENU_SCROLL_PAGE_DOWN -5 /* ... four after */
#define IBLIS_MENU_BLUE 0x10   /* the colour (white when none of these) */
#define IBLIS_MENU_RED 0x20
#define IBLIS_MENU_GOLD 0x30

typedef int (*IblisModInitFn)(const IblisEngine* pEngine);

/* A mod's converter (manifest "convert"; docs/MODDING.md, "Converted files"): files the mod doesn't carry, made on
 * the player's machine from his own files of another game, once, into a cache the engine then serves them from as if
 * the mod held them. A library of its own (manifest "convert": "library"), loaded only to convert, whose one export
 *     IBLIS_MOD_EXPORT int IblisModConvert(const IblisConvertHost* pHost);
 * makes them and returns 1, or 0 when it can't (it has said why with Log). The engine calls it at start, before the
 * game reads any file, while it shows a progress window; the library may run its own threads, and every one of the
 * host's functions may be called from any of them. A conversion stopped part way carries on the next time: a file is
 * written whole or not at all, so the library skips what HasOutput says is there. */
typedef struct IblisConvertHost
{
    int nSize;                          /* sizeof(IblisConvertHost) as the engine has it */
    int nSources;                       /* the manifest's "sources", in its order */
    const char* const* aszSourceNames;  /* each source's "file", as the manifest names it */
    const char* const* aszSourcePaths;  /* where the engine found it, or NULL (an "optional" one it didn't find) */
    /* a file of the mod itself (its folder or .zip), kept by the engine until the conversion ends, or NULL */
    const void* (*ReadModFile)(const char* szPath, unsigned int* pnSize);
    /* 1 when the cache holds the file already */
    int (*HasOutput)(const char* szPath);
    /* the file into the cache (its path as the game asks for it, as data\global\...): 1 written */
    int (*WriteOutput)(const char* szPath, const void* pData, unsigned int nSize);
    /* how far it has come, for the progress window: nDone of nTotal, and what it is on now */
    void (*Progress)(unsigned int nDone, unsigned int nTotal, const char* szWhat);
    /* 1 when the player has closed the window: return 0 soon (what is written stays for next time) */
    int (*Stopped)(void);
    /* a line for the conversion's log (beside the cache, and ModLog.txt with -modlog) */
    void (*Log)(const char* szLine);
} IblisConvertHost;
typedef int (*IblisModConvertFn)(const IblisConvertHost* pHost);

#ifdef __cplusplus
}
#endif

#endif
