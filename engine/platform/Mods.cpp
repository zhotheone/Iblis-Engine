// Iblis Engine: mod folders and packed mods over the game's MPQs (engine milestone E1, docs/MODDING.md).
//
// -profile NAME (on the command line or in IblisEngine.ini) loads Profiles/NAME.txt, next to the exe: the ids of the
// mods to load, one per line. A mod's manifest.json (E2) gives its version and rules; the load order keeps every rule
// and otherwise the profile's order. A mod is Mods/<id>/ (a folder laid out as in the MPQs), Mods/<id>.mpq
// or Mods/<id>.zip (the same layout, packed). Every file the game opens through Storm is looked up in the mods first,
// the last mod first, then in the MPQs as 1.14d does. -modlog also writes ModLog.txt next to the exe: each file
// served from a mod, once, with where it came from, and each patched table merged into ModMerged\<table>.txt. -modreport writes ModReport.txt: the load order and every file in
// more than one mod. Without -profile nothing here runs.
//
// Modern code with its own compiler options; the game's 2005 options and the link lists don't apply to it.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "WideText.h"
#include "ItemFilter.h"
#ifdef __linux__
#include <dlfcn.h>   // a mod's native library
#endif

#include <cstdint>
#include <charconv>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <ctime>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <map>
#include <set>
#include <mutex>
#include <memory>
#include <array>
#include <string>
#include <vector>
#include <tuple>
#include <chrono>
#include <atomic>
#include <thread>

extern "C" const char* IBLIS_CommandLine();   // Settings.cpp

// Storm (Source/Storm/SOURCE/SFILE.CPP): an .mpq mod is one more archive, asked by its handle.
int __stdcall SFileOpenArchive(const char* szMpqName, int nPriority, unsigned int dwFlags, void** phMpq);
int __stdcall SFileFileExistsEx(void* hArchive, const char* szFileName, int nFlags);
int __stdcall SFileOpenFileEx(void* hMpq, const char* szFileName, unsigned int dwFlags, void** phFile);
int __stdcall SFileGetFileSize(void* hFile, unsigned int* pdwFileSizeHigh);
int __stdcall SFileReadFile(void* hFile, void* pBuffer, int nToRead, int* pnRead, void* pOverlapped);
int __stdcall SFileCloseFile(void* hFile);

// Storm's zlib (Source/Storm/zlib), for a .zip mod's deflated files; its stream record, as Storm's zlib.h has it.
namespace stormzlib
{
typedef void* (__fastcall* alloc_func)(void* opaque, unsigned int items, unsigned int size);
typedef void (__fastcall* free_func)(void* opaque, void* address);
// Storm's zlib's (Source/Storm/zlib/zlib.h): its uLong fields are D2_ULONG, 32 bits on every platform (the Linux build
// makes it unsigned int), so std::uint32_t here, where unsigned long was 64 bits on Linux and inflateInit2_ refused the
// stream's size: no zipped mod could load there
struct z_stream
{
    unsigned char* next_in;
    unsigned int avail_in;
    std::uint32_t total_in;
    unsigned char* next_out;
    unsigned int avail_out;
    std::uint32_t total_out;
    char* msg;
    void* state;
    alloc_func zalloc;
    free_func zfree;
    void* opaque;
    int data_type;
    std::uint32_t adler;
    std::uint32_t reserved;
};
}
extern "C" int __fastcall inflateInit2_(stormzlib::z_stream* strm, int windowBits, const char* version, int stream_size);
extern "C" int __fastcall inflate(stormzlib::z_stream* strm, int flush);
extern "C" int __fastcall inflateEnd(stormzlib::z_stream* strm);

namespace
{
std::string Lower(std::string s)
{
    for (char& c : s)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        else if (c == '/')
            c = '\\';
    }
    return s;
}

// A .zip mod: its central directory, read once; each file it serves is unpacked once into the cache folder.
struct ZipEntry
{
    std::uint32_t nLocalOffset = 0;
    std::uint32_t nPacked = 0;
    std::uint32_t nSize = 0;
    std::uint32_t nCrc = 0;      // the file's CRC-32, as the central directory gives it (the content lock reads it)
    std::uint16_t nMethod = 0;   // 0 stored, 8 deflated
};

struct Requirement
{
    std::string sId;
    std::string sRange;   // a version range, or "" for any
};

// A player class a mod adds (manifest.json "classes"): docs/MODDING.md, "Classes".
struct ModClass
{
    std::string sName, sDescription;
    std::map<std::string, std::string> aArt;   // "art": what -> file, for the art the class brings
    std::string aSkillTabs[3];                 // "skillTabs": the string keys naming skill pages 1 to 3
    std::string sSoundPrefix;                  // "soundPrefix": its sounds' names in place of its base's (warlock_hit_1 for necromancer_hit_1)
    int aSkillTreeClose[3] = {0, 0, 0};       // "skillTreeClose": the close button's column on skill pages 1 to 3 (1.14d's x from the
                                               // panel's right edge: -305, -220, -149), 0 for its base's
    int nBase = 0;   // the stock class (0 to 6) whose art, sounds and UI layout it uses where it has none of its own
    bool bFigure = false;
    bool bNoSkillPoints = false;
    int nBelt = -1;                // "belt": the belts.txt row (0 to 6) used while no belt is worn, -1 Diablo II's (0082)
    bool bTownWalk = false;        // "townWalk": true: in a town it walks, never runs (Diablo has no run) (0308)
    int nTownWalkStep = 0;         // "townWalkStep", "townRunStep": ms a step of 2 x 2 sub-tiles takes walking and
    int nTownRunStep = 0;          // running in a town whose place sets none (Diablo II's towns); 0 for Diablo II's (0439)
    int aMirrorModes[2] = {0, 0};  // "mirrorModes": the player modes drawing D2R's two Mirrored Blades swings, 0 none (0278)
    struct HexOutline { std::string sState; std::vector<unsigned char> aTo; };
    std::vector<unsigned char> aHexOutlineFrom;   // "hexOutline" "indices": the weapon art's outline colours (0280)
    std::vector<HexOutline> aHexOutline;          // per state, the colours they become while the unit has it (0280)
    bool bChargesOwnLevel = false;   // "chargesAtOwnLevel": true: its charged skills cast at its own level in them (Diablo's staves) (0325)
    int nMale = -1;                // "male": true or false, for its titles and the lines about a player; -1 as its base (0289)
    bool bNoArrows = false;        // "bowsNeedNoArrows": true: its bows shoot with no arrows, none spent (Diablo's bows) (0324)
    int nSpellManaPercent = 100;   // "spellManaPercent": the part of a skill's mana cost it pays, before the row's minmana (0312)
    int nManaAdd = 0;              // "manaAdd": mana a new character has on top of its Energy, in 256ths (0091)
    bool bDiabloExperience = false;          // "experienceRule": "diablo": a kill's experience by Diablo's rule (0093)
    std::vector<unsigned int> aExperience;   // "experience": the experience each level starts at, from level 1; its length the top level (0092)
    bool bDiabloSheet = false;     // "characterPanel": "diablo": Diablo's character sheet in place of the panel (0068)
    bool bDiabloHud = false;       // "ui": "diablo": its mod's "uiArt" HUD (control panel, character sheet, inventory)
                                   // wherever it is; without it a class sees Diablo II's HUD everywhere (0374)
    bool bDiabloPicker = false;    // "skillPicker": "diablo": Diablo's spell list for the right hand (0349)
    std::string sOwnSkill;         // "ownSkill": the skills.txt name of the class's own skill, first in its spellbook (0067)
    bool bSpellbook = false;       // "skillPanel": "spellbook": the skill panel shows the classless skills the player has   // "skillPoints": false: no skill points from levels or quests (skills learned another way)
    bool bWholeSprite = false;   // "sprite": "whole": drawn from whole-body sprites (docs/MODDING.md, "Whole-sprite classes")   // "figure": stands on the create screen; without it the class is in its "Classes" list
    // "art" "components": its component roles (docs/MODDING.md, "Component roles"), read on first use (ClassArt)
    struct Anim
    {
        std::string sMode;                   // "mode" rows: another mode whose art and timing this one uses
        signed char aRole[16];               // per component: -1 not listed, else a ComponentRole
        std::string aLooks[16][6];           // body: its tokens for light, medium and heavy armour, then with a helmet (0151)
    };
    mutable std::map<std::string, Anim> aAnims;   // mode + weapon class, upper case ("A11HS")
    mutable bool bArtLoaded = false;
    // "equip": the weapon looks (item gfx codes) it may wield in each weapon class, and its shield looks (0146)
    bool bEquipLock = false;
    std::map<std::string, std::set<std::string>> aEquip;   // weapon class ("1hs") -> looks; "shield" -> shield looks
    bool bDualWield = false;     // "dualWield": true: a weapon in each hand, as the Barbarian (0146)
    bool bFixedHands = false;    // "fixedHands": true: weapons only in the weapon hand, shields only in the off hand (0370)
    std::vector<std::pair<std::string, std::string>> aWeaponSets;   // "weaponSets": item type -> the weapon class its art
                                                                    // holds that type in (0430)
    std::string sThrowOffhand;   // "throwOffhand": the item type the off hand takes beside a throwing item (0172)
};

// A level a mod adds outside the act chains (manifest.json "places"): docs/MODDING.md, "Places".
struct ModPlace
{
    std::string sLevel;        // its levels.txt Name
    std::string sFrom;         // the levels.txt Name of the level its way in stands in
    bool bFromShut = false;    // "fromOpen": false: the way in stays shut until a quest opens it (WayInSet; 0118)
    bool bTown = false;        // "town": safe as a town is (no fighting), townsfolk
    std::string sD1Map, sD1Floors, sD1Pillars;   // "d1": drawn by the Diablo I tile layer (docs/MODDING.md)
    std::vector<std::string> aD1Palettes;        // its .d1pal files: Diablo I's colours, and Diablo II's nearest; one is
                                                 // picked for each game, as Diablo I picks one of four a level
    std::vector<std::pair<int, int>> aD1Cycle;   // the palette ranges turned one step each Diablo I tick
    std::string sOnEnter;                        // "onEnter": the place.enter behaviour called when a player comes in
    std::string sD1Generate, sD1Param;           // "d1" "generate": its level.generate behaviour, and "param" for it
    std::string sD1Arches;                       // "d1" "arches": its cel file, and where each of its pieces stands: a
    std::vector<short> aD1ArchRules;             // pillar, the arch's square from that pillar's (x, y), the frame (0424)
    int nD1Light = 0;                            // "d1" "light": 0 even, 1 "diablo", 2 "hell" (0427)
    std::string sD1Automap;                      // "d1" "automap": its automap.draw behaviour, its own map (0309)
    struct Exit
    {
        std::string sTo;           // the place it leads to (a levels.txt Name)
        int nX = -1, nY = -1;      // "at": its square, for a place drawn from a map (a generator places its own)
        // its name under the cursor, as Diablo's trigs.cpp gives a stair's (0144): "label", a string-table key whose
        // %i is "labelValue"; "pieces", the pillars that show it (none: its own square), the square under the cursor
        // or up to "reach" squares east of it (Diablo's caves and nest stairs down look two further), and only "near"
        // it when that is set: fewer squares from the exit's than that, across and down (Diablo's dx < 4 && dy < 4)
        std::string sLabel;
        int nLabelValue = 0;
        std::vector<int> aPieces;
        int nReach = 0, nNear = 0;
        bool bPortal = false;      // "as": "portal": a red portal even in a place whose exits are stairs (0158)
    };
    std::vector<Exit> aExits;                    // "exits": the ways to other places, each a linked pair
    // "squareSets": named sets of squares a quest swaps in for the game (0148), as Diablo's TownOpenHive puts other
    // pieces on the town's squares: each square's x, y, pillar (-1 none) and SOL; later sets win where they meet
    struct SquareSet
    {
        std::string sName;
        std::vector<std::array<int, 4>> aSquares;
    };
    std::vector<SquareSet> aSquareSets;
    std::string sPopulate;                       // "populate": its level.populate behaviour
    std::string sDrop;                           // "drop": the monster.drop behaviour its monsters drop by (0089)
    bool bDiabloUi = false;                      // "ui": "diablo": its mod's "uiArt" screens for every class (0075)
    bool bExitsAsStairs = false;                 // "exitsAs": "stairs": its Diablo I exits are walked onto, not drawn (0134)
    bool bDarkLava = false;                      // "lavaGlow": false: its lava takes the level's light (0508)
    int nPlayerLight = 0;                        // "playerLight": the player's light radius there, in squares (0336)
    bool bUnlitMissiles = false;                 // "unlitMissiles": missiles there drawn unlit, as Diablo's (0352)
    bool bLightThroughWalls = false;             // "lightThroughWalls": light there by distance alone, as Diablo's (0353)
    bool bBrightestLight = false;                // "brightestLight": where lights overlap the brightest counts, as Diablo's (0368)
    bool bNoResistPenalty = false;               // "resistPenalty": false: no Nightmare or Hell resistance penalty there (0096)
    bool bWalkOnly = false;                      // "walkOnly": true: every player walks there, never runs (0315)
    bool bEightWays = false;                     // "eightWays": true: players move in Diablo's eight directions (0363)
    int nWalkStep = 0;                           // "walkStep": ms a player takes for one step of 2 x 2 sub-tiles, in
                                                 // any of the eight directions (Diablo's 400); 0 for Diablo II's speeds (0366)
    int nRunStep = 0;                            // "runStep": the same for a run, where one is allowed (Hellfire's town jog, 200) (0371)
    int nWorldZoom = 100;                        // "worldZoom": the world drawn this much larger, in hundredths, the HUD
                                                 // as it is (under -sdl's classic zoom or HUD layer) (0419)
    std::string sTownPortal;                     // "townPortal": the place (levels.txt Name) its town portals lead to and
                                                 // its dead come back in, not its act's town (0369)
    int nTownPortalX = -1, nTownPortalY = -1;    // "townPortalAt": in a town place, the square portals to it stand on (0369)
    std::string sWayInShut;                      // "wayInShut": the objects.txt row that stands where its way in will, while a
                                                 // quest keeps it shut but showing (WayInSet 2; 0515)
    std::string sWayInArt;                       // "wayInArt": the objects.txt row its way in is drawn as, in "from" only (0433)
    int nWayInNear = 0;                          // "wayInPieceNear": the one nearest this piece (0513)
    std::vector<std::string> aWayInPieceNames;   // those given by their Name (0518), put in aWayInPieces when first asked for
    std::vector<int> aWayInPieces;               // "wayInPieces": its way in stands in one of these map pieces of "from" (0509),
    int nWayInX = -1, nWayInY = -1;              // "wayInPieceAt": near that spot of it, in sub-tiles
    std::vector<std::pair<int, int>> aWayInAt;   // "wayInAt": its way in's spot in "from", per map "from" may pick, in
                                                 // sub-tiles from that level's corner (0434)
    std::string sHitRule;                        // "hitRule": its combat.hit behaviour, the chance an attack lands there (0316)
    std::string sSoundEnviron;                   // "soundEnviron": its soundenviron.txt row by Handle (0310): music, ambience
};

// "questLog": a quest of the mod's in Diablo II's own quest log, or where one of the shipped ones stands (0511)
struct ModPanelQuest
{
    std::string sId, sIcon, sTitle;     // the mod's: its name to QuestPanelSet, its picture in data\\global\\ui\\menu, a string key
    std::string sShipped;               // or "quest": a shipped one, by its picture (a4q3)
    int nAct = 1, nSlot = 1;            // the page, and the place on it (1 to 6)
};

// "insets": one of Diablo II's own levels set inside another (docs/MODDING.md, "Insets"; engine/patches/0512). What the game's
// side reads is IblisInset, below
struct ModInset
{
    std::string sLevel, sIn;
    int nX = 0, nY = 0, nWide = 0, nHigh = 0;      // in cells of 8 x 8 tiles
    std::vector<unsigned char> aCells;
    std::vector<int> aPieces, aPlaza, aEarth, aWalls, aFloors;
    int nGateX = 0, nGateY = 0, nRuins = 1;
    bool bNoLava = false;
    int aKeep[3] = { -9999, 0, 0 };
    int nOuterSets = 0, nInnerSets = 0;
};
// "mazePieces": map pieces a mod adds to a maze (0514): "piece" by its lvlprest.txt Name or Def
struct ModMazePiece
{
    std::string sLevel, sPiece;
    std::vector<std::string> aThen;     // "then": more pieces past it, each on the same side of the one before (0516)
    int nSide = 0;
    bool bFar = false;
    bool bWayIn = false;                // "wayIn": as far from the way out as there is room (0524)
    int nFill = 0;
};
// "mazeRooms": the rooms a mod's maze is made of (0518): the lvlprest.txt Name of the room open on sides s (W, E, EW, S ...
// NSEW, as the River of Flame's are named) is sRooms + s
struct ModMazeRooms
{
    std::string sLevel, sRooms;
    int nFill = 0;      // "fill": the Def of the blank piece laid round them
};
// "npcMenus": rows of a mod's in a townsperson's menu (docs/MODDING.md, "A townsperson's menu"; 0540)
struct ModNpcMenuRow
{
    std::string aStrings[4];   // its text, a question to ask first ("" for none), its yes and its no
    bool bList = false;        // "list": the talk goes on, as the mod answers with a list (0541)
    int nPerLevelSquared = 0;  // the price its text shows, for each of the player's levels squared
};
struct ModNpcMenu
{
    std::string sNpc;
    std::vector<ModNpcMenuRow> aRows;
};
// "rechargers": a shipped trader who also fills an item's charges, for a price of the mod's (docs/MODDING.md, "Rechargers";
// engine/patches/0539). Percents by quality, magic (4) to tempered (9); a runeword's own.
struct ModRecharger
{
    std::string sNpc;                             // "npc": a monstats.txt Id
    double fSkill = 0, fItem = 0;                 // "perSkillLevelSquared", "perItemLevel": gold a charge
    int aPercent[10] = { 100, 100, 100, 100, 100, 100, 100, 100, 100, 100 };
    int nRuneword = 100;
    std::string aStrings[4];                      // "strings": the button, all worn, an item's price, the question
};
// "fixtures": an object, a townsperson or guards a mod puts in one of Diablo II's own levels (docs/MODDING.md, "Fixtures";
// engine/patches/0500), once a game, as the room it stands in fills
struct ModFixture
{
    std::string sId;                    // its name in the log and for its "ask"
    std::string sLevel;                 // levels.txt Name
    std::vector<int> aPieces;           // "pieces": lvlprest.txt Defs; it stands in the middle of one of the level's pieces
    std::vector<std::string> aPieceNames;   // those given by their Name (0516), put in aPieces when the fixture is first asked for
    int nNth = 0;                       // "nth": which of them, in the level's own order (0 the first; past the last wraps)
    int nX = -1, nY = -1;               // "at": a spot, in sub-tiles from the piece's corner, or without pieces the level's
    std::string sObject, sMonster;      // objects.txt Name; monstats.txt Id (a townsperson)
    std::string sGuard, sGuardSuper;    // "guards": { "monster": Id or "superUnique": superuniques.txt Superunique,
    int nGuards = 0, nPacks = 1;        //             "count": in a pack, "packs": packs }
    std::string sState;                 // "state": a states.txt state its monster has (0509)
    bool bFarthest = false;             // "farthest": the piece farthest from the level's middle (0509)
    int nNear = 0;                                 // "near": the piece nearest one of this Def (0513)
    bool bExact = false;                // "exact": its object goes on the spot itself (0523)
    std::vector<int> aAt;               // "at" as a list of spots, x and y each, one per map its level may pick (0540)
    std::string sAsk;                   // "ask": a level.fixture behaviour that says how many packs, or leaves it out
};

// "forms": a shape-shift skill whose form follows the weapons in hand (D2Game SKILLS/SkillDruid.cpp, engine/patches/0162)
struct ModFormRule
{
    std::string sState;                 // states.txt name
    std::vector<std::string> aItemTypes;   // itemtypes.txt codes, any in either hand
    bool bTwoHanded = false;            // a two-handed weapon in either hand
    std::string sMissile;               // missiles.txt name thrown in this state in place of the weapon's (0166)
};

struct ModForm
{
    std::string sSkill;                 // skills.txt name
    std::vector<ModFormRule> aRules;    // in order; the first the hands match is the form
};

// "pulls": a skill whose missiles drag the monster they hit to the thrower (D2Game SKILLS/SkillDruid.cpp, 0168)
struct ModPull
{
    std::string sSkill;                 // skills.txt name
    int nBossStun = 0;                  // frames a boss is stunned instead of pulled
};

// D2R's loot filter categories, a manifest's "lootFilter" (engine/patches/0214): each category's name, whether it is
// equipment, its parent's row and whether its items' quality may be tested; an item type's code or an item's code ->
// its category's row.
struct LootCategory { std::string sName; bool bEquipment; int nParent; bool bQualityFilter; };

struct LootData
{
    std::vector<LootCategory> aCategories;
    std::map<std::string, int> aTypes, aItems;
    std::vector<std::string> aPresets;   // "presets": profiles in D2R's code the mod ships, as JSON text (0248)
};

struct Mod
{
    enum Kind { Folder, Mpq, Zip } eKind = Folder;
    std::string sId;
    std::string sPath;    // the folder (with a trailing backslash) or the packed file
    void* hArchive = nullptr;              // .mpq, opened on first use
    bool bOpened = false;
    std::map<std::string, ZipEntry> aZip;  // .zip: lower-case name with backslashes -> entry
    std::string sCache;                    // .zip: where its files are unpacked, with a trailing backslash
    std::vector<std::string> aContentFiles;   // ModFiles: listed once, on first use
    bool bContentListed = false;
    // A folder mod's files, read once (FolderHasFile): their lower-case names, each ended by a zero, in one buffer,
    // and the names' offsets in name order. 0 not read yet, 1 complete, 2 cut short (then the disk is asked).
    std::string sDiskNames;
    std::vector<unsigned int> aDiskNames;
    int nDiskListed = 0;
    // manifest.json (E2); a mod without one is a classic mod: no rules, and its files replace the game's whole.
    bool bManifest = false;
    std::string sName, sVersion, sKind;
    std::string sAuthor, sDescription, sIcon;   // "author", "description", "icon": for the Mods screen (0120)
    std::vector<Requirement> aRequires;
    std::vector<std::string> aOptional, aLoadAfter, aLoadBefore, aIncompatible;
    std::vector<ModClass> aClasses;
    std::vector<ModPlace> aPlaces;
    std::vector<ModFixture> aFixtures;                    // "fixtures" (0500)
    std::vector<ModMazePiece> aMazePieces;                // "mazePieces" (0514)
    std::vector<ModMazeRooms> aMazeRooms;                 // "mazeRooms" (0518)
    std::vector<ModInset> aInsets;                        // "insets" (0512)
    std::vector<ModPanelQuest> aPanelQuests;              // "questLog" (0511)
    std::string sEffectStat, sEffectStrings;              // "itemEffects" (0506): the stat, its strings' first letters
    bool bEffectOnce = false;                             // "itemEffects" "once": one such item worn at a time
    int nTemperedColor = 0;                               // "itemEffects" "color": a tempered item's name
    std::vector<ModRecharger> aRechargers;                // "rechargers" (0539)
    std::vector<ModNpcMenu> aNpcMenus;                    // "npcMenus" (0540)
    std::map<std::string, std::string> aFileAliases;      // "fileAliases": a game path, lower case -> the file read for it (0501)
    std::string sNativeLibrary;   // "native": its library, inside the mod (docs/MODDING.md, "Native mods")
    int nNativeInterface = 0;
    // "convert" (docs/MODDING.md, "Converted files"; engine/include/IblisModApi.h, IblisConvertHost): its converter
    // library, the version that names its cache, the files it reads and where to look for them
    std::string sConvertLibrary, sConvertVersion;
    struct ConvertSource { std::string sFile; bool bOptional = false; };
    std::vector<ConvertSource> aConvertSources;
    struct ConvertSearch { std::string sRegistry, sValue, sFolder; };   // a folder of the game's, or a registry value's
    std::vector<ConvertSearch> aConvertSearch;
    std::shared_ptr<Mod> pConverted;   // its cache once made, served after the mod's own files (a folder mod)
    // "settings" (docs/MODDING.md, "Settings"; 0435): switches the player turns on and off on the Mods screen, kept in
    // IblisEngine.ini as -modsetting MOD:ID=on|off, read by the mod's native code (IblisEngine ModSetting)
    struct Setting { std::string sId, sName, sAbout, sNeeds; bool bDefault = true; };
    std::vector<Setting> aSettings;
    std::map<std::string, std::string> aUiArt;   // "uiArt": what -> file, the screens of its "ui": "diablo" places (0075)
    std::vector<std::string> aEvents;   // "events": the D2R events it turns on, as "pandemonium" (IBLIS_ModEvent)
    std::vector<std::string> aLitMissiles;   // "litMissiles": missiles.txt rows still lit in an "unlitMissiles" place (0352)
    bool bReadScrolls = false;                // "readScrolls": its scrolls read as Diablo reads them (0440)
    std::vector<std::string> aScrollsTargeted;   // "readScrolls" "targeted": scroll skills that wait for a click (0440)
    std::string sTownPortalArt;              // "townPortalArt": the objects.txt row its SkillTownPortal's portals are drawn as (0433)
    std::vector<std::string> aIdentifiedTypes;   // "identifiedTypes": itemtypes.txt codes always made identified (0356)
    std::vector<std::string> aItemCounts;   // "itemCounts": item codes whose quantity is drawn on their picture (0661)
    struct ItemHotkey { int nKeys, nAction; };
    std::vector<ItemHotkey> aItemHotkeys;   // "itemHotkeys": clicks with Shift or Ctrl on an item (IBLIS_ModItemHotkey, 0661)
    int nSharedStashPages = 0;          // "sharedStashPages": D2R's shared stash and its page count (IBLIS_ModSharedStashPages)
    struct AdvStashSlot { char szCode[5]; int nTab, nX, nY, nWidth, nHeight; };
    std::vector<AdvStashSlot> aAdvStash;   // "advancedStash": D2R's gem, material and rune tabs (IBLIS_ModAdvStash...)
    int nAdvStashLimit = 99, nAdvCubeX = -1, nAdvCubeY = -1;
    std::vector<std::string> aAdvStashTabs = { "Gems", "Materials", "Runes" };   // the framed stash's (0661)
    struct Map { char szCode[5]; std::vector<std::string> aLevels; std::vector<std::string> aBosses; int nNoImmune; };
    std::vector<Map> aMaps;             // "maps" "list": items that open a level of their own (IBLIS_ModMap..., 0654)
    std::string sMapTreasure;           // its "treasureClass", with "chance" in ten thousandths: a monster's, a champion's,
    int aMapChance[4] = {};             // a unique's or minion's, a superunique's
    int nMapAtlas = 0;                  // its "atlasBonus": percent for each map whose boss the character has killed
    std::string sMapZoneTreasure;       // its "zone": what a terrorized zone's monsters drop from besides (0675)
    int aMapZoneChance[4] = {};
    bool bMapStashTab = true;           // its "stashTab": the Maps tab of the shared stash (0675)
    bool bMapPlainBosses = false;       // its "bossMods" is false: its bosses get none of Hell's random unique mods (0675)
    int nBaalWaveDelay = 100;           // "baalWaveDelay": the percent of 1.14d's pauses between Baal's waves (0675)
    bool bManaBurnFix = false;           // "manaBurnFix": Mana Burn drains what it should in a melee hit (IBLIS_ModManaBurnFix, 0681)
    bool bCombatRebalance = false;       // "combatRebalance": melee weapons splash and reach farther, arrows leech half, running guards as walking (IBLIS_ModCombatRebalance, 0678)
    bool bCowPortalAfterKing = false;   // "cowPortalAfterKing": the cow portal opens for a character that killed the Cow King (0675)
    bool bBulkPoints = false;           // "bulkPoints": Ctrl 5, Shift 20, both all the points at a click (0675)
    std::string sMapEndless, sMapEndlessTreasure;   // its "endless": the "item" that goes on a depth at each boss, its boss's
    int aMapPerDepth[4] = {};           // "treasureClass" from depth 1, and what a depth adds: "life", "damage", "resist", "drop"
    bool bShowLevelInfo = false;
    bool bAdvancedStats = false;        // "advancedStats": the stats panel beside the character sheet (IBLIS_ModAdvancedStats, 0661)
    bool bAffixRanges = false;          // "affixRanges": what an affix can roll, in item popups (IBLIS_ModAffixRanges, 0661)
    bool bStatistics = false;           // "statistics": playtime, runs and kills by character (IBLIS_ModStatistics, 0661)
    std::string sItemFilter;            // "itemFilter": the mod's item filter, a file of its own (IBLIS_ItemFilterHas, 0672)
    bool bRememberToggles = false;      // "rememberToggles": the automap and Show Items start as they were left (IBLIS_RememberToggles, 0677)
    bool bLastDifficulty = false;       // "lastDifficulty": a character starts in the difficulty it last played (IBLIS_LastDifficulty, 0673)
    bool bHudInfo = false;              // "hudInfo": life, mana and experience text and belt squares on the control panel (0669)
    bool bMonsterCounter = false;       // "monsterCounter": top-right location monster counter default when mod is active
    bool bQuickCast = false;            // "quickCast": D2R Quick Cast default when mod is active
    bool bAutoGold = false;             // "autoGold": D2R auto gold pickup default when mod is active
    bool bShowItemsToggle = false;      // "showItemsToggle": D2R toggle Show Items default when mod is active
    bool bAutosave = false;             // "autosave": 1-minute single-player autosave default when mod is active
    bool bCharmInventory = false;       // "charmInventory": charms in a tab of their own (IBLIS_ModCharmInventory, 0648)
    bool bStashPageTabs = false;        // "stashPageTabs": the framed stash, a tab for each page (IBLIS_ModStashPageTabs, 0661)
    std::vector<std::pair<std::string, std::vector<std::string>>> aCompendiumTypes;   // "stashCompendium" "types": a name, its itemtypes.txt codes (0661)
    bool bMercenaryGear = false;        // "mercenaryGear": gloves, boots and a belt for mercenaries (IBLIS_ModMercenaryGear, 0653)
    bool bDamageNumbers = false;        // "damageNumbers": damage shown over monsters (IBLIS_DamageNumbersEnabled, 0655)
    bool bOfflineContent = false;       // "offlineContent": offline ladder/ubers/dclone default when mod is active
    bool bReliableTeleport = false;     // "reliableTeleport": a Teleport that would fail lands as near as it can (0684)
    bool bShowItemTier = false;         // "showItemTier": whether its base is normal, exceptional or elite (0683)
    bool bShowItemLevel = false;        // "showItemLevel": an item's level in its tooltip (IBLIS_ModShowItemLevel)
    bool bShowMaxSockets = false;       // "showMaxSockets": an unsocketed item's most sockets in its tooltip
    std::shared_ptr<LootData> pLootFilter;   // "lootFilter": D2R's loot filter categories (IBLIS_LootFilterShows)
    bool bTerrorZones = false;          // "terrorZones": Terror Zones on without -terrorzones (D2R's offline Terror Zones)
    bool bHolyGrail = false;
    bool bChronicle = false;            // "chronicle": D2R's Chronicle (IBLIS_ModChronicle, engine/patches/0215)
    std::set<std::string> aChronicleExcluded[2];   // its "exclude": the set items [0] and uniques [1] it leaves out
    std::map<std::string, std::string> aChronicleCategoryNames;   // its "categoryNames": item category -> its name (0216)
    std::vector<std::pair<std::string, std::string>> aChronicleRunewordCategories;   // "runewordCategories": code, name
    std::map<std::string, std::vector<int>> aChronicleRunewords;   // "runewords": runeword -> its categories' rows
    bool bRotw = false;                 // "d2rMode": "rotw": the game plays as D2R's Reign of the Warlock mode (IBLIS_ModRotw)
    std::vector<ModForm> aForms;        // "forms": weapon-picked shape-shift forms (IBLIS_ModForm...)
    std::vector<ModPull> aPulls;        // "pulls": skills whose missiles pull (IBLIS_ModPull...)
    std::vector<std::pair<std::string, std::vector<std::string>>> aCinematics;   // "cinematics": name -> movies (0169)
    std::vector<std::string> aCinematicTitles;   // each cinematic's "title" (a string key), "" for none: on the menu's tab (0171)
    std::vector<std::string> aWaypoints;         // "waypoints": the levels, in order, on their act's page of the waypoint panel (0524)
    int nWaypointAct = 0;
    std::string sDiabloIn;                       // "diabloIn": the level (levels.txt Name) Diablo waits in, not the Chaos Sanctuary (0520)
    std::string sDiabloStone;                    // "diabloStone": the soulstone he drops, by its item code (0521)
    std::string sCinematicsTab;                  // "cinematicsTab": the main menu's cinematics tab of its own, a string key (0171)
};

struct ModState
{
    bool bActive = false;
    std::string sProfile;
    std::string sBase;   // the exe's folder, with a trailing backslash
    std::vector<std::unique_ptr<Mod>> aMods;   // in load order
    std::vector<std::string> aListed;          // the profile's ids as its file listed them at start (the Mods screen's Apply)
    bool bLog = false;   // -modlog
};

bool HasFlag(const char* szFlag)
{
    const size_t nLength = std::strlen(szFlag);
    for (const char* p = IBLIS_CommandLine(); p && *p; ++p)
    {
        if ((p[0] == '-' || p[0] == '/') && _strnicmp(p + 1, szFlag, nLength) == 0 && (!p[1 + nLength] || p[1 + nLength] == ' ' || p[1 + nLength] == '\t'))
            return true;
    }
    return false;
}

// The number after -NAME on the line (the command line's, then the settings file's), or nDefault.
int SwitchValue(const char* szName, int nDefault)
{
    const size_t nLength = std::strlen(szName);
    for (const char* p = IBLIS_CommandLine(); p && *p; ++p)
    {
        if ((p[0] == '-' || p[0] == '/') && _strnicmp(p + 1, szName, nLength) == 0 && (p[1 + nLength] == ' ' || p[1 + nLength] == '\t'))
        {
            const char* q = p + 1 + nLength;
            while (*q == ' ' || *q == '\t')
                ++q;
            if ((*q >= '0' && *q <= '9') || *q == '-')
                return std::atoi(q);
        }
    }
    return nDefault;
}

extern "C" int IBLIS_StartupMonitor()
{
    return SwitchValue("monitor", 0);
}

extern "C" const char* IBLIS_PortableFolder();   // Portable.cpp

std::string ExeFolder()
{
    char szPath[MAX_PATH];
    const DWORD nLength = GetModuleFileNameA(nullptr, szPath, MAX_PATH);
    if (!nLength || nLength >= MAX_PATH)
        return std::string();
    std::string sPath(szPath, nLength);
    const size_t nSlash = sPath.find_last_of("\\/");
    return nSlash == std::string::npos ? std::string() : sPath.substr(0, nSlash + 1);
}

// A profile name or a mod id: letters, digits, '-', '_' and '.', not starting with '.'.
bool ValidName(const std::string& sName)
{
    if (sName.empty() || sName.size() > 64 || sName[0] == '.')
        return false;
    for (const char c : sName)
    {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
            return false;
    }
    return true;
}

// The first -profile on the line (the command line's, then the settings file's).
std::string ProfileArgument()
{
    for (const char* p = IBLIS_CommandLine(); p && *p; ++p)
    {
        if ((p[0] == '-' || p[0] == '/') && _strnicmp(p + 1, "profile", 7) == 0 && (p[8] == ' ' || p[8] == '\t'))
        {
            const char* q = p + 8;
            while (*q == ' ' || *q == '\t')
                ++q;
            const char* szEnd = q;
            while (*szEnd && *szEnd != ' ' && *szEnd != '\t')
                ++szEnd;
            return std::string(q, szEnd - q);
        }
    }
    return std::string();
}

// The Mods screen (engine/patches/0120-mod-menu.patch) reads every mod's manifest and checks a profile's load order
// with the same code as loading does; while it does, a problem is thrown to it instead of stopping the game.
struct ModProblem
{
    std::string sMessage;
};

bool& MenuChecking()
{
    static bool bChecking = false;
    return bChecking;
}

[[noreturn]] void Fail(const std::string& sMessage)
{
    if (MenuChecking())
        throw ModProblem{sMessage};
    MessageBoxA(nullptr, sMessage.c_str(), "Iblis Engine: mods", MB_OK | MB_ICONERROR);
    ExitProcess(1);
}

bool IsFolder(const std::string& sPath)
{
    const DWORD dwAttributes = GetFileAttributesA(sPath.c_str());
    return dwAttributes != INVALID_FILE_ATTRIBUTES && (dwAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsFile(const std::string& sPath)
{
    const DWORD dwAttributes = GetFileAttributesA(sPath.c_str());
    return dwAttributes != INVALID_FILE_ATTRIBUTES && !(dwAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool ReadAt(HANDLE hFile, std::uint64_t nOffset, void* pBuffer, DWORD nSize)
{
    LARGE_INTEGER tAt;
    tAt.QuadPart = static_cast<LONGLONG>(nOffset);
    DWORD nRead = 0;
    return SetFilePointerEx(hFile, tAt, nullptr, FILE_BEGIN) && ReadFile(hFile, pBuffer, nSize, &nRead, nullptr) && nRead == nSize;
}

std::uint16_t U16(const unsigned char* p)
{
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t U32(const unsigned char* p)
{
    return static_cast<std::uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16)) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// A .zip's central directory (no Zip64: a mod's files are far below 4 GB). Folders and encrypted entries are left
// out; an entry packed another way than stored or deflated is listed and refused when it's asked for.
void ReadZip(Mod& tMod)
{
    HANDLE hFile = CreateFileA(tMod.sPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        Fail("Can't open the mod \"" + tMod.sId + "\": " + tMod.sPath);
    LARGE_INTEGER tSize;
    GetFileSizeEx(hFile, &tSize);
    const std::uint64_t nFileSize = static_cast<std::uint64_t>(tSize.QuadPart);
    // The end-of-central-directory record: in the last 22 + 65535 bytes.
    const DWORD nTail = static_cast<DWORD>(nFileSize < 22 + 65535 ? nFileSize : 22 + 65535);
    std::vector<unsigned char> aTail(nTail);
    if (nTail < 22 || !ReadAt(hFile, nFileSize - nTail, aTail.data(), nTail))
    {
        CloseHandle(hFile);
        Fail("The mod \"" + tMod.sId + "\" isn't a zip file: " + tMod.sPath);
    }
    long nEnd = -1;
    for (long i = static_cast<long>(nTail) - 22; i >= 0; --i)
    {
        if (U32(&aTail[i]) == 0x06054B50)
        {
            nEnd = i;
            break;
        }
    }
    if (nEnd < 0)
    {
        CloseHandle(hFile);
        Fail("The mod \"" + tMod.sId + "\" isn't a zip file: " + tMod.sPath);
    }
    const std::uint32_t nDirSize = U32(&aTail[nEnd + 12]), nDirOffset = U32(&aTail[nEnd + 16]);
    std::vector<unsigned char> aDir(nDirSize);
    if (!nDirSize || nDirOffset + static_cast<std::uint64_t>(nDirSize) > nFileSize || !ReadAt(hFile, nDirOffset, aDir.data(), nDirSize))
    {
        CloseHandle(hFile);
        Fail("The mod \"" + tMod.sId + "\" is an empty or broken zip file: " + tMod.sPath);
    }
    CloseHandle(hFile);
    size_t nAt = 0;
    while (nAt + 46 <= aDir.size() && U32(&aDir[nAt]) == 0x02014B50)
    {
        const std::uint16_t nFlags = U16(&aDir[nAt + 8]), nNameLength = U16(&aDir[nAt + 28]);
        const std::uint16_t nExtraLength = U16(&aDir[nAt + 30]), nCommentLength = U16(&aDir[nAt + 32]);
        if (nAt + 46 + nNameLength > aDir.size())
            break;
        ZipEntry tEntry;
        tEntry.nMethod = U16(&aDir[nAt + 10]);
        tEntry.nPacked = U32(&aDir[nAt + 20]);
        tEntry.nSize = U32(&aDir[nAt + 24]);
        tEntry.nCrc = U32(&aDir[nAt + 16]);
        tEntry.nLocalOffset = U32(&aDir[nAt + 42]);
        const std::string sName(reinterpret_cast<const char*>(&aDir[nAt + 46]), nNameLength);
        if (!(nFlags & 1) && !sName.empty() && sName.back() != '/' && sName.back() != '\\' && sName.find("..") == std::string::npos)
            tMod.aZip[Lower(sName)] = tEntry;
        nAt += 46 + nNameLength + nExtraLength + nCommentLength;
    }
    // The cache: under %LOCALAPPDATA%, named by the zip's id, size and time, so a changed zip unpacks afresh.
    FILETIME tWrite = {};
    WIN32_FILE_ATTRIBUTE_DATA tData;
    if (GetFileAttributesExA(tMod.sPath.c_str(), GetFileExInfoStandard, &tData))
        tWrite = tData.ftLastWriteTime;
    char szLocal[MAX_PATH];
    const DWORD nLocal = IBLIS_PortableFolder() ? 0 : GetEnvironmentVariableA("LOCALAPPDATA", szLocal, MAX_PATH);
    const std::string sRoot = nLocal && nLocal < MAX_PATH ? std::string(szLocal) + "\\IblisEngine\\ModCache\\" : ExeFolder() + "ModCache\\";
    char szStamp[64];
    wsprintfA(szStamp, "-%I64u-%08lx%08lx\\", nFileSize, tWrite.dwHighDateTime, tWrite.dwLowDateTime);
    tMod.sCache = sRoot + tMod.sId + szStamp;
}

void* __fastcall ZAlloc(void*, unsigned int nItems, unsigned int nSize)
{
    return std::calloc(nItems, nSize);
}

void __fastcall ZFree(void*, void* pAddress)
{
    std::free(pAddress);
}

bool MakeFolders(const std::string& sPath)
{
    for (size_t i = 3; i < sPath.size(); ++i)
    {
        if (sPath[i] == '\\')
        {
            const std::string sDir = sPath.substr(0, i);
            if (!CreateDirectoryA(sDir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                return false;
        }
    }
    return true;
}

// A .zip mod's file, unpacked into the cache if it isn't there yet: its path there, or "" on failure.
std::string Unpack(const Mod& tMod, const std::string& sKey, const ZipEntry& tEntry)
{
    const std::string sOut = tMod.sCache + sKey;
    WIN32_FILE_ATTRIBUTE_DATA tData;
    if (GetFileAttributesExA(sOut.c_str(), GetFileExInfoStandard, &tData) && !tData.nFileSizeHigh && tData.nFileSizeLow == tEntry.nSize)
        return sOut;
    if (tEntry.nMethod != 0 && tEntry.nMethod != 8)
        return std::string();
    HANDLE hFile = CreateFileA(tMod.sPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return std::string();
    unsigned char aLocal[30];
    std::vector<unsigned char> aPacked(tEntry.nPacked);
    bool bOk = ReadAt(hFile, tEntry.nLocalOffset, aLocal, 30) && U32(aLocal) == 0x04034B50;
    if (bOk)
    {
        const std::uint64_t nData = tEntry.nLocalOffset + 30ull + U16(aLocal + 26) + U16(aLocal + 28);
        bOk = !tEntry.nPacked || ReadAt(hFile, nData, aPacked.data(), tEntry.nPacked);
    }
    CloseHandle(hFile);
    if (!bOk)
        return std::string();
    std::vector<unsigned char> aData;
    if (tEntry.nMethod == 0)
    {
        aData.swap(aPacked);
        aData.resize(tEntry.nSize);
    }
    else
    {
        aData.resize(tEntry.nSize ? tEntry.nSize : 1);
        stormzlib::z_stream tStream = {};
        tStream.next_in = aPacked.data();
        tStream.avail_in = tEntry.nPacked;
        tStream.next_out = aData.data();
        tStream.avail_out = tEntry.nSize;
        tStream.zalloc = ZAlloc;
        tStream.zfree = ZFree;
        if (inflateInit2_(&tStream, -15, "1.2.8", static_cast<int>(sizeof(tStream))) != 0)
            return std::string();
        const int nResult = inflate(&tStream, 4);   // Z_FINISH
        inflateEnd(&tStream);
        if (nResult != 1 || tStream.total_out != tEntry.nSize)   // Z_STREAM_END
            return std::string();
        aData.resize(tEntry.nSize);
    }
    if (!MakeFolders(sOut))
        return std::string();
    const std::string sTemp = sOut + ".part";
    HANDLE hOut = CreateFileA(sTemp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (hOut == INVALID_HANDLE_VALUE)
        return std::string();
    DWORD nWritten = 0;
    const bool bWritten = aData.empty() || (WriteFile(hOut, aData.data(), static_cast<DWORD>(aData.size()), &nWritten, nullptr) && nWritten == aData.size());
    CloseHandle(hOut);
    if (!bWritten || !MoveFileExA(sTemp.c_str(), sOut.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        DeleteFileA(sTemp.c_str());
        return std::string();
    }
    return sOut;
}

// ---- Manifests (E2): manifest.json, read with a small JSON reader ----

// The mod interface version manifests declare compatibility with ("engine"): raised when a change would break mods
// (docs/ARCHITECTURE.md §4).
const char* const kEngineVersion = "0.1.0";

struct Json
{
    enum Type { Null, Bool, Number, String, Array, Object } eType = Null;
    bool bValue = false;
    double fValue = 0;
    std::string sValue;
    std::vector<Json> aItems;
    std::vector<std::pair<std::string, Json>> aMembers;
    const Json* Get(const char* szKey) const
    {
        for (const auto& tMember : aMembers)
        {
            if (tMember.first == szKey)
                return &tMember.second;
        }
        return nullptr;
    }
};

struct JsonReader
{
    const std::string& s;
    size_t n = 0;
    std::string sError;
    explicit JsonReader(const std::string& sText) : s(sText) {}
    void Space()
    {
        while (n < s.size() && (s[n] == ' ' || s[n] == '\t' || s[n] == '\r' || s[n] == '\n'))
            ++n;
    }
    bool Fail(const char* szWhat)
    {
        if (sError.empty())
        {
            size_t nLine = 1;
            for (size_t i = 0; i < n && i < s.size(); ++i)
                nLine += s[i] == '\n';
            sError = std::string(szWhat) + " at line " + std::to_string(nLine);
        }
        return false;
    }
    bool ReadString(std::string& sOut)
    {
        if (n >= s.size() || s[n] != '"')
            return Fail("a string expected");
        ++n;
        while (n < s.size() && s[n] != '"')
        {
            char c = s[n++];
            if (c == '\\')
            {
                if (n >= s.size())
                    return Fail("an unfinished string");
                const char e = s[n++];
                if (e == 'n') c = '\n';
                else if (e == 't') c = '\t';
                else if (e == 'r') c = '\r';
                else if (e == 'b') c = '\b';
                else if (e == 'f') c = '\f';
                else if (e == 'u')
                {
                    if (n + 4 > s.size())
                        return Fail("a bad \\u escape");
                    const unsigned nCode = std::stoul(s.substr(n, 4), nullptr, 16);
                    n += 4;
                    if (nCode < 0x80)
                        sOut += static_cast<char>(nCode);
                    else if (nCode < 0x800)
                    {
                        sOut += static_cast<char>(0xC0 | (nCode >> 6));
                        sOut += static_cast<char>(0x80 | (nCode & 0x3F));
                    }
                    else
                    {
                        sOut += static_cast<char>(0xE0 | (nCode >> 12));
                        sOut += static_cast<char>(0x80 | ((nCode >> 6) & 0x3F));
                        sOut += static_cast<char>(0x80 | (nCode & 0x3F));
                    }
                    continue;
                }
                else c = e;
            }
            sOut += c;
        }
        if (n >= s.size())
            return Fail("an unfinished string");
        ++n;
        return true;
    }
    bool Read(Json& tOut, int nDepth = 0)
    {
        if (nDepth > 32)
            return Fail("too deep");
        Space();
        if (n >= s.size())
            return Fail("a value expected");
        const char c = s[n];
        if (c == '{')
        {
            tOut.eType = Json::Object;
            ++n;
            Space();
            if (n < s.size() && s[n] == '}')
            {
                ++n;
                return true;
            }
            for (;;)
            {
                Space();
                std::string sKey;
                if (!ReadString(sKey))
                    return false;
                Space();
                if (n >= s.size() || s[n] != ':')
                    return Fail("':' expected");
                ++n;
                Json tValue;
                if (!Read(tValue, nDepth + 1))
                    return false;
                tOut.aMembers.emplace_back(sKey, tValue);
                Space();
                if (n < s.size() && s[n] == ',')
                {
                    ++n;
                    continue;
                }
                if (n < s.size() && s[n] == '}')
                {
                    ++n;
                    return true;
                }
                return Fail("',' or '}' expected");
            }
        }
        if (c == '[')
        {
            tOut.eType = Json::Array;
            ++n;
            Space();
            if (n < s.size() && s[n] == ']')
            {
                ++n;
                return true;
            }
            for (;;)
            {
                Json tValue;
                if (!Read(tValue, nDepth + 1))
                    return false;
                tOut.aItems.push_back(tValue);
                Space();
                if (n < s.size() && s[n] == ',')
                {
                    ++n;
                    continue;
                }
                if (n < s.size() && s[n] == ']')
                {
                    ++n;
                    return true;
                }
                return Fail("',' or ']' expected");
            }
        }
        if (c == '"')
        {
            tOut.eType = Json::String;
            return ReadString(tOut.sValue);
        }
        if (s.compare(n, 4, "true") == 0 || s.compare(n, 5, "false") == 0)
        {
            tOut.eType = Json::Bool;
            tOut.bValue = s[n] == 't';
            n += tOut.bValue ? 4 : 5;
            return true;
        }
        if (s.compare(n, 4, "null") == 0)
        {
            n += 4;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9'))
        {
            size_t nEnd = n + 1;
            while (nEnd < s.size() && (std::strchr("0123456789.eE+-", s[nEnd]) != nullptr))
                ++nEnd;
            tOut.eType = Json::Number;
            tOut.fValue = std::atof(s.substr(n, nEnd - n).c_str());
            n = nEnd;
            return true;
        }
        return Fail("an unexpected character");
    }
};

// Versions are dotted numbers ("1.2.3"); missing parts are 0.
bool ParseVersion(const std::string& sText, std::vector<long>& aOut)
{
    aOut.clear();
    if (sText.empty())
        return false;
    size_t n = 0;
    while (n < sText.size())
    {
        if (sText[n] < '0' || sText[n] > '9')
            return false;
        long nPart = 0;
        while (n < sText.size() && sText[n] >= '0' && sText[n] <= '9')
            nPart = nPart * 10 + (sText[n++] - '0');
        aOut.push_back(nPart);
        if (n < sText.size())
        {
            if (sText[n] != '.' || n + 1 == sText.size())
                return false;
            ++n;
        }
    }
    return aOut.size() <= 4;
}

int CompareVersions(const std::vector<long>& a, const std::vector<long>& b)
{
    for (size_t i = 0; i < 4; ++i)
    {
        const long x = i < a.size() ? a[i] : 0, y = i < b.size() ? b[i] : 0;
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

// A range is comparisons separated by spaces, all of which must hold: ">=1.0 <2.0", "=1.2.3", "1.2" (the same as
// "=1.2"). An empty range is any version. 0 when the range itself is malformed.
int VersionInRange(const std::string& sVersion, const std::string& sRange, bool* pBadRange)
{
    *pBadRange = false;
    std::vector<long> aVersion;
    if (!ParseVersion(sVersion, aVersion))
        return 0;
    size_t n = 0;
    while (n < sRange.size())
    {
        while (n < sRange.size() && sRange[n] == ' ')
            ++n;
        if (n >= sRange.size())
            break;
        size_t nEnd = sRange.find(' ', n);
        if (nEnd == std::string::npos)
            nEnd = sRange.size();
        std::string sPart = sRange.substr(n, nEnd - n);
        n = nEnd;
        std::string sOp;
        while (!sPart.empty() && (sPart[0] == '<' || sPart[0] == '>' || sPart[0] == '='))
        {
            sOp += sPart[0];
            sPart.erase(0, 1);
        }
        std::vector<long> aBound;
        if (!ParseVersion(sPart, aBound) || (sOp != "" && sOp != "=" && sOp != "<" && sOp != ">" && sOp != "<=" && sOp != ">="))
        {
            *pBadRange = true;
            return 0;
        }
        const int nCompare = CompareVersions(aVersion, aBound);
        const bool bHolds = sOp == "<" ? nCompare < 0 : sOp == "<=" ? nCompare <= 0 : sOp == ">" ? nCompare > 0 : sOp == ">=" ? nCompare >= 0 : nCompare == 0;
        if (!bHolds)
            return 0;
    }
    return 1;
}

// manifest.json's text from a mod, or "" when it has none.
std::string ManifestText(Mod& tMod);

// "itemHotkeys" (0661): the keys as a mouse message has them (2 the right button, 4 Shift, 8 Ctrl) and the action's
// number, from 1, as D2Client/UI/inv.cpp's IBLIS_HK_ has them.
const char* const kItemActions[] = { "identify", "transfer", "transferOne", "transferStack", "cubeOne", "cubeStack", "drop" };

bool ParseItemHotkey(const std::string& sKeys, const std::string& sAction, int* pKeys, int* pAction)
{
    int nKeys = 0, nButtons = 0;
    for (size_t nAt = 0; nAt <= sKeys.size();)
    {
        const size_t nEnd = std::min(sKeys.find('+', nAt), sKeys.size());
        const std::string sKey = sKeys.substr(nAt, nEnd - nAt);
        const int nKey = sKey == "shift" ? 4 : sKey == "ctrl" ? 8 : sKey == "right" ? 2 : 0;
        if ((!nKey && sKey != "left") || (nKey & nKeys))
            return false;
        nButtons += nKey < 4;
        nKeys |= nKey;
        nAt = nEnd + 1;
    }
    *pKeys = nKeys;
    *pAction = 0;
    for (int i = 0; i < (int)(sizeof(kItemActions) / sizeof(kItemActions[0])); ++i)
        if (sAction == kItemActions[i])
            *pAction = i + 1;
    return nButtons == 1 && (nKeys & 12) && *pAction;
}

// A list of mod ids: an array of strings.
std::vector<std::string> IdList(const Mod& tMod, const Json& tManifest, const char* szKey)
{
    std::vector<std::string> aIds;
    const Json* pList = tManifest.Get(szKey);
    if (!pList)
        return aIds;
    if (pList->eType != Json::Array)
        Fail("The mod \"" + tMod.sId + "\": \"" + szKey + "\" in manifest.json is a list of mod ids.");
    for (const Json& tItem : pList->aItems)
    {
        if (tItem.eType != Json::String || !ValidName(tItem.sValue))
            Fail("The mod \"" + tMod.sId + "\": \"" + szKey + "\" in manifest.json lists something that isn't a mod id.");
        aIds.push_back(tItem.sValue);
    }
    return aIds;
}

void JsonWrite(const Json& t, std::string& sOut);   // further down: a preset profile kept as text (0248)

void ReadManifest(Mod& tMod)
{
    const std::string sText = ManifestText(tMod);
    if (sText.empty())
        return;   // a classic mod: no manifest
    Json tManifest;
    JsonReader tReader(sText);
    if (!tReader.Read(tManifest) || tManifest.eType != Json::Object)
        Fail("The mod \"" + tMod.sId + "\": manifest.json isn't valid JSON (" + (tReader.sError.empty() ? std::string("not an object") : tReader.sError) + ").");
    tMod.bManifest = true;
    auto String = [&](const char* szKey, bool bRequired) -> std::string {
        const Json* p = tManifest.Get(szKey);
        if (!p)
        {
            if (bRequired)
                Fail("The mod \"" + tMod.sId + "\": manifest.json has no \"" + szKey + "\".");
            return std::string();
        }
        if (p->eType != Json::String)
            Fail("The mod \"" + tMod.sId + "\": \"" + szKey + "\" in manifest.json is a string.");
        return p->sValue;
    };
    const std::string sId = String("id", true);
    if (_stricmp(sId.c_str(), tMod.sId.c_str()) != 0)
        Fail("The mod in " + tMod.sPath + " says its id is \"" + sId + "\": a mod's folder or file is named by its id.");
    tMod.sName = String("name", false);
    tMod.sVersion = String("version", true);
    std::vector<long> aVersion;
    if (!ParseVersion(tMod.sVersion, aVersion))
        Fail("The mod \"" + tMod.sId + "\": its version \"" + tMod.sVersion + "\" isn't dotted numbers (1.2.3).");
    const std::string sEngine = String("engine", false);
    if (!sEngine.empty())
    {
        bool bBad = false;
        const int bFits = VersionInRange(kEngineVersion, sEngine, &bBad);
        if (bBad)
            Fail("The mod \"" + tMod.sId + "\": its \"engine\" range \"" + sEngine + "\" isn't valid (for example \">=0.1 <0.2\").");
        if (!bFits)
            Fail("The mod \"" + tMod.sId + "\" needs engine interface " + sEngine + "; this engine has " + kEngineVersion + ".");
    }
    tMod.sKind = String("kind", false);
    if (tMod.sKind.empty())
        tMod.sKind = "gameplay";
    if (tMod.sKind != "gameplay" && tMod.sKind != "visual" && tMod.sKind != "server")
        Fail("The mod \"" + tMod.sId + "\": \"kind\" is \"gameplay\", \"visual\" or \"server\", not \"" + tMod.sKind + "\".");
    tMod.sAuthor = String("author", false);
    tMod.sDescription = String("description", false);
    tMod.sIcon = String("icon", false);
    if (!tMod.sIcon.empty())
    {
        const std::string sIcon = Lower(tMod.sIcon);
        if (sIcon.size() < 5 || (sIcon.compare(sIcon.size() - 4, 4, ".png") != 0 && sIcon.compare(sIcon.size() - 4, 4, ".dc6") != 0)
            || sIcon.find("..") != std::string::npos || sIcon[0] == '\\' || sIcon.find(':') != std::string::npos)
            Fail("The mod \"" + tMod.sId + "\": \"icon\" is a .png or .dc6 file inside the mod (\"icon.png\"), not \"" + tMod.sIcon + "\".");
    }
    if (const Json* pRequires = tManifest.Get("requires"))
    {
        if (pRequires->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"requires\" in manifest.json is a list.");
        for (const Json& tItem : pRequires->aItems)
        {
            Requirement tRequirement;
            if (tItem.eType == Json::String)
                tRequirement.sId = tItem.sValue;
            else if (tItem.eType == Json::Object && tItem.Get("id") && tItem.Get("id")->eType == Json::String)
            {
                tRequirement.sId = tItem.Get("id")->sValue;
                if (const Json* pRange = tItem.Get("version"))
                {
                    if (pRange->eType != Json::String)
                        Fail("The mod \"" + tMod.sId + "\": a requirement's \"version\" is a string.");
                    tRequirement.sRange = pRange->sValue;
                }
            }
            if (!ValidName(tRequirement.sId))
                Fail("The mod \"" + tMod.sId + "\": each \"requires\" entry is a mod id, or { \"id\": ..., \"version\": ... }.");
            tMod.aRequires.push_back(tRequirement);
        }
    }
    tMod.aOptional = IdList(tMod, tManifest, "optional");
    tMod.aLoadAfter = IdList(tMod, tManifest, "loadAfter");
    tMod.aLoadBefore = IdList(tMod, tManifest, "loadBefore");
    tMod.aIncompatible = IdList(tMod, tManifest, "incompatible");
    tMod.aEvents = IdList(tMod, tManifest, "events");
    if (const Json* pIdent = tManifest.Get("identifiedTypes"))   // 0356
    {
        if (pIdent->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"identifiedTypes\" in manifest.json is a list of itemtypes.txt codes.");
        for (const Json& tItem : pIdent->aItems)
        {
            if (tItem.eType != Json::String || tItem.sValue.empty() || tItem.sValue.size() > 4)
                Fail("The mod \"" + tMod.sId + "\": \"identifiedTypes\" in manifest.json lists something that isn't an itemtypes.txt code.");
            tMod.aIdentifiedTypes.push_back(tItem.sValue);
        }
    }
    if (const Json* pCounts = tManifest.Get("itemCounts"))   // 0661
    {
        if (pCounts->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"itemCounts\" in manifest.json is a list of item codes.");
        for (const Json& tItem : pCounts->aItems)
        {
            if (tItem.eType != Json::String || tItem.sValue.empty() || tItem.sValue.size() > 4)
                Fail("The mod \"" + tMod.sId + "\": \"itemCounts\" in manifest.json lists something that isn't an item code.");
            tMod.aItemCounts.push_back(tItem.sValue);
        }
    }
    if (const Json* pCompendium = tManifest.Get("stashCompendium"))   // 0661
    {
        const std::string sBad = "The mod \"" + tMod.sId + "\": \"stashCompendium\" in manifest.json is {\"types\": [[name, [itemtypes.txt code, ...]], ...]}, 1 to 16 of them.";
        const Json* pTypes = pCompendium->eType == Json::Object ? pCompendium->Get("types") : nullptr;
        if (!pTypes || pTypes->eType != Json::Array || pTypes->aItems.empty() || pTypes->aItems.size() > 16)
            Fail(sBad);
        for (const Json& tType : pTypes->aItems)
        {
            if (tType.eType != Json::Array || tType.aItems.size() != 2 || tType.aItems[0].eType != Json::String
                || tType.aItems[0].sValue.empty() || tType.aItems[1].eType != Json::Array || tType.aItems[1].aItems.empty())
                Fail(sBad);
            std::vector<std::string> aCodes;
            for (const Json& tCode : tType.aItems[1].aItems)
            {
                if (tCode.eType != Json::String || tCode.sValue.empty() || tCode.sValue.size() > 4)
                    Fail(sBad);
                aCodes.push_back(tCode.sValue);
            }
            tMod.aCompendiumTypes.emplace_back(tType.aItems[0].sValue, aCodes);
        }
    }
    if (const Json* pKeys = tManifest.Get("itemHotkeys"))   // 0661
    {
        if (pKeys->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"itemHotkeys\" in manifest.json is a list of [\"ctrl+shift+right\", action].");
        for (const Json& tItem : pKeys->aItems)
        {
            Mod::ItemHotkey tKey = {};
            if (tItem.eType != Json::Array || tItem.aItems.size() != 2 || tItem.aItems[0].eType != Json::String
                || tItem.aItems[1].eType != Json::String || !ParseItemHotkey(tItem.aItems[0].sValue, tItem.aItems[1].sValue, &tKey.nKeys, &tKey.nAction))
                Fail("The mod \"" + tMod.sId + "\": each \"itemHotkeys\" entry in manifest.json is [keys, action]: the keys are ctrl, shift or "
                     "both, then left or right, joined by +; the action is identify, transfer, transferOne, transferStack, cubeOne, cubeStack or drop.");
            tMod.aItemHotkeys.push_back(tKey);
        }
    }
    if (const Json* pArt = tManifest.Get("townPortalArt"))   // 0433
    {
        if (pArt->eType != Json::String || pArt->sValue.empty())
            Fail("The mod \"" + tMod.sId + "\": \"townPortalArt\" in manifest.json isn't an objects.txt row's Name.");
        tMod.sTownPortalArt = pArt->sValue;
    }
    if (const Json* pRead = tManifest.Get("readScrolls"))   // 0440
    {
        const std::string sShape = "The mod \"" + tMod.sId + "\": \"readScrolls\" in manifest.json is { \"targeted\": [ skills.txt names ] }.";
        if (pRead->eType != Json::Object)
            Fail(sShape);
        tMod.bReadScrolls = true;
        if (const Json* pTargeted = pRead->Get("targeted"))
        {
            if (pTargeted->eType != Json::Array)
                Fail(sShape);
            for (const Json& tItem : pTargeted->aItems)
            {
                if (tItem.eType != Json::String || tItem.sValue.empty())
                    Fail(sShape);
                tMod.aScrollsTargeted.push_back(tItem.sValue);
            }
        }
    }
    if (const Json* pLit = tManifest.Get("litMissiles"))   // 0352
    {
        if (pLit->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"litMissiles\" in manifest.json is a list of missiles.txt rows.");
        for (const Json& tItem : pLit->aItems)
        {
            if (tItem.eType != Json::String || tItem.sValue.empty())
                Fail("The mod \"" + tMod.sId + "\": \"litMissiles\" in manifest.json lists something that isn't a missiles.txt row.");
            tMod.aLitMissiles.push_back(Lower(tItem.sValue));
        }
    }
    for (const std::string& sEvent : tMod.aEvents)
        if (sEvent != "pandemonium")
            Fail("The mod \"" + tMod.sId + "\": \"events\" lists \"" + sEvent + "\"; the events a mod can turn on are: pandemonium.");
    if (const Json* pForms = tManifest.Get("forms"))
    {
        const std::string sWhat = "The mod \"" + tMod.sId + "\": \"forms\" in manifest.json ";
        if (pForms->eType != Json::Array)
            Fail(sWhat + "is a list of { \"skill\": ..., \"states\": [ ... ] }.");
        for (const Json& tItem : pForms->aItems)
        {
            ModForm tForm;
            const Json* pSkill = tItem.Get("skill");
            const Json* pStates = tItem.Get("states");
            if (tItem.eType != Json::Object || !pSkill || pSkill->eType != Json::String || pSkill->sValue.empty()
                || !pStates || pStates->eType != Json::Array || pStates->aItems.empty() || pStates->aItems.size() > 8)
                Fail(sWhat + "has an entry that isn't { \"skill\": a skills.txt name, \"states\": 1 to 8 rules }.");
            tForm.sSkill = pSkill->sValue;
            for (const Json& tRuleItem : pStates->aItems)
            {
                ModFormRule tRule;
                const Json* pState = tRuleItem.Get("state");
                if (tRuleItem.eType != Json::Object || !pState || pState->eType != Json::String || pState->sValue.empty())
                    Fail(sWhat + "gives \"" + tForm.sSkill + "\" a rule without a \"state\" (a states.txt name).");
                tRule.sState = pState->sValue;
                if (const Json* pTypes = tRuleItem.Get("itemTypes"))
                {
                    if (pTypes->eType != Json::Array || pTypes->aItems.size() > 8)
                        Fail(sWhat + "gives \"" + tForm.sSkill + "\" an \"itemTypes\" that isn't a list of up to 8 itemtypes.txt codes.");
                    for (const Json& tType : pTypes->aItems)
                    {
                        if (tType.eType != Json::String || tType.sValue.empty() || tType.sValue.size() > 4)
                            Fail(sWhat + "gives \"" + tForm.sSkill + "\" an \"itemTypes\" entry that isn't an itemtypes.txt code.");
                        tRule.aItemTypes.push_back(tType.sValue);
                    }
                }
                if (const Json* pTwo = tRuleItem.Get("twoHanded"))
                {
                    if (pTwo->eType != Json::Bool)
                        Fail(sWhat + "gives \"" + tForm.sSkill + "\" a \"twoHanded\" that isn't true or false.");
                    tRule.bTwoHanded = pTwo->bValue;
                }
                if (const Json* pMissile = tRuleItem.Get("missile"))
                {
                    if (pMissile->eType != Json::String || pMissile->sValue.empty())
                        Fail(sWhat + "gives \"" + tForm.sSkill + "\" a \"missile\" that isn't a missiles.txt name.");
                    tRule.sMissile = pMissile->sValue;
                }
                tForm.aRules.push_back(tRule);
            }
            tMod.aForms.push_back(tForm);
        }
    }
    if (const Json* pPulls = tManifest.Get("pulls"))
    {
        const std::string sWhat = "The mod \"" + tMod.sId + "\": \"pulls\" in manifest.json ";
        if (pPulls->eType != Json::Array)
            Fail(sWhat + "is a list of { \"skill\": ..., \"bossStun\": frames }.");
        for (const Json& tItem : pPulls->aItems)
        {
            ModPull tPull;
            const Json* pSkill = tItem.Get("skill");
            if (tItem.eType != Json::Object || !pSkill || pSkill->eType != Json::String || pSkill->sValue.empty())
                Fail(sWhat + "has an entry without a \"skill\" (a skills.txt name).");
            tPull.sSkill = pSkill->sValue;
            if (const Json* pStun = tItem.Get("bossStun"))
            {
                if (pStun->eType != Json::Number || pStun->fValue < 0 || pStun->fValue > 250 || pStun->fValue != (int)pStun->fValue)
                    Fail(sWhat + "gives \"" + tPull.sSkill + "\" a \"bossStun\" that isn't 0 to 250 frames.");
                tPull.nBossStun = (int)pStun->fValue;
            }
            tMod.aPulls.push_back(tPull);
        }
    }
    if (const Json* pPages = tManifest.Get("sharedStashPages"))
    {
        if (pPages->eType != Json::Number || pPages->fValue < 0 || pPages->fValue > 16 || pPages->fValue != (int)pPages->fValue)
            Fail("The mod \"" + tMod.sId + "\": \"sharedStashPages\" in manifest.json is the number of shared stash pages, 0 to 16.");
        tMod.nSharedStashPages = (int)pPages->fValue;
    }
    if (const Json* pDelay = tManifest.Get("baalWaveDelay"))   // 0675
    {
        if (pDelay->eType != Json::Number || pDelay->fValue < 0 || pDelay->fValue > 100)
            Fail("The mod \"" + tMod.sId + "\": \"baalWaveDelay\" in manifest.json is a percent, 0 to 100.");
        tMod.nBaalWaveDelay = (int)pDelay->fValue;
    }
    if (const Json* pAdv = tManifest.Get("advancedStash"))
    {
        const std::string sBad = "The mod \"" + tMod.sId + "\": \"advancedStash\" in manifest.json is {\"limit\": N, "
            "\"slots\": [[code, tab, x, y, width, height], ...], \"cube\": [x, y]}, with tabs 0 to 2, or with \"stashPageTabs\" "
            "those \"tabs\": [name, ...] names, 1 to 8.";
        const Json* pSlots = pAdv->eType == Json::Object ? pAdv->Get("slots") : 0;
        if (!pSlots || pSlots->eType != Json::Array || pSlots->aItems.size() > 256)
            Fail(sBad);
        if (const Json* pTabs = pAdv->Get("tabs"))
        {
            const Json* pFramed = tManifest.Get("stashPageTabs");
            if (!pFramed || !pFramed->bValue || pTabs->eType != Json::Array || pTabs->aItems.empty() || pTabs->aItems.size() > 8)
                Fail(sBad);
            tMod.aAdvStashTabs.clear();
            for (const Json& tName : pTabs->aItems)
            {
                if (tName.eType != Json::String || tName.sValue.empty() || tName.sValue.size() > 31)
                    Fail(sBad);
                tMod.aAdvStashTabs.push_back(tName.sValue);
            }
        }
        for (const Json& tSlot : pSlots->aItems)
        {
            if (tSlot.eType != Json::Array || tSlot.aItems.size() != 6 || tSlot.aItems[0].eType != Json::String
                || tSlot.aItems[0].sValue.empty() || tSlot.aItems[0].sValue.size() > 4)
                Fail(sBad);
            Mod::AdvStashSlot tOut = {};
            for (size_t i = 0; i < tSlot.aItems[0].sValue.size(); ++i)
                tOut.szCode[i] = tSlot.aItems[0].sValue[i];
            int* aOut[5] = { &tOut.nTab, &tOut.nX, &tOut.nY, &tOut.nWidth, &tOut.nHeight };
            for (int i = 0; i < 5; ++i)
            {
                if (tSlot.aItems[i + 1].eType != Json::Number)
                    Fail(sBad);
                *aOut[i] = (int)tSlot.aItems[i + 1].fValue;
            }
            if (tOut.nTab < 0 || tOut.nTab >= (int)tMod.aAdvStashTabs.size())
                Fail(sBad);
            tMod.aAdvStash.push_back(tOut);
        }
        if (const Json* pLimit = pAdv->Get("limit"))
        {
            if (pLimit->eType != Json::Number || pLimit->fValue < 1 || pLimit->fValue > 9999)
                Fail(sBad);
            tMod.nAdvStashLimit = (int)pLimit->fValue;
        }
        if (const Json* pCube = pAdv->Get("cube"))
        {
            if (pCube->eType != Json::Array || pCube->aItems.size() != 2 || pCube->aItems[0].eType != Json::Number
                || pCube->aItems[1].eType != Json::Number)
                Fail(sBad);
            tMod.nAdvCubeX = (int)pCube->aItems[0].fValue;
            tMod.nAdvCubeY = (int)pCube->aItems[1].fValue;
        }
    }
    if (const Json* pMaps = tManifest.Get("maps"))   // 0654
    {
        const std::string sBad = "The mod \"" + tMod.sId + "\": \"maps\" in manifest.json is {\"list\": [{\"item\": item code, "
            "\"levels\": [levels.txt Name, ...], \"boss\": superuniques.txt name or a list of them, \"noImmune\": physical, magic, fire, lightning, cold or poison}, ...], "
            "\"treasureClass\": name, "
            "\"chance\": [4 numbers, 0 to 10000], \"zone\": {\"treasureClass\", \"chance\"}, \"atlasBonus\": 0 to 100, "
            "\"stashTab\" and \"bossMods\": true or false}, at most 32 maps.";
        const Json* pList = pMaps->eType == Json::Object ? pMaps->Get("list") : 0;
        if (!pList || pList->eType != Json::Array || pList->aItems.empty() || pList->aItems.size() > 32)
            Fail(sBad);
        for (const Json& tItem : pList->aItems)
        {
            const Json* pCode = tItem.eType == Json::Object ? tItem.Get("item") : 0;
            const Json* pLevels = pCode ? tItem.Get("levels") : 0;
            const Json* pBoss = pCode ? tItem.Get("boss") : 0;
            if (!pCode || pCode->eType != Json::String || pCode->sValue.empty() || pCode->sValue.size() > 4
                || !pLevels || pLevels->eType != Json::Array || pLevels->aItems.empty()
                || !pBoss || (pBoss->eType != Json::String && (pBoss->eType != Json::Array || pBoss->aItems.empty())))
                Fail(sBad);
            Mod::Map tMap = {};
            memcpy(tMap.szCode, pCode->sValue.c_str(), pCode->sValue.size());
            if (pBoss->eType == Json::String)
                tMap.aBosses.push_back(pBoss->sValue);
            else
                for (const Json& tBoss : pBoss->aItems)
                {
                    if (tBoss.eType != Json::String)
                        Fail(sBad);
                    tMap.aBosses.push_back(tBoss.sValue);
                }
            if (const Json* pNoImmune = tItem.Get("noImmune"))
            {
                static const std::map<std::string, int> aResists = {{"physical", 36}, {"magic", 37}, {"fire", 39},
                    {"lightning", 41}, {"cold", 43}, {"poison", 45}};   // the itemstatcost.txt stat
                const auto it = aResists.find(pNoImmune->sValue);
                if (pNoImmune->eType != Json::String || it == aResists.end())
                    Fail(sBad);
                tMap.nNoImmune = it->second;
            }
            for (const Json& tLevel : pLevels->aItems)
            {
                if (tLevel.eType != Json::String)
                    Fail(sBad);
                tMap.aLevels.push_back(tLevel.sValue);
            }
            tMod.aMaps.push_back(tMap);
        }
        auto ReadDrop = [&](const Json* pFrom, std::string& sTreasure, int* pnChance)
        {
            const Json* pTreasure = pFrom->Get("treasureClass");
            if (!pTreasure)
                return;
            const Json* pChance = pFrom->Get("chance");
            if (pTreasure->eType != Json::String || !pChance || pChance->eType != Json::Array || pChance->aItems.size() != 4)
                Fail(sBad);
            sTreasure = pTreasure->sValue;
            for (int i = 0; i < 4; ++i)
            {
                if (pChance->aItems[i].eType != Json::Number || pChance->aItems[i].fValue < 0 || pChance->aItems[i].fValue > 10000)
                    Fail(sBad);
                pnChance[i] = (int)pChance->aItems[i].fValue;
            }
        };
        ReadDrop(pMaps, tMod.sMapTreasure, tMod.aMapChance);
        if (const Json* pZone = pMaps->Get("zone"))   // 0675
        {
            if (pZone->eType != Json::Object)
                Fail(sBad);
            ReadDrop(pZone, tMod.sMapZoneTreasure, tMod.aMapZoneChance);
        }
        if (const Json* pTab = pMaps->Get("stashTab"))
        {
            if (pTab->eType != Json::Bool)
                Fail(sBad);
            tMod.bMapStashTab = pTab->bValue;
        }
        if (const Json* pRandom = pMaps->Get("bossMods"))
        {
            if (pRandom->eType != Json::Bool)
                Fail(sBad);
            tMod.bMapPlainBosses = !pRandom->bValue;
        }
        if (const Json* pAtlas = pMaps->Get("atlasBonus"))
        {
            if (pAtlas->eType != Json::Number || pAtlas->fValue < 0 || pAtlas->fValue > 100)
                Fail(sBad);
            tMod.nMapAtlas = (int)pAtlas->fValue;
        }
        if (const Json* pEndless = pMaps->Get("endless"))
        {
            const std::string sBadEndless = "The mod \"" + tMod.sId + "\": \"maps\" \"endless\" in manifest.json is {\"item\": an item code of "
                "its \"list\", \"treasureClass\": name, \"life\", \"damage\", \"resist\", \"drop\": 0 to 100 a depth}.";
            const bool bObject = pEndless->eType == Json::Object;
            const Json* pItem = bObject ? pEndless->Get("item") : 0;
            const Json* pTreasure = bObject ? pEndless->Get("treasureClass") : 0;
            if (!pItem || pItem->eType != Json::String || !pTreasure || pTreasure->eType != Json::String
                || std::none_of(tMod.aMaps.begin(), tMod.aMaps.end(), [&](const Mod::Map& tMap) { return pItem->sValue == tMap.szCode; }))
                Fail(sBadEndless);
            tMod.sMapEndless = pItem->sValue;
            tMod.sMapEndlessTreasure = pTreasure->sValue;
            static const char* const aKeys[4] = {"life", "damage", "resist", "drop"};
            for (int i = 0; i < 4; ++i)
                if (const Json* pAdd = pEndless->Get(aKeys[i]))
                {
                    if (pAdd->eType != Json::Number || pAdd->fValue < 0 || pAdd->fValue > 100)
                        Fail(sBadEndless);
                    tMod.aMapPerDepth[i] = (int)pAdd->fValue;
                }
        }
    }
    if (const Json* pTeleport = tManifest.Get("reliableTeleport"))   // 0684
    {
        if (pTeleport->eType != Json::Bool)
            Fail("The mod \"" + tMod.sId + "\": \"reliableTeleport\" in manifest.json is true or false.");
        tMod.bReliableTeleport = pTeleport->bValue;
    }
    for (const char* szKey : {"showItemLevel", "showMaxSockets", "showItemTier"})
    {
        if (const Json* pShow = tManifest.Get(szKey))
        {
            if (pShow->eType != Json::Bool)
                Fail("The mod \"" + tMod.sId + "\": \"" + szKey + "\" in manifest.json is true or false.");
            (std::string(szKey) == "showItemLevel" ? tMod.bShowItemLevel : std::string(szKey) == "showItemTier" ? tMod.bShowItemTier : tMod.bShowMaxSockets) = pShow->bValue;
        }
    }
    if (const Json* pFilter = tManifest.Get("itemFilter"))   // 0672
    {
        if (pFilter->eType != Json::String || pFilter->sValue.empty() || pFilter->sValue.find("..") != std::string::npos || pFilter->sValue.find(':') != std::string::npos)
            Fail("The mod \"" + tMod.sId + "\": \"itemFilter\" in manifest.json is the path of a filter file in the mod.");
        tMod.sItemFilter = pFilter->sValue;
        std::replace(tMod.sItemFilter.begin(), tMod.sItemFilter.end(), '/', '\\');
    }
    if (const Json* pInfo = tManifest.Get("showLevelInfo"))
    {
        if (pInfo->eType != Json::Bool)
            Fail("The mod \"" + tMod.sId + "\": \"showLevelInfo\" in manifest.json is true or false.");
        tMod.bShowLevelInfo = pInfo->bValue;
    }
    struct { const char* szKey; bool* pField; } aGameplayFlags[] = {
        { "quickCast", &tMod.bQuickCast },
        { "autoGold", &tMod.bAutoGold },
        { "showItemsToggle", &tMod.bShowItemsToggle },
        { "autosave", &tMod.bAutosave },
        { "offlineContent", &tMod.bOfflineContent },
        { "charmInventory", &tMod.bCharmInventory },
        { "mercenaryGear", &tMod.bMercenaryGear },
        { "stashPageTabs", &tMod.bStashPageTabs },
        { "damageNumbers", &tMod.bDamageNumbers },
        { "advancedStats", &tMod.bAdvancedStats },
        { "statistics", &tMod.bStatistics },
        { "affixRanges", &tMod.bAffixRanges },
        { "monsterCounter", &tMod.bMonsterCounter },
        { "hudInfo", &tMod.bHudInfo },
        { "lastDifficulty", &tMod.bLastDifficulty },
        { "rememberToggles", &tMod.bRememberToggles },
        { "cowPortalAfterKing", &tMod.bCowPortalAfterKing },
        { "combatRebalance", &tMod.bCombatRebalance },
        { "manaBurnFix", &tMod.bManaBurnFix },
        { "bulkPoints", &tMod.bBulkPoints },
    };
    for (const auto& tFlag : aGameplayFlags)
    {
        if (const Json* pVal = tManifest.Get(tFlag.szKey))
        {
            if (pVal->eType != Json::Bool)
                Fail("The mod \"" + tMod.sId + "\": \"" + tFlag.szKey + "\" in manifest.json is true or false.");
            *tFlag.pField = pVal->bValue;
        }
    }
    if (const Json* pTerror = tManifest.Get("terrorZones"))
    {
        if (pTerror->eType != Json::Bool)
            Fail("The mod \"" + tMod.sId + "\": \"terrorZones\" in manifest.json is true or false.");
        tMod.bTerrorZones = pTerror->bValue;
    }
    if (const Json* pChronicle = tManifest.Get("chronicle"))
    {
        const std::string sBad = "The mod \"" + tMod.sId + "\": \"chronicle\" in manifest.json is {\"exclude\": {\"sets\": [set item, ...], "
            "\"uniques\": [unique item, ...]}}, by their index names.";
        if (pChronicle->eType != Json::Object)
            Fail(sBad);
        tMod.bChronicle = true;
        if (const Json* pGrail = pChronicle->Get("holyGrail"))
        {
            if (pGrail->eType != Json::Bool)
                Fail("The mod \"" + tMod.sId + "\": chronicle.holyGrail must be true or false.");
            tMod.bHolyGrail = pGrail->bValue;
        }
        if (const Json* pExclude = pChronicle->Get("exclude"))
        {
            if (pExclude->eType != Json::Object)
                Fail(sBad);
            for (int nType = 0; nType < 2; ++nType)
            {
                const Json* pList = pExclude->Get(nType ? "uniques" : "sets");
                if (!pList)
                    continue;
                if (pList->eType != Json::Array)
                    Fail(sBad);
                for (const Json& tName : pList->aItems)
                {
                    if (tName.eType != Json::String)
                        Fail(sBad);
                    tMod.aChronicleExcluded[nType].insert(tName.sValue);
                }
            }
        }
        if (const Json* pNames = pChronicle->Get("categoryNames"))
        {
            if (pNames->eType != Json::Object)
                Fail(sBad);
            for (const auto& tMember : pNames->aMembers)
                tMod.aChronicleCategoryNames[tMember.first] = tMember.second.sValue;
        }
        if (const Json* pCategories = pChronicle->Get("runewordCategories"))
        {
            if (pCategories->eType != Json::Array)
                Fail(sBad);
            for (const Json& tCategory : pCategories->aItems)
            {
                if (tCategory.eType != Json::Array || tCategory.aItems.size() != 2)
                    Fail(sBad);
                tMod.aChronicleRunewordCategories.emplace_back(tCategory.aItems[0].sValue, tCategory.aItems[1].sValue);
            }
        }
        if (const Json* pRunewords = pChronicle->Get("runewords"))
        {
            if (pRunewords->eType != Json::Object)
                Fail(sBad);
            for (const auto& tMember : pRunewords->aMembers)
            {
                std::vector<int>& aRows = tMod.aChronicleRunewords[tMember.first];
                for (const Json& tCode : tMember.second.aItems)
                    for (size_t i = 0; i < tMod.aChronicleRunewordCategories.size(); ++i)
                        if (tMod.aChronicleRunewordCategories[i].first == tCode.sValue)
                            aRows.push_back((int)i);
            }
        }
    }
    if (const Json* pLoot = tManifest.Get("lootFilter"))
    {
        const std::string sBad = "The mod \"" + tMod.sId + "\": \"lootFilter\" in manifest.json is {\"categories\": [[name, "
            "is equipment, parent row, quality filter], ...], \"types\": {type code: category}, \"items\": {item code: category}}.";
        const Json* pCategories = pLoot->eType == Json::Object ? pLoot->Get("categories") : nullptr;
        if (!pCategories || pCategories->eType != Json::Array || pCategories->aItems.empty() || pCategories->aItems.size() > 255)
            Fail(sBad);
        auto pData = std::make_shared<LootData>();
        for (const Json& tCategory : pCategories->aItems)
        {
            if (tCategory.eType != Json::Array || tCategory.aItems.size() != 4 || tCategory.aItems[0].eType != Json::String)
                Fail(sBad);
            for (int i = 1; i < 4; ++i)
                if (tCategory.aItems[i].eType != Json::Number)
                    Fail(sBad);
            pData->aCategories.push_back({tCategory.aItems[0].sValue, tCategory.aItems[1].fValue != 0,
                (int)tCategory.aItems[2].fValue, tCategory.aItems[3].fValue != 0});
        }
        for (const char* szKey : {"types", "items"})
        {
            const Json* pMap = pLoot->Get(szKey);
            if (!pMap)
                continue;
            if (pMap->eType != Json::Object)
                Fail(sBad);
            for (const auto& tMember : pMap->aMembers)
            {
                int nRow = -1;
                for (size_t i = 0; i < pData->aCategories.size(); ++i)
                    if (pData->aCategories[i].sName == tMember.second.sValue)
                        nRow = (int)i;
                if (nRow < 0)
                    Fail("The mod \"" + tMod.sId + "\": \"lootFilter\" places " + tMember.first + " in \"" + tMember.second.sValue
                        + "\", not one of its categories.");
                (std::string(szKey) == "types" ? pData->aTypes : pData->aItems)[tMember.first] = nRow;
            }
        }
        if (const Json* pPresets = pLoot->Get("presets"))
        {
            if (pPresets->eType != Json::Array)
                Fail("The mod \"" + tMod.sId + "\": \"lootFilter\"'s \"presets\" in manifest.json is an array of profiles in D2R's code.");
            for (const Json& tPreset : pPresets->aItems)
            {
                std::string sText;
                JsonWrite(tPreset, sText);
                pData->aPresets.push_back(sText);
            }
        }
        tMod.pLootFilter = pData;
    }
    if (const Json* pMode = tManifest.Get("d2rMode"))
    {
        if (pMode->eType != Json::String || (pMode->sValue != "rotw" && pMode->sValue != "expansion"))
            Fail("The mod \"" + tMod.sId + "\": \"d2rMode\" in manifest.json is \"rotw\" (D2R's Reign of the Warlock mode) or \"expansion\".");
        tMod.bRotw = pMode->sValue == "rotw";
    }
    if (const Json* pNative = tManifest.Get("native"))
    {
        const Json* pLibrary = pNative->eType == Json::Object ? pNative->Get("library") : nullptr;
        const Json* pInterface = pNative->eType == Json::Object ? pNative->Get("interface") : nullptr;
        if (!pLibrary || pLibrary->eType != Json::String || pLibrary->sValue.empty() || !pInterface || pInterface->eType != Json::Number)
            Fail("The mod \"" + tMod.sId + "\": \"native\" in manifest.json is { \"library\": the DLL inside the mod, \"interface\": the engine interface it was built for }.");
        tMod.sNativeLibrary = pLibrary->sValue;
        tMod.nNativeInterface = static_cast<int>(pInterface->fValue);
    }
    if (const Json* pConvert = tManifest.Get("convert"))
    {
        const std::string sShape = "The mod \"" + tMod.sId + "\": \"convert\" in manifest.json is { \"library\": the converter's DLL inside the mod, "
            "\"version\": letters, digits, '-', '_' and '.', \"sources\": [ { \"file\": a file it reads, \"optional\": true or false } ], "
            "\"search\": [ { \"folder\": a folder of the game's (\"\" itself) } or { \"registry\": a key under HKEY_LOCAL_MACHINE, \"value\": its value naming a folder, \"folder\": a folder in that } ] }.";
        const Json* pLibrary = pConvert->eType == Json::Object ? pConvert->Get("library") : nullptr;
        const Json* pVersion = pConvert->eType == Json::Object ? pConvert->Get("version") : nullptr;
        const Json* pSources = pConvert->eType == Json::Object ? pConvert->Get("sources") : nullptr;
        const Json* pSearch = pConvert->eType == Json::Object ? pConvert->Get("search") : nullptr;
        if (!pLibrary || pLibrary->eType != Json::String || pLibrary->sValue.empty() || !pVersion || pVersion->eType != Json::String
            || !ValidName(pVersion->sValue) || !pSources || pSources->eType != Json::Array || pSources->aItems.empty()
            || (pSearch && pSearch->eType != Json::Array))
            Fail(sShape);
        tMod.sConvertLibrary = pLibrary->sValue;
        tMod.sConvertVersion = pVersion->sValue;
        for (const Json& tSource : pSources->aItems)
        {
            const Json* pFile = tSource.eType == Json::Object ? tSource.Get("file") : nullptr;
            const Json* pOptional = tSource.eType == Json::Object ? tSource.Get("optional") : nullptr;
            if (!pFile || pFile->eType != Json::String || pFile->sValue.empty() || pFile->sValue.find_first_of("\\/:") != std::string::npos
                || (pOptional && pOptional->eType != Json::Bool))
                Fail(sShape);
            tMod.aConvertSources.push_back(Mod::ConvertSource{ pFile->sValue, pOptional && pOptional->bValue });
        }
        if (pSearch)
            for (const Json& tWhere : pSearch->aItems)
            {
                const Json* pFolder = tWhere.eType == Json::Object ? tWhere.Get("folder") : nullptr;
                const Json* pKey = tWhere.eType == Json::Object ? tWhere.Get("registry") : nullptr;
                const Json* pValue = tWhere.eType == Json::Object ? tWhere.Get("value") : nullptr;
                if ((pFolder && (pFolder->eType != Json::String || pFolder->sValue.find("..") != std::string::npos))
                    || (pKey && (pKey->eType != Json::String || !pValue || pValue->eType != Json::String)) || (!pKey && pValue)
                    || (!pFolder && !pKey))
                    Fail(sShape);
                tMod.aConvertSearch.push_back(Mod::ConvertSearch{ pKey ? pKey->sValue : std::string(), pValue ? pValue->sValue : std::string(),
                    pFolder ? pFolder->sValue : std::string() });
            }
        else
            tMod.aConvertSearch.push_back(Mod::ConvertSearch{});   // the game's folder
    }
    if (const Json* pSettings = tManifest.Get("settings"))
    {
        const std::string sShape = "The mod \"" + tMod.sId + "\": \"settings\" in manifest.json is [ { \"id\": letters, digits, '-', '_' and '.', "
            "\"name\": what the Mods screen calls it, \"about\": what it does, \"default\": \"on\" or \"off\", \"needs\": a file of its \"convert\" "
            "sources without which it is off } ], each id once.";
        if (pSettings->eType != Json::Array)
            Fail(sShape);
        for (const Json& tSetting : pSettings->aItems)
        {
            const Json* pId = tSetting.eType == Json::Object ? tSetting.Get("id") : nullptr;
            const Json* pName = tSetting.eType == Json::Object ? tSetting.Get("name") : nullptr;
            const Json* pAbout = tSetting.eType == Json::Object ? tSetting.Get("about") : nullptr;
            const Json* pDefault = tSetting.eType == Json::Object ? tSetting.Get("default") : nullptr;
            const Json* pNeeds = tSetting.eType == Json::Object ? tSetting.Get("needs") : nullptr;
            if (!pId || pId->eType != Json::String || !ValidName(pId->sValue) || !pName || pName->eType != Json::String || pName->sValue.empty()
                || (pAbout && pAbout->eType != Json::String)
                || (pDefault && (pDefault->eType != Json::String || (pDefault->sValue != "on" && pDefault->sValue != "off")))
                || (pNeeds && (pNeeds->eType != Json::String || pNeeds->sValue.empty() || pNeeds->sValue.find_first_of("\\/:") != std::string::npos)))
                Fail(sShape);
            for (const Mod::Setting& tOther : tMod.aSettings)
                if (_stricmp(tOther.sId.c_str(), pId->sValue.c_str()) == 0)
                    Fail(sShape);
            tMod.aSettings.push_back(Mod::Setting{ pId->sValue, pName->sValue, pAbout ? pAbout->sValue : std::string(),
                pNeeds ? pNeeds->sValue : std::string(), !pDefault || pDefault->sValue == "on" });
        }
    }
    if (const Json* pUiArt = tManifest.Get("uiArt"))
    {
        if (pUiArt->eType != Json::Object)
            Fail("The mod \"" + tMod.sId + "\": \"uiArt\" in manifest.json is { \"what\": \"file\", ... }.");
        for (const auto& tMember : pUiArt->aMembers)
        {
            if (tMember.second.eType != Json::String || tMember.second.sValue.empty() || (tMember.first != "charSheet" && tMember.first != "charButtons"
                && tMember.first != "controlPanel" && tMember.first != "controlBulbs" && tMember.first != "controlButtons"
                && tMember.first != "inventoryTable" && tMember.first != "questTextBox" && tMember.first != "questTextFont"
                && tMember.first != "questTextFontTable" && tMember.first != "questLog" && tMember.first != "questLogPent"
                && tMember.first != "questLogFont" && tMember.first != "questLogFontGold" && tMember.first != "questLogFontTable"
                && tMember.first != "storeBox" && tMember.first != "storeFontBlue" && tMember.first != "storeFontRed"
                && tMember.first != "storeSlider" && tMember.first != "questLogTitle" && tMember.first != "questLogClose"
                && (tMember.first.compare(0, 7, "picture") != 0 || tMember.first.size() > 15)))
                Fail("The mod \"" + tMod.sId + "\": \"uiArt\" has \"" + tMember.first + "\"; its art is charSheet, charButtons, controlPanel, controlBulbs, controlButtons, questTextBox, questTextFont, questLog, questLogPent, questLogFont, questLogFontGold, storeBox, storeFontBlue, storeFontRed and storeSlider (file names), inventoryTable, questTextFontTable and questLogFontTable (tables in the mod), and questLogTitle and questLogClose (string keys), and pictures for QuestPicture (keys starting \"picture\", at most 15 characters; file names).");
            tMod.aUiArt[tMember.first] = tMember.second.sValue;
        }
    }
    if (const Json* pCinematics = tManifest.Get("cinematics"))   // 0169
    {
        const auto Bad = [&]() { Fail("The mod \"" + tMod.sId + "\": \"cinematics\" in manifest.json is { \"name\": [ \"the movie's file\", ... ], ... }."); };
        if (pCinematics->eType != Json::Object)
            Bad();
        for (const auto& tMember : pCinematics->aMembers)
        {
            // [ movies ], or (0171) { "title": a string key, the menu's name for it, "movies": [ movies ] }
            const Json* pMovies = &tMember.second;
            std::string sTitle;
            if (tMember.second.eType == Json::Object)
            {
                const Json* pTitle = tMember.second.Get("title");
                pMovies = tMember.second.Get("movies");
                if (pTitle && (pTitle->eType != Json::String || pTitle->sValue.empty()))
                    Bad();
                sTitle = pTitle ? pTitle->sValue : std::string();
            }
            if (tMember.first.empty() || !pMovies || pMovies->eType != Json::Array || pMovies->aItems.empty())
                Bad();
            std::vector<std::string> aMovies;
            for (const Json& tMovie : pMovies->aItems)
            {
                if (tMovie.eType != Json::String || tMovie.sValue.empty() || tMovie.sValue.size() >= 0x100)
                    Bad();
                aMovies.push_back(tMovie.sValue);
            }
            tMod.aCinematics.emplace_back(tMember.first, aMovies);
            tMod.aCinematicTitles.push_back(sTitle);
        }
    }
    if (const Json* pTab = tManifest.Get("cinematicsTab"))   // 0171
    {
        if (pTab->eType != Json::String || pTab->sValue.empty())
            Fail("The mod \"" + tMod.sId + "\": \"cinematicsTab\" in manifest.json is a string key, the tab's name.");
        tMod.sCinematicsTab = pTab->sValue;
    }
    if (const Json* pWaypoints = tManifest.Get("waypoints"))   // 0524
    {
        const std::string sWhat = "The mod \"" + tMod.sId + "\": \"waypoints\" in manifest.json has an \"act\", 1 to 5, and \"levels\", one to nine of them by their levels.txt Names.";
        const Json* pAct = pWaypoints->eType == Json::Object ? pWaypoints->Get("act") : nullptr;
        const Json* pLevels = pWaypoints->eType == Json::Object ? pWaypoints->Get("levels") : nullptr;
        if (!pAct || pAct->eType != Json::Number || pAct->fValue < 1 || pAct->fValue > 5 || !pLevels || pLevels->eType != Json::Array || pLevels->aItems.empty() || pLevels->aItems.size() > 9)
            Fail(sWhat);
        tMod.nWaypointAct = (int)pAct->fValue - 1;
        for (const Json& tItem : pLevels->aItems)
        {
            if (tItem.eType != Json::String || tItem.sValue.empty())
                Fail(sWhat);
            tMod.aWaypoints.push_back(tItem.sValue);
        }
    }
    if (const Json* pDiablo = tManifest.Get("diabloIn"))   // 0520
    {
        if (pDiablo->eType != Json::String || pDiablo->sValue.empty())
            Fail("The mod \"" + tMod.sId + "\": \"diabloIn\" in manifest.json is a level, by its levels.txt Name.");
        tMod.sDiabloIn = pDiablo->sValue;
    }
    if (const Json* pStone = tManifest.Get("diabloStone"))   // 0521
    {
        if (pStone->eType != Json::String || pStone->sValue.size() < 3 || pStone->sValue.size() > 4)
            Fail("The mod \"" + tMod.sId + "\": \"diabloStone\" in manifest.json is an item's code, of misc.txt.");
        tMod.sDiabloStone = pStone->sValue;
    }
    if (const Json* pQuests = tManifest.Get("questLog"))   // 0511
    {
        const auto Text = [](const Json* p) { return p && p->eType == Json::String && !p->sValue.empty() && p->sValue.size() < 64; };
        const auto Whole = [](const Json* p, int nMin, int nMax) {
            return p && p->eType == Json::Number && p->fValue >= nMin && p->fValue <= nMax && p->fValue == (int)p->fValue; };
        if (pQuests->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"questLog\" in manifest.json is a list.");
        for (const Json& tItem : pQuests->aItems)
        {
            const auto Get = [&](const char* szKey) { return tItem.eType == Json::Object ? tItem.Get(szKey) : nullptr; };
            const bool bShipped = Get("quest") != nullptr;
            if (!Whole(Get("act"), 1, 5) || !Whole(Get("slot"), 1, 6)
                || (bShipped ? !Text(Get("quest")) : !Text(Get("id")) || !Text(Get("icon")) || !Text(Get("title"))))
                Fail("The mod \"" + tMod.sId + "\": each \"questLog\" entry has an \"act\" (1 to 5) and a \"slot\" (1 to 6), and an "
                     "\"id\", an \"icon\" and a \"title\" (a string key), or a shipped \"quest\" (its picture's name, a1q1 to a5q6).");
            ModPanelQuest tQuest;
            tQuest.nAct = (int)Get("act")->fValue;
            tQuest.nSlot = (int)Get("slot")->fValue;
            if (bShipped)
                tQuest.sShipped = Lower(Get("quest")->sValue);
            else
            {
                tQuest.sId = Get("id")->sValue;
                tQuest.sIcon = Get("icon")->sValue;
                tQuest.sTitle = Get("title")->sValue;
            }
            tMod.aPanelQuests.push_back(tQuest);
        }
    }
    if (const Json* pMazes = tManifest.Get("mazePieces"))   // 0514
    {
        const std::string sWho = "The mod \"" + tMod.sId + "\": \"mazePieces\"";
        if (pMazes->eType != Json::Array)
            Fail(sWho + " in manifest.json is a list.");
        for (const Json& tItem : pMazes->aItems)
        {
            const auto Of = [&tItem](const char* szName, int eType) -> const Json* {
                const Json* p = tItem.eType == Json::Object ? tItem.Get(szName) : nullptr;
                return p && (int)p->eType == eType ? p : nullptr; };
            static const char* const aszSides[4] = { "west", "north", "east", "south" };   // as the maze code numbers them
            const Json* pLevel = Of("level", Json::String);
            const Json* pPiece = Of("piece", Json::String);
            const Json* pSide = Of("side", Json::String);
            ModMazePiece tPiece;
            int nSide = 0;
            while (pSide && nSide < 4 && pSide->sValue != aszSides[nSide])
                ++nSide;
            if (!pLevel || !pPiece || !pSide || nSide == 4)
                Fail(sWho + ": each has a \"level\" (levels.txt Name), a \"piece\" (lvlprest.txt Name) and a \"side\": north, east, south or west.");
            tPiece.sLevel = pLevel->sValue;
            tPiece.sPiece = pPiece->sValue;
            tPiece.nSide = nSide;
            if (const Json* pFar = tItem.Get("wayOut"))
            {
                if (pFar->eType != Json::Bool)
                    Fail(sWho + ": \"wayOut\" is true or false.");
                tPiece.bFar = pFar->bValue;
            }
            if (const Json* pWayIn = tItem.Get("wayIn"))   // 0524
            {
                if (pWayIn->eType != Json::Bool || (pWayIn->bValue && tPiece.bFar))
                    Fail(sWho + ": \"wayIn\" is true or false, for a piece that is no \"wayOut\".");
                tPiece.bWayIn = pWayIn->bValue;
            }
            if (const Json* pThen = tItem.Get("then"))   // 0516
            {
                if (pThen->eType != Json::Array || pThen->aItems.empty() || pThen->aItems.size() > 8)
                    Fail(sWho + ": \"then\" is a list of 1 to 8 lvlprest.txt Names.");
                for (const Json& tNext : pThen->aItems)
                {
                    if (tNext.eType != Json::String)
                        Fail(sWho + ": \"then\" is a list of 1 to 8 lvlprest.txt Names.");
                    tPiece.aThen.push_back(tNext.sValue);
                }
            }
            if (const Json* pFill = tItem.Get("fill"))
            {
                if (pFill->eType != Json::Number || pFill->fValue < 1 || pFill->fValue > 65535)
                    Fail(sWho + ": \"fill\" is a lvlprest.txt Def.");
                tPiece.nFill = (int)pFill->fValue;
            }
            tMod.aMazePieces.push_back(tPiece);
        }
    }
    if (const Json* pRooms = tManifest.Get("mazeRooms"))   // 0518
    {
        if (pRooms->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"mazeRooms\" in manifest.json is a list.");
        for (const Json& tItem : pRooms->aItems)
        {
            const Json* pLevel = tItem.eType == Json::Object ? tItem.Get("level") : nullptr;
            const Json* pNames = tItem.eType == Json::Object ? tItem.Get("rooms") : nullptr;
            if (!pLevel || pLevel->eType != Json::String || !pNames || pNames->eType != Json::String)
                Fail("The mod \"" + tMod.sId + "\": \"mazeRooms\": each has a \"level\" (levels.txt Name) and \"rooms\", what the lvlprest.txt Names of its 15 rooms start with.");
            const Json* pFill = tItem.Get("fill");
            if (pFill && (pFill->eType != Json::Number || pFill->fValue < 1 || pFill->fValue > 65535))
                Fail("The mod \"" + tMod.sId + "\": \"mazeRooms\": \"fill\" is a lvlprest.txt Def.");
            tMod.aMazeRooms.push_back({ pLevel->sValue, pNames->sValue, pFill ? (int)pFill->fValue : 0 });
        }
    }
    if (const Json* pInsets = tManifest.Get("insets"))   // 0512
    {
        const std::string sWho = "The mod \"" + tMod.sId + "\": \"insets\"";
        // the whole numbers of a list of nEach-number rows (nEach 0: of a list of numbers), each nMin to nMax
        const auto Rows = [&sWho](const Json* p, int nEach, int nMin, int nMax, const char* szWhat) {
            std::vector<int> aOut;
            const auto Add = [&](const Json& t) {
                if (t.eType != Json::Number || t.fValue < nMin || t.fValue > nMax || t.fValue != (int)t.fValue)
                    Fail(sWho + ": " + szWhat);
                aOut.push_back((int)t.fValue); };
            if (!p || p->eType != Json::Array)
                Fail(sWho + ": " + szWhat);
            for (const Json& tRow : p->aItems)
            {
                if (!nEach)
                {
                    Add(tRow);
                    continue;
                }
                if (tRow.eType != Json::Array || (int)tRow.aItems.size() != nEach)
                    Fail(sWho + ": " + szWhat);
                for (const Json& tNumber : tRow.aItems)
                    Add(tNumber);
            }
            return aOut; };
        if (pInsets->eType != Json::Array)
            Fail(sWho + " in manifest.json is a list.");
        for (const Json& tItem : pInsets->aItems)
        {
            const Json* pLevel = tItem.eType == Json::Object ? tItem.Get("level") : nullptr;
            const Json* pIn = tItem.eType == Json::Object ? tItem.Get("in") : nullptr;
            if (!pLevel || pLevel->eType != Json::String || !pIn || pIn->eType != Json::String)
                Fail(sWho + ": each has a \"level\" and the level it stands \"in\" (levels.txt Names).");
            ModInset tInset;
            tInset.sLevel = pLevel->sValue;
            tInset.sIn = pIn->sValue;
            const std::vector<int> aAt = Rows(tItem.Get("at"), 0, 1, 30, "\"at\" is [x, y], the cell of its corner, 1 to 30.");
            const Json* pPieces = tItem.Get("pieces");
            const size_t nAcross = pPieces && pPieces->eType == Json::Array && !pPieces->aItems.empty() ? pPieces->aItems[0].aItems.size() : 0;
            if (aAt.size() != 2 || nAcross < 1 || nAcross > 9 || pPieces->aItems.size() > 9)
                Fail(sWho + ": \"at\" is a cell [x, y], and \"pieces\" rows of 24 x 24 lvlprest.txt Defs, 0 for none, 9 x 9 at most.");
            tInset.nX = aAt[0];
            tInset.nY = aAt[1];
            tInset.aPieces = Rows(pPieces, (int)nAcross, 0, 65535, "\"pieces\" is rows of as many lvlprest.txt Defs each, 0 for none.");
            tInset.nWide = 3 * (int)nAcross;
            tInset.nHigh = 3 * (int)pPieces->aItems.size();
            tInset.aCells.resize(tInset.nWide * tInset.nHigh);
            for (int i = 0; i < (int)tInset.aCells.size(); ++i)
                tInset.aCells[i] = tInset.aPieces[i / tInset.nWide / 3 * nAcross + i % tInset.nWide / 3] != 0;
            if (tItem.Get("leave"))
            {
                const std::vector<int> aLeave = Rows(tItem.Get("leave"), 2, 0, 26, "\"leave\" is a list of cells [x, y] given back to the level around it.");
                for (size_t i = 0; i < aLeave.size(); i += 2)
                    if (aLeave[i] < tInset.nWide && aLeave[i + 1] < tInset.nHigh)
                        tInset.aCells[aLeave[i + 1] * tInset.nWide + aLeave[i]] = 0;
            }
            const std::vector<int> aGate = Rows(tItem.Get("gate"), 0, 0, 26, "\"gate\" is the cell [x, y] by which it is entered.");
            if (aGate.size() != 2 || aGate[0] >= tInset.nWide || aGate[1] >= tInset.nHigh || !tInset.aCells[aGate[1] * tInset.nWide + aGate[0]])
                Fail(sWho + ": \"gate\" is one of the inner level's own cells.");
            tInset.nGateX = aGate[0];
            tInset.nGateY = aGate[1];
            if (tItem.Get("plaza"))
                tInset.aPlaza = Rows(tItem.Get("plaza"), 2, -1, 27, "\"plaza\" is a list of cells [x, y] of the level around it, kept open.");
            if (const Json* pRuins = tItem.Get("ruins"))
            {
                if (pRuins->eType != Json::Number || pRuins->fValue < 1 || pRuins->fValue > 16 || pRuins->fValue != (int)pRuins->fValue)
                    Fail(sWho + ": \"ruins\" is how many times over the level around it has its ruins, 1 to 16.");
                tInset.nRuins = (int)pRuins->fValue;
            }
            if (const Json* pLava = tItem.Get("noLava"))
            {
                if (pLava->eType != Json::Object)
                    Fail(sWho + ": \"noLava\" is { \"keep\": [x, y, radius], \"earth\": [[x, y, width, height], ...] }, in tiles.");
                tInset.bNoLava = true;
                if (pLava->Get("keep"))
                {
                    const std::vector<int> aKeep = Rows(pLava->Get("keep"), 0, 0, 255, "\"keep\" is [x, y, radius], in tiles.");
                    if (aKeep.size() != 3)
                        Fail(sWho + ": \"keep\" is [x, y, radius], in tiles.");
                    std::copy(aKeep.begin(), aKeep.end(), tInset.aKeep);
                }
                if (pLava->Get("earth"))
                    tInset.aEarth = Rows(pLava->Get("earth"), 4, 0, 255, "\"earth\" is a list of [x, y, width, height], in tiles.");
            }
            if (const Json* pWalls = tItem.Get("walls"))
            {
                const std::vector<int> aSets = pWalls->eType == Json::Object
                    ? Rows(pWalls->Get("tileSets"), 0, 0, 0x7FFFFFFF, "\"walls\" has \"tileSets\": [the outer level's, the inner one's], as Dt1Mask.") : std::vector<int>();
                if (aSets.size() != 2)
                    Fail(sWho + ": \"walls\" has \"tileSets\", two Dt1Masks, and \"tiles\".");
                tInset.nOuterSets = aSets[0];
                tInset.nInnerSets = aSets[1];
                tInset.aWalls = Rows(pWalls->Get("tiles"), 5, 0, 255, "\"walls\"'s \"tiles\" is a list of [x, y, orientation, style, sequence], x and y in tiles.");
            }
            if (tItem.Get("floors"))   // 0513
                tInset.aFloors = Rows(tItem.Get("floors"), 4, 0, 255, "\"floors\" is a list of [x, y, style, sequence], x and y in tiles.");
            tMod.aInsets.push_back(tInset);
        }
    }
    if (const Json* pFixtures = tManifest.Get("fixtures"))   // 0500
    {
        const auto Text = [](const Json* p) { return p && p->eType == Json::String && !p->sValue.empty(); };
        const auto Whole = [](const Json* p, int nMin, int nMax) {
            return p && p->eType == Json::Number && p->fValue >= nMin && p->fValue <= nMax && p->fValue == (int)p->fValue; };
        if (pFixtures->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"fixtures\" in manifest.json is a list.");
        for (const Json& tItem : pFixtures->aItems)
        {
            const Json* pId = tItem.eType == Json::Object ? tItem.Get("id") : nullptr;
            const Json* pLevel = tItem.eType == Json::Object ? tItem.Get("level") : nullptr;
            if (!Text(pId) || !Text(pLevel))
                Fail("The mod \"" + tMod.sId + "\": each \"fixtures\" entry has an \"id\" and a \"level\" (a levels.txt Name).");
            const std::string sWho = "The mod \"" + tMod.sId + "\": the fixture \"" + pId->sValue + "\"";
            ModFixture tFixture;
            tFixture.sId = pId->sValue;
            tFixture.sLevel = pLevel->sValue;
            const Json* pPieces = tItem.Get("pieces");
            const Json* pAt = tItem.Get("at");
            if (!pPieces && !pAt)
                Fail(sWho + " needs \"pieces\" to stand in, \"at\" a spot, or both (a spot in the piece).");
            if (pPieces)
            {
                if (pPieces->eType != Json::Array || pPieces->aItems.empty())
                    Fail(sWho + "'s \"pieces\" is a list of lvlprest.txt Defs.");
                for (const Json& tPiece : pPieces->aItems)
                {
                    if (Text(&tPiece))   // 0516
                    {
                        tFixture.aPieceNames.push_back(tPiece.sValue);
                        continue;
                    }
                    if (!Whole(&tPiece, 1, 65535))
                        Fail(sWho + "'s \"pieces\" is a list of lvlprest.txt Defs or Names.");
                    tFixture.aPieces.push_back((int)tPiece.fValue);
                }
            }
            if (pAt && !pPieces && pAt->eType == Json::Array && !pAt->aItems.empty() && pAt->aItems[0].eType == Json::Array)   // 0540
            {
                for (const Json& tAt : pAt->aItems)
                {
                    if (tAt.eType != Json::Array || tAt.aItems.size() != 2 || !Whole(&tAt.aItems[0], 0, 4095) || !Whole(&tAt.aItems[1], 0, 4095))
                        Fail(sWho + "'s \"at\" is [x, y], or a list of them, one per map of its level.");
                    tFixture.aAt.push_back((int)tAt.aItems[0].fValue);
                    tFixture.aAt.push_back((int)tAt.aItems[1].fValue);
                }
                tFixture.nX = tFixture.aAt[0];
                tFixture.nY = tFixture.aAt[1];
            }
            else if (pAt)
            {
                if (pAt->eType != Json::Array || pAt->aItems.size() != 2 || !Whole(&pAt->aItems[0], 0, 4095) || !Whole(&pAt->aItems[1], 0, 4095))
                    Fail(sWho + "'s \"at\" is [x, y], in sub-tiles from the level's corner, or from its piece's.");
                tFixture.nX = (int)pAt->aItems[0].fValue;
                tFixture.nY = (int)pAt->aItems[1].fValue;
            }
            if (const Json* pFarthest = tItem.Get("farthest"))
            {
                if (pFarthest->eType != Json::Bool || !pPieces)
                    Fail(sWho + "'s \"farthest\" is true or false, for a fixture with \"pieces\".");
                tFixture.bFarthest = pFarthest->bValue;
            }
            if (const Json* pExact = tItem.Get("exact"))   // 0523
            {
                if (pExact->eType != Json::Bool || !pAt)
                    Fail(sWho + "'s \"exact\" is true or false, for a fixture with \"at\".");
                tFixture.bExact = pExact->bValue;
            }
            if (const Json* pNear = tItem.Get("near"))   // 0513
            {
                if (!Whole(pNear, 1, 65535) || !pPieces)
                    Fail(sWho + "'s \"near\" is the lvlprest.txt Def of a piece, for a fixture with \"pieces\".");
                tFixture.nNear = (int)pNear->fValue;
            }
            if (const Json* pNth = tItem.Get("nth"))
            {
                if (!Whole(pNth, 0, 255))
                    Fail(sWho + "'s \"nth\" is a whole number from 0.");
                tFixture.nNth = (int)pNth->fValue;
            }
            for (const auto& tWhat : { std::make_pair("object", &tFixture.sObject), std::make_pair("monster", &tFixture.sMonster),
                                       std::make_pair("ask", &tFixture.sAsk), std::make_pair("state", &tFixture.sState) })
                if (const Json* pWhat = tItem.Get(tWhat.first))
                {
                    if (!Text(pWhat))
                        Fail(sWho + "'s \"" + tWhat.first + "\" is a name.");
                    *tWhat.second = pWhat->sValue;
                }
            if (const Json* pGuards = tItem.Get("guards"))
            {
                const Json* pMonster = pGuards->eType == Json::Object ? pGuards->Get("monster") : nullptr;
                const Json* pSuper = pGuards->eType == Json::Object ? pGuards->Get("superUnique") : nullptr;
                const Json* pCount = pGuards->eType == Json::Object ? pGuards->Get("count") : nullptr;
                const Json* pPacks = pGuards->eType == Json::Object ? pGuards->Get("packs") : nullptr;
                if (Text(pMonster) == Text(pSuper) || (Text(pMonster) && !Whole(pCount, 1, 16)) || (pPacks && !Whole(pPacks, 1, 16)))
                    Fail(sWho + "'s \"guards\" is { \"monster\": a monstats Id, \"count\": 1 to 16, \"packs\": 1 to 16 } or { \"superUnique\": a superuniques.txt name }.");
                if (Text(pMonster))
                    tFixture.sGuard = pMonster->sValue;
                else
                    tFixture.sGuardSuper = pSuper->sValue;
                tFixture.nGuards = pCount ? (int)pCount->fValue : 1;
                tFixture.nPacks = pPacks ? (int)pPacks->fValue : 1;
            }
            if (tFixture.sObject.empty() && tFixture.sMonster.empty() && tFixture.nGuards == 0)
                Fail(sWho + " puts nothing there: it needs an \"object\", a \"monster\" or \"guards\".");
            tMod.aFixtures.push_back(tFixture);
        }
    }
    if (const Json* pMenus = tManifest.Get("npcMenus"))   // 0540
    {
        const char* szForm = "\": \"npcMenus\" in manifest.json is a list of { \"npc\": a monstats.txt Id, \"rows\": one to four of { \"text\": a string key, "
            "\"goldPerLevelSquared\": the price it shows, \"ask\": three string keys (a question, yes, no), \"list\": true or false } }.";
        if (pMenus->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + szForm);
        for (const Json& tItem : pMenus->aItems)
        {
            const Json* pNpc = tItem.eType == Json::Object ? tItem.Get("npc") : nullptr;
            const Json* pRows = tItem.eType == Json::Object ? tItem.Get("rows") : nullptr;
            if (!pNpc || pNpc->eType != Json::String || pNpc->sValue.empty() || !pRows || pRows->eType != Json::Array || pRows->aItems.empty() || pRows->aItems.size() > 4)
                Fail("The mod \"" + tMod.sId + szForm);
            ModNpcMenu tMenu;
            tMenu.sNpc = pNpc->sValue;
            for (const Json& tRow : pRows->aItems)
            {
                const Json* pText = tRow.eType == Json::Object ? tRow.Get("text") : nullptr;
                const Json* pGold = tRow.eType == Json::Object ? tRow.Get("goldPerLevelSquared") : nullptr;
                const Json* pAsk = tRow.eType == Json::Object ? tRow.Get("ask") : nullptr;
                if (!pText || pText->eType != Json::String || pText->sValue.empty() || (pGold && (pGold->eType != Json::Number || pGold->fValue < 0 || pGold->fValue > 100000))
                    || (pAsk && (pAsk->eType != Json::Array || pAsk->aItems.size() != 3)))
                    Fail("The mod \"" + tMod.sId + szForm);
                ModNpcMenuRow tOut;
                tOut.aStrings[0] = pText->sValue;
                tOut.nPerLevelSquared = pGold ? (int)pGold->fValue : 0;
                if (const Json* pList = tRow.Get("list"))
                {
                    if (pList->eType != Json::Bool)
                        Fail("The mod \"" + tMod.sId + szForm);
                    tOut.bList = pList->bValue;
                }
                for (int i = 0; pAsk && i < 3; ++i)
                {
                    if (pAsk->aItems[i].eType != Json::String || pAsk->aItems[i].sValue.empty())
                        Fail("The mod \"" + tMod.sId + szForm);
                    tOut.aStrings[i + 1] = pAsk->aItems[i].sValue;
                }
                tMenu.aRows.push_back(tOut);
            }
            tMod.aNpcMenus.push_back(tMenu);
        }
    }
    if (const Json* pRechargers = tManifest.Get("rechargers"))   // 0539
    {
        const char* szForm = "\": \"rechargers\" in manifest.json is a list of { \"npc\": a monstats.txt Id, \"perSkillLevelSquared\" and \"perItemLevel\": gold a charge, "
            "\"rarity\": { \"magic\", \"set\", \"rare\", \"unique\", \"crafted\", \"tempered\", \"runeword\": times that }, \"strings\": four string keys (the button, all, the price, the question) }.";
        const auto Number = [](const Json* p, double fMost) { return p && p->eType == Json::Number && p->fValue >= 0 && p->fValue <= fMost; };
        if (pRechargers->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + szForm);
        for (const Json& tItem : pRechargers->aItems)
        {
            const Json* pNpc = tItem.eType == Json::Object ? tItem.Get("npc") : nullptr;
            const Json* pStrings = tItem.eType == Json::Object ? tItem.Get("strings") : nullptr;
            if (!pNpc || pNpc->eType != Json::String || pNpc->sValue.empty() || !Number(tItem.Get("perSkillLevelSquared"), 100000) || !Number(tItem.Get("perItemLevel"), 100000)
                || !pStrings || pStrings->eType != Json::Array || pStrings->aItems.size() != 4)
                Fail("The mod \"" + tMod.sId + szForm);
            ModRecharger tRecharger;
            tRecharger.sNpc = pNpc->sValue;
            tRecharger.fSkill = tItem.Get("perSkillLevelSquared")->fValue;
            tRecharger.fItem = tItem.Get("perItemLevel")->fValue;
            for (int i = 0; i < 4; ++i)
            {
                if (pStrings->aItems[i].eType != Json::String || pStrings->aItems[i].sValue.empty())
                    Fail("The mod \"" + tMod.sId + szForm);
                tRecharger.aStrings[i] = pStrings->aItems[i].sValue;
            }
            if (const Json* pRarity = tItem.Get("rarity"))
            {
                static const struct { const char* szName; int nQuality; } aNames[] = { { "magic", 4 }, { "set", 5 }, { "rare", 6 }, { "unique", 7 }, { "crafted", 8 }, { "tempered", 9 }, { "runeword", -1 } };
                if (pRarity->eType != Json::Object)
                    Fail("The mod \"" + tMod.sId + szForm);
                for (const auto& tName : aNames)
                    if (const Json* pTimes = pRarity->Get(tName.szName))
                    {
                        if (!Number(pTimes, 1000))
                            Fail("The mod \"" + tMod.sId + szForm);
                        (tName.nQuality < 0 ? tRecharger.nRuneword : tRecharger.aPercent[tName.nQuality]) = (int)(pTimes->fValue * 100 + 0.5);
                    }
            }
            tMod.aRechargers.push_back(tRecharger);
        }
    }
    if (const Json* pEffects = tManifest.Get("itemEffects"))   // 0506
    {
        const Json* pStat = pEffects->eType == Json::Object ? pEffects->Get("stat") : nullptr;
        const Json* pStrings = pEffects->eType == Json::Object ? pEffects->Get("strings") : nullptr;
        const Json* pOnce = pEffects->eType == Json::Object ? pEffects->Get("once") : nullptr;
        const Json* pColor = pEffects->eType == Json::Object ? pEffects->Get("temperedColor") : nullptr;
        if (!pStat || pStat->eType != Json::String || pStat->sValue.empty() || !pStrings || pStrings->eType != Json::String
            || pStrings->sValue.empty() || (pOnce && pOnce->eType != Json::Bool)
            || (pColor && (pColor->eType != Json::Number || pColor->fValue < 1 || pColor->fValue > 12)))
            Fail("The mod \"" + tMod.sId + "\": \"itemEffects\" in manifest.json is { \"stat\": an itemstatcost.txt Stat, \"strings\": what its string keys start with, \"once\": true or false, \"temperedColor\": 1 to 12 }.");
        tMod.sEffectStat = pStat->sValue;
        tMod.sEffectStrings = pStrings->sValue;
        tMod.bEffectOnce = pOnce && pOnce->bValue;
        tMod.nTemperedColor = pColor ? (int)pColor->fValue : 0;
    }
    if (const Json* pAliases = tManifest.Get("fileAliases"))   // 0501
    {
        if (pAliases->eType != Json::Object)
            Fail("The mod \"" + tMod.sId + "\": \"fileAliases\" in manifest.json is { a game path: the game's file read for it }.");
        for (const auto& tAlias : pAliases->aMembers)
        {
            if (tAlias.second.eType != Json::String || tAlias.first.empty() || tAlias.second.sValue.empty())
                Fail("The mod \"" + tMod.sId + "\": \"fileAliases\" in manifest.json is { a game path: the game's file read for it }.");
            const auto Path = [](std::string sPath) { for (char& c : sPath) if (c == '/') c = '\\'; return sPath; };
            tMod.aFileAliases[Lower(Path(tAlias.first))] = Path(tAlias.second.sValue);
        }
    }
    if (const Json* pPlaces = tManifest.Get("places"))
    {
        if (pPlaces->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"places\" in manifest.json is a list.");
        for (const Json& tItem : pPlaces->aItems)
        {
            const Json* pLevel = tItem.eType == Json::Object ? tItem.Get("level") : nullptr;
            const Json* pFrom = tItem.eType == Json::Object ? tItem.Get("from") : nullptr;
            const Json* pTown = tItem.eType == Json::Object ? tItem.Get("town") : nullptr;
            const Json* pWay = tItem.eType == Json::Object ? tItem.Get("way") : nullptr;
            if (!pLevel || pLevel->eType != Json::String || pLevel->sValue.empty() || (pFrom && pFrom->eType != Json::String)
                || (pTown && pTown->eType != Json::Bool) || (pWay && (pWay->eType != Json::String || pWay->sValue != "portal")))
                Fail("The mod \"" + tMod.sId + "\": each \"places\" entry is { \"level\": its levels.txt Name, \"from\": the level its way in stands in, \"way\": \"portal\", \"town\": true or false }.");
            ModPlace tPlace;
            tPlace.sLevel = pLevel->sValue;
            tPlace.sFrom = pFrom ? pFrom->sValue : std::string();
            tPlace.bTown = pTown && pTown->bValue;
            if (const Json* pFromOpen = tItem.Get("fromOpen"))
            {
                if (pFromOpen->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"fromOpen\" that isn't true or false.");
                tPlace.bFromShut = !pFromOpen->bValue;
            }
            if (const Json* pUi = tItem.Get("ui"))
            {
                if (pUi->eType != Json::String || pUi->sValue != "diablo")
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"ui\" that isn't \"diablo\".");
                tPlace.bDiabloUi = true;
            }
            if (const Json* pExitsAs = tItem.Get("exitsAs"))
            {
                if (pExitsAs->eType != Json::String || (pExitsAs->sValue != "stairs" && pExitsAs->sValue != "portals"))
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has an \"exitsAs\" that isn't \"stairs\" or \"portals\".");
                tPlace.bExitsAsStairs = pExitsAs->sValue == "stairs";
            }
            if (const Json* pGlow = tItem.Get("lavaGlow"))   // 0508
            {
                if (pGlow->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"lavaGlow\" that isn't true or false.");
                tPlace.bDarkLava = !pGlow->bValue;
            }
            if (const Json* pLight = tItem.Get("playerLight"))
            {
                if (pLight->eType != Json::Number || pLight->fValue < 1 || pLight->fValue > 15 || pLight->fValue != (int)pLight->fValue)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"playerLight\" that isn't a whole number of squares from 1 to 15.");
                tPlace.nPlayerLight = (int)pLight->fValue;
            }
            if (const Json* pThrough = tItem.Get("lightThroughWalls"))   // 0353
            {
                if (pThrough->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"lightThroughWalls\" that isn't true or false.");
                tPlace.bLightThroughWalls = pThrough->bValue;
            }
            if (const Json* pBrightest = tItem.Get("brightestLight"))
            {
                if (pBrightest->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"brightestLight\" that isn't true or false.");
                tPlace.bBrightestLight = pBrightest->bValue;
            }
            if (const Json* pUnlit = tItem.Get("unlitMissiles"))   // 0352
            {
                if (pUnlit->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has an \"unlitMissiles\" that isn't true or false.");
                tPlace.bUnlitMissiles = pUnlit->bValue;
            }
            if (const Json* pEnter = tItem.Get("onEnter"))
            {
                if (pEnter->eType != Json::String || pEnter->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has an \"onEnter\" that isn't a behaviour's name.");
                tPlace.sOnEnter = pEnter->sValue;
            }
            if (const Json* pD1 = tItem.Get("d1"))
            {
                const Json* pMap = pD1->eType == Json::Object ? pD1->Get("map") : nullptr;
                const Json* pGenerate = pD1->eType == Json::Object ? pD1->Get("generate") : nullptr;
                const Json* pParam = pD1->eType == Json::Object ? pD1->Get("param") : nullptr;
                const Json* pFloors = pD1->eType == Json::Object ? pD1->Get("floors") : nullptr;
                const Json* pPillars = pD1->eType == Json::Object ? pD1->Get("pillars") : nullptr;
                if (!pMap == !pGenerate || (pMap && pMap->eType != Json::String) || (pGenerate && (pGenerate->eType != Json::String || pGenerate->sValue.empty()))
                    || (pParam && pParam->eType != Json::String) || !pFloors || pFloors->eType != Json::String || !pPillars || pPillars->eType != Json::String)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"d1\" that isn't { \"map\": its .d1lvl or \"generate\": a level.generate behaviour, \"floors\": ..., \"pillars\": ... }.");
                if (pMap)
                    tPlace.sD1Map = pMap->sValue;
                else
                {
                    tPlace.sD1Generate = pGenerate->sValue;
                    tPlace.sD1Param = pParam ? pParam->sValue : std::string();
                }
                tPlace.sD1Floors = pFloors->sValue;
                tPlace.sD1Pillars = pPillars->sValue;
                if (const Json* pAutomap = pD1->Get("automap"))
                {
                    if (pAutomap->eType != Json::String || pAutomap->sValue.empty())
                        Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"d1\" \"automap\" that isn't a behaviour's name.");
                    tPlace.sD1Automap = pAutomap->sValue;
                }
                if (const Json* pShade = pD1->Get("light"))
                {
                    const std::string sShade = pShade->eType == Json::String ? pShade->sValue : std::string();
                    tPlace.nD1Light = sShade == "diablo" ? 1 : sShade == "hell" ? 2 : 0;
                    if (!tPlace.nD1Light)
                        Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"d1\" \"light\" that isn't \"diablo\" or \"hell\".");
                }
                if (const Json* pArches = pD1->Get("arches"))
                {
                    const auto Bad = [&]() { Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"d1\" \"arches\" that isn't { \"cels\": a file name, \"at\": a list of [pillar, x, y, frame] }."); };
                    const Json* pCels = pArches->eType == Json::Object ? pArches->Get("cels") : nullptr;
                    const Json* pAt = pArches->eType == Json::Object ? pArches->Get("at") : nullptr;
                    if (!pCels || pCels->eType != Json::String || pCels->sValue.empty() || !pAt || pAt->eType != Json::Array || pAt->aItems.size() > 256)
                        Bad();
                    tPlace.sD1Arches = pCels->sValue;
                    for (const Json& tRule : pAt->aItems)
                    {
                        if (tRule.eType != Json::Array || tRule.aItems.size() != 4)
                            Bad();
                        for (int i = 0; i < 4; ++i)
                        {
                            const Json& tValue = tRule.aItems[i];
                            const int nLow = i == 1 || i == 2 ? -8 : 0, nHigh = i == 1 || i == 2 ? 8 : i == 3 ? 255 : 32767;
                            if (tValue.eType != Json::Number || tValue.fValue < nLow || tValue.fValue > nHigh || tValue.fValue != (int)tValue.fValue)
                                Bad();
                            tPlace.aD1ArchRules.push_back(static_cast<short>(tValue.fValue));
                        }
                    }
                }
                if (const Json* pPalette = pD1->Get("palette"))
                {
                    // a file name, or a list of them: one is picked for each game
                    const auto Bad = [&]() { Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"d1\" \"palette\" that isn't a file name or a list of them."); };
                    if (pPalette->eType == Json::String)
                        tPlace.aD1Palettes.push_back(pPalette->sValue);
                    else if (pPalette->eType == Json::Array && !pPalette->aItems.empty() && pPalette->aItems.size() <= 16)
                    {
                        for (const Json& tName : pPalette->aItems)
                        {
                            if (tName.eType != Json::String || tName.sValue.empty())
                                Bad();
                            tPlace.aD1Palettes.push_back(tName.sValue);
                        }
                    }
                    else
                        Bad();
                }
                if (const Json* pCycle = pD1->Get("cycle"))
                {
                    const auto Bad = [&]() { Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"d1\" \"cycle\" that isn't a list of [first, last] colours (1 to 255), at most 4."); };
                    if (pCycle->eType != Json::Array || pCycle->aItems.size() > 4)
                        Bad();
                    for (const Json& tRange : pCycle->aItems)
                    {
                        if (tRange.eType != Json::Array || tRange.aItems.size() != 2 || tRange.aItems[0].eType != Json::Number || tRange.aItems[1].eType != Json::Number)
                            Bad();
                        const int nFirst = static_cast<int>(tRange.aItems[0].fValue), nLast = static_cast<int>(tRange.aItems[1].fValue);
                        if (nFirst < 1 || nLast > 255 || nFirst >= nLast)
                            Bad();
                        tPlace.aD1Cycle.emplace_back(nFirst, nLast);
                    }
                }
            }
            if (const Json* pPopulate = tItem.Get("populate"))
            {
                if (pPopulate->eType != Json::String || pPopulate->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"populate\" that isn't a behaviour's name.");
                tPlace.sPopulate = pPopulate->sValue;
            }
            if (const Json* pPenalty = tItem.Get("resistPenalty"))
            {
                if (pPenalty->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"resistPenalty\" that isn't true or false.");
                tPlace.bNoResistPenalty = !pPenalty->bValue;
            }
            if (const Json* pHitRule = tItem.Get("hitRule"))
            {
                if (pHitRule->eType != Json::String || pHitRule->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"hitRule\" that isn't a behaviour's name.");
                tPlace.sHitRule = pHitRule->sValue;
            }
            if (const Json* pWalk = tItem.Get("walkOnly"))
            {
                if (pWalk->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"walkOnly\" that isn't true or false.");
                tPlace.bWalkOnly = pWalk->bValue;
            }
            if (const Json* pEight = tItem.Get("eightWays"))
            {
                if (pEight->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has an \"eightWays\" that isn't true or false.");
                tPlace.bEightWays = pEight->bValue;
            }
            if (const Json* pStep = tItem.Get("walkStep"))
            {
                if (pStep->eType != Json::Number || pStep->fValue < 40 || pStep->fValue > 4000 || pStep->fValue != (int)pStep->fValue)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"walkStep\" that isn't a whole number of milliseconds from 40 to 4000.");
                tPlace.nWalkStep = (int)pStep->fValue;
            }
            if (const Json* pZoom = tItem.Get("worldZoom"))
            {
                if (pZoom->eType != Json::Number || pZoom->fValue < 100 || pZoom->fValue > 200 || pZoom->fValue != (int)pZoom->fValue)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"worldZoom\" that isn't a whole number from 100 to 200.");
                tPlace.nWorldZoom = (int)pZoom->fValue;
            }
            if (const Json* pRun = tItem.Get("runStep"))
            {
                if (pRun->eType != Json::Number || pRun->fValue < 40 || pRun->fValue > 4000 || pRun->fValue != (int)pRun->fValue)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"runStep\" that isn't a whole number of milliseconds from 40 to 4000.");
                tPlace.nRunStep = (int)pRun->fValue;
            }
            if (const Json* pTownPortal = tItem.Get("townPortal"))
            {
                if (pTownPortal->eType != Json::String || pTownPortal->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"townPortal\" that isn't a place's levels.txt Name.");
                tPlace.sTownPortal = pTownPortal->sValue;
            }
            if (const Json* pAt = tItem.Get("townPortalAt"))
            {
                if (pAt->eType != Json::Array || pAt->aItems.size() != 2 || pAt->aItems[0].eType != Json::Number
                    || pAt->aItems[1].eType != Json::Number || pAt->aItems[0].fValue < 0 || pAt->aItems[1].fValue < 0)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"townPortalAt\" that isn't a square's [x, y].");
                tPlace.nTownPortalX = (int)pAt->aItems[0].fValue;
                tPlace.nTownPortalY = (int)pAt->aItems[1].fValue;
            }
            if (const Json* pPieces = tItem.Get("wayInPieces"))   // 0509
            {
                const auto Whole = [](const Json& t, int nMin) { return t.eType == Json::Number && t.fValue >= nMin && t.fValue <= 65535 && t.fValue == (int)t.fValue; };
                bool bGood = pPieces->eType == Json::Array && !pPieces->aItems.empty();
                for (size_t i = 0; bGood && i < pPieces->aItems.size(); ++i)
                    if (pPieces->aItems[i].eType == Json::String)   // 0518
                        tPlace.aWayInPieceNames.push_back(pPieces->aItems[i].sValue);
                    else if ((bGood = Whole(pPieces->aItems[i], 1)))
                        tPlace.aWayInPieces.push_back((int)pPieces->aItems[i].fValue);
                const Json* pNear = tItem.Get("wayInPieceNear");   // 0513
                if (pNear && bGood && (bGood = Whole(*pNear, 1)))
                    tPlace.nWayInNear = (int)pNear->fValue;
                const Json* pPieceAt = tItem.Get("wayInPieceAt");
                if (pPieceAt && bGood && (bGood = pPieceAt->eType == Json::Array && pPieceAt->aItems.size() == 2 && Whole(pPieceAt->aItems[0], 0) && Whole(pPieceAt->aItems[1], 0)))
                {
                    tPlace.nWayInX = (int)pPieceAt->aItems[0].fValue;
                    tPlace.nWayInY = (int)pPieceAt->aItems[1].fValue;
                }
                if (!bGood)
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\": \"wayInPieces\" is a list of lvlprest.txt Defs or Names, \"wayInPieceAt\" [x, y] in sub-tiles from the piece's corner, \"wayInPieceNear\" the Def of a piece.");
            }
            if (const Json* pWayAt = tItem.Get("wayInAt"))   // 0434
            {
                if (pWayAt->eType != Json::Array || pWayAt->aItems.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"wayInAt\" that isn't a list of [x, y], one per map of its \"from\" level.");
                for (const Json& tAt : pWayAt->aItems)
                {
                    if (tAt.eType != Json::Array || tAt.aItems.size() != 2 || tAt.aItems[0].eType != Json::Number
                        || tAt.aItems[1].eType != Json::Number || tAt.aItems[0].fValue < 0 || tAt.aItems[1].fValue < 0)
                        Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"wayInAt\" entry that isn't a sub-tile's [x, y].");
                    tPlace.aWayInAt.push_back(std::make_pair((int)tAt.aItems[0].fValue, (int)tAt.aItems[1].fValue));
                }
            }
            if (const Json* pWayShut = tItem.Get("wayInShut"))   // 0515
            {
                if (pWayShut->eType != Json::String || pWayShut->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"wayInShut\" that isn't an objects.txt row's Name.");
                tPlace.sWayInShut = pWayShut->sValue;
            }
            if (const Json* pWayArt = tItem.Get("wayInArt"))   // 0433
            {
                if (pWayArt->eType != Json::String || pWayArt->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"wayInArt\" that isn't an objects.txt row's Name.");
                tPlace.sWayInArt = pWayArt->sValue;
            }
            if (const Json* pEnviron = tItem.Get("soundEnviron"))
            {
                if (pEnviron->eType != Json::String || pEnviron->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"soundEnviron\" that isn't a soundenviron.txt Handle.");
                tPlace.sSoundEnviron = pEnviron->sValue;
            }
            if (const Json* pDrop = tItem.Get("drop"))
            {
                if (pDrop->eType != Json::String || pDrop->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has a \"drop\" that isn't a behaviour's name.");
                tPlace.sDrop = pDrop->sValue;
            }
            if (const Json* pExits = tItem.Get("exits"))
            {
                const auto Bad = [&]() { Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has \"exits\" that aren't a list of { \"to\": a place or null (closed), \"at\": [x, y], its square (for a place drawn from a map) }, at most 16."); };
                if (pExits->eType != Json::Array || pExits->aItems.size() > 16 || (tPlace.sD1Map.empty() && tPlace.sD1Generate.empty()))
                    Bad();
                for (const Json& tExitItem : pExits->aItems)
                {
                    const Json* pTo = tExitItem.eType == Json::Object ? tExitItem.Get("to") : nullptr;
                    const Json* pAt = tExitItem.eType == Json::Object ? tExitItem.Get("at") : nullptr;
                    const Json* pLabel = tExitItem.eType == Json::Object ? tExitItem.Get("label") : nullptr;
                    const Json* pLabelValue = tExitItem.eType == Json::Object ? tExitItem.Get("labelValue") : nullptr;
                    const Json* pPieces = tExitItem.eType == Json::Object ? tExitItem.Get("pieces") : nullptr;
                    const Json* pReach = tExitItem.eType == Json::Object ? tExitItem.Get("reach") : nullptr;
                    const Json* pNear = tExitItem.eType == Json::Object ? tExitItem.Get("near") : nullptr;
                    const Json* pAs = tExitItem.eType == Json::Object ? tExitItem.Get("as") : nullptr;
                    if (pAs && (pAs->eType != Json::String || (pAs->sValue != "portal" && pAs->sValue != "stairs")))
                        Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has an exit whose \"as\" isn't \"portal\" or \"stairs\".");
                    const auto BadLabel = [&]() { Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has an exit whose \"label\" isn't a string-table key, \"labelValue\" a number, \"pieces\" a list of pillar numbers, \"reach\" a number from 0 to 4 or \"near\" a number from 0 to 16."); };
                    if (!pTo || (pTo->eType != Json::Null && (pTo->eType != Json::String || pTo->sValue.empty())))
                        Bad();
                    ModPlace::Exit tExit;
                    tExit.bPortal = pAs && pAs->sValue == "portal";
                    tExit.sTo = pTo->eType == Json::String ? pTo->sValue : std::string();   // null: a closed exit
                    if (pAt)
                    {
                        if (pAt->eType != Json::Array || pAt->aItems.size() != 2 || pAt->aItems[0].eType != Json::Number || pAt->aItems[1].eType != Json::Number)
                            Bad();
                        tExit.nX = static_cast<int>(pAt->aItems[0].fValue);
                        tExit.nY = static_cast<int>(pAt->aItems[1].fValue);
                    }
                    else if (!tPlace.sD1Map.empty())
                        Bad();
                    if (pLabel && (pLabel->eType != Json::String || pLabel->sValue.empty()))
                        BadLabel();
                    if (pLabelValue && pLabelValue->eType != Json::Number)
                        BadLabel();
                    if (pReach && (pReach->eType != Json::Number || pReach->fValue < 0 || pReach->fValue > 4))
                        BadLabel();
                    if (pPieces && pPieces->eType != Json::Array)
                        BadLabel();
                    if (pNear && (pNear->eType != Json::Number || pNear->fValue < 0 || pNear->fValue > 16))
                        BadLabel();
                    tExit.nNear = pNear ? static_cast<int>(pNear->fValue) : 0;
                    tExit.sLabel = pLabel ? pLabel->sValue : std::string();
                    tExit.nLabelValue = pLabelValue ? static_cast<int>(pLabelValue->fValue) : 0;
                    tExit.nReach = pReach ? static_cast<int>(pReach->fValue) : 0;
                    for (size_t i = 0; pPieces && i < pPieces->aItems.size(); ++i)
                    {
                        if (pPieces->aItems[i].eType != Json::Number)
                            BadLabel();
                        tExit.aPieces.push_back(static_cast<int>(pPieces->aItems[i].fValue));
                    }
                    tPlace.aExits.push_back(tExit);
                }
            }
            if (const Json* pSets = tItem.Get("squareSets"))
            {
                const auto BadSets = [&]() { Fail("The mod \"" + tMod.sId + "\": the place \"" + tPlace.sLevel + "\" has \"squareSets\" that aren't { a name: a list of [x, y, pillar or -1, SOL] } for a place drawn from a map, at most 32 sets."); };
                if (pSets->eType != Json::Object || tPlace.sD1Map.empty() || pSets->aMembers.size() > 32)
                    BadSets();
                for (const auto& tMember : pSets->aMembers)
                {
                    ModPlace::SquareSet tSet;
                    tSet.sName = tMember.first;
                    if (tMember.second.eType != Json::Array)
                        BadSets();
                    for (const Json& tSquare : tMember.second.aItems)
                    {
                        if (tSquare.eType != Json::Array || tSquare.aItems.size() != 4)
                            BadSets();
                        std::array<int, 4> a = {};
                        for (int i = 0; i < 4; ++i)
                        {
                            if (tSquare.aItems[i].eType != Json::Number)
                                BadSets();
                            a[i] = static_cast<int>(tSquare.aItems[i].fValue);
                        }
                        tSet.aSquares.push_back(a);
                    }
                    tPlace.aSquareSets.push_back(tSet);
                }
            }
            tMod.aPlaces.push_back(tPlace);
        }
    }
    if (const Json* pClasses = tManifest.Get("classes"))
    {
        static const char* const kStock[7] = { "amazon", "sorceress", "necromancer", "paladin", "barbarian", "druid", "assassin" };
        if (pClasses->eType != Json::Array)
            Fail("The mod \"" + tMod.sId + "\": \"classes\" in manifest.json is a list.");
        for (const Json& tItem : pClasses->aItems)
        {
            const Json* pName = tItem.eType == Json::Object ? tItem.Get("name") : nullptr;
            const Json* pBase = tItem.eType == Json::Object ? tItem.Get("base") : nullptr;
            const Json* pText = tItem.eType == Json::Object ? tItem.Get("description") : nullptr;
            if (!pName || pName->eType != Json::String || pName->sValue.empty() || !pBase || pBase->eType != Json::String || (pText && pText->eType != Json::String))
                Fail("The mod \"" + tMod.sId + "\": each \"classes\" entry is { \"name\": ..., \"base\": ..., \"description\": ... }.");
            ModClass tClass;
            tClass.sName = pName->sValue;
            tClass.sDescription = pText ? pText->sValue : std::string();
            tClass.nBase = -1;
            for (int i = 0; i < 7; ++i)
                if (Lower(pBase->sValue) == kStock[i])
                    tClass.nBase = i;
            if (tClass.nBase < 0)
                Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has the base \"" + pBase->sValue + "\"; a base is amazon, sorceress, necromancer, paladin, barbarian, druid or assassin.");
            if (const Json* pArt = tItem.Get("art"))
            {
                if (pArt->eType != Json::Object)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has an \"art\" that isn't { \"what\": \"file\", ... }.");
                for (const auto& tMember : pArt->aMembers)
                {
                    if (tMember.second.eType != Json::String || (tMember.first != "createScreen" && tMember.first != "skillIcons" && tMember.first != "skillTree" && tMember.first != "token"
                        && tMember.first != "spellBook" && tMember.first != "spellBookTabs" && tMember.first != "spellBookIcons"
                        && tMember.first != "charSheet" && tMember.first != "charButtons" && tMember.first != "components"
                        && tMember.first != "skillPickerFrames" && tMember.first != "sharedSkillIcons"))
                        Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has art \"" + tMember.first + "\"; art is createScreen, skillIcons, sharedSkillIcons, skillTree, spellBook, spellBookTabs, spellBookIcons, charSheet, charButtons, components, skillPickerFrames (file names) or token (the two letters of its data\\global\\chars folder).");
                    tClass.aArt[tMember.first] = tMember.second.sValue;
                }
            }
            if (const Json* pFigure = tItem.Get("figure"))
            {
                if (pFigure->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"figure\" that isn't true or false.");
                tClass.bFigure = pFigure->bValue;
            }
            if (const Json* pSprite = tItem.Get("sprite"))
            {
                if (pSprite->eType != Json::String || (pSprite->sValue != "whole" && pSprite->sValue != "layers"))
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"sprite\" that isn't \"whole\" or \"layers\".");
                tClass.bWholeSprite = pSprite->sValue == "whole";
            }
            if (const Json* pEquip = tItem.Get("equip"))
            {
                if (pEquip->eType != Json::Object)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has an \"equip\" that isn't { \"1hs\": [\"axe\", ...], ..., \"shields\": [...] }.");
                tClass.bEquipLock = true;
                for (const auto& tMember : pEquip->aMembers)
                {
                    if (tMember.second.eType != Json::Array)
                        Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has an \"equip\" \"" + tMember.first + "\" that isn't a list of item looks.");
                    const std::string sKey = tMember.first == "shields" ? std::string("shield") : Lower(tMember.first);
                    std::set<std::string>& aLooks = tClass.aEquip[sKey];
                    for (const Json& tLook : tMember.second.aItems)
                    {
                        if (tLook.eType != Json::String || tLook.sValue.empty() || tLook.sValue.size() > 4)
                            Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has an \"equip\" entry that isn't an item look (an items' gfx code, as \"axe\").");
                        aLooks.insert(Lower(tLook.sValue));
                    }
                }
            }
            if (const Json* pDual = tItem.Get("dualWield"))
            {
                if (pDual->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"dualWield\" that isn't true or false.");
                tClass.bDualWield = pDual->bValue;
            }
            if (const Json* pFixed = tItem.Get("fixedHands"))
            {
                if (pFixed->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"fixedHands\" that isn't true or false.");
                tClass.bFixedHands = pFixed->bValue;
            }
            if (const Json* pSets = tItem.Get("weaponSets"))
            {
                static const char* const kClasses[] = { "hth", "bow", "1hs", "1ht", "stf", "2hs", "2ht", "xbw", "1js", "1jt", "1ss", "1st", "ht1", "ht2" };
                bool bGood = pSets->eType == Json::Object;
                for (const auto& tSet : pSets->aMembers)
                {
                    bool bKnown = false;
                    for (const char* szClass : kClasses)
                        bKnown = bKnown || (tSet.second.eType == Json::String && tSet.second.sValue == szClass);
                    bGood = bGood && bKnown && !tSet.first.empty() && tSet.first.size() <= 4;
                }
                if (!bGood)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has \"weaponSets\" that aren't item types' codes with a weapon class each (as { \"axe\": \"2hs\" }).");
                for (const auto& tSet : pSets->aMembers)
                    tClass.aWeaponSets.emplace_back(tSet.first, tSet.second.sValue);
            }
            if (const Json* pThrow = tItem.Get("throwOffhand"))
            {
                if (pThrow->eType != Json::String || pThrow->sValue.empty() || pThrow->sValue.size() > 4)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"throwOffhand\" that isn't an item type's code (itemtypes.txt, as \"bowq\").");
                tClass.sThrowOffhand = pThrow->sValue;
            }
            if (const Json* pPanel = tItem.Get("skillPanel"))
            {
                if (pPanel->eType != Json::String || (pPanel->sValue != "spellbook" && pPanel->sValue != "tree"))
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"skillPanel\" that isn't \"spellbook\" or \"tree\".");
                tClass.bSpellbook = pPanel->sValue == "spellbook";
            }
            if (const Json* pUi = tItem.Get("ui"))   // 0374
            {
                if (pUi->eType != Json::String || (pUi->sValue != "diablo" && pUi->sValue != "d2"))
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"ui\" that isn't \"diablo\" or \"d2\".");
                tClass.bDiabloHud = pUi->sValue == "diablo";
            }
            if (const Json* pSheet = tItem.Get("characterPanel"))
            {
                if (pSheet->eType != Json::String || (pSheet->sValue != "diablo" && pSheet->sValue != "panel"))
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"characterPanel\" that isn't \"diablo\" or \"panel\".");
                tClass.bDiabloSheet = pSheet->sValue == "diablo";
            }
            if (const Json* pPicker = tItem.Get("skillPicker"))   // 0349
            {
                if (pPicker->eType != Json::String || (pPicker->sValue != "diablo" && pPicker->sValue != "list"))
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"skillPicker\" that isn't \"diablo\" or \"list\".");
                tClass.bDiabloPicker = pPicker->sValue == "diablo";
            }
            if (const Json* pOwn = tItem.Get("ownSkill"))
            {
                if (pOwn->eType != Json::String || pOwn->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has an \"ownSkill\" that isn't a skill's name.");
                tClass.sOwnSkill = pOwn->sValue;
            }
            if (const Json* pPoints = tItem.Get("skillPoints"))
            {
                if (pPoints->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"skillPoints\" that isn't true or false.");
                tClass.bNoSkillPoints = !pPoints->bValue;
            }
            if (const Json* pBelt = tItem.Get("belt"))
            {
                if (pBelt->eType != Json::Number || pBelt->fValue < 0 || pBelt->fValue > 6 || pBelt->fValue != (int)pBelt->fValue)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"belt\" that isn't a belts.txt row from 0 to 6.");
                tClass.nBelt = (int)pBelt->fValue;
            }
            if (const Json* pOwnLevel = tItem.Get("chargesAtOwnLevel"))
            {
                if (pOwnLevel->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"chargesAtOwnLevel\" that isn't true or false.");
                tClass.bChargesOwnLevel = pOwnLevel->bValue;
            }
            if (const Json* pMale = tItem.Get("male"))   // 0289
            {
                if (pMale->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"male\" that isn't true or false.");
                tClass.nMale = pMale->bValue ? 1 : 0;
            }
            if (const Json* pNoArrows = tItem.Get("bowsNeedNoArrows"))
            {
                if (pNoArrows->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"bowsNeedNoArrows\" that isn't true or false.");
                tClass.bNoArrows = pNoArrows->bValue;
            }
            if (const Json* pTownWalk = tItem.Get("townWalk"))
            {
                if (pTownWalk->eType != Json::Bool)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"townWalk\" that isn't true or false.");
                tClass.bTownWalk = pTownWalk->bValue;
            }
            for (const char* szKey : {"townWalkStep", "townRunStep"})   // (0439)
                if (const Json* pStep = tItem.Get(szKey))
                {
                    if (pStep->eType != Json::Number || pStep->fValue < 40 || pStep->fValue > 4000 || pStep->fValue != (int)pStep->fValue)
                        Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"" + szKey + "\" that isn't a whole number of milliseconds from 40 to 4000.");
                    (szKey[4] == 'W' ? tClass.nTownWalkStep : tClass.nTownRunStep) = (int)pStep->fValue;
                }
            if (const Json* pHex = tItem.Get("hexOutline"))
            {
                const std::string sBad = "The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"hexOutline\" that isn't "
                    "{\"indices\": [up to 8 colours 1-255], \"<state>\": [as many colours], ...}.";
                const Json* pFrom = pHex->eType == Json::Object ? pHex->Get("indices") : nullptr;
                if (!pFrom || pFrom->eType != Json::Array || pFrom->aItems.empty() || pFrom->aItems.size() > 8)
                    Fail(sBad);
                auto Colours = [&](const Json& tList, std::vector<unsigned char>& aOut) {
                    if (tList.eType != Json::Array || tList.aItems.size() != pFrom->aItems.size())
                        Fail(sBad);
                    for (const Json& tValue : tList.aItems)
                    {
                        if (tValue.eType != Json::Number || tValue.fValue < 1 || tValue.fValue > 255 || tValue.fValue != (int)tValue.fValue)
                            Fail(sBad);
                        aOut.push_back((unsigned char)tValue.fValue);
                    }
                };
                Colours(*pFrom, tClass.aHexOutlineFrom);
                for (const auto& tMember : pHex->aMembers)
                {
                    if (tMember.first == "indices")
                        continue;
                    ModClass::HexOutline tEntry;
                    tEntry.sState = tMember.first;
                    Colours(tMember.second, tEntry.aTo);
                    tClass.aHexOutline.push_back(tEntry);
                }
            }
            if (const Json* pMirrorModes = tItem.Get("mirrorModes"))
            {
                static const char* const aszModes[19] = {"DT", "NU", "WL", "RN", "GH", "TN", "TW", "A1", "A2", "BL", "SC",
                                                         "TH", "KK", "S1", "S2", "S3", "S4", "DD", "SQ"};
                bool bGood = pMirrorModes->eType == Json::Array && pMirrorModes->aItems.size() == 2;
                for (size_t i = 0; bGood && i < 2; ++i)
                {
                    const Json& tMode = pMirrorModes->aItems[i];
                    int nFound = 0;
                    for (int nMode = 1; nMode < 19 && tMode.eType == Json::String; ++nMode)
                        if (nMode != 10 && nMode != 17 && nMode != 18 && _stricmp(tMode.sValue.c_str(), aszModes[nMode]) == 0)
                            nFound = nMode;
                    tClass.aMirrorModes[i] = nFound;
                    bGood = nFound != 0;
                }
                if (!bGood)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"mirrorModes\" that isn't two player modes (\"S3\", \"S4\"), other than SC, DD and SQ.");
            }
            if (const Json* pSpellMana = tItem.Get("spellManaPercent"))
            {
                if (pSpellMana->eType != Json::Number || pSpellMana->fValue < 1 || pSpellMana->fValue > 1000 || pSpellMana->fValue != (int)pSpellMana->fValue)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"spellManaPercent\" that isn't a whole number from 1 to 1000.");
                tClass.nSpellManaPercent = (int)pSpellMana->fValue;
            }
            if (const Json* pMana = tItem.Get("manaAdd"))
            {
                if (pMana->eType != Json::Number || pMana->fValue < 0 || pMana->fValue > 1000)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"manaAdd\" that isn't a number from 0 to 1000.");
                tClass.nManaAdd = (int)(pMana->fValue * 256 + 0.5);
            }
            if (const Json* pRule = tItem.Get("experienceRule"))
            {
                if (pRule->eType != Json::String || (pRule->sValue != "diablo" && pRule->sValue != "diablo2"))
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has an \"experienceRule\" that isn't \"diablo\" or \"diablo2\".");
                tClass.bDiabloExperience = pRule->sValue == "diablo";
            }
            if (const Json* pExp = tItem.Get("experience"))
            {
                bool bGood = pExp->eType == Json::Array && pExp->aItems.size() >= 2 && pExp->aItems.size() <= 99;
                double fLast = -1;
                for (size_t i = 0; bGood && i < pExp->aItems.size(); ++i)
                {
                    const Json& tStep = pExp->aItems[i];
                    bGood = tStep.eType == Json::Number && tStep.fValue == (double)(unsigned int)tStep.fValue &&
                            tStep.fValue >= fLast && (i > 0 || tStep.fValue == 0);
                    fLast = tStep.fValue;
                    if (bGood)
                        tClass.aExperience.push_back((unsigned int)tStep.fValue);
                }
                if (!bGood)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has an \"experience\" that isn't a list of 2 to 99 "
                         "whole numbers, from 0 and never falling.");
            }
            if (const Json* pPrefix = tItem.Get("soundPrefix"))
            {
                if (pPrefix->eType != Json::String || pPrefix->sValue.empty())
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"soundPrefix\" that isn't a name (warlock for warlock_hit_1).");
                tClass.sSoundPrefix = Lower(pPrefix->sValue);
            }
            if (const Json* pTabs = tItem.Get("skillTabs"))
            {
                if (pTabs->eType != Json::Array || pTabs->aItems.size() != 3)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has \"skillTabs\" that aren't three string keys (skill pages 1, 2, 3).");
                for (size_t i = 0; i < 3 && i < pTabs->aItems.size(); ++i)
                {
                    if (pTabs->aItems[i].eType != Json::String)
                        Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"skillTabs\" entry that isn't a string key.");
                    tClass.aSkillTabs[i] = pTabs->aItems[i].sValue;
                }
            }
            if (const Json* pClose = tItem.Get("skillTreeClose"))
            {
                // The square its skill tree art leaves for the close button, per page: 1.14d's stock classes each have
                // theirs (gaSkillTabX), and a class with its own art may put them elsewhere.
                if (pClose->eType != Json::Array || pClose->aItems.size() != 3)
                    Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"skillTreeClose\" that isn't three of left, middle, right (skill pages 1, 2, 3).");
                for (size_t i = 0; i < 3; ++i)
                {
                    const std::string sColumn = pClose->aItems[i].eType == Json::String ? Lower(pClose->aItems[i].sValue) : std::string();
                    tClass.aSkillTreeClose[i] = sColumn == "left" ? -305 : sColumn == "middle" ? -220 : sColumn == "right" ? -149 : 0;
                    if (!tClass.aSkillTreeClose[i])
                        Fail("The mod \"" + tMod.sId + "\": the class \"" + tClass.sName + "\" has a \"skillTreeClose\" entry that isn't left, middle or right.");
                }
            }
            tMod.aClasses.push_back(tClass);
        }
    }
}

// The order mods load in: every rule kept (a required or optional mod, and loadAfter, before the mod; loadBefore
// after it), and where the rules leave a choice, the profile's order. A cycle stops loading, naming its mods.
void SortMods(ModState& tState)
{
    auto& aMods = tState.aMods;
    const size_t nCount = aMods.size();
    auto Find = [&](const std::string& sId) -> int {
        for (size_t i = 0; i < nCount; ++i)
        {
            if (_stricmp(aMods[i]->sId.c_str(), sId.c_str()) == 0)
                return static_cast<int>(i);
        }
        return -1;
    };
    // Requirements and incompatibilities first.
    for (const auto& pMod : aMods)
    {
        for (const Requirement& tRequirement : pMod->aRequires)
        {
            const int nOther = Find(tRequirement.sId);
            if (nOther < 0)
                Fail("The mod \"" + pMod->sId + "\" requires \"" + tRequirement.sId + "\", which profile \"" + tState.sProfile + "\" doesn't load. Add it to Profiles\\" + tState.sProfile + ".txt.");
            if (!tRequirement.sRange.empty())
            {
                const Mod& tOther = *aMods[nOther];
                if (!tOther.bManifest)
                    Fail("The mod \"" + pMod->sId + "\" requires \"" + tRequirement.sId + "\" " + tRequirement.sRange + ", but that mod has no manifest.json to give its version.");
                bool bBad = false;
                const int bFits = VersionInRange(tOther.sVersion, tRequirement.sRange, &bBad);
                if (bBad)
                    Fail("The mod \"" + pMod->sId + "\": the version range \"" + tRequirement.sRange + "\" for \"" + tRequirement.sId + "\" isn't valid (for example \">=1.0 <2.0\").");
                if (!bFits)
                    Fail("The mod \"" + pMod->sId + "\" requires \"" + tRequirement.sId + "\" " + tRequirement.sRange + "; the installed one is " + tOther.sVersion + ".");
            }
        }
        for (const std::string& sOther : pMod->aIncompatible)
        {
            if (Find(sOther) >= 0)
                Fail("The mods \"" + pMod->sId + "\" and \"" + sOther + "\" can't be loaded together (\"" + pMod->sId + "\" says they're incompatible).");
        }
    }
    // Edges: aBefore[i] lists the mods that must load before mod i.
    std::vector<std::vector<int>> aBefore(nCount);
    for (size_t i = 0; i < nCount; ++i)
    {
        const Mod& tMod = *aMods[i];
        auto After = [&](const std::string& sOther) {
            const int nOther = Find(sOther);
            if (nOther >= 0 && nOther != static_cast<int>(i))
                aBefore[i].push_back(nOther);
        };
        for (const Requirement& tRequirement : tMod.aRequires)
            After(tRequirement.sId);
        for (const std::string& sOther : tMod.aOptional)
            After(sOther);
        for (const std::string& sOther : tMod.aLoadAfter)
            After(sOther);
        for (const std::string& sOther : tMod.aLoadBefore)
        {
            const int nOther = Find(sOther);
            if (nOther >= 0 && nOther != static_cast<int>(i))
                aBefore[nOther].push_back(static_cast<int>(i));
        }
    }
    // Kahn's algorithm, taking the earliest mod in the profile among those whose rules are met.
    std::vector<int> aOrder;
    std::vector<bool> aPlaced(nCount, false);
    while (aOrder.size() < nCount)
    {
        int nNext = -1;
        for (size_t i = 0; i < nCount && nNext < 0; ++i)
        {
            if (aPlaced[i])
                continue;
            bool bReady = true;
            for (const int nOther : aBefore[i])
                bReady = bReady && aPlaced[nOther];
            if (bReady)
                nNext = static_cast<int>(i);
        }
        if (nNext < 0)
        {
            std::string sCycle;
            for (size_t i = 0; i < nCount; ++i)
            {
                if (!aPlaced[i])
                    sCycle += (sCycle.empty() ? "\"" : ", \"") + aMods[i]->sId + "\"";
            }
            Fail("The mods " + sCycle + " can't be ordered: their requires, optional, loadAfter and loadBefore rules go round in a circle.");
        }
        aPlaced[nNext] = true;
        aOrder.push_back(nNext);
    }
    std::vector<std::unique_ptr<Mod>> aSorted;
    for (const int i : aOrder)
        aSorted.push_back(std::move(aMods[i]));
    aMods.swap(aSorted);
}

// Every file a mod has, as lower-case game paths with backslashes, listed once (ModFiles).
const std::vector<std::string>& ModFiles(Mod& tMod);

// -modreport: ModReport.txt next to the exe.
void WriteReport(ModState& tState)
{
    std::string sText = "Iblis Engine mod report\r\nProfile: " + tState.sProfile + "\r\nEngine interface: " + kEngineVersion + "\r\n\r\nLoad order (the last mod wins a file):\r\n";
    int nIndex = 1;
    for (const auto& pMod : tState.aMods)
    {
        sText += "  " + std::to_string(nIndex++) + ". " + pMod->sId;
        if (pMod->bManifest)
            sText += " " + pMod->sVersion + (pMod->sName.empty() ? "" : " (" + pMod->sName + ")") + ", " + pMod->sKind;
        else
            sText += " (no manifest.json: a classic mod)";
        sText += "\r\n      " + pMod->sPath + "\r\n";
    }
    std::map<std::string, std::vector<std::string>> aWho;   // file -> mods that have it, in load order
    std::map<std::string, size_t> aCount;
    for (const auto& pMod : tState.aMods)
    {
        const std::vector<std::string>& aFiles = ModFiles(*pMod);
        aCount[pMod->sId] = aFiles.size();
        for (const std::string& sFile : aFiles)
            aWho[sFile].push_back(pMod->sId);
    }
    sText += "\r\nFiles per mod:\r\n";
    for (const auto& pMod : tState.aMods)
        sText += "  " + pMod->sId + ": " + std::to_string(aCount[pMod->sId]) + (pMod->eKind == Mod::Mpq && !aCount[pMod->sId] ? " (no (listfile) in the .mpq, so its files can't be listed)" : "") + "\r\n";
    std::string sConflicts;
    size_t nConflicts = 0;
    for (const auto& tEntry : aWho)
    {
        if (tEntry.second.size() < 2)
            continue;
        ++nConflicts;
        sConflicts += "  " + tEntry.first + "\r\n      ";
        for (size_t i = 0; i < tEntry.second.size(); ++i)
            sConflicts += (i ? ", " : "") + tEntry.second[i];
        sConflicts += "  ->  " + tEntry.second.back() + " wins\r\n";
    }
    sText += "\r\nFiles in more than one mod (" + std::to_string(nConflicts) + "):\r\n" + (nConflicts ? sConflicts : std::string("  none\r\n"));
    HANDLE hFile = CreateFileA((tState.sBase + "ModReport.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return;
    DWORD nWritten = 0;
    WriteFile(hFile, sText.data(), static_cast<DWORD>(sText.size()), &nWritten, nullptr);
    CloseHandle(hFile);
}

std::string ReadDiskFile(const std::string& sPath)
{
    std::string sText;
    HANDLE hFile = CreateFileA(sPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return sText;
    char aBuffer[4096];
    DWORD nRead = 0;
    while (sText.size() < (64u << 20) && ReadFile(hFile, aBuffer, sizeof(aBuffer), &nRead, nullptr) && nRead)
        sText.append(aBuffer, nRead);
    CloseHandle(hFile);
    return sText;
}

void OpenMpq(Mod& tMod)
{
    if (tMod.bOpened)
        return;
    tMod.bOpened = true;
    // The lowest priority: a search of every archive still finds the game's files first, and this one is asked by
    // its handle, at its place in the load order.
    if (!SFileOpenArchive(tMod.sPath.c_str(), 1, 0, &tMod.hArchive))
        Fail("Can't open the mod \"" + tMod.sId + "\" as an MPQ: " + tMod.sPath);
}

// A file from an .mpq mod's own archive, or "" when it doesn't have it.
std::string ReadMpqFile(Mod& tMod, const char* szName)
{
    OpenMpq(tMod);
    std::string sText;
    void* hFile = nullptr;
    if (!tMod.hArchive || !SFileFileExistsEx(tMod.hArchive, szName, 0) || !SFileOpenFileEx(tMod.hArchive, szName, 0, &hFile) || !hFile)
        return sText;
    const int nSize = SFileGetFileSize(hFile, nullptr);
    if (nSize > 0 && nSize < (1 << 22))
    {
        sText.resize(static_cast<size_t>(nSize));
        int nRead = 0;
        if (!SFileReadFile(hFile, &sText[0], nSize, &nRead, nullptr))
            nRead = 0;
        sText.resize(static_cast<size_t>(nRead > 0 ? nRead : 0));
    }
    SFileCloseFile(hFile);
    return sText;
}

std::string ManifestText(Mod& tMod)
{
    if (tMod.eKind == Mod::Folder)
        return ReadDiskFile(tMod.sPath + "manifest.json");
    if (tMod.eKind == Mod::Mpq)
        return ReadMpqFile(tMod, "manifest.json");
    const auto itEntry = tMod.aZip.find("manifest.json");
    if (itEntry == tMod.aZip.end())
        return std::string();
    const std::string sPath = Unpack(tMod, "manifest.json", itEntry->second);
    if (sPath.empty())
        Fail("Can't unpack manifest.json from the mod \"" + tMod.sId + "\" (" + tMod.sPath + ").");
    return ReadDiskFile(sPath);
}

bool NotContent(const std::string& sKey)
{
    return sKey == "manifest.json" || sKey == "(listfile)" || sKey == "(attributes)" || sKey == "(signature)" || sKey.compare(0, 8, "patches\\") == 0;
}

void ListFolder(const std::string& sRoot, const std::string& sSub, std::vector<std::string>& aOut, int nDepth)
{
    if (nDepth > 16 || aOut.size() > 200000)
        return;
    WIN32_FIND_DATAA tData;
    HANDLE hFind = FindFirstFileA((sRoot + sSub + "*").c_str(), &tData);
    if (hFind == INVALID_HANDLE_VALUE)
        return;
    do
    {
        const std::string sName = tData.cFileName;
        if (sName == "." || sName == "..")
            continue;
        if (tData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            ListFolder(sRoot, sSub + sName + "\\", aOut, nDepth + 1);
        else
            aOut.push_back(Lower(sSub + sName));
    } while (FindNextFileA(hFind, &tData));
    FindClose(hFind);
}

// A folder mod's files into one buffer of zero-ended lower-case names (ListFolder's names, without a string each:
// on Windows every allocation is Storm's, and a big mod has tens of thousands of files). False when cut short.
static bool ListFolderNames(const std::string& sRoot, const std::string& sSub, std::string& sNames, std::vector<unsigned int>& aOffsets, int nDepth)
{
    if (nDepth > 16 || aOffsets.size() > 200000)
        return false;
    WIN32_FIND_DATAA tData;
    HANDLE hFind = FindFirstFileA((sRoot + sSub + "*").c_str(), &tData);
    if (hFind == INVALID_HANDLE_VALUE)
        return true;
    bool bComplete = true;
    do
    {
        const char* szName = tData.cFileName;
        if (!std::strcmp(szName, ".") || !std::strcmp(szName, ".."))
            continue;
        if (tData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            bComplete = ListFolderNames(sRoot, sSub + szName + "\\", sNames, aOffsets, nDepth + 1) && bComplete;
            continue;
        }
        aOffsets.push_back(static_cast<unsigned int>(sNames.size()));
        for (const char c : sSub)
            sNames.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        for (const char* p = szName; *p; ++p)
            sNames.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
        sNames.push_back('\0');
    } while (FindNextFileA(hFind, &tData));
    FindClose(hFind);
    return bComplete;
}

// Whether a folder mod has a file (sName relative to the mod, backslashes): looked up in the mod's file list, read
// once on first use, instead of a disk check on every file the game opens (0411). A mod's files are taken to stay
// as they were at start-up; a list cut short (ListFolderNames) falls back to the disk.
static bool FolderHasFile(Mod& tMod, const std::string& sName)
{
    static std::mutex sLock;
    std::lock_guard<std::mutex> tGuard(sLock);
    if (!tMod.nDiskListed)
    {
        tMod.sDiskNames.reserve(1 << 20);
        const bool bComplete = ListFolderNames(tMod.sPath, "", tMod.sDiskNames, tMod.aDiskNames, 0);
        const char* szNames = tMod.sDiskNames.data();
        std::sort(tMod.aDiskNames.begin(), tMod.aDiskNames.end(), [szNames](unsigned int a, unsigned int b) { return std::strcmp(szNames + a, szNames + b) < 0; });
        tMod.nDiskListed = bComplete ? 1 : 2;
    }
    if (tMod.nDiskListed == 2)
        return IsFile(tMod.sPath + sName);
    char szKey[1024];
    if (sName.size() >= sizeof(szKey))
        return IsFile(tMod.sPath + sName);
    size_t nKey = 0;   // lower case, doubled backslashes as one (as Windows reads a path)
    for (const char c : sName)
    {
        if (c == '\\' && nKey && szKey[nKey - 1] == '\\')
            continue;
        szKey[nKey++] = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    szKey[nKey] = 0;
    const char* szNames = tMod.sDiskNames.data();
    const auto it = std::lower_bound(tMod.aDiskNames.begin(), tMod.aDiskNames.end(), szKey, [szNames](unsigned int a, const char* szWanted) { return std::strcmp(szNames + a, szWanted) < 0; });
    return it != tMod.aDiskNames.end() && !std::strcmp(szNames + *it, szKey);
}

// Listed once per mod and kept: the tables, strings, animation data, Terror Zones and the content lock each ask for
// it, and a big mod has tens of thousands of files (0409).
const std::vector<std::string>& ModFiles(Mod& tMod)
{
    static std::mutex sListLock;
    std::lock_guard<std::mutex> tGuard(sListLock);
    if (tMod.bContentListed)
        return tMod.aContentFiles;
    std::vector<std::string> aFiles;
    if (tMod.eKind == Mod::Folder)
        ListFolder(tMod.sPath, "", aFiles, 0);
    else if (tMod.eKind == Mod::Zip)
    {
        for (const auto& tEntry : tMod.aZip)
            aFiles.push_back(tEntry.first);
    }
    else
    {
        const std::string sList = ReadMpqFile(tMod, "(listfile)");
        size_t nStart = 0;
        while (nStart < sList.size())
        {
            size_t nEnd = sList.find_first_of("\r\n;", nStart);
            if (nEnd == std::string::npos)
                nEnd = sList.size();
            if (nEnd > nStart && SFileFileExistsEx(tMod.hArchive, sList.substr(nStart, nEnd - nStart).c_str(), 0))
                aFiles.push_back(Lower(sList.substr(nStart, nEnd - nStart)));
            nStart = nEnd + 1;
        }
    }
    if (tMod.pConverted)   // and its converted files (docs/MODDING.md, "Converted files")
    {
        std::vector<std::string> aConverted;
        ListFolder(tMod.pConverted->sPath, "", aConverted, 0);
        std::set<std::string> aHave(aFiles.begin(), aFiles.end());
        for (std::string& sFile : aConverted)
            if (sFile != "converted.ok" && sFile != "convert.log" && !aHave.count(sFile))
                aFiles.push_back(std::move(sFile));
    }
    std::vector<std::string>& aContent = tMod.aContentFiles;
    aContent.clear();
    aContent.reserve(aFiles.size());
    for (std::string& sFile : aFiles)
    {
        if (!NotContent(sFile))
            aContent.push_back(std::move(sFile));
    }
    tMod.bContentListed = true;
    return aContent;
}

// ---- Native mods (E5; Darkening framework D5) ----
//
// Each mod's "native" library, in load order: loaded, its IblisModInit called with the engine's interface
// (engine/include/IblisModApi.h), and its behaviours kept by name.
}
#include "../include/IblisModApi.h"
// the game's side of monster AI and population (D2Game; the tree's Source/Include/IblisModAi.h)
extern "C" int IBLIS_AiAttack(int nMode);
extern "C" int IBLIS_AiApproach(int bRun);
extern "C" int IBLIS_AiWalkTo(int nX, int nY, int bRun);
extern "C" int IBLIS_AiFlee(int nDistance);
extern "C" int IBLIS_AiIdle(int nFrames);
extern "C" int IBLIS_AiSkill(const char* szSkill, int bAtTarget, int nX, int nY);
extern "C" int IBLIS_AiRandom(int nRange);
extern "C" int IBLIS_AiAnimate(int nMode, int nX, int nY);
extern "C" int IBLIS_AiState(const char* szState, int bSet);
extern "C" int IBLIS_ModSetting(const char* szKey);   // 0435, below
extern "C" int IBLIS_SkillMissile(const char* szMissile, int nX, int nY, int nTargetX, int nTargetY);
extern "C" int IBLIS_SkillHit(int nUnitType, unsigned int nUnitId, int nPercent);
extern "C" int IBLIS_SkillDamage(int nUnitType, unsigned int nUnitId, int nAmount, const char* szElement);
extern "C" int IBLIS_SkillHeal(int nUnitType, unsigned int nUnitId, int nLife, int nMana);
extern "C" int IBLIS_SkillTownPortal(void);
extern "C" int IBLIS_UserMessage(const char* szStringKey);
extern "C" int IBLIS_UserMessageText(const char* szText);   // 0541
extern "C" int IBLIS_ObjectBurst(int nRadius, int nPlayerMin, int nPlayerMax, int nMonsterMin, int nMonsterMax, const char* szElement);
extern "C" int IBLIS_UserItemSetBase(unsigned int nItemId, const char* szCode);
extern "C" int IBLIS_UserExperience(int nDelta);
extern "C" int IBLIS_ObjectTrap(const char* szSkill, int nSkillLevel, int nCasterLevel, int nSquareX, int nSquareY, int nFrames);
extern "C" int IBLIS_SkillMove(int nX, int nY);
extern "C" int IBLIS_SkillState(int nUnitType, unsigned int nUnitId, const char* szState, int nFrames, const char* szStat, int nValue);
extern "C" int IBLIS_SkillRandom(int nRange);
extern "C" int IBLIS_MissileTurn(int nX, int nY);
extern "C" int IBLIS_MissileEnd(void);
extern "C" int IBLIS_MissileLob(int nPixels);   // 0614
extern "C" int IBLIS_WornItemType(const char* szCode);   // 0615
extern "C" int IBLIS_HeldCharges(const char* szType, int nSpend, char* szSkill, int nSkillSize, int* pnLevel);   // 0618
extern "C" int IBLIS_OwnSkillLevel(const char* szSkill);
extern "C" int IBLIS_CastAs(const char* szSkill, int nLevel, int bAtTarget, int nX, int nY);
extern "C" int IBLIS_SkillFront(int nX, int nY, int nRange, int nParts, IblisFoundUnit* aUnits, int nMax);   // 0620
extern "C" int IBLIS_SkillPalmHit(int nUnitType, unsigned int nUnitId, int nPercent, int nToHit);
extern "C" int IBLIS_WornWears(const char* szCode);
extern "C" int IBLIS_MissileSpawn(const char* szMissile, int nX, int nY, int nTargetX, int nTargetY);
extern "C" int IBLIS_MissileFindUnit(int nRadius, int* pnUnitType, unsigned int* pnUnitId, int* pnX, int* pnY);
extern "C" int IBLIS_SkillUnitLife(int nUnitType, unsigned int nUnitId, int* pnLife, int* pnMaxLife);
extern "C" int IBLIS_MissileFindUnits(int nRadius, int nMask, int bSkipOwner, IblisFoundUnit* aUnits, int nMax);
extern "C" int IBLIS_SkillLifeCost(int nLife);
extern "C" int IBLIS_SkillTargetItem(int nCursor);
extern "C" int IBLIS_SkillItemStat(int nStatId, int nLayer);
extern "C" int IBLIS_SkillItemStats(int nStatId, int* anLayers, int* anValues, int nMax);
extern "C" int IBLIS_SkillSetItemStat(int nStatId, int nLayer, int nValue);
extern "C" int IBLIS_SkillIdByName(const char* szSkill);
extern "C" int IBLIS_SkillObjectTrap(unsigned int nObjectId);
extern "C" int IBLIS_SkillObjectSetTrap(unsigned int nObjectId, int nTrap);
extern "C" int IBLIS_SkillAreaLevel();
extern "C" int IBLIS_SkillStateLeft(int nUnitType, unsigned int nUnitId, const char* szState);
extern "C" int IBLIS_SkillDestroyItem();
extern "C" int IBLIS_StateRead(const char* szModId, unsigned int nPlayerId, int nDifficulty, void* pBuffer, int nMax);
extern "C" int IBLIS_StateWrite(const char* szModId, unsigned int nPlayerId, int nDifficulty, const void* pData, int nSize);
extern "C" int IBLIS_ItemUserSkillLevel(int nSkillId);
extern "C" int IBLIS_ItemUserSetSkill(int nSkillId, int nLevel);
extern "C" int IBLIS_ItemUserStat(int nStatId);
extern "C" int IBLIS_ItemUserLife(int* pnLife, int* pnMaxLife, int* pnMana, int* pnMaxMana);
extern "C" int IBLIS_ObjectSetMode(int nMode, int bSelectable);
extern "C" int IBLIS_ObjectDrop(const IblisMonsterDrop* pDrop);
extern "C" int IBLIS_ObjectSpawnMonster(const char* szMonster);
extern "C" int IBLIS_ObjectSetSquare(int nSquareX, int nSquareY, int nPillar, int nSol);
extern "C" int IBLIS_ObjectSquareTaken(int nSquareX, int nSquareY);
extern "C" int IBLIS_UserItems(IblisUserItem* aItems, int nMax);   // D2Game/SKILLS/Skills.cpp (0112)
extern "C" int IBLIS_UserTargetItem(unsigned int nItemId);
extern "C" int IBLIS_UserAddStat(int nStatId, int nDelta);
extern "C" int IBLIS_UserIdentifyItem(unsigned int nItemId);   // D2Game/SKILLS/Skills.cpp (0114)
extern "C" int IBLIS_UserTeleport(int nSquareX, int nSquareY);
extern "C" int IBLIS_UserCastSkill(int nSkillId, int nSkillLevel);
extern "C" int IBLIS_UserGold(int nGold);
extern "C" int IBLIS_UserItemInfo(unsigned int nItemId, IblisUserItemInfo* pInfo);   // D2Game/SKILLS/Skills.cpp (0198)
extern "C" int IBLIS_CubeItemIsA(unsigned int nItemId, const char* szTypeCode);   // D2Game/PLAYER/PlrTrade.cpp (0504)
extern "C" int IBLIS_CubeTemper(const IblisTemper* pTemper);
extern "C" int IBLIS_WornHeal(int nLife, int nMana);   // D2Game/UNIT/SUnitDmg.cpp (0505)
extern "C" int IBLIS_WornStun(int nFrames);
extern "C" int IBLIS_WornDestroy(void);
extern "C" int IBLIS_WornBegin(void* pGame, unsigned int nPlayerId, int nTargetType, unsigned int nTargetId, const char* szStat,
    int* anValues, int nMax, int* pbUndead, int* pbDemon);   // D2Game/SKILLS/Skills.cpp (0292), to IBLIS_SkillWears
extern "C" void IBLIS_WornAbout(int nValue);
extern "C" void IBLIS_WornDone();
extern "C" int IBLIS_WornRandom(int nRange);
extern "C" int IBLIS_WornStat(const char* szStat, int bTarget);
extern "C" int IBLIS_WornCast(const char* szSkill, int nLevel, int bAtTarget);
extern "C" int IBLIS_WornSpendMana(int nMana);
extern "C" int IBLIS_WornRecharge(int nCharges);
extern "C" int IBLIS_WornRaise();
extern "C" int IBLIS_WornDropAgain();
extern "C" int IBLIS_WornLoseLife(int nLife);
extern "C" int IBLIS_WornWeapon();
extern "C" int IBLIS_WornSkill(const char* szSkill);   // 0604
extern "C" int IBLIS_WornState(const char* szState, int nFrames, const char* szStats);   // 0606
extern "C" int IBLIS_WornStateLeft(const char* szState);
extern "C" int IBLIS_WornStateLonger(const char* szState, int nAdd, int nMost);
extern "C" int IBLIS_WornOverlay(const char* szOverlay, int bTarget);
extern "C" int IBLIS_WornCharm(int nFrames);   // 0527
extern "C" int IBLIS_WornNear(int nRange, const char* szState, int nFrames, const char* szStats);
extern "C" int IBLIS_SkillBlindFront(int nX, int nY, int nRange, int nParts, int nFrames);   // 0608
extern "C" int IBLIS_SkillStateSooner(int nUnitType, unsigned int nUnitId, const char* szState, int nFrames);   // 0610
extern "C" int IBLIS_SkillTauntAround(int nRange);   // 0612
extern "C" int IBLIS_SkillShieldHit(int nUnitType, unsigned int nUnitId, int nPercent);   // 0613
extern "C" int IBLIS_SkillNextEnemy(int nX, int nY, int nRange, unsigned int nLastId, int* pnUnitType, unsigned int* pnUnitId, int* pnX, int* pnY);
extern "C" int IBLIS_WornEnhance(int nAdd, int nMost, int nBreak);
extern "C" int IBLIS_SkillWears(const char* szStat, int nValue);
extern "C" int IBLIS_SkillAs(const char* szSkill, int nLevel);   // 0600
extern "C" int IBLIS_SkillCharges(const char* szState, const char* szSkill, int nAdd, int nMost, int nFrames);   // 0294
extern "C" int IBLIS_CltMissileOwnerWears(void* pUnit, const char* szStat, int nValue);   // D2Client/UNIT/Missile.cpp (0292)
extern "C" int IBLIS_MissileOwnerWears(const char* szStat, int nValue);   // below
extern "C" int IBLIS_MissileFindMissile(const char* szMissile, int nRadius, int* pnTargetX, int* pnTargetY);
extern "C" int IBLIS_TradeBegin(unsigned int nNpcId);   // 0290, D2Game UNIT/SUNITNPC.CPP
extern "C" int IBLIS_TradeAddFlat(const char* szItem, int nItemLevel, int nQuality, const char* szPrefix, const char* szSuffix,
    const char* szUnique, const char* szChargedSkill, int nChargedLevel, int nCharges, unsigned int nSeed, int nTag, int nFlags);
extern "C" int IBLIS_TradeOpen(int nFlags);
static int TradeAdd(const IblisMonsterDrop* pItem, unsigned int nSeed, int nTag, int nFlags)
{
    return pItem && pItem->szItem && *pItem->szItem
        && IBLIS_TradeAddFlat(pItem->szItem, pItem->nItemLevel > 0 ? pItem->nItemLevel : 1, pItem->nQuality, pItem->szPrefix, pItem->szSuffix,
                              pItem->szUnique, pItem->szChargedSkill, pItem->nChargedLevel, pItem->nCharges, nSeed, nTag, nFlags);
}
extern "C" int IBLIS_ModStringByKey(const char* szKey, const wchar_t** ppText);
extern "C" int IBLIS_UserGoldRoom();
extern "C" int IBLIS_UserRechargeItem(unsigned int nItemId);   // D2Game/SKILLS/Skills.cpp (0301)
extern "C" int IBLIS_UserTravel(int nLevelId);   // the same (0540)
extern "C" int IBLIS_UserRespec();
extern "C" int IBLIS_WornSideBlows(int nPercent, int nToHit);   // 0624
extern "C" int IBLIS_SkillRaise(int nX, int nY, int nRange, int nLifePercent, int nManaPercent, int* pnUnitType, unsigned int* pnUnitId, int* pnX, int* pnY);   // 0628
extern "C" int IBLIS_SkillAllies(int nRange, IblisFoundUnit* aUnits, int nMax);   // 0632
extern "C" int IBLIS_ObjectReset(int nSquareX, int nSquareY);   // 0116
extern "C" int IBLIS_ObjectSound(const char* szSound);   // 0175
static int QuestExitSet(int nLevelId, int nExit, int nTargetLevelId);   // 0118
static int QuestDrop(const IblisMonsterDrop* pDrop, int nSquareX, int nSquareY);   // 0121
static int QuestSpawnMonster(const char* szMonster, int nSquareX, int nSquareY);
static int QuestSound(const char* szSound);
static int QuestTalkTaken();   // 0130
static int QuestText(const char* szStringKey, const char* szSound);
static int QuestScroll(const char* szStringKey, const char* szSound, int nSpeed);   // 0131
static int QuestLogSet(const char* szQuestKey, int nOrder, int bShown, const char* szTextKey, const char* szSound, int nSpeed);   // 0139
static int QuestMonsterSwap(int nLevelId, const char* szFrom, const char* szTo);   // 0140
static int QuestSquares(int nLevelId, const char* szSet, int bIn);   // 0148
static int QuestLevelSquare(int nLevelId, int nSquareX, int nSquareY, int nPillar, int nSol);   // 0161
static int QuestCinematic(const char* szName, int bLeave);   // 0169
static int QuestEnding(int nSquareX, int nSquareY, int nTicks, const char* szCinematic);   // 0174
static int QuestMenuLine(int nRow, const char* szKey, int nX, int nFlags, int nValue);   // 0154
static int QuestMenuShow(int nMenu, int bBig, int nSelected);
static int QuestMenuClose();
static int QuestMenuText(int nRow, const char* szText, int nX, int nFlags, int nValue);   // 0180
static int QuestMenuScroll(int nUpRow, int nDownRow, int nFirst, int nCount);
static int QuestGiveItem(const IblisGiveItem* pItem);   // 0181
static int QuestMonsterKill(int nLevelId, const char* szMonster, int bDrop);   // 0335
static int QuestItemRemove();   // 0337
static int QuestMonsterStat(int nLevelId, const char* szMonster, int nStat, int nValue, int nOp);   // 0340
static int QuestMonsterRemove(int nLevelId, const char* szMonster);   // 0343
static int QuestSoundLater(const char* szSound, int nTicks);   // 0344
static int QuestItemKeep(const char* szKey, unsigned int nItemId);   // 0345
static int QuestItemLay(const char* szKey, int nSquareX, int nSquareY);
static std::string& ItemSaveFolder();
static int QuestMissile(const char* szMissile, int nSquareX, int nSquareY);   // 0346
static int QuestPicture(const char* szKey);   // 0347
static int QuestObjectAdd(const char* szObject, int nSquareX, int nSquareY);   // 0348
static int QuestMonsterLeave(int nLevelId, const char* szMonster, const char* szSound, int nFrames);   // 0510
static int QuestPanelSet(const char* szQuest, int nState, const char* szTextKey, const char* szLastKey, const char* szLastSound, int bTell);   // 0511
static int QuestStateRead(int nQuest, int nState);   // 0517
static int QuestMonsterState(int nLevelId, const char* szMonster, const char* szState, int bSet);   // 0522
static int QuestRise(const char* szObject);   // 0523
static int QuestTreasure(const char* szTreasureClass);
static int QuestMonsterKind();   // 0541
static int QuestMonstersLeft(int nLevelId);
static int QuestPanelTitle(const char* szQuest, const char* szTitleKey);
static unsigned int QuestItemLaid(const char* szKey);   // 0351
extern "C" int IBLIS_HitAttackerStat(const char* szStat);   // D2Game/UNIT/SUnitDmg.cpp (0359)
extern "C" int IBLIS_HitAttackerLoseLife(int nLife);   // D2Game/UNIT/SUnitDmg.cpp (0360)
extern "C" int IBLIS_SkillAddStat(int nUnitType, unsigned int nUnitId, const char* szStat, int nDelta);   // D2Game/SKILLS/Skills.cpp (0379)
extern "C" int IBLIS_HitDefenderStat(const char* szStat);   // D2Game/UNIT/SUnitDmg.cpp (0379)
extern "C" int IBLIS_HitDefenderAddStat(const char* szStat, int nDelta);
extern "C" int IBLIS_HitReflect(int nDamage);
extern "C" int IBLIS_ClientCharFile(const char* szSuffix, char* szOut, int nMax);   // D2Client/UI/automap.cpp (0385)
extern "C" int IBLIS_ObjectTrapAt(const char* szSkill, int nSkillLevel, int nCasterLevel, int nSquareX, int nSquareY, int nFrames,
                                  int nTargetX, int nTargetY);   // D2Game/SKILLS/Skills.cpp (0386)
extern "C" int IBLIS_SkillUnitStat(int nUnitType, unsigned int nUnitId, const char* szStat);   // D2Game/SKILLS/Skills.cpp (0393)
extern "C" int IBLIS_SkillUnitMonster(int nUnitType, unsigned int nUnitId, const char** pszClass);
extern "C" int IBLIS_HitDefenderClone(int bDo);   // D2Game/UNIT/SUnitDmg.cpp (0361)
extern "C" int IBLIS_HitAttackerWeaponDecay(const char* szMark, int nBreak);   // D2Game/UNIT/SUnitDmg.cpp (0362)
static int QuestPlayerItem(const char* szCode, int bTake);   // 0156
static int QuestWayInSet(int nPlaceLevelId, int nOpen);
extern "C" int IBLIS_ItemUserHeal(int nLife, int nMana);
extern "C" int IBLIS_SkillStates(int nUnitType, unsigned int nUnitId, const char* szState, int nFrames, const char* szStats,
    const char* szAfterState, int nAfterFrames, int nEndLifeCost);
namespace
{
struct Behaviour
{
    std::string sKind, sMod;
    void* pfn;
};
// Function statics, not globals: State() can run before this file's globals are constructed.
std::map<std::string, Behaviour>& Behaviours()   // by name
{
    static std::map<std::string, Behaviour> aBehaviours;
    return aBehaviours;
}
std::string& Initialising()   // the mod whose code is running (its IblisModInit or a behaviour)
{
    static std::string s;
    return s;
}
std::string& BehaviourReport()
{
    static std::string s;
    return s;
}

// A mod's native library. On Linux it is the .so of the same name beside the .dll the manifest names (the Win32 layer
// there loads no Windows library), so one mod can carry both.
#ifdef __linux__
std::string NativeFile(const std::string& sDll)
{
    std::string sPath = sDll;
    if (sPath.size() > 4 && Lower(sPath.substr(sPath.size() - 4)) == ".dll")
        sPath.replace(sPath.size() - 4, 4, ".so");
    if (sPath.size() > 2 && sPath[1] == ':')   // Z:\ is the root
        sPath.erase(0, 2);
    for (char& c : sPath)
        if (c == '\\')
            c = '/';
    return sPath;
}
HMODULE OpenNative(const std::string& sPath)
{
    void* pLibrary = dlopen(NativeFile(sPath).c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!pLibrary)
        std::fprintf(stderr, "%s\n", dlerror());
    return static_cast<HMODULE>(pLibrary);
}
void* NativeSymbol(HMODULE hLibrary, const char* szName) { return dlsym(hLibrary, szName); }
#else
HMODULE OpenNative(const std::string& sPath) { return LoadLibraryA(sPath.c_str()); }
void* NativeSymbol(HMODULE hLibrary, const char* szName) { return reinterpret_cast<void*>(GetProcAddress(hLibrary, szName)); }
#endif
const char* const kBehaviourKinds[] = { "place.enter", "level.generate", "level.populate", "monster.ai", "skill.cast", "skill.damage", "missile.move", "item.use", "item.requirement", "monster.drop", "object.operate", "quest.event", "automap.draw", "combat.hit", "object.label", "skill.summon", "level.fixture", "cube.transmute", "worn.effect", "worn.item", "missile.hit", "missile.stop", "arrow.land", "ui.screen", "ui.panel" };

void NativeLog(const char* szLine);
void AppendFile(const std::string& sPath, const std::string& sText);
void WriteLockReport(ModState& tState);   // E6, at the end of the file
// a missile may have one behaviour of each of its kinds (engine/patches/0298): its hit and its stop are kept under names of their own
std::string BehaviourKey(const char* szKind, const char* szName)
{
    if (std::strncmp(szKind, "ui.", 3) == 0)
        return std::string("ui:") + szName;   // a screen and a panel can't both have a key
    return std::strcmp(szKind, "missile.hit") == 0 || std::strcmp(szKind, "missile.stop") == 0 ? std::string(szKind) + ":" + szName : szName;
}
int NativeRegister(const char* szKind, const char* szName, void* pfnBehaviour)
{
    if (!szKind || !szName || !*szName || !pfnBehaviour)
        return 0;
    if (!std::strncmp(szKind, "ui.", 3) && (szName[1] || *szName < 'A' || *szName > 'Z' || *szName == 'O'))
    {
        BehaviourReport() += "  " + Initialising() + ": " + szKind + " needs one uppercase letter other than O.\r\n";
        return 0;
    }
    bool bKnown = false;
    for (const char* szKnown : kBehaviourKinds)
        bKnown |= std::strcmp(szKind, szKnown) == 0;
    if (!bKnown)
    {
        BehaviourReport() += "  " + Initialising() + ": the kind \"" + szKind + "\" (of " + szName + ") isn't one this engine has\r\n";
        return 0;
    }
    const std::string sKey = BehaviourKey(szKind, szName);
    const auto it = Behaviours().find(sKey);
    if (it != Behaviours().end())
    {
        BehaviourReport() += "  " + std::string(szName) + " (" + szKind + "): registered by " + it->second.sMod + ", and again by " + Initialising() + ", which is refused\r\n";
        return 0;
    }
    Behaviours()[sKey] = Behaviour{ szKind, Initialising(), pfnBehaviour };
    BehaviourReport() += "  " + std::string(szName) + " (" + szKind + "): " + Initialising() + "\r\n";
    return 1;
}
int NativeLevelIdByName(const char* szName);
const void* NativeReadFile(const char* szPath, unsigned int* pnSize);

void LoadNatives(ModState& tState)
{
    for (auto& pMod : tState.aMods)
    {
        if (pMod->sNativeLibrary.empty())
            continue;
        const std::string sWho = "The mod \"" + pMod->sId + "\"";
        if (pMod->nNativeInterface != IBLIS_MOD_INTERFACE)
            Fail(sWho + " has a native library for the engine's interface " + std::to_string(pMod->nNativeInterface) + "; this engine has interface "
                + std::to_string(IBLIS_MOD_INTERFACE) + ". The mod needs a version built for it.");
        std::string sPath;
        if (pMod->eKind == Mod::Folder)
            sPath = pMod->sPath + pMod->sNativeLibrary;
        else if (pMod->eKind == Mod::Zip)
        {
            const std::string sKey = Lower(pMod->sNativeLibrary);
            const auto itEntry = pMod->aZip.find(sKey);
            if (itEntry != pMod->aZip.end())
                sPath = Unpack(*pMod, sKey, itEntry->second);
            // the rest of the library's own folder too (not its subfolders), so a library it loads from beside itself,
            // or a file it reads there, is found as in a folder mod (the Darkening's darkening_diablo.dll)
            const size_t nSlash = sKey.rfind('\\');
            const std::string sFolder = nSlash == std::string::npos ? std::string() : sKey.substr(0, nSlash + 1);
            for (const auto& tFile : pMod->aZip)
                if (tFile.first != sKey && tFile.first.compare(0, sFolder.size(), sFolder) == 0
                    && tFile.first.find('\\', sFolder.size()) == std::string::npos)
                    Unpack(*pMod, tFile.first, tFile.second);
        }
        else
            Fail(sWho + " is an .mpq with a native library: native libraries load from a folder or a .zip mod.");
        if (sPath.empty() || !IsFile(sPath))
            Fail(sWho + " names the native library " + pMod->sNativeLibrary + ", which isn't in the mod.");
        HMODULE hLibrary = OpenNative(sPath);
        if (!hLibrary)
            Fail(sWho + ": its native library " + pMod->sNativeLibrary + " didn't load (Windows error " + std::to_string(GetLastError())
                + "): it may be built for another platform (the engine is 64-bit) or need a library that's missing.");
        const IblisModInitFn pfnInit = reinterpret_cast<IblisModInitFn>(NativeSymbol(hLibrary, "IblisModInit"));
        if (!pfnInit)
            Fail(sWho + ": its native library " + pMod->sNativeLibrary + " has no IblisModInit (engine/include/IblisModApi.h).");
        static const std::string sVersion = kEngineVersion;
        // the library keeps the pointer: one per mod, for the game's life
        static std::vector<std::unique_ptr<IblisEngine>> aEngines;
        aEngines.push_back(std::make_unique<IblisEngine>());
        IblisEngine& tEngine = *aEngines.back();
        tEngine.nSize = sizeof(tEngine);
        tEngine.nInterface = IBLIS_MOD_INTERFACE;
        tEngine.szEngineVersion = sVersion.c_str();
        tEngine.szModId = pMod->sId.c_str();
        tEngine.Log = &NativeLog;
        tEngine.Register = &NativeRegister;
        tEngine.LevelIdByName = &NativeLevelIdByName;
        tEngine.ReadFile = &NativeReadFile;
        tEngine.AiAttack = &IBLIS_AiAttack;
        tEngine.AiApproach = &IBLIS_AiApproach;
        tEngine.AiWalkTo = &IBLIS_AiWalkTo;
        tEngine.AiFlee = &IBLIS_AiFlee;
        tEngine.AiIdle = &IBLIS_AiIdle;
        tEngine.AiSkill = &IBLIS_AiSkill;
        tEngine.AiRandom = &IBLIS_AiRandom;
        tEngine.SkillMissile = &IBLIS_SkillMissile;
        tEngine.SkillHit = &IBLIS_SkillHit;
        tEngine.SkillDamage = &IBLIS_SkillDamage;
        tEngine.SkillHeal = &IBLIS_SkillHeal;
        tEngine.SkillTownPortal = &IBLIS_SkillTownPortal;
        tEngine.UserMessage = &IBLIS_UserMessage;
        tEngine.ObjectTrap = &IBLIS_ObjectTrap;
        tEngine.ObjectBurst = &IBLIS_ObjectBurst;
        tEngine.UserItemSetBase = &IBLIS_UserItemSetBase;
        tEngine.UserExperience = &IBLIS_UserExperience;
        tEngine.SkillMove = &IBLIS_SkillMove;
        tEngine.SkillState = &IBLIS_SkillState;
        tEngine.SkillRandom = &IBLIS_SkillRandom;
        tEngine.SkillStates = &IBLIS_SkillStates;
        tEngine.MissileTurn = &IBLIS_MissileTurn;
        tEngine.MissileEnd = &IBLIS_MissileEnd;
        tEngine.MissileSpawn = &IBLIS_MissileSpawn;
        tEngine.MissileFindUnit = &IBLIS_MissileFindUnit;
        tEngine.SkillUnitLife = &IBLIS_SkillUnitLife;
        tEngine.MissileFindUnits = &IBLIS_MissileFindUnits;
        tEngine.SkillLifeCost = &IBLIS_SkillLifeCost;
        tEngine.ItemUserSkillLevel = &IBLIS_ItemUserSkillLevel;
        tEngine.ItemUserSetSkill = &IBLIS_ItemUserSetSkill;
        tEngine.ItemUserStat = &IBLIS_ItemUserStat;
        tEngine.SkillTargetItem = &IBLIS_SkillTargetItem;
        tEngine.SkillItemStat = &IBLIS_SkillItemStat;
        tEngine.SkillItemStats = &IBLIS_SkillItemStats;
        tEngine.SkillSetItemStat = &IBLIS_SkillSetItemStat;
        tEngine.SkillIdByName = &IBLIS_SkillIdByName;
        tEngine.SkillObjectTrap = &IBLIS_SkillObjectTrap;
        tEngine.SkillObjectSetTrap = &IBLIS_SkillObjectSetTrap;
        tEngine.SkillAreaLevel = &IBLIS_SkillAreaLevel;
        tEngine.SkillStateLeft = &IBLIS_SkillStateLeft;
        tEngine.SkillDestroyItem = &IBLIS_SkillDestroyItem;
        tEngine.StateRead = &IBLIS_StateRead;
        tEngine.StateWrite = &IBLIS_StateWrite;
        tEngine.ItemUserLife = &IBLIS_ItemUserLife;
        tEngine.ItemUserHeal = &IBLIS_ItemUserHeal;
        tEngine.ObjectSetMode = &IBLIS_ObjectSetMode;
        tEngine.ObjectDrop = &IBLIS_ObjectDrop;
        tEngine.ObjectSpawnMonster = &IBLIS_ObjectSpawnMonster;
        tEngine.ObjectSetSquare = &IBLIS_ObjectSetSquare;
        tEngine.ObjectSquareTaken = &IBLIS_ObjectSquareTaken;
        tEngine.UserItems = &IBLIS_UserItems;
        tEngine.UserTargetItem = &IBLIS_UserTargetItem;
        tEngine.UserAddStat = &IBLIS_UserAddStat;
        tEngine.UserIdentifyItem = &IBLIS_UserIdentifyItem;
        tEngine.UserTeleport = &IBLIS_UserTeleport;
        tEngine.UserCastSkill = &IBLIS_UserCastSkill;
        tEngine.UserGold = &IBLIS_UserGold;
        tEngine.ObjectReset = &IBLIS_ObjectReset;
        tEngine.ObjectSound = &IBLIS_ObjectSound;   // 0175
        tEngine.ExitSet = &QuestExitSet;
        tEngine.WayInSet = &QuestWayInSet;
        tEngine.QuestDrop = &QuestDrop;
        tEngine.QuestSpawnMonster = &QuestSpawnMonster;
        tEngine.QuestSound = &QuestSound;
        tEngine.QuestTalkTaken = &QuestTalkTaken;
        tEngine.QuestText = &QuestText;
        tEngine.QuestScroll = &QuestScroll;
        tEngine.QuestLogSet = &QuestLogSet;
        tEngine.QuestMonsterSwap = &QuestMonsterSwap;
        tEngine.QuestSquares = &QuestSquares;
        tEngine.QuestMenuLine = &QuestMenuLine;
        tEngine.QuestMenuShow = &QuestMenuShow;
        tEngine.QuestMenuClose = &QuestMenuClose;
        tEngine.QuestMenuText = &QuestMenuText;   // 0180
        tEngine.QuestMenuScroll = &QuestMenuScroll;
        tEngine.QuestGiveItem = &QuestGiveItem;   // 0181
        tEngine.QuestMonsterKill = &QuestMonsterKill;   // 0335
        tEngine.QuestItemRemove = &QuestItemRemove;   // 0337
        tEngine.QuestMonsterStat = &QuestMonsterStat;   // 0340
        tEngine.QuestMonsterRemove = &QuestMonsterRemove;   // 0343
        tEngine.QuestSoundLater = &QuestSoundLater;   // 0344
        tEngine.QuestItemKeep = &QuestItemKeep;   // 0345
        tEngine.QuestItemLay = &QuestItemLay;
        tEngine.QuestMissile = &QuestMissile;   // 0346
        tEngine.QuestPicture = &QuestPicture;   // 0347
        tEngine.QuestObjectAdd = &QuestObjectAdd;   // 0348
        tEngine.QuestMonsterLeave = &QuestMonsterLeave;   // 0510
        tEngine.QuestPanelSet = &QuestPanelSet;   // 0511
        tEngine.QuestStateRead = &QuestStateRead;   // 0517
        tEngine.QuestMonsterState = &QuestMonsterState;   // 0522
        tEngine.QuestRise = &QuestRise;   // 0523
        tEngine.QuestTreasure = &QuestTreasure;
        tEngine.QuestMonsterKind = &QuestMonsterKind;   // 0541
        tEngine.QuestMonstersLeft = &QuestMonstersLeft;
        tEngine.UserMessageText = &IBLIS_UserMessageText;
        tEngine.QuestPanelTitle = &QuestPanelTitle;
        tEngine.QuestItemLaid = &QuestItemLaid;   // 0351
        tEngine.HitAttackerStat = &IBLIS_HitAttackerStat;   // 0359
        tEngine.HitAttackerLoseLife = &IBLIS_HitAttackerLoseLife;   // 0360
        tEngine.HitDefenderClone = &IBLIS_HitDefenderClone;   // 0361
        tEngine.HitAttackerWeaponDecay = &IBLIS_HitAttackerWeaponDecay;   // 0362
        tEngine.SkillAddStat = &IBLIS_SkillAddStat;   // 0379
        tEngine.HitDefenderStat = &IBLIS_HitDefenderStat;
        tEngine.HitDefenderAddStat = &IBLIS_HitDefenderAddStat;
        tEngine.HitReflect = &IBLIS_HitReflect;
        tEngine.ClientCharacterFile = &IBLIS_ClientCharFile;   // 0385
        tEngine.ObjectTrapAt = &IBLIS_ObjectTrapAt;   // 0386
        tEngine.SkillUnitStat = &IBLIS_SkillUnitStat;   // 0393
        tEngine.SkillUnitMonster = &IBLIS_SkillUnitMonster;
        tEngine.AiAnimate = &IBLIS_AiAnimate;
        tEngine.AiState = &IBLIS_AiState;
        tEngine.ModSetting = &IBLIS_ModSetting;   // 0435
        tEngine.UserItemInfo = &IBLIS_UserItemInfo;   // 0198
        tEngine.CubeItemIsA = &IBLIS_CubeItemIsA;     // 0504
        tEngine.CubeTemper = &IBLIS_CubeTemper;
        tEngine.WornHeal = &IBLIS_WornHeal;           // 0505
        tEngine.WornStun = &IBLIS_WornStun;
        tEngine.WornDestroy = &IBLIS_WornDestroy;
        tEngine.TradeBegin = &IBLIS_TradeBegin;   // 0290
        tEngine.TradeAdd = &TradeAdd;
        tEngine.TradeOpen = &IBLIS_TradeOpen;
        tEngine.WornRandom = &IBLIS_WornRandom;   // 0292
        tEngine.WornStat = &IBLIS_WornStat;
        tEngine.WornCast = &IBLIS_WornCast;
        tEngine.WornSpendMana = &IBLIS_WornSpendMana;
        tEngine.WornRecharge = &IBLIS_WornRecharge;
        tEngine.WornRaise = &IBLIS_WornRaise;
        tEngine.WornDropAgain = &IBLIS_WornDropAgain;
        tEngine.WornLoseLife = &IBLIS_WornLoseLife;
        tEngine.WornWeapon = &IBLIS_WornWeapon;
        tEngine.WornEnhance = &IBLIS_WornEnhance;
        tEngine.SkillWears = &IBLIS_SkillWears;
        tEngine.MissileOwnerWears = &IBLIS_MissileOwnerWears;
        tEngine.MissileFindMissile = &IBLIS_MissileFindMissile;   // 0293
        tEngine.SkillCharges = &IBLIS_SkillCharges;   // 0294
        tEngine.SkillAs = &IBLIS_SkillAs;   // 0600
        tEngine.WornSkill = &IBLIS_WornSkill;   // 0604
        tEngine.WornState = &IBLIS_WornState;   // 0606
        tEngine.WornStateLeft = &IBLIS_WornStateLeft;
        tEngine.WornStateLonger = &IBLIS_WornStateLonger;
        tEngine.WornOverlay = &IBLIS_WornOverlay;
        tEngine.SkillBlindFront = &IBLIS_SkillBlindFront;   // 0608
        tEngine.SkillStateSooner = &IBLIS_SkillStateSooner;   // 0610
        tEngine.WornCharm = &IBLIS_WornCharm;   // 0527
        tEngine.WornNear = &IBLIS_WornNear;
        tEngine.SkillTauntAround = &IBLIS_SkillTauntAround;   // 0612
        tEngine.SkillShieldHit = &IBLIS_SkillShieldHit;   // 0613
        tEngine.SkillNextEnemy = &IBLIS_SkillNextEnemy;
        tEngine.MissileLob = &IBLIS_MissileLob;   // 0614
        tEngine.WornItemType = &IBLIS_WornItemType;   // 0615
        tEngine.HeldCharges = &IBLIS_HeldCharges;   // 0618
        tEngine.OwnSkillLevel = &IBLIS_OwnSkillLevel;
        tEngine.CastAs = &IBLIS_CastAs;
        tEngine.SkillFront = &IBLIS_SkillFront;   // 0620
        tEngine.SkillPalmHit = &IBLIS_SkillPalmHit;
        tEngine.WornWears = &IBLIS_WornWears;
        tEngine.UserGoldRoom = &IBLIS_UserGoldRoom;
        tEngine.UserRechargeItem = &IBLIS_UserRechargeItem;   // 0301
        tEngine.UserTravel = &IBLIS_UserTravel;   // 0540
        tEngine.UserRespec = &IBLIS_UserRespec;
        tEngine.WornSideBlows = &IBLIS_WornSideBlows;   // 0624
        tEngine.SkillRaise = &IBLIS_SkillRaise;   // 0628
        tEngine.SkillAllies = &IBLIS_SkillAllies;   // 0632
        tEngine.QuestPlayerItem = &QuestPlayerItem;
        tEngine.QuestLevelSquare = &QuestLevelSquare;
        tEngine.QuestCinematic = &QuestCinematic;
        tEngine.QuestEnding = &QuestEnding;
        Initialising() = pMod->sId;
        const int nBuilt = pfnInit(&tEngine);
        Initialising().clear();
        if (nBuilt != IBLIS_MOD_INTERFACE)
            Fail(sWho + ": its native library " + pMod->sNativeLibrary + " was built for the engine's interface " + std::to_string(nBuilt)
                + "; this engine has interface " + std::to_string(IBLIS_MOD_INTERFACE) + ". The mod needs a version built for it.");
    }
    // every behaviour a place names must be there
    for (auto& pMod : tState.aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            const auto Need = [&](const std::string& sName, const char* szKind, const char* szWhat) {
                const auto it = Behaviours().find(sName);
                if (it == Behaviours().end() || it->second.sKind != szKind)
                    Fail("The mod \"" + pMod->sId + "\": the place \"" + tPlace.sLevel + "\" calls \"" + sName + "\" " + szWhat
                        + ", and no native library in the profile registers a " + szKind + " behaviour of that name.");
            };
            if (!tPlace.sOnEnter.empty())
                Need(tPlace.sOnEnter, "place.enter", "when a player comes in");
            if (!tPlace.sD1Generate.empty())
                Need(tPlace.sD1Generate, "level.generate", "to make its level");
            if (!tPlace.sD1Automap.empty())
                Need(tPlace.sD1Automap, "automap.draw", "for its map");
            if (!tPlace.sPopulate.empty())
                Need(tPlace.sPopulate, "level.populate", "to plan its monsters");
            if (!tPlace.sHitRule.empty())
                Need(tPlace.sHitRule, "combat.hit", "for its attacks' chance to land");
            if (!tPlace.sDrop.empty())
                Need(tPlace.sDrop, "monster.drop", "for its monsters' drops");
        }
    }
    if (HasFlag("modreport") && !Behaviours().empty())
        AppendFile(tState.sBase + "ModReport.txt", "\r\nNative behaviours, by name (kind): the mod that registered each\r\n" + BehaviourReport());
}

// ---- Converted files ("convert"; docs/MODDING.md, "Converted files") ----
//
// A mod's converter makes, once, the files the mod doesn't carry (another game's art and sound, from the player's own
// copy) into a cache under %LOCALAPPDATA%\IblisEngine\Converted\<mod>-<version>\; the cache is then served as a folder
// behind the mod's own files. The conversion runs at start, before any native library loads or the game reads a
// file, with a window showing how far it has come; closing the window stops it, and the next start carries on.

std::string ReadModFile(Mod& tMod, const std::string& sRelative);

namespace
{
struct Conversion
{
    Mod* pMod = nullptr;
    std::string sCache;                    // with a trailing backslash
    std::mutex tLock;                      // the mod's files, the log
    std::map<std::string, std::string> aModFiles;
    std::atomic<unsigned int> nDone{0}, nTotal{0};
    std::string sWhat;
    std::atomic<bool> bStopped{false}, bFinished{false};
    std::string sLog;
};
Conversion* gpConversion = nullptr;

const void* __cdecl ConvertReadModFile(const char* szPath, unsigned int* pnSize)
{
    Conversion& c = *gpConversion;
    std::lock_guard<std::mutex> tGuard(c.tLock);
    std::string sKey = Lower(szPath ? szPath : "");
    std::replace(sKey.begin(), sKey.end(), '/', '\\');
    auto it = c.aModFiles.find(sKey);
    if (it == c.aModFiles.end())
        it = c.aModFiles.emplace(sKey, ReadModFile(*c.pMod, sKey)).first;
    if (pnSize)
        *pnSize = static_cast<unsigned int>(it->second.size());
    return it->second.empty() ? nullptr : it->second.data();
}

bool ConvertSafePath(const char* szPath)
{
    if (!szPath || !*szPath || szPath[0] == '\\' || szPath[0] == '/' || std::strchr(szPath, ':') || std::strstr(szPath, ".."))
        return false;
    return true;
}

std::string ConvertOutPath(const char* szPath)
{
    std::string s = gpConversion->sCache + Lower(szPath);
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

int __cdecl ConvertHasOutput(const char* szPath)
{
    return ConvertSafePath(szPath) && IsFile(ConvertOutPath(szPath)) ? 1 : 0;
}

int __cdecl ConvertWriteOutput(const char* szPath, const void* pData, unsigned int nSize)
{
    if (!ConvertSafePath(szPath) || (!pData && nSize))
        return 0;
    const std::string sOut = ConvertOutPath(szPath);
    if (!MakeFolders(sOut))
        return 0;
    // a file is whole or not there: written beside, then moved (each thread its own name)
    char szSuffix[32];
    wsprintfA(szSuffix, ".%lu.part", GetCurrentThreadId());
    const std::string sTemp = sOut + szSuffix;
    HANDLE hOut = CreateFileA(sTemp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (hOut == INVALID_HANDLE_VALUE)
        return 0;
    DWORD nWritten = 0;
    const bool bWritten = !nSize || (WriteFile(hOut, pData, nSize, &nWritten, nullptr) && nWritten == nSize);
    CloseHandle(hOut);
    if (!bWritten || !MoveFileExA(sTemp.c_str(), sOut.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        DeleteFileA(sTemp.c_str());
        return 0;
    }
    return 1;
}

void __cdecl ConvertProgress(unsigned int nDone, unsigned int nTotal, const char* szWhat)
{
    Conversion& c = *gpConversion;
    c.nTotal = nTotal;
    if (nDone > c.nDone)
        c.nDone = nDone;
    std::lock_guard<std::mutex> tGuard(c.tLock);
    c.sWhat = szWhat ? szWhat : "";
}

int __cdecl ConvertStopped()
{
    return gpConversion->bStopped ? 1 : 0;
}

void __cdecl ConvertLog(const char* szLine)
{
    Conversion& c = *gpConversion;
    std::lock_guard<std::mutex> tGuard(c.tLock);
    c.sLog += std::string(szLine ? szLine : "") + "\r\n";
}

#ifndef __linux__
// The progress window: a title, a line, a bar and "n of m", redrawn as the converter reports (Windows only: the Linux
// build's user32 has no painting, so there the converter runs without one)
LRESULT CALLBACK ConvertWindowProc(HWND hWnd, UINT nMsg, WPARAM wParam, LPARAM lParam)
{
    switch (nMsg)
    {
    case WM_CLOSE:
        if (gpConversion && !gpConversion->bFinished)
        {
            gpConversion->bStopped = true;   // the converter stops soon; what is made stays for next time
            return 0;
        }
        break;
    case WM_TIMER:
        InvalidateRect(hWnd, nullptr, FALSE);
        return 0;
    case WM_PAINT:
    {
        PAINTSTRUCT tPaint;
        HDC hDc = BeginPaint(hWnd, &tPaint);
        RECT tClient;
        GetClientRect(hWnd, &tClient);
        FillRect(hDc, &tClient, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        SetBkMode(hDc, TRANSPARENT);
        SetTextColor(hDc, RGB(200, 180, 140));
        HGDIOBJ hOld = SelectObject(hDc, GetStockObject(DEFAULT_GUI_FONT));
        const Conversion& c = *gpConversion;
        std::string sLine = c.bStopped ? "Stopping: what is made is kept, and the next start carries on."
            : "Making the mod's art and sound from your own game files. This is done once.";
        RECT tText = { 16, 14, tClient.right - 16, 34 };
        DrawTextA(hDc, sLine.c_str(), -1, &tText, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        const unsigned int nDone = c.nDone, nTotal = c.nTotal;
        RECT tBar = { 16, 44, tClient.right - 16, 64 };
        HBRUSH hFrame = CreateSolidBrush(RGB(120, 100, 70));
        FrameRect(hDc, &tBar, hFrame);
        DeleteObject(hFrame);
        if (nTotal)
        {
            RECT tFill = { tBar.left + 2, tBar.top + 2, tBar.left + 2 + static_cast<LONG>((tBar.right - tBar.left - 4) * static_cast<double>(nDone) / nTotal), tBar.bottom - 2 };
            HBRUSH hFill = CreateSolidBrush(RGB(150, 30, 20));
            FillRect(hDc, &tFill, hFill);
            DeleteObject(hFill);
        }
        char szCount[64];
        wsprintfA(szCount, nTotal ? "%u of %u files" : "Getting ready...", nDone, nTotal);
        RECT tCount = { 16, 72, tClient.right - 16, 92 };
        DrawTextA(hDc, szCount, -1, &tCount, DT_LEFT | DT_SINGLELINE);
        SelectObject(hDc, hOld);
        EndPaint(hWnd, &tPaint);
        return 0;
    }
    }
    return DefWindowProcA(hWnd, nMsg, wParam, lParam);
}
#endif

// Where a converter's source is: the first of the manifest's "search" places that holds it, or "".
std::string FindConvertSource(const Mod& tMod, const std::string& sFile, std::string& sLooked)
{
    for (const Mod::ConvertSearch& tWhere : tMod.aConvertSearch)
    {
        std::string sBase;
        if (tWhere.sRegistry.empty())
            sBase = ExeFolder();
        else
        {
            // HKEY_LOCAL_MACHINE, as a 32-bit program sees it (where GOG and the like write) and then as a 64-bit one
            char szValue[MAX_PATH] = {};
#ifndef __linux__   // the Linux build has no registry: a registry place finds nothing there
            for (const REGSAM nView : { static_cast<REGSAM>(KEY_WOW64_32KEY), static_cast<REGSAM>(KEY_WOW64_64KEY) })
            {
                HKEY hKey;
                if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, tWhere.sRegistry.c_str(), 0, KEY_READ | nView, &hKey) != ERROR_SUCCESS)
                    continue;
                DWORD nType = 0, nSize = sizeof(szValue) - 1;
                const bool bOk = RegQueryValueExA(hKey, tWhere.sValue.c_str(), nullptr, &nType, reinterpret_cast<BYTE*>(szValue), &nSize) == ERROR_SUCCESS
                    && (nType == REG_SZ || nType == REG_EXPAND_SZ);
                RegCloseKey(hKey);
                if (bOk)
                    break;
                szValue[0] = 0;
            }
#endif
            if (!szValue[0])
            {
                sLooked += "  (no " + tWhere.sRegistry + " " + tWhere.sValue + " in the registry)\r\n";
                continue;
            }
            sBase = szValue;
            if (!sBase.empty() && sBase.back() != '\\')
                sBase += '\\';
        }
        std::string sFolder = tWhere.sFolder;
        std::replace(sFolder.begin(), sFolder.end(), '/', '\\');
        if (!sFolder.empty() && sFolder != "." && sFolder.back() != '\\')
            sFolder += '\\';
        if (sFolder == ".")
            sFolder.clear();
        const std::string sPath = sBase + sFolder + sFile;
        if (IsFile(sPath))
            return sPath;
        sLooked += "  " + sPath + "\r\n";
    }
    return std::string();
}

// ---- Settings ("settings"; docs/MODDING.md, "Settings"; 0435) ----

// The Mods screen's choices since the game started ("mod:id" lower case -> 0 or 1): Apply sets them, and the running
// game follows them at once (its command line, the settings file's flags included, is read once, at start).
std::map<std::string, int>& SettingChoices()
{
    static std::map<std::string, int> aChoices;
    return aChoices;
}

std::string SettingKey(const Mod& tMod, const Mod::Setting& tSetting)
{
    return Lower(tMod.sId + ":" + tSetting.sId);
}

// -modsetting MOD:ID=on|off on the line (the command line's, then the settings file's): the first for the key; -1 none.
int SettingFlag(const std::string& sKey)
{
    for (const char* p = IBLIS_CommandLine(); p && *p; ++p)
    {
        if (!((p[0] == '-' || p[0] == '/') && _strnicmp(p + 1, "modsetting", 10) == 0 && (p[11] == ' ' || p[11] == '\t')))
            continue;
        const char* q = p + 11;
        while (*q == ' ' || *q == '\t')
            ++q;
        const char* szEnd = q;
        while (*szEnd && *szEnd != ' ' && *szEnd != '\t')
            ++szEnd;
        const std::string sToken(q, szEnd - q);
        const size_t nEq = sToken.find('=');
        if (nEq == std::string::npos || Lower(sToken.substr(0, nEq)) != sKey)
            continue;
        const std::string sValue = Lower(sToken.substr(nEq + 1));
        if (sValue == "on" || sValue == "1")
            return 1;
        if (sValue == "off" || sValue == "0")
            return 0;
    }
    return -1;
}

// Whether a setting's "needs" isn't to be had: its file is in none of the mod's "convert" places (looked for once).
bool SettingLacking(const Mod& tMod, const Mod::Setting& tSetting)
{
    if (tSetting.sNeeds.empty())
        return false;
    static std::map<std::string, bool> aLacking;
    const std::string sKey = SettingKey(tMod, tSetting);
    const auto it = aLacking.find(sKey);
    if (it != aLacking.end())
        return it->second;
    std::string sLooked;
    const bool bLacking = tMod.aConvertSearch.empty() || FindConvertSource(tMod, tSetting.sNeeds, sLooked).empty();
    aLacking[sKey] = bLacking;
    return bLacking;
}

// A setting's value: off without what it needs; else the Mods screen's choice, else -modsetting, else its default.
bool SettingOn(const Mod& tMod, const Mod::Setting& tSetting)
{
    if (SettingLacking(tMod, tSetting))
        return false;
    const std::string sKey = SettingKey(tMod, tSetting);
    const auto it = SettingChoices().find(sKey);
    if (it != SettingChoices().end())
        return it->second != 0;
    const int nFlag = SettingFlag(sKey);
    return nFlag < 0 ? tSetting.bDefault : nFlag != 0;
}
}

void ConvertMods(ModState& tState)
{
    for (auto& pMod : tState.aMods)
    {
        if (pMod->sConvertLibrary.empty())
            continue;
        const std::string sWho = "The mod \"" + pMod->sId + "\"";
        char szLocal[MAX_PATH];
        const DWORD nLocal = IBLIS_PortableFolder() ? 0 : GetEnvironmentVariableA("LOCALAPPDATA", szLocal, MAX_PATH);
        const std::string sCache = (nLocal && nLocal < MAX_PATH ? std::string(szLocal) + "\\IblisEngine\\Converted\\" : ExeFolder() + "Converted\\")
            + pMod->sId + "-" + pMod->sConvertVersion + "\\";
        const std::string sDone = sCache + "converted.ok";
        if (!IsFile(sDone))
        {
            // the sources
            std::vector<std::string> aNames, aPaths;
            std::string sMissing;
            for (const Mod::ConvertSource& tSource : pMod->aConvertSources)
            {
                std::string sLooked;
                const std::string sPath = FindConvertSource(*pMod, tSource.sFile, sLooked);
                if (sPath.empty() && !tSource.bOptional)
                    sMissing += tSource.sFile + ", looked for at\r\n" + sLooked;
                aNames.push_back(tSource.sFile);
                aPaths.push_back(sPath);
            }
            if (!sMissing.empty())
                Fail(sWho + " makes its files from your own copy of another game, and these aren't to be found:\r\n" + sMissing
                    + "Copy them into the game's folder, or install that game where the mod looks.");
            // the converter, from the mod (a .zip's unpacked with the rest of its folder, as a native library is)
            std::string sLibrary;
            if (pMod->eKind == Mod::Folder)
                sLibrary = pMod->sPath + pMod->sConvertLibrary;
            else if (pMod->eKind == Mod::Zip)
            {
                const std::string sKey = Lower(pMod->sConvertLibrary);
                const auto itEntry = pMod->aZip.find(sKey);
                if (itEntry != pMod->aZip.end())
                    sLibrary = Unpack(*pMod, sKey, itEntry->second);
                const size_t nSlash = sKey.rfind('\\');
                const std::string sFolder = nSlash == std::string::npos ? std::string() : sKey.substr(0, nSlash + 1);
                for (const auto& tFile : pMod->aZip)
                    if (tFile.first != sKey && tFile.first.compare(0, sFolder.size(), sFolder) == 0 && tFile.first.find('\\', sFolder.size()) == std::string::npos)
                        Unpack(*pMod, tFile.first, tFile.second);
            }
            else
                Fail(sWho + " is an .mpq with a converter: converters load from a folder or a .zip mod.");
            if (sLibrary.empty() || !IsFile(sLibrary))
                Fail(sWho + " names the converter " + pMod->sConvertLibrary + ", which isn't in the mod.");
            HMODULE hLibrary = LoadLibraryA(sLibrary.c_str());
            if (!hLibrary)
                Fail(sWho + ": its converter " + pMod->sConvertLibrary + " didn't load (Windows error " + std::to_string(GetLastError()) + ").");
            const IblisModConvertFn pfnConvert = reinterpret_cast<IblisModConvertFn>(GetProcAddress(hLibrary, "IblisModConvert"));
            if (!pfnConvert)
                Fail(sWho + ": its converter " + pMod->sConvertLibrary + " has no IblisModConvert (engine/include/IblisModApi.h).");
            if (!MakeFolders(sCache))
                Fail(sWho + ": the cache " + sCache + " can't be made.");

            Conversion tConversion;
            tConversion.pMod = pMod.get();
            tConversion.sCache = sCache;
            gpConversion = &tConversion;
            std::vector<const char*> aszNames, aszPaths;
            for (size_t i = 0; i < aNames.size(); ++i)
            {
                aszNames.push_back(aNames[i].c_str());
                aszPaths.push_back(aPaths[i].empty() ? nullptr : aPaths[i].c_str());
            }
            IblisConvertHost tHost = {};
            tHost.nSize = sizeof(tHost);
            tHost.nSources = static_cast<int>(aszNames.size());
            tHost.aszSourceNames = aszNames.data();
            tHost.aszSourcePaths = aszPaths.data();
            tHost.ReadModFile = ConvertReadModFile;
            tHost.HasOutput = ConvertHasOutput;
            tHost.WriteOutput = ConvertWriteOutput;
            tHost.Progress = ConvertProgress;
            tHost.Stopped = ConvertStopped;
            tHost.Log = ConvertLog;
            const DWORD nStart = GetTickCount();

#ifdef __linux__
            HWND hWnd = nullptr;
#else
            WNDCLASSA tClass = {};
            tClass.lpfnWndProc = ConvertWindowProc;
            tClass.hInstance = GetModuleHandleA(nullptr);
            tClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
            tClass.lpszClassName = "IblisEngineConvert";
            RegisterClassA(&tClass);
            const std::string sTitle = "Iblis Engine: " + pMod->sId;
            const int nWidth = 520, nHeight = 140;
            HWND hWnd = CreateWindowExA(0, tClass.lpszClassName, sTitle.c_str(), WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                (GetSystemMetrics(SM_CXSCREEN) - nWidth) / 2, (GetSystemMetrics(SM_CYSCREEN) - nHeight) / 2, nWidth, nHeight,
                nullptr, nullptr, tClass.hInstance, nullptr);
            if (hWnd)
            {
                ShowWindow(hWnd, SW_SHOW);
                SetTimer(hWnd, 1, 100, nullptr);
            }
#endif
            int nResult = 0;
            std::thread tWorker([&]() { nResult = pfnConvert(&tHost); tConversion.bFinished = true; });
            while (!tConversion.bFinished)
            {
#ifndef __linux__
                MSG tMsg;
                while (PeekMessageA(&tMsg, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&tMsg);
                    DispatchMessageA(&tMsg);
                }
#endif
                Sleep(15);
            }
            tWorker.join();
#ifndef __linux__
            if (hWnd)
                DestroyWindow(hWnd);
#endif
            gpConversion = nullptr;
#ifndef __linux__   // never reached there: the Linux build loads no library
            FreeLibrary(hLibrary);
#endif
            char szTime[64];
            wsprintfA(szTime, "%lu s", (GetTickCount() - nStart) / 1000);
            AppendFile(sCache + "convert.log", tConversion.sLog + (nResult ? "Finished in " : "Stopped after ") + szTime + "\r\n");
            if (HasFlag("modlog"))
                AppendFile(tState.sBase + "ModLog.txt", "Converted files of " + pMod->sId + " (" + szTime + "):\r\n" + tConversion.sLog);
            if (tConversion.bStopped)
                Fail(sWho + ": making its files was stopped. What was made is kept; the next start carries on.");
            if (!nResult)
                Fail(sWho + ": its files couldn't be made from your game's files:\r\n" + tConversion.sLog.substr(0, 2000));
            AppendFile(sDone, pMod->sConvertVersion + "\r\n");
        }
        pMod->pConverted = std::make_shared<Mod>();
        pMod->pConverted->eKind = Mod::Folder;
        pMod->pConverted->sId = pMod->sId + " (converted)";
        pMod->pConverted->sPath = sCache;
    }
}

const ModState& State()
{
    static ModState sState;
    static bool bLoaded = false;
    if (bLoaded)
        return sState;
    bLoaded = true;

    const std::string sProfile = ProfileArgument();
    if (sProfile.empty())
        return sState;
    if (!ValidName(sProfile))
        Fail("-profile \"" + sProfile + "\": a profile name is letters, digits, '-', '_' and '.'.");
    sState.sBase = ExeFolder();
    const std::string sFile = sState.sBase + "Profiles\\" + sProfile + ".txt";

    auto missing = [](const std::string& sProblem) -> const ModState& {
        if (HasFlag("server"))
            Fail(sProblem);
        // Never expose a profile's saves to a partially loaded mod list.
        sState = ModState{};
        std::string sMessage = sProblem + "\n\nStarting without mods. Your profile and its saves are unchanged.";
        if (!HasFlag("nomodmenu"))
            sMessage += "\nOpen Mods on the main menu to fix the profile or choose another one.";
        MessageBoxA(nullptr, sMessage.c_str(), "Iblis Engine: mods", MB_OK | MB_ICONWARNING);
        return sState;
    };

    HANDLE hFile = CreateFileA(sFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        const DWORD nError = GetLastError();
        if (nError == ERROR_FILE_NOT_FOUND || nError == ERROR_PATH_NOT_FOUND)
            return missing("Profile file not found: " + sFile);
        Fail("Can't open " + sFile + " (error " + std::to_string(nError) + ").");
    }
    std::string sText;
    char aBuffer[4096];
    DWORD nRead = 0;
    while (sText.size() < 65536 && ReadFile(hFile, aBuffer, sizeof(aBuffer), &nRead, nullptr) && nRead)
        sText.append(aBuffer, nRead);
    CloseHandle(hFile);

    // One mod id per line; text after '#' is a comment.
    const std::string sMods = sState.sBase + "Mods\\";
    size_t nStart = 0;
    while (nStart < sText.size())
    {
        size_t nEnd = sText.find('\n', nStart);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        std::string sLine = sText.substr(nStart, nEnd - nStart);
        nStart = nEnd + 1;
        const size_t nHash = sLine.find('#');
        if (nHash != std::string::npos)
            sLine.resize(nHash);
        const size_t nFirst = sLine.find_first_not_of(" \t\r");
        if (nFirst == std::string::npos)
            continue;
        sLine = sLine.substr(nFirst, sLine.find_last_not_of(" \t\r") - nFirst + 1);
        if (!ValidName(sLine))
            Fail("Profile \"" + sProfile + "\": \"" + sLine + "\" isn't a mod id (letters, digits, '-', '_' and '.').");
        for (const auto& pOther : sState.aMods)
        {
            if (_stricmp(pOther->sId.c_str(), sLine.c_str()) == 0)
                Fail("Profile \"" + sProfile + "\" lists the mod \"" + sLine + "\" twice.");
        }
        const bool bFolder = IsFolder(sMods + sLine), bMpq = IsFile(sMods + sLine + ".mpq"), bZip = IsFile(sMods + sLine + ".zip");
        if (bFolder + bMpq + bZip > 1)
            Fail("The mod \"" + sLine + "\" is in " + sMods + " more than once (as a folder, an .mpq or a .zip): keep one.");
        if (!bFolder && !bMpq && !bZip)
            return missing("Profile \"" + sProfile + "\" needs the missing mod \"" + sLine + "\" in " + sMods);
        auto pMod = std::make_unique<Mod>();
        pMod->sId = sLine;
        if (bFolder)
        {
            pMod->eKind = Mod::Folder;
            pMod->sPath = sMods + sLine + "\\";
        }
        else if (bMpq)
        {
            pMod->eKind = Mod::Mpq;
            pMod->sPath = sMods + sLine + ".mpq";
        }
        else
        {
            pMod->eKind = Mod::Zip;
            pMod->sPath = sMods + sLine + ".zip";
            ReadZip(*pMod);
        }
        sState.aListed.push_back(sLine);
        sState.aMods.push_back(std::move(pMod));
    }
    sState.sProfile = sProfile;
    for (auto& pMod : sState.aMods)
        ReadManifest(*pMod);
    SortMods(sState);
    if (HasFlag("modreport"))
    {
        WriteReport(sState);
        WriteLockReport(sState);
    }
    sState.bActive = true;
    sState.bLog = HasFlag("modlog");
    if (sState.bLog)
    {
        HANDLE hLog = CreateFileA((sState.sBase + "ModLog.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (hLog != INVALID_HANDLE_VALUE)
        {
            std::string sHeader = "Profile " + sProfile + ", mods in load order:\r\n";
            for (const auto& pMod : sState.aMods)
                sHeader += "  " + pMod->sPath + "\r\n";
            sHeader += "Files served from a mod (each once):\r\n";
            DWORD nWritten = 0;
            WriteFile(hLog, sHeader.data(), static_cast<DWORD>(sHeader.size()), &nWritten, nullptr);
            CloseHandle(hLog);
        }
    }
    ConvertMods(sState);   // before any library loads or the game reads a file (docs/MODDING.md, "Converted files")
    LoadNatives(sState);   // after the report and the log, so a library's lines land in both
    return sState;
}

// -modlog: a file served from a mod, the first time it is.
void LogServed(const std::string& sName, const std::string& sFrom)
{
    static std::vector<std::string> aLogged;
    const std::string sKey = Lower(sName);
    for (const std::string& sDone : aLogged)
    {
        if (sDone == sKey)
            return;
    }
    aLogged.push_back(sKey);
    HANDLE hLog = CreateFileA((State().sBase + "ModLog.txt").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hLog == INVALID_HANDLE_VALUE)
        return;
    const std::string sLine = "  " + sName + "  <-  " + sFrom + "\r\n";
    DWORD nWritten = 0;
    WriteFile(hLog, sLine.data(), static_cast<DWORD>(sLine.size()), &nWritten, nullptr);
    CloseHandle(hLog);
}
}

// The profile's name, or "" without -profile.
// The player classes: 1.14d's seven, then each mod's "classes" in load order. Class ids are positions in this list,
// so a mod's charstats.txt, playerclass.txt and plrtype.txt rows are added in the same order.
static const ModClass* ModClassAt(int nClass)
{
    if (nClass < 7)
        return nullptr;
    int n = 7;
    for (const auto& pMod : State().aMods)
        for (const ModClass& tClass : pMod->aClasses)
            if (n++ == nClass)
                return &tClass;
    return nullptr;
}

// The weapon-picked forms the profile's mods give with their manifests' "forms" (docs/MODDING.md, "Forms"), for D2Game
// SKILLS/SkillDruid.cpp (engine/patches/0162). A later mod's form for a skill comes first, so it wins.
static std::vector<const ModForm*> ModForms()
{
    std::vector<const ModForm*> aForms;
    const auto& aMods = State().aMods;
    for (auto it = aMods.rbegin(); it != aMods.rend(); ++it)
        for (const ModForm& tForm : (*it)->aForms)
            aForms.push_back(&tForm);
    return aForms;
}

static const ModFormRule* ModFormRuleAt(int nForm, int nRule)
{
    const std::vector<const ModForm*> aForms = ModForms();
    if (nForm < 0 || nForm >= (int)aForms.size() || nRule < 0 || nRule >= (int)aForms[nForm]->aRules.size())
        return nullptr;
    return &aForms[nForm]->aRules[nRule];
}

extern "C" int IBLIS_ModFormCount()
{
    return (int)ModForms().size();
}

extern "C" const char* IBLIS_ModFormSkill(int nForm)
{
    const std::vector<const ModForm*> aForms = ModForms();
    return nForm >= 0 && nForm < (int)aForms.size() ? aForms[nForm]->sSkill.c_str() : "";
}

extern "C" int IBLIS_ModFormRuleCount(int nForm)
{
    const std::vector<const ModForm*> aForms = ModForms();
    return nForm >= 0 && nForm < (int)aForms.size() ? (int)aForms[nForm]->aRules.size() : 0;
}

extern "C" const char* IBLIS_ModFormRule(int nForm, int nRule, int* pbTwoHanded)
{
    const ModFormRule* pRule = ModFormRuleAt(nForm, nRule);
    if (pbTwoHanded)
        *pbTwoHanded = pRule && pRule->bTwoHanded;
    return pRule ? pRule->sState.c_str() : "";
}

extern "C" int IBLIS_ModFormRuleTypeCount(int nForm, int nRule)
{
    const ModFormRule* pRule = ModFormRuleAt(nForm, nRule);
    return pRule ? (int)pRule->aItemTypes.size() : 0;
}

extern "C" const char* IBLIS_ModFormRuleType(int nForm, int nRule, int nType)
{
    const ModFormRule* pRule = ModFormRuleAt(nForm, nRule);
    return pRule && nType >= 0 && nType < (int)pRule->aItemTypes.size() ? pRule->aItemTypes[nType].c_str() : "";
}

extern "C" const char* IBLIS_ModFormRuleMissile(int nForm, int nRule)
{
    const ModFormRule* pRule = ModFormRuleAt(nForm, nRule);
    return pRule ? pRule->sMissile.c_str() : "";
}

// The pull skills the profile's mods give with their manifests' "pulls" (docs/MODDING.md, "Pulls"), for D2Game
// SKILLS/SkillDruid.cpp (engine/patches/0168).
static std::vector<const ModPull*> ModPulls()
{
    std::vector<const ModPull*> aPulls;
    for (const auto& pMod : State().aMods)
        for (const ModPull& tPull : pMod->aPulls)
            aPulls.push_back(&tPull);
    return aPulls;
}

extern "C" int IBLIS_ModPullCount()
{
    return (int)ModPulls().size();
}

extern "C" const char* IBLIS_ModPullSkill(int nPull)
{
    const std::vector<const ModPull*> aPulls = ModPulls();
    return nPull >= 0 && nPull < (int)aPulls.size() ? aPulls[nPull]->sSkill.c_str() : "";
}

extern "C" int IBLIS_ModPullBossStun(int nPull)
{
    const std::vector<const ModPull*> aPulls = ModPulls();
    return nPull >= 0 && nPull < (int)aPulls.size() ? aPulls[nPull]->nBossStun : 0;
}

// Whether a mod in the profile turns on one of D2R's events with its manifest's "events" (docs/MODDING.md, "Events"):
// "pandemonium", the Pandemonium keys' and organs' cube portals in Harrogath (D2Game/Quests/a1q4.cpp).
extern "C" int IBLIS_ModEvent(const char* szEvent)
{
    for (const auto& pMod : State().aMods)
        for (const std::string& sEvent : pMod->aEvents)
            if (sEvent == szEvent)
                return 1;
    return 0;
}

// Whether a mod in the profile gives charms an inventory tab of their own ("charmInventory"; engine/patches/0648).
extern "C" int IBLIS_ModCharmInventory()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bCharmInventory)
            return 1;
    return 0;
}

// Whether a mod in the profile lets mercenaries wear gloves, boots and a belt ("mercenaryGear"; engine/patches/0653).
extern "C" int IBLIS_ModMercenaryGear()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bMercenaryGear)
            return 1;
    return 0;
}

// "cowPortalAfterKing", "bulkPoints" and "baalWaveDelay" (0675): whether the cow portal opens for a character that killed
// the Cow King, whether Ctrl and Shift spend several points at a click, and the percent of 1.14d's pauses between
// Baal's waves, the shortest a mod in the profile asks for.
extern "C" int IBLIS_ModCowPortalAfterKing()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bCowPortalAfterKing)
            return 1;
    return 0;
}

// Whether a mod in the profile has Project Diablo 2's rules for weapon attacks ("combatRebalance"; engine/patches/0678).
extern "C" int IBLIS_ModCombatRebalance()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bCombatRebalance)
            return 1;
    return 0;
}

// Whether a mod in the profile has Mana Burn's drain counted once in a melee hit ("manaBurnFix"; engine/patches/0681).
extern "C" int IBLIS_ModManaBurnFix()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bManaBurnFix)
            return 1;
    return 0;
}

extern "C" int IBLIS_ModBulkPoints()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bBulkPoints)
            return 1;
    return 0;
}

extern "C" int IBLIS_ModBaalWaveDelay()
{
    int nDelay = 100;
    for (const auto& pMod : State().aMods)
        nDelay = std::min(nDelay, pMod->nBaalWaveDelay);
    return nDelay;
}

// Whether a mod in the profile has the stash in the mods' frame, a tab for each page ("stashPageTabs"; engine/patches/0661).
extern "C" int IBLIS_ModStashPageTabs()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bStashPageTabs)
            return 1;
    return 0;
}

// Whether a mod in the profile has the stats panel beside the character sheet ("advancedStats"; engine/patches/0661).
extern "C" int IBLIS_ModAdvancedStats()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bAdvancedStats)
            return 1;
    return 0;
}

// Whether a mod in the profile shows what an item's affixes can roll in its popup ("affixRanges"; engine/patches/0661).
extern "C" int IBLIS_ModAffixRanges()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bAffixRanges)
            return 1;
    return 0;
}

// The shared stash's page count a mod in the profile asks for with its manifest's "sharedStashPages" (the most any
// asks for), 0 without one: D2R's Personal and Shared stash tabs (D2Game PLAYER/PlrSave.cpp, D2Client UI/inv.cpp).
extern "C" int IBLIS_ModSharedStashPages()
{
    int nPages = 0;
    for (const auto& pMod : State().aMods)
        if (pMod->nSharedStashPages > nPages)
            nPages = pMod->nSharedStashPages;
    return nPages;
}

namespace
{
int LevelIdByName(const std::string& sName);
}

// Maps (engine/patches/0654, docs/MODDING.md "Maps"): the first mod in the profile with a manifest "maps" gives the items
// that open a level of their own, each map's levels (one a run) and boss, and how they drop. D2Game MONSTER/MonsterUnique.cpp.
static const Mod* MapsMod()
{
    for (const auto& pMod : State().aMods)
        if (!pMod->aMaps.empty())
            return pMod.get();
    return 0;
}

extern "C" int IBLIS_ModMapCount()
{
    const Mod* pMod = MapsMod();
    return pMod ? (int)pMod->aMaps.size() : 0;
}

// The map an item code (as items.txt keeps it, padded with spaces) opens, -1 for none.
extern "C" int IBLIS_ModMapOfItem(unsigned int nCode)
{
    const int nMaps = IBLIS_ModMapCount();
    for (int i = 0; i < nMaps; ++i)
    {
        unsigned int n = 0;
        for (int j = 3; j >= 0; --j)
            n = n << 8 | (unsigned char)(MapsMod()->aMaps[i].szCode[j] ? MapsMod()->aMaps[i].szCode[j] : ' ');
        if (n == nCode)
            return i;
    }
    return -1;
}

// The level a map's run nRun (from 0) opens, 0 past its last.
extern "C" int IBLIS_ModMapLevel(int nMap, int nRun)
{
    if (nMap < 0 || nMap >= IBLIS_ModMapCount() || nRun < 0 || nRun >= (int)MapsMod()->aMaps[nMap].aLevels.size())
        return 0;
    const std::string& sLevel = MapsMod()->aMaps[nMap].aLevels[nRun];
    const int nLevel = LevelIdByName(sLevel);
    if (nLevel <= 0)
        Fail("The mod \"" + MapsMod()->sId + "\": \"maps\" names the level \"" + sLevel + "\", which levels.txt has no row for.");
    return nLevel;
}

// The resistance no monster on nLevel is immune by ("noImmune" of the map it belongs to), 0 without one.
extern "C" int IBLIS_ModMapNoImmune(int nLevel)
{
    if (const Mod* pMod = nLevel > 0 ? MapsMod() : 0)
        for (const Mod::Map& tMap : pMod->aMaps)
            for (const std::string& sLevel : tMap.aLevels)
                if (LevelIdByName(sLevel) == nLevel)
                    return tMap.nNoImmune;
    return 0;
}

// Whether the maps have a tab of their own in the shared stash.
extern "C" int IBLIS_ModMapStashTab()
{
    const Mod* pMod = MapsMod();
    return pMod && pMod->bMapStashTab;
}

extern "C" int IBLIS_ModMapPlainBosses()
{
    const Mod* pMod = MapsMod();
    return pMod && pMod->bMapPlainBosses;
}

// A map's boss: the first is the one that ends it, those after come with it. 0 past the last.
extern "C" const char* IBLIS_ModMapBossAt(int nMap, int nBoss)
{
    return nMap >= 0 && nMap < IBLIS_ModMapCount() && nBoss >= 0 && nBoss < (int)MapsMod()->aMaps[nMap].aBosses.size()
        ? MapsMod()->aMaps[nMap].aBosses[nBoss].c_str() : 0;
}

extern "C" const char* IBLIS_ModMapBoss(int nMap)
{
    return IBLIS_ModMapBossAt(nMap, 0);
}

// The treasure class maps drop from and the chance of a monster of nKind (0 normal, 1 champion, 2 unique or minion,
// 3 superunique), in ten thousandths; 0 without one.
extern "C" const char* IBLIS_ModMapTreasure(int nKind, int* pnChance)
{
    const Mod* pMod = MapsMod();
    if (!pMod || pMod->sMapTreasure.empty() || nKind < 0 || nKind > 3)
        return 0;
    *pnChance = pMod->aMapChance[nKind];
    return pMod->sMapTreasure.c_str();
}

extern "C" int IBLIS_StateRead(const char* szModId, unsigned int nPlayerId, int nDifficulty, void* pBuffer, int nMax);
extern "C" int IBLIS_StateWrite(const char* szModId, unsigned int nPlayerId, int nDifficulty, const void* pData, int nSize);

// The same for what the monsters of a terrorized zone drop from besides ("zone").
extern "C" const char* IBLIS_ModMapZoneTreasure(int nKind, int* pnChance)
{
    const Mod* pMod = MapsMod();
    if (!pMod || pMod->sMapZoneTreasure.empty() || nKind < 0 || nKind > 3)
        return 0;
    *pnChance = pMod->aMapZoneChance[nKind];
    return pMod->sMapZoneTreasure.c_str();
}

// The character's atlas: a bit for each map whose boss he has killed, by the map's item code so that a changed list
// keeps it (his state file's Hell block: the codes). nAdd: the map to add, -1 for none.
extern "C" unsigned int IBLIS_ModMapAtlas(unsigned int nPlayerId, int nAdd)
{
    const Mod* pMod = MapsMod();
    if (!pMod)
        return 0;
    char aCodes[64][4];
    const int nSize = IBLIS_StateRead(pMod->sId.c_str(), nPlayerId, 2, aCodes, sizeof(aCodes));
    int nCodes = nSize > 0 ? (nSize > (int)sizeof(aCodes) ? (int)sizeof(aCodes) : nSize) / 4 : 0;
    unsigned int nBits = 0;
    for (int i = 0; i < nCodes; ++i)
        for (size_t j = 0; j < pMod->aMaps.size(); ++j)
            if (!memcmp(aCodes[i], pMod->aMaps[j].szCode, 4))
                nBits |= 1u << j;
    if (nAdd >= 0 && nAdd < (int)pMod->aMaps.size() && !(nBits & 1u << nAdd) && nCodes < 64)
    {
        memcpy(aCodes[nCodes++], pMod->aMaps[nAdd].szCode, 4);
        if (IBLIS_StateWrite(pMod->sId.c_str(), nPlayerId, 2, aCodes, nCodes * 4))
            nBits |= 1u << nAdd;
    }
    return nBits;
}

// The percent the character's atlas adds to the chance of a map and to magic find in maps.
extern "C" int IBLIS_ModMapAtlasBonus(unsigned int nPlayerId)
{
    const Mod* pMod = MapsMod();
    int n = 0;
    if (pMod)
        for (unsigned int nBits = IBLIS_ModMapAtlas(nPlayerId, -1); nBits; nBits &= nBits - 1)
            n += pMod->nMapAtlas;
    return n;
}

// When nMap is the "endless" one: its boss's treasure class from depth 1, and in pnPerDepth[4] what each depth adds: the
// monsters' life and damage percent, points off the players' resistances, percent of a further drop. 0 for other maps.
extern "C" const char* IBLIS_ModMapEndless(int nMap, int* pnPerDepth)
{
    const Mod* pMod = MapsMod();
    if (!pMod || nMap < 0 || nMap >= (int)pMod->aMaps.size() || pMod->sMapEndless != pMod->aMaps[nMap].szCode)
        return 0;
    memcpy(pnPerDepth, pMod->aMapPerDepth, sizeof(pMod->aMapPerDepth));
    return pMod->sMapEndlessTreasure.c_str();
}

// The deepest depth whose boss the character has killed, nDepth kept as it when that is deeper (his state file's
// Nightmare block, which maps, being Hell's, don't otherwise use).
extern "C" int IBLIS_ModMapDeepest(unsigned int nPlayerId, int nDepth)
{
    const Mod* pMod = MapsMod();
    int nDeepest = 0;
    if (!pMod || IBLIS_StateRead(pMod->sId.c_str(), nPlayerId, 1, &nDeepest, sizeof(nDeepest)) != sizeof(nDeepest) || nDeepest < 0)
        nDeepest = 0;
    if (pMod && nDepth > nDeepest && IBLIS_StateWrite(pMod->sId.c_str(), nPlayerId, 1, &nDepth, sizeof(nDepth)))
        nDeepest = nDepth;
    return nDeepest;
}

// D2R's gem, material and rune stash tabs (engine/patches/0210): the first mod in the profile with a manifest
// "advancedStash" gives its slots (each an item code, its tab 0 gems, 1 materials, 2 runes, and its square on the
// stash panel), the most of an item a slot keeps, and where the panel's cube cover goes. None without such a mod.
static const Mod* AdvStashMod()
{
    for (const auto& pMod : State().aMods)
        if (!pMod->aAdvStash.empty())
            return pMod.get();
    return 0;
}

extern "C" int IBLIS_ModAdvStashSlotCount()
{
    const Mod* pMod = AdvStashMod();
    return pMod ? (int)pMod->aAdvStash.size() : 0;
}

// The slot's item code (5 bytes with its 0), tab and square (x, y, width, height); 0 past the last.
extern "C" int IBLIS_ModAdvStashSlot(int nSlot, char* szCode, int* pTab, int* aRect)
{
    const Mod* pMod = AdvStashMod();
    if (!pMod || nSlot < 0 || nSlot >= (int)pMod->aAdvStash.size())
        return 0;
    const Mod::AdvStashSlot& tSlot = pMod->aAdvStash[nSlot];
    for (int i = 0; i < 5; ++i)
        szCode[i] = tSlot.szCode[i];
    *pTab = tSlot.nTab;
    aRect[0] = tSlot.nX;
    aRect[1] = tSlot.nY;
    aRect[2] = tSlot.nWidth;
    aRect[3] = tSlot.nHeight;
    return 1;
}

// How many slot tabs there are, and one's name for the framed stash's side tab (0661); nTab -1: only how many.
extern "C" int IBLIS_ModAdvStashTab(int nTab, char* szName, int nSize)
{
    const Mod* pMod = AdvStashMod();
    if (!pMod || nTab >= (int)pMod->aAdvStashTabs.size())
        return 0;
    if (nTab >= 0)
        snprintf(szName, nSize, "%s", pMod->aAdvStashTabs[nTab].c_str());
    return (int)pMod->aAdvStashTabs.size();
}

extern "C" int IBLIS_ModAdvStashLimit()
{
    const Mod* pMod = AdvStashMod();
    return pMod ? pMod->nAdvStashLimit : 0;
}

// Where the cube cover goes on the panel; 0 without one.
extern "C" int IBLIS_ModAdvStashCube(int* pX, int* pY)
{
    const Mod* pMod = AdvStashMod();
    if (!pMod || pMod->nAdvCubeX < 0)
        return 0;
    *pX = pMod->nAdvCubeX;
    *pY = pMod->nAdvCubeY;
    return 1;
}

// A negative count hides the automap details. Zero is a valid unmodded game.
extern "C" int IBLIS_GameplayOptionValue(int nOption);
extern "C" int IBLIS_LevelInfoModCount()
{
    if (!IBLIS_GameplayOptionValue(5))
        return -1;
    return (int)State().aMods.size();
}

// Whether a mod in the profile asks, with its manifest's "showItemLevel" (nWhich 0), "showMaxSockets" (1) or "showItemTier" (2), for
// the item tooltip's item level, most sockets or base line (D2Client UI/inv.cpp, engine/patches/0209, 0683)
extern "C" int IBLIS_ModShowItemInfo(int nWhich)
{
    if (nWhich == 0 && IBLIS_LevelInfoModCount() >= 0)
        return 1;
    for (const auto& pMod : State().aMods)
        if (nWhich == 0 ? pMod->bShowItemLevel : nWhich == 2 ? pMod->bShowItemTier : pMod->bShowMaxSockets)
            return 1;
    return 0;
}

// Whether a mod in the profile asks, with its manifest's "reliableTeleport", for a Teleport that would fail to land as near as
// it can (D2Game SKILLS/SkillSor.cpp and PLAYER/PlrMsg.cpp; engine/patches/0684)
extern "C" int IBLIS_ModReliableTeleport()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bReliableTeleport)
            return 1;
    return 0;
}

// Whether a mod in the profile asks, with its manifest's "d2rMode": "rotw", for the game to play as D2R's Reign of the
// Warlock mode: where D2R's data or code has a Reign of the Warlock version and an expansion one, the engine takes the
// Reign of the Warlock one (docs/MODDING.md, "D2R's game mode"). Without such a mod, the expansion's.
extern "C" int IBLIS_ModRotw()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bRotw)
            return 1;
    return 0;
}

extern "C" int IBLIS_ModClassCount()
{
    int n = 7;
    for (const auto& pMod : State().aMods)
        n += (int)pMod->aClasses.size();
    return n;
}

// The stock class a class stands in for where a list has only 1.14d's seven entries; a stock class is its own.
extern "C" int IBLIS_ModClassBase(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass ? pClass->nBase : nClass;
}

// charstats.txt has loaded with nRows classes: they must be the classes the manifests name, row for row.
extern "C" void IBLIS_ModCheckClassCount(int nRows)
{
    const int nClasses = IBLIS_ModClassCount();
    if (nRows == nClasses || (nRows <= 7 && nClasses == 7))
        return;
    if (nClasses > 32)
        Fail("The profile's mods add " + std::to_string(nClasses - 7) + " classes; the engine has room for 25.");
    Fail("charstats.txt has " + std::to_string(nRows) + " classes, and the profile's mods name " + std::to_string(nClasses - 7)
        + " new ones in manifest.json (\"classes\"). Each class a mod adds needs both: a charstats.txt row and a manifest entry, in the same order.");
}

// Whether a class's characters are men, for their titles and the lines about them ("male"; without it, as its base class).
// D2Win/Src/D2Comp.cpp, D2Client/GAME/Roster.cpp (0289)
extern "C" int IBLIS_ModClassMale(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (pClass && pClass->nMale >= 0)
        return pClass->nMale;
    const int nBase = pClass ? pClass->nBase : nClass;
    return nBase != 0 && nBase != 1 && nBase != 6;
}

extern "C" const char* IBLIS_ModClassName(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass ? pClass->sName.c_str() : "";
}

// Whether a class stands on the create screen ("figure": true) rather than in its "Classes" list.
extern "C" int IBLIS_ModClassHasFigure(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass ? (int)pClass->bFigure : 1;
}

// Whether a class is drawn from whole-body sprites ("sprite": "whole"): its torso layer is the whole figure, named
// by its armour's weight and, with a shield worn, that weight's shield set.
extern "C" int IBLIS_ModClassWholeSprite(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bWholeSprite;
}

// Whether a class's skill panel is a spellbook ("skillPanel": "spellbook"): the classless skills the player has, at their
// skilldesc.txt pages, rows and columns, instead of its class's skills (D2Client/Unknown_004AA9C0.cpp; engine/patches/0063)
extern "C" int IBLIS_ModClassSpellbook(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bSpellbook;
}

// Whether a class's character panel is Diablo's character sheet ("characterPanel": "diablo", with "art" "charSheet" and
// "charButtons"; D2Client/Unknown_004A6460.cpp; engine/patches/0068)
extern "C" int IBLIS_ModClassDiabloSheet(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bDiabloSheet;
}

// Whether a class's right-hand skill picker is Diablo's spell list ("skillPicker": "diablo"; D2Client/UI/spellsel.cpp,
// engine/patches/0349)
extern "C" int IBLIS_ModClassSkillPicker(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bDiabloPicker;
}

// A spellbook class's own skill ("ownSkill": a skills.txt name), drawn in the book's first square whatever its skilldesc
// row says, so a skill one class has as its own and others learn (Hellfire's Search) has a square of its own for them
// (D2Client/Unknown_004AA9C0.cpp; engine/patches/0067); -1 without one
extern "C" int IBLIS_ModClassOwnSkill(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (!pClass || pClass->sOwnSkill.empty())
        return -1;
    return IBLIS_SkillIdByName(pClass->sOwnSkill.c_str());
}

// How many skill points a class gets where Diablo II gives nPoints (a level, a quest): none for a class whose manifest
// entry says "skillPoints": false, nPoints for every other.
extern "C" int IBLIS_ModClassSkillPoints(int nClass, int nPoints)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bNoSkillPoints ? 0 : nPoints;
}

// The belts.txt row a class's belt is while it wears none ("belt", 0 to 6): Diablo has no belts, its eight slots always
// there, so a Diablo class says 1 (the sash's eight). Diablo II's row 2 (four slots) for every other class.
// D2Common/INVENTORY/Inventory.cpp, D2Game/ITEMS/ItemMode.cpp, D2Client/UI/panel.cpp (engine/patches/0082)
extern "C" int IBLIS_ModClassBelt(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->nBelt >= 0 ? pClass->nBelt : 2;
}

// Whether a class's charged skills cast at its own level in them, with its items' bonus, at least 1
// ("chargesAtOwnLevel": true): Diablo casts a staff's spell at the player's level in it (D2Common SKILLS_GetSkillLevel, 0325)
extern "C" int IBLIS_ModClassChargesAtOwnLevel(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bChargesOwnLevel;
}

// Whether a class's bows shoot with no arrows and spend none ("bowsNeedNoArrows": true): Diablo's bows need no quiver
// (D2Game and D2Client SKILLS, engine/patches/0324)
extern "C" int IBLIS_ModClassNoArrows(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bNoArrows;
}

// Whether a class walks in a town when told to run ("townWalk": true): Diablo has no run, and in its town its players
// walk with their town walk. 0 for every other class, which runs there as in 1.14d. D2Game/PLAYER/PlrModes.cpp
// (engine/patches/0308)
extern "C" int IBLIS_ModClassTownWalk(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bTownWalk ? 1 : 0;
}

// A class's step in a town whose place sets none ("townWalkStep", "townRunStep", 0439): the milliseconds a step of 2 x 2
// sub-tiles takes walking (bRun 0) or running, as a place's walkStep and runStep; 0 for Diablo II's speeds (and, for the
// run, Diablo II's rule: a "townWalk" class walks). D2Common's path step and D2Game's PLRMODE_StartMovement
extern "C" int IBLIS_ModClassTownStep(int nClass, int bRun)
{
    const ModClass* pClass = nClass >= 7 ? ModClassAt(nClass) : nullptr;
    return pClass ? (bRun ? pClass->nTownRunStep : pClass->nTownWalkStep) : 0;
}

// A class's hex outline (engine/patches/0280, D2Client/ENGINE/GfxUtil.cpp): its nEntry-th state, the outline colours
// and the colours they become while a unit has that state; the count of colours, 0 past the last entry or for a class
// without "hexOutline".
extern "C" int IBLIS_ModClassHexOutline(int nClass, int nEntry, const char** pszState, const unsigned char** ppFrom,
                                        const unsigned char** ppTo)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (!pClass || nEntry < 0 || nEntry >= (int)pClass->aHexOutline.size())
        return 0;
    *pszState = pClass->aHexOutline[nEntry].sState.c_str();
    *ppFrom = pClass->aHexOutlineFrom.data();
    *ppTo = pClass->aHexOutline[nEntry].aTo.data();
    return (int)pClass->aHexOutlineFrom.size();
}

// The two modes a class's art draws D2R's Mirrored Blades swings with ("mirrorModes": ["S3", "S4"], its A1 and A2), 1
// with them; 0 for a class that names none, which draws the cast as 1.14d does. D2Client/ENGINE/GfxUtil.cpp
// (engine/patches/0278)
extern "C" int IBLIS_ModClassMirrorModes(int nClass, int* pnSwingA, int* pnSwingB)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (!pClass || !pClass->aMirrorModes[0])
        return 0;
    *pnSwingA = pClass->aMirrorModes[0];
    *pnSwingB = pClass->aMirrorModes[1];
    return 1;
}

// A skill's mana cost under a mod's rule (engine/patches/0312, D2Common/SKILLS/Skills.cpp IBLIS_SkillManaCost), in
// 256ths, or -1 where none applies (1.14d's cost stands): the row's cost at the level (nRowCost), in whole points when
// its ManaWhole says so, plus its ManaCharLevel a character level, then the part the caster's class pays
// ("spellManaPercent"), and at least the row's minmana, as Diablo's GetManaAmount (devilution spells.cpp: the cost less
// sManaAdj a spell level, Fire Bolt's fall halved, Healing's 2 a character level, the Sorcerer's half and the Rogue's
// and Monk's three quarters, then sMinMana).
extern "C" int IBLIS_ModColumnId(const char* szTable, const char* szColumn);
extern "C" int IBLIS_ModColumnInt(int nId, int nRecord, int nDefault);
extern "C" int IBLIS_ModSkillManaRule(int nClass, int nSkillId, int nCharLevel, int nRowCost, int nMinMana)
{
    static const int nWholeColumn = IBLIS_ModColumnId("skills", "manawhole");
    static const int nCharLevelColumn = IBLIS_ModColumnId("skills", "manacharlevel");
    const ModClass* pClass = nClass >= 0 ? ModClassAt(nClass) : nullptr;
    const int nPercent = pClass ? pClass->nSpellManaPercent : 100;
    const int bWhole = IBLIS_ModColumnInt(nWholeColumn, nSkillId, 0);
    const int nPerCharLevel = IBLIS_ModColumnInt(nCharLevelColumn, nSkillId, 0);
    if (nPercent == 100 && !bWhole && !nPerCharLevel)
        return -1;
    long long nCost = nRowCost;
    if (bWhole)
        nCost = (nCost >> 8) << 8;
    nCost += (long long)nPerCharLevel * nCharLevel * 256;
    nCost = nCost * nPercent / 100;
    if (nCost < (long long)nMinMana * 256)
        nCost = (long long)nMinMana * 256;
    if (nCost < 0)
        nCost = 0;
    return nCost > 0x7FFFFFFF ? 0x7FFFFFFF : (int)nCost;
}

// The mana a new character of a class has on top of its Energy ("manaAdd", in 256ths as the stat is): Diablo II starts
// every class with mana equal to Energy, Diablo some classes with more (a Sorcerer twice his Magic). 0 for every other
// class. D2Game/Unknown_00570420.cpp, PLAYERSTATS_SetStatsForStartingAct (engine/patches/0091)
extern "C" int IBLIS_ModClassManaAdd(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass ? pClass->nManaAdd : 0;
}

// A class's own experience table ("experience"): the experience each level starts at, level 1's (0) first, as a column
// of experience.txt is, and its top level the list's length (Diablo's 50). 0 for every other class, which keeps
// experience.txt's (a class past Diablo II's seven reads the Amazon's column, as 1.14d does).
// D2Common/DATATBLS/DataTbls.cpp: DATATBLS_GetLevelThreshold, DATATBLS_GetMaxLevel, DATATBLS_GetCurrentLevelFromExp
// (engine/patches/0092)
extern "C" int IBLIS_ModClassExperience(int nClass, const unsigned int** ppLevels)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (!pClass || pClass->aExperience.empty())
        return 0;
    *ppLevels = pClass->aExperience.data();
    return (int)pClass->aExperience.size();
}

// Whether a class takes a kill's experience by Diablo's rule ("experienceRule": "diablo"): the monster's experience x
// (1 + (its level - the player's) / 10), none below 0 (devilution player.cpp AddPlrExperience), in place of Diablo II's
// level-difference tables and experience.txt's ExpRatio. 0 for every other class.
// D2Game/UNIT/SUnitDmg.cpp, SUNITDMG_ComputeExperienceGain (engine/patches/0093)
extern "C" int IBLIS_ModClassDiabloExperience(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bDiabloExperience;
}

// A class's own art, by what it is for (createScreen, skillIcons, skillTree), or "" when it uses its base's.
extern "C" const char* IBLIS_ModClassArt(int nClass, const char* szWhat)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (!pClass)
        return "";
    const auto itArt = pClass->aArt.find(szWhat);
    return itArt == pClass->aArt.end() ? "" : itArt->second.c_str();
}

namespace
{
std::vector<std::string> gaSoundNames;                          // the client's sounds.txt rows' names, lower case
std::map<std::string, int> gaSoundByName;
std::map<std::pair<int, int>, int> gaClassSounds;               // (class, base sound) -> the class's sound
}

// The client's sound table as it loads (its text, the mods' patches merged): the rows' names, for soundPrefix.
std::vector<std::string> gaLootSoundFiles;                      // LootSounds\\*.wav beside the game (0645)

extern "C" void IBLIS_ModSoundNames(const char* pText, int nSize)
{
    gaSoundNames.clear();
    gaSoundByName.clear();
    gaClassSounds.clear();
    if (!pText || nSize <= 0)
        return;
    const std::string sText(pText, pText + nSize);
    size_t nAt = sText.find('\n');                               // the header line
    while (nAt != std::string::npos && nAt + 1 < sText.size())
    {
        const size_t nStart = nAt + 1;
        nAt = sText.find('\n', nStart);
        const std::string sLine = sText.substr(nStart, (nAt == std::string::npos ? sText.size() : nAt) - nStart);
        if (sLine.empty() || sLine == "\r")
            continue;
        const std::string sName = Lower(sLine.substr(0, sLine.find('\t')));
        gaSoundByName.emplace(sName, (int)gaSoundNames.size());
        gaSoundNames.push_back(sName);
    }
}

// The sound a class plays in place of its base's sound nSound: for a mod's class with a soundPrefix, the row named
// as the base's with the class's prefix (warlock_hit_1 for necromancer_hit_1) when there is one, else nSound. A sound
// not named for the base (its footsteps, heavy_walk_dirt_1) is the row named with the prefix before the whole name
// (warlock_heavy_walk_dirt_1) when there is one (its footsteps by floor and walk or run are the
// rows after it, in 1.14d's order, so a class giving its own gives the whole block).
extern "C" int IBLIS_ModClassSound(int nClass, int nSound)
{
    const ModClass* pClass = nClass >= 7 ? ModClassAt(nClass) : nullptr;
    if (!pClass || pClass->sSoundPrefix.empty() || nSound <= 0 || nSound >= (int)gaSoundNames.size())
        return nSound;
    const auto itCached = gaClassSounds.find({ nClass, nSound });
    if (itCached != gaClassSounds.end())
        return itCached->second;
    static const char* const kStock[7] = { "amazon", "sorceress", "necromancer", "paladin", "barbarian", "druid", "assassin" };
    const std::string sBase = std::string(kStock[pClass->nBase]) + "_";
    const std::string& sName = gaSoundNames[nSound];
    int nOut = nSound;
    if (sName.compare(0, sBase.size(), sBase) == 0)
    {
        const auto itOwn = gaSoundByName.find(pClass->sSoundPrefix + "_" + sName.substr(sBase.size()));
        if (itOwn != gaSoundByName.end())
            nOut = itOwn->second;
    }
    else
    {
        const auto itOwn = gaSoundByName.find(pClass->sSoundPrefix + "_" + sName);
        if (itOwn != gaSoundByName.end())
            nOut = itOwn->second;
    }
    gaClassSounds[{ nClass, nSound }] = nOut;
    return nOut;
}

// The string key naming a class's skill page (1 to 3), or "" when the manifest gives none.
extern "C" const char* IBLIS_ModClassSkillTab(int nClass, int nPage)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && nPage >= 1 && nPage <= 3 ? pClass->aSkillTabs[nPage - 1].c_str() : "";
}

// Where a class's skill tree has its close button on page nPage (1 to 3, as gnSkillPage counts them): 1.14d's x from
// the panel's right edge (-305, -220 or -149), or 0 for its base class's place.
extern "C" int IBLIS_ModClassSkillTreeClose(int nClass, int nPage)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && nPage >= 1 && nPage <= 3 ? pClass->aSkillTreeClose[nPage - 1] : 0;
}

extern "C" const char* IBLIS_ModClassDescription(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass ? pClass->sDescription.c_str() : "";
}

extern "C" const char* IBLIS_ModProfile()
{
    return State().sProfile.c_str();
}

// Where a game path (data\global\excel\weapons.txt) comes from in the profile's mods, the last mod first:
// 1 and a file on disk in szOut (a folder mod's file, or a .zip mod's unpacked into the cache), 2 and an .mpq mod's
// archive in *phArchive, or 0 when no mod has it (or there is no profile). Paths that aren't relative to the game's
// data (a drive, a leading backslash, "..") are never looked up. Called under Storm's file lock.
extern "C" int IBLIS_ModFindFile(const char* szName, char* szOut, int nOutSize, void** phArchive)
{
    const ModState& tState = State();
    if (phArchive)
        *phArchive = nullptr;
    if (!tState.bActive || !szName || !*szName || !szOut || nOutSize <= 0)
        return 0;
    std::string sName(szName);
    for (char& c : sName)
    {
        if (c == '/')
            c = '\\';
    }
    if (sName[0] == '\\' || sName.find(':') != std::string::npos || sName.find("..") != std::string::npos || NotContent(Lower(sName)))
        return 0;
    // the loot filter's own sounds (LootSoundRows, 0645)
    const size_t nLootSound = Lower(sName).find("\\sfx\\lootsounds\\");
    if (nLootSound != std::string::npos)
    {
        const std::string sPath = ExeFolder() + "LootSounds\\" + sName.substr(nLootSound + 16);
        if (sPath.size() + 1 > static_cast<size_t>(nOutSize) || GetFileAttributesA(sPath.c_str()) == INVALID_FILE_ATTRIBUTES)
            return 0;
        std::memcpy(szOut, sPath.c_str(), sPath.size() + 1);
        return 1;
    }
    for (auto it = tState.aMods.rbegin(); it != tState.aMods.rend(); ++it)
    {
        Mod& tMod = **it;
        // a converted file (docs/MODDING.md, "Converted files"): the mod's own files first, then its cache
        const auto Converted = [&]() -> int {
            if (!tMod.pConverted || !FolderHasFile(*tMod.pConverted, sName))
                return 0;
            const std::string sPath = tMod.pConverted->sPath + sName;
            if (sPath.size() + 1 > static_cast<size_t>(nOutSize))
                return 0;
            std::memcpy(szOut, sPath.c_str(), sPath.size() + 1);
            if (tState.bLog)
                LogServed(sName, sPath);
            return 1;
        };
        if (tMod.eKind == Mod::Folder)
        {
            if (!FolderHasFile(tMod, sName))
            {
                if (Converted())
                    return 1;
                continue;
            }
            const std::string sPath = tMod.sPath + sName;
            if (sPath.size() + 1 > static_cast<size_t>(nOutSize))
                return 0;
            std::memcpy(szOut, sPath.c_str(), sPath.size() + 1);
            if (tState.bLog)
                LogServed(sName, sPath);
            return 1;
        }
        if (tMod.eKind == Mod::Mpq)
        {
            OpenMpq(tMod);
            if (!tMod.hArchive || !phArchive || !SFileFileExistsEx(tMod.hArchive, sName.c_str(), 0))
            {
                if (Converted())
                    return 1;
                continue;
            }
            *phArchive = tMod.hArchive;
            if (tState.bLog)
                LogServed(sName, tMod.sPath);
            return 2;
        }
        const std::string sKey = Lower(sName);
        const auto itEntry = tMod.aZip.find(sKey);
        if (itEntry == tMod.aZip.end())
        {
            if (Converted())
                return 1;
            continue;
        }
        const std::string sPath = Unpack(tMod, sKey, itEntry->second);
        if (sPath.empty())
            Fail("Can't unpack " + sName + " from the mod \"" + tMod.sId + "\" (" + tMod.sPath + "): only stored and deflated files are read.");
        if (sPath.size() + 1 > static_cast<size_t>(nOutSize))
            return 0;
        std::memcpy(szOut, sPath.c_str(), sPath.size() + 1);
        if (tState.bLog)
            LogServed(sName, tMod.sPath + " (unpacked to " + sPath + ")");
        return 1;
    }
    return 0;
}

// The file a game path is read from when a mod's "fileAliases" names another (engine/patches/0501), the last mod first;
// szName itself when none does. The name returned stays while the game runs. Under Storm's file lock.
extern "C" const char* IBLIS_ModFileAlias(const char* szName)
{
    const ModState& tState = State();
    static int nAny = -1;
    if (!tState.bActive || !szName || nAny == 0)
        return szName;
    if (nAny < 0)
    {
        nAny = 0;
        for (const auto& pMod : tState.aMods)
            nAny |= !pMod->aFileAliases.empty();
        if (!nAny)
            return szName;
    }
    std::string sKey = Lower(szName);
    for (char& c : sKey)
        if (c == '/')
            c = '\\';
    for (auto it = tState.aMods.rbegin(); it != tState.aMods.rend(); ++it)
    {
        const auto itAlias = (*it)->aFileAliases.find(sKey);
        if (itAlias != (*it)->aFileAliases.end())
        {
            if (tState.bLog)
                LogServed(szName, "the game's own " + itAlias->second);
            return itAlias->second.c_str();
        }
    }
    return szName;
}

// A unit's sprite file (the .dcc path Diablo II asks for) that a mod brings as a .dc6 and no mod brings as a .dcc:
// 1, and the game reads the .dc6 (whole-body sprites, docs/MODDING.md). Answers are kept per path.
extern "C" int IBLIS_ModPrefersDc6(const char* szDccPath)
{
    static std::mutex tLock;
    static std::map<std::string, int> aKnown;
    if (!State().bActive || !szDccPath)
        return 0;
    std::lock_guard<std::mutex> tGuard(tLock);
    const std::string sDcc = Lower(szDccPath);
    const auto itKnown = aKnown.find(sDcc);
    if (itKnown != aKnown.end())
        return itKnown->second;
    int nResult = 0;
    if (sDcc.size() > 4 && sDcc.compare(sDcc.size() - 4, 4, ".dcc") == 0)
    {
        const std::string sDc6 = sDcc.substr(0, sDcc.size() - 4) + ".dc6";
        char szPath[MAX_PATH];
        void* hArchive = nullptr;
        nResult = IBLIS_ModFindFile(sDc6.c_str(), szPath, sizeof(szPath), &hArchive) && !IBLIS_ModFindFile(sDcc.c_str(), szPath, sizeof(szPath), &hArchive);
        // or that a mod's "fileAliases" gives one of the game's own .dc6 files, as the Hell Gate's are (0516)
        if (!nResult && IBLIS_ModFileAlias(sDcc.c_str()) == sDcc.c_str() && IBLIS_ModFileAlias(sDc6.c_str()) != sDc6.c_str())
            nResult = 1;
    }
    aKnown[sDcc] = nResult;
    return nResult;
}

// ---- Places outside the acts (Darkening framework D3) ----
//
// levels.txt as merged: each row's Name (lower case) -> its level id, kept when the table loads, for the places'
// names and for lvlprest.txt's LevelId given as a level's Name.
namespace
{
std::map<std::string, int> gaLevelIds;

int LevelIdByName(const std::string& sName)
{
    const auto it = gaLevelIds.find(Lower(sName));
    return it == gaLevelIds.end() ? -1 : it->second;
}

const ModPlace* PlaceOfLevel(int nLevelId)
{
    for (const auto& pMod : State().aMods)
        for (const ModPlace& tPlace : pMod->aPlaces)
            if (LevelIdByName(tPlace.sLevel) == nLevelId)
                return &tPlace;
    return nullptr;
}
}

// Whether level nLevelId is a place whose manifest entry says "exitsAs": "stairs" (engine/patches/0134): its Diablo I
// exits' portals are not drawn nor lit, and a player takes one by walking onto its square, as Diablo I's stairs.
extern "C" int IBLIS_ModPlaceExitsAsStairs(int nLevelId)
{
    if (nLevelId <= 136)
        return 0;
    for (const auto& pMod : State().aMods)
        for (const ModPlace& tPlace : pMod->aPlaces)
            if (tPlace.bExitsAsStairs && LevelIdByName(tPlace.sLevel) == nLevelId)
                return 1;
    return 0;
}

// The player's light radius in level nLevelId's place, in sub-tiles (its manifest entry's "playerLight", squares, two
// sub-tiles each), or 0 for Diablo II's (engine/patches/0336). Asked every frame: kept per level id.
extern "C" int IBLIS_ModPlacePlayerLight(int nLevelId)
{
    static int snLevel = -1, snLight = 0;
    if (nLevelId == snLevel)
        return snLight;
    snLevel = nLevelId;
    snLight = 0;
    if (nLevelId > 136)
        for (const auto& pMod : State().aMods)
            for (const ModPlace& tPlace : pMod->aPlaces)
                if (tPlace.nPlayerLight > 0 && LevelIdByName(tPlace.sLevel) == nLevelId)
                    snLight = 2 * tPlace.nPlayerLight;
    return snLight;
}

// Whether level nLevelId's place has lava that doesn't glow ("lavaGlow": false; 0508). Asked for every lava tile drawn:
// kept for the last level.
extern "C" int IBLIS_ModPlaceDarkLava(int nLevelId)
{
    static int snLevel = -1, snDark = 0;
    if (nLevelId != snLevel)
    {
        const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
        snLevel = nLevelId;
        snDark = pPlace && pPlace->bDarkLava;
    }
    return snDark;
}

// Whether a missile of row szMissile (missiles.txt's Missile) is drawn unlit in level nLevelId's place: the place says
// "unlitMissiles" and no mod lists the row in "litMissiles" (engine/patches/0352). Diablo draws a missile at its art's
// own brightness, not by the light where it is, but for the few it marks (_miLightFlag: acid's puddle, ...).
extern "C" int IBLIS_ModPlaceUnlitMissiles(int nLevelId)
{
    static int snLevel = -1, snUnlit = 0;
    if (nLevelId == snLevel)
        return snUnlit;
    snLevel = nLevelId;
    snUnlit = 0;
    if (nLevelId > 136)
        for (const auto& pMod : State().aMods)
            for (const ModPlace& tPlace : pMod->aPlaces)
                if (tPlace.bUnlitMissiles && LevelIdByName(tPlace.sLevel) == nLevelId)
                    snUnlit = 1;
    return snUnlit;
}
// Whether overlapping lights in level nLevelId's place take the brightest of them, not their sum: the place says
// "brightestLight" (engine/patches/0368). Diablo's DoLighting keeps each square's brightest light (the lowest of its
// LightLvls); Diablo II's light grid adds every light into a cell up to full, so near a few braziers a Diablo I room
// was lit full far past the player's own light. D2Client/DRAW/dLightMap.cpp, asked once a light pass.
extern "C" int IBLIS_ModPlaceBrightestLight(int nLevelId)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    return pPlace && pPlace->bBrightestLight ? 1 : 0;
}

// Whether a light in level nLevelId's place reaches by distance alone, walls casting no shadow: the place says
// "lightThroughWalls" (engine/patches/0353). Diablo's DoLighting lights every square within the radius by its distance,
// walls and what is behind them included; Diablo II's light stops at walls (collision 0x22) and leaves them dark.
extern "C" int IBLIS_ModPlaceLightThroughWalls(int nLevelId)
{
    static int snLevel = -1, snThrough = 0;
    if (nLevelId == snLevel)
        return snThrough;
    snLevel = nLevelId;
    snThrough = 0;
    if (nLevelId > 136)
        for (const auto& pMod : State().aMods)
            for (const ModPlace& tPlace : pMod->aPlaces)
                if (tPlace.bLightThroughWalls && LevelIdByName(tPlace.sLevel) == nLevelId)
                    snThrough = 1;
    return snThrough;
}
// The itemtypes.txt codes every mod names in "identifiedTypes" (engine/patches/0356), at most nMax: an item of one of
// those types is made identified, whatever its quality
extern "C" int IBLIS_ModIdentifiedTypes(const char** aszCodes, int nMax)
{
    int n = 0;
    for (const auto& pMod : State().aMods)
        for (const std::string& sCode : pMod->aIdentifiedTypes)
            if (n < nMax)
                aszCodes[n++] = sCode.c_str();
    return n;
}

// Whether an item shows its quantity on its picture: its code is in a mod's "itemCounts" (engine/patches/0661)
extern "C" int IBLIS_ModItemCount(unsigned int dwCode)
{
    for (const auto& pMod : State().aMods)
        for (const std::string& sCode : pMod->aItemCounts)
        {
            unsigned int nCode = 0;
            for (size_t i = 0; i < 4; ++i)
                nCode |= (unsigned int)(unsigned char)(i < sCode.size() ? sCode[i] : ' ') << (8 * i);
            if (nCode == dwCode)
                return 1;
        }
    return 0;
}

// The nIndex-th item hotkey (engine/patches/0661): its action (kItemActions, from 1) and its keys, as a mouse message has
// them (2 the right button, 4 Shift, 8 Ctrl); 0 past the last. The first mod in the profile that has any gives them all.
extern "C" int IBLIS_ModItemHotkey(int nIndex, int* pKeys)
{
    for (const auto& pMod : State().aMods)
        if (!pMod->aItemHotkeys.empty())
        {
            if (nIndex < 0 || nIndex >= (int)pMod->aItemHotkeys.size())
                return 0;
            *pKeys = pMod->aItemHotkeys[nIndex].nKeys;
            return pMod->aItemHotkeys[nIndex].nAction;
        }
    return 0;
}

// Whether a mod reads its scrolls as Diablo does ("readScrolls", 0440): a right click on a scroll in the inventory, or its
// use from the belt, casts the scroll skill its books.txt row names (no pSpell) at the cursor, or readies it for the next
// left click when it is in the "targeted" list. D2Client/UNIT/Player.cpp PLAYER_IblisReadScroll
extern "C" int IBLIS_ModReadScrolls(void)
{
    for (const auto& pMod : State().aMods)
        if (pMod->bReadScrolls)
            return 1;
    return 0;
}

extern "C" int IBLIS_ModScrollTargeted(int nSkillId)
{
    if (nSkillId < 0)
        return 0;
    for (const auto& pMod : State().aMods)
        for (const std::string& sSkill : pMod->aScrollsTargeted)
            if (IBLIS_SkillIdByName(sSkill.c_str()) == nSkillId)
                return 1;
    return 0;
}

extern "C" int IBLIS_ModMissileLit(const char* szMissile)
{
    if (!szMissile)
        return 1;
    const std::string sMissile = Lower(szMissile);
    for (const auto& pMod : State().aMods)
        for (const std::string& sLit : pMod->aLitMissiles)
            if (sLit == sMissile)
                return 1;
    return 0;
}

// Whether exit nExit of level nLevelId's place is a red portal though the place's exits are stairs (0158)
extern "C" int IBLIS_ModD1ExitAsPortal(int nLevelId, int nExit)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    return pPlace && nExit >= 0 && nExit < static_cast<int>(pPlace->aExits.size()) && pPlace->aExits[nExit].bPortal;
}

// The HUD's art (0374): the control panel, its buttons and bulbs, the character sheet and the inventory panel's table
// follow the player's class, not the place: a class that says "ui": "diablo" sees its mod's everywhere, Diablo II's
// acts too, and any other class Diablo II's everywhere (the Darkening's owner, 2026-12-15: "I want diablo 2 classes to
// just use their default hud everywhere, and d1 classes to use the d1 hud everywhere"). The quest log, the quest box and
// the stores' box stay the place's.
static bool IsHudArt(const char* szWhat)
{
    static const char* const kHud[] = { "controlPanel", "controlBulbs", "controlButtons", "charSheet", "charButtons", "inventoryTable" };
    for (const char* sz : kHud)
        if (!std::strcmp(sz, szWhat))
            return true;
    return false;
}
// The mod of a class that says "ui": "diablo", or nullptr
static const Mod* DiabloHudMod(int nClass)
{
    if (nClass < 7)
        return nullptr;
    int n = 7;
    for (const auto& pMod : State().aMods)
        for (const ModClass& tClass : pMod->aClasses)
            if (n++ == nClass)
                return tClass.bDiabloHud ? pMod.get() : nullptr;
    return nullptr;
}
extern "C" int IBLIS_ClientPlayerClass(void);   // D2Client/UI/spellsel.cpp (0374): the local player's class, -1 none

// The screen art a place shows every class (engine/patches/0075): its mod's "uiArt" szWhat when level nLevelId is a
// place of that mod whose manifest entry says "ui": "diablo", else "". The text lasts while the game runs. The HUD's
// art is the local player's class's instead (IsHudArt, 0374).
extern "C" const char* IBLIS_ModPlaceUiArt(int nLevelId, const char* szWhat)
{
    if (!szWhat)
        return "";
    if (IsHudArt(szWhat))
    {
        const Mod* pMod = DiabloHudMod(IBLIS_ClientPlayerClass());
        if (!pMod)
            return "";
        const auto itArt = pMod->aUiArt.find(szWhat);
        return itArt == pMod->aUiArt.end() ? "" : itArt->second.c_str();
    }
    if (nLevelId <= 0)
        return "";
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if (!tPlace.bDiabloUi || LevelIdByName(tPlace.sLevel) != nLevelId)
                continue;
            const auto itArt = pMod->aUiArt.find(szWhat);
            return itArt == pMod->aUiArt.end() ? "" : itArt->second.c_str();
        }
    }
    return "";
}

// Diablo's quest box in a Diablo place (engine/patches/0131): the mod's "uiArt" "questTextFontTable", a tab-separated
// table in the mod with a header line and the columns code (a character, 0 to 255, as the text has it), frame (its
// glyph in "questTextFont", counted from 1 as Diablo counts a CEL's frames; 0 for none) and advance (how far the next
// character starts, in pixels). For level nLevelId fills aFrame and aAdvance (256 each; a code not in the table gets
// frame -1: the character is left out, as Diablo's font table leaves out a character it maps to 0) and returns 1;
// 0 where the place isn't Diablo's or the mod names no such table.
namespace
{
std::string ReadModFile(Mod& tMod, const std::string& sRelative);
}
extern "C" int IBLIS_ModUiFontTable(int nLevelId, const char* szWhat, int* aFrame, int* aAdvance);
extern "C" int IBLIS_ModQuestFont(int nLevelId, int* aFrame, int* aAdvance)
{
    return IBLIS_ModUiFontTable(nLevelId, "questTextFontTable", aFrame, aAdvance);
}
// Any such font table a Diablo place's mod names in "uiArt" szWhat (0131's quest box, 0139's quest log)
extern "C" int IBLIS_ModUiFontTable(int nLevelId, const char* szWhat, int* aFrame, int* aAdvance)
{
    if (nLevelId <= 0 || !aFrame || !aAdvance || !szWhat)
        return 0;
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if (!tPlace.bDiabloUi || LevelIdByName(tPlace.sLevel) != nLevelId)
                continue;
            const auto itTable = pMod->aUiArt.find(szWhat);
            if (itTable == pMod->aUiArt.end())
                return 0;
            static std::mutex tLock;
            static std::map<std::string, std::vector<int>> aRead;   // the mod and file -> 256 frames, then 256 advances
            std::lock_guard<std::mutex> tGuard(tLock);
            std::vector<int>& aFont = aRead[pMod->sId + "|" + itTable->second];
            if (aFont.empty())
            {
                aFont.assign(512, -1);
                for (int i = 256; i < 512; ++i)
                    aFont[i] = 0;
                const std::string sText = ReadModFile(*pMod, itTable->second);
                size_t nAt = sText.find('\n');   // the header line
                while (nAt != std::string::npos && nAt + 1 < sText.size())
                {
                    const size_t nStart = nAt + 1;
                    nAt = sText.find('\n', nStart);
                    const std::string sLine = sText.substr(nStart, nAt == std::string::npos ? std::string::npos : nAt - nStart);
                    int nCode = -1, nFrame = 0, nAdvance = 0;
                    if (sscanf(sLine.c_str(), "%d\t%d\t%d", &nCode, &nFrame, &nAdvance) == 3 && nCode >= 0 && nCode < 256)
                    {
                        aFont[nCode] = nFrame;
                        aFont[256 + nCode] = nAdvance;
                    }
                }
            }
            for (int i = 0; i < 256; ++i)
            {
                aFrame[i] = aFont[i];
                aAdvance[i] = aFont[256 + i];
            }
            return 1;
        }
    }
    return 0;
}

// Diablo's inventory in a Diablo place (engine/patches/0087): the mod's "uiArt" "inventoryTable", a tab-separated table in
// the mod with inventory.txt's columns for a 640 x 480 screen (the panel at x 320 to 640, y 0 to 352) and a "panel"
// column (the panel's art, a file name as GAME_LoadUiCelFile takes it), one row per class: a stock class by its name
// (Amazon ... Assassin), a mod's class by its name or "anything:its name" (darkening:warrior). For the class nClass in
// level nLevelId, fills aValues with the row's 72 numbers in inventory.txt's order (inv 4, grid 8, then left, right,
// top, bottom, width, height of rArm, torso, lArm, head, neck, rHand, lHand, belt, feet, gloves) and *pszPanel with
// its art; 0 where the place isn't Diablo's, the mod names no table, or the table has no row for the class.
namespace
{
std::string ReadModFile(Mod& tMod, const std::string& sRelative);
struct ClassicInvRow
{
    std::string sKey, sPanel;
    int aValues[72];
};
std::map<std::string, std::vector<ClassicInvRow>>& ClassicInvTables()
{
    static std::map<std::string, std::vector<ClassicInvRow>> aTables;
    return aTables;
}
const std::vector<ClassicInvRow>& ClassicInvTable(Mod& tMod, const std::string& sFile)
{
    auto& aTables = ClassicInvTables();
    const std::string sKey = tMod.sId + "|" + sFile;
    const auto itFound = aTables.find(sKey);
    if (itFound != aTables.end())
        return itFound->second;
    std::vector<ClassicInvRow>& aRows = aTables[sKey];
    const std::string sText = ReadModFile(tMod, sFile);
    std::vector<std::vector<std::string>> aLines;
    size_t nAt = 0;
    while (nAt < sText.size())
    {
        size_t nEnd = sText.find('\n', nAt);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        std::string sLine = sText.substr(nAt, nEnd - nAt);
        if (!sLine.empty() && sLine.back() == '\r')
            sLine.pop_back();
        std::vector<std::string> aCells;
        size_t nCell = 0;
        for (;;)
        {
            const size_t nTab = sLine.find('\t', nCell);
            aCells.push_back(sLine.substr(nCell, nTab == std::string::npos ? std::string::npos : nTab - nCell));
            if (nTab == std::string::npos)
                break;
            nCell = nTab + 1;
        }
        aLines.push_back(aCells);
        nAt = nEnd + 1;
    }
    if (aLines.empty())
        return aRows;
    static const char* const kParts[10] = { "rArm", "torso", "lArm", "head", "neck", "rHand", "lHand", "belt", "feet", "gloves" };
    static const char* const kEdges[6] = { "Left", "Right", "Top", "Bottom", "Width", "Height" };
    std::vector<std::string> aNames = { "invLeft", "invRight", "invTop", "invBottom", "gridX", "gridY", "gridLeft", "gridRight",
        "gridTop", "gridBottom", "gridBoxWidth", "gridBoxHeight" };
    for (const char* szPart : kParts)
        for (const char* szEdge : kEdges)
            aNames.push_back(std::string(szPart) + szEdge);
    const std::vector<std::string>& aHeader = aLines[0];
    int aColumn[72];
    int nKey = -1, nPanel = -1;
    for (size_t i = 0; i < aHeader.size(); ++i)
    {
        if (aHeader[i] == "class")
            nKey = (int)i;
        else if (aHeader[i] == "panel")
            nPanel = (int)i;
    }
    for (int n = 0; n < 72; ++n)
    {
        aColumn[n] = -1;
        for (size_t i = 0; i < aHeader.size(); ++i)
            if (aHeader[i] == aNames[n])
                aColumn[n] = (int)i;
        if (aColumn[n] < 0)
            Fail("The mod \"" + tMod.sId + "\": its inventory table " + sFile + " has no column " + aNames[n] + ".");
    }
    if (nKey < 0 || nPanel < 0)
        Fail("The mod \"" + tMod.sId + "\": its inventory table " + sFile + " needs the columns class and panel.");
    for (size_t nLine = 1; nLine < aLines.size(); ++nLine)
    {
        const std::vector<std::string>& aCells = aLines[nLine];
        if (aCells.size() < aHeader.size() || aCells[nKey].empty())
            continue;
        ClassicInvRow tRow;
        tRow.sKey = Lower(aCells[nKey]);
        tRow.sPanel = aCells[nPanel];
        for (int n = 0; n < 72; ++n)
            tRow.aValues[n] = std::atoi(aCells[aColumn[n]].c_str());
        aRows.push_back(tRow);
    }
    return aRows;
}
}

// The inventory panel a class sees (0374: by its class, wherever it is, as the HUD): the row for it of the "inventoryTable"
// of the mod whose class says "ui": "diablo"; 0 for Diablo II's own panel. nLevelId is no longer asked.
extern "C" int IBLIS_ModClassicInventory(int nLevelId, int nClass, int* aValues, const char** pszPanel)
{
    (void)nLevelId;
    if (!aValues || !pszPanel)
        return 0;
    static const char* const kStock[7] = { "amazon", "sorceress", "necromancer", "paladin", "barbarian", "druid", "assassin" };
    std::string sName;
    if (nClass >= 0 && nClass < 7)
        sName = kStock[nClass];
    else if (const ModClass* pClass = ModClassAt(nClass))
        sName = Lower(pClass->sName);
    else
        return 0;
    Mod* pMod = const_cast<Mod*>(DiabloHudMod(nClass));
    if (!pMod)
        return 0;
    const auto itTable = pMod->aUiArt.find("inventoryTable");
    if (itTable == pMod->aUiArt.end())
        return 0;
    for (const ClassicInvRow& tRow : ClassicInvTable(*pMod, itTable->second))
    {
        const size_t nColon = tRow.sKey.find(':');
        if (tRow.sKey != sName && (nColon == std::string::npos || tRow.sKey.substr(nColon + 1) != sName))
            continue;
        for (int n = 0; n < 72; ++n)
            aValues[n] = tRow.aValues[n];
        *pszPanel = tRow.sPanel.c_str();
        return 1;
    }
    return 0;
}

// monstats.txt's Id by record ("Expansion" lines not counted), as merged (0316)
static std::vector<std::string>& MonsterIds()
{
    static std::vector<std::string> aIds;
    return aIds;
}

// a unit's class as a combat.hit behaviour gets it: a player's playerclass.txt name (a mod class's own; 1.14d's seven by
// theirs), a monster's monstats Id
static const char* HitClassName(int nType, int nClass)
{
    static const char* const kStock[] = { "Amazon", "Sorceress", "Necromancer", "Paladin", "Barbarian", "Druid", "Assassin" };
    if (nType == 0)
    {
        if (const ModClass* pClass = ModClassAt(nClass))
            return pClass->sName.c_str();
        return nClass >= 0 && nClass < 7 ? kStock[nClass] : "";
    }
    const auto& aIds = MonsterIds();
    return nClass >= 0 && static_cast<size_t>(nClass) < aIds.size() ? aIds[static_cast<size_t>(nClass)].c_str() : "";
}

// The chance (0 to 100) an attack in level nLevelId lands, from the place's "hitRule" combat.hit behaviour
// (D2Game/UNIT/SUnitDmg.cpp SUNITDMG_IsHitSuccessful, engine/patches/0316); -1 where none decides (Diablo II's stands).
// A player's class is named by its playerclass.txt name (a mod class's own), a monster by its monstats Id.
extern "C" int IBLIS_ModHitChanceFlat(int nLevelId, int bMissile, int nAttackerType, int nAttackerClass, int nAttackerLevel,
    int nAttackerDexterity, int nAttackerStrength, int nAttackerEnergy, int nAttackerAttackRating, int nAttackerToHitPercent,
    int nDefenderType, int nDefenderClass, int nDefenderLevel, int nDefenderDexterity, int nDefenderArmorClass,
    int nDefenderDefense, int nDistance, int nChance);
extern "C" int IBLIS_ModHitChance(IblisHitChance* pHit)
{
    const ModPlace* pPlace = pHit && pHit->nLevelId > 136 ? PlaceOfLevel(pHit->nLevelId) : nullptr;
    if (!pPlace || pPlace->sHitRule.empty())
        return -1;
    const auto it = Behaviours().find(pPlace->sHitRule);
    if (it == Behaviours().end() || it->second.sKind != "combat.hit")
        return -1;
    pHit->nSize = sizeof(IblisHitChance);
    if (!reinterpret_cast<IblisHitChanceFn>(it->second.pfn)(pHit))
        return -1;
    return pHit->nChance < 0 ? 0 : pHit->nChance > 100 ? 100 : pHit->nChance;
}

// The chance (0 to 100) that a monster's missile Diablo II doesn't roll (a spell's), or a mod trap's, hits in level
// nLevelId, from the place's "hitRule" (D2Game MissMode.cpp IBLIS_MissileHitRoll, engine/patches/0378); -1 where none
// decides (Diablo II's: it always hits)
extern "C" int IBLIS_ModMissileHitChanceFlat(int nLevelId, int nAttackerClass, int nAttackerLevel, int bTrap, int bMagic,
    int nDefenderType, int nDefenderClass, int nDefenderLevel, int nDefenderDexterity, int nDefenderArmorClass,
    int nDistance)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->sHitRule.empty())
        return -1;
    IblisHitChance tHit = {};
    tHit.nLevelId = nLevelId;
    tHit.bMissile = 1;
    tHit.nAttackerType = 1;
    tHit.szAttackerClass = HitClassName(1, nAttackerClass);
    tHit.nAttackerLevel = nAttackerLevel;
    tHit.nDefenderType = nDefenderType;
    tHit.szDefenderClass = HitClassName(nDefenderType, nDefenderClass);
    tHit.nDefenderLevel = nDefenderLevel;
    tHit.nDefenderDexterity = nDefenderDexterity;
    tHit.nDefenderArmorClass = nDefenderArmorClass;
    tHit.nDistance = nDistance;
    tHit.nChance = -1;
    tHit.bSpell = 1;
    tHit.bTrap = bTrap;
    tHit.bMagic = bMagic;
    return IBLIS_ModHitChance(&tHit);
}

// A monster's melee blow on a player in level nLevelId: its physical damage (256ths) from the place's "hitRule"
// (combat.hit, nDamagePhase 3; D2Game/UNIT/SUnitDmg.cpp SUNITDMG_FillDamageValues, engine/patches/0379), nPhysDamage
// itself with no rule
extern "C" int IBLIS_ModBlowTakenFlat(int nLevelId, int nAttackerClass, int nAttackerLevel, int nDefenderClass,
    int nDefenderLevel, int nPhysDamage, unsigned int nRollSeed)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->sHitRule.empty())
        return nPhysDamage;
    const auto it = Behaviours().find(pPlace->sHitRule);
    if (it == Behaviours().end() || it->second.sKind != "combat.hit")
        return nPhysDamage;
    IblisHitChance tHit = {};
    tHit.nSize = sizeof(IblisHitChance);
    tHit.nLevelId = nLevelId;
    tHit.nAttackerType = 1;
    tHit.szAttackerClass = HitClassName(1, nAttackerClass);
    tHit.nAttackerLevel = nAttackerLevel;
    tHit.nDefenderType = 0;
    tHit.szDefenderClass = HitClassName(0, nDefenderClass);
    tHit.nDefenderLevel = nDefenderLevel;
    tHit.bDamage = 1;
    tHit.nDamagePhase = 3;
    tHit.nPhysDamage = nPhysDamage;
    tHit.nRollSeed = nRollSeed;
    if (!reinterpret_cast<IblisHitChanceFn>(it->second.pfn)(&tHit))
        return nPhysDamage;
    return tHit.nPhysDamage > 0 ? tHit.nPhysDamage : 0;
}

// A summoned pet's numbers from a skill.summon behaviour under the skill's name (D2Game/SKILLS/SkillNec.cpp
// IBLIS_SummonStats, engine/patches/0379): life, armour, to-hit, least and most damage in anStats (0 leaves Diablo
// II's); 1 when a behaviour gave them
extern "C" int IBLIS_ModSummonStatsFlat(const char* szSkill, int nSkillLevel, int nCharLevel, int nMaxMana, int* anStats)
{
    if (!szSkill || !anStats)
        return 0;
    const std::string sName = "summon:" + std::string(szSkill);
    IblisSummonFn pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
        if (tBehaviour.second.sKind == "skill.summon" && _stricmp(tBehaviour.first.c_str(), sName.c_str()) == 0)
            pfn = reinterpret_cast<IblisSummonFn>(tBehaviour.second.pfn);
    if (!pfn)
        return 0;
    IblisSummon tSummon = {};
    tSummon.nSize = sizeof(IblisSummon);
    tSummon.szSkill = szSkill;
    tSummon.nSkillLevel = nSkillLevel;
    tSummon.nCharLevel = nCharLevel;
    tSummon.nMaxMana = nMaxMana;
    if (!pfn(&tSummon))
        return 0;
    anStats[0] = tSummon.nLife;
    anStats[1] = tSummon.nArmorClass;
    anStats[2] = tSummon.nToHit;
    anStats[3] = tSummon.nMinDamage;
    anStats[4] = tSummon.nMaxDamage;
    return 1;
}

// The chance (0 to 100) that a landed attack in level nLevelId is blocked, from the place's "hitRule" (D2Game/UNIT/
// SUnitDmg.cpp SUNITDMG_ApplyBlockOrDodge, engine/patches/0317); -1 where none decides (Diablo II's stands)
extern "C" int IBLIS_ModBlockChanceFlat(int nLevelId, int bMissile, int nAttackerType, int nAttackerClass, int nAttackerLevel,
    int nAttackerDexterity, int nDefenderType, int nDefenderClass, int nDefenderLevel, int nDefenderDexterity,
    int nDefenderMode, int nDefenderHands, int nDistance, int nChance)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->sHitRule.empty())
        return -1;
    IblisHitChance tHit = {};
    tHit.nLevelId = nLevelId;
    tHit.bMissile = bMissile;
    tHit.nAttackerType = nAttackerType;
    tHit.szAttackerClass = HitClassName(nAttackerType, nAttackerClass);
    tHit.nAttackerLevel = nAttackerLevel;
    tHit.nAttackerDexterity = nAttackerDexterity;
    tHit.nDefenderType = nDefenderType;
    tHit.szDefenderClass = HitClassName(nDefenderType, nDefenderClass);
    tHit.nDefenderLevel = nDefenderLevel;
    tHit.nDefenderDexterity = nDefenderDexterity;
    tHit.nDistance = nDistance;
    tHit.nChance = nChance;
    tHit.bBlock = 1;
    tHit.nDefenderMode = nDefenderMode;
    tHit.nDefenderHands = nDefenderHands;
    return IBLIS_ModHitChance(&tHit);
}

// Whether a hit in level nLevelId gets its defender hit back: the chance (0 to 100) from the place's "hitRule" (D2Game/UNIT/
// SUnitDmg.cpp SUNITDMG_ExecuteMissileDamage, engine/patches/0319); -1 where none decides (Diablo II's stands)
extern "C" int IBLIS_ModHitRecoveryFlat(int nLevelId, int nAttackerType, int nAttackerClass, int nAttackerLevel,
    int nDefenderType, int nDefenderClass, int nDefenderLevel, int nDamage)
{
    IblisHitChance tHit = {};
    tHit.nLevelId = nLevelId;
    tHit.nAttackerType = nAttackerType;
    tHit.szAttackerClass = nAttackerType >= 0 ? HitClassName(nAttackerType, nAttackerClass) : "";
    tHit.nAttackerLevel = nAttackerLevel;
    tHit.nDefenderType = nDefenderType;
    tHit.szDefenderClass = HitClassName(nDefenderType, nDefenderClass);
    tHit.nDefenderLevel = nDefenderLevel;
    tHit.nPhysDamage = nDamage;
    tHit.nChance = -1;
    tHit.bRecovery = 1;
    const int nChance = IBLIS_ModHitChance(&tHit);
    return nChance;
}

extern "C" int IBLIS_WeaponPercent(void);   // D2Game/UNIT/SUnitDmg.cpp IBLIS_WeaponBaseDamage's, just before (0377)
// A player's melee blow on a monster in level nLevelId: its whole base damage (256ths) from the place's "hitRule"
// (D2Game/UNIT/SUnitDmg.cpp SUNITDMG_FillDamageValues, engine/patches/0323), in place of Diablo II's roll and bonuses;
// -1 where none gives it
static int ModDamageBase(int bMissile, int nLevelId, int nAttackerClass, int nAttackerLevel, int nAttackerStrength,
    int nAttackerDexterity, int nDefenderClass, int nDefenderLevel, int nWeaponKinds, int nWeaponMin, int nWeaponMax,
    int nDamageMin, int nDamageMax, int nDamagePercent, unsigned int nRollSeed);
extern "C" int IBLIS_ModDamageBaseFlat(int nLevelId, int nAttackerClass, int nAttackerLevel, int nAttackerStrength,
    int nAttackerDexterity, int nDefenderClass, int nDefenderLevel, int nWeaponKinds, int nWeaponMin, int nWeaponMax,
    int nDamageMin, int nDamageMax, int nDamagePercent, unsigned int nRollSeed)
{
    return ModDamageBase(0, nLevelId, nAttackerClass, nAttackerLevel, nAttackerStrength, nAttackerDexterity, nDefenderClass,
        nDefenderLevel, nWeaponKinds, nWeaponMin, nWeaponMax, nDamageMin, nDamageMax, nDamagePercent, nRollSeed);
}
// A player's arrow (a missile of his Attack) on a monster: the same, with bMissile (D2Game MissMode.cpp, engine/patches/0324)
extern "C" int IBLIS_ModMissileDamageBaseFlat(int nLevelId, int nAttackerClass, int nAttackerLevel, int nAttackerStrength,
    int nAttackerDexterity, int nDefenderClass, int nDefenderLevel, int nWeaponKinds, int nWeaponMin, int nWeaponMax,
    int nDamageMin, int nDamageMax, int nDamagePercent, unsigned int nRollSeed)
{
    return ModDamageBase(1, nLevelId, nAttackerClass, nAttackerLevel, nAttackerStrength, nAttackerDexterity, nDefenderClass,
        nDefenderLevel, nWeaponKinds, nWeaponMin, nWeaponMax, nDamageMin, nDamageMax, nDamagePercent, nRollSeed);
}
static int ModDamageBase(int bMissile, int nLevelId, int nAttackerClass, int nAttackerLevel, int nAttackerStrength,
    int nAttackerDexterity, int nDefenderClass, int nDefenderLevel, int nWeaponKinds, int nWeaponMin, int nWeaponMax,
    int nDamageMin, int nDamageMax, int nDamagePercent, unsigned int nRollSeed)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->sHitRule.empty())
        return -1;
    const auto it = Behaviours().find(pPlace->sHitRule);
    if (it == Behaviours().end() || it->second.sKind != "combat.hit")
        return -1;
    IblisHitChance tHit = {};
    tHit.nSize = sizeof(IblisHitChance);
    tHit.nLevelId = nLevelId;
    tHit.nAttackerType = 0;
    tHit.szAttackerClass = HitClassName(0, nAttackerClass);
    tHit.nAttackerLevel = nAttackerLevel;
    tHit.nAttackerStrength = nAttackerStrength;
    tHit.nAttackerDexterity = nAttackerDexterity;
    tHit.nDefenderType = 1;
    tHit.szDefenderClass = HitClassName(1, nDefenderClass);
    tHit.nDefenderLevel = nDefenderLevel;
    tHit.bMissile = bMissile;
    tHit.bDamage = 1;
    tHit.nDamagePhase = 2;
    tHit.nWeaponKinds = nWeaponKinds;
    tHit.nRollSeed = nRollSeed;
    tHit.nWeaponMin = nWeaponMin;
    tHit.nWeaponMax = nWeaponMax;
    tHit.nDamageMin = nDamageMin;
    tHit.nDamageMax = nDamageMax;
    tHit.nDamagePercent = nDamagePercent;
    tHit.nWeaponPercent = IBLIS_WeaponPercent();
    if (!reinterpret_cast<IblisHitChanceFn>(it->second.pfn)(&tHit) || tHit.nChance != 1)
        return -1;
    return tHit.nPhysDamage > 0 ? tHit.nPhysDamage : 0;
}

// A player's melee blow on a monster in level nLevelId, its physical damage, from the place's "hitRule" (D2Game/UNIT/
// SUnitDmg.cpp SUNITDMG_FillDamageValues, engine/patches/0318): phase 0, whether Diablo II's blunt-against-undead bonus
// stays (1, or -1 with no rule; 0 to drop it); phase 1, the damage (256ths), nPhysDamage itself with no rule.
extern "C" int IBLIS_ModDamageFlat(int nLevelId, int nPhase, int nAttackerClass, int nAttackerLevel, int nAttackerStrength,
    int nAttackerDexterity, int nDefenderClass, int nDefenderLevel, int nWeaponKinds, int nPhysDamage, unsigned int nRollSeed)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->sHitRule.empty())
        return nPhase ? nPhysDamage : -1;
    IblisHitChance tHit = {};
    tHit.nLevelId = nLevelId;
    tHit.nAttackerType = 0;
    tHit.szAttackerClass = HitClassName(0, nAttackerClass);
    tHit.nAttackerLevel = nAttackerLevel;
    tHit.nAttackerStrength = nAttackerStrength;
    tHit.nAttackerDexterity = nAttackerDexterity;
    tHit.nDefenderType = 1;
    tHit.szDefenderClass = HitClassName(1, nDefenderClass);
    tHit.nDefenderLevel = nDefenderLevel;
    tHit.nChance = 1;
    tHit.bDamage = 1;
    tHit.nDamagePhase = nPhase;
    tHit.nPhysDamage = nPhysDamage;
    tHit.nWeaponKinds = nWeaponKinds;
    tHit.nRollSeed = nRollSeed;
    const auto it = Behaviours().find(pPlace->sHitRule);
    if (it == Behaviours().end() || it->second.sKind != "combat.hit")
        return nPhase ? nPhysDamage : -1;
    tHit.nSize = sizeof(IblisHitChance);
    if (!reinterpret_cast<IblisHitChanceFn>(it->second.pfn)(&tHit))
        return nPhase ? nPhysDamage : -1;
    if (nPhase)
        return tHit.nPhysDamage > 0 ? tHit.nPhysDamage : 0;
    return tHit.nChance ? 1 : 0;
}

// the game's side of it, in plain numbers (D2Game/UNIT/SUnitDmg.cpp)
extern "C" int IBLIS_ModHitChanceFlat(int nLevelId, int bMissile, int nAttackerType, int nAttackerClass, int nAttackerLevel,
    int nAttackerDexterity, int nAttackerStrength, int nAttackerEnergy, int nAttackerAttackRating, int nAttackerToHitPercent,
    int nDefenderType, int nDefenderClass, int nDefenderLevel, int nDefenderDexterity, int nDefenderArmorClass,
    int nDefenderDefense, int nDistance, int nChance)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->sHitRule.empty())
        return -1;
    IblisHitChance tHit = {};
    tHit.nLevelId = nLevelId;
    tHit.bMissile = bMissile;
    tHit.nAttackerType = nAttackerType;
    tHit.szAttackerClass = HitClassName(nAttackerType, nAttackerClass);
    tHit.nAttackerLevel = nAttackerLevel;
    tHit.nAttackerDexterity = nAttackerDexterity;
    tHit.nAttackerStrength = nAttackerStrength;
    tHit.nAttackerEnergy = nAttackerEnergy;
    tHit.nAttackerAttackRating = nAttackerAttackRating;
    tHit.nAttackerToHitPercent = nAttackerToHitPercent;
    tHit.nDefenderType = nDefenderType;
    tHit.szDefenderClass = HitClassName(nDefenderType, nDefenderClass);
    tHit.nDefenderLevel = nDefenderLevel;
    tHit.nDefenderDexterity = nDefenderDexterity;
    tHit.nDefenderArmorClass = nDefenderArmorClass;
    tHit.nDefenderDefense = nDefenderDefense;
    tHit.nDistance = nDistance;
    tHit.nChance = nChance;
    return IBLIS_ModHitChance(&tHit);
}

// Whether players only walk in level nLevelId ("walkOnly": true, Diablo's dungeons, where nobody runs): told to run,
// they walk. 0 everywhere else. D2Game/PLAYER/PlrModes.cpp PLRMODE_StartMovement (engine/patches/0315)
extern "C" int IBLIS_ModLevelWalkOnly(int nLevelId)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    return pPlace && pPlace->bWalkOnly ? 1 : 0;
}

// Whether level nLevelId is a place with a "hitRule" (0316): Diablo's combat, where every hit plays the struck unit's
// hit sound as Diablo's PlayEffect and StartPlrHit do, even while another of its sounds plays (engine/patches/0399)
extern "C" int IBLIS_ModLevelHitRule(int nLevelId)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    return pPlace && !pPlace->sHitRule.empty() ? 1 : 0;
}

// How much larger the world is drawn in level nLevelId, in hundredths ("worldZoom": Diablo's places, 125 for Diablo's
// 480 rows on Diablo II's 600): 100 everywhere else (engine/patches/0419)
extern "C" int IBLIS_ModLevelWorldZoom(int nLevelId)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    return pPlace && pPlace->nWorldZoom > 100 ? pPlace->nWorldZoom : 100;
}

// Whether players move in Diablo's eight directions in level nLevelId ("eightWays": true, Diablo's places): each leg of a
// player's walk is made a diagonal and a straight part (D2Common/PATH/Path.cpp PATH_CalculatePath, engine/patches/0363).
// 0 everywhere else.
extern "C" int IBLIS_ModLevelEightWays(int nLevelId)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    return pPlace && pPlace->bEightWays ? 1 : 0;
}

// Diablo's step in level nLevelId ("walkStep", 0366): the milliseconds a player takes to move 2 sub-tiles along an
// axis, or 2 along each axis on a diagonal (one Diablo I square either way: Diablo walks square by square, each step
// the same time whatever its direction), or 0 where players move at Diablo II's speeds. D2Common's path step
// (PATH_ComputeVelocityAndDirectionVectorsToNextPoint), for a player walking or running
extern "C" int IBLIS_ModLevelWalkStep(int nLevelId)
{
    if (nLevelId <= 136)
        return 0;
    // asked at every step of a moving player, on the server's and the client's threads: kept per level once found
    // (the value plus one, 0 not yet; both threads find and write the same value)
    static volatile int anKnown[1024];
    if (nLevelId < 1024 && anKnown[nLevelId])
        return anKnown[nLevelId] - 1;
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    const int nStep = pPlace ? pPlace->nWalkStep : 0;
    if (nLevelId < 1024)
        anKnown[nLevelId] = nStep + 1;
    return nStep;
}

// Diablo's step for a run in level nLevelId ("runStep", 0371): as walkStep, for a player running where a run is
// allowed (Hellfire's town jog: a square each 200 ms, twice its walk); 0 where runs keep Diablo II's speed.
extern "C" int IBLIS_ModLevelRunStep(int nLevelId)
{
    if (nLevelId <= 136)
        return 0;
    static volatile int anKnown[1024];   // as IBLIS_ModLevelWalkStep: asked at every step, on both threads
    if (nLevelId < 1024 && anKnown[nLevelId])
        return anKnown[nLevelId] - 1;
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    const int nStep = pPlace ? pPlace->nRunStep : 0;
    if (nLevelId < 1024)
        anKnown[nLevelId] = nStep + 1;
    return nStep;
}

// The town of level nLevelId's place ("townPortal", 0369): where a town portal from it leads and where a player who
// died there comes back, as Diablo's portals lead to Tristram; 0 where the act's town is (Diablo II's rule).
extern "C" int IBLIS_ModLevelTown(int nLevelId)
{
    if (nLevelId <= 136)
        return 0;
    static volatile int anKnown[1024];   // the town's id plus one, 0 not yet looked up; on the server's and client's threads
    if (nLevelId < 1024 && anKnown[nLevelId])
        return anKnown[nLevelId] - 1;
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    int nTown = pPlace && !pPlace->sTownPortal.empty() ? LevelIdByName(pPlace->sTownPortal) : 0;
    if (nTown < 0)
        nTown = 0;
    if (nLevelId < 1024)
        anKnown[nLevelId] = nTown + 1;
    return nTown;
}

// The square in town place nLevelId that a portal to it stands on ("townPortalAt", 0369): 1 with its square in
// *pnX, *pnY (Diablo I squares of the place's map, two sub-tiles each), 0 for the level's own warp (Diablo II's).
// Diablo's first portal stands at 57,40 in Tristram (devilution portal.cpp WarpDropX/WarpDropY).
extern "C" int IBLIS_ModLevelTownPortalAt(int nLevelId, int* pnX, int* pnY)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->nTownPortalX < 0)
        return 0;
    *pnX = pPlace->nTownPortalX;
    *pnY = pPlace->nTownPortalY;
    return 1;
}

// Whether Nightmare's and Hell's resistance penalty (difficultylevels.txt's ResistPenalty, -20 and -50 in classic)
// counts in level nLevelId: 0 in a place that says "resistPenalty": false (Diablo's levels, where Diablo took nothing
// off), 1 everywhere else. D2Game/UNIT/SUnitDmg.cpp and the client's resistance displays (engine/patches/0096)
extern "C" int IBLIS_ModLevelResistPenalty(int nLevelId)
{
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    return pPlace && pPlace->bNoResistPenalty ? 0 : 1;
}

// soundenviron.txt as the client loaded it (0310): each row's Handle by record, and the songs of rows mods added
namespace
{
std::map<std::string, int> gaSoundEnvironByName;
std::set<int> gaModSongs;
}

// A place's sound environment ("soundEnviron": a soundenviron.txt Handle): its record, or -1 for the level's own
// SoundEnv. D2Client/UNIT/UnitMode.cpp, UNITMODE_GetPlayerSoundEnviron (engine/patches/0310)
extern "C" int IBLIS_ModLevelSoundEnviron(int nLevelId)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || pPlace->sSoundEnviron.empty())
        return -1;
    // without a sound device the client never loads soundenviron.txt, but still asks for the environment: nothing to
    // name then (the level's own is as good)
    if (gaSoundEnvironByName.empty())
        return -1;
    const auto it = gaSoundEnvironByName.find(Lower(pPlace->sSoundEnviron));
    if (it == gaSoundEnvironByName.end())
        Fail("The place \"" + pPlace->sLevel + "\" names the sound environment \"" + pPlace->sSoundEnviron + "\", which soundenviron.txt hasn't.");
    return it->second;
}

// A soundenviron.txt row by its Handle and a sounds.txt row by its name, as the client loaded them: -1 and 0 when the
// table hasn't it (or isn't loaded, without a sound device). D2R's terrorized zone sound (engine/patches/0253)
extern "C" int IBLIS_ModSoundEnvironByHandle(const char* szHandle)
{
    const auto it = szHandle ? gaSoundEnvironByName.find(Lower(szHandle)) : gaSoundEnvironByName.end();
    return it != gaSoundEnvironByName.end() ? it->second : -1;
}

extern "C" int IBLIS_ModSoundByName(const char* szSound)
{
    const auto it = szSound ? gaSoundByName.find(Lower(szSound)) : gaSoundByName.end();
    return it != gaSoundByName.end() && it->second > 0 ? it->second : 0;
}

// The sound a text column names for record nRecord (kStrColumns: missiles' OnDiedSound, overlay's StartSound), as a
// sounds.txt row, 0 for none; looked up once per record (engine/patches/0254)
extern "C" int IBLIS_ModTextColumnId(const char* szTable, const char* szColumn);
extern "C" const char* IBLIS_ModColumnText(int nId, int nRecord);
extern "C" int IBLIS_ModRecordSound(const char* szTable, const char* szColumn, int nRecord)
{
    static std::map<std::pair<int, int>, int> aCache;
    const int nId = IBLIS_ModTextColumnId(szTable, szColumn);
    if (nId < 0 || nRecord < 0 || gaSoundByName.empty())
        return 0;
    const auto tKey = std::make_pair(nId, nRecord);
    const auto it = aCache.find(tKey);
    if (it != aCache.end())
        return it->second;
    const char* szSound = IBLIS_ModColumnText(nId, nRecord);
    const int nSound = szSound && szSound[0] ? IBLIS_ModSoundByName(szSound) : 0;
    aCache.emplace(tKey, nSound);
    return nSound;
}

// Whether sounds.txt row nSound is the song of a soundenviron.txt row a mod added: a song as 1.14d's are (its music
// volume, stopped when the song changes), outside the range 1.14d's songs span (engine/patches/0310)
extern "C" int IBLIS_ModIsSong(int nSound)
{
    return nSound > 0 && gaModSongs.count(nSound) ? 1 : 0;
}

// Whether a level a mod adds is a town ("town": true): no fighting there, as in the acts' towns.
extern "C" int IBLIS_ModLevelIsTown(int nLevelId)
{
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    return pPlace && pPlace->bTown;
}

// The objects.txt row (its Name) a mod's SkillTownPortal portals are drawn as ("townPortalArt"; engine/patches/0433),
// the first mod's that names one, or null: Diablo II's own portal.
// A loaded mod's setting, "MOD:ID" (its manifest's "settings"; 0435): 1 on, 0 off, -1 no such mod or setting.
extern "C" int IBLIS_ModSetting(const char* szKey)
{
    if (!szKey)
        return -1;
    const std::string sKey = Lower(szKey);
    for (const auto& pMod : State().aMods)
        for (const Mod::Setting& tSetting : pMod->aSettings)
            if (SettingKey(*pMod, tSetting) == sKey)
                return SettingOn(*pMod, tSetting) ? 1 : 0;
    return -1;
}

extern "C" const char* IBLIS_ModTownPortalArt(void)
{
    for (const auto& pMod : State().aMods)
        if (!pMod->sTownPortalArt.empty())
            return pMod->sTownPortalArt.c_str();
    return nullptr;
}

// The objects.txt row (its Name) that stands where place nPlace's way in will while it is shut but showing ("wayInShut",
// WayInSet 2; 0515), or null.
extern "C" const char* IBLIS_ModWayInShut(int nPlace)
{
    const ModPlace* pPlace = PlaceOfLevel(nPlace);
    return pPlace && !pPlace->sWayInShut.empty() ? pPlace->sWayInShut.c_str() : nullptr;
}

// The objects.txt row (its Name) place nPlace's way in is drawn as in its "from" level ("wayInArt"; 0433), or null.
extern "C" const char* IBLIS_ModWayInArt(int nPlace)
{
    const ModPlace* pPlace = nPlace > 136 ? PlaceOfLevel(nPlace) : nullptr;
    return pPlace && !pPlace->sWayInArt.empty() ? pPlace->sWayInArt.c_str() : nullptr;
}

// Where place nPlace's way in stands when its "from" level picked map nMap (its lvlprest.txt File<nMap + 1>):
// "wayInAt" (0434), in sub-tiles from that level's corner. 1 with the spot, 0 for beside the first player there.
extern "C" int IBLIS_ModWayInAt(int nPlace, int nMap, int* pnX, int* pnY)
{
    const ModPlace* pPlace = nPlace > 136 ? PlaceOfLevel(nPlace) : nullptr;
    if (!pPlace || nMap < 0 || nMap >= (int)pPlace->aWayInAt.size())
        return 0;
    *pnX = pPlace->aWayInAt[nMap].first;
    *pnY = pPlace->aWayInAt[nMap].second;
    return 1;
}

static std::map<std::string, int> gaPresetIds;   // lvlprest.txt's Def by Name (0514)
static std::map<std::string, int> gaMonsterIds;  // monstats.txt's hcIdx by Id (0535)
struct ModPetClass { int nRow, nSlot; std::string sMonster; };
static std::vector<ModPetClass> gaPetClasses;    // pettype.txt's mclass cells that name a monster (0537)

// The map pieces place nPlace's way in may stand in ("wayInPieces"; 0509), and the spot in it, -1 for its middle: how many
extern "C" int IBLIS_ModWayInPieces(int nPlace, const int** ppnPieces, int* pnNear, int* pnX, int* pnY)
{
    const ModPlace* pPlace = nPlace > 136 ? PlaceOfLevel(nPlace) : nullptr;
    if (!pPlace)
        return 0;
    static std::mutex tNames;
    {
        std::lock_guard<std::mutex> tGuard(tNames);   // the names are worked out once (0518)
        ModPlace& tNamed = *const_cast<ModPlace*>(pPlace);
        for (const std::string& sName : tNamed.aWayInPieceNames)
        {
            const auto it = gaPresetIds.find(Lower(sName));
            if (it == gaPresetIds.end())
                Fail("The place \"" + pPlace->sLevel + "\": \"wayInPieces\": lvlprest.txt has no row \"" + sName + "\".");
            tNamed.aWayInPieces.push_back(it->second);
        }
        tNamed.aWayInPieceNames.clear();
    }
    *ppnPieces = pPlace->aWayInPieces.data();
    *pnNear = pPlace->nWayInNear;
    *pnX = pPlace->nWayInX;
    *pnY = pPlace->nWayInY;
    return (int)pPlace->aWayInPieces.size();
}

// The places whose way in stands in level nLevelId: the nIndex-th one's level id, or 0 after the last.
extern "C" int IBLIS_ModWayIn(int nLevelId, int nIndex)
{
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if (tPlace.sFrom.empty() || LevelIdByName(tPlace.sFrom) != nLevelId)
                continue;
            const int nPlace = LevelIdByName(tPlace.sLevel);
            if (nPlace <= 0)
                Fail("The mod \"" + pMod->sId + "\": the place \"" + tPlace.sLevel + "\" is not a levels.txt Name.");
            if (nIndex-- == 0)
                return nPlace;
        }
    }
    return 0;
}


static int FindColumn(const std::vector<std::string>& aHeader, const std::string& sName)
{
    for (size_t i = 0; i < aHeader.size(); ++i)
    {
        if (_stricmp(aHeader[i].c_str(), sName.c_str()) == 0)
            return static_cast<int>(i);
    }
    return -1;
}

static int AutoNumberColumn(const std::string& sTable, const std::vector<std::string>& aHeader)
{
    if (sTable == "monstats") return FindColumn(aHeader, "hcIdx");
    if (sTable == "levels") return FindColumn(aHeader, "Id");
    if (sTable == "lvlprest") return FindColumn(aHeader, "Def");
    return -1;
}

// "rechargers" (0539): the trader nClassId is, the first mod's that names him; his price for one missing charge, in hundredths of
// a gold piece; and his shop's strings (0 the button, 1 all worn, with its price, 2 an item's price, 3 the question)
static const ModRecharger* RechargerOf(int nClassId)
{
    if (State().bActive && nClassId >= 0)
        for (const auto& pMod : State().aMods)
            for (const ModRecharger& tRecharger : pMod->aRechargers)
            {
                const auto it = gaMonsterIds.find(Lower(tRecharger.sNpc));
                if (it != gaMonsterIds.end() && it->second == nClassId)
                    return &tRecharger;
            }
    return nullptr;
}
extern "C" int IBLIS_IsRecharger(int nClassId) { return RechargerOf(nClassId) != nullptr; }
extern "C" long long IBLIS_RechargeHundredths(int nClassId, int nQuality, int bRuneword, int nItemLevel, int nSkillLevel)
{
    const ModRecharger* p = RechargerOf(nClassId);
    if (!p)
        return 0;
    const int nPercent = bRuneword ? p->nRuneword : nQuality >= 0 && nQuality < 10 ? p->aPercent[nQuality] : 100;
    return static_cast<long long>((p->fSkill * nSkillLevel * nSkillLevel + p->fItem * nItemLevel) * nPercent + 0.5);
}
extern "C" int IBLIS_ModStringByKey(const char* szKey, const wchar_t** ppText);
extern "C" int IBLIS_RechargerString(int nWhich)
{
    static const int aGame[4] = { 0xD0A, 0x276F, 0xD02, 0xD17 };   // a smith's own
    const wchar_t* pText = nullptr;
    for (const auto& pMod : State().aMods)
        if (!pMod->aRechargers.empty())
            if (const int nString = IBLIS_ModStringByKey(pMod->aRechargers[0].aStrings[nWhich].c_str(), &pText))
                return nString;
    return aGame[nWhich];
}

// "npcMenus" (0540): what the client's menu shows (D2Client UI/npcmenu.cpp) and the server checks (D2Game PLAYER/PlrTrade.cpp); the first mod's
// that names him
static const ModNpcMenu* NpcMenuOf(int nClassId)
{
    if (State().bActive && nClassId >= 0)
        for (const auto& pMod : State().aMods)
            for (const ModNpcMenu& tMenu : pMod->aNpcMenus)
            {
                const auto it = gaMonsterIds.find(Lower(tMenu.sNpc));
                if (it != gaMonsterIds.end() && it->second == nClassId)
                    return &tMenu;
            }
    return nullptr;
}
extern "C" int IBLIS_NpcMenuRows(int nClassId)
{
    const ModNpcMenu* p = NpcMenuOf(nClassId);
    return p ? static_cast<int>(p->aRows.size()) : 0;
}
extern "C" int IBLIS_NpcMenuString(int nClassId, int nRow, int nWhich)
{
    const ModNpcMenu* p = NpcMenuOf(nClassId);
    if (!p || nRow < 0 || nRow >= static_cast<int>(p->aRows.size()) || nWhich < 0 || nWhich > 3 || p->aRows[nRow].aStrings[nWhich].empty())
        return 0;
    const wchar_t* pText = nullptr;
    return IBLIS_ModStringByKey(p->aRows[nRow].aStrings[nWhich].c_str(), &pText);
}
extern "C" int IBLIS_NpcMenuKeeps(int nClassId, int nRow)   // 0541
{
    const ModNpcMenu* p = NpcMenuOf(nClassId);
    return p && nRow >= 0 && nRow < static_cast<int>(p->aRows.size()) && p->aRows[nRow].bList;
}
extern "C" int IBLIS_NpcMenuPrice(int nClassId, int nRow, int nLevel)
{
    const ModNpcMenu* p = NpcMenuOf(nClassId);
    return p && nRow >= 0 && nRow < static_cast<int>(p->aRows.size()) ? p->aRows[nRow].nPerLevelSquared * nLevel * nLevel : 0;
}

// pettype.txt's nIndex-th mclass cell that names a monster: its row, which of the four it is, and the monster's number, asked for once
// monstats.txt is read; -1 past the last (0537)
extern "C" int IBLIS_ModPetClass(int nIndex, int* pnRow, int* pnSlot)
{
    if (nIndex < 0 || static_cast<size_t>(nIndex) >= gaPetClasses.size())
        return -1;
    const ModPetClass& tClass = gaPetClasses[static_cast<size_t>(nIndex)];
    const auto it = gaMonsterIds.find(Lower(tClass.sMonster));
    if (it == gaMonsterIds.end())
        Fail("pettype.txt names the monster \"" + tClass.sMonster + "\", which monstats.txt has no row for.");
    *pnRow = tClass.nRow;
    *pnSlot = tClass.nSlot;
    return it->second;
}

// The tables a place needs numbers in: levels.txt rows a mod adds get their Id (their row's number, the
// "Expansion" line not counted), lvlprest.txt rows their Def, and lvlprest.txt's LevelId and lvlmaze.txt's Level may name a level; and
// monstats.txt rows a mod adds their hcIdx.
static void NumberAddedRows(const std::string& sTable, const std::vector<std::string>& aHeader, std::vector<std::vector<std::string>>& aRows)
{
    const bool bLevels = sTable == "levels", bPresets = sTable == "lvlprest", bMazes = sTable == "lvlmaze";   // 0507: a maze's too
    if (sTable == "monstats")
    {
        // monstats.txt rows a mod adds with hcIdx blank get the number after the row before them
        const int nColumn = AutoNumberColumn(sTable, aHeader);
        int nLast = -1;
        for (auto& aRow : aRows)
        {
            if (nColumn < 0 || static_cast<int>(aRow.size()) <= nColumn || aRow.empty() || Lower(aRow[0]) == "expansion")
                continue;
            if (aRow[nColumn].empty())
                aRow[nColumn] = std::to_string(nLast + 1);
            nLast = std::atoi(aRow[nColumn].c_str());
            gaMonsterIds[Lower(aRow[0])] = nLast;   // 0535
        }
        return;
    }
    if (sTable == "pettype")
    {
        // (0537) whose portrait an icon is may be a monstats.txt Id. The game reads this table first, so the number follows (IBLIS_ModPetClass)
        gaPetClasses.clear();
        for (size_t i = 0; i < aHeader.size(); ++i)
            if (Lower(aHeader[i]).compare(0, 6, "mclass") == 0)
                for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                    if (i < aRows[nRow].size() && aRows[nRow][i].find_first_not_of("-0123456789 ") != std::string::npos)
                    {
                        gaPetClasses.push_back({ static_cast<int>(nRow), std::atoi(aHeader[i].c_str() + 6) - 1, aRows[nRow][i] });
                        aRows[nRow][i] = "65535";
                    }
        return;
    }
    if (sTable == "hireling")
    {
        // (0535) who hires a man out and what he is may be a monstats.txt Id, for a monster a mod adds has no number of its own
        for (size_t i = 0; i < aHeader.size(); ++i)
            if (Lower(aHeader[i]) == "seller" || Lower(aHeader[i]) == "class")
                for (auto& aRow : aRows)
                    if (i < aRow.size() && aRow[i].find_first_not_of("-0123456789 ") != std::string::npos)
                    {
                        const auto it = gaMonsterIds.find(Lower(aRow[i]));
                        if (it == gaMonsterIds.end())
                            Fail("hireling.txt: the row \"" + aRow[0] + "\" names the monster \"" + aRow[i] + "\", which monstats.txt has no row for.");
                        aRow[i] = std::to_string(it->second);
                    }
        return;
    }
    if (!bLevels && !bPresets && !bMazes)
        return;
    const int nNumber = AutoNumberColumn(sTable, aHeader);
    const int nLevel = bPresets ? FindColumn(aHeader, "LevelId") : bMazes ? FindColumn(aHeader, "Level") : -1;
    int nIndex = 0;
    for (auto& aRow : aRows)
    {
        if (aRow.empty() || Lower(aRow[0]) == "expansion")
            continue;
        if (nNumber >= 0 && static_cast<int>(aRow.size()) > nNumber && aRow[nNumber].empty())
            aRow[nNumber] = std::to_string(nIndex);
        if (bLevels && nNumber >= 0 && static_cast<int>(aRow.size()) > nNumber)
            gaLevelIds[Lower(aRow[0])] = std::atoi(aRow[nNumber].c_str());
        if (bPresets && nNumber >= 0 && static_cast<int>(aRow.size()) > nNumber)
            gaPresetIds[Lower(aRow[0])] = std::atoi(aRow[nNumber].c_str());   // 0514
        if (nLevel >= 0 && static_cast<int>(aRow.size()) > nLevel && !aRow[nLevel].empty()
            && aRow[nLevel].find_first_not_of("-0123456789") != std::string::npos)
        {
            const int nId = LevelIdByName(aRow[nLevel]);
            if (nId < 0)
                Fail(sTable + ".txt: the row \"" + aRow[0] + "\" names the level \"" + aRow[nLevel] + "\", which levels.txt has no row for.");
            aRow[nLevel] = std::to_string(nId);
        }
        ++nIndex;
    }
    // a level's Vis0 to Vis7 may name a level too (0514), one further down included
    for (int nVis = 0; bLevels && nVis < 8; ++nVis)
    {
        const int nColumn = FindColumn(aHeader, "Vis" + std::to_string(nVis));
        for (auto& aRow : aRows)
            if (nColumn >= 0 && static_cast<int>(aRow.size()) > nColumn
                && aRow[nColumn].find_first_not_of("-0123456789 ") != std::string::npos)
            {
                const int nId = LevelIdByName(aRow[nColumn]);
                if (nId < 0)
                    Fail("levels.txt: the row \"" + aRow[0] + "\" leads to the level \"" + aRow[nColumn] + "\", which it has no row for.");
                aRow[nColumn] = std::to_string(nId);
            }
    }
    if (bLevels && nIndex > 255)
        Fail("levels.txt has " + std::to_string(nIndex) + " levels; the game has room for 255.");
}

// ---- Characters and their mods (E2) ----
//
// A character saved under a profile gets <name>.mods beside its .d2s: the mods it was saved with, one "id version"
// line each, in load order. The .d2s itself stays 1.14d's. Saved without a profile, the file is removed.
namespace
{
std::string ModsFileFor(const char* szSavePath)
{
    std::string sPath(szSavePath ? szSavePath : "");
    if (sPath.size() > 4 && _stricmp(sPath.c_str() + sPath.size() - 4, ".d2s") == 0)
        sPath.resize(sPath.size() - 4);
    return sPath + ".mods";
}

// "id version" lines (version "-" for a classic mod), comments and blank lines skipped.
std::vector<std::pair<std::string, std::string>> ParseModsFile(const std::string& sText)
{
    std::vector<std::pair<std::string, std::string>> aMods;
    size_t nStart = 0;
    while (nStart < sText.size())
    {
        size_t nEnd = sText.find('\n', nStart);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        std::string sLine = sText.substr(nStart, nEnd - nStart);
        nStart = nEnd + 1;
        const size_t nHash = sLine.find('#');
        if (nHash != std::string::npos)
            sLine.resize(nHash);
        const size_t nFirst = sLine.find_first_not_of(" \t\r");
        if (nFirst == std::string::npos)
            continue;
        sLine = sLine.substr(nFirst, sLine.find_last_not_of(" \t\r") - nFirst + 1);
        const size_t nSpace = sLine.find_first_of(" \t");
        if (nSpace == std::string::npos)
            aMods.emplace_back(sLine, "-");
        else
            aMods.emplace_back(sLine.substr(0, nSpace), sLine.substr(sLine.find_first_not_of(" \t", nSpace)));
    }
    return aMods;
}

std::vector<std::pair<std::string, std::string>> CurrentMods()
{
    std::vector<std::pair<std::string, std::string>> aMods;
    for (const auto& pMod : State().aMods)
        aMods.emplace_back(pMod->sId, pMod->bManifest ? pMod->sVersion : std::string("-"));
    return aMods;
}
}

// After a character's .d2s is written: record the mods it was saved with (or, without a profile, drop the record).
extern "C" void IBLIS_ModRecordCharacter(const char* szSavePath)
{
    const std::string sPath = ModsFileFor(szSavePath);
    const ModState& tState = State();
    if (!tState.bActive)
    {
        DeleteFileA(sPath.c_str());
        return;
    }
    std::string sText = "# Iblis Engine: the mods this character was last saved with (profile " + tState.sProfile + "), in load order.\r\n";
    for (const auto& tMod : CurrentMods())
        sText += tMod.first + " " + tMod.second + "\r\n";
    HANDLE hFile = CreateFileA(sPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return;
    DWORD nWritten = 0;
    WriteFile(hFile, sText.data(), static_cast<DWORD>(sText.size()), &nWritten, nullptr);
    CloseHandle(hFile);
}

// ---- A mod's state kept with a character (docs/QUESTS.md Q1; engine/patches/0072) ----
//
// Each mod may keep bytes with a character, one block per difficulty, in "<name>.<mod id>.state" beside the .d2s:
// "IBST", version 1, then for each of the three difficulties a 32-bit size and that many bytes. They are held by the
// player's unit id from when his save is read until it is written again.
namespace
{
typedef std::map<std::string, std::array<std::string, 3>> CharacterStates;   // by mod id (lower case)
std::map<unsigned int, CharacterStates>& PlayerStates()
{
    static std::map<unsigned int, CharacterStates> aStates;
    return aStates;
}

std::string StateFileFor(const char* szSavePath, const std::string& sModId)
{
    std::string sPath(szSavePath ? szSavePath : "");
    if (sPath.size() > 4 && _stricmp(sPath.c_str() + sPath.size() - 4, ".d2s") == 0)
        sPath.resize(sPath.size() - 4);
    return sPath + "." + sModId + ".state";
}

// A mod's blocks as its file holds them, and back
std::string StateBytes(const std::array<std::string, 3>& aBlocks)
{
    std::string sData = "IBST";
    const unsigned int nVersion = 1;
    sData.append(reinterpret_cast<const char*>(&nVersion), 4);
    for (const std::string& sBlock : aBlocks)
    {
        const unsigned int nSize = static_cast<unsigned int>(sBlock.size());
        sData.append(reinterpret_cast<const char*>(&nSize), 4);
        sData += sBlock;
    }
    return sData;
}

bool StateFromBytes(const std::string& sData, std::array<std::string, 3>& aBlocks)
{
    if (sData.size() < 8 || sData.compare(0, 4, "IBST") != 0)
        return false;
    size_t nAt = 8;
    for (int i = 0; i < 3 && nAt + 4 <= sData.size(); ++i)
    {
        unsigned int nSize = 0;
        memcpy(&nSize, sData.data() + nAt, 4);
        nAt += 4;
        if (nSize > sData.size() - nAt)
            break;
        aBlocks[i] = sData.substr(nAt, nSize);
        nAt += nSize;
    }
    return true;
}

void WriteStateFile(const std::string& sPath, const std::string& sData)
{
    HANDLE hFile = CreateFileA(sPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return;
    DWORD nWritten = 0;
    WriteFile(hFile, sData.data(), static_cast<DWORD>(sData.size()), &nWritten, nullptr);
    CloseHandle(hFile);
}
}

// When a character's .d2s has been read and his unit made: his mods' state, from their files
extern "C" void IBLIS_ModLoadCharacterState(const char* szSavePath, unsigned int nPlayerId)
{
    if (szSavePath && *szSavePath)   // the save folder, for the items mods keep between games (0345)
    {
        std::string sFolder(szSavePath);
        const size_t nSlash = sFolder.find_last_of("\\/");
        if (nSlash != std::string::npos)
            ItemSaveFolder() = sFolder.substr(0, nSlash + 1);
    }
    CharacterStates& tStates = PlayerStates()[nPlayerId];
    tStates.clear();
    if (!State().bActive)
        return;
    for (const auto& pMod : State().aMods)
    {
        std::array<std::string, 3> aBlocks;
        if (StateFromBytes(ReadDiskFile(StateFileFor(szSavePath, pMod->sId)), aBlocks))
            tStates[Lower(pMod->sId)] = aBlocks;
    }
}

// ---- A mod's state in a game over a network (engine/patches/0531) ----
//
// The server of a TCP/IP or open game has no file of its players (its host's own character included): each client sends
// his .d2s as he joins and gets it back whenever Diablo II saves. His mods' state goes with it, behind the .d2s: for each mod a
// byte for the length of its id, the id, a 32-bit size and the bytes its .state file holds; then the 32-bit size of all
// that and "IBSE". The .d2s says its own size, so what is behind it is told apart from it. A state too big for the room
// has the size 0: the server then leaves the player's file as it is. Only mods that run here are read or written.
namespace
{
const int STATE_TAIL_END = 8;

std::map<unsigned int, std::set<std::string>>& WithheldStates()   // those whose size was 0
{
    static std::map<unsigned int, std::set<std::string>> aStates;
    return aStates;
}

int SaveSizeWithoutState(const unsigned char* pSave, int nSize)
{
    if (!pSave || nSize < 0x14F + STATE_TAIL_END || memcmp(pSave + nSize - 4, "IBSE", 4) != 0)
        return nSize;
    unsigned int nMagic = 0, nVersion = 0, nFile = 0, nTail = 0;
    memcpy(&nMagic, pSave, 4);
    memcpy(&nVersion, pSave + 4, 4);
    memcpy(&nFile, pSave + 8, 4);
    memcpy(&nTail, pSave + nSize - STATE_TAIL_END, 4);
    if (nMagic != 0xAA55AA55 || nVersion <= 0x5B || nTail > static_cast<unsigned int>(nSize - STATE_TAIL_END) || nFile != nSize - STATE_TAIL_END - nTail)
        return nSize;
    return static_cast<int>(nFile);
}

// Each mod's bytes behind a save, for the mods that run here
template <class F> void EachStateInSave(const unsigned char* pSave, int nSize, F fn)
{
    const int nFile = SaveSizeWithoutState(pSave, nSize);
    if (nFile == nSize || !State().bActive)
        return;
    const std::string sTail(reinterpret_cast<const char*>(pSave) + nFile, nSize - STATE_TAIL_END - nFile);
    for (size_t nAt = 0; nAt < sTail.size();)
    {
        const size_t nId = static_cast<unsigned char>(sTail[nAt++]);
        if (sTail.size() - nAt < nId + 4)
            return;
        const std::string sId = Lower(sTail.substr(nAt, nId));
        nAt += nId;
        unsigned int nBytes = 0;
        memcpy(&nBytes, sTail.data() + nAt, 4);
        nAt += 4;
        if (nBytes > sTail.size() - nAt)
            return;
        for (const auto& pMod : State().aMods)
            if (Lower(pMod->sId) == sId)
            {
                fn(sId, sTail.substr(nAt, nBytes));
                break;
            }
        nAt += nBytes;
    }
}

int PutStatesBehindSave(const std::map<std::string, std::string>& aStates, void* pSave, int nSize, int nMax)
{
    std::string sTail;
    for (const auto& tMod : aStates)
    {
        if (tMod.first.size() > 255)
            continue;
        std::string sEntry(1, static_cast<char>(tMod.first.size()));
        sEntry += tMod.first;
        // room is kept for the others' "too big"
        const bool bFits = nSize + sTail.size() + sEntry.size() + 4 + tMod.second.size() + STATE_TAIL_END + 260 * aStates.size() <= static_cast<size_t>(nMax);
        const unsigned int nBytes = bFits ? static_cast<unsigned int>(tMod.second.size()) : 0;
        sEntry.append(reinterpret_cast<const char*>(&nBytes), 4);
        sTail += sEntry;
        if (bFits)
            sTail += tMod.second;
    }
    if (sTail.empty() || nSize + sTail.size() + STATE_TAIL_END > static_cast<size_t>(nMax))
        return nSize;
    const unsigned int nTail = static_cast<unsigned int>(sTail.size());
    sTail.append(reinterpret_cast<const char*>(&nTail), 4);
    sTail += "IBSE";
    memcpy(static_cast<char*>(pSave) + nSize, sTail.data(), sTail.size());
    return nSize + static_cast<int>(sTail.size());
}
}

extern "C" int IBLIS_ModSaveSize(const void* pSave, int nSize)
{
    return SaveSizeWithoutState(static_cast<const unsigned char*>(pSave), nSize);
}

// The client, joining: his files' state behind the save he sends. The new size
extern "C" int IBLIS_ModStateFilesToSave(const char* szSavePath, void* pSave, int nSize, int nMax)
{
    std::map<std::string, std::string> aStates;
    if (State().bActive)
        for (const auto& pMod : State().aMods)
        {
            const std::string sData = ReadDiskFile(StateFileFor(szSavePath, pMod->sId));
            if (sData.size() >= 8 && sData.compare(0, 4, "IBST") == 0)
                aStates[Lower(pMod->sId)] = sData;
        }
    return PutStatesBehindSave(aStates, pSave, nSize, nMax);
}

// The server, as he joins
extern "C" void IBLIS_ModStateFromSave(unsigned int nPlayerId, const void* pSave, int nSize)
{
    CharacterStates& tStates = PlayerStates()[nPlayerId];
    std::set<std::string>& aWithheld = WithheldStates()[nPlayerId];
    aWithheld.clear();
    EachStateInSave(static_cast<const unsigned char*>(pSave), nSize, [&](const std::string& sId, const std::string& sData)
    {
        std::array<std::string, 3> aBlocks;
        if (sData.empty())
            aWithheld.insert(sId);
        else if (StateFromBytes(sData, aBlocks))
            tStates[sId] = aBlocks;
    });
}

// The server, as it saves him: his state behind the save he gets. The new size
extern "C" int IBLIS_ModStateToSave(unsigned int nPlayerId, void* pSave, int nSize, int nMax)
{
    std::map<std::string, std::string> aStates;
    const auto it = PlayerStates().find(nPlayerId);
    if (State().bActive && it != PlayerStates().end())
        for (const auto& tMod : it->second)
            if (!WithheldStates()[nPlayerId].count(tMod.first))
                aStates[tMod.first] = StateBytes(tMod.second);
    return PutStatesBehindSave(aStates, pSave, nSize, nMax);
}

// The client, as the save comes back: the state to his files
extern "C" void IBLIS_ModStateSaveToFiles(const char* szSavePath, const void* pSave, int nSize)
{
    EachStateInSave(static_cast<const unsigned char*>(pSave), nSize, [&](const std::string& sId, const std::string& sData)
    {
        std::array<std::string, 3> aBlocks;
        if (StateFromBytes(sData, aBlocks))
            WriteStateFile(StateFileFor(szSavePath, sId), StateBytes(aBlocks));
    });
}

// A character the server got from his own computer: his mods' state starts empty (engine/patches/0418), and is then what came
// behind his save, if anything did. Before 0418 he had none at all: StateRead said "no such player" and a mod's quest
// code did nothing for him (the Darkening's Wounded Townsman took a joining player's click and said nothing).
extern "C" void IBLIS_ModStartCharacterState(unsigned int nPlayerId)
{
    PlayerStates()[nPlayerId].clear();
    WithheldStates()[nPlayerId].clear();
}

// After a character's .d2s is written: his mods' state, to their files (a mod with none written has none)
extern "C" void IBLIS_ModSaveCharacterState(const char* szSavePath, unsigned int nPlayerId)
{
    const auto it = PlayerStates().find(nPlayerId);
    if (it == PlayerStates().end() || !State().bActive)
        return;
    for (const auto& tMod : it->second)
        WriteStateFile(StateFileFor(szSavePath, tMod.first), StateBytes(tMod.second));
}

extern "C" int IBLIS_StateRead(const char* szModId, unsigned int nPlayerId, int nDifficulty, void* pBuffer, int nMax)
{
    const auto it = PlayerStates().find(nPlayerId);
    if (!szModId || nDifficulty < 0 || nDifficulty > 2 || it == PlayerStates().end())
        return -1;
    const auto jt = it->second.find(Lower(szModId));
    if (jt == it->second.end())
        return 0;
    const std::string& sBlock = jt->second[nDifficulty];
    if (pBuffer && nMax > 0)
        memcpy(pBuffer, sBlock.data(), sBlock.size() < static_cast<size_t>(nMax) ? sBlock.size() : static_cast<size_t>(nMax));
    return static_cast<int>(sBlock.size());
}

extern "C" int IBLIS_StateWrite(const char* szModId, unsigned int nPlayerId, int nDifficulty, const void* pData, int nSize)
{
    const auto it = PlayerStates().find(nPlayerId);
    if (!szModId || nDifficulty < 0 || nDifficulty > 2 || nSize < 0 || nSize > 65536 || (nSize && !pData) || it == PlayerStates().end())
        return 0;
    it->second[Lower(szModId)][nDifficulty].assign(static_cast<const char*>(pData), static_cast<size_t>(nSize));
    return 1;
}

// (0416) The shared stash is kept per load order: the profile's mods' ids in order (their versions don't count, so a
// mod's update keeps the stash), each order's stash in "Stash <id>\" beside the profile's saves with a "load order.txt"
// naming its mods. A mod that is only a manifest adds no rows and doesn't count.
// Every load order of a profile numbers the rows its mods add the same way (KeepRowNumbers), so a character taken to another load order reads that order's stash as its own items. The stash from before (the
// profile's one, beside its saves) becomes the stash of the first load order that opens it. szOut gets the file;
// 0 without a profile's mods (the caller keeps its own path).
namespace
{
std::uint64_t Fnv64(const void* pData, size_t nSize, std::uint64_t nHash);
std::string Hex(std::uint64_t n, int nDigits);
bool WriteDiskFile(const std::string& sPath, const std::string& sText);
}

namespace
{
bool OnlyManifest(const Mod& tMod)
{
    if (tMod.eKind != Mod::Folder || tMod.pConverted)
        return false;
    std::vector<std::string> aFiles;
    ListFolder(tMod.sPath, "", aFiles, 0);
    return aFiles.size() == 1 && Lower(aFiles[0]) == "manifest.json";
}
}

// The stash files (D2Game PLAYER/PlrSave.cpp): written whole beside the old file, then put in its place.
extern "C" int IBLIS_ModWriteStash(const char* szFile, const void* pData, int nSize)
{
    return WriteDiskFile(szFile, std::string(static_cast<const char*>(pData), static_cast<size_t>(nSize)));
}

// A stash file that can't be read whole is copied to "<file>.damaged", as the next save writes over it.
extern "C" void IBLIS_ModKeepDamaged(const char* szFile)
{
    const std::string sKept = std::string(szFile) + ".damaged";
    if (!IsFile(sKept))
        WriteDiskFile(sKept, ReadDiskFile(szFile));
}

extern "C" int IBLIS_ModStashFile(const char* szFolder, const char* szName, char* szOut, int nOutSize)
{
    const ModState& tState = State();
    if (!tState.bActive || tState.aMods.empty() || !szFolder || !szName || !szOut || nOutSize <= 0)
        return 0;
    std::string sIds, sAllIds, sList;
    for (const auto& pMod : tState.aMods)
    {
        const std::string sId = Lower(pMod->sId) + "\n";
        sAllIds += sId;
        if (OnlyManifest(*pMod))
            continue;
        sIds += sId;
        sList += pMod->sId + "\r\n";
    }
    const auto StashFolder = [szFolder](const std::string& s)
    {
        return std::string(szFolder) + "Stash " + Hex(Fnv64(s.data(), s.size(), 0xCBF29CE484222325ull), 8) + "\\";
    };
    const std::string sFolder = StashFolder(sIds);
    const std::string sFile = sFolder + szName;
    if (static_cast<int>(sFile.size()) >= nOutSize || !MakeFolders(sFile))
        return 0;
    if (!IsFile(sFolder + "load order.txt"))
        WriteDiskFile(sFolder + "load order.txt", "# The load order whose shared stash this folder holds (Iblis Engine, docs/MODDING.md \"Shared stash\").\r\n" + sList);
    // a stash from when the manifest-only mods counted, or from before 0416
    for (const std::string& sBefore : { StashFolder(sAllIds) + szName, std::string(szFolder) + szName })
        if (!IsFile(sFile) && IsFile(sBefore))
            MoveFileExA(sBefore.c_str(), sFile.c_str(), 0);
    memcpy(szOut, sFile.c_str(), sFile.size() + 1);
    return 1;
}

// Before a character's .d2s is read: 1 to go on, 0 when the player cancels after being told that the mods differ
// from the ones it was last saved with. A character with no record (never saved with mods) just goes on.
extern "C" int IBLIS_ModCheckCharacter(const char* szSavePath)
{
    const std::string sText = ReadDiskFile(ModsFileFor(szSavePath));
    if (sText.empty())
        return 1;
    const auto aSaved = ParseModsFile(sText);
    const auto aNow = CurrentMods();
    std::string sAdded, sRemoved, sChanged;
    for (const auto& tNow : aNow)
    {
        bool bFound = false;
        for (const auto& tSaved : aSaved)
        {
            if (_stricmp(tSaved.first.c_str(), tNow.first.c_str()) == 0)
            {
                bFound = true;
                if (tSaved.second != tNow.second)
                    sChanged += "  " + tNow.first + " " + tSaved.second + " -> " + tNow.second + "\n";
            }
        }
        if (!bFound)
            sAdded += "  " + tNow.first + " " + tNow.second + "\n";
    }
    for (const auto& tSaved : aSaved)
    {
        bool bFound = false;
        for (const auto& tNow : aNow)
            bFound = bFound || _stricmp(tSaved.first.c_str(), tNow.first.c_str()) == 0;
        if (!bFound)
            sRemoved += "  " + tSaved.first + " " + tSaved.second + "\n";
    }
    // (0416) the mods both lists have, in each list's order: a different order is a different load order
    std::string sOrder;
    {
        std::vector<std::string> aWas, aNowOrder;
        for (const auto& tSaved : aSaved)
            for (const auto& tNow : aNow)
                if (_stricmp(tSaved.first.c_str(), tNow.first.c_str()) == 0)
                    aWas.push_back(tNow.first);
        for (const auto& tNow : aNow)
            for (const auto& tSaved : aSaved)
                if (_stricmp(tSaved.first.c_str(), tNow.first.c_str()) == 0)
                    aNowOrder.push_back(tNow.first);
        if (aWas != aNowOrder)
        {
            const auto Join = [](const std::vector<std::string>& a) {
                std::string sOut;
                for (size_t i = 0; i < a.size(); ++i)
                    sOut += (i ? ", " : "") + a[i];
                return sOut;
            };
            sOrder = "  was: " + Join(aWas) + "\n  now: " + Join(aNowOrder) + "\n";
        }
    }
    if (sAdded.empty() && sRemoved.empty() && sChanged.empty() && sOrder.empty())
        return 1;
    std::string sMessage = "This character was last saved with different mods.\n\n";
    if (!sRemoved.empty())
        sMessage += "No longer loaded:\n" + sRemoved + "\n";
    if (!sAdded.empty())
        sMessage += "Newly loaded:\n" + sAdded + "\n";
    if (!sOrder.empty())
        sMessage += "Another load order:\n" + sOrder + "\n";
    if (!sChanged.empty())
        sMessage += "Another version:\n" + sChanged + "\n";
    if ((!sRemoved.empty() || !sAdded.empty() || !sOrder.empty()) && IBLIS_ModSharedStashPages() > 0)
        sMessage += "Its shared stash will be this load order's; the other load order keeps its own.\n";
    sMessage += "Items or skills from a missing mod can be lost when the character is saved.\nPlay it anyway?";
    return MessageBoxA(nullptr, sMessage.c_str(), "Iblis Engine: mods", MB_OKCANCEL | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND) == IDOK;
}

// ---- Patch tables (E3) ----
//
// A mod changes an excel table with patches/<stage>/<table>.patch.txt (stage base, update or final): tab-separated
// like the table, its first header cell naming the key column (or *row for row numbers), then only the columns it
// changes, and *remove to remove rows. A blank cell leaves the field alone, *clear empties it, a key the table lacks
// adds a row at the end. Every mod's base patches apply in load order, then every update, then every final; a field
// two mods set to different values goes to the later one and is reported. A whole <table>.txt in a mod replaces the
// table first, through the file lookup above.
namespace
{
const char* const kStages[] = {"base", "update", "final"};

std::vector<std::string> SplitTabs(const std::string& sLine)
{
    std::vector<std::string> aCells;
    aCells.reserve(static_cast<size_t>(std::count(sLine.begin(), sLine.end(), '\t')) + 1);
    size_t nStart = 0;
    for (;;)
    {
        const size_t nTab = sLine.find('\t', nStart);
        aCells.push_back(sLine.substr(nStart, nTab == std::string::npos ? std::string::npos : nTab - nStart));
        if (nTab == std::string::npos)
            return aCells;
        nStart = nTab + 1;
    }
}

std::string FirstCell(const std::string& sLine)
{
    return sLine.substr(0, sLine.find('\t'));
}

std::vector<std::string> SplitLines(const std::string& sText)
{
    std::vector<std::string> aLines;
    size_t nStart = 0;
    while (nStart < sText.size())
    {
        size_t nEnd = sText.find('\n', nStart);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        std::string sLine = sText.substr(nStart, nEnd - nStart);
        if (!sLine.empty() && sLine.back() == '\r')
            sLine.pop_back();
        aLines.push_back(sLine);
        nStart = nEnd + 1;
    }
    while (!aLines.empty() && aLines.back().empty())
        aLines.pop_back();
    return aLines;
}

// A file the mod itself holds (its folder, .mpq or .zip), by its path from the mod's root, or "".
static std::string ReadOwnModFile(Mod& tMod, const std::string& sRelative)
{
    if (tMod.eKind == Mod::Folder)
        return ReadDiskFile(tMod.sPath + sRelative);
    if (tMod.eKind == Mod::Mpq)
        return ReadMpqFile(tMod, sRelative.c_str());
    const std::string sKey = Lower(sRelative);
    const auto itEntry = tMod.aZip.find(sKey);
    if (itEntry == tMod.aZip.end())
        return std::string();
    const std::string sPath = Unpack(tMod, sKey, itEntry->second);
    if (sPath.empty())
        Fail("Can't unpack " + sRelative + " from the mod \"" + tMod.sId + "\" (" + tMod.sPath + ").");
    return ReadDiskFile(sPath);
}

// A file inside a mod, by its path from the mod's root, or "" when the mod hasn't it: its own files first, then the
// ones its converter made (docs/MODDING.md, "Converted files").
std::string ReadModFile(Mod& tMod, const std::string& sRelative)
{
    std::string sData = ReadOwnModFile(tMod, sRelative);
    if (sData.empty() && tMod.pConverted && FolderHasFile(*tMod.pConverted, sRelative))
        sData = ReadDiskFile(tMod.pConverted->sPath + sRelative);
    return sData;
}

std::string PatchPath(const char* szStage, const std::string& sTable)
{
    return std::string("patches\\") + szStage + "\\" + sTable + ".patch.txt";
}

struct FieldSet
{
    std::string sMod;
    std::string sValue;
};

void AppendFile(const std::string& sPath, const std::string& sText)
{
    HANDLE hFile = CreateFileA(sPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return;
    DWORD nWritten = 0;
    WriteFile(hFile, sText.data(), static_cast<DWORD>(sText.size()), &nWritten, nullptr);
    CloseHandle(hFile);
}

// D2R's number columns the engine keeps beside a table, by (table, column), for the game's code to read by record
// through IBLIS_ModColumnId and IBLIS_ModColumnInt (docs/D2R_GAPS.md, 2026-12-10). A table a mod gives no such column
// leaves the game's default; a blank cell is 0.
static const char* const kIntColumns[][2] = {
    { "monstats", "nopreventmonsterheal" },   // 0218: Prevent Monster Heal can't take the monster (1.14d: classes 704-709)
    { "monstats", "cannotherald" },           // 0218: never a Herald
    { "monstats", "cannotdesecrate" },        // 0218: keeps its level in a terrorized zone
    { "monstats", "shieldblockoverride" },    // 0218: 1 blocks without a shield, 2 never blocks
    { "difficultylevels", "monsterfireenchantexplosiondamagepercent" },   // 0219: the part of a Fire Enchanted explosion
    { "skills", "localdelay" },               // 0220: the skill's own cooldown, in frames
    { "skills", "defenseignored" },           // 0636: the percent of a unit's defense the skill's missiles pass over
    { "skills", "levdefenseignored" },        // 0636: and more for each level after the first
    { "skills", "localdelaylevel" },          // 0474: the frames that each level after the first takes off it
    { "monstats", "bombskill" },              // 0491: a pet with Totem's AI that goes to an enemy and bursts with this skill (its Id) of its owner's
    { "monstats", "fetchgold" },              // 0474: a pet with Totem's AI fetches gold for its owner from this far
    { "monstats", "healskill" },              // 0492: a pet with Totem's AI that heals its owner's party with this skill (its Id) of his
    { "monstats", "strikeskill" },            // 0492: a pet with Totem's AI that strikes the most wounded enemy with this skill (its Id) of its owner's
    { "skills", "imprint" },                  // 0479: the skill (its Id) that a player who copies this one from a monster gets
    { "monstats", "imprint" },                // 0479: the skill (its Id) to be copied from a monster whose spell is no skill of skills.txt
    { "charstats", "minimumcastingdelay" },   // 0220: the least a class's delay or cooldown lasts, in frames
    { "skills", "flamecone" },                // 0489: Inferno's stream as a cone this many degrees wide
    { "skills", "alwayshit" },                // 0220: no to-hit roll, block or dodge
    { "skills", "noblock" },                  // 0282: the skill's melee hits can't be blocked (to-hit and dodges stay)
    { "skills", "prgchargesconsumed" },       // 0220: the charges a finishing skill takes
    { "skills", "srvstopfunc" },              // 0222: what stops the skill when it goes mid-use (1: the Whirlwind end)
    { "charstats", "healthpotionpercent" },   // 0223: the percent of a healing potion the class gets
    { "charstats", "manapotionpercent" },     // 0223: the percent of a mana potion the class gets
    { "levels", "preventtownportal" },        // 0224: no Town Portal from the level
    { "skills", "continuecastunselected" },   // 0238: with no target, the skill in use goes on at the cursor
    { "skills", "clearselectedonhold" },      // 0238: a press lets the hover go while the skill is in use
    { "skills", "onetarget" },    // 0297: a string of shots (Strafe's do 12) keeps at one target
    { "skills", "manacut" },      // 0297: percent off its mana for each of ManaCutStat the caster has
    { "skills", "manacutmost" },  // 0602: all of ManaCut together, in percent
    { "skills", "keepsunseen" },     // 0601: used without ending a state of states.txt Unseen
    { "skills", "missilespread" },   // 0298: how far apart a line of missiles is laid, one where the skill is aimed
    { "skills", "keepcursorstateonkill" },    // 0236: a kill while the button is held keeps the button's state
    { "monstats2", "knockdist" },   // 0603: a blow that knocks back throws it so many sub-tiles, drawn with its get-hit animation
    { "monstats2", "riseswhole" },   // 0634: first seen in mode S1, it plays it from the first frame
    { "monstats2", "spawnuniquestate" },      // 0230: a state every monster of the class gets when it spawns (D2R's SpawnUniqueMod hidedead)
    { "monstats", "numunderlings" },          // 0242: a bound summoner's underlings, at most (monpet numunderlingcalc)
    { "monstats", "bindminlevel" },           // 0226: Bind Demon's least base level for the monster, any quality
    { "treasureclassex", "noalwaysspawn" },   // 0229: the class rolls its NoDrop even when a drop ignores NoDrop
    { "superuniques", "bindhp" },             // 0226: a superunique's own monpet.txt row: its bind life percent,
    { "superuniques", "boundmaxhp" },         // its bound life cap,
    { "superuniques", "boundmaxhpplayer" },   // what each player past the first adds to it,
    { "superuniques", "bindminlevel" },       // and Bind Demon's least base level for it
    { "superuniques", "bindhpdiv" },          // 0267: and what its missing life percent is divided by for the bind chance (monpet calc4)
    { "skills", "manawhole" },               // 0312: 1: the row's cost at a level in whole points, the fraction dropped (Diablo's Fire Bolt)
    { "skills", "manacharlevel" },           // 0312: whole points of mana each character level adds (Diablo's Healing: 2)
    { "skills", "leapover" },                // 0447: 1: a Leap-start skill aimed at a unit lands as far past it as he stood before it
    { "states", "dashstrikes" },             // 0625: how far off (sub-tiles) a player in the state is beside whom he strikes at once
    { "skills", "palmhit" },                 // 0621: 1: a charge ends in a blow of his bare hands, with his gloves' damage
    { "skills", "hitheals" },                // 0605: 1: each blow of a repeat-attack skill that lands heals calc6 percent of his life
    { "skills", "splashradius" },            // 0678: sub-tiles a melee skill adds to its splash, again for each next blow of a repeat attack
    { "missiles", "piercefade" },            // 0678: percent of its damage a missile loses with each enemy it goes through, down to a fifth
    { "skills", "lasthitlands" },            // 0450: 1: a repeat-attack skill's (Zeal's do 13) last blow always lands
    { "skills", "rushspeed" },               // 0452: above 0: a Whirlwind-function skill runs, at this percent of run speed
    { "belts", "iblisbelttype1" },            // 0249: D2R's belts' default columns: the item type (its code, packed)
    { "belts", "iblisbelttype2" },
    { "belts", "iblisbelttype3" },
    { "belts", "iblisbelttype4" },
    { "belts", "iblisbeltcode1" },            // 0249: or the item (its code, packed), which wins
    { "belts", "iblisbeltcode2" },
    { "belts", "iblisbeltcode3" },
    { "belts", "iblisbeltcode4" },
    { "itemstatcost", "savemin" },            // 0679: the least value a stat has on an item, for one under -(Save Add)
    { "misc", "spelldesccolor" },             // 0250: the colour of a misc item's use line (D2R: 4 gold, 8 orange)
    { "monstats", "hitmaxlifedrain" },        // 0311: whole points of maximum life a landed melee hit takes for good (Diablo's Black Death)
    { "missiles", "iblisfloor" },             // 0274: 1: the missile lies on the floor, drawn before the units with the corpses (D2Client Wall2.cpp)
};
static const int knIntColumns = (int)(sizeof(kIntColumns) / sizeof(kIntColumns[0]));

static std::vector<int>* IntColumnValues()
{
    static std::vector<int> aValues[sizeof(kIntColumns) / sizeof(kIntColumns[0])];
    return aValues;
}

static std::vector<bool>& IntColumnPresent()
{
    static std::vector<bool> aPresent(sizeof(kIntColumns) / sizeof(kIntColumns[0]), false);
    return aPresent;
}

static bool IsIntColumn(const std::string& sTable, const std::string& sColumn)
{
    const std::string sName = Lower(sColumn);
    for (int i = 0; i < knIntColumns; ++i)
        if (sTable == kIntColumns[i][0] && sName == kIntColumns[i][1])
            return true;
    return false;
}

// The id of table szTable's engine column szColumn (kIntColumns), -1 for one the engine doesn't keep.
extern "C" int IBLIS_ModColumnId(const char* szTable, const char* szColumn)
{
    for (int i = 0; i < knIntColumns; ++i)
        if (_stricmp(szTable, kIntColumns[i][0]) == 0 && _stricmp(szColumn, kIntColumns[i][1]) == 0)
            return i;
    return -1;
}

// Record nRecord's value in engine column nId: nDefault when no mod gives the table the column (or past its records),
// else the cell's number (0 when blank).
extern "C" int IBLIS_ModColumnInt(int nId, int nRecord, int nDefault)
{
    if (nId < 0 || nId >= knIntColumns || !IntColumnPresent()[(size_t)nId])
        return nDefault;
    const std::vector<int>& aValues = IntColumnValues()[nId];
    if (nRecord < 0 || (size_t)nRecord >= aValues.size())
        return nDefault;
    return aValues[(size_t)nRecord];
}

namespace
{
enum GameplayOptionId
{
    kOptQuickCast = 0,
    kOptAutoGold = 1,
    kOptShowItemsToggle = 2,
    kOptAutosave = 3,
    kOptOfflineContent = 4,
    kOptLevelInfo = 5,
    kOptLanguage = 6,   // 0 = Auto, 1 = English
    kOptPlayers = 7,    // 0 = off, else the /players setting each game starts with
    kOptMonsterCounter = 8,
    kOptHudInfo = 9,
    kOptDamageNumbers = 10,
    kOptCount = 11
};

struct GameplaySettings
{
    bool bLoaded = false;
    int aVal[kOptCount] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
};

GameplaySettings& GetGameplaySettings()
{
    static GameplaySettings sSettings;
    if (sSettings.bLoaded)
        return sSettings;
    sSettings.bLoaded = true;

    const std::string sPath = ExeFolder() + "IblisSettings.json";
    HANDLE hFile = CreateFileA(sPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return sSettings;
    std::string sText;
    char aBuf[4096];
    DWORD nRead = 0;
    while (sText.size() < 65536 && ReadFile(hFile, aBuf, sizeof(aBuf), &nRead, nullptr) && nRead)
        sText.append(aBuf, nRead);
    CloseHandle(hFile);

    Json tJson;
    JsonReader tReader(sText);
    if (!tReader.Read(tJson) || tJson.eType != Json::Object)
        return sSettings;

    static const char* const kBoolKeys[6] = {
        "quickCast", "autoGold", "showItemsToggle", "autosave", "offlineContent", "levelInfo"
    };
    for (int i = 0; i < 6; ++i)
    {
        if (const Json* p = tJson.Get(kBoolKeys[i]))
        {
            if (p->eType == Json::Bool)
                sSettings.aVal[i] = p->bValue ? 1 : 0;
        }
    }
    if (const Json* pLang = tJson.Get("language"))
    {
        if (pLang->eType == Json::String)
        {
            if (!_stricmp(pLang->sValue.c_str(), "english"))
                sSettings.aVal[kOptLanguage] = 1;
            else
                sSettings.aVal[kOptLanguage] = 0;
        }
    }
    if (const Json* pPlayers = tJson.Get("players"))
    {
        if (pPlayers->eType == Json::Number && pPlayers->fValue >= 0 && pPlayers->fValue <= 8)
            sSettings.aVal[kOptPlayers] = (int)pPlayers->fValue;
    }
    if (const Json* pMonCounter = tJson.Get("monsterCounter"))
    {
        if (pMonCounter->eType == Json::Bool)
            sSettings.aVal[kOptMonsterCounter] = pMonCounter->bValue ? 1 : 0;
    }
    if (const Json* pHudInfo = tJson.Get("hudInfo"))
    {
        if (pHudInfo->eType == Json::Bool)
            sSettings.aVal[kOptHudInfo] = pHudInfo->bValue ? 1 : 0;
    }
    if (const Json* pDamageNumbers = tJson.Get("damageNumbers"))
    {
        if (pDamageNumbers->eType == Json::Bool)
            sSettings.aVal[kOptDamageNumbers] = pDamageNumbers->bValue ? 1 : 0;
    }
    return sSettings;
}

void SaveGameplaySettings()
{
    const GameplaySettings& tS = GetGameplaySettings();
    static const char* const kBoolKeys[6] = {
        "quickCast", "autoGold", "showItemsToggle", "autosave", "offlineContent", "levelInfo"
    };
    static const char* const kLangNames[2] = { "auto", "english" };

    std::string sOut = "{\n";
    for (int i = 0; i < 6; ++i)
    {
        const int v = IBLIS_GameplayOptionValue(i);
        sOut += "  \"";
        sOut += kBoolKeys[i];
        sOut += "\": ";
        sOut += (v ? "true" : "false");
        sOut += ",\n";
    }
    const int nLang = IBLIS_GameplayOptionValue(kOptLanguage);
    sOut += "  \"language\": \"";
    sOut += kLangNames[(nLang >= 0 && nLang < 2) ? nLang : 0];
    sOut += "\",\n  \"players\": " + std::to_string(IBLIS_GameplayOptionValue(kOptPlayers));
    sOut += ",\n  \"monsterCounter\": ";
    sOut += (IBLIS_GameplayOptionValue(kOptMonsterCounter) ? "true" : "false");
    sOut += ",\n  \"hudInfo\": ";
    sOut += (IBLIS_GameplayOptionValue(kOptHudInfo) ? "true" : "false");
    sOut += ",\n  \"damageNumbers\": ";
    sOut += (IBLIS_GameplayOptionValue(kOptDamageNumbers) ? "true" : "false");
    sOut += "\n}\n";

    const std::string sPath = ExeFolder() + "IblisSettings.json";
    HANDLE hFile = CreateFileA(sPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (hFile != INVALID_HANDLE_VALUE)
    {
        DWORD nWritten = 0;
        WriteFile(hFile, sOut.data(), (DWORD)sOut.size(), &nWritten, nullptr);
        CloseHandle(hFile);
    }
}

bool ModDefaultForOption(int nOption)
{
    for (const auto& pMod : State().aMods)
    {
        switch (nOption)
        {
        case kOptQuickCast: if (pMod->bQuickCast) return true; break;
        case kOptAutoGold: if (pMod->bAutoGold) return true; break;
        case kOptShowItemsToggle: if (pMod->bShowItemsToggle) return true; break;
        case kOptAutosave: if (pMod->bAutosave) return true; break;
        case kOptOfflineContent: if (pMod->bOfflineContent) return true; break;
        case kOptLevelInfo: if (pMod->bShowLevelInfo) return true; break;
        case kOptMonsterCounter: if (pMod->bMonsterCounter) return true; break;
        case kOptHudInfo: if (pMod->bHudInfo) return true; break;
        case kOptDamageNumbers: if (pMod->bDamageNumbers) return true; break;
        default: break;
        }
    }
    return false;
}
}

extern "C" int IBLIS_GameplayOptionValue(int nOption)
{
    if (nOption < 0 || nOption >= kOptCount)
        return 0;
    const GameplaySettings& tS = GetGameplaySettings();
    if (nOption == kOptLanguage)
    {
        if (tS.aVal[kOptLanguage] >= 0)
            return tS.aVal[kOptLanguage];
        if (HasFlag("english"))
            return 1;
        return 0;
    }
    if (tS.aVal[nOption] >= 0)
        return tS.aVal[nOption];
    if (nOption == kOptPlayers)
        return std::min(std::max(SwitchValue("players", 0), 0), 8);
    if (nOption == kOptMonsterCounter)
    {
        if (HasFlag("monstercounter"))
            return 1;
        return ModDefaultForOption(kOptMonsterCounter) ? 1 : 0;
    }
    if (nOption == kOptHudInfo)
        return HasFlag("hudinfo") || ModDefaultForOption(kOptHudInfo);
    if (nOption == kOptDamageNumbers)
        return HasFlag("damagenumbers") || ModDefaultForOption(kOptDamageNumbers);
    static const char* const kFlags[6] = {
        "quickcast", "autogold", "showitemstoggle", "autosave", "offlinecontent", "levelinfo"
    };
    if (HasFlag(kFlags[nOption]))
        return 1;
    return ModDefaultForOption(nOption) ? 1 : 0;
}

extern "C" void IBLIS_SetGameplayOptionValue(int nOption, int nValue)
{
    if (nOption < 0 || nOption >= kOptCount)
        return;
    GameplaySettings& tS = GetGameplaySettings();
    if (nOption == kOptLanguage)
        tS.aVal[nOption] = (nValue >= 0 && nValue <= 1) ? nValue : 0;
    else if (nOption == kOptPlayers)
        tS.aVal[nOption] = (nValue >= 0 && nValue <= 8) ? nValue : 0;
    else
        tS.aVal[nOption] = nValue ? 1 : 0;
    SaveGameplaySettings();
}

extern "C" int IBLIS_QuickCastEnabled()
{
    return IBLIS_GameplayOptionValue(kOptQuickCast);
}

extern "C" int IBLIS_AutoGoldEnabled()
{
    return IBLIS_GameplayOptionValue(kOptAutoGold);
}

extern "C" int IBLIS_AutosaveEnabled()
{
    return IBLIS_GameplayOptionValue(kOptAutosave);
}

extern "C" int IBLIS_OfflineContentEnabled()
{
    return IBLIS_GameplayOptionValue(kOptOfflineContent);
}

extern "C" int IBLIS_ForceEnglish()
{
    return IBLIS_GameplayOptionValue(kOptLanguage) == 1;
}

// -showitemstoggle: D2R's "Item Name Display: Toggle", the Show Items key turning the ground labels on and off
// (D2Client CMDTBL_HotkeyUiVarOff, engine/patches/0221).
extern "C" int IBLIS_ShowItemsToggle()
{
    return IBLIS_GameplayOptionValue(kOptShowItemsToggle);
}

// -remembertoggles, or a mod's "rememberToggles": the automap and the Show Items toggle start a game as the player last
// left them (D2Client UI/ui.cpp IBLIS_SaveToggle, engine/patches/0677).
extern "C" int IBLIS_RememberToggles()
{
    if (HasFlag("remembertoggles"))
        return 1;
    for (const auto& pMod : State().aMods)
        if (pMod->bRememberToggles)
            return 1;
    return 0;
}

extern "C" int IBLIS_MonsterCounterEnabled()
{
    return IBLIS_GameplayOptionValue(kOptMonsterCounter);
}

extern "C" int IBLIS_HudInfoEnabled()
{
    return IBLIS_GameplayOptionValue(kOptHudInfo);
}

extern "C" int IBLIS_DamageNumbersEnabled()
{
    return IBLIS_GameplayOptionValue(kOptDamageNumbers);
}

// D2R's text columns the engine keeps beside a table, by record, as kIntColumns (engine/patches/0225): monpet.txt's
// Consume bonuses, which resurrected_tables.py writes as monstats.txt columns by the monster they belong to.
static const char* const kStrColumns[][2] = {
    { "skills", "manacutstat" },    // 0297
    { "hireling", "wtype1" },       // 0537: what a mercenary a mod adds may carry in his hands, two of 1.14d's own columns it never reads
    { "hireling", "wtype2" },       // 0537
    { "monumod", "crown" },         // 0484: what a player who wears a champion's or unique's modifier has of it, "stat:base:more,..."
    { "monumod", "crownname" },     // 0484: the modifier's name over his head
    { "monumod", "crownelem" },     // 0485: the element it gives his weapon: fire, ltng, cold or all
    { "skills", "passiveitype1" },  // 0605
    { "skills", "passiveitype2" },  // 0605
    { "skills", "passiveitype3" },  // 0605
    { "skills", "passiveitype4" },  // 0605
    { "skills", "passiveitype5" },  // 0605
    { "skills", "passiveitype6" },  // 0605
    { "skills", "throughstat" },    // 0604
    { "skills", "petraises" },      // 0635
    { "skills", "surestat" },       // 0299
    { "states", "arrowmissile" },   // 0600
    { "states", "unseen" },         // 0601
    { "states", "statue" },         // 0610
    { "states", "shieldaway" },     // 0613
    { "states", "lightramp" },      // 0619
    { "states", "deathmissile" },   // 0622
    { "states", "dashmissile" },    // 0625
    { "monstats", "consumestat1" }, { "monstats", "consumepar1" }, { "monstats", "consumecalc1" },
    { "monstats", "consumestat2" }, { "monstats", "consumepar2" }, { "monstats", "consumecalc2" },
    { "monstats", "consumestat3" }, { "monstats", "consumepar3" }, { "monstats", "consumecalc3" },
    { "monstats", "consumestat4" }, { "monstats", "consumepar4" }, { "monstats", "consumecalc4" },
    { "monstats", "consumestat5" }, { "monstats", "consumepar5" }, { "monstats", "consumecalc5" },
    { "superuniques", "consumestat1" }, { "superuniques", "consumepar1" }, { "superuniques", "consumecalc1" },   // 0226
    { "superuniques", "consumestat2" }, { "superuniques", "consumepar2" }, { "superuniques", "consumecalc2" },
    { "superuniques", "consumestat3" }, { "superuniques", "consumepar3" }, { "superuniques", "consumecalc3" },
    { "superuniques", "consumestat4" }, { "superuniques", "consumepar4" }, { "superuniques", "consumecalc4" },
    { "superuniques", "consumestat5" }, { "superuniques", "consumepar5" }, { "superuniques", "consumecalc5" },
    { "superuniques", "iblisarea" }, { "monstats", "iblisarea" },   // 0661: the levels.txt Name of the level a boss lives in
    { "uniqueitems", "dropconditioncalc" },   // 0227: D2R's condition on a unique's random roll (the Sunder charms: Hell)
    { "charstats", "twohandedoffhandrestrictitemtype" },   // 0252: what a class may hold beside a two-handed melee weapon
    { "missiles", "ondiedsound" },   // 0254: D2R's sound when a missile ends
    { "overlay", "startsound" },   // 0254: D2R's sound when an overlay starts
    { "overlay", "iblispair" },   // 0271: the overlay that starts with this one as a cast (another blend, D2Client Gfx.cpp)
    { "overlay", "iblisvariants" },   // 0272: a cast overlay's rows by the unit's hex and weapon class (D2Client Gfx.cpp)
    { "missiles", "iblisunder" },   // 0273: an overlay drawn under the missile (another blend, D2Client Gfx.cpp)
    { "missiles", "iblisbeam" },   // 0273: an overlay drawn along the line from the missile back to its owner
    { "missiles", "iblisvariants" },   // 0275: a missile's CelFile by its owner's hex and weapon (D2Client GfxUtil.cpp)
};
static const int knStrColumns = (int)(sizeof(kStrColumns) / sizeof(kStrColumns[0]));

static std::vector<std::string>* StrColumnValues()
{
    static std::vector<std::string> aValues[sizeof(kStrColumns) / sizeof(kStrColumns[0])];
    return aValues;
}

static bool IsStrColumn(const std::string& sTable, const std::string& sColumn)
{
    const std::string sName = Lower(sColumn);
    for (int i = 0; i < knStrColumns; ++i)
        if (sTable == kStrColumns[i][0] && sName == kStrColumns[i][1])
            return true;
    return false;
}

static const std::string& StrColumn(int nId, int nRecord)
{
    static const std::string sEmpty;
    if (nId < 0 || nId >= knStrColumns || nRecord < 0 || (size_t)nRecord >= StrColumnValues()[nId].size())
        return sEmpty;
    return StrColumnValues()[nId][(size_t)nRecord];
}

// The id of table szTable's text column szColumn (kStrColumns), -1 for one the engine doesn't keep, and record nRecord's
// text in it ("" when blank or absent) (0227).
extern "C" int IBLIS_ModTextColumnId(const char* szTable, const char* szColumn)
{
    for (int i = 0; i < knStrColumns; ++i)
        if (_stricmp(szTable, kStrColumns[i][0]) == 0 && _stricmp(szColumn, kStrColumns[i][1]) == 0)
            return i;
    return -1;
}

extern "C" const char* IBLIS_ModColumnText(int nId, int nRecord)
{
    return StrColumn(nId, nRecord).c_str();
}

// itemstatcost.txt's names by record (the merged table), for a column that names a stat
static std::vector<std::string>& StatNames()
{
    static std::vector<std::string> aNames;
    return aNames;
}

static std::vector<std::string>& SkillNames();

// D2R's skill calc as monpet.txt's Consume bonuses write it: numbers, + - * /, comparisons, && ||, !, ?:, ( ),
// min(a,b), max(a,b), diff (the game's difficulty, 1 Normal to 3 Hell) and sksrc('Skill'.lvl) or .blvl (the
// caster's level in that skill, with or without its bonuses), as D2R's calc functions read them.
struct ConsumeCalc
{
    const char* p;
    int nDiff;
    int (*pfnSkill)(void* pCtx, int nSkill, int bBase);
    void* pCtx;
    bool bBad = false;

    void Space() { while (*p == ' ' || *p == '\t' || *p == '"') ++p; }
    bool Eat(const char* sz)
    {
        Space();
        const size_t n = std::strlen(sz);
        if (std::strncmp(p, sz, n) != 0)
            return false;
        p += n;
        return true;
    }
    int Primary()
    {
        Space();
        if (Eat("("))
        {
            const int n = Ternary();
            if (!Eat(")")) bBad = true;
            return n;
        }
        if (Eat("-")) return -Primary();
        if (Eat("!")) return !Primary();
        if (*p >= '0' && *p <= '9')
        {
            int n = 0;
            while (*p >= '0' && *p <= '9') n = n * 10 + (*p++ - '0');
            return n;
        }
        if (Eat("min(") || Eat("max("))
        {
            const bool bMin = p[-4] == 'm' && p[-3] == 'i';
            const int a = Ternary();
            if (!Eat(",")) bBad = true;
            const int b = Ternary();
            if (!Eat(")")) bBad = true;
            return bMin ? (a < b ? a : b) : (a > b ? a : b);
        }
        if (Eat("diff")) return nDiff;
        if (Eat("sksrc"))
        {
            if (!Eat("(") || !Eat("'")) { bBad = true; return 0; }
            const char* pName = p;
            while (*p && *p != '\'') ++p;
            const std::string sName = Lower(std::string(pName, (size_t)(p - pName)));
            if (*p) ++p;
            if (!Eat(".")) { bBad = true; return 0; }
            const bool bBase = Eat("blvl");
            if (!bBase && !Eat("lvl")) { bBad = true; return 0; }
            if (!Eat(")")) bBad = true;
            const auto& aNames = SkillNames();
            for (size_t i = 0; i < aNames.size(); ++i)
                if (aNames[i] == sName)
                    return pfnSkill ? pfnSkill(pCtx, (int)i, bBase ? 1 : 0) : 0;
            return 0;
        }
        bBad = true;
        return 0;
    }
    int Product()
    {
        int n = Primary();
        for (;;)
        {
            if (Eat("*")) n *= Primary();
            else if (Eat("/")) { const int d = Primary(); n = d ? n / d : 0; }
            else return n;
        }
    }
    int Sum()
    {
        int n = Product();
        for (;;)
        {
            Space();
            if (*p == '+') { ++p; n += Product(); }
            else if (*p == '-') { ++p; n -= Product(); }
            else return n;
        }
    }
    int Compare()
    {
        int n = Sum();
        for (;;)
        {
            if (Eat("==")) n = n == Sum();
            else if (Eat("!=")) n = n != Sum();
            else if (Eat("<=")) n = n <= Sum();
            else if (Eat(">=")) n = n >= Sum();
            else if (Eat("<")) n = n < Sum();
            else if (Eat(">")) n = n > Sum();
            else return n;
        }
    }
    int Logic()
    {
        int n = Compare();
        for (;;)
        {
            if (Eat("&&")) { const int b = Compare(); n = n && b; }
            else if (Eat("||")) { const int b = Compare(); n = n || b; }
            else return n;
        }
    }
    int Ternary()
    {
        const int n = Logic();
        if (!Eat("?"))
            return n;
        const int a = Ternary();
        if (!Eat(":")) bBad = true;
        const int b = Ternary();
        return n ? a : b;
    }
};

// Consume bonus nIndex (0-4) of monstats record nMonster (monpet.txt's consumestat, consumepar, consumecalc, D2R's
// 0x140521970), or of superunique nSuperUnique's own row when it has bonuses (0226; -1 for none): 1 and the stat, its
// layer and value, or 0 where the row has none or names what the game lacks.
extern "C" int IBLIS_ModConsumeBonus(int nMonster, int nSuperUnique, int nIndex, int nDiff,
    int (*pfnSkill)(void* pCtx, int nSkill, int bBase), void* pCtx, int* pnStat, int* pnLayer, int* pnValue)
{
    if (nIndex < 0 || nIndex > 4)
        return 0;
    int nBase = 0;
    if (nSuperUnique >= 0)
        for (int i = 0; i < 15; i += 3)
            if (!StrColumn(15 + i, nSuperUnique).empty())
            {
                nBase = 15;
                nMonster = nSuperUnique;
            }
    const std::string sStat = Lower(StrColumn(nBase + nIndex * 3, nMonster));
    if (sStat.empty())
        return 0;
    int nStat = -1;
    const auto& aStats = StatNames();
    for (size_t i = 0; i < aStats.size(); ++i)
        if (aStats[i] == sStat)
            nStat = (int)i;
    if (nStat < 0)
        return 0;
    int nLayer = 0;
    const std::string sPar = Lower(StrColumn(nBase + nIndex * 3 + 1, nMonster));
    if (!sPar.empty())
    {
        nLayer = -1;
        const auto& aSkills = SkillNames();
        for (size_t i = 0; i < aSkills.size() && nLayer < 0; ++i)
            if (aSkills[i] == sPar)
                nLayer = (int)i;
        if (nLayer < 0)
            nLayer = std::atoi(sPar.c_str());
    }
    ConsumeCalc tCalc = { StrColumn(nBase + nIndex * 3 + 2, nMonster).c_str(), nDiff, pfnSkill, pCtx };
    const int nValue = tCalc.Ternary();
    if (tCalc.bBad)
        return 0;
    *pnStat = nStat;
    *pnLayer = nLayer;
    *pnValue = nValue;
    return 1;
}

// D2R's per-skill cooldowns (skills.txt localdelay, engine/patches/0220): when each unit's skill is usable again, by
// unit type and id, on a steady clock, so the game's server and the client of the same process see the same entry
// (D2R keeps it as stat skill_cooldown on state cooldown, which its client learns some other way). A frame is 40 ms.
static std::map<std::tuple<int, int, int>, std::chrono::steady_clock::time_point>& SkillCooldowns()
{
    static std::map<std::tuple<int, int, int>, std::chrono::steady_clock::time_point> aCooldowns;
    return aCooldowns;
}

static std::mutex& SkillCooldownLock()
{
    static std::mutex tLock;
    return tLock;
}

extern "C" void IBLIS_SkillCooldownStart(int nUnitType, int nUnitId, int nSkill, int nFrames)
{
    if (nFrames <= 0)
        return;
    const auto tNow = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> tGuard(SkillCooldownLock());
    auto& aCooldowns = SkillCooldowns();
    for (auto it = aCooldowns.begin(); it != aCooldowns.end();)
        it = it->second <= tNow ? aCooldowns.erase(it) : std::next(it);
    aCooldowns[std::make_tuple(nUnitType, nUnitId, nSkill)] = tNow + std::chrono::milliseconds(40LL * nFrames);
}

// The frames left of unit's cooldown on nSkill, 0 when it is usable.
extern "C" int IBLIS_SkillCooldownLeft(int nUnitType, int nUnitId, int nSkill)
{
    std::lock_guard<std::mutex> tGuard(SkillCooldownLock());
    const auto& aCooldowns = SkillCooldowns();
    if (aCooldowns.empty())
        return 0;
    const auto it = aCooldowns.find(std::make_tuple(nUnitType, nUnitId, nSkill));
    if (it == aCooldowns.end())
        return 0;
    const long long nMs = std::chrono::duration_cast<std::chrono::milliseconds>(it->second - std::chrono::steady_clock::now()).count();
    return nMs > 0 ? (int)((nMs + 39) / 40) : 0;
}

// One patch over the table so far. Field writes are recorded in aSet (row key | column -> mod and value) and a
// different value over another mod's goes into sConflicts.
// Columns a mod's patch may give a table that 1.14d's lacks, which the engine keeps beside it rather than in the
// game's record: D2R's skills.txt Param9-Param20 (read by D2R's skillcalc rows, engine/patches/0022). They aren't
// passed to the game's parser.
static bool IsEngineColumn(const std::string& sTable, const std::string& sColumn)
{
    if (IsIntColumn(sTable, sColumn) || IsStrColumn(sTable, sColumn))
        return true;
    if (sTable == "missiles")
        return Lower(sColumn) == "radius";   // D2R's missiles.txt Radius, a formula (IBLIS_ModMissileRadius)
    if (sTable == "monstats")   // D2R's monpet.txt bindhp (IBLIS_ModMonsterBindHp) and bound life cap (IBLIS_ModMonsterBoundMaxHp), the Terror Zone treasure (IBLIS_ModTerrorTreasure)
        return Lower(sColumn) == "bindhp" || Lower(sColumn) == "boundmaxhp" || Lower(sColumn) == "boundmaxhpplayer"
            || Lower(sColumn).compare(0, 23, "treasureclassdesecrated") == 0 || Lower(sColumn).compare(0, 19, "treasureclassherald") == 0;
    if (sTable == "itemstatcost")   // D2R's advdisplay: the stats its Advanced Stats page lists (IBLIS_ModStatAdvDisplay, engine/patches/0212)
        return Lower(sColumn) == "advdisplay";
    if (sTable == "hireling")   // D2R's hireling.txt HiringMaxLevelDifference and equivalentcharclass (IBLIS_ModHireling*, engine/patches/0205)
        return Lower(sColumn) == "hiringmaxleveldifference" || Lower(sColumn) == "equivalentcharclass";
    if (sTable == "superuniques")   // D2R's "TC Desecrated", "TC(N) Desecrated", "TC(H) Desecrated" (IBLIS_ModTerrorTreasure)
        return Lower(sColumn).find("desecrated") != std::string::npos;
    if (sTable == "treasureclassex")   // D2R's ConditionCalc, a formula (IBLIS_ModTcCondition)
        return Lower(sColumn) == "conditioncalc";
    if (sTable == "uniqueitems" && Lower(sColumn) == "spawnable")   // D2R's spawnable (IBLIS_ModUniqueSpawnable)
        return true;
    if (sTable == "uniqueitems" || sTable == "weapons" || sTable == "armor" || sTable == "misc")   // D2R's diablocloneweight (IBLIS_ModCloneWeight)
        return Lower(sColumn) == "diablocloneweight";
    if (sTable == "states")   // D2R's states.txt sunderfull and sunder-res-reduce (IBLIS_ModStateSunderFlags), the engine's showitems
        return Lower(sColumn) == "sunderfull" || Lower(sColumn) == "sunder-res-reduce" || Lower(sColumn) == "showitems"
            || Lower(sColumn) == "arrowmissile" || Lower(sColumn) == "unseen" || Lower(sColumn) == "statue"
            || Lower(sColumn) == "shieldaway" || Lower(sColumn) == "lightramp" || Lower(sColumn) == "deathmissile"
            || Lower(sColumn) == "dashstrikes" || Lower(sColumn) == "dashmissile";   // 0600, 0601, 0610, 0613, 0619, 0622, 0625
    if (sTable != "skills")
        return false;
    const std::string sName = Lower(sColumn);
    if (sName == "itemuserestrict")
        return true;
    if (sName == "requiresweapon" || sName == "requirespettype" || sName == "passivereqweaponcount" || sName == "periodicclearaura")
        return true;   // D2R's skill requirements (IBLIS_SkillRequiresWeapon, IBLIS_SkillRequiresPetType)   // D2R's ItemUseRestrict: an item's cast of the skill keeps its shape restriction (IBLIS_SkillItemUseRestrict)
    for (int nCalc = 5; nCalc <= 10; ++nCalc)
        if (sName == "calc" + std::to_string(nCalc))
            return true;   // D2R's calc5-calc10, formulas (IBLIS_ModSkillExtraCalc)
    if (sName == "auraevent4" || sName == "auraeventfunc4")
        return true;   // D2R's fourth aura event (IBLIS_ModSkillAuraEvent4, engine/patches/0160)
    for (int nPassive = 6; nPassive <= 14; ++nPassive)
        if (sName == "passivestat" + std::to_string(nPassive) || sName == "passivecalc" + std::to_string(nPassive))
            return true;   // D2R's passivestat6-14 and passivecalc6-14 (IBLIS_ModSkillExtraPassive, engine/patches/0159)
    if (sName.size() < 6 || sName.compare(0, 5, "param") != 0)
        return false;
    const int nParam = std::atoi(sName.c_str() + 5);
    return nParam >= 9 && nParam <= 20 && sName == "param" + std::to_string(nParam);
}

// missiles.txt's Radius by missile row, from the merged table: D2R's formula, compiled as a missile formula by the
// game's table loader (D2Common/DATATBLS/MissileTbls.cpp, IBLIS_MissileRadiusCalc; engine/patches/0044).
static std::vector<std::string>& MissileRadius()
{
    static std::vector<std::string> aRadius;
    return aRadius;
}

extern "C" const char* IBLIS_ModMissileRadius(int nRow)
{
    const auto& aRadius = MissileRadius();
    if (nRow < 0 || static_cast<size_t>(nRow) >= aRadius.size() || aRadius[static_cast<size_t>(nRow)].empty())
        return nullptr;
    return aRadius[static_cast<size_t>(nRow)].c_str();
}

// monstats.txt's bindhp by monster (record number, "Expansion" lines not counted), from the merged table: the life
// percent below which Bind Demon can take the monster, from D2R's monpet.txt (tools/resurrected_tables.py); -1 for a
// monster it can't (every one when no mod gives the column). engine/patches/0049.
static std::vector<int>& MonsterBindHp()
{
    static std::vector<int> aBindHp;
    return aBindHp;
}

extern "C" int IBLIS_ModMonsterBindHp(int nMonster)
{
    const auto& aBindHp = MonsterBindHp();
    if (nMonster < 0 || static_cast<size_t>(nMonster) >= aBindHp.size())
        return -1;
    return aBindHp[static_cast<size_t>(nMonster)];
}

// hireling.txt's HiringMaxLevelDifference and equivalentcharclass by record, from D2R's columns (engine/patches/0205):
// how far under the player's level a hireling on offer may be (1.14d: 5), and the player class whose class items the
// hireling may use and whose class skill bonuses it takes (D2R 0x1403473D0); -1 where the column gives none.
static std::vector<std::pair<int, int>>& HirelingExtra()
{
    static std::vector<std::pair<int, int>> aExtra;
    return aExtra;
}

// itemstatcost.txt's advdisplay by stat (row), from D2R's column (engine/patches/0212): 2 for a stat D2R's Advanced
// Stats page lists, else 0.
static std::vector<int>& StatAdvDisplay()
{
    static std::vector<int> aDisplay;
    return aDisplay;
}

extern "C" int IBLIS_ModStatAdvDisplay(int nStat)
{
    const auto& a = StatAdvDisplay();
    return nStat >= 0 && static_cast<size_t>(nStat) < a.size() ? a[static_cast<size_t>(nStat)] : 0;
}

extern "C" int IBLIS_ModHirelingMaxLevelDifference(int nRecord)
{
    const auto& a = HirelingExtra();
    return nRecord >= 0 && static_cast<size_t>(nRecord) < a.size() ? a[static_cast<size_t>(nRecord)].first : -1;
}

extern "C" int IBLIS_ModHirelingEquivalentClass(int nRecord)
{
    const auto& a = HirelingExtra();
    return nRecord >= 0 && static_cast<size_t>(nRecord) < a.size() ? a[static_cast<size_t>(nRecord)].second : -1;
}

// monstats.txt's boundmaxhp and boundmaxhpplayer by monster (record number, "Expansion" lines not counted): the life a
// demon Bind Demon takes is capped at, and what each player past the first adds, from D2R's monpet.txt BoundCalc1
// (tools/resurrected_tables.py); 0 for no cap. engine/patches/0074.
static std::vector<std::pair<int, int>>& MonsterBoundMaxHp()
{
    static std::vector<std::pair<int, int>> aBound;
    return aBound;
}

extern "C" int IBLIS_ModMonsterBoundMaxHp(int nMonster, int* pPerPlayer)
{
    const auto& aBound = MonsterBoundMaxHp();
    if (pPerPlayer)
        *pPerPlayer = 0;
    if (nMonster < 0 || static_cast<size_t>(nMonster) >= aBound.size())
        return 0;
    if (pPerPlayer)
        *pPerPlayer = aBound[static_cast<size_t>(nMonster)].second;
    return aBound[static_cast<size_t>(nMonster)].first;
}

// The Terror Zone treasure classes by name (engine/patches/0057): monstats.txt's TreasureClassDesecrated,
// ...Champ, ...Unique and TreasureClassHerald for each difficulty (index difficulty * 4 + kind: 0 normal, 1 champion,
// 2 unique, 3 a Herald, engine/patches/0147) by monster record, and superuniques.txt's "TC Desecrated" (index
// difficulty) by superunique record. Empty when no mod gives them.
static std::vector<std::array<std::string, 12>>& MonsterTerrorTreasure()
{
    static std::vector<std::array<std::string, 12>> aTreasure;
    return aTreasure;
}

static std::vector<std::array<std::string, 3>>& SuperUniqueTerrorTreasure()
{
    static std::vector<std::array<std::string, 3>> aTreasure;
    return aTreasure;
}

static const char* TerrorHeraldTreasure(int nDifficulty);   // below

// The treasure class a monster (bSuperUnique: a superunique record, nKind unused) drops in the terrorized zone, or null.
extern "C" const char* IBLIS_ModTerrorTreasure(int bSuperUnique, int nRecord, int nDifficulty, int nKind)
{
    if (nRecord < 0 || nDifficulty < 0 || nDifficulty > 2 || nKind < 0 || nKind > 3 || (bSuperUnique && nKind == 3))
        return nullptr;
    const std::string* pName = nullptr;
    if (bSuperUnique)
    {
        const auto& a = SuperUniqueTerrorTreasure();
        if ((size_t)nRecord < a.size())
            pName = &a[(size_t)nRecord][(size_t)nDifficulty];
    }
    else
    {
        const auto& a = MonsterTerrorTreasure();
        if ((size_t)nRecord < a.size())
            pName = &a[(size_t)nRecord][(size_t)(nDifficulty * 4 + nKind)];
    }
    return pName && !pName->empty() ? pName->c_str() : nKind == 3 ? TerrorHeraldTreasure(nDifficulty) : nullptr;
}

// treasureclassex.txt's ConditionCalc by row, from the merged table: D2R's condition on a treasure class, which the
// game evaluates when the class is reached (D2Game/ITEMS/Items.cpp, ITEMS_IblisTcConditionHolds; engine/patches/0106).
static std::vector<std::string>& TcConditions()
{
    static std::vector<std::string> aConditions;
    return aConditions;
}

extern "C" const char* IBLIS_ModTcCondition(int nRow)
{
    const auto& aConditions = TcConditions();
    if (nRow < 0 || static_cast<size_t>(nRow) >= aConditions.size() || aConditions[static_cast<size_t>(nRow)].empty())
        return nullptr;
    return aConditions[static_cast<size_t>(nRow)].c_str();
}

// D2R's diablocloneweight by row of uniqueitems.txt, weapons.txt, armor.txt and misc.txt, from the merged tables: how
// much selling such an item to a vendor brings Diablo's clone (D2Game/UNIT/SUNITNPC.CPP; engine/patches/0107). D2R's
// tables give it to The Stone of Jordan alone; 0 for every row when no mod gives the column.
static std::map<std::string, std::vector<int>>& CloneWeights()
{
    static std::map<std::string, std::vector<int>> aWeights;
    return aWeights;
}

static int CloneWeightAt(const char* szTable, int nRow)
{
    const auto& aWeights = CloneWeights();
    const auto it = aWeights.find(szTable);
    if (it == aWeights.end() || nRow < 0 || static_cast<size_t>(nRow) >= it->second.size())
        return 0;
    return it->second[static_cast<size_t>(nRow)];
}

// An item's weight: its base item's (items.txt is weapons.txt, armor.txt and misc.txt one after another, by the
// rows each has), else its unique's (uniqueitems.txt's row, -1 for none).
extern "C" int IBLIS_ModCloneWeight(int nItemClass, int nUnique)
{
    const auto& aWeights = CloneWeights();
    int nRow = nItemClass;
    for (const char* szTable : { "weapons", "armor", "misc" })
    {
        const auto it = aWeights.find(szTable);
        const int nRows = it == aWeights.end() ? -1 : static_cast<int>(it->second.size());
        if (nRows < 0)
            break;   // without the column in all three the classes can't be told apart
        if (nRow < nRows)
        {
            if (const int nWeight = CloneWeightAt(szTable, nRow))
                return nWeight;
            break;
        }
        nRow -= nRows;
    }
    return CloneWeightAt("uniqueitems", nUnique);
}

// uniqueitems.txt's spawnable by record, from the merged table (engine/patches/0147): D2R's column, whether a unique
// can be rolled at random. A unique without it (D2R's Sunder charms of ladder season 2, the Colossal Jewels, the
// crafted Sunder charms) still comes from a treasure class or a cube recipe that names it, as in D2R. A blank cell
// (1.14d's rows) is spawnable, and every unique is when no mod gives the column (1.14d's enabled governs both); the
// mod writes D2R's blank as 0 (tools/resurrected_tables.py).
static std::vector<unsigned char>& UniqueSpawnable()
{
    static std::vector<unsigned char> aSpawnable;
    return aSpawnable;
}

extern "C" int IBLIS_ModUniqueSpawnable(int nUnique)
{
    const auto& a = UniqueSpawnable();
    return nUnique < 0 || static_cast<size_t>(nUnique) >= a.size() || a[static_cast<size_t>(nUnique)];
}

// states.txt's sunderfull (1) and sunder-res-reduce (2) by state, from the merged table: how D2R's Sunder charms treat
// a state's resistance reduction or pierce (D2Game/UNIT/SUnitDmg.cpp, SUNITDMG_ApplySunder; engine/patches/0052). 0
// for every state when no mod gives the columns.
static std::vector<int>& StateSunderFlags()
{
    static std::vector<int> aFlags;
    return aFlags;
}

extern "C" int IBLIS_ModStateSunderFlags(int nState)
{
    const auto& aFlags = StateSunderFlags();
    if (nState < 0 || static_cast<size_t>(nState) >= aFlags.size())
        return 0;
    return aFlags[static_cast<size_t>(nState)] & 3;
}

// The states a mod's states.txt flags showitems (the engine's own column, bit 4 of the same flags): while the player
// has one, the items on the ground around him show on the automap (D2Client/UI/automap.cpp; engine/patches/0060),
// as Hellfire's Search shows them. Up to nMax of them; none without such a mod.
extern "C" int IBLIS_ModStatesShowingItems(int* anStates, int nMax)
{
    const auto& aFlags = StateSunderFlags();
    int nCount = 0;
    for (size_t nState = 0; nState < aFlags.size() && nCount < nMax; ++nState)
        if (aFlags[nState] & 4)
            anStates[nCount++] = static_cast<int>(nState);
    return nCount;
}

// Terror Zones (D2R's "desecrated zones"), with -terrorzones: D2R's own data, data\hd\global\excel\desecratedzones.json
// at its D2R path in a mod (the last mod in load order that has it), read the way D2R's loader 0x140356F30 reads it:
// the zones (each a list of levels.txt rows) and, per difficulty, bound_incl_min, bound_incl_max, boost_level and
// boost_experience_percent (the game version's: "rotw", D2R's Reign of the Warlock mode, when a mod's "d2rMode" asks for
// it and the file has it, else "expansion"). The terrorized zone changes
// every zone_duration_minutes. D2R picks it online from its seed; the engine counts the windows since
// start_time_utc and steps through the zones in a fixed shuffle of that seed, so it is not D2R's sequence.
// -terrorzone N terrorizes zone N (0 is the file's first) for good. engine/patches/0054.
// One of D2R's Herald tiers (desecratedzones.json herald_tiers, its DesecratedHeraldTier): the values
// IBLIS_TerrorHeraldTier gives, in this order.
enum
{
    IBLIS_HERALD_HEALTH, IBLIS_HERALD_DAMAGE, IBLIS_HERALD_TREASURE, IBLIS_HERALD_MIN_MINIONS, IBLIS_HERALD_MAX_MINIONS,
    IBLIS_HERALD_MINION_HEALTH, IBLIS_HERALD_MINION_DAMAGE, IBLIS_HERALD_MINION_BEHAVIOR, IBLIS_HERALD_MIN_UMODS,
    IBLIS_HERALD_MAX_UMODS, IBLIS_HERALD_VALUES
};

struct TerrorDifficulty
{
    int nMin = 0, nMax = 0, nBoost = 0, nScale = 0, nExperience = 0;
    bool bHere = false;                                         // the file has the difficulty
    int nDensity = 0;                                           // the engine's own density_percent (0675)
    std::string sHeraldTreasure;                                // the engine's own herald_treasure_class (0679)
    int nMaxHeraldTiers = 0;                                    // max_herald_tiers (Heralds only in rotw Hell in 3.4)
    std::vector<std::array<int, IBLIS_HERALD_VALUES>> aHeraldTiers;   // defaults.herald_tiers
    std::vector<std::array<double, 4>> aHeraldChance;           // zone_chance_slope, midpoint, asymptote, vertical_shift
    std::vector<std::array<int, 2>> aUModPool;                  // always_unique_mod_pool: unique_mod, chance
    std::vector<std::array<int, 3>> aUModBoosts;                // defaults.unique_mod_chance_boosts: unique_mod, boost, behavior
    std::vector<std::vector<std::array<int, 3>>> aHeraldUModBoosts;   // each Herald tier's unique_mod_chance_boosts
};

// A list of D2R's UniqueModChanceBoost entries (unique_mod, boost, behavior).
static std::vector<std::array<int, 3>> TerrorUModBoosts(const Json* pList)
{
    std::vector<std::array<int, 3>> a;
    if (pList)
        for (const Json& t : pList->aItems)
        {
            auto Number = [](const Json* pValue, double fDefault) { return pValue && pValue->eType == Json::Number ? pValue->fValue : fDefault; };
            a.push_back({ (int)Number(t.Get("unique_mod"), -1), (int)Number(t.Get("boost"), 0), (int)Number(t.Get("behavior"), 0) });
        }
    return a;
}

struct TerrorZones
{
    bool bLoaded = false;
    std::vector<std::vector<int>> aZones;   // levels.txt rows, by zone
    std::vector<std::string> aNames;
    std::vector<int> aManual[6];            // manual_zones by group_id (the act): what a Worldstone Shard terrorizes
    TerrorDifficulty aDifficulty[3];
    unsigned long long nSeed = 0;
    long long nStart = 0;                   // start_time_utc, seconds since 1970
    int nMinutes = 30;
    int nBreakMinutes = 0;                  // break_duration_minutes: no zone after each zone's time, for this long
    // the engine's own keys (0675): the zone waits for a character that killed Baal in the game's difficulty, and what
    // the automap calls it
    bool bAfterBaal = false;
    std::string sLabel = "Terrorized", sZoneLabel = "Terror Zone: ";
};

static long long ParseUtc(const std::string& sTime)
{
    int nYear = 0, nMonth = 0, nDay = 0, nHour = 0, nMinute = 0, nSecond = 0;
    if (std::sscanf(sTime.c_str(), "%d-%d-%d %d:%d:%d", &nYear, &nMonth, &nDay, &nHour, &nMinute, &nSecond) < 3)
        return 0;
    // days from 1970-01-01 (the civil-from-days inverse)
    nYear -= nMonth <= 2;
    const long long nEra = (nYear >= 0 ? nYear : nYear - 399) / 400;
    const long long nYearOfEra = nYear - nEra * 400;
    const long long nDayOfYear = (153 * (nMonth + (nMonth > 2 ? -3 : 9)) + 2) / 5 + nDay - 1;
    const long long nDayOfEra = nYearOfEra * 365 + nYearOfEra / 4 - nYearOfEra / 100 + nDayOfYear;
    const long long nDays = nEra * 146097 + nDayOfEra - 719468;
    return nDays * 86400 + nHour * 3600 + nMinute * 60 + nSecond;
}

static const TerrorZones& Terror()
{
    static TerrorZones tZones;
    if (tZones.bLoaded)
        return tZones;
    tZones.bLoaded = true;
    // -terrorzones, or a mod whose manifest says "terrorZones": true (the Resurrected mod: D2R's Terror Zones work
    // offline, the owner's ruling); -noterrorzones turns them off either way (docs/D2R_GAPS.md, 2026-12-10)
    ModState& tState = const_cast<ModState&>(State());
    bool bWanted = HasFlag("terrorzones");
    for (const auto& pMod : tState.aMods)
        bWanted = bWanted || pMod->bTerrorZones;
    if (!bWanted || HasFlag("noterrorzones"))
        return tZones;
    std::string sText;
    for (const auto& pMod : tState.aMods)
        for (const std::string& sFile : ModFiles(*pMod))
            if (_stricmp(sFile.c_str(), "data\\hd\\global\\excel\\desecratedzones.json") == 0)
                sText = ReadModFile(*pMod, sFile);
    if (sText.compare(0, 3, "\xEF\xBB\xBF") == 0)
        sText.erase(0, 3);
    Json tJson;
    JsonReader tReader(sText);
    if (sText.empty() || !tReader.Read(tJson))
        return tZones;
    const Json* pList = tJson.Get("desecrated_zones");
    if (!pList || pList->eType != Json::Array || pList->aItems.empty())
        return tZones;
    const Json& tConfig = pList->aItems[0];
    auto Number = [](const Json* pValue, double fDefault) { return pValue && pValue->eType == Json::Number ? pValue->fValue : fDefault; };
    tZones.nSeed = (unsigned long long)Number(tConfig.Get("seed"), 0);
    // the seed is a 64-bit number a double can't hold: read it from the text (D2R's 0x14035A43C keeps all of it)
    {
        const size_t nKey = sText.find("\"seed\"");
        if (nKey != std::string::npos)
        {
            size_t i = sText.find(':', nKey);
            if (i != std::string::npos)
            {
                ++i;
                while (i < sText.size() && (sText[i] == ' ' || sText[i] == '\t' || sText[i] == '"'))
                    ++i;
                tZones.nSeed = std::strtoull(sText.c_str() + i, nullptr, 10);
            }
        }
    }
    tZones.nBreakMinutes = (int)Number(tConfig.Get("break_duration_minutes"), 0);
    if (tZones.nBreakMinutes < 0)
        tZones.nBreakMinutes = 0;
    tZones.nMinutes = (int)Number(tConfig.Get("zone_duration_minutes"), 30);
    if (tZones.nMinutes <= 0)
        tZones.nMinutes = 30;
    if (const Json* pStart = tConfig.Get("start_time_utc"))
        tZones.nStart = ParseUtc(pStart->sValue);
    if (const Json* pBaal = tConfig.Get("after_baal"))
        tZones.bAfterBaal = pBaal->eType == Json::Bool && pBaal->bValue;
    if (const Json* pLabel = tConfig.Get("label"))
        tZones.sLabel = pLabel->sValue;
    if (const Json* pLabel = tConfig.Get("zone_label"))
        tZones.sZoneLabel = pLabel->sValue;
    const char* aszDifficulty[3] = { "normal", "nightmare", "hell" };
    const Json* pDifficulties = tConfig.Get("game_difficulties");
    const Json* pExpansion = pDifficulties && IBLIS_ModRotw() ? pDifficulties->Get("rotw") : nullptr;
    if (!pExpansion && pDifficulties)
        pExpansion = pDifficulties->Get("expansion");
    for (int i = 0; i < 3; ++i)
    {
        const Json* pDifficulty = pExpansion ? pExpansion->Get(aszDifficulty[i]) : nullptr;
        const Json* pDefaults = pDifficulty ? pDifficulty->Get("defaults") : nullptr;
        if (!pDefaults)
            continue;
        TerrorDifficulty& tDifficulty = tZones.aDifficulty[i];
        tDifficulty.bHere = true;
        tDifficulty.nDensity = std::max((int)Number(pDefaults->Get("density_percent"), 0), 0);
        tDifficulty.nMin = (int)Number(pDefaults->Get("bound_incl_min"), 0);
        tDifficulty.nMax = (int)Number(pDefaults->Get("bound_incl_max"), 0);
        tDifficulty.nBoost = (int)Number(pDefaults->Get("boost_level"), 0);
        tDifficulty.nScale = (int)Number(pDefaults->Get("difficulty_scale"), 0);
        tDifficulty.nExperience = (int)Number(pDefaults->Get("boost_experience_percent"), 0);
        tDifficulty.nMaxHeraldTiers = (int)Number(pDifficulty->Get("max_herald_tiers"), 0);
        if (const Json* pTreasure = pDefaults->Get("herald_treasure_class"))
            tDifficulty.sHeraldTreasure = pTreasure->sValue;
        // D2R 0x14035BFF0 reads the pool: entries of unique_mod 0-44 with a chance above 0
        if (const Json* pPool = pDifficulty->Get("always_unique_mod_pool"))
            for (const Json& t : pPool->aItems)
            {
                const int nUMod = (int)Number(t.Get("unique_mod"), -1), nChance = (int)Number(t.Get("chance"), 0);
                if (nUMod >= 0 && nUMod <= 44 && nChance > 0)
                    tDifficulty.aUModPool.push_back({ nUMod, nChance });
            }
        tDifficulty.aUModBoosts = TerrorUModBoosts(pDefaults->Get("unique_mod_chance_boosts"));
        if (const Json* pTiers = pDefaults->Get("herald_tiers"))
            for (const Json& tTier : pTiers->aItems)
            {
                std::array<int, IBLIS_HERALD_VALUES> anTier = {};
                anTier[IBLIS_HERALD_HEALTH] = (int)Number(tTier.Get("herald_health_boost_percent"), 0);
                anTier[IBLIS_HERALD_DAMAGE] = (int)Number(tTier.Get("herald_damage_boost_percent"), 0);
                anTier[IBLIS_HERALD_TREASURE] = (int)Number(tTier.Get("herald_treasure_class_level_boost"), 0);
                anTier[IBLIS_HERALD_MIN_MINIONS] = (int)Number(tTier.Get("min_minions"), 0);
                anTier[IBLIS_HERALD_MAX_MINIONS] = (int)Number(tTier.Get("max_minions"), 0);
                anTier[IBLIS_HERALD_MINION_HEALTH] = (int)Number(tTier.Get("minion_health_boost_percent"), 0);
                anTier[IBLIS_HERALD_MINION_DAMAGE] = (int)Number(tTier.Get("minion_damage_boost_percent"), 0);
                anTier[IBLIS_HERALD_MINION_BEHAVIOR] = (int)Number(tTier.Get("minion_behavior"), 0);
                anTier[IBLIS_HERALD_MIN_UMODS] = (int)Number(tTier.Get("min_unique_mods"), 0);
                anTier[IBLIS_HERALD_MAX_UMODS] = (int)Number(tTier.Get("max_unique_mods"), 0);
                tDifficulty.aHeraldTiers.push_back(anTier);
                tDifficulty.aHeraldUModBoosts.push_back(TerrorUModBoosts(tTier.Get("unique_mod_chance_boosts")));
                tDifficulty.aHeraldChance.push_back({ Number(tTier.Get("zone_chance_slope"), 0),
                    Number(tTier.Get("zone_chance_midpoint"), 0), Number(tTier.Get("zone_chance_asymptote"), 0),
                    Number(tTier.Get("zone_chance_vertical_shift"), 0) });
            }
    }
    if (const Json* pZones = tConfig.Get("zones"))
        for (const Json& tZone : pZones->aItems)
        {
            std::vector<int> aLevels;
            if (const Json* pLevels = tZone.Get("levels"))
                for (const Json& tLevel : pLevels->aItems)
                    aLevels.push_back((int)Number(tLevel.Get("level_id"), -1));
            tZones.aZones.push_back(aLevels);
            const Json* pId = tZone.Get("id");
            tZones.aNames.push_back(pId ? pId->sValue : std::string());
        }
    if (const Json* pGroups = tConfig.Get("manual_zones"))
        for (const Json& tGroup : pGroups->aItems)
        {
            const int nAct = (int)Number(tGroup.Get("group_id"), 0);
            if (nAct < 1 || nAct > 5)
                continue;
            if (const Json* pZones = tGroup.Get("zones"))
                for (const Json& tZone : pZones->aItems)
                    if (const Json* pLevels = tZone.Get("levels"))
                        for (const Json& tLevel : pLevels->aItems)
                            tZones.aManual[nAct].push_back((int)Number(tLevel.Get("level_id"), -1));
        }
    return tZones;
}

// SHA-1 of an 8-byte number (its bytes low first), the first four bytes of the digest as a little-endian number:
// D2R's 0x14035E2D0, which draws the Terror Zone schedule (SHA-1 at 0x141233520/0x141233370/0x141233440).
static unsigned int TerrorHash(unsigned long long nValue)
{
    unsigned int h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    unsigned char aBlock[64] = {};
    for (int i = 0; i < 8; ++i)
        aBlock[i] = (unsigned char)(nValue >> (8 * i));
    aBlock[8] = 0x80;
    aBlock[63] = 64;   // the length in bits, big-endian
    unsigned int w[80];
    for (int i = 0; i < 16; ++i)
        w[i] = (unsigned int)aBlock[4 * i] << 24 | (unsigned int)aBlock[4 * i + 1] << 16 | (unsigned int)aBlock[4 * i + 2] << 8 | aBlock[4 * i + 3];
    for (int i = 16; i < 80; ++i)
    {
        const unsigned int x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
        w[i] = x << 1 | x >> 31;
    }
    unsigned int a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i)
    {
        unsigned int f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        const unsigned int t = (a << 5 | a >> 27) + f + e + k + w[i];
        e = d; d = c; c = b << 30 | b >> 2; b = a; a = t;
    }
    h[0] += a;
    // the digest's first four bytes are h0's, big-endian; read as a little-endian number
    return (h[0] >> 24) | (h[0] >> 8 & 0xFF00u) | (h[0] << 8 & 0xFF0000u) | (h[0] << 24);
}

// The zone of schedule window nWindow, as D2R's 0x14035C6B0 picks it (state reset by 0x14035CAE0): the zones start
// with equal weights, but for one drawn from the window before the first; each window draws a number in [0, 1) from
// SHA-1 of (start + window x period) XOR seed and takes the first zone whose running weight passes it; that zone's
// weight is shared out among all and it drops to 0, so a zone never comes twice running. Kept from call to call.
static int TerrorZoneOfWindow(const TerrorZones& tZones, long long nWindow, long long nPeriod)
{
    static std::vector<double> aWeights;
    static long long nLast = -1;
    static int nZone = 0;
    static const TerrorZones* pFor = nullptr;
    const int nCount = (int)tZones.aZones.size();
    if (nCount < 2)
        return 0;
    if (pFor != &tZones || nWindow < nLast)
        nLast = -1;
    pFor = &tZones;
    const double fUnit = 1.0 / 4294967296.0;
    if (nLast < 0)
    {
        const unsigned int nFirst = TerrorHash((unsigned long long)(tZones.nStart - nPeriod) ^ tZones.nSeed);
        const int nSkip = (int)(nFirst * fUnit * nCount);
        aWeights.assign((size_t)nCount, 1.0 / (nCount - 1));
        if (nSkip >= 0 && nSkip < nCount)
            aWeights[(size_t)nSkip] = 0.0;
    }
    for (long long i = nLast + 1; i <= nWindow; ++i)
    {
        const double fDraw = TerrorHash((unsigned long long)(nPeriod * i + tZones.nStart) ^ tZones.nSeed) * fUnit;
        int nPick = nCount - 1;
        double fShare = 0.0, fSum = 0.0;
        for (int j = 0; j < nCount; ++j)
        {
            fSum += aWeights[(size_t)j];
            if (fSum > fDraw)
            {
                nPick = j;
                fShare = aWeights[(size_t)j] / (nCount - 1);
                break;
            }
        }
        for (double& f : aWeights)
            f += fShare;
        aWeights[(size_t)nPick] = 0.0;
        nZone = nPick;
        nLast = i;
    }
    return nZone;
}

// Whether the game being played has zones at all (0675): not in a difficulty the file leaves out, nor before a character
// in it killed Baal there when the file says after_baal. -1 begins a game; a player who joins gives its difficulty.
// shortcut: this process's game alone, so over TCP/IP a guest's automap names a zone the host's game doesn't have; send
// it with an event if a mod's zones are to be played that way.
static int gnTerrorGame = 1;

extern "C" void IBLIS_TerrorGame(int nDifficulty, int bKilledBaal)
{
    const TerrorZones& t = Terror();
    if (nDifficulty < 0 || nDifficulty > 2)
        gnTerrorGame = !t.bAfterBaal && t.aDifficulty[0].bHere && t.aDifficulty[1].bHere && t.aDifficulty[2].bHere;
    else if (t.aDifficulty[nDifficulty].bHere && (!t.bAfterBaal || bKilledBaal))
        gnTerrorGame = 1;
}

// The automap's words: 0 for being in the zone, 1 before the zone's name.
extern "C" const char* IBLIS_TerrorLabel(int nWhich)
{
    return nWhich ? Terror().sZoneLabel.c_str() : Terror().sLabel.c_str();
}

// The terrorized zone now, or -1 (the option off, no mod has D2R's file, or a break between zones). D2R's schedule
// (0x14035B380, from the file's start time, zone and break minutes and seed; 2026-12-10).
static int TerrorZoneNow()
{
    const TerrorZones& tZones = Terror();
    if (tZones.aZones.empty())
        return -1;
    const int nForced = SwitchValue("terrorzone", -1);
    if (nForced >= 0)
        return nForced < (int)tZones.aZones.size() ? nForced : -1;
    if (!gnTerrorGame)
        return -1;
    const long long nNow = (long long)std::time(nullptr);
    const long long nPeriod = 60LL * (tZones.nMinutes + tZones.nBreakMinutes);
    const long long nSince = nNow - tZones.nStart;
    const long long nWindow = nSince >= 0 ? nSince / nPeriod : (nSince - nPeriod + 1) / nPeriod;
    if (nWindow < 0)
        return -1;
    if (tZones.nBreakMinutes > 0 && nNow >= tZones.nStart + nWindow * nPeriod + 60LL * tZones.nMinutes)
        return -1;
    return TerrorZoneOfWindow(tZones, nWindow, nPeriod);
}

// 1 when levels.txt row nLevel is in the terrorized zone.
extern "C" int IBLIS_TerrorZoneHasLevel(int nLevel)
{
    const int nZone = TerrorZoneNow();
    if (nZone < 0)
        return 0;
    for (const int n : Terror().aZones[(size_t)nZone])
        if (n == nLevel)
            return 1;
    return 0;
}

extern "C" int IBLIS_TerrorZonesEnabled();

// D2R's max_herald_tiers for difficulty nDifficulty (0-2) of the block the game plays (0x14035BCE0): 0 where the
// file gives no Heralds, as everywhere but Reign of the Warlock Hell in 3.4 (docs/HERALDS.md).
extern "C" int IBLIS_TerrorHeraldTiers(int nDifficulty)
{
    if (nDifficulty < 0 || nDifficulty > 2 || !IBLIS_TerrorZonesEnabled())
        return 0;
    const TerrorDifficulty& tDifficulty = Terror().aDifficulty[nDifficulty];
    return tDifficulty.aHeraldTiers.empty() ? 0 : tDifficulty.nMaxHeraldTiers;
}

// What a Herald drops whose monster names no TreasureClassHerald: the file's herald_treasure_class (0679), or null.
static const char* TerrorHeraldTreasure(int nDifficulty)
{
    const std::string& s = Terror().aDifficulty[nDifficulty].sHeraldTreasure;
    return s.empty() ? nullptr : s.c_str();
}

extern "C" int IBLIS_ModStringByKey(const char* szKey, const wchar_t** ppText);

// The name of a Herald of tier nNameSeed - 0xFFE0, a mod's string "HeraldTier1" and on (0679); null for any other seed or
// without the string.
extern "C" const wchar_t* IBLIS_HeraldTierName(int nNameSeed)
{
    const int nTier = nNameSeed - 0xFFE0;
    const wchar_t* pText = nullptr;
    return nTier >= 1 && nTier <= 9 && IBLIS_ModStringByKey(("HeraldTier" + std::to_string(nTier)).c_str(), &pText) ? pText : nullptr;
}

// Herald tier nTier (from 1) of difficulty nDifficulty: its values (IBLIS_HERALD_*) into pnValues, the last tier for a
// tier past them, as D2R's 0x140498810 takes min(tier, count) - 1. 0 without Herald tiers.
extern "C" int IBLIS_TerrorHeraldTier(int nDifficulty, int nTier, int* pnValues, int nValues)
{
    if (!IBLIS_TerrorHeraldTiers(nDifficulty) || nTier < 1 || !pnValues)
        return 0;
    const auto& aTiers = Terror().aDifficulty[nDifficulty].aHeraldTiers;
    const auto& anTier = aTiers[std::min<size_t>(aTiers.size(), (size_t)nTier) - 1];
    for (int i = 0; i < nValues && i < IBLIS_HERALD_VALUES; ++i)
        pnValues[i] = anTier[i];
    return 1;
}

// The Terror Zone unique mod a game's terrorized monsters get (engine/patches/0150), D2R 0x14035BFF0: the difficulty's
// always_unique_mod_pool weighted by chance, nRandom taken modulo their sum; 0 for an empty pool (Hell in rotw only in
// 3.4).
extern "C" int IBLIS_TerrorUModPoolPick(int nDifficulty, unsigned int nRandom)
{
    if (nDifficulty < 0 || nDifficulty > 2)
        return 0;
    const auto& aPool = Terror().aDifficulty[nDifficulty].aUModPool;
    unsigned int nTotal = 0;
    for (const auto& a : aPool)
        nTotal += (unsigned int)a[1];
    if (!nTotal)
        return 0;
    unsigned int nRoll = nRandom % nTotal;
    for (const auto& a : aPool)
    {
        if (nRoll < (unsigned int)a[1])
            return a[0];
        nRoll -= (unsigned int)a[1];
    }
    return 0;
}

// The unique mod chance boosts (engine/patches/0150): the difficulty's defaults (nTier 0; D2R gives them to unique
// packs and superuniques in the terrorized zone) or Herald tier nTier's (the last tier past them), as unique_mod,
// boost, behavior triples in pnTriples (at most nMax). Returns how many.
extern "C" int IBLIS_TerrorUModBoosts(int nDifficulty, int nTier, int* pnTriples, int nMax)
{
    if (nDifficulty < 0 || nDifficulty > 2 || !pnTriples || nTier < 0)
        return 0;
    const TerrorDifficulty& t = Terror().aDifficulty[nDifficulty];
    const std::vector<std::array<int, 3>>* pList = &t.aUModBoosts;
    if (nTier > 0)
    {
        if (t.aHeraldUModBoosts.empty())
            return 0;
        pList = &t.aHeraldUModBoosts[std::min<size_t>(t.aHeraldUModBoosts.size(), (size_t)nTier) - 1];
    }
    int n = 0;
    for (const auto& a : *pList)
    {
        if (n >= nMax)
            break;
        pnTriples[3 * n] = a[0];
        pnTriples[3 * n + 1] = a[1];
        pnTriples[3 * n + 2] = a[2];
        ++n;
    }
    return n;
}

// Iblis Engine's reconstruction of D2R's Herald chance (docs/HERALDS.md; D2R's code for it is not in the image): tier
// nTier's zone_chance curve at nKills monsters killed in the zone, asymptote / (1 + e^(-slope * (kills - midpoint)))
// + vertical_shift percent, at least 0, in hundredths of a percent. 0 without Herald tiers.
extern "C" int IBLIS_TerrorHeraldChance(int nDifficulty, int nTier, int nKills)
{
    if (!IBLIS_TerrorHeraldTiers(nDifficulty) || nTier < 1)
        return 0;
    const auto& aChance = Terror().aDifficulty[nDifficulty].aHeraldChance;
    const auto& afCurve = aChance[std::min<size_t>(aChance.size(), (size_t)nTier) - 1];
    const double fChance = afCurve[2] / (1.0 + std::exp(-afCurve[0] * (nKills - afCurve[1]))) + afCurve[3];
    return fChance > 0 ? (int)(fChance * 100.0) : 0;
}

// Whether the Terror Zones are on (the option, and a mod with D2R's file): D2R's cond('IsDesecratedZonesEnabled'),
// which a Worldstone Shard's use needs.
extern "C" int IBLIS_TerrorZonesEnabled()
{
    return TerrorZoneNow() >= 0;
}

// Whether act nAct (1-5) has a manual zone a Worldstone Shard can terrorize (D2R's manual_zones, group_id the act).
extern "C" int IBLIS_TerrorActHasZone(int nAct)
{
    return nAct >= 1 && nAct <= 5 && IBLIS_TerrorZonesEnabled() && !Terror().aManual[nAct].empty();
}

// Which terrorized zone levels.txt row nLevel belongs to for a game: the rotation's zone index, 1000 + the act for an
// act a Worldstone Shard terrorized (nActMask), -1 when it is not terrorized. The Herald trigger counts kills by it.
extern "C" int IBLIS_TerrorZoneKey(int nLevel, int nActMask)
{
    if (IBLIS_TerrorZoneHasLevel(nLevel))
        return TerrorZoneNow();
    for (int nAct = 1; nAct <= 5; ++nAct)
        if ((nActMask >> nAct) & 1)
            for (int nManual : Terror().aManual[nAct])
                if (nManual == nLevel)
                    return 1000 + nAct;
    return -1;
}

// 1 when levels.txt row nLevel is terrorized for a game: in the rotation's zone, or in the manual zone of an act the
// game's Worldstone Shards terrorized (nActMask bit N for act N, D2Game's per-game record).
extern "C" int IBLIS_TerrorLevelForGame(int nLevel, int nActMask)
{
    if (IBLIS_TerrorZoneHasLevel(nLevel))
        return 1;
    if (!nActMask || !IBLIS_TerrorZonesEnabled())
        return 0;
    for (int nAct = 1; nAct <= 5; ++nAct)
        if (nActMask & (1 << nAct))
            for (const int n : Terror().aManual[nAct])
                if (n == nLevel)
                    return 1;
    return 0;
}

// The monster level for levels.txt row nLevel, D2R's 0x14035B340 with the zone's numbers (0x140508F80): the base level,
// raised to bound_incl_min, and to the character level plus boost_level, that no higher than bound_incl_max; the base
// level as it is outside the terrorized zone. nCharacterLevel is the first player's, -1 for none (D2R's game +0x102).
extern "C" int IBLIS_TerrorMonsterLevelForGame(int nLevel, int nDifficulty, int nCharacterLevel, int nBaseLevel, int nActMask)
{
    if (nDifficulty < 0 || nDifficulty > 2 || !IBLIS_TerrorLevelForGame(nLevel, nActMask))
        return nBaseLevel;
    const TerrorDifficulty& t = Terror().aDifficulty[nDifficulty];
    int nResult = nBaseLevel > t.nMin ? nBaseLevel : t.nMin;
    if (nCharacterLevel == -1)
        return nResult;
    int nBoosted = nCharacterLevel + t.nBoost;
    if (nBoosted < t.nMin)
        return nResult;
    if (nBoosted > t.nMax)
        nBoosted = t.nMax;
    return nResult > nBoosted ? nResult : nBoosted;
}

// The percent more monsters a terrorized zone has (0675), 0 elsewhere.
extern "C" int IBLIS_TerrorDensityForGame(int nLevel, int nDifficulty, int nActMask)
{
    if (nDifficulty < 0 || nDifficulty > 2 || !IBLIS_TerrorLevelForGame(nLevel, nActMask))
        return 0;
    return Terror().aDifficulty[nDifficulty].nDensity;
}

// boost_experience_percent for a monster of levels.txt row nLevel (0 outside the terrorized zone).
extern "C" int IBLIS_TerrorExperiencePercentForGame(int nLevel, int nDifficulty, int nActMask)
{
    if (nDifficulty < 0 || nDifficulty > 2 || !IBLIS_TerrorLevelForGame(nLevel, nActMask))
        return 0;
    return Terror().aDifficulty[nDifficulty].nExperience;
}

// The same, outside any game's Worldstone Shards (the rotation's zone alone).
extern "C" int IBLIS_TerrorMonsterLevel(int nLevel, int nDifficulty, int nCharacterLevel, int nBaseLevel)
{
    return IBLIS_TerrorMonsterLevelForGame(nLevel, nDifficulty, nCharacterLevel, nBaseLevel, 0);
}

extern "C" int IBLIS_TerrorExperiencePercent(int nLevel, int nDifficulty)
{
    return IBLIS_TerrorExperiencePercentForGame(nLevel, nDifficulty, 0);
}

// The terrorized zone's first levels.txt row (its waypoint area in D2R's file), for its name on screen; -1 when none.
extern "C" int IBLIS_TerrorZoneFirstLevel()
{
    const int nZone = TerrorZoneNow();
    if (nZone < 0 || Terror().aZones[(size_t)nZone].empty())
        return -1;
    return Terror().aZones[(size_t)nZone][0];
}

// The terrorized zone's id ("Act1-BurialGrounds"), for the log and the screen; null when none.
extern "C" const char* IBLIS_TerrorZoneName()
{
    const int nZone = TerrorZoneNow();
    return nZone < 0 ? nullptr : Terror().aNames[(size_t)nZone].c_str();
}

// skills.txt's calc5-calc10 by skill row, from the merged table: D2R's formulas, compiled as skill formulas by the
// game's table loader (D2Common/DATATBLS/DataTbls.cpp, IBLIS_SkillExtraCalc; engine/patches/0045).
static std::vector<std::array<std::string, 6>>& SkillExtraCalcs()
{
    static std::vector<std::array<std::string, 6>> aCalcs;
    return aCalcs;
}

// skills.txt's passivestat6-passivestat14 and passivecalc6-passivecalc14 by skill row, from the merged table: D2R's
// nine more passive stats (stat names and formulas), resolved and compiled by the game's table loader
// (D2Common/DATATBLS/DataTbls.cpp, IBLIS_SkillPassiveStat; engine/patches/0159).
static std::vector<std::array<std::string, 18>>& SkillExtraPassives()
{
    static std::vector<std::array<std::string, 18>> aPassives;
    return aPassives;
}

// skills.txt's auraevent4 and auraeventfunc4 by skill row: D2R's fourth aura event (an events.txt name) and its event
// function, resolved by the game's table loader (D2Common/DATATBLS/DataTbls.cpp, IBLIS_SkillAuraEvent4; 0160)
static std::vector<std::array<std::string, 2>>& SkillAuraEvent4()
{
    static std::vector<std::array<std::string, 2>> aEvents;
    return aEvents;
}

extern "C" const char* IBLIS_ModSkillAuraEvent4(int nRow, int bFunc)
{
    const auto& a = SkillAuraEvent4();
    if (nRow < 0 || static_cast<size_t>(nRow) >= a.size())
        return nullptr;
    const std::string& sValue = a[static_cast<size_t>(nRow)][bFunc ? 1 : 0];
    return sValue.empty() ? nullptr : sValue.c_str();
}

extern "C" const char* IBLIS_ModSkillExtraPassive(int nRow, int nPassive, int bCalc)
{
    const auto& a = SkillExtraPassives();
    if (nRow < 0 || static_cast<size_t>(nRow) >= a.size() || nPassive < 6 || nPassive > 14)
        return nullptr;
    const std::string& sValue = a[static_cast<size_t>(nRow)][static_cast<size_t>((nPassive - 6) * 2 + (bCalc ? 1 : 0))];
    return sValue.empty() ? nullptr : sValue.c_str();
}

extern "C" const char* IBLIS_ModSkillExtraCalc(int nRow, int nCalc)
{
    const auto& aCalcs = SkillExtraCalcs();
    if (nRow < 0 || static_cast<size_t>(nRow) >= aCalcs.size() || nCalc < 5 || nCalc > 10)
        return nullptr;
    const std::string& sCalc = aCalcs[static_cast<size_t>(nRow)][static_cast<size_t>(nCalc - 5)];
    return sCalc.empty() ? nullptr : sCalc.c_str();
}

// skills.txt's Param9-Param20 by skill row, from the merged table (IBLIS_ModMergeTable).
static std::vector<std::array<int, 12>>& SkillExtraParams()
{
    static std::vector<std::array<int, 12>> aParams;
    return aParams;
}

// D2R's property groups (its propertygroups.txt, a table 1.14d lacks: data\global\excel\propertygroups.txt in a mod).
// A group is several properties under one code; properties.txt gives each group used a row with function 25 and the
// group's row number as val1, and the engine's property function 25 expands it (engine/patches/0135, D2R
// 0x1403D4DB0): PickMode 0 every entry; 1 a number of picks without repeats; 2 with repeats, each weighted by its
// Chance (at least 1).
static std::vector<std::string>& PropertyCodes()
{
    static std::vector<std::string> aCodes;
    return aCodes;
}

static std::vector<std::string>& SkillNames()
{
    static std::vector<std::string> aNames;
    return aNames;
}

// A group's parameter: a number, or a skill by its name as D2R's file gives it (roguesbow-affix1's Fire Arrow)
static int GroupParameter(const std::string& sValue)
{
    if (sValue.empty() || std::isdigit(static_cast<unsigned char>(sValue[0])) || sValue[0] == '-')
        return std::atoi(sValue.c_str());
    const auto& aNames = SkillNames();
    const std::string sName = Lower(sValue);
    for (size_t k = 0; k < aNames.size(); ++k)
        if (aNames[k] == sName)
            return static_cast<int>(k);
    return 0;
}

struct IblisPropertyGroupEntry
{
    int nProperty;   // properties.txt record, or -1
    int nParMin, nParMax, nModMin, nModMax, nChance;
};

struct IblisPropertyGroup
{
    int nPickMode;
    IblisPropertyGroupEntry aEntries[8];
};

static const std::vector<IblisPropertyGroup>& PropertyGroups()
{
    static std::vector<IblisPropertyGroup> aGroups;
    static bool bLoaded;
    if (bLoaded)
        return aGroups;
    bLoaded = true;
    ModState& tState = const_cast<ModState&>(State());
    std::string sText;
    for (const auto& pMod : tState.aMods)
        for (const std::string& sFile : ModFiles(*pMod))
            if (_stricmp(sFile.c_str(), "data\\global\\excel\\propertygroups.txt") == 0)
                sText = ReadModFile(*pMod, sFile);
    const std::vector<std::string> aLines = SplitLines(sText);
    if (aLines.empty())
        return aGroups;
    const std::vector<std::string> aHeader = SplitTabs(aLines[0]);
    auto Column = [&](const std::string& sName) {
        for (size_t i = 0; i < aHeader.size(); ++i)
            if (_stricmp(aHeader[i].c_str(), sName.c_str()) == 0)
                return static_cast<int>(i);
        return -1;
    };
    const auto& aCodes = PropertyCodes();
    for (size_t nLine = 1; nLine < aLines.size(); ++nLine)
    {
        const std::vector<std::string> aCells = SplitTabs(aLines[nLine]);
        auto Cell = [&](int nColumn) { return nColumn >= 0 && static_cast<size_t>(nColumn) < aCells.size() ? aCells[static_cast<size_t>(nColumn)] : std::string(); };
        IblisPropertyGroup tGroup = {};
        tGroup.nPickMode = std::atoi(Cell(Column("PickMode")).c_str());
        for (int i = 0; i < 8; ++i)
        {
            const std::string n = std::to_string(i + 1);
            IblisPropertyGroupEntry& tEntry = tGroup.aEntries[i];
            tEntry.nProperty = -1;
            const std::string sCode = Lower(Cell(Column("Prop" + n)));
            for (size_t k = 0; !sCode.empty() && k < aCodes.size(); ++k)
                if (aCodes[k] == sCode)
                {
                    tEntry.nProperty = static_cast<int>(k);
                    break;
                }
            tEntry.nParMin = GroupParameter(Cell(Column("ParMin" + n)));
            tEntry.nParMax = GroupParameter(Cell(Column("ParMax" + n)));
            tEntry.nModMin = std::atoi(Cell(Column("ModMin" + n)).c_str());
            tEntry.nModMax = std::atoi(Cell(Column("ModMax" + n)).c_str());
            tEntry.nChance = std::atoi(Cell(Column("Chance" + n)).c_str());
        }
        aGroups.push_back(tGroup);
    }
    return aGroups;
}

// Group nGroup's pick mode and entry i (0-7): its property record (-1 when none), parameter and value ranges, weight.
// 0 when there is no such group.
extern "C" int IBLIS_PropertyGroup(int nGroup, int* pnPickMode)
{
    const auto& aGroups = PropertyGroups();
    if (nGroup < 0 || static_cast<size_t>(nGroup) >= aGroups.size())
        return 0;
    *pnPickMode = aGroups[static_cast<size_t>(nGroup)].nPickMode;
    return 1;
}

extern "C" int IBLIS_PropertyGroupEntry(int nGroup, int i, int* pnProperty, int* pnParMin, int* pnParMax, int* pnModMin,
                                        int* pnModMax, int* pnChance)
{
    const auto& aGroups = PropertyGroups();
    if (nGroup < 0 || static_cast<size_t>(nGroup) >= aGroups.size() || i < 0 || i >= 8)
        return 0;
    const IblisPropertyGroupEntry& t = aGroups[static_cast<size_t>(nGroup)].aEntries[i];
    *pnProperty = t.nProperty;
    *pnParMin = t.nParMin;
    *pnParMax = t.nParMax;
    *pnModMin = t.nModMin;
    *pnModMax = t.nModMax;
    *pnChance = t.nChance < 1 ? 1 : t.nChance;
    return t.nProperty >= 0;
}

// skills.txt's ItemUseRestrict by skill row (D2R's column): 1 where an item's cast of the skill (a skill on hit, on
// being struck) keeps the skill's restrict / State1-3 (Mark of the Bear only in Werebear form; engine/patches/0133)
static std::vector<unsigned char>& SkillItemUseRestrict()
{
    static std::vector<unsigned char> aFlags;
    return aFlags;
}

extern "C" int IBLIS_SkillItemUseRestrict(int nSkillId)
{
    const auto& aFlags = SkillItemUseRestrict();
    return nSkillId >= 0 && static_cast<size_t>(nSkillId) < aFlags.size() ? aFlags[static_cast<size_t>(nSkillId)] : 0;
}

// skills.txt's requiresweapon (bit 1) and requirespettype (bit 2) by skill row (D2R's columns, engine/patches/0153): the
// skill wants a weapon (item type 45) in a hand, or a pet of its pettype.
static std::vector<unsigned char>& SkillRequirements()
{
    static std::vector<unsigned char> aFlags;
    return aFlags;
}

// and periodicClearAura (bit 4, engine/patches/0163): a periodic skill whose runs stop takes its aura state off
extern "C" int IBLIS_SkillPeriodicClearAura(int nSkillId)
{
    const auto& aFlags = SkillRequirements();
    return nSkillId >= 0 && static_cast<size_t>(nSkillId) < aFlags.size() && (aFlags[static_cast<size_t>(nSkillId)] & 4);
}

extern "C" int IBLIS_SkillRequiresWeapon(int nSkillId)
{
    const auto& aFlags = SkillRequirements();
    return nSkillId >= 0 && static_cast<size_t>(nSkillId) < aFlags.size() && (aFlags[static_cast<size_t>(nSkillId)] & 1);
}

// skills.txt's passivereqweaponcount by skill row (D2R's column, engine/patches/0157): how many weapons of the skill's
// passiveitype its passive stats want, 1 (one, not dual wielding) or 2 (dual wielding); 0 for any.
static std::vector<unsigned char>& SkillPassiveReqWeaponCount()
{
    static std::vector<unsigned char> aCounts;
    return aCounts;
}

extern "C" int IBLIS_SkillPassiveReqWeaponCount(int nSkillId)
{
    const auto& a = SkillPassiveReqWeaponCount();
    return nSkillId >= 0 && static_cast<size_t>(nSkillId) < a.size() ? a[static_cast<size_t>(nSkillId)] : 0;
}

extern "C" int IBLIS_SkillRequiresPetType(int nSkillId)
{
    const auto& aFlags = SkillRequirements();
    return nSkillId >= 0 && static_cast<size_t>(nSkillId) < aFlags.size() && (aFlags[static_cast<size_t>(nSkillId)] & 2);
}

extern "C" int IBLIS_SkillExtraParam(int nSkillId, int nParam)
{
    const auto& aParams = SkillExtraParams();
    if (nSkillId < 0 || static_cast<size_t>(nSkillId) >= aParams.size() || nParam < 9 || nParam > 20)
        return 0;
    return aParams[static_cast<size_t>(nSkillId)][static_cast<size_t>(nParam - 9)];
}

// (0414) the table being merged: how many of its rows are still 1.14d's at its start, and whether a patch removed one
// (then the rows after it moved, and KeepRowNumbers leaves the table alone)
size_t gnIblisBaseRows = 0;
bool gbIblisBaseRowRemoved = false;

enum class PatchOp { Set, Remove, Copy, Add, Percent };

static std::string AdjustField(PatchOp eOp, const std::string& sCurrent, const std::string& sOperand, const std::string& sWhere)
{
    const auto Integer = [&](const std::string& s) -> std::int64_t {
        int n;
        const char* pEnd = s.data() + s.size();
        const auto tResult = std::from_chars(s.data(), pEnd, n);
        if (tResult.ec != std::errc{} || tResult.ptr != pEnd)
            Fail(sWhere + ": expected a signed 32-bit integer, got \"" + s + "\".");
        return n;
    };
    const std::int64_t nBase = Integer(sCurrent), nAmount = Integer(sOperand);
    const std::int64_t nResult = eOp == PatchOp::Add ? nBase + nAmount : nBase * nAmount / 100;
    if (nResult < INT32_MIN || nResult > INT32_MAX)
        Fail(sWhere + ": result outside the signed 32-bit range.");
    return std::to_string(nResult);
}

void ApplyPatch(const Mod& tMod, const char* szStage, const std::string& sTable, const std::string& sPatch,
                std::vector<std::string>& aHeader, std::vector<std::vector<std::string>>& aRows,
                std::map<std::string, FieldSet>& aSet, std::string& sConflicts)
{
    const std::string sWhere = "The mod \"" + tMod.sId + "\", " + PatchPath(szStage, sTable);
    const std::vector<std::string> aLines = SplitLines(sPatch);
    if (aLines.empty())
        return;
    const std::vector<std::string> aPatchHeader = SplitTabs(aLines[0]);
    const bool bByRow = _stricmp(aPatchHeader[0].c_str(), "*row") == 0;
    const int nKey = bByRow ? -1 : FindColumn(aHeader, aPatchHeader[0]);
    if (!bByRow && nKey < 0)
        Fail(sWhere + ": the key column \"" + aPatchHeader[0] + "\" isn't in " + sTable + ".txt (or use *row for row numbers).");
    struct PatchColumn { int nIndex; PatchOp eOp; };
    std::vector<PatchColumn> aColumns;
    size_t nCopy = 0;
    for (size_t i = 1; i < aPatchHeader.size(); ++i)
    {
        const std::string sName = Lower(aPatchHeader[i]);
        if (sName == "*copy")
        {
            if (bByRow || nCopy)
                Fail(sWhere + ": *copy needs a named key and can appear only once.");
            nCopy = i;
            aColumns.push_back({-1, PatchOp::Copy});
            continue;
        }
        if (sName == "*remove")
        {
            aColumns.push_back({-1, PatchOp::Remove});
            continue;
        }
        const PatchOp eOp = sName.compare(0, 5, "*add:") == 0 ? PatchOp::Add :
                            sName.compare(0, 5, "*pct:") == 0 ? PatchOp::Percent : PatchOp::Set;
        const std::string sColumn = eOp == PatchOp::Set ? aPatchHeader[i] : aPatchHeader[i].substr(5);
        int nColumn = FindColumn(aHeader, sColumn);
        if (nColumn < 0 && IsEngineColumn(sTable, sColumn))
        {
            // a column the engine keeps beside the table (kEngineColumns): added after the table's own
            aHeader.push_back(sColumn);
            nColumn = static_cast<int>(aHeader.size()) - 1;
        }
        if (nColumn < 0)
            Fail(sWhere + ": the column \"" + aPatchHeader[i] + "\" isn't in " + sTable + ".txt.");
        if (eOp != PatchOp::Set && (sColumn.empty() || nColumn == nKey))
            Fail(sWhere + ": " + aPatchHeader[i] + " needs a non-key column.");
        aColumns.push_back({nColumn, eOp});
    }
    if (nCopy && std::any_of(aColumns.begin(), aColumns.end(), [nKey](PatchColumn c) { return c.nIndex == nKey; }))
        Fail(sWhere + ": a patch with *copy cannot rewrite its key column.");
    // The rows by key, as the table stands before this patch.
    std::map<std::string, std::vector<size_t>> aByKey;
    if (!bByRow)
    {
        for (size_t i = 0; i < aRows.size(); ++i)
            aByKey[Lower(nKey < static_cast<int>(aRows[i].size()) ? aRows[i][nKey] : std::string())].push_back(i);
    }
    std::vector<bool> aRemove(aRows.size(), false);
    for (size_t nLine = 1; nLine < aLines.size(); ++nLine)
    {
        const std::vector<std::string> aCells = SplitTabs(aLines[nLine]);
        const std::string& sKey = aCells[0];
        if (sKey.empty())
            continue;
        long nRow = -1;
        if (bByRow && sKey == "+")
        {
            // a new row at the end (0172): for a table whose names repeat (magicprefix.txt), patched by *row
        }
        else if (bByRow)
        {
            char* szEnd = nullptr;
            const long nNumber = std::strtol(sKey.c_str(), &szEnd, 10);
            if (!szEnd || *szEnd || nNumber < 1 || nNumber > static_cast<long>(aRows.size()))
                Fail(sWhere + ", line " + std::to_string(nLine + 1) + ": \"" + sKey + "\" isn't a row number of " + sTable + ".txt (1 to " + std::to_string(aRows.size()) + "), or + for a new row.");
            nRow = nNumber - 1;
        }
        else
        {
            const auto itRows = aByKey.find(Lower(sKey));
            if (itRows != aByKey.end())
            {
                if (itRows->second.size() > 1)
                    Fail(sWhere + ", line " + std::to_string(nLine + 1) + ": " + std::to_string(itRows->second.size()) + " rows of " + sTable + ".txt have \"" + sKey + "\" in " + aPatchHeader[0] + "; key this table by another column, or by *row.");
                nRow = static_cast<long>(itRows->second[0]);
            }
        }
        bool bRemove = false;
        for (size_t i = 0; i < aColumns.size(); ++i)
        {
            if (aColumns[i].eOp == PatchOp::Remove && i + 1 < aCells.size() && aCells[i + 1] == "1")
                bRemove = true;
        }
        const bool bCopy = nCopy && nCopy < aCells.size() && !aCells[nCopy].empty();
        if (bCopy && (bRemove || nRow >= 0))
            Fail(sWhere + ", line " + std::to_string(nLine + 1) + ": *copy requires a new key, without *remove.");
        if (bRemove)
        {
            if (nRow < 0)
                Fail(sWhere + ", line " + std::to_string(nLine + 1) + ": it removes \"" + sKey + "\", which " + sTable + ".txt doesn't have.");
            aRemove[static_cast<size_t>(nRow)] = true;
            continue;
        }
        if (nRow < 0)
        {
            std::vector<std::string> aNew;
            if (bCopy)
            {
                const auto it = aByKey.find(Lower(aCells[nCopy]));
                if (it == aByKey.end() || it->second.size() != 1 || aRemove[it->second[0]])
                    Fail(sWhere + ", line " + std::to_string(nLine + 1) + ": *copy needs one existing row named \"" + aCells[nCopy] + "\".");
                aNew = aRows[it->second[0]];
                // NumberAddedRows assigns fresh record numbers after all stages.
                const int nNumber = AutoNumberColumn(sTable, aHeader);
                if (nNumber >= 0 && nNumber < static_cast<int>(aNew.size()))
                    aNew[nNumber].clear();
            }
            aNew.resize(aHeader.size());
            aRows.push_back(std::move(aNew));
            aRemove.push_back(false);
            nRow = static_cast<long>(aRows.size()) - 1;
            if (!bByRow)
            {
                aRows.back()[static_cast<size_t>(nKey)] = sKey;
                aByKey[Lower(sKey)].push_back(static_cast<size_t>(nRow));
            }
        }
        std::vector<std::string>& aRow = aRows[static_cast<size_t>(nRow)];
        if (aRow.size() < aHeader.size())
            aRow.resize(aHeader.size());
        for (size_t i = 0; i < aColumns.size(); ++i)
        {
            const int nColumn = aColumns[i].nIndex;
            if (nColumn < 0 || i + 1 >= aCells.size() || aCells[i + 1].empty())
                continue;
            const std::string sField = (bByRow ? "row " + std::to_string(nRow + 1) : sKey) + " | " + aHeader[nColumn];
            std::string sValue = aCells[i + 1] == "*clear" ? std::string() : aCells[i + 1];
            if (aColumns[i].eOp != PatchOp::Set)
                sValue = AdjustField(aColumns[i].eOp, aRow[nColumn], aCells[i + 1], sWhere + ", line " + std::to_string(nLine + 1) + ", " + sField);
            const auto itSet = aSet.find(Lower(sField));
            if (itSet != aSet.end() && _stricmp(itSet->second.sMod.c_str(), tMod.sId.c_str()) != 0 && itSet->second.sValue != sValue)
                sConflicts += "  " + sTable + ": " + sField + "\r\n      " + itSet->second.sMod + " \"" + itSet->second.sValue + "\", then " + tMod.sId + " \"" + sValue + "\"  ->  " + tMod.sId + " wins\r\n";
            aSet[Lower(sField)] = FieldSet{tMod.sId, sValue};
            aRow[nColumn] = sValue;
        }
    }
    std::vector<std::vector<std::string>> aKept;
    size_t nBaseRemoved = 0;
    for (size_t i = 0; i < aRows.size(); ++i)
    {
        if (!aRemove[i])
            aKept.push_back(std::move(aRows[i]));
        else if (i < gnIblisBaseRows)
            ++nBaseRemoved;
    }
    aRows.swap(aKept);
    if (nBaseRemoved)
    {
        gbIblisBaseRowRemoved = true;
        gnIblisBaseRows -= nBaseRemoved;
    }
}
}

// ---- Animation data ----
//
// AnimData.d2 holds, for each animation (a COF's name), its frames per direction, its speed and its per-frame events,
// in 256 buckets by the name's byte sum. A mod adds or replaces records with animdata\*.txt: tab-separated, a header
// line, then CofName, FramesPerDirection, AnimationSpeed and up to 144 frame events per line.
extern "C" void* IBLIS_ModMergeAnimData(const void* pBase, int* pnSize)
{
    ModState& tState = const_cast<ModState&>(State());
    struct Record { char szName[8]; unsigned int nFrames, nSpeed; unsigned char aEvents[144]; };
    std::vector<Record> aAdded;
    for (const auto& pMod : tState.aMods)
    {
        std::vector<std::string> aFiles;
        for (const std::string& sFile : ModFiles(*pMod))
            if (sFile.compare(0, 9, "animdata\\") == 0 && sFile.size() >= 14 && sFile.compare(sFile.size() - 4, 4, ".txt") == 0)
                aFiles.push_back(sFile);
        std::sort(aFiles.begin(), aFiles.end());
        for (const std::string& sFile : aFiles)
        {
            const std::vector<std::string> aLines = SplitLines(ReadModFile(*pMod, sFile));
            for (size_t nLine = 1; nLine < aLines.size(); ++nLine)
            {
                const std::vector<std::string> aCells = SplitTabs(aLines[nLine]);
                if (aCells.size() < 3 || aCells[0].empty())
                    continue;
                if (aCells[0].size() > 7)
                    Fail("The mod \"" + pMod->sId + "\": " + sFile + " line " + std::to_string(nLine + 1) + ": an animation name has at most 7 characters.");
                Record tRecord = {};
                for (size_t i = 0; i < aCells[0].size(); ++i)
                    tRecord.szName[i] = (char)toupper((unsigned char)aCells[0][i]);
                tRecord.nFrames = (unsigned int)atoi(aCells[1].c_str());
                tRecord.nSpeed = (unsigned int)atoi(aCells[2].c_str());
                for (size_t i = 3; i < aCells.size() && i < 147; ++i)
                    tRecord.aEvents[i - 3] = (unsigned char)atoi(aCells[i].c_str());
                bool bReplaced = false;
                for (Record& tOld : aAdded)
                    if (!memcmp(tOld.szName, tRecord.szName, 8))
                    {
                        tOld = tRecord;
                        bReplaced = true;
                    }
                if (!bReplaced)
                    aAdded.push_back(tRecord);
            }
        }
    }
    if (aAdded.empty())
        return nullptr;

    std::vector<Record> aBuckets[256];
    const unsigned char* p = static_cast<const unsigned char*>(pBase);
    for (int nBucket = 0; nBucket < 256; ++nBucket)
    {
        unsigned int nCount;
        memcpy(&nCount, p, 4);
        p += 4;
        for (unsigned int i = 0; i < nCount; ++i, p += sizeof(Record))
        {
            Record tRecord;
            memcpy(&tRecord, p, sizeof(Record));
            aBuckets[nBucket].push_back(tRecord);
        }
    }
    for (const Record& tRecord : aAdded)
    {
        int nSum = 0;
        for (int i = 0; i < 8 && tRecord.szName[i]; ++i)
            nSum += (unsigned char)tRecord.szName[i];
        std::vector<Record>& aBucket = aBuckets[nSum & 0xFF];
        bool bReplaced = false;
        for (Record& tOld : aBucket)
            if (!memcmp(tOld.szName, tRecord.szName, 8))
            {
                tOld = tRecord;
                bReplaced = true;
            }
        if (!bReplaced)
            aBucket.push_back(tRecord);
    }
    size_t nSize = 0;
    for (const auto& aBucket : aBuckets)
        nSize += 4 + aBucket.size() * sizeof(Record);
    unsigned char* pOut = static_cast<unsigned char*>(malloc(nSize));
    unsigned char* q = pOut;
    for (const auto& aBucket : aBuckets)
    {
        const unsigned int nCount = (unsigned int)aBucket.size();
        memcpy(q, &nCount, 4);
        q += 4;
        if (nCount)
            memcpy(q, aBucket.data(), nCount * sizeof(Record));
        q += nCount * sizeof(Record);
    }
    *pnSize = (int)nSize;
    return pOut;
}

// ---- Strings ----
//
// A mod adds or replaces the game's text with strings\*.json: D2R's own layout, a list of { "Key": ..., "enUS": ... }
// entries (other members ignored), or one object of "key": "text" pairs. Later mods win a key. A key the tables
// name (a skill's "str name") is looked up here before the game's string tables; each mod string gets an index from
// kModStringBase up, past the three tables' ranges, for the fields that keep a string by index.
namespace
{
const int kModStringBase = 30000;

struct ModStrings
{
    std::map<std::string, int> aByKey;
    std::vector<IblisWideString> aText;
};

IblisWideString Widen(const std::string& sUtf8)
{
    const int nChars = MultiByteToWideChar(CP_UTF8, 0, sUtf8.c_str(), (int)sUtf8.size(), nullptr, 0);
    IblisWideString sWide(nChars, 0);
    if (nChars)
        MultiByteToWideChar(CP_UTF8, 0, sUtf8.c_str(), (int)sUtf8.size(), &sWide[0], nChars);
    return sWide;
}

const ModStrings& Strings()
{
    static ModStrings sStrings;
    static bool bLoaded = false;
    if (bLoaded)
        return sStrings;
    bLoaded = true;
    ModState& tState = const_cast<ModState&>(State());
    auto Set = [&](Mod& tMod, const std::string& sFile, const std::string& sKey, const std::string& sText) {
        if (sKey.empty())
            return;
        const auto itKey = sStrings.aByKey.find(sKey);
        if (itKey != sStrings.aByKey.end())
        {
            sStrings.aText[itKey->second] = Widen(sText);
            return;
        }
        if (kModStringBase + sStrings.aText.size() >= 0xFFFF)
            Fail("The profile's mods have more than " + std::to_string(0xFFFF - kModStringBase) + " strings (reached in " + sFile + " of the mod \"" + tMod.sId + "\").");
        sStrings.aByKey[sKey] = (int)sStrings.aText.size();
        sStrings.aText.push_back(Widen(sText));
    };
    for (const auto& pMod : tState.aMods)
    {
        std::vector<std::string> aFiles;
        for (const std::string& sFile : ModFiles(*pMod))
            if (sFile.compare(0, 8, "strings\\") == 0 && sFile.size() >= 14 && sFile.compare(sFile.size() - 5, 5, ".json") == 0)
                aFiles.push_back(sFile);
        std::sort(aFiles.begin(), aFiles.end());
        for (const std::string& sFile : aFiles)
        {
            std::string sText = ReadModFile(*pMod, sFile);
            if (sText.compare(0, 3, "\xEF\xBB\xBF") == 0)
                sText.erase(0, 3);
            Json tJson;
            JsonReader tReader(sText);
            if (!tReader.Read(tJson) || (tJson.eType != Json::Array && tJson.eType != Json::Object))
                Fail("The mod \"" + pMod->sId + "\": " + sFile + " isn't valid JSON (" + (tReader.sError.empty() ? std::string("not a list or an object") : tReader.sError) + ").");
            if (tJson.eType == Json::Object)
            {
                for (const auto& tMember : tJson.aMembers)
                    if (tMember.second.eType == Json::String)
                        Set(*pMod, sFile, tMember.first, tMember.second.sValue);
                continue;
            }
            for (const Json& tItem : tJson.aItems)
            {
                const Json* pKey = tItem.eType == Json::Object ? tItem.Get("Key") : nullptr;
                const Json* pText = tItem.eType == Json::Object ? tItem.Get("enUS") : nullptr;
                if (pKey && pText && pKey->eType == Json::String && pText->eType == Json::String)
                    Set(*pMod, sFile, pKey->sValue, pText->sValue);
            }
        }
    }
    return sStrings;
}
}

// A mod's string by key: its index (kModStringBase and up) and text, or 0 when no mod has the key.
extern "C" int IBLIS_ModStringByKey(const char* szKey, const wchar_t** ppText)
{
    if (State().aMods.empty())
        return 0;
    const ModStrings& tStrings = Strings();
    const auto itKey = tStrings.aByKey.find(szKey);
    if (itKey == tStrings.aByKey.end())
        return 0;
    *ppText = IblisWidePtr(tStrings.aText[itKey->second]);
    return kModStringBase + itKey->second;
}

// The arguments a format string takes, in order: 'n' for a number (%d, %+d, %i, %u), 's' for a string, '?' for a code
// 1.14d's formatter doesn't fill (D2R's %0/%1). "%%" and a '%' before a space or the end take none.
static std::string FormatArguments(const wchar_t* pText)
{
    std::string sArgs;
    for (const wchar_t* p = pText; p && *p; ++p)
    {
        if (*p != L'%')
            continue;
        const wchar_t* q = p + 1;
        while (*q == L'+' || *q == L'-' || *q == L'#' || *q == L'0')
            ++q;
        if (*q == L'%')
        {
            p = q;
            continue;
        }
        if (!*q || *q == L' ')
            continue;
        if (*q == L'd' || *q == L'i' || *q == L'u')
            sArgs += 'n';
        else if (*q == L's')
            sArgs += 's';
        else
            sArgs += '?';
        p = q;
    }
    return sArgs;
}

// 1 when a mod's string can stand in for the game's: it takes the same arguments in the same order.
extern "C" int IBLIS_StringArgumentsMatch(const wchar_t* pModText, const wchar_t* pGameText)
{
    return FormatArguments(pModText) == FormatArguments(pGameText);
}

// A mod's string by the index IBLIS_ModStringByKey gave, or null.
extern "C" const wchar_t* IBLIS_ModStringByIndex(int nIndex)
{
    if (nIndex < kModStringBase || State().aMods.empty())
        return nullptr;
    const ModStrings& tStrings = Strings();
    return nIndex - kModStringBase < (int)tStrings.aText.size() ? IblisWidePtr(tStrings.aText[nIndex - kModStringBase]) : nullptr;
}

// 1 when the tables are to be loaded from their .txt: some mod in the profile has a patch table, or -txttables is
// given (every table from its .txt, for a classic mod's whole tables or for checking that path; the test environment's
// IBLIS_TXT_TABLES=1 does the same where there's no command line, as for the replay harness).
extern "C" int IBLIS_ModTxtTables()
{
    static int nAnswer = -1;
    if (nAnswer >= 0)
        return nAnswer;
    nAnswer = 0;
    char szEnv[8];
    if (HasFlag("txttables") || (GetEnvironmentVariableA("IBLIS_TXT_TABLES", szEnv, sizeof(szEnv)) && szEnv[0] == '1'))
        return nAnswer = 1;
    ModState& tState = const_cast<ModState&>(State());
    if (!tState.bActive)
        return nAnswer;
    for (auto& pMod : tState.aMods)
    {
        std::vector<std::string> aFiles;
        if (pMod->eKind == Mod::Folder)
            ListFolder(pMod->sPath, "", aFiles, 0);
        else if (pMod->eKind == Mod::Zip)
        {
            for (const auto& tEntry : pMod->aZip)
                aFiles.push_back(tEntry.first);
        }
        else
        {
            const std::string sList = ReadMpqFile(*pMod, "(listfile)");
            for (const std::string& sLine : SplitLines(sList))
                aFiles.push_back(Lower(sLine));
        }
        for (const std::string& sFile : aFiles)
        {
            if (sFile.compare(0, 8, "patches\\") == 0 && sFile.size() > 10 && sFile.compare(sFile.size() - 10, 10, ".patch.txt") == 0)
                return nAnswer = 1;
        }
    }
    return nAnswer;
}

// The table's text with every mod's patches applied, in a new buffer (free it with IBLIS_ModFree), or null when no
// mod patches it (or there is no profile).
// The Diablo I tile layer (framework steps D4, D4b): a place's square grid, its pillars' cel files and its palette,
// read once. The struct is Source/Include/IblisD1Level.h's.
struct IblisD1Level
{
    int nWidth, nHeight;
    const unsigned short* pPillars;
    const unsigned char* pSol;
    const char* szFloors;
    const char* szPillars;
    const unsigned char* pFloorsDc6;
    const unsigned char* pPillarsDc6;
    const unsigned char* pRgb;
    const unsigned char* pToD2;
    const unsigned char* pLight;
    int nCycles;
    int aCycle[4][2];
    int nExits;
    int aExits[16][3];
    const unsigned char* pTrans;   // see-through regions, or null (0173)
    const unsigned char* pMegatiles;   // the megatiles, for the automap, or null (0309)
    int nMegaWidth, nMegaHeight;
    const char* szArches;          // the arches' cel file, or null, and where they stand (0424)
    const unsigned char* pArchesDc6;
    int nArchRules;
    const short* pArchRules;
    const unsigned char* pUnitLight;   // a unit's light for the light grid's, or null (0427)
};

namespace
{
// Diablo I's own light tables (devilution lighting.cpp MakeLightTable, its 15 levels and black): a colour darkens a
// shade a level along its ramp of the palette (16 colours each to 127 and from 160, 8 between, half as fast), to black
// past the ramp's end. nKind 2, Hell: the blood's colours 1 to 31, a ramp down and up again, close up instead. The last
// level is black for every colour, as render.cpp draws a square at lightmax. (engine/patches/0427)
void MakeD1ShadeTables(int nKind, unsigned char* pLight)
{
    std::memset(pLight, 0, 16 * 256);
    for (int nLevel = 0; nLevel < 15; ++nLevel)
    {
        unsigned char* p = pLight + 256 * nLevel;
        for (int c = 1; c < 256; ++c)
        {
            const int bHalf = c >= 128 && c < 160;
            const int nTo = c + (bHalf ? nLevel >> 1 : nLevel), nLast = bHalf ? c | 7 : c | 15;
            p[c] = static_cast<unsigned char>(nTo <= nLast && (c < 240 || nTo < 255) ? nTo : 0);
        }
        if (nKind == 2)
        {
            const int nLeft = 15 - nLevel, nEach = 15 / nLeft, nRest = 15 % nLeft;
            int aBlood[16] = {}, nColour = 1, nCount = 0, nSum = nLeft;
            for (int i = 1; i < 16; ++i)
            {
                aBlood[i] = nColour;
                nSum += nRest;
                if (nSum > nLeft && i < 15)
                {
                    aBlood[++i] = nColour;
                    nSum -= nLeft;
                }
                if (++nCount == nEach)
                {
                    ++nColour;
                    nCount = 0;
                }
            }
            for (int i = 1; i < 16; ++i)
            {
                p[i] = static_cast<unsigned char>(aBlood[i]);
                p[31 - i] = static_cast<unsigned char>(aBlood[i]);
            }
            p[31] = 1;
        }
    }
}

// The light a unit is drawn with there for each of the light grid's: what the tables leave of the colours Diablo's
// sprites use (128 and up) at that level, so it fades with the walls; Diablo II's own light fades evenly. (0427)
void MakeD1UnitLight(const unsigned char* pRgb, const unsigned char* pLight, unsigned char* pUnit)
{
    double aLeft[17] = {};
    for (int nLevel = 0; nLevel < 16; ++nLevel)
        for (int c = 128; c < 255; ++c)
            for (int i = 0; i < 3; ++i)
                aLeft[nLevel] += pRgb[3 * pLight[256 * nLevel + c] + i];
    for (int i = 0; i < 256; ++i)
    {
        const double fLevel = (255 - i) * 15.0 / 255.0;
        const int nLevel = static_cast<int>(fLevel);
        const double fLeft = aLeft[nLevel] + (aLeft[nLevel + 1] - aLeft[nLevel]) * (fLevel - nLevel);
        pUnit[i] = static_cast<unsigned char>(aLeft[0] > 0 ? 255.0 * fLeft / aLeft[0] + 0.5 : i);
    }
}

// Diablo I's light: 16 levels from full to black, each colour to the nearest of the palette at that brightness (the
// cycling colours only stand for themselves).
void MakeD1Light(const unsigned char* pRgb, const IblisD1Level& tLevel, unsigned char* pLight)
{
    const auto Cycles = [&](int c) {
        for (int i = 0; i < tLevel.nCycles; ++i)
            if (c >= tLevel.aCycle[i][0] && c <= tLevel.aCycle[i][1])
                return true;
        return false;
    };
    for (int nLevel = 0; nLevel < 16; ++nLevel)
    {
        for (int c = 0; c < 256; ++c)
        {
            if (nLevel == 0)
            {
                pLight[c] = static_cast<unsigned char>(c);
                continue;
            }
            const int r = pRgb[3 * c] * (15 - nLevel) / 15, g = pRgb[3 * c + 1] * (15 - nLevel) / 15, b = pRgb[3 * c + 2] * (15 - nLevel) / 15;
            int nBest = 0, nBestDistance = 1 << 30;
            for (int k = 0; k < 256; ++k)
            {
                if (Cycles(k))
                    continue;
                const int dr = pRgb[3 * k] - r, dg = pRgb[3 * k + 1] - g, db = pRgb[3 * k + 2] - b;
                const int nDistance = dr * dr + dg * dg + db * db;
                if (nDistance < nBestDistance)
                {
                    nBestDistance = nDistance;
                    nBest = k;
                }
            }
            pLight[256 * nLevel + c] = static_cast<unsigned char>(nBest);
        }
    }
}
}

// A map place's squares as its quests have swapped them (0148): the map's own, its copy the drawing and collision
// read, and which of its "squareSets" are in. The place is the same in every game of the process (a map is made once).
struct D1SquareSets
{
    const unsigned short* pBasePillars = nullptr;
    const unsigned char* pBaseSol = nullptr;
    std::vector<unsigned short> aPillars;
    std::vector<unsigned char> aSol;
    std::vector<char> abOn;
};
static std::map<int, D1SquareSets>& D1SquareSetsOf()
{
    static std::map<int, D1SquareSets> aSets;
    return aSets;
}
static std::mutex& D1SquareSetsLock()
{
    static std::mutex tLock;
    return tLock;
}

extern "C" const IblisD1Level* IBLIS_ModD1Level(int nLevelId, unsigned int nGameSeed)
{
    static std::mutex tLock;
    static std::map<std::pair<int, unsigned int>, IblisD1Level*> aLevels;   // a map's under seed 0
    if (nLevelId <= 136 || !State().bActive)
        return nullptr;
    std::lock_guard<std::mutex> tGuard(tLock);
    auto it = aLevels.find(std::make_pair(nLevelId, 0u));
    if (it == aLevels.end())
        it = aLevels.find(std::make_pair(nLevelId, nGameSeed));
    if (it != aLevels.end())
        return it->second;
    unsigned int nKeySeed = 0;
    IblisD1Level* pLevel = nullptr;
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if ((tPlace.sD1Map.empty() && tPlace.sD1Generate.empty()) || LevelIdByName(tPlace.sLevel) != nLevelId)
                continue;
            const auto Keep = [&](const std::string& sFile) -> const std::string& {   // kept for the game
                // the place's own mod's file, else the profile's (the last mod that has it): a place may use another mod's art
                std::string& sData = *new std::string(ReadModFile(*pMod, sFile));
                for (auto itOther = State().aMods.rbegin(); sData.empty() && itOther != State().aMods.rend(); ++itOther)
                    sData = ReadModFile(**itOther, sFile);
                if (sData.empty())
                    Fail("The mod \"" + pMod->sId + "\": the place \"" + tPlace.sLevel + "\" names " + sFile + ", which no mod in the profile has.");
                return sData;
            };
            pLevel = new IblisD1Level();
            if (!tPlace.sD1Map.empty())
            {
                const std::string& sData = Keep(tPlace.sD1Map);
                unsigned int aHead[3] = {};
                if (sData.size() >= 16)
                    std::memcpy(aHead, sData.data() + 4, 12);
                const size_t nSquares = static_cast<size_t>(aHead[1]) * aHead[2];
                if (sData.size() < 16 || sData.compare(0, 4, "D1LV") != 0 || aHead[0] != 1 || sData.size() < 16 + 3 * nSquares)
                    Fail("The mod \"" + pMod->sId + "\": " + tPlace.sD1Map + " is not a Diablo I level grid (D1LV, version 1).");
                pLevel->nWidth = static_cast<int>(aHead[1]);
                pLevel->nHeight = static_cast<int>(aHead[2]);
                pLevel->pPillars = reinterpret_cast<const unsigned short*>(sData.data() + 16);
                pLevel->pSol = reinterpret_cast<const unsigned char*>(sData.data() + 16 + 2 * nSquares);
                if (!tPlace.aSquareSets.empty())   // squares a quest may swap (0148): the level's own copy to change
                {
                    D1SquareSets& tSets = D1SquareSetsOf()[nLevelId];
                    tSets.pBasePillars = pLevel->pPillars;
                    tSets.pBaseSol = pLevel->pSol;
                    tSets.aPillars.assign(pLevel->pPillars, pLevel->pPillars + nSquares);
                    tSets.aSol.assign(pLevel->pSol, pLevel->pSol + nSquares);
                    tSets.abOn.assign(tPlace.aSquareSets.size(), 0);
                    pLevel->pPillars = tSets.aPillars.data();
                    pLevel->pSol = tSets.aSol.data();
                }
                for (size_t i = 0; i < tPlace.aExits.size(); ++i)
                {
                    pLevel->aExits[pLevel->nExits][0] = static_cast<int>(i);
                    pLevel->aExits[pLevel->nExits][1] = tPlace.aExits[i].nX;
                    pLevel->aExits[pLevel->nExits][2] = tPlace.aExits[i].nY;
                    ++pLevel->nExits;
                }
            }
            else
            {
                // made by the mod's level.generate behaviour (engine/include/IblisModApi.h), once per game seed
                nKeySeed = nGameSeed;
                const auto itGenerate = Behaviours().find(tPlace.sD1Generate);
                unsigned short* pPillars = new unsigned short[IBLIS_LEVEL_MAX * IBLIS_LEVEL_MAX];
                unsigned char* pSol = new unsigned char[IBLIS_LEVEL_MAX * IBLIS_LEVEL_MAX];
                std::fill(pPillars, pPillars + IBLIS_LEVEL_MAX * IBLIS_LEVEL_MAX, static_cast<unsigned short>(0xFFFF));
                std::fill(pSol, pSol + IBLIS_LEVEL_MAX * IBLIS_LEVEL_MAX, static_cast<unsigned char>(1));
                unsigned char* pTrans = new unsigned char[IBLIS_LEVEL_MAX * IBLIS_LEVEL_MAX]();   // see-through regions (0173)
                unsigned char* pMegatiles = new unsigned char[(IBLIS_LEVEL_MAX / 2) * (IBLIS_LEVEL_MAX / 2)]();   // for the automap (0309)
                IblisLevelRequest tRequest = {};
                tRequest.nSize = sizeof(tRequest);
                tRequest.nLevelId = nLevelId;
                tRequest.szLevelName = tPlace.sLevel.c_str();
                tRequest.szParam = tPlace.sD1Param.c_str();
                tRequest.nGameSeed = nGameSeed;
                tRequest.pPillars = pPillars;
                tRequest.pSol = pSol;
                tRequest.pTrans = pTrans;
                tRequest.pMegatiles = pMegatiles;
                const std::string sWho = "The mod \"" + pMod->sId + "\": the place \"" + tPlace.sLevel + "\"'s level.generate behaviour " + tPlace.sD1Generate;
                const std::string sWas = Initialising();
                Initialising() = itGenerate->second.sMod;
                const int bMade = reinterpret_cast<IblisLevelGenerateFn>(itGenerate->second.pfn)(&tRequest);
                Initialising() = sWas;
                if (!bMade)
                    Fail(sWho + " didn't make the level (seed " + std::to_string(nGameSeed) + ").");
                if (tRequest.nWidth < 1 || tRequest.nHeight < 1 || tRequest.nWidth > IBLIS_LEVEL_MAX || tRequest.nHeight > IBLIS_LEVEL_MAX
                    || tRequest.nExits < 0 || tRequest.nExits > IBLIS_LEVEL_EXITS || tRequest.pPillars != pPillars || tRequest.pSol != pSol
                    || tRequest.pTrans != pTrans)
                    Fail(sWho + " made a level of " + std::to_string(tRequest.nWidth) + " x " + std::to_string(tRequest.nHeight) + " squares with "
                        + std::to_string(tRequest.nExits) + " exits; at most " + std::to_string(IBLIS_LEVEL_MAX) + " x " + std::to_string(IBLIS_LEVEL_MAX)
                        + " and " + std::to_string(IBLIS_LEVEL_EXITS) + ", written into the engine's buffers.");
                pLevel->nWidth = tRequest.nWidth;
                pLevel->nHeight = tRequest.nHeight;
                pLevel->pPillars = pPillars;
                pLevel->pSol = pSol;
                // kept only when the level has any region
                bool bTrans = false;
                for (int i = 0; i < tRequest.nWidth * tRequest.nHeight && !bTrans; ++i)
                    bTrans = pTrans[i] != 0;
                if (bTrans)
                    pLevel->pTrans = pTrans;
                else
                    delete[] pTrans;
                // its megatiles, for its automap (0309), when the behaviour gave them
                if (tRequest.pMegatiles == pMegatiles && tRequest.nMegaWidth > 0 && tRequest.nMegaHeight > 0
                    && tRequest.nMegaWidth <= IBLIS_LEVEL_MAX / 2 && tRequest.nMegaHeight <= IBLIS_LEVEL_MAX / 2)
                {
                    pLevel->pMegatiles = pMegatiles;
                    pLevel->nMegaWidth = tRequest.nMegaWidth;
                    pLevel->nMegaHeight = tRequest.nMegaHeight;
                }
                else
                    delete[] pMegatiles;
                unsigned int nHash = 2166136261u;   // FNV-1a over the grid, for the log: the same seed makes the same level
                for (int i = 0; i < tRequest.nWidth * tRequest.nHeight; ++i)
                    nHash = (nHash ^ pPillars[i] ^ (pSol[i] << 16)) * 16777619u;
                for (int i = 0; i < tRequest.nExits; ++i)
                {
                    const IblisLevelExit& tExit = tRequest.aExits[i];
                    if (tExit.nExit < 0 || tExit.nExit >= static_cast<int>(tPlace.aExits.size()) || tExit.nX < 0 || tExit.nY < 0 || tExit.nX >= tRequest.nWidth || tExit.nY >= tRequest.nHeight)
                        Fail(sWho + " placed exit " + std::to_string(tExit.nExit) + " at " + std::to_string(tExit.nX) + "," + std::to_string(tExit.nY)
                            + ": the place has " + std::to_string(tPlace.aExits.size()) + " exits, and the square must be in the level.");
                    pLevel->aExits[i][0] = tExit.nExit;
                    pLevel->aExits[i][1] = tExit.nX;
                    pLevel->aExits[i][2] = tExit.nY;
                }
                pLevel->nExits = tRequest.nExits;
                if (State().bLog)
                {
                    char szLine[200];
                    std::snprintf(szLine, sizeof(szLine), "  level %d made by %s for seed %u: %d x %d squares, %d exits, grid hash %08X\r\n",
                                  nLevelId, tPlace.sD1Generate.c_str(), nGameSeed, tRequest.nWidth, tRequest.nHeight, tRequest.nExits, nHash);
                    AppendFile(State().sBase + "ModLog.txt", szLine);
                }
            }
            pLevel->szFloors = _strdup(tPlace.sD1Floors.c_str());
            pLevel->szPillars = _strdup(tPlace.sD1Pillars.c_str());
            pLevel->pFloorsDc6 = reinterpret_cast<const unsigned char*>(Keep(tPlace.sD1Floors + ".dc6").data());
            pLevel->pPillarsDc6 = reinterpret_cast<const unsigned char*>(Keep(tPlace.sD1Pillars + ".dc6").data());
            if (!tPlace.aD1ArchRules.empty())
            {
                const std::string& sArches = Keep(tPlace.sD1Arches + ".dc6");
                if (sArches.size() < 24)
                    Fail("The mod \"" + pMod->sId + "\": " + tPlace.sD1Arches + ".dc6 (the place \"" + tPlace.sLevel + "\"'s \"arches\") is not a cel file.");
                int nDirections, nFrames;
                std::memcpy(&nDirections, sArches.data() + 16, 4);
                std::memcpy(&nFrames, sArches.data() + 20, 4);
                for (size_t i = 3; i < tPlace.aD1ArchRules.size(); i += 4)
                    if (tPlace.aD1ArchRules[i] >= nDirections * nFrames)
                        Fail("The mod \"" + pMod->sId + "\": the place \"" + tPlace.sLevel + "\" has an arch of frame " + std::to_string(tPlace.aD1ArchRules[i]) + ", past the " + std::to_string(nDirections * nFrames) + " in " + tPlace.sD1Arches + ".dc6.");
                pLevel->szArches = _strdup(tPlace.sD1Arches.c_str());
                pLevel->pArchesDc6 = reinterpret_cast<const unsigned char*>(sArches.data());
                pLevel->nArchRules = static_cast<int>(tPlace.aD1ArchRules.size() / 4);
                pLevel->pArchRules = tPlace.aD1ArchRules.data();
            }
            pLevel->nCycles = static_cast<int>(tPlace.aD1Cycle.size());
            for (int i = 0; i < pLevel->nCycles; ++i)
            {
                pLevel->aCycle[i][0] = tPlace.aD1Cycle[i].first;
                pLevel->aCycle[i][1] = tPlace.aD1Cycle[i].second;
            }
            if (!tPlace.aD1Palettes.empty())
            {
                // one of the place's palettes for this game and level, the same on the server and every client:
                // Diablo I's LoadRndLvlPal picks one of a level type's four each time a level is loaded
                const unsigned int nPick = ((nGameSeed ^ 0x9E3779B9u) * 2654435761u + static_cast<unsigned int>(nLevelId) * 40503u) >> 16;
                const std::string& sChosen = tPlace.aD1Palettes[nPick % tPlace.aD1Palettes.size()];
                const std::string& sPalette = Keep(sChosen);
                if (sPalette.size() < 768 + 256)
                    Fail("The mod \"" + pMod->sId + "\": " + sChosen + " is not a Diablo I palette (768 bytes of colours, then 256 of Diablo II's nearest).");
                pLevel->pRgb = reinterpret_cast<const unsigned char*>(sPalette.data());
                pLevel->pToD2 = pLevel->pRgb + 768;
                unsigned char* pLight = new unsigned char[16 * 256];
                if (tPlace.nD1Light)
                {
                    MakeD1ShadeTables(tPlace.nD1Light, pLight);
                    unsigned char* pUnit = new unsigned char[256];
                    MakeD1UnitLight(pLevel->pRgb, pLight, pUnit);
                    pLevel->pUnitLight = pUnit;
                }
                else
                    MakeD1Light(pLevel->pRgb, *pLevel, pLight);
                pLevel->pLight = pLight;
            }
            break;
        }
        if (pLevel)
            break;
    }
    aLevels[std::make_pair(nLevelId, nKeySeed)] = pLevel;
    return pLevel;
}

// A map place's square sets (0148; manifest "squareSets"): how many level nLevelId's place has, the index of one by its
// name (-1 for none), and whether one is in. IBLIS_ModD1SquareSet puts set nSet in (1) or takes it out (0): the
// squares it names take its pillars and SOL, or their map's again (where no later set that is in names them); it
// returns 1 when that changed the set. Server and client both call it, a client from the server's word.
extern "C" int IBLIS_ModD1SquareSetCount(int nLevelId)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    return pPlace ? static_cast<int>(pPlace->aSquareSets.size()) : 0;
}
extern "C" int IBLIS_ModD1SquareSetIndex(int nLevelId, const char* szName)
{
    const ModPlace* pPlace = nLevelId > 136 && szName ? PlaceOfLevel(nLevelId) : nullptr;
    for (size_t i = 0; pPlace && i < pPlace->aSquareSets.size(); ++i)
        if (pPlace->aSquareSets[i].sName == szName)
            return static_cast<int>(i);
    return -1;
}
extern "C" int IBLIS_ModD1SquareSetOn(int nLevelId, int nSet)
{
    std::lock_guard<std::mutex> tGuard(D1SquareSetsLock());
    const auto it = D1SquareSetsOf().find(nLevelId);
    return it != D1SquareSetsOf().end() && nSet >= 0 && nSet < static_cast<int>(it->second.abOn.size()) && it->second.abOn[nSet];
}
extern "C" int IBLIS_ModD1SquareSet(int nLevelId, int nSet, int bOn)
{
    const ModPlace* pPlace = nLevelId > 136 ? PlaceOfLevel(nLevelId) : nullptr;
    if (!pPlace || nSet < 0 || nSet >= static_cast<int>(pPlace->aSquareSets.size()))
        return 0;
    const IblisD1Level* pD1 = IBLIS_ModD1Level(nLevelId, 0);   // a map's is made under seed 0
    std::lock_guard<std::mutex> tGuard(D1SquareSetsLock());
    const auto it = D1SquareSetsOf().find(nLevelId);
    if (!pD1 || it == D1SquareSetsOf().end())
        return 0;
    D1SquareSets& tSets = it->second;
    if (!tSets.abOn[nSet] == !bOn)
        return 0;
    tSets.abOn[nSet] = bOn ? 1 : 0;
    const auto Inside = [&](const std::array<int, 4>& a) { return a[0] >= 0 && a[1] >= 0 && a[0] < pD1->nWidth && a[1] < pD1->nHeight; };
    for (const ModPlace::SquareSet& tSet : pPlace->aSquareSets)   // the map's own where any set names a square
        for (const auto& a : tSet.aSquares)
            if (Inside(a))
            {
                const int n = a[0] + pD1->nWidth * a[1];
                tSets.aPillars[n] = tSets.pBasePillars[n];
                tSets.aSol[n] = tSets.pBaseSol[n];
            }
    for (size_t i = 0; i < pPlace->aSquareSets.size(); ++i)   // then each set that is in, in the manifest's order
        if (tSets.abOn[i])
            for (const auto& a : pPlace->aSquareSets[i].aSquares)
                if (Inside(a))
                {
                    const int n = a[0] + pD1->nWidth * a[1];
                    tSets.aPillars[n] = a[2] < 0 ? 0xFFFF : static_cast<unsigned short>(a[2]);
                    tSets.aSol[n] = static_cast<unsigned char>(a[3]);
                }
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  level " + std::to_string(nLevelId) + " squares \"" + pPlace->aSquareSets[nSet].sName
            + (bOn ? "\" in" : "\" out") + "\r\n");
    return 1;
}

// Diablo's stairs under the cursor (engine/patches/0144; devilution trigs.cpp CheckTrigForce): in level nLevelId of a
// place that says "exitsAs": "stairs", the exit (its index in the place's "exits") whose "pieces" has the pillar of
// square nSquareX, nSquareY or of one up to its "reach" squares east (within its "near" squares of it, when set), or
// whose own square it is when it names no pieces; -1 for none. Only an exit with a "label" counts.
// A Diablo I place's own map (its "d1" "automap" behaviour, engine/patches/0309): the client's call each frame (bDraw 0,
// the player's sight) and while the automap is open (bDraw 1, the map drawn through pfnLine and pfnPixel). 0 when the
// level is no place with one, so Diablo II's automap is drawn.
// Diablo's sight for its monsters (engine/patches/0397): the client gives the viewers before each look (bDraw 0); the
// behaviour fills the lit squares, which the client then asks for each monster it draws. A square of a level the last
// look didn't fill counts as seen.
static unsigned char s_abD1Seen[IBLIS_LEVEL_MAX * IBLIS_LEVEL_MAX];
static int s_nD1SeenLevel = -1, s_nD1SeenWidth, s_nD1SeenHeight;
static int s_nD1SeenRadius = 10, s_nD1SeenViewers, s_anD1SeenViewers[2 * 15];
extern "C" void IBLIS_ModD1SetViewers(int nRadius, const int* pSquares, int nCount)
{
    s_nD1SeenRadius = nRadius;
    s_nD1SeenViewers = nCount < 0 ? 0 : nCount > 15 ? 15 : nCount;
    for (int i = 0; i < 2 * s_nD1SeenViewers; ++i)
        s_anD1SeenViewers[i] = pSquares[i];
}
extern "C" int IBLIS_ModD1SquareSeen(int nLevelId, int nSquareX, int nSquareY)
{
    if (nLevelId != s_nD1SeenLevel || nSquareX < 0 || nSquareY < 0 || nSquareX >= s_nD1SeenWidth || nSquareY >= s_nD1SeenHeight)
        return 1;
    return s_abD1Seen[nSquareX + s_nD1SeenWidth * nSquareY] != 0;
}

extern "C" IblisUiScreenFn IBLIS_ModScreenForKey(int nKey, int* pPanel)
{
    if (nKey < 'A' || nKey > 'Z')
        return nullptr;
    const char szKey[] = { static_cast<char>(nKey), 0 };
    const auto it = Behaviours().find(BehaviourKey("ui.screen", szKey));
    if (it == Behaviours().end())
        return nullptr;
    *pPanel = it->second.sKind == "ui.panel";
    return reinterpret_cast<IblisUiScreenFn>(it->second.pfn);
}

// the local player and his level's top corner in sub-tiles (engine/patches/0629), given before each call below
static unsigned int s_nD1PlayerId;
static int s_nD1OriginX, s_nD1OriginY;
extern "C" void IBLIS_ModD1SetPlayer(unsigned int nPlayerId, int nOriginX, int nOriginY)
{
    s_nD1PlayerId = nPlayerId;
    s_nD1OriginX = nOriginX;
    s_nD1OriginY = nOriginY;
}

extern "C" int IBLIS_ModD1Automap(int nLevelId, unsigned int nGameSeed, int bDraw, int nX256, int nY256, int nDir, int nLeft, int nTop,
                                  int nRight, int nBottom, void (*pfnLine)(int, int, int, int, int), void (*pfnPixel)(int, int, int))
{
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    if (!pPlace || pPlace->sD1Automap.empty())
        return 0;
    const auto it = Behaviours().find(pPlace->sD1Automap);
    if (it == Behaviours().end() || it->second.sKind != "automap.draw")
        return 0;
    const IblisD1Level* pD1 = IBLIS_ModD1Level(nLevelId, nGameSeed);
    if (!pD1)
        return 0;
    IblisAutomap tMap = {};
    tMap.nSize = sizeof(tMap);
    tMap.nLevelId = nLevelId;
    tMap.nGameSeed = nGameSeed;
    tMap.bDraw = bDraw;
    tMap.nX256 = nX256;
    tMap.nY256 = nY256;
    tMap.nDir = nDir;
    tMap.nLeft = nLeft;
    tMap.nTop = nTop;
    tMap.nRight = nRight;
    tMap.nBottom = nBottom;
    tMap.DrawLine = pfnLine;
    tMap.SetPixel = pfnPixel;
    tMap.szParam = pPlace->sD1Param.c_str();
    tMap.nWidth = pD1->nWidth;
    tMap.nHeight = pD1->nHeight;
    tMap.pPillars = pD1->pPillars;
    tMap.pSol = pD1->pSol;
    tMap.pMegatiles = pD1->pMegatiles;
    tMap.nMegaWidth = pD1->nMegaWidth;
    tMap.nMegaHeight = pD1->nMegaHeight;
    tMap.nPlayerId = s_nD1PlayerId;
    tMap.nOriginX = s_nD1OriginX;
    tMap.nOriginY = s_nD1OriginY;
    if (!bDraw)   // 0397: the lit squares, 0xFF until the behaviour fills them
    {
        tMap.pSeen = s_abD1Seen;
        tMap.nRadius = s_nD1SeenRadius;
        tMap.nViewers = s_nD1SeenViewers;
        tMap.pViewers = s_anD1SeenViewers;
        s_abD1Seen[0] = 0xFF;
        s_nD1SeenLevel = -1;
    }
    reinterpret_cast<IblisAutomapFn>(it->second.pfn)(&tMap);
    if (!bDraw && s_abD1Seen[0] != 0xFF)
    {
        s_nD1SeenLevel = nLevelId;
        s_nD1SeenWidth = pD1->nWidth;
        s_nD1SeenHeight = pD1->nHeight;
    }
    return 1;
}

extern "C" int IBLIS_ModD1ExitAtSquare(int nLevelId, unsigned int nGameSeed, int nSquareX, int nSquareY)
{
    if (!IBLIS_ModPlaceExitsAsStairs(nLevelId))
        return -1;
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    const IblisD1Level* pD1 = IBLIS_ModD1Level(nLevelId, nGameSeed);
    if (!pPlace || !pD1)
        return -1;
    for (const ModPlace::Exit& tExit : pPlace->aExits)
    {
        const int nExit = static_cast<int>(&tExit - &pPlace->aExits[0]);
        if (tExit.sLabel.empty())
            continue;
        if (tExit.aPieces.empty())
        {
            for (int e = 0; e < pD1->nExits; ++e)
                if (pD1->aExits[e][0] == nExit && pD1->aExits[e][1] == nSquareX && pD1->aExits[e][2] == nSquareY)
                    return nExit;
            continue;
        }
        if (tExit.nNear > 0)
        {
            bool bNear = false;
            for (int e = 0; e < pD1->nExits && !bNear; ++e)
                bNear = pD1->aExits[e][0] == nExit && std::abs(pD1->aExits[e][1] - nSquareX) < tExit.nNear && std::abs(pD1->aExits[e][2] - nSquareY) < tExit.nNear;
            if (!bNear)
                continue;
        }
        for (int d = 0; d <= tExit.nReach; ++d)
        {
            const int x = nSquareX + d;
            if (x < 0 || nSquareY < 0 || x >= pD1->nWidth || nSquareY >= pD1->nHeight)
                continue;
            const int nPillar = pD1->pPillars[x + pD1->nWidth * nSquareY];
            for (int nPiece : tExit.aPieces)
                if (nPiece == nPillar)
                    return nExit;
        }
    }
    return -1;
}

// The label of exit nExit of level nLevelId's place (0144): its string-table key, and in *pnValue its "labelValue";
// "" for none.
extern "C" const char* IBLIS_ModD1ExitLabel(int nLevelId, int nExit, int* pnValue)
{
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    if (!pPlace || nExit < 0 || nExit >= static_cast<int>(pPlace->aExits.size()))
        return "";
    if (pnValue)
        *pnValue = pPlace->aExits[nExit].nLabelValue;
    return pPlace->aExits[nExit].sLabel.c_str();
}


// A game's quest changes to its places' exits and ways in (ExitSet, WayInSet; docs/QUESTS.md Q3, engine/patches/0118),
// keyed by the game's address and id. The game side reads them through IBLIS_ModD1ExitTargetIn and IBLIS_ModWayInOpenIn.
struct QuestGame
{
    std::map<std::pair<int, int>, int> aExits;   // (level, exit) -> target level, 0 closed
    std::map<int, int> aWaysIn;                  // place's level -> 1 open, 0 shut
    std::map<std::pair<int, std::string>, std::string> aSwaps;   // (level, monstats Id lower case) -> its stand-in (0140)
    struct DropLater                             // a quest's drop on a square out of play, made when it can be (0342)
    {
        int nX, nY, nGold, nItemLevel, nQuality, nChargedLevel, nCharges;
        std::string sItem, sPrefix, sSuffix, sUnique, sChargedSkill;
    };
    std::vector<DropLater> aDropsLater;
    struct ItemLater                             // a kept item laid on a sub-tile out of play, made when it can be (0345)
    {
        int nX, nY;
        std::string sBytes;
        std::string sKey;                        // its QuestItemLay key (0351)
    };
    std::vector<ItemLater> aItemsLater;
    std::map<std::string, unsigned int> aItemsLaid;   // QuestItemLay key -> the unit id it was made as in this game (0351)
    struct ObjectLater                           // a quest's object on a sub-tile out of play, made when it can be (0348)
    {
        int nX, nY;
        std::string sObject;
    };
    std::vector<ObjectLater> aObjectsLater;
    std::set<std::string> aRises;                // the objects a quest has told to rise, by Name (0523)
    std::set<std::pair<int, int>> aRisen;        // where one has risen (0523)
    std::set<int> aFixturesSeen;                 // the fixtures whose spots were logged (-modlog; 0500)
    std::set<std::string> aFixturesMade;         // "<mod>:<fixture>" put in this game already (0500)
    int nGeneration = 0;                         // counts the changes: an exit the game found closed is looked at again
};
static std::mutex& QuestLock()   // a server's games run in their own threads
{
    static std::mutex tLock;
    return tLock;
}
static std::map<std::pair<const void*, int>, QuestGame>& QuestGames()
{
    static std::map<std::pair<const void*, int>, QuestGame> aGames;
    return aGames;
}
static std::pair<const void*, int>& QuestCurrentGame()   // the game the quest behaviours are being called for
{
    static thread_local std::pair<const void*, int> tGame(nullptr, 0);
    return tGame;
}
// The game side names the game a quest.event or place.enter behaviour is about to run for (null after).
extern "C" void IBLIS_ModQuestSetGame(const void* pGame, int nGameId)
{
    QuestCurrentGame() = std::make_pair(pGame, nGameId);
}
static int QuestExitSet(int nLevelId, int nExit, int nTargetLevelId)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    const ModPlace* pPlace = PlaceOfLevel(nLevelId);
    if (!QuestCurrentGame().first || !pPlace || nExit < 0 || nTargetLevelId < -1)
        return 0;
    QuestGame& tGame = QuestGames()[QuestCurrentGame()];
    if (nTargetLevelId < 0)
        tGame.aExits.erase(std::make_pair(nLevelId, nExit));
    else
        tGame.aExits[std::make_pair(nLevelId, nExit)] = nTargetLevelId;
    ++tGame.nGeneration;
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: level " + std::to_string(nLevelId) + " exit " + std::to_string(nExit)
            + (nTargetLevelId < 0 ? " as the manifest says" : nTargetLevelId ? " leads to level " + std::to_string(nTargetLevelId) : " closed") + "\r\n");
    return 1;
}
static int QuestWayInSet(int nPlaceLevelId, int nOpen)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    const ModPlace* pPlace = PlaceOfLevel(nPlaceLevelId);
    if (!QuestCurrentGame().first || !pPlace || pPlace->sFrom.empty())
        return 0;
    QuestGame& tGame = QuestGames()[QuestCurrentGame()];
    const auto itWay = tGame.aWaysIn.find(nPlaceLevelId);
    if (nOpen == 2 && itWay != tGame.aWaysIn.end() && itWay->second == 1)
        return 1;   // open already in this game (0515)
    if (nOpen < 0)
        tGame.aWaysIn.erase(nPlaceLevelId);
    else
        tGame.aWaysIn[nPlaceLevelId] = nOpen == 2 ? 2 : nOpen ? 1 : 0;   // 2: shut but showing (0515)
    ++tGame.nGeneration;
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: place " + std::to_string(nPlaceLevelId) + "'s way in "
            + (nOpen < 0 ? "as the manifest says" : nOpen == 2 ? "shut, showing" : nOpen ? "open" : "shut") + "\r\n");
    return 1;
}
// The game side of a quest.event behaviour's things (QuestDrop, QuestSpawnMonster, QuestSound; engine/patches/0121),
// set by D2Game/GAME/Clients.cpp around each event: the game, the unit the event happened at, its player, the level's
// corner, and the game's functions. The same as the struct there.
struct IblisQuestSide
{
    void* pGame;
    void* pAt;
    void* pPlayer;
    int nOriginX, nOriginY;
    int (*pfnDrop)(void* pGame, void* pAt, void* pPlayer, int nX, int nY, int nGold, const char* szItem, int nItemLevel, int nQuality,
                   const char* szPrefix, const char* szSuffix, const char* szUnique, const char* szChargedSkill, int nChargedLevel, int nCharges);
    int (*pfnSpawn)(void* pGame, void* pAt, int nX, int nY, const char* szMonster);
    int (*pfnSound)(void* pGame, void* pPlayer, int nSound);
    // since 0130
    const char* szPlayerClass;
    int nPlayerLevel;
    int (*pfnText)(void* pGame, void* pPlayer, int nString, int nSound, int nSpeed);   // nSpeed since 0131
    // since 0139: a quest log line for the event's player
    int (*pfnLog)(void* pGame, void* pPlayer, int nQuest, int nOrder, int bShown, int nText, int nSound, int nSpeed);
    // since 0140: every monster of one monstats Id in a level of the game becomes another, where it stands
    int (*pfnSwap)(void* pGame, int nLevelId, const char* szFrom, const char* szTo);
    // since 0148: a map place's square set in or out, told to the game's players and its collision redone
    int (*pfnSquares)(void* pGame, int nLevelId, int nSet, int bIn);
    // since 0154: Diablo's store box for the event's player: a line (0), shown (1), closed (2)
    int (*pfnMenu)(void* pGame, void* pPlayer, int nOp, int a, int b, int c, int d);
    // since 0156: how many items of a base code the event's player has, one taken away when asked
    int (*pfnItem)(void* pGame, void* pPlayer, const char* szCode, int bTake);
    // since 0161: a square of a Diablo I level of the game takes a pillar and SOL
    int (*pfnLevelSquare)(void* pGame, void* pAt, int nLevelId, int nSquareX, int nSquareY, int nPillar, int nSol);
    unsigned int nGameSeed;   // the game's seed, as its levels are made from it
    // since 0169: a mod's cinematic for the event's player, then the game left if asked
    int (*pfnCinematic)(void* pGame, void* pPlayer, int nCinematic, int bLeave);
    // since 0174: Diablo's ending: the level's other monsters die, each player's view goes to a place, then the cinematic
    int (*pfnEnding)(void* pGame, void* pAt, int nX, int nY, int nTicks, int nCinematic);
    // since 0176: the event's player as the ItemUser and User commands' user (an IblisItemUseSide), or null
    const void* pUserSide;
    // since 0180: a row of Diablo's store box with its own text
    int (*pfnMenuText)(void* pGame, void* pPlayer, int nRow, const char* szText);
    // since 0181: an item put in the event's player's inventory (aRolls: the prefix's and the suffix's value, min, max)
    int (*pfnGiveItem)(void* pGame, void* pPlayer, const char* szItem, int nItemLevel, int nQuality, const char* szPrefix,
                       const char* szSuffix, const int* aRolls, int bIdentified, const char* szChargedSkill, int nChargedLevel,
                       int nCharges, int nMaxCharges);
    // since 0335: every monster of one monstats Id in a level of the game dies where it stands, with no killer
    int (*pfnKill)(void* pGame, int nLevelId, const char* szMonster, int bDrop);
    // since 0340: a stat of every living monster of one monstats Id in a level of the game changed
    int (*pfnStat)(void* pGame, int nLevelId, const char* szMonster, int nStat, int nValue, int nOp);
    // since 0345: a ground item's bytes; an item made from them on a sub-tile near the event (-1 out of play)
    int (*pfnItemBytes)(void* pGame, unsigned int nItemId, unsigned char* pBuffer, int nMax);
    int (*pfnItemLay)(void* pGame, void* pAt, int nX, int nY, const unsigned char* pBytes, int nSize);
    // since 0346: a missiles.txt row made at a sub-tile, owned by the event's player (or its unit)
    int (*pfnMissile)(void* pGame, void* pOwner, const char* szMissile, int nX, int nY);
    // since 0347: a mod's picture shown to the event's player, by its "uiArt" key
    int (*pfnPicture)(void* pGame, void* pPlayer, const char* szKey);
    // since 0348: an object made on a sub-tile near the event (-1 out of play)
    int (*pfnObject)(void* pGame, void* pAt, int nX, int nY, const char* szObject);
    // since 0510: a character of one monstats Id in a level of the game goes once nobody is talking with him, with a sound
    int (*pfnLeave)(void* pGame, int nLevelId, const char* szMonster, int nSound, int nFrames);
    // since 0511: a mod's quest on the event's player's quest log (Diablo II's own)
    int (*pfnPanel)(void* pGame, void* pPlayer, int nQuest, int nState, int nText, int nLast, int nLastSound, int bTell);
    // since 0517: a state of one of Diablo II's own quests, for the event's player
    int (*pfnState)(void* pGame, void* pPlayer, int nQuest, int nState);
    // since 0522: every living monster of one monstats Id in a level of the game gets a state, or loses it
    int (*pfnMonsterState)(void* pGame, int nLevelId, const char* szMonster, const char* szState, int bSet);
    // since 0523: a treasure class dropped by the event's unit
    int (*pfnTreasure)(void* pGame, void* pAt, void* pPlayer, const char* szTreasure);
    // since 0541: what kind the event's monster is; the monsters left in a level of the game
    int (*pfnKind)(void* pAt);
    int (*pfnLeft)(void* pGame, int nLevelId);
};
static thread_local const IblisQuestSide* gpQuestSide = nullptr;
static thread_local int gbQuestTalkTaken = 0;   // a talk event's behaviour took the talk (0130)
static thread_local int gnQuestEvent = 0;        // the event being sent to the behaviours (0337)
static thread_local int gbQuestItemRemove = 0;   // a drop event's behaviour asked for its item to go (0337)
static thread_local int gbQuestTarget = 0, gnQuestTargetX = 0, gnQuestTargetY = 0;   // the next event's clicked sub-tile (0339)
// For the game side, before a drop event: the sub-tile the player clicked to drop the item (0339)
extern "C" void IBLIS_ModQuestSetTarget(int nX, int nY)
{
    gbQuestTarget = 1;
    gnQuestTargetX = nX;
    gnQuestTargetY = nY;
}
extern "C" void IBLIS_ModQuestSetSide(const void* pSide)
{
    gpQuestSide = static_cast<const IblisQuestSide*>(pSide);
}
static const char* NonEmpty(const std::string& s)
{
    return s.empty() ? nullptr : s.c_str();
}
// A drop on a square that no room in play near the event holds (the game side answers -1) is kept for the game and
// made when a room on the square fills (IBLIS_ModQuestDropsDue) or a later quest event of the game reaches it
// (QuestRetryDrops): Diablo's quest items laid as a level loads, wherever they are (0342). It then counts as made (1).
static int QuestDrop(const IblisMonsterDrop* pDrop, int nSquareX, int nSquareY)
{
    if (!gpQuestSide || !pDrop || !gpQuestSide->pfnDrop)
        return 0;
    const bool bFull = pDrop->nSize >= (int)(offsetof(IblisMonsterDrop, nCharges) + sizeof(int));   // the charges (0090); 0338 added nPlayerId after them
    const int nX = gpQuestSide->nOriginX + 2 * nSquareX + 1, nY = gpQuestSide->nOriginY + 2 * nSquareY + 1;
    const int nDone = gpQuestSide->pfnDrop(gpQuestSide->pGame, gpQuestSide->pAt, gpQuestSide->pPlayer, nX, nY, pDrop->nGold, pDrop->szItem,
                                           pDrop->nItemLevel, pDrop->nQuality, pDrop->szPrefix, pDrop->szSuffix, pDrop->szUnique,
                                           bFull ? pDrop->szChargedSkill : nullptr, bFull ? pDrop->nChargedLevel : 0, bFull ? pDrop->nCharges : 0);
    if (nDone >= 0)
        return nDone;
    QuestGame::DropLater tLater;
    tLater.nX = nX;
    tLater.nY = nY;
    tLater.nGold = pDrop->nGold;
    tLater.nItemLevel = pDrop->nItemLevel;
    tLater.nQuality = pDrop->nQuality;
    tLater.nChargedLevel = bFull ? pDrop->nChargedLevel : 0;
    tLater.nCharges = bFull ? pDrop->nCharges : 0;
    tLater.sItem = pDrop->szItem ? pDrop->szItem : "";
    tLater.sPrefix = pDrop->szPrefix ? pDrop->szPrefix : "";
    tLater.sSuffix = pDrop->szSuffix ? pDrop->szSuffix : "";
    tLater.sUnique = pDrop->szUnique ? pDrop->szUnique : "";
    tLater.sChargedSkill = bFull && pDrop->szChargedSkill ? pDrop->szChargedSkill : "";
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        if (!QuestCurrentGame().first)
            return 0;
        QuestGames()[QuestCurrentGame()].aDropsLater.push_back(tLater);
    }
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: " + tLater.sItem + " kept for sub-tile " + std::to_string(nX) + "," + std::to_string(nY)
            + ", out of play\r\n");
    return 1;
}
// Each quest event of a game tries its kept drops again from the event's unit, as a room already in play won't fill
// again (0342)
static void QuestRetryDrops()
{
    if (!gpQuestSide || !gpQuestSide->pfnDrop || !gpQuestSide->pAt)
        return;
    std::vector<QuestGame::DropLater> aLater;
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        if (!QuestCurrentGame().first)
            return;
        auto itGame = QuestGames().find(QuestCurrentGame());
        if (itGame == QuestGames().end() || itGame->second.aDropsLater.empty())
            return;
        aLater.swap(itGame->second.aDropsLater);
    }
    std::vector<QuestGame::DropLater> aStill;
    for (const QuestGame::DropLater& t : aLater)
    {
        const int nDone = gpQuestSide->pfnDrop(gpQuestSide->pGame, gpQuestSide->pAt, gpQuestSide->pPlayer, t.nX, t.nY, t.nGold, NonEmpty(t.sItem),
                                               t.nItemLevel, t.nQuality, NonEmpty(t.sPrefix), NonEmpty(t.sSuffix), NonEmpty(t.sUnique),
                                               NonEmpty(t.sChargedSkill), t.nChargedLevel, t.nCharges);
        if (nDone < 0)
            aStill.push_back(t);
        else if (State().bLog)
            AppendFile(State().sBase + "ModLog.txt", "  quest: kept " + t.sItem + " made at " + std::to_string(t.nX) + "," + std::to_string(t.nY) + "\r\n");
    }
    std::lock_guard<std::mutex> tGuard(QuestLock());
    auto& aKept = QuestGames()[QuestCurrentGame()].aDropsLater;
    aKept.insert(aKept.end(), aStill.begin(), aStill.end());
}
// The same for kept objects (0348)
static void QuestRetryObjects()
{
    if (!gpQuestSide || !gpQuestSide->pfnObject || !gpQuestSide->pAt)
        return;
    std::vector<QuestGame::ObjectLater> aLater;
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        if (!QuestCurrentGame().first)
            return;
        auto itGame = QuestGames().find(QuestCurrentGame());
        if (itGame == QuestGames().end() || itGame->second.aObjectsLater.empty())
            return;
        aLater.swap(itGame->second.aObjectsLater);
    }
    std::vector<QuestGame::ObjectLater> aStill;
    for (const QuestGame::ObjectLater& t : aLater)
        if (gpQuestSide->pfnObject(gpQuestSide->pGame, gpQuestSide->pAt, t.nX, t.nY, t.sObject.c_str()) < 0)
            aStill.push_back(t);
    std::lock_guard<std::mutex> tGuard(QuestLock());
    auto& aKept = QuestGames()[QuestCurrentGame()].aObjectsLater;
    aKept.insert(aKept.end(), aStill.begin(), aStill.end());
}
// The same for kept items (0345)
static void QuestRetryItems()
{
    if (!gpQuestSide || !gpQuestSide->pfnItemLay || !gpQuestSide->pAt)
        return;
    std::vector<QuestGame::ItemLater> aLater;
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        if (!QuestCurrentGame().first)
            return;
        auto itGame = QuestGames().find(QuestCurrentGame());
        if (itGame == QuestGames().end() || itGame->second.aItemsLater.empty())
            return;
        aLater.swap(itGame->second.aItemsLater);
    }
    std::vector<QuestGame::ItemLater> aStill;
    std::vector<std::pair<std::string, unsigned int>> aLaid;   // 0351
    for (const QuestGame::ItemLater& t : aLater)
    {
        const int nMade = gpQuestSide->pfnItemLay(gpQuestSide->pGame, gpQuestSide->pAt, t.nX, t.nY, (const unsigned char*)t.sBytes.data(), (int)t.sBytes.size());
        if (nMade < 0)
            aStill.push_back(t);
        else if (nMade > 0)
            aLaid.push_back(std::make_pair(t.sKey, (unsigned int)nMade));
    }
    std::lock_guard<std::mutex> tGuard(QuestLock());
    QuestGame& tGame = QuestGames()[QuestCurrentGame()];
    tGame.aItemsLater.insert(tGame.aItemsLater.end(), aStill.begin(), aStill.end());
    for (const auto& tLaid : aLaid)
        tGame.aItemsLaid[tLaid.first] = tLaid.second;
}
extern "C" int IBLIS_DropFlatInRoom(void* pGame, void* pRoom, int nX, int nY, int nItemLevel, int nGold, const char* szItem, int nQuality,
    const char* szPrefix, const char* szSuffix, const char* szUnique, const char* szChargedSkill, int nChargedLevel, int nCharges);   // D2Game ITEMS/Items.cpp
// The game side, as a room of a game fills: the kept drops on its sub-tiles made in it (0342)
extern "C" unsigned int IBLIS_ItemFromBytesInRoom(void* pG, void* pR, int nX, int nY, const unsigned char* pBytes, int nSize);   // D2Game UNIT/SUnitInactive.cpp (0345)
extern "C" int IBLIS_ObjectInRoom(void* pG, void* pR, int nX, int nY, const char* szObject);   // D2Game Unknown_0054DAC0.cpp (0348)
extern "C" int IBLIS_ModQuestDropsDue(void* pGame, int nGameId, int nX, int nY, int nWidth, int nHeight, void* pRoom)
{
    std::vector<QuestGame::DropLater> aDue;
    std::vector<QuestGame::ItemLater> aItemsDue;   // 0345
    std::vector<QuestGame::ObjectLater> aObjectsDue;   // 0348
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        auto itGame = QuestGames().find(std::make_pair((const void*)pGame, nGameId));
        if (itGame == QuestGames().end())
            return 0;
        auto& aObjects = itGame->second.aObjectsLater;
        for (size_t i = 0; i < aObjects.size(); )
        {
            if (aObjects[i].nX >= nX && aObjects[i].nY >= nY && aObjects[i].nX < nX + nWidth && aObjects[i].nY < nY + nHeight)
            {
                aObjectsDue.push_back(aObjects[i]);
                aObjects.erase(aObjects.begin() + i);
            }
            else
                ++i;
        }
        auto& aItems = itGame->second.aItemsLater;
        for (size_t i = 0; i < aItems.size(); )
        {
            if (aItems[i].nX >= nX && aItems[i].nY >= nY && aItems[i].nX < nX + nWidth && aItems[i].nY < nY + nHeight)
            {
                aItemsDue.push_back(aItems[i]);
                aItems.erase(aItems.begin() + i);
            }
            else
                ++i;
        }
    }
    int nItemsMade = 0;
    for (const QuestGame::ObjectLater& t : aObjectsDue)
    {
        const int bMade = IBLIS_ObjectInRoom(pGame, pRoom, t.nX, t.nY, t.sObject.c_str());
        nItemsMade += bMade ? 1 : 0;
        if (State().bLog)
            AppendFile(State().sBase + "ModLog.txt", "  quest: kept object " + t.sObject + (bMade ? " made" : " could not be made") + " as its room filled at "
                + std::to_string(t.nX) + "," + std::to_string(t.nY) + "\r\n");
    }
    for (const QuestGame::ItemLater& t : aItemsDue)
    {
        const unsigned int nMade = IBLIS_ItemFromBytesInRoom(pGame, pRoom, t.nX, t.nY, (const unsigned char*)t.sBytes.data(), (int)t.sBytes.size());
        nItemsMade += nMade ? 1 : 0;
        if (nMade)   // the mod asks for it by its key (QuestItemLaid, 0351)
        {
            std::lock_guard<std::mutex> tGuard(QuestLock());
            auto itGame = QuestGames().find(std::make_pair((const void*)pGame, nGameId));
            if (itGame != QuestGames().end())
                itGame->second.aItemsLaid[t.sKey] = nMade;
        }
        if (State().bLog)
            AppendFile(State().sBase + "ModLog.txt", std::string("  quest: a kept item ") + (nMade ? "laid" : "could not be laid") + " as its room filled at "
                + std::to_string(t.nX) + "," + std::to_string(t.nY) + "\r\n");
    }
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        auto itGame = QuestGames().find(std::make_pair((const void*)pGame, nGameId));
        if (itGame == QuestGames().end() || itGame->second.aDropsLater.empty())
            return nItemsMade;
        auto& aKept = itGame->second.aDropsLater;
        for (size_t i = 0; i < aKept.size(); )
        {
            if (aKept[i].nX >= nX && aKept[i].nY >= nY && aKept[i].nX < nX + nWidth && aKept[i].nY < nY + nHeight)
            {
                aDue.push_back(aKept[i]);
                aKept.erase(aKept.begin() + i);
            }
            else
                ++i;
        }
    }
    int nMade = 0;
    for (const QuestGame::DropLater& t : aDue)
    {
        const int bMade = IBLIS_DropFlatInRoom(pGame, pRoom, t.nX, t.nY, t.nItemLevel, t.nGold, NonEmpty(t.sItem), t.nQuality, NonEmpty(t.sPrefix),
                                               NonEmpty(t.sSuffix), NonEmpty(t.sUnique), NonEmpty(t.sChargedSkill), t.nChargedLevel, t.nCharges);
        nMade += bMade ? 1 : 0;
        if (State().bLog)
            AppendFile(State().sBase + "ModLog.txt", "  quest: kept " + t.sItem + (bMade ? " made" : " could not be made") + " as its room filled at "
                + std::to_string(t.nX) + "," + std::to_string(t.nY) + "\r\n");
    }
    return nMade + nItemsMade;
}
static int QuestSpawnMonster(const char* szMonster, int nSquareX, int nSquareY)
{
    if (!gpQuestSide || !szMonster || !*szMonster || !gpQuestSide->pfnSpawn)
        return 0;
    return gpQuestSide->pfnSpawn(gpQuestSide->pGame, gpQuestSide->pAt, gpQuestSide->nOriginX + 2 * nSquareX + 1,
                                 gpQuestSide->nOriginY + 2 * nSquareY + 1, szMonster);
}
static int QuestTalkTaken()
{
    if (!gpQuestSide)
        return 0;
    gbQuestTalkTaken = 1;
    return 1;
}
// For the game side, after a talk event: whether a behaviour took it.
extern "C" int IBLIS_ModQuestTalkTaken()
{
    const int bTaken = gbQuestTalkTaken;
    gbQuestTalkTaken = 0;
    return bTaken;
}
extern "C" int IBLIS_ModStringByKey(const char* szKey, const wchar_t** ppText);
static int QuestText(const char* szStringKey, const char* szSound)
{
    return QuestScroll(szStringKey, szSound, 0);
}
// Diablo's scrolling quest text (0131): where the player stands in a place with Diablo's quest box ("uiArt"
// "questTextBox", "questTextFont", "questTextFontTable"), the text scrolls there at Diablo's speed nSpeed (its text
// table's txtspd, 1 to 9; 0 for 5); elsewhere it is QuestText's talk box. The client decides, by where the player is.
static int QuestScroll(const char* szStringKey, const char* szSound, int nSpeed)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnText || !szStringKey)
        return 0;
    const wchar_t* pText = nullptr;
    const int nString = IBLIS_ModStringByKey(szStringKey, &pText);
    if (nString <= 0 || nString > 0xFFFF)
        return 0;
    int nSound = 0;
    if (szSound && *szSound)
    {
        const auto it = gaSoundByName.find(Lower(szSound));
        nSound = it != gaSoundByName.end() && it->second > 0 && it->second <= 0xFFFF ? it->second : 0;
    }
    return gpQuestSide->pfnText(gpQuestSide->pGame, gpQuestSide->pPlayer, nString, nSound, nSpeed >= 1 && nSpeed <= 9 ? nSpeed : 0);
}
// Diablo's quest log (0139): one quest's line in the event's player's log, sent to his client (event type 101): its
// name (a string key), its place among the lines (nOrder, Diablo's quest number), whether it shows (Diablo's
// QUEST_ACTIVE with _qlog), and the text a click on it replays (_qmsg: a string key, its speech, its scroll speed).
// A line is known by its name; sending it again changes it.
static int QuestLogSet(const char* szQuestKey, int nOrder, int bShown, const char* szTextKey, const char* szSound, int nSpeed)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnLog || !szQuestKey)
        return 0;
    const wchar_t* pText = nullptr;
    const int nQuest = IBLIS_ModStringByKey(szQuestKey, &pText);
    if (nQuest <= 0 || nQuest > 0xFFFF)
        return 0;
    const int nText = szTextKey && *szTextKey ? IBLIS_ModStringByKey(szTextKey, &pText) : 0;
    int nSound = 0;
    if (szSound && *szSound)
    {
        const auto it = gaSoundByName.find(Lower(szSound));
        nSound = it != gaSoundByName.end() && it->second > 0 && it->second <= 0xFFFF ? it->second : 0;
    }
    return gpQuestSide->pfnLog(gpQuestSide->pGame, gpQuestSide->pPlayer, nQuest, nOrder & 0xFF, bShown ? 1 : 0,
                               nText > 0 && nText <= 0xFFFF ? nText : 0, nSound, nSpeed >= 1 && nSpeed <= 9 ? nSpeed : 0);
}
// Entry nEntry of the mods' "questLog" lists (0511), in load order: its page and place (0 up), and its picture and title's
// string index, or the shipped quest it places. 0 past the last.
extern "C" int IBLIS_ModPanelQuest(int nEntry, int* pnAct, int* pnSlot, const char** pszShipped, const char** pszIcon, int* pnTitle)
{
    if (!State().bActive)
        return 0;
    for (const auto& pMod : State().aMods)
    {
        if (nEntry >= (int)pMod->aPanelQuests.size())
        {
            nEntry -= (int)pMod->aPanelQuests.size();
            continue;
        }
        const ModPanelQuest& tQuest = pMod->aPanelQuests[nEntry];
        const wchar_t* pText = nullptr;
        *pnAct = tQuest.nAct - 1;
        *pnSlot = tQuest.nSlot - 1;
        *pszShipped = tQuest.sShipped.empty() ? nullptr : tQuest.sShipped.c_str();
        *pszIcon = tQuest.sIcon.c_str();
        *pnTitle = tQuest.sTitle.empty() ? 0 : IBLIS_ModStringByKey(tQuest.sTitle.c_str(), &pText);
        return 1;
    }
    return 0;
}
// A mod's quest on the event's player's quest log, Diablo II's own (0511): its state, what the page says of it, and what
// the page's last message button says again
static int QuestMonsterState(int nLevelId, const char* szMonster, const char* szState, int bSet)   // 0522
{
    return gpQuestSide && gpQuestSide->pfnMonsterState && szMonster && *szMonster && szState && *szState && nLevelId > 0
        ? gpQuestSide->pfnMonsterState(gpQuestSide->pGame, nLevelId, szMonster, szState, bSet) : 0;
}
// Every object of that objects.txt Name in the event's game, now or later, rises as a player comes near (0523)
static int QuestRise(const char* szObject)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    if (!QuestCurrentGame().first || !szObject || !*szObject)
        return 0;
    if (QuestGames()[QuestCurrentGame()].aRises.insert(Lower(szObject)).second && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: " + std::string(szObject) + " is to rise\r\n");
    return 1;
}
extern "C" int IBLIS_ModRises(const void* pGame, int nGameId, const char* szObject)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    const auto it = QuestGames().find(std::make_pair(pGame, nGameId));
    return it != QuestGames().end() && it->second.aRises.count(Lower(szObject)) ? 1 : 0;
}
extern "C" int IBLIS_ModRisen(const void* pGame, int nGameId, int nX, int nY, int bSet)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    if (bSet)
        QuestGames()[std::make_pair(pGame, nGameId)].aRisen.insert(std::make_pair(nX, nY));
    const auto it = QuestGames().find(std::make_pair(pGame, nGameId));
    return it != QuestGames().end() && it->second.aRisen.count(std::make_pair(nX, nY)) ? 1 : 0;
}
// 0541
static int QuestMonsterKind()
{
    return gpQuestSide && gpQuestSide->pfnKind && gnQuestEvent == IBLIS_QUEST_KILL ? gpQuestSide->pfnKind(gpQuestSide->pAt) : 0;
}
static int QuestMonstersLeft(int nLevelId)
{
    return gpQuestSide && gpQuestSide->pfnLeft ? gpQuestSide->pfnLeft(gpQuestSide->pGame, nLevelId) : -1;
}
static int QuestTreasure(const char* szTreasureClass)
{
    return gpQuestSide && gpQuestSide->pfnTreasure && szTreasureClass && *szTreasureClass
        ? gpQuestSide->pfnTreasure(gpQuestSide->pGame, gpQuestSide->pAt, gpQuestSide->pPlayer, szTreasureClass) : 0;
}
static int QuestPanelTitle(const char* szQuest, const char* szTitleKey)
{
    const wchar_t* pText = nullptr;
    const int nTitle = szTitleKey && *szTitleKey ? IBLIS_ModStringByKey(szTitleKey, &pText) : 0;
    int nQuest = 0;
    if (nTitle > 0 && szQuest && gpQuestSide && gpQuestSide->pPlayer && gpQuestSide->pfnPanel)
        for (const auto& pMod : State().aMods)
            for (const ModPanelQuest& tQuest : pMod->aPanelQuests)
            {
                if (!tQuest.sId.empty() && tQuest.sId == szQuest)
                    return gpQuestSide->pfnPanel(gpQuestSide->pGame, gpQuestSide->pPlayer, nQuest, 4, nTitle & 0xFFFF, 0, 0, 0);
                ++nQuest;
            }
    return 0;
}
static int QuestStateRead(int nQuest, int nState)   // 0517
{
    return gpQuestSide && gpQuestSide->pPlayer && gpQuestSide->pfnState && nQuest >= 0 && nQuest <= 40 && nState >= 0 && nState <= 15
        ? gpQuestSide->pfnState(gpQuestSide->pGame, gpQuestSide->pPlayer, nQuest, nState) : 0;
}
static int QuestPanelSet(const char* szQuest, int nState, const char* szTextKey, const char* szLastKey, const char* szLastSound, int bTell)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnPanel || !szQuest || nState < 0 || nState > 3)
        return 0;
    int nQuest = 0;
    for (const auto& pMod : State().aMods)
        for (const ModPanelQuest& tQuest : pMod->aPanelQuests)
        {
            if ((tQuest.sId.empty() ? tQuest.sShipped : tQuest.sId) != szQuest)   // a shipped one by its picture (0521)
            {
                ++nQuest;
                continue;
            }
            const wchar_t* pText = nullptr;
            const int nText = szTextKey && *szTextKey ? IBLIS_ModStringByKey(szTextKey, &pText) : 0;
            const int nLast = szLastKey && *szLastKey ? IBLIS_ModStringByKey(szLastKey, &pText) : 0;
            const auto it = szLastSound ? gaSoundByName.find(Lower(szLastSound)) : gaSoundByName.end();
            if (State().bLog)
                AppendFile(State().sBase + "ModLog.txt", std::string("  quest log: ") + szQuest + " state " + std::to_string(nState)
                    + (szTextKey ? std::string(", ") + szTextKey : std::string()) + "\r\n");
            return gpQuestSide->pfnPanel(gpQuestSide->pGame, gpQuestSide->pPlayer, nQuest, nState, nText & 0xFFFF, nLast & 0xFFFF,
                                         it != gaSoundByName.end() ? it->second & 0xFFFF : 0, bTell ? 1 : 0);
        }
    return 0;
}
static int QuestSound(const char* szSound)
{
    if (!gpQuestSide || !szSound || !gpQuestSide->pPlayer || !gpQuestSide->pfnSound)
        return 0;
    const auto it = gaSoundByName.find(Lower(szSound));   // sounds.txt as the client loaded it
    return it != gaSoundByName.end() && it->second > 0 ? gpQuestSide->pfnSound(gpQuestSide->pGame, gpQuestSide->pPlayer, it->second) : 0;
}
// A quest's character leaves (engine/patches/0510): from a quest.event behaviour, every NpcStationary character of
// monstats Id szMonster in level nLevelId of the event's game goes as 1.14d's Izual's spirit does: after nFrames (25 a second), once nobody
// is talking with him, he plays his death mode, his art's own fading, and the level's players hear szSound (or null)
static int QuestMonsterLeave(int nLevelId, const char* szMonster, const char* szSound, int nFrames)
{
    if (!szMonster || !*szMonster || nLevelId <= 0 || !gpQuestSide || !gpQuestSide->pfnLeave)
        return 0;
    const auto it = szSound ? gaSoundByName.find(Lower(szSound)) : gaSoundByName.end();
    const int nGoing = gpQuestSide->pfnLeave(gpQuestSide->pGame, nLevelId, szMonster, it != gaSoundByName.end() ? it->second : 0, nFrames);
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: level " + std::to_string(nLevelId) + "'s " + szMonster + ": "
            + std::to_string(nGoing) + " to leave\r\n");
    return nGoing;
}
// QuestSound after nTicks of Diablo's game ticks (50 ms; 1 to 0xFFFF), as Diablo's sfxdelay (0344): the client holds it.
static int QuestSoundLater(const char* szSound, int nTicks)
{
    if (nTicks <= 0)
        return QuestSound(szSound);
    if (!gpQuestSide || !szSound || !gpQuestSide->pPlayer || !gpQuestSide->pfnSound)
        return 0;
    const auto it = gaSoundByName.find(Lower(szSound));
    if (it == gaSoundByName.end() || it->second <= 0 || it->second > 0xFFFF)
        return 0;
    const int nLater = nTicks > 0xFFFF ? 0xFFFF : nTicks;
    return gpQuestSide->pfnSound(gpQuestSide->pGame, gpQuestSide->pPlayer, it->second | (nLater << 16));
}

// A ground item kept by a mod between games (0345), as Hellfire keeps the Cornerstone's item in the registry for every
// character (CornerstoneSave, CornerstoneLoad): "<key>.item" in the folder of the last character loaded (the save
// folder), its bytes as an inactive room keeps them; nItemId 0 keeps that there is none. QuestItemLay makes the kept
// item on a square of the event's level, at once or when its room fills, and returns its unit id (made now), 1 (kept
// for its room) or 0 (none kept).
namespace { bool WriteDiskFile(const std::string& sPath, const std::string& sText); }
static std::string& ItemSaveFolder()
{
    static std::string sFolder;
    return sFolder;
}
static std::string KeptItemFile(const char* szKey)
{
    std::string sName;
    for (const char* p = szKey; p && *p && sName.size() < 64; ++p)
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.')
            sName += *p;
    if (sName.empty() || sName[0] == '.')
        return "";
    const std::string& sFolder = ItemSaveFolder();
    return (sFolder.empty() ? State().sBase + "Save\\" : sFolder) + sName + ".item";
}
static int QuestItemKeep(const char* szKey, unsigned int nItemId)
{
    const std::string sFile = KeptItemFile(szKey);
    if (sFile.empty() || !gpQuestSide)
        return 0;
    std::string sBytes;
    if (nItemId)
    {
        if (!gpQuestSide->pfnItemBytes)
            return 0;
        unsigned char aBytes[4096];
        const int nSize = gpQuestSide->pfnItemBytes(gpQuestSide->pGame, nItemId, aBytes, sizeof(aBytes));
        if (nSize <= 0 || nSize > (int)sizeof(aBytes))
            return 0;
        sBytes.assign((const char*)aBytes, nSize);
    }
    const bool bWritten = WriteDiskFile(sFile, sBytes);
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: " + sFile + (bWritten ? " kept: " : " not written: ") + std::to_string(sBytes.size())
            + " bytes\r\n");
    return bWritten ? 1 : 0;
}
static int QuestItemLay(const char* szKey, int nSquareX, int nSquareY)
{
    const std::string sFile = KeptItemFile(szKey);
    if (sFile.empty() || !gpQuestSide || !gpQuestSide->pfnItemLay)
        return 0;
    const std::string sBytes = ReadDiskFile(sFile);
    if (sBytes.empty() || sBytes.size() > 4096)
        return 0;
    const int nX = gpQuestSide->nOriginX + 2 * nSquareX + 1, nY = gpQuestSide->nOriginY + 2 * nSquareY + 1;
    const int nMade = gpQuestSide->pfnItemLay(gpQuestSide->pGame, gpQuestSide->pAt, nX, nY, (const unsigned char*)sBytes.data(), (int)sBytes.size());
    if (nMade >= 0)
    {
        if (State().bLog)
            AppendFile(State().sBase + "ModLog.txt", "  quest: " + sFile + (nMade ? " laid at " : " could not be laid at ") + std::to_string(nX)
                + "," + std::to_string(nY) + "\r\n");
        if (nMade > 0)
        {
            std::lock_guard<std::mutex> tGuard(QuestLock());
            if (QuestCurrentGame().first)
                QuestGames()[QuestCurrentGame()].aItemsLaid[szKey] = (unsigned int)nMade;   // 0351
        }
        return nMade;
    }
    std::lock_guard<std::mutex> tGuard(QuestLock());
    if (!QuestCurrentGame().first)
        return 0;
    QuestGames()[QuestCurrentGame()].aItemsLater.push_back({ nX, nY, sBytes, szKey });
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: " + sFile + " kept for sub-tile " + std::to_string(nX) + "," + std::to_string(nY)
            + ", out of play\r\n");
    return 1;
}

// The unit id the item kept as szKey was made as in the event's game by QuestItemLay, at once or as its room filled,
// 0 while it is not made (0351): D2 lays an item on the nearest free sub-tile, so a mod knows it by its unit, not where
// it lies
static unsigned int QuestItemLaid(const char* szKey)
{
    if (!szKey)
        return 0;
    std::lock_guard<std::mutex> tGuard(QuestLock());
    if (!QuestCurrentGame().first)
        return 0;
    auto itGame = QuestGames().find(QuestCurrentGame());
    if (itGame == QuestGames().end())
        return 0;
    auto itLaid = itGame->second.aItemsLaid.find(szKey);
    return itLaid == itGame->second.aItemsLaid.end() ? 0 : itLaid->second;
}

// A quest's missile (0346): a missiles.txt row made by the game on a Diablo I square of the event's level (its middle
// sub-tile), still, owned by the event's player or else its unit (Hellfire's Rune Bomb explosions at the Hive)
static int QuestMissile(const char* szMissile, int nSquareX, int nSquareY)
{
    if (!gpQuestSide || !gpQuestSide->pfnMissile || !szMissile || !*szMissile)
        return 0;
    void* pOwner = gpQuestSide->pPlayer ? gpQuestSide->pPlayer : gpQuestSide->pAt;
    return gpQuestSide->pfnMissile(gpQuestSide->pGame, pOwner, Lower(szMissile).c_str(), gpQuestSide->nOriginX + 2 * nSquareX + 1,
                                   gpQuestSide->nOriginY + 2 * nSquareY + 1);
}

// A mod's picture over the event's player's view until he clicks or presses a key (0347): a "uiArt" key starting
// "picture", at most 15 characters (Hellfire's Cathedral Map, doom_init)
static int QuestPicture(const char* szKey)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnPicture || !szKey || strncmp(szKey, "picture", 7) != 0 || strlen(szKey) > 15)
        return 0;
    return gpQuestSide->pfnPicture(gpQuestSide->pGame, gpQuestSide->pPlayer, szKey);
}

// A quest's object (0348): an objects.txt Name made on a Diablo I square of the event's level (its middle sub-tile), at
// once or when that square's room fills (Diablo's ObjChangeMap adding the doors and lights of the part it opens)
static int QuestObjectAdd(const char* szObject, int nSquareX, int nSquareY)
{
    if (!gpQuestSide || !gpQuestSide->pfnObject || !szObject || !*szObject)
        return 0;
    const int nX = gpQuestSide->nOriginX + 2 * nSquareX + 1, nY = gpQuestSide->nOriginY + 2 * nSquareY + 1;
    const int nMade = gpQuestSide->pfnObject(gpQuestSide->pGame, gpQuestSide->pAt, nX, nY, szObject);
    if (nMade >= 0)
        return nMade;
    std::lock_guard<std::mutex> tGuard(QuestLock());
    if (!QuestCurrentGame().first)
        return 0;
    QuestGames()[QuestCurrentGame()].aObjectsLater.push_back({ nX, nY, szObject });
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", std::string("  quest: object ") + szObject + " kept for sub-tile " + std::to_string(nX) + ","
            + std::to_string(nY) + ", out of play\r\n");
    return 1;
}

// A monster's stand-in in a game (engine/patches/0140): from a quest.event behaviour, every monster of monstats Id szFrom
// in level nLevelId of the event's game becomes szTo where it stands, now and whenever that level's rooms are filled
// later in the game (szTo null or "": as before). Diablo's towners change so (the Wounded Townsman becomes the Slain
// Townsman). For the game, not a player: in a game with several players it is the first one's doing.
static int QuestMonsterSwap(int nLevelId, const char* szFrom, const char* szTo)
{
    if (!szFrom || !*szFrom || nLevelId <= 0)
        return 0;
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        if (!QuestCurrentGame().first)
            return 0;
        QuestGame& tGame = QuestGames()[QuestCurrentGame()];
        const auto tKey = std::make_pair(nLevelId, Lower(szFrom));
        if (szTo && *szTo)
            tGame.aSwaps[tKey] = szTo;
        else
            tGame.aSwaps.erase(tKey);
    }
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: level " + std::to_string(nLevelId) + "'s " + szFrom + " becomes "
            + (szTo && *szTo ? szTo : "itself again") + "\r\n");
    if (szTo && *szTo && gpQuestSide && gpQuestSide->pfnSwap)
        gpQuestSide->pfnSwap(gpQuestSide->pGame, nLevelId, szFrom, szTo);
    return 1;
}
// A quest's monster taken out of a level of its game (engine/patches/0343): from a quest.event behaviour, every monster of
// monstats Id szMonster in level nLevelId of the event's game goes, unseen and with nothing dropped, now and whenever
// that level's rooms are filled later in the game (a swap to none), as Diablo's InitTowners leaves Lester out once he has
// given his reward. QuestMonsterSwap with szFrom puts it back.
static int QuestMonsterRemove(int nLevelId, const char* szMonster)
{
    if (!szMonster || !*szMonster || nLevelId <= 0)
        return 0;
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        if (!QuestCurrentGame().first)
            return 0;
        QuestGames()[QuestCurrentGame()].aSwaps[std::make_pair(nLevelId, Lower(szMonster))] = "";
    }
    const int nGone = gpQuestSide && gpQuestSide->pfnSwap ? gpQuestSide->pfnSwap(gpQuestSide->pGame, nLevelId, szMonster, "") : 0;
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: level " + std::to_string(nLevelId) + "'s " + szMonster + " taken out ("
            + std::to_string(nGone) + " there now)\r\n");
    return 1;
}
// A quest's monster laid to rest (engine/patches/0335): from a quest.event behaviour, every monster of monstats Id
// szMonster in level nLevelId of the event's game dies where it stands, with no killer; its treasure drops when bDrop
static int QuestMonsterKill(int nLevelId, const char* szMonster, int bDrop)
{
    if (!szMonster || !*szMonster || nLevelId <= 0 || !gpQuestSide || !gpQuestSide->pfnKill)
        return 0;
    const int nDied = gpQuestSide->pfnKill(gpQuestSide->pGame, nLevelId, szMonster, bDrop);
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: level " + std::to_string(nLevelId) + "'s " + szMonster + ": "
            + std::to_string(nDied) + " laid to rest\r\n");
    return nDied;
}
// A quest's change to a monster's stat (engine/patches/0340): from a quest.event behaviour, every living monster of
// monstats Id szMonster in level nLevelId of the event's game has its base stat nStat set, raised, scaled or copied
// (IBLIS_STAT_SET, _ADD, _PERCENT, _COPY), as Diablo's monster_some_crypt weakens Na-Krul
static int QuestMonsterStat(int nLevelId, const char* szMonster, int nStat, int nValue, int nOp)
{
    if (!szMonster || !*szMonster || nLevelId <= 0 || !gpQuestSide || !gpQuestSide->pfnStat)
        return 0;
    const int nChanged = gpQuestSide->pfnStat(gpQuestSide->pGame, nLevelId, szMonster, nStat, nValue, nOp);
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: level " + std::to_string(nLevelId) + "'s " + szMonster + ": stat "
            + std::to_string(nStat) + " op " + std::to_string(nOp) + " " + std::to_string(nValue) + " on " + std::to_string(nChanged) + "\r\n");
    return nChanged;
}
// A quest item used up where it is dropped (engine/patches/0337): from a quest.event behaviour for a drop, the dropped
// item goes from the ground once the event is done (D2Game ITEMS/ItemMode.cpp asks IBLIS_ModQuestItemRemoved), as
// Diablo's InvPutItem places nothing for the Rune Bomb at the Hive's entrance
static int QuestItemRemove()
{
    if (!gpQuestSide || gnQuestEvent != IBLIS_QUEST_DROP)
        return 0;
    gbQuestItemRemove = 1;
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: the dropped item goes\r\n");
    return 1;
}
// For the game side, after a drop event: whether a behaviour asked for the item to go.
extern "C" int IBLIS_ModQuestItemRemoved()
{
    const int bRemove = gbQuestItemRemove;
    gbQuestItemRemove = 0;
    return bRemove;
}
static int QuestSquares(int nLevelId, const char* szSet, int bIn)
{
    const int nSet = IBLIS_ModD1SquareSetIndex(nLevelId, szSet);
    if (!gpQuestSide || !gpQuestSide->pfnSquares || nSet < 0)
        return 0;
    return gpQuestSide->pfnSquares(gpQuestSide->pGame, nLevelId, nSet, bIn ? 1 : 0) ? 1 : 0;
}
// Diablo's store box for the event's player (0154): the lines go one message each, then the show
static int QuestMenuLine(int nRow, const char* szKey, int nX, int nFlags, int nValue)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnMenu || nRow < 0 || nRow > 23)
        return 0;
    const wchar_t* pText = nullptr;
    const int nString = szKey && *szKey ? IBLIS_ModStringByKey(szKey, &pText) : 0;
    return gpQuestSide->pfnMenu(gpQuestSide->pGame, gpQuestSide->pPlayer, 0, nRow, nString > 0 && nString <= 0xFFFF ? nString : 0,
                                (nFlags & 0xFF) | ((nX & 0xFF) << 8), nValue);
}
static int QuestMenuShow(int nMenu, int bBig, int nSelected)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnMenu)
        return 0;
    return gpQuestSide->pfnMenu(gpQuestSide->pGame, gpQuestSide->pPlayer, 1, nMenu & 0xFFFF, bBig ? 1 : 0, nSelected, 0);
}
// a row with its own text (0180): the row as QuestMenuLine sends it with no string, then its text
static int QuestMenuText(int nRow, const char* szText, int nX, int nFlags, int nValue)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnMenu || !gpQuestSide->pfnMenuText || nRow < 0 || nRow > 23)
        return 0;
    gpQuestSide->pfnMenu(gpQuestSide->pGame, gpQuestSide->pPlayer, 0, nRow, 0, (nFlags & 0xFF) | ((nX & 0xFF) << 8), nValue);
    return gpQuestSide->pfnMenuText(gpQuestSide->pGame, gpQuestSide->pPlayer, nRow, szText ? szText : "");
}
static int QuestMenuScroll(int nUpRow, int nDownRow, int nFirst, int nCount)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnMenu || nUpRow < 0 || nDownRow > 23 || nFirst < 0 || nCount < 0)
        return 0;
    return gpQuestSide->pfnMenu(gpQuestSide->pGame, gpQuestSide->pPlayer, 3, nUpRow, nDownRow, nFirst & 0xFFFF, nCount & 0xFFFF);
}
// an item put in the event's player's inventory (0181)
static int QuestGiveItem(const IblisGiveItem* pItem)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnGiveItem || !pItem || pItem->nSize < (int)sizeof(IblisGiveItem)
        || !pItem->szItem)
        return 0;
    int aRolls[6];
    for (int i = 0; i < 3; ++i)
    {
        aRolls[i] = pItem->aPrefixRoll[i];
        aRolls[3 + i] = pItem->aSuffixRoll[i];
    }
    const int* pRolls = aRolls;   // a roll of min 0 and max 0 keeps the game's own (Items.cpp)
    const int bDone = gpQuestSide->pfnGiveItem(gpQuestSide->pGame, gpQuestSide->pPlayer, pItem->szItem, pItem->nItemLevel, pItem->nQuality,
                                               pItem->szPrefix, pItem->szSuffix, pRolls, pItem->bIdentified ? 1 : 0, pItem->szChargedSkill,
                                               pItem->nChargedLevel, pItem->nCharges, pItem->nMaxCharges);
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", std::string("  quest: item ") + pItem->szItem + " given" + (bDone ? "" : ": no room") + "\r\n");
    return bDone;
}
static int QuestMenuClose()
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnMenu)
        return 0;
    return gpQuestSide->pfnMenu(gpQuestSide->pGame, gpQuestSide->pPlayer, 2, 0, 0, 0, 0);
}
static int QuestPlayerItem(const char* szCode, int bTake)
{
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnItem || !szCode || !*szCode)
        return 0;
    const int nCount = gpQuestSide->pfnItem(gpQuestSide->pGame, gpQuestSide->pPlayer, szCode, bTake ? 1 : 0);
    if (bTake && nCount && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", std::string("  quest: an item ") + szCode + " taken from the player\r\n");
    return nCount;
}
// The mods' cinematics (0169), numbered from 1 in load order, then in each manifest's order
static int ModCinematicIndex(const char* szName)
{
    int nIndex = 0;
    for (const auto& pMod : State().aMods)
        for (const auto& tCinematic : pMod->aCinematics)
        {
            ++nIndex;
            if (szName && tCinematic.first == szName)
                return nIndex;
        }
    return 0;
}
extern "C" const char* IBLIS_ModCinematicMovie(int nCinematic, int nMovie)
{
    int nIndex = 0;
    for (const auto& pMod : State().aMods)
        for (const auto& tCinematic : pMod->aCinematics)
            if (++nIndex == nCinematic)
                return nMovie >= 0 && nMovie < static_cast<int>(tCinematic.second.size()) ? tCinematic.second[nMovie].c_str() : nullptr;
    return nullptr;
}
// The main menu's cinematics tab of a mod's own (0171): the first mod in load order with "cinematicsTab"; its label,
// and the cinematics with a "title" on it, in its manifest's order (nSlot from 0): the cinematic's number (as
// IBLIS_ModCinematicMovie takes it) and its title, or 0 past the last.
static const Mod* CinematicsTabMod()
{
    for (const auto& pMod : State().aMods)
        if (!pMod->sCinematicsTab.empty())
            return pMod.get();
    return nullptr;
}
extern "C" int IBLIS_ModCinematicsTab(const wchar_t** ppLabel)
{
    const Mod* pTab = CinematicsTabMod();
    if (!pTab)
        return 0;
    static const wchar_t wszNone[] = { 0 };
    if (!IBLIS_ModStringByKey(pTab->sCinematicsTab.c_str(), ppLabel))
        *ppLabel = wszNone;
    return 1;
}
extern "C" int IBLIS_ModMenuCinematic(int nSlot, const wchar_t** ppTitle)
{
    const Mod* pTab = CinematicsTabMod();
    if (!pTab || nSlot < 0)
        return 0;
    int nIndex = 0;
    for (const auto& pMod : State().aMods)
    {
        for (size_t i = 0; i < pMod->aCinematics.size(); ++i)
        {
            ++nIndex;
            if (pMod.get() != pTab || pMod->aCinematicTitles[i].empty() || nSlot--)
                continue;
            static const wchar_t wszNone[] = { 0 };
            if (!IBLIS_ModStringByKey(pMod->aCinematicTitles[i].c_str(), ppTitle))
                *ppTitle = wszNone;
            return nIndex;
        }
    }
    return 0;
}
static int QuestCinematic(const char* szName, int bLeave)
{
    const int nCinematic = ModCinematicIndex(szName);
    if (!gpQuestSide || !gpQuestSide->pPlayer || !gpQuestSide->pfnCinematic || !nCinematic)
        return 0;
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", std::string("  quest: cinematic ") + szName + (bLeave ? ", then the game left" : "") + "\r\n");
    return gpQuestSide->pfnCinematic(gpQuestSide->pGame, gpQuestSide->pPlayer, nCinematic, bLeave ? 1 : 0);
}
static int QuestEnding(int nSquareX, int nSquareY, int nTicks, const char* szCinematic)
{
    const int nCinematic = szCinematic ? ModCinematicIndex(szCinematic) : 0;
    if (!gpQuestSide || !gpQuestSide->pAt || !gpQuestSide->pfnEnding || !nCinematic || nTicks < 0)
        return 0;
    const int nDone = gpQuestSide->pfnEnding(gpQuestSide->pGame, gpQuestSide->pAt, gpQuestSide->nOriginX + 2 * nSquareX + 1,
                                             gpQuestSide->nOriginY + 2 * nSquareY + 1, nTicks, nCinematic);
    if (State().bLog && nDone)
        AppendFile(State().sBase + "ModLog.txt", "  quest: the ending, " + std::to_string(nDone - 1) + " other monsters died; after "
            + std::to_string(nTicks) + " ticks the cinematic " + szCinematic + "\r\n");
    return nDone;
}
static int QuestLevelSquare(int nLevelId, int nSquareX, int nSquareY, int nPillar, int nSol)
{
    if (!gpQuestSide || !gpQuestSide->pfnLevelSquare || nLevelId <= 136)
        return 0;
    const int bDone = gpQuestSide->pfnLevelSquare(gpQuestSide->pGame, gpQuestSide->pAt, nLevelId, nSquareX, nSquareY, nPillar & 0xFFFF, nSol & 0xFF) ? 1 : 0;
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  quest: level " + std::to_string(nLevelId) + " square " + std::to_string(nSquareX) + ","
            + std::to_string(nSquareY) + (bDone ? " takes pillar " + std::to_string(nPillar & 0xFFFF) + ", SOL " + std::to_string(nSol & 0xFF) : std::string(": no such square")) + "\r\n");
    return bDone;
}
// The game side: the monstats Id a monster of szMonster planned for level nLevelId stands as in a game (itself if none)
extern "C" const char* IBLIS_ModMonsterSwapIn(const void* pGame, int nGameId, int nLevelId, const char* szMonster)
{
    if (!szMonster)
        return szMonster;
    std::lock_guard<std::mutex> tGuard(QuestLock());
    auto itGame = QuestGames().find(std::make_pair(pGame, nGameId));
    if (itGame == QuestGames().end() || itGame->second.aSwaps.empty())
        return szMonster;
    auto itSwap = itGame->second.aSwaps.find(std::make_pair(nLevelId, Lower(szMonster)));
    return itSwap == itGame->second.aSwaps.end() ? szMonster : itSwap->second.c_str();
}

// For the game side: an exit's target in a game (its quest changes first, then the manifest), whether a place's way in
// is open in a game, and the count of a game's changes.
extern "C" int IBLIS_ModD1ExitTarget(int nLevelId, int nExit);
extern "C" int IBLIS_ModD1ExitTargetIn(const void* pGame, int nGameId, int nLevelId, int nExit)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    auto itGame = QuestGames().find(std::make_pair(pGame, nGameId));
    if (itGame != QuestGames().end())
    {
        auto itExit = itGame->second.aExits.find(std::make_pair(nLevelId, nExit));
        if (itExit != itGame->second.aExits.end())
            return itExit->second;
    }
    return IBLIS_ModD1ExitTarget(nLevelId, nExit);
}
extern "C" int IBLIS_ModWayInOpenIn(const void* pGame, int nGameId, int nPlaceLevelId)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    auto itGame = QuestGames().find(std::make_pair(pGame, nGameId));
    if (itGame != QuestGames().end())
    {
        auto itWay = itGame->second.aWaysIn.find(nPlaceLevelId);
        if (itWay != itGame->second.aWaysIn.end())
            return itWay->second;
    }
    const ModPlace* pPlace = PlaceOfLevel(nPlaceLevelId);
    return pPlace && !pPlace->bFromShut;
}
extern "C" int IBLIS_ModQuestGeneration(const void* pGame, int nGameId)
{
    std::lock_guard<std::mutex> tGuard(QuestLock());
    auto itGame = QuestGames().find(std::make_pair(pGame, nGameId));
    return itGame == QuestGames().end() ? 0 : itGame->second.nGeneration;
}
// A game ended: its quest changes go (D2Game/GAME/Game.cpp; 0118).
// The Def of lvlprest.txt's row szName, for "mazePieces" and "fixtures"
static int PresetByName(const Mod& tMod, const char* szKey, const std::string& sName)
{
    const auto it = gaPresetIds.find(Lower(sName));
    if (it == gaPresetIds.end())
        Fail("The mod \"" + tMod.sId + "\": \"" + szKey + "\": lvlprest.txt has no row \"" + sName + "\".");
    return it->second;
}

// The nIndex-th piece the mods add to maze nLevelId ("mazePieces"; engine/patches/0514): 1 with its lvlprest.txt Def, the side of
// a room it goes on (0 west, 1 north, 2 east, 3 south) and whether it is the level's way out; 0 past the last
extern "C" int IBLIS_ModMazePiece(int nLevelId, int nIndex, int* pnPiece, int* pnSide, int* pbFar)
{
    if (!State().bActive)
        return 0;
    for (const auto& pMod : State().aMods)
        for (const ModMazePiece& tPiece : pMod->aMazePieces)
            if (LevelIdByName(tPiece.sLevel) == nLevelId && nIndex-- == 0)
            {
                *pnPiece = PresetByName(*pMod, "mazePieces", tPiece.sPiece);
                *pnSide = tPiece.nSide;
                *pbFar = tPiece.bWayIn ? 2 : tPiece.bFar;
                return 1;
            }
    return 0;
}

// The Def of the room a mod's maze nLevelId has for its sides ("mazeRooms"; engine/patches/0518): nSides as 1.14d adds them
// up, 1 west, 2 east, 4 south, 8 north; 0 for a maze with Diablo II's own rooms
extern "C" int IBLIS_ModMazeRoom(int nLevelId, int nSides)
{
    static const char* const aszSides[16] = { "", "W", "E", "EW", "S", "SW", "SE", "SEW", "N", "NW", "NE", "NEW", "NS", "NSW", "NSE", "NSEW" };
    if (!State().bActive || nSides < 1 || nSides > 15)
        return 0;
    for (const auto& pMod : State().aMods)
        for (const ModMazeRooms& tRooms : pMod->aMazeRooms)
            if (LevelIdByName(tRooms.sLevel) == nLevelId)
                return PresetByName(*pMod, "mazeRooms", tRooms.sRooms + aszSides[nSides]);
    return 0;
}

// The nRow-th level on the waypoint panel's page of act nAct, 0 first ("waypoints"; engine/patches/0524): its id, 0 past the last,
// -1 where no mod says and the page is Diablo II's own
extern "C" int IBLIS_ModWaypoint(int nAct, int nRow)
{
    if (!State().bActive)
        return -1;
    for (const auto& pMod : State().aMods)
        if (!pMod->aWaypoints.empty() && pMod->nWaypointAct == nAct)
        {
            if (nRow >= (int)pMod->aWaypoints.size())
                return 0;
            const int nLevelId = LevelIdByName(pMod->aWaypoints[nRow]);
            if (nLevelId <= 0)
                Fail("The mod \"" + pMod->sId + "\": \"waypoints\" names no level, " + pMod->aWaypoints[nRow] + ".");
            return nLevelId;
        }
    return -1;
}

// The level Diablo waits in ("diabloIn"; engine/patches/0520), 0 for the Chaos Sanctuary
extern "C" int IBLIS_ModDiabloLevel(void)
{
    if (!State().bActive)
        return 0;
    for (const auto& pMod : State().aMods)
        if (!pMod->sDiabloIn.empty())
        {
            const int nLevelId = LevelIdByName(pMod->sDiabloIn);
            if (nLevelId <= 0)
                Fail("The mod \"" + pMod->sId + "\": \"diabloIn\" names no level, " + pMod->sDiabloIn + ".");
            return nLevelId;
        }
    return 0;
}

// The code of the soulstone Diablo drops ("diabloStone"; engine/patches/0521) as the item tables keep it, 0 without one
extern "C" unsigned int IBLIS_ModDiabloStone(void)
{
    if (!State().bActive)
        return 0;
    for (const auto& pMod : State().aMods)
        if (!pMod->sDiabloStone.empty())
        {
            unsigned int nCode = 0;
            for (size_t i = 0; i < 4; ++i)
                nCode |= (unsigned int)(unsigned char)(i < pMod->sDiabloStone.size() ? pMod->sDiabloStone[i] : ' ') << (8 * i);
            return nCode;
        }
    return 0;
}

// The Def of the nThen-th piece past that one ("then"; engine/patches/0516), 0 past the last
extern "C" int IBLIS_ModMazePieceThen(int nLevelId, int nIndex, int nThen)
{
    if (!State().bActive)
        return 0;
    for (const auto& pMod : State().aMods)
        for (const ModMazePiece& tPiece : pMod->aMazePieces)
            if (LevelIdByName(tPiece.sLevel) == nLevelId && nIndex-- == 0)
                return nThen < (int)tPiece.aThen.size() ? PresetByName(*pMod, "mazePieces", tPiece.aThen[nThen]) : 0;
    return 0;
}

// The blank piece laid round the rooms of maze nLevelId (a mod's "fill"), or 0
extern "C" int IBLIS_ModMazeFill(int nLevelId)
{
    if (State().bActive)
        for (const auto& pMod : State().aMods)
            for (const ModMazePiece& tPiece : pMod->aMazePieces)
                if (tPiece.nFill && LevelIdByName(tPiece.sLevel) == nLevelId)
                    return tPiece.nFill;
    if (State().bActive)
        for (const auto& pMod : State().aMods)
            for (const ModMazeRooms& tRooms : pMod->aMazeRooms)   // 0518
                if (tRooms.nFill && LevelIdByName(tRooms.sLevel) == nLevelId)
                    return tRooms.nFill;
    return 0;
}

// Insets (engine/patches/0512; docs/MODDING.md, "Insets"): the levels the mods set inside others. The map's code asks for them
// room by room, so they are worked out once, when the levels' names are known.
struct IblisInset   // the same as the struct in x64/tree/Source/Include/IblisInset.h
{
    int nLevel, nIn;
    int nX, nY;
    int nWide, nHigh;
    const unsigned char* pCells;
    const int* pnPieces;
    int nGateX, nGateY;
    const int* pnPlaza;
    int nPlaza;
    int nRuins;
    int bNoLava;
    int nKeepX, nKeepY, nKeepR;
    const int* pnEarth;
    int nEarth;
    const int* pnWalls;
    int nWalls;
    const int* pnFloors;
    int nFloors;
    unsigned int dwOuterSets, dwInnerSets;
};
extern "C" const IblisInset* IBLIS_ModInset(int nIndex)
{
    static bool s_bRead = false;
    static std::vector<IblisInset> s_aInsets;
    if (!s_bRead)
    {
        if (!State().bActive)
            return nullptr;
        s_bRead = true;
        for (const auto& pMod : State().aMods)
            for (const ModInset& tMod : pMod->aInsets)
            {
                IblisInset tInset = {};
                tInset.nLevel = LevelIdByName(tMod.sLevel);
                tInset.nIn = LevelIdByName(tMod.sIn);
                if (tInset.nLevel != 108 || tInset.nIn < 104 || tInset.nIn > 106)
                    Fail("The mod \"" + pMod->sId + "\": \"insets\": only the Chaos Sanctuary (Act 4 - Diablo 1) can stand inside another level, one of Act 4 - Mesa 1 to 3.");
                for (const IblisInset& tOther : s_aInsets)
                    if (tOther.nLevel == tInset.nLevel)
                        Fail("The mod \"" + pMod->sId + "\": \"insets\": \"" + tMod.sLevel + "\" stands inside another level already.");
                tInset.nX = tMod.nX;
                tInset.nY = tMod.nY;
                tInset.nWide = tMod.nWide;
                tInset.nHigh = tMod.nHigh;
                tInset.pCells = tMod.aCells.data();
                tInset.pnPieces = tMod.aPieces.data();
                tInset.nGateX = tMod.nGateX;
                tInset.nGateY = tMod.nGateY;
                tInset.pnPlaza = tMod.aPlaza.data();
                tInset.nPlaza = (int)tMod.aPlaza.size() / 2;
                tInset.nRuins = tMod.nRuins;
                tInset.bNoLava = tMod.bNoLava;
                tInset.nKeepX = tMod.aKeep[0];
                tInset.nKeepY = tMod.aKeep[1];
                tInset.nKeepR = tMod.aKeep[2];
                tInset.pnEarth = tMod.aEarth.data();
                tInset.nEarth = (int)tMod.aEarth.size() / 4;
                tInset.pnWalls = tMod.aWalls.data();
                tInset.nWalls = (int)tMod.aWalls.size() / 5;
                tInset.pnFloors = tMod.aFloors.data();
                tInset.nFloors = (int)tMod.aFloors.size() / 4;
                tInset.dwOuterSets = (unsigned)tMod.nOuterSets;
                tInset.dwInnerSets = (unsigned)tMod.nInnerSets;
                s_aInsets.push_back(tInset);
            }
    }
    return nIndex < (int)s_aInsets.size() ? &s_aInsets[nIndex] : nullptr;
}

// Fixtures (engine/patches/0500; docs/MODDING.md, "Fixtures"): what the mods put in Diablo II's own levels. The game side
// (D2Game/Unknown_0054DAC0.cpp) walks a level's fixtures as each of its rooms fills, finds whether one stands in that room,
// and takes it, once a game.
struct IblisFixtureSide   // the same as the struct there
{
    const char* szId;
    const int* pnPieces;
    int nPieces, nNth, nX, nY;
    const char* szObject;
    const char* szMonster;
    const char* szGuard;
    const char* szGuardSuper;
    int nGuards, nPacks;
    const char* szState;   // 0509
    int bFarthest;
    int nNear;             // 0513
    int bExact;            // 0523
    const int* pnAt;       // 0540
    int nAt;
};
static const ModFixture* FixtureAt(int nFixture, const Mod** ppMod)
{
    for (const auto& pMod : State().aMods)
    {
        if (nFixture < (int)pMod->aFixtures.size())
        {
            *ppMod = pMod.get();
            return &pMod->aFixtures[nFixture];
        }
        nFixture -= (int)pMod->aFixtures.size();
    }
    return nullptr;
}
// Fixture nFixture (0 up, over every mod): 1 and what it is when it belongs to level nLevelId and isn't put in this game
// yet, 0 when it is another level's or done, -1 past the last
extern "C" int IBLIS_ModFixture(const void* pGame, int nGameId, int nLevelId, int nFixture, void* pOut)
{
    const Mod* pMod = nullptr;
    const ModFixture* pFixture = State().bActive ? FixtureAt(nFixture, &pMod) : nullptr;
    if (!pFixture)
        return -1;
    if (LevelIdByName(pFixture->sLevel) != nLevelId)
        return 0;
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        const auto itGame = QuestGames().find(std::make_pair(pGame, nGameId));
        if (itGame != QuestGames().end() && itGame->second.aFixturesMade.count(pMod->sId + ":" + pFixture->sId))
            return 0;
        ModFixture& tNamed = *const_cast<ModFixture*>(pFixture);   // under the lock: the names are worked out once (0516)
        for (const std::string& sName : tNamed.aPieceNames)
            tNamed.aPieces.push_back(PresetByName(*pMod, "fixtures", sName));
        tNamed.aPieceNames.clear();
    }
    IblisFixtureSide& tOut = *static_cast<IblisFixtureSide*>(pOut);
    tOut.szId = pFixture->sId.c_str();
    tOut.pnPieces = pFixture->aPieces.data();
    tOut.nPieces = (int)pFixture->aPieces.size();
    tOut.nNth = pFixture->nNth;
    tOut.nX = pFixture->nX;
    tOut.nY = pFixture->nY;
    tOut.szObject = NonEmpty(pFixture->sObject);
    tOut.szMonster = NonEmpty(pFixture->sMonster);
    tOut.szGuard = NonEmpty(pFixture->sGuard);
    tOut.szGuardSuper = NonEmpty(pFixture->sGuardSuper);
    tOut.nGuards = pFixture->nGuards;
    tOut.nPacks = pFixture->nPacks;
    tOut.szState = NonEmpty(pFixture->sState);
    tOut.bFarthest = pFixture->bFarthest;
    tOut.nNear = pFixture->nNear;
    tOut.bExact = pFixture->bExact;
    tOut.pnAt = pFixture->aAt.data();
    tOut.nAt = (int)pFixture->aAt.size() / 2;
    return 1;
}
// Whether a mod in use gives a fixture's monster a state, which may be a tint (read for every picture drawn, so kept)
extern "C" int IBLIS_ModTints()
{
    static int s_nTints = -1;
    if (s_nTints < 0)
    {
        if (!State().bActive)
            return 0;
        s_nTints = 0;
        const Mod* pMod = nullptr;
        const ModFixture* pFixture;
        for (int nFixture = 0; (pFixture = FixtureAt(nFixture, &pMod)) != nullptr; ++nFixture)
            if (!pFixture->sState.empty())
                s_nTints = 1;
    }
    return s_nTints;
}
// The state the nth fixture gives its monster (0 without one, or when it isn't of this level) and the monster's row, for a
// monster the game made again after nobody was near it; -1 past the last fixture
extern "C" int IBLIS_ModFixtureState(int nLevelId, int nFixture, const char** pszMonster, const char** pszState)
{
    const Mod* pMod = nullptr;
    const ModFixture* pFixture = State().bActive ? FixtureAt(nFixture, &pMod) : nullptr;
    if (!pFixture)
        return -1;
    if (pFixture->sState.empty() || pFixture->sMonster.empty() || LevelIdByName(pFixture->sLevel) != nLevelId)
        return 0;
    *pszMonster = pFixture->sMonster.c_str();
    *pszState = pFixture->sState.c_str();
    return 1;
}
// With -modlog, 1 the first time a fixture's spot is worked out in a game: the game side then logs where it will stand,
// which with -seed and -testsquare (docs/MODDING.md, "Test switches") is where to go to see it
extern "C" int IBLIS_ModFixtureFirst(const void* pGame, int nGameId, int nFixture)
{
    if (!State().bLog)
        return 0;
    std::lock_guard<std::mutex> tGuard(QuestLock());
    return QuestGames()[std::make_pair(pGame, nGameId)].aFixturesSeen.insert(nFixture).second ? 1 : 0;
}
// The fixture is being put in the game: it won't be again. The packs of guards to make, its level.fixture behaviour
// asked when it names one, or -1 to leave the fixture out of this game.
extern "C" int IBLIS_ModFixtureTake(const void* pGame, int nGameId, int nLevelId, int nFixture, int nDifficulty, unsigned int nGameSeed)
{
    const Mod* pMod = nullptr;
    const ModFixture* pFixture = FixtureAt(nFixture, &pMod);
    if (!pFixture)
        return -1;
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        QuestGames()[std::make_pair(pGame, nGameId)].aFixturesMade.insert(pMod->sId + ":" + pFixture->sId);
    }
    if (pFixture->sAsk.empty())
        return pFixture->nPacks;
    const auto itBehaviour = Behaviours().find(pFixture->sAsk);
    if (itBehaviour == Behaviours().end() || itBehaviour->second.sKind != "level.fixture")
        Fail("The mod \"" + pMod->sId + "\": the fixture \"" + pFixture->sId + "\" asks \"" + pFixture->sAsk + "\", which no library registered as a level.fixture behaviour.");
    IblisFixtureAsk tAsk = {};
    tAsk.nSize = sizeof(tAsk);
    tAsk.szFixture = pFixture->sId.c_str();
    tAsk.nLevelId = nLevelId;
    tAsk.nDifficulty = nDifficulty;
    tAsk.nGameSeed = nGameSeed;
    tAsk.nPacks = pFixture->nPacks;
    const std::string sWas = Initialising();
    Initialising() = itBehaviour->second.sMod;
    const int bMade = reinterpret_cast<IblisLevelFixtureFn>(itBehaviour->second.pfn)(&tAsk);
    Initialising() = sWas;
    if (!bMade)
        return -1;
    return tAsk.nPacks < 0 ? 0 : tAsk.nPacks > 16 ? 16 : tAsk.nPacks;
}

// The cube.transmute behaviours (0504), in their names' order: 1 when one dealt with the press
extern "C" int IBLIS_ModCubeTransmute(const IblisCubeUse* pUse)
{
    if (!State().bActive)
        return 0;
    for (const auto& tEntry : Behaviours())
    {
        if (tEntry.second.sKind != "cube.transmute")
            continue;
        const std::string sWas = Initialising();
        Initialising() = tEntry.second.sMod;
        const int bDone = reinterpret_cast<IblisCubeTransmuteFn>(tEntry.second.pfn)(pUse);
        Initialising() = sWas;
        if (bDone)
            return 1;
    }
    return 0;
}
extern "C" int IBLIS_ModHasCubeTransmute()
{
    if (State().bActive)
        for (const auto& tEntry : Behaviours())
            if (tEntry.second.sKind == "cube.transmute")
                return 1;
    return 0;
}

// The worn.effect behaviours (0505): the stat behaviour nWhich is registered for, null past the last (the game side asks
// once: the natives register at start-up), and one asked about an event, with its player's memory
// A worn.item one (0292) is asked for each worn item's value of the stat.
struct WornBehaviour { std::string sStat; Behaviour* pBehaviour; bool bEach; };
static std::vector<WornBehaviour>& WornBehaviours()
{
    static std::vector<WornBehaviour> aWorn = [] {
        std::vector<WornBehaviour> aFound;
        if (State().bActive)
            for (auto& tEntry : Behaviours())
                if (tEntry.second.sKind == "worn.effect" || tEntry.second.sKind == "worn.item")
                {
                    if (Lower(tEntry.first).compare(0, 5, "worn:") != 0)
                        Fail("The mod \"" + tEntry.second.sMod + "\" registers a " + tEntry.second.sKind + " behaviour as \"" + tEntry.first + "\": its name is \"worn:\" and an itemstatcost.txt Stat.");
                    aFound.push_back(WornBehaviour{ tEntry.first.substr(5), &tEntry.second, tEntry.second.sKind == "worn.item" });
                }
        return aFound;
    }();
    return aWorn;
}
static std::map<std::tuple<const void*, int, unsigned int, int>, std::array<int, 8>>& WornMemory()
{
    static std::map<std::tuple<const void*, int, unsigned int, int>, std::array<int, 8>> aMemory;   // game, its id, player, behaviour
    return aMemory;
}
extern "C" const char* IBLIS_ModWornStat(int nWhich)
{
    return nWhich >= 0 && nWhich < (int)WornBehaviours().size() ? WornBehaviours()[nWhich].sStat.c_str() : nullptr;
}
extern "C" void IBLIS_ModWornEffect(const void* pGame, int nGameId, int nWhich, IblisWornEffect* pEffect)
{
    const WornBehaviour& tWorn = WornBehaviours()[nWhich];
    const Behaviour& tBehaviour = *tWorn.pBehaviour;
    int anValues[10] = { pEffect->nEffect };
    int nValues = IBLIS_WornBegin(const_cast<void*>(pGame), pEffect->nPlayerId, pEffect->nTargetType, pEffect->nTargetId, tWorn.sStat.c_str(),
        anValues, 10, &pEffect->bTargetUndead, &pEffect->bTargetDemon);
    if (!tWorn.bEach)
    {
        anValues[0] = pEffect->nEffect;
        nValues = 1;
    }
    const std::string sWas = Initialising();
    Initialising() = tBehaviour.sMod;
    // each is asked with the event as it was; what they make of the damage or the potion adds up
    int nPercent = pEffect->nPercent, bKeep = 0;
    const bool bChance = pEffect->nEvent == IBLIS_WORN_BLOCKCHANCE;
    for (int i = 0; i < nValues; ++i)
    {
        pEffect->nEffect = anValues[i];
        if (!bChance)
            pEffect->nPercent = 100;
        IBLIS_WornAbout(anValues[i]);
        {
            std::lock_guard<std::mutex> tGuard(QuestLock());   // an entry stays where it is while others come and go
            pEffect->pMemory = WornMemory()[std::make_tuple(pGame, nGameId, pEffect->nPlayerId, tWorn.bEach ? nWhich + (anValues[i] << 8) : nWhich)].data();
        }
        reinterpret_cast<IblisWornEffectFn>(tBehaviour.pfn)(pEffect);
        if (!bChance)
            nPercent = nPercent * (pEffect->nPercent > 0 ? pEffect->nPercent : 0) / 100;
        bKeep |= pEffect->bKeep;
    }
    if (!bChance)
        pEffect->nPercent = nPercent;
    pEffect->bKeep = bKeep;
    Initialising() = sWas;
    IBLIS_WornDone();
}

// "itemEffects" (0506): the stat that carries an item's named effect, the first mod's that has one; whether only one such
// item may be worn; the colour of a tempered item's name (10, Diablo II's own, without one); and effect nEffect's name
// (bText 0: the string "<strings><n>") or text ("<strings><n>Text"), null for none
static const Mod* EffectMod()
{
    if (State().bActive)
        for (const auto& pMod : State().aMods)
            if (!pMod->sEffectStat.empty())
                return pMod.get();
    return nullptr;
}
extern "C" const char* IBLIS_ModEffectStat()
{
    const Mod* pMod = EffectMod();
    return pMod ? pMod->sEffectStat.c_str() : nullptr;
}
extern "C" int IBLIS_ModEffectOnce()
{
    const Mod* pMod = EffectMod();
    return pMod && pMod->bEffectOnce;
}
extern "C" int IBLIS_ModTemperedColor()
{
    const Mod* pMod = EffectMod();
    return pMod && pMod->nTemperedColor ? pMod->nTemperedColor : 10;
}
extern "C" const wchar_t* IBLIS_ModEffectString(int nEffect, int bText)
{
    const Mod* pMod = EffectMod();
    const wchar_t* pText = nullptr;
    return pMod && IBLIS_ModStringByKey((pMod->sEffectStrings + std::to_string(nEffect) + (bText ? "Text" : "")).c_str(), &pText) ? pText : nullptr;
}

extern "C" void IBLIS_ModQuestGameEnded(const void* pGame, int nGameId)
{
    {
        std::lock_guard<std::mutex> tGuard(QuestLock());
        for (auto it = WornMemory().begin(); it != WornMemory().end();)   // 0505
            it = std::get<0>(it->first) == pGame && std::get<1>(it->first) == nGameId ? WornMemory().erase(it) : std::next(it);
    }
    std::lock_guard<std::mutex> tGuard(QuestLock());
    QuestGames().erase(std::make_pair(pGame, nGameId));
}

extern "C" int IBLIS_ModD1ExitTarget(int nLevelId, int nExit)
{
    if (nLevelId <= 136 || nExit < 0 || !State().bActive)
        return 0;
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if (LevelIdByName(tPlace.sLevel) != nLevelId)
                continue;
            if (nExit >= static_cast<int>(tPlace.aExits.size()) || tPlace.aExits[nExit].sTo.empty())
                return 0;   // closed
            const int nTarget = LevelIdByName(tPlace.aExits[nExit].sTo);
            if (nTarget <= 0)
                Fail("The mod \"" + pMod->sId + "\": the place \"" + tPlace.sLevel + "\" has an exit to \"" + tPlace.aExits[nExit].sTo + "\", which is not a levels.txt Name.");
            return nTarget;
        }
    }
    return 0;
}

namespace
{
void NativeLog(const char* szLine)
{
    if (State().bLog && szLine)
        AppendFile(State().sBase + "ModLog.txt", "  [" + (Initialising().empty() ? std::string("native") : Initialising()) + "] " + szLine + "\r\n");
}
int NativeLevelIdByName(const char* szName)
{
    return szName ? LevelIdByName(szName) : -1;
}
const void* NativeReadFile(const char* szPath, unsigned int* pnSize)
{
    static std::mutex tLock;
    static std::map<std::string, const std::string*> aFiles;   // kept for the game
    if (pnSize)
        *pnSize = 0;
    if (!szPath || !*szPath)
        return nullptr;
    std::string sKey = Lower(szPath);
    std::replace(sKey.begin(), sKey.end(), '/', '\\');
    std::lock_guard<std::mutex> tGuard(tLock);
    auto it = aFiles.find(sKey);
    if (it == aFiles.end())
    {
        const std::string* pData = nullptr;
        const auto& aMods = State().aMods;
        for (auto itMod = aMods.rbegin(); itMod != aMods.rend() && !pData; ++itMod)
        {
            std::string sData = ReadModFile(**itMod, sKey);
            if (!sData.empty())
                pData = new std::string(std::move(sData));
        }
        it = aFiles.emplace(sKey, pData).first;
    }
    if (!it->second)
        return nullptr;
    if (pnSize)
        *pnSize = static_cast<unsigned int>(it->second->size());
    return it->second->data();
}
}

extern "C" void IBLIS_ModLogLine(const char* szLine);
// ---- Monster AI and population (D7; the tree's Source/Include/IblisModAi.h) ----
struct IblisAiState
{
    unsigned int nUnitId;
    const char* szClass;
    int nLevelId, nDifficulty, nX, nY, nMode, nHitPoints, nMaxHitPoints;
    unsigned int nTargetId;
    int nTargetX, nTargetY, nTargetDistance, bInMeleeRange, bGettingHit;
    int aParams[8];
    int* pMemory;
    int nOriginX, nOriginY;
    unsigned int nSeed;
    unsigned int nEnemyId;   // 0383
    int nEnemyX, nEnemyY;
};
struct IblisSpawnPlan
{
    int nSpawns;
    const char* const* aszMonster;
    const int* aSquares;
};

extern "C" void* IBLIS_ModAiBehaviour(const char* szAi)
{
    if (!szAi || !State().bActive)
        return nullptr;
    static std::mutex tLock;
    static std::map<std::string, void*> aFound;   // by the monai row's text
    std::lock_guard<std::mutex> tGuard(tLock);
    const auto it = aFound.find(szAi);
    if (it != aFound.end())
        return it->second;
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())   // the game's linker keeps the row's text in lower case
    {
        if (tBehaviour.second.sKind == "monster.ai" && _stricmp(tBehaviour.first.c_str(), szAi) == 0)
            pfn = tBehaviour.second.pfn;
    }
    if (!pfn && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  monai row \"" + std::string(szAi) + "\" names no monster.ai behaviour: its monsters stand\r\n");
    aFound[szAi] = pfn;
    return pfn;
}

// ---- Skills in native code (D7; the tree's Source/Include/IblisModSkill.h) ----
struct IblisSkillCastState
{
    const char* szSkill;
    int nSkillId, nSkillLevel;
    int nCasterType;
    unsigned int nCasterId;
    int nX, nY;
    int nTargetType;
    unsigned int nTargetId;
    int nTargetX, nTargetY;
    int nLevelId, nDifficulty;
    int nLife, nMaxLife, nMana, nMaxMana;
    int nCharLevel, nStrength, nDexterity, nEnergy, nVitality;
    unsigned int nSeed;
    const char* szCasterClass;
    unsigned int nGameSeed;      // 0354: the game's seed and the level's origin; must match the tree's IblisModSkill.h
    int nOriginX, nOriginY;
};

// a skill.cast behaviour registered under the skill's name (case-blind), or null; the game asks once per skill
extern "C" void* IBLIS_ModSkillBehaviour(const char* szSkill)
{
    if (!szSkill || !State().bActive)
        return nullptr;
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
    {
        if (tBehaviour.second.sKind == "skill.cast" && _stricmp(tBehaviour.first.c_str(), szSkill) == 0)
            pfn = tBehaviour.second.pfn;
    }
    if (pfn && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  skill \"" + std::string(szSkill) + "\" runs its skill.cast behaviour\r\n");
    return pfn;
}

// a skill.damage behaviour registered as "damage:<skill>" (case-blind), or null; D2Common asks once per skill (0313)
extern "C" void* IBLIS_ModSkillDamageBehaviour(const char* szSkill)
{
    if (!szSkill || !State().bActive)
        return nullptr;
    const std::string sName = "damage:" + std::string(szSkill);
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
    {
        if (tBehaviour.second.sKind == "skill.damage" && _stricmp(tBehaviour.first.c_str(), sName.c_str()) == 0)
            pfn = tBehaviour.second.pfn;
    }
    if (pfn && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  skill \"" + std::string(szSkill) + "\" takes its damage from its skill.damage behaviour\r\n");
    return pfn;
}

// A skill.damage behaviour's range for one caster (D2Common SKILLS_GetMinElemDamage, SKILLS_GetMaxElemDamage): 1 with
// *pnMin and *pnMax in 256ths (never below 0, the maximum never below the minimum), 0 when it leaves the row's own.
// With bRoll, one missile's or hit's damage rolled by the behaviour from nRollSeed or nCastSeed (D2Common
// IBLIS_SkillDamageRoll, 0314).
extern "C" int IBLIS_ModSkillDamage(void* pfnBehaviour, const char* szSkill, int nSkillId, int nSkillLevel, int nCasterType,
    int nCharLevel, int nStrength, int nDexterity, int nEnergy, int nVitality, int* pnMin, int* pnMax, int bRoll, unsigned int nRollSeed, unsigned int nCastSeed)
{
    if (!pfnBehaviour || !pnMin || !pnMax)
        return 0;
    IblisSkillDamage tDamage = {};
    tDamage.nSize = sizeof(tDamage);
    tDamage.szSkill = szSkill ? szSkill : "";
    tDamage.nSkillId = nSkillId;
    tDamage.nSkillLevel = nSkillLevel;
    tDamage.nCasterType = nCasterType;
    tDamage.nCharLevel = nCharLevel;
    tDamage.nStrength = nStrength;
    tDamage.nDexterity = nDexterity;
    tDamage.nEnergy = nEnergy;
    tDamage.nVitality = nVitality;
    tDamage.bRoll = bRoll;   // 0314
    tDamage.nRollSeed = nRollSeed;
    tDamage.nCastSeed = nCastSeed;
    if (!reinterpret_cast<IblisSkillDamageFn>(pfnBehaviour)(&tDamage))
        return 0;
    *pnMin = tDamage.nMin > 0 ? tDamage.nMin : 0;
    *pnMax = tDamage.nMax > *pnMin ? tDamage.nMax : *pnMin;
    return 1;
}

extern "C" int IBLIS_ModSkillCast(void* pfnBehaviour, const IblisSkillCastState* pState)
{
    IblisSkillCast tCast = {};
    tCast.nSize = sizeof(tCast);
    tCast.szSkill = pState->szSkill ? pState->szSkill : "";
    tCast.nSkillId = pState->nSkillId;
    tCast.nSkillLevel = pState->nSkillLevel;
    tCast.nCasterType = pState->nCasterType;
    tCast.nCasterId = pState->nCasterId;
    tCast.nX = pState->nX;
    tCast.nY = pState->nY;
    tCast.nTargetType = pState->nTargetType;
    tCast.nTargetId = pState->nTargetId;
    tCast.nTargetX = pState->nTargetX;
    tCast.nTargetY = pState->nTargetY;
    tCast.nLevelId = pState->nLevelId;
    tCast.nDifficulty = pState->nDifficulty;
    tCast.nLife = pState->nLife;
    tCast.nMaxLife = pState->nMaxLife;
    tCast.nMana = pState->nMana;
    tCast.nMaxMana = pState->nMaxMana;
    tCast.nCharLevel = pState->nCharLevel;
    tCast.nStrength = pState->nStrength;
    tCast.nDexterity = pState->nDexterity;
    tCast.nEnergy = pState->nEnergy;
    tCast.nVitality = pState->nVitality;
    tCast.nSeed = pState->nSeed;
    tCast.szCasterClass = pState->szCasterClass ? pState->szCasterClass : "";
    tCast.nGameSeed = pState->nGameSeed;   // 0354
    tCast.nOriginX = pState->nOriginX;
    tCast.nOriginY = pState->nOriginY;
    return reinterpret_cast<IblisSkillCastFn>(pfnBehaviour)(&tCast);
}

// ---- Missiles in native code (D7; the tree's Source/Include/IblisModMissile.h) ----
struct IblisMissileSide
{
    void* pUnit;
    int (*pfnTurn)(void* pUnit, int nX, int nY);
    int (*pfnEnd)(void* pUnit);
    int (*pfnSpawn)(void* pUnit, const char* szMissile, int nX, int nY, int nTargetX, int nTargetY);
    int (*pfnFindUnits)(void* pUnit, int nRadius, int nMask, int bSkipOwner, int* anTypes, unsigned int* anIds, int* anX, int* anY, int nMax);
    int (*pfnLob)(void* pUnit, int nPixels);   // a client's only (0614)
};
struct IblisMissileState
{
    int bServer;
    const char* szMissile;
    int nClassId, nAge, nFrames;
    int nX, nY;
    int nTargetX, nTargetY;
    int nOwnerType;
    unsigned int nOwnerId;
    int nSkillId, nSkillLevel;
    int nOwnerLevel;            // engine/patches/0322
    int nDeadLife;              // engine/patches/0623
};

namespace {
struct MissileMemory
{
    int nClassId = -1, nLastAge = -1, nStartX = 0, nStartY = 0, nAimX = 0, nAimY = 0;
    unsigned int nSeed = 0, nSeen = 0, nUnitId = 0;
    int aMemory[8] = {};
    int bEnded = 0;   // its behaviour ended it: a side may keep the unit a few frames more, unrun
};
std::map<std::pair<int, void*>, MissileMemory>& MissileMemories()
{
    static std::map<std::pair<int, void*>, MissileMemory> aMemories;   // by side and unit
    return aMemories;
}
const IblisMissileSide* gpMissileSide;
int gbMissileServer;   // 0292: the side the behaviour in hand runs on
int gbMissileEnded;
}

extern "C" void* IBLIS_ModMissileBehaviour(const char* szMissile)
{
    if (!szMissile || !State().bActive)
        return nullptr;
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
    {
        if (tBehaviour.second.sKind == "missile.move" && _stricmp(tBehaviour.first.c_str(), szMissile) == 0)
            pfn = tBehaviour.second.pfn;
    }
    if (pfn && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  missile \"" + std::string(szMissile) + "\" runs its missile.move behaviour\r\n");
    return pfn;
}

// the arrow.land behaviours, by the name of the state each is registered under (engine/patches/0600)
static const std::vector<std::pair<std::string, void*>>& ArrowLands()
{
    static const std::vector<std::pair<std::string, void*>> aLands = [] {
        std::vector<std::pair<std::string, void*>> aFound;
        if (State().bActive)
            for (const auto& tBehaviour : Behaviours())
                if (tBehaviour.second.sKind == "arrow.land")
                    aFound.emplace_back(tBehaviour.first, tBehaviour.second.pfn);
        return aFound;
    }();
    return aLands;
}
extern "C" int IBLIS_ModArrowLandCount(void) { return static_cast<int>(ArrowLands().size()); }
extern "C" const char* IBLIS_ModArrowLandState(int nWhich) { return ArrowLands()[nWhich].first.c_str(); }
extern "C" void IBLIS_ModArrowLand(int nWhich, const char* szMissile, int nX, int nY, unsigned int nOwnerId, int nTargetType, unsigned int nTargetId)
{
    const IblisArrowLand tLand = { (int)sizeof(IblisArrowLand), szMissile ? szMissile : "", nX, nY, nOwnerId, nTargetType, nTargetId };
    reinterpret_cast<IblisArrowLandFn>(ArrowLands()[nWhich].second)(&tLand);
}

// the missile.stop behaviour of a missiles.txt row, by its name (engine/patches/0298)
extern "C" void* IBLIS_ModMissileStopBehaviour(const char* szMissile)
{
    if (!szMissile || !State().bActive)
        return nullptr;
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
        if (tBehaviour.second.sKind == "missile.stop" && _stricmp(tBehaviour.first.c_str(), BehaviourKey("missile.stop", szMissile).c_str()) == 0)
            pfn = tBehaviour.second.pfn;
    return pfn;
}

// the missile.hit behaviour of a missiles.txt row, by its name (engine/patches/0296)
extern "C" void* IBLIS_ModMissileHitBehaviour(const char* szMissile)
{
    if (!szMissile || !State().bActive)
        return nullptr;
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
        if (tBehaviour.second.sKind == "missile.hit" && _stricmp(tBehaviour.first.c_str(), BehaviourKey("missile.hit", szMissile).c_str()) == 0)
            pfn = tBehaviour.second.pfn;
    return pfn;
}
// the eight ints the hitting missile's missile.move behaviour keeps, or none (engine/patches/0298)
static int* gpMissileHitMemory;
extern "C" unsigned int IBLIS_UnitNumber(void* pUnit);   // D2Game/MISSILES/MissMode.cpp (0295)
static std::recursive_mutex& MissileLock()
{
    static std::recursive_mutex tLock;   // the server and the client run in their own threads; a spawn may come back here
    return tLock;
}
extern "C" void IBLIS_ModMissileHitUnit(void* pMissile)
{
    std::lock_guard<std::recursive_mutex> tGuard(MissileLock());
    const auto it = MissileMemories().find({ 1, pMissile });
    gpMissileHitMemory = it != MissileMemories().end() && it->second.nUnitId == IBLIS_UnitNumber(pMissile) ? it->second.aMemory : nullptr;
}
extern "C" void IBLIS_ModMissileHit(void* pfn, const char* szMissile, int nX, int nY, int nOwnerType, unsigned int nOwnerId, int nOwnerLevel,
    int nSkillLevel, int nTargetType, unsigned int nTargetId, int nTargetX, int nTargetY, int nDamage, int bKilled)
{
    IblisMissileHit tHit = { (int)sizeof(IblisMissileHit), szMissile ? szMissile : "", nX, nY, nOwnerType, nOwnerId, nOwnerLevel, nSkillLevel,
        nTargetType, nTargetId, nTargetX, nTargetY, nDamage >> 8, bKilled, gpMissileHitMemory };
    reinterpret_cast<IblisMissileHitFn>(pfn)(&tHit);
}

extern "C" int IBLIS_ModMissileMove(void* pfnBehaviour, const IblisMissileState* pState, const IblisMissileSide* pSide)
{
    std::lock_guard<std::recursive_mutex> tGuard(MissileLock());
    static unsigned int nCalls;
    ++nCalls;
    auto& aMemories = MissileMemories();
    MissileMemory& tMemory = aMemories[{ pState->bServer, pSide->pUnit }];
    const unsigned int nUnitId = IBLIS_UnitNumber(pSide->pUnit);
    const bool bFirst = tMemory.nClassId != pState->nClassId || tMemory.nUnitId != nUnitId || pState->nAge < tMemory.nLastAge;   // a new missile in that unit
    if (bFirst)
    {
        tMemory = MissileMemory();
        tMemory.nClassId = pState->nClassId;
        tMemory.nUnitId = nUnitId;
        tMemory.nStartX = pState->nX;
        tMemory.nStartY = pState->nY;
        tMemory.nAimX = pState->nTargetX;
        tMemory.nAimY = pState->nTargetY;
        // its place among the missiles of the same kind, start and aim this side has just begun (a cast's sparks):
        // both sides make them in the same order
        int nSibling = 0;
        for (const auto& tOther : aMemories)
            if (tOther.first.first == pState->bServer && &tOther.second != &tMemory && tOther.second.nClassId == pState->nClassId
                && tOther.second.nStartX == pState->nX && tOther.second.nStartY == pState->nY && tOther.second.nAimX == pState->nTargetX
                && tOther.second.nAimY == pState->nTargetY && tOther.second.nLastAge <= pState->nAge + 1 && nCalls - tOther.second.nSeen < 4096)
                ++nSibling;
        unsigned int h = 2166136261u;   // FNV-1a over what both sides see the same
        for (int v : { pState->nClassId, pState->nX, pState->nY, pState->nTargetX, pState->nTargetY, nSibling })
            for (int b = 0; b < 4; ++b)
                h = (h ^ ((unsigned int)v >> (8 * b) & 0xFF)) * 16777619u;
        tMemory.nSeed = h;
    }
    tMemory.nLastAge = pState->nAge;
    tMemory.nSeen = nCalls;
    if (tMemory.bEnded)
        return 1;
    IblisMissile tMissile = {};
    tMissile.nSize = sizeof(tMissile);
    tMissile.bServer = pState->bServer;
    tMissile.szMissile = pState->szMissile ? pState->szMissile : "";
    tMissile.nAge = pState->nAge;
    tMissile.nFrames = pState->nFrames;
    tMissile.nX = pState->nX;
    tMissile.nY = pState->nY;
    tMissile.nStartX = tMemory.nStartX;
    tMissile.nStartY = tMemory.nStartY;
    tMissile.nAimX = tMemory.nAimX;
    tMissile.nAimY = tMemory.nAimY;
    tMissile.nTargetX = pState->nTargetX;
    tMissile.nTargetY = pState->nTargetY;
    tMissile.nOwnerType = pState->nOwnerType;
    tMissile.nOwnerId = pState->nOwnerId;
    tMissile.nSkillLevel = pState->nSkillLevel;
    tMissile.nSeed = tMemory.nSeed;
    tMissile.pMemory = tMemory.aMemory;
    tMissile.bFirst = bFirst ? 1 : 0;
    tMissile.nOwnerLevel = pState->nOwnerLevel;
    tMissile.nDeadLife = pState->nDeadLife;
    const IblisMissileSide* pOuterSide = gpMissileSide;
    const int bOuterEnded = gbMissileEnded;
    const int bOuterServer = gbMissileServer;
    gpMissileSide = pSide;
    gbMissileServer = pState->bServer;
    gbMissileEnded = 0;
    reinterpret_cast<IblisMissileMoveFn>(pfnBehaviour)(&tMissile);
    const int bEnded = gbMissileEnded;
    tMemory.bEnded = bEnded;
    gpMissileSide = pOuterSide;
    gbMissileServer = bOuterServer;
    gbMissileEnded = bOuterEnded;
    // missiles that ended long ago: dropped once there are many
    if (aMemories.size() > 4096)
        for (auto it = aMemories.begin(); it != aMemories.end();)
            it = nCalls - it->second.nSeen > 20000 ? aMemories.erase(it) : std::next(it);
    return bEnded;
}

extern "C" int IBLIS_MissileTurn(int nX, int nY)
{
    return gpMissileSide ? gpMissileSide->pfnTurn(gpMissileSide->pUnit, nX, nY) : 0;
}

extern "C" int IBLIS_MissileLob(int nPixels)
{
    return gpMissileSide && gpMissileSide->pfnLob ? gpMissileSide->pfnLob(gpMissileSide->pUnit, nPixels) : 0;
}

extern "C" int IBLIS_MissileEnd(void)
{
    if (!gpMissileSide || !gpMissileSide->pfnEnd(gpMissileSide->pUnit))
        return 0;
    gbMissileEnded = 1;
    return 1;
}

extern "C" int IBLIS_MissileSpawn(const char* szMissile, int nX, int nY, int nTargetX, int nTargetY)
{
    return gpMissileSide ? gpMissileSide->pfnSpawn(gpMissileSide->pUnit, szMissile, nX, nY, nTargetX, nTargetY) : 0;
}

extern "C" int IBLIS_MissileOwnerWears(const char* szStat, int nValue)
{
    return !gpMissileSide ? 0 : gbMissileServer ? IBLIS_SkillWears(szStat, nValue) : IBLIS_CltMissileOwnerWears(gpMissileSide->pUnit, szStat, nValue);
}

extern "C" int IBLIS_SrvMissileFindMissile(void* pUnit, int nClass, int nRadius, int* pnX, int* pnY);   // D2Game/MISSILES/MissMode.cpp (0293)
extern "C" int IBLIS_CltMissileFindMissile(void* pUnit, int nClass, int nRadius, int* pnX, int* pnY);   // D2Client/UNIT/Missile.cpp
extern "C" int IBLIS_MissileIdByName(const char* szMissile);
extern "C" int IBLIS_MissileFindMissile(const char* szMissile, int nRadius, int* pnTargetX, int* pnTargetY)
{
    if (!gpMissileSide || !szMissile || !pnTargetX || !pnTargetY)
        return 0;
    const int nClass = IBLIS_MissileIdByName(szMissile);
    return (gbMissileServer ? IBLIS_SrvMissileFindMissile : IBLIS_CltMissileFindMissile)(gpMissileSide->pUnit, nClass, nRadius, pnTargetX, pnTargetY);
}

// the nearest living player or monster within nRadius sub-tiles of the missile (either axis), on its side; 1 if one is,
// with its type, id and position
extern "C" int IBLIS_MissileFindUnit(int nRadius, int* pnUnitType, unsigned int* pnUnitId, int* pnX, int* pnY)
{
    int nType = -1, nX = 0, nY = 0;
    unsigned int nId = 0;
    const int bFound = gpMissileSide && gpMissileSide->pfnFindUnits
        ? gpMissileSide->pfnFindUnits(gpMissileSide->pUnit, nRadius, 3, 0, &nType, &nId, &nX, &nY, 1) : 0;
    if (pnX)
        *pnX = bFound ? nX : 0;
    if (pnY)
        *pnY = bFound ? nY : 0;
    if (pnUnitType)
        *pnUnitType = bFound ? nType : -1;
    if (pnUnitId)
        *pnUnitId = bFound ? nId : 0;
    return bFound;
}

// up to nMax living players and monsters (nMask: 1 players, 2 monsters) within nRadius sub-tiles of the missile, its
// owner left out if bSkipOwner, nearest first; how many
extern "C" int IBLIS_MissileFindUnits(int nRadius, int nMask, int bSkipOwner, IblisFoundUnit* aUnits, int nMax)
{
    if (!gpMissileSide || !gpMissileSide->pfnFindUnits || !aUnits || nMax <= 0)
        return 0;
    if (nMax > 64)
        nMax = 64;
    int anTypes[64], anX[64], anY[64];
    unsigned int anIds[64];
    const int nFound = gpMissileSide->pfnFindUnits(gpMissileSide->pUnit, nRadius, nMask, bSkipOwner, anTypes, anIds, anX, anY, nMax);
    for (int i = 0; i < nFound; ++i)
    {
        aUnits[i].nUnitType = anTypes[i];
        aUnits[i].nUnitId = anIds[i];
        aUnits[i].nX = anX[i];
        aUnits[i].nY = anY[i];
    }
    return nFound;
}

// ---- Items in native code (the tree's Source/Include/IblisModItem.h) ----
struct IblisItemUseSide
{
    void* pGame;
    void* pUser;
    int (*pfnSkillLevel)(void* pUser, int nSkillId);
    int (*pfnSetSkill)(void* pGame, void* pUser, int nSkillId, int nLevel);
    int (*pfnBaseStat)(void* pUser, int nStatId);
    int (*pfnLife)(void* pUser, int* pnLife, int* pnMaxLife, int* pnMana, int* pnMaxMana);   // 0095
    int (*pfnHeal)(void* pUser, int nLife, int nMana);                                       // 0095
};
struct IblisItemUseState
{
    const char* szCode;
    int nItemLevel, nQuality;
    int nSkillId;
    const char* szUserClass;
    unsigned int nUserId;
    int nDifficulty;
    const char* szSkill;
};
namespace {
thread_local const IblisItemUseSide* gpItemUseSide;
}

// An item's requirement from a mod (engine/patches/0066): the item.requirement behaviour registered as
// "requirement:<code>", asked on the client when the item's tooltip is made, and on both sides by
// ITEMS_CheckRequirements (0357); 1 with the stat, value and label filled
extern "C" int IBLIS_ModItemRequirement(const char* szCode, IblisItemRequirement* pReq)
{
    if (!szCode || !pReq || !State().bActive)
        return 0;
    static std::map<std::string, void*> aFound;   // by code: the behaviour or null
    static std::mutex tLock;   // the client's and the server's threads both ask (ITEMS_CheckRequirements, 0357)
    const std::string sKey = Lower(szCode);
    void* pfnFound = nullptr;
    {
        std::lock_guard<std::mutex> tGuard(tLock);
        auto it = aFound.find(sKey);
        if (it == aFound.end())
        {
            void* pfn = nullptr;
            for (const auto& tBehaviour : Behaviours())
                if (tBehaviour.second.sKind == "item.requirement" && _stricmp(tBehaviour.first.c_str(), ("requirement:" + sKey).c_str()) == 0)
                    pfn = tBehaviour.second.pfn;
            it = aFound.emplace(sKey, pfn).first;
        }
        pfnFound = it->second;
    }
    if (!pfnFound)
        return 0;
    pReq->nSize = sizeof(*pReq);
    return reinterpret_cast<IblisItemRequirementFn>(pfnFound)(pReq) ? 1 : 0;
}

// "label:<objects.txt Name>", asked on the client wherever an object of that row is named (engine/patches/0355); 1 when
// the behaviour gave another name (and perhaps a colour) in szOut
extern "C" int IBLIS_ModObjectLabel(const char* szObject, int nLevelId, unsigned int nGameSeed, int nDifficulty, int nX, int nY,
    int nOriginX, int nOriginY, const char* szPlayerClass, const char* szName, char* szOut, int nOut, int* pnColor)
{
    if (!szObject || !szOut || nOut <= 0 || !pnColor || !State().bActive)
        return 0;
    static std::map<std::string, void*> aFound;   // by row: the behaviour or null
    const std::string sKey = Lower(szObject);
    auto it = aFound.find(sKey);
    if (it == aFound.end())
    {
        void* pfn = nullptr;
        for (const auto& tBehaviour : Behaviours())
            if (tBehaviour.second.sKind == "object.label" && _stricmp(tBehaviour.first.c_str(), ("label:" + sKey).c_str()) == 0)
                pfn = tBehaviour.second.pfn;
        it = aFound.emplace(sKey, pfn).first;
    }
    if (!it->second)
        return 0;
    IblisObjectLabel tLabel = {};
    tLabel.nSize = sizeof(tLabel);
    tLabel.szObject = szObject;
    tLabel.nLevelId = nLevelId;
    tLabel.nGameSeed = nGameSeed;
    tLabel.nDifficulty = nDifficulty;
    tLabel.nX = nX;
    tLabel.nY = nY;
    tLabel.nOriginX = nOriginX;
    tLabel.nOriginY = nOriginY;
    tLabel.szPlayerClass = szPlayerClass ? szPlayerClass : "";
    tLabel.szName = szName ? szName : "";
    tLabel.szOut = szOut;
    tLabel.nOut = nOut;
    tLabel.pnColor = pnColor;
    szOut[0] = 0;
    *pnColor = -1;
    return reinterpret_cast<IblisObjectLabelFn>(it->second)(&tLabel) && szOut[0] ? 1 : 0;
}

extern "C" void* IBLIS_ModItemBehaviour(const char* szCode)
{
    if (!szCode || !State().bActive)
        return nullptr;
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
    {
        if (tBehaviour.second.sKind == "item.use" && _stricmp(tBehaviour.first.c_str(), szCode) == 0)
            pfn = tBehaviour.second.pfn;
    }
    if (pfn && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  item \"" + std::string(szCode) + "\" runs its item.use behaviour\r\n");
    return pfn;
}

extern "C" int IBLIS_ModItemUse(void* pfnBehaviour, const IblisItemUseState* pState, const IblisItemUseSide* pSide)
{
    IblisItemUse tUse = {};
    tUse.nSize = sizeof(tUse);
    tUse.szCode = pState->szCode ? pState->szCode : "";
    tUse.nItemLevel = pState->nItemLevel;
    tUse.nQuality = pState->nQuality;
    tUse.nSkillId = pState->nSkillId;
    tUse.szUserClass = pState->szUserClass ? pState->szUserClass : "";
    tUse.nUserId = pState->nUserId;
    tUse.nDifficulty = pState->nDifficulty;
    tUse.szSkill = pState->szSkill ? pState->szSkill : "";
    const IblisItemUseSide* pOuter = gpItemUseSide;
    gpItemUseSide = pSide;
    const int nResult = reinterpret_cast<IblisItemUseFn>(pfnBehaviour)(&tUse);
    gpItemUseSide = pOuter;
    return nResult == 1 || nResult == 2 ? nResult : 0;
}

extern "C" int IBLIS_ItemUserSkillLevel(int nSkillId)
{
    return gpItemUseSide ? gpItemUseSide->pfnSkillLevel(gpItemUseSide->pUser, nSkillId) : 0;
}

extern "C" int IBLIS_ItemUserSetSkill(int nSkillId, int nLevel)
{
    return gpItemUseSide ? gpItemUseSide->pfnSetSkill(gpItemUseSide->pGame, gpItemUseSide->pUser, nSkillId, nLevel) : 0;
}

extern "C" int IBLIS_ItemUserStat(int nStatId)
{
    return gpItemUseSide && gpItemUseSide->pfnBaseStat ? gpItemUseSide->pfnBaseStat(gpItemUseSide->pUser, nStatId) : 0;
}

// The user's life and mana in whole points, and a heal of both up to the most (a Diablo potion), from an item.use
// behaviour (D2Game/ITEMS/ItemMode.cpp, engine/patches/0095)
extern "C" int IBLIS_ItemUserLife(int* pnLife, int* pnMaxLife, int* pnMana, int* pnMaxMana)
{
    return gpItemUseSide && gpItemUseSide->pfnLife ? gpItemUseSide->pfnLife(gpItemUseSide->pUser, pnLife, pnMaxLife, pnMana, pnMaxMana) : 0;
}

extern "C" int IBLIS_ItemUserHeal(int nLife, int nMana)
{
    return gpItemUseSide && gpItemUseSide->pfnHeal ? gpItemUseSide->pfnHeal(gpItemUseSide->pUser, nLife, nMana) : 0;
}

// ---- Objects in native code (the tree's Source/Include/IblisModItem.h; engine/patches/0103) ----
struct IblisObjectSide
{
    void* pGame;
    void* pObject;
    void* pPlayer;
    int (*pfnSetMode)(void* pGame, void* pObject, int nMode, int bSelectable);
    int (*pfnDrop)(void* pGame, void* pObject, void* pPlayer, int nGold, const char* szItem, int nItemLevel, int nQuality,
                   const char* szPrefix, const char* szSuffix, const char* szUnique, const char* szChargedSkill,
                   int nChargedLevel, int nCharges);
    int (*pfnSpawn)(void* pGame, void* pObject, const char* szMonster);
    int (*pfnSetSquare)(void* pGame, void* pObject, int nSquareX, int nSquareY, int nPillar, int nSol);   // 0107
    int (*pfnSquareTaken)(void* pGame, void* pObject, int nSquareX, int nSquareY);
    const IblisItemUseSide* pUserSide;   // 0112
    int (*pfnReset)(void* pGame, void* pObject, int nSquareX, int nSquareY);   // 0116
    int (*pfnSound)(void* pGame, void* pObject, int nSound);   // 0175
    int (*pfnBurst)(void* pGame, void* pObject, void* pPlayer, int nRadius, int nPlayerMin, int nPlayerMax, int nMonsterMin,
                    int nMonsterMax, int nElement);   // 0331
};
struct IblisObjectOperateState
{
    const char* szObject;
    unsigned int nObjectId;
    int nX, nY, nLevelId, nDifficulty, nMode;
    const char* szUserClass;
    unsigned int nUserId;
    unsigned int nSeed;
    int nOriginX, nOriginY;
    unsigned int nGameSeed;
};
namespace {
thread_local const IblisObjectSide* gpObjectSide;
}

// the object.operate behaviour registered under an objects.txt row's Name, or null
extern "C" void* IBLIS_ModObjectBehaviour(const char* szObject)
{
    if (!szObject || !State().bActive)
        return nullptr;
    void* pfn = nullptr;
    for (const auto& tBehaviour : Behaviours())
        if (tBehaviour.second.sKind == "object.operate" && _stricmp(tBehaviour.first.c_str(), szObject) == 0)
            pfn = tBehaviour.second.pfn;
    if (pfn && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  object \"" + std::string(szObject) + "\" runs its object.operate behaviour\r\n");
    return pfn;
}

extern "C" int IBLIS_ModObjectOperate(void* pfnBehaviour, const IblisObjectOperateState* pState, const IblisObjectSide* pSide)
{
    if (!pfnBehaviour || !pState || !pSide)
        return 0;
    IblisObjectOperate tOperate = {};
    tOperate.nSize = sizeof(tOperate);
    tOperate.szObject = pState->szObject ? pState->szObject : "";
    tOperate.nObjectId = pState->nObjectId;
    tOperate.nX = pState->nX;
    tOperate.nY = pState->nY;
    tOperate.nLevelId = pState->nLevelId;
    tOperate.nDifficulty = pState->nDifficulty;
    tOperate.nMode = pState->nMode;
    tOperate.szUserClass = pState->szUserClass ? pState->szUserClass : "";
    tOperate.nUserId = pState->nUserId;
    tOperate.nSeed = pState->nSeed;
    tOperate.nOriginX = pState->nOriginX;
    tOperate.nOriginY = pState->nOriginY;
    tOperate.nGameSeed = pState->nGameSeed;
    const IblisObjectSide* pOuter = gpObjectSide;
    const IblisItemUseSide* pOuterUser = gpItemUseSide;
    gpObjectSide = pSide;
    if (pSide->pUserSide)
        gpItemUseSide = pSide->pUserSide;   // the ItemUser commands act on the operating player (0112)
    const int nResult = reinterpret_cast<IblisObjectOperateFn>(pfnBehaviour)(&tOperate);
    gpObjectSide = pOuter;
    gpItemUseSide = pOuterUser;
    return nResult ? 1 : 0;
}

extern "C" int IBLIS_ObjectSetMode(int nMode, int bSelectable)
{
    return gpObjectSide && nMode >= 0 && nMode <= 2 ? gpObjectSide->pfnSetMode(gpObjectSide->pGame, gpObjectSide->pObject, nMode, bSelectable) : 0;
}

extern "C" int IBLIS_ObjectDrop(const IblisMonsterDrop* pDrop)
{
    if (!gpObjectSide || !pDrop)
        return 0;
    return gpObjectSide->pfnDrop(gpObjectSide->pGame, gpObjectSide->pObject, gpObjectSide->pPlayer, pDrop->nGold, pDrop->szItem,
                                 pDrop->nItemLevel, pDrop->nQuality, pDrop->szPrefix, pDrop->szSuffix, pDrop->szUnique,
                                 pDrop->nSize >= (int)(offsetof(IblisMonsterDrop, nCharges) + sizeof(int)) ? pDrop->szChargedSkill : nullptr,
                                 pDrop->nSize >= (int)(offsetof(IblisMonsterDrop, nCharges) + sizeof(int)) ? pDrop->nChargedLevel : 0,
                                 pDrop->nSize >= (int)(offsetof(IblisMonsterDrop, nCharges) + sizeof(int)) ? pDrop->nCharges : 0);
}

extern "C" int IBLIS_ObjectSetSquare(int nSquareX, int nSquareY, int nPillar, int nSol)
{
    return gpObjectSide && gpObjectSide->pfnSetSquare ? gpObjectSide->pfnSetSquare(gpObjectSide->pGame, gpObjectSide->pObject, nSquareX, nSquareY, nPillar, nSol) : 0;
}

extern "C" int IBLIS_ObjectSquareTaken(int nSquareX, int nSquareY)
{
    return gpObjectSide && gpObjectSide->pfnSquareTaken ? gpObjectSide->pfnSquareTaken(gpObjectSide->pGame, gpObjectSide->pObject, nSquareX, nSquareY) : 0;
}

extern "C" int IBLIS_ObjectReset(int nSquareX, int nSquareY)
{
    return gpObjectSide && gpObjectSide->pfnReset ? gpObjectSide->pfnReset(gpObjectSide->pGame, gpObjectSide->pObject, nSquareX, nSquareY) : 0;
}

// a sounds.txt row played at the object for the players in its level (0175)
extern "C" int IBLIS_ObjectSound(const char* szSound)
{
    if (!gpObjectSide || !gpObjectSide->pfnSound || !szSound)
        return 0;
    const auto it = gaSoundByName.find(Lower(szSound));   // sounds.txt as the client loaded it
    const int bSent = it != gaSoundByName.end() && it->second > 0 ? gpObjectSide->pfnSound(gpObjectSide->pGame, gpObjectSide->pObject, it->second) : 0;
    if (State().bLog)
        AppendFile(State().sBase + "ModLog.txt", "  object sound " + std::string(szSound) + (bSent ? "" : ": no such sound") + "\r\n");
    return bSent;
}

// the object bursts, as Diablo's exploding barrels (0331): szElement "phys", "fire", "ltng" or "cold"
extern "C" int IBLIS_ObjectBurst(int nRadius, int nPlayerMin, int nPlayerMax, int nMonsterMin, int nMonsterMax, const char* szElement)
{
    if (!gpObjectSide || !gpObjectSide->pfnBurst)
        return 0;
    const std::string sElement = szElement ? Lower(szElement) : "";
    const int nElement = sElement == "fire" ? 1 : sElement == "ltng" ? 2 : sElement == "cold" ? 3 : 0;
    const IblisObjectSide* pSide = gpObjectSide;   // a burst may set off other objects, whose behaviours run inside it
    return pSide->pfnBurst(pSide->pGame, pSide->pObject, pSide->pPlayer, nRadius, nPlayerMin, nPlayerMax, nMonsterMin, nMonsterMax, nElement);
}

extern "C" int IBLIS_ObjectSpawnMonster(const char* szMonster)
{
    return gpObjectSide && szMonster && *szMonster ? gpObjectSide->pfnSpawn(gpObjectSide->pGame, gpObjectSide->pObject, szMonster) : 0;
}

extern "C" void IBLIS_ModMonsterThink(void* pfnBehaviour, const IblisAiState* pState)
{
    IblisMonster tMonster = {};
    tMonster.nSize = sizeof(tMonster);
    tMonster.nUnitId = pState->nUnitId;
    tMonster.szClass = pState->szClass ? pState->szClass : "";
    tMonster.nLevelId = pState->nLevelId;
    tMonster.nDifficulty = pState->nDifficulty;
    tMonster.nX = pState->nX;
    tMonster.nY = pState->nY;
    tMonster.nMode = pState->nMode;
    tMonster.nHitPoints = pState->nHitPoints;
    tMonster.nMaxHitPoints = pState->nMaxHitPoints;
    tMonster.nTargetId = pState->nTargetId;
    tMonster.nTargetX = pState->nTargetX;
    tMonster.nTargetY = pState->nTargetY;
    tMonster.nTargetDistance = pState->nTargetDistance;
    tMonster.bInMeleeRange = pState->bInMeleeRange;
    tMonster.bGettingHit = pState->bGettingHit;
    std::memcpy(tMonster.aParams, pState->aParams, sizeof(tMonster.aParams));
    tMonster.pMemory = pState->pMemory;
    tMonster.nOriginX = pState->nOriginX;
    tMonster.nOriginY = pState->nOriginY;
    tMonster.nSeed = pState->nSeed;
    tMonster.nEnemyId = pState->nEnemyId;   // 0383
    tMonster.nEnemyX = pState->nEnemyX;
    tMonster.nEnemyY = pState->nEnemyY;
    reinterpret_cast<IblisMonsterAiFn>(pfnBehaviour)(&tMonster);
}

extern "C" const IblisSpawnPlan* IBLIS_ModPopulate(int nLevelId, unsigned int nGameSeed, int nDifficulty)
{
    if (nLevelId <= 136 || !State().bActive)
        return nullptr;
    struct Plan
    {
        IblisSpawnPlan tPlan = {};
        std::vector<std::string> aNames;
        std::vector<const char*> aszNames;
        std::vector<int> aSquares;
    };
    static std::mutex tLock;
    static std::map<std::tuple<int, unsigned int, int>, Plan*> aPlans;   // kept for the game
    std::lock_guard<std::mutex> tGuard(tLock);
    const auto tKey = std::make_tuple(nLevelId, nGameSeed, nDifficulty);
    const auto it = aPlans.find(tKey);
    if (it != aPlans.end())
        return it->second ? &it->second->tPlan : nullptr;
    Plan* pPlan = nullptr;
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if (tPlace.sPopulate.empty() || LevelIdByName(tPlace.sLevel) != nLevelId)
                continue;
            const auto itBehaviour = Behaviours().find(tPlace.sPopulate);
            std::vector<IblisSpawn> aSpawns(IBLIS_POPULATE_MAX);
            IblisPopulateRequest tRequest = {};
            tRequest.nSize = sizeof(tRequest);
            tRequest.nLevelId = nLevelId;
            tRequest.szLevelName = tPlace.sLevel.c_str();
            tRequest.szParam = tPlace.sD1Param.c_str();
            tRequest.nGameSeed = nGameSeed;
            tRequest.nDifficulty = nDifficulty;
            tRequest.pSpawns = aSpawns.data();
            const std::string sWas = Initialising();
            Initialising() = itBehaviour->second.sMod;
            const int bMade = reinterpret_cast<IblisLevelPopulateFn>(itBehaviour->second.pfn)(&tRequest);
            Initialising() = sWas;
            if (!bMade || tRequest.nSpawns < 0 || tRequest.nSpawns > IBLIS_POPULATE_MAX || tRequest.pSpawns != aSpawns.data())
                Fail("The mod \"" + pMod->sId + "\": the place \"" + tPlace.sLevel + "\"'s level.populate behaviour " + tPlace.sPopulate
                    + " didn't plan its monsters (at most " + std::to_string(IBLIS_POPULATE_MAX) + ", in the engine's buffer).");
            pPlan = new Plan();
            pPlan->aNames.reserve(tRequest.nSpawns);
            for (int i = 0; i < tRequest.nSpawns; ++i)
            {
                pPlan->aNames.emplace_back(aSpawns[i].szMonster ? aSpawns[i].szMonster : "");
                pPlan->aSquares.push_back(aSpawns[i].nX);
                pPlan->aSquares.push_back(aSpawns[i].nY);
            }
            for (const std::string& sName : pPlan->aNames)
                pPlan->aszNames.push_back(sName.c_str());
            pPlan->tPlan.nSpawns = tRequest.nSpawns;
            pPlan->tPlan.aszMonster = pPlan->aszNames.data();
            pPlan->tPlan.aSquares = pPlan->aSquares.data();
            if (State().bLog)
                AppendFile(State().sBase + "ModLog.txt", "  level " + std::to_string(nLevelId) + ": " + std::to_string(tRequest.nSpawns) + " monsters planned by "
                    + tPlace.sPopulate + " for seed " + std::to_string(nGameSeed) + ", difficulty " + std::to_string(nDifficulty) + "\r\n");
            break;
        }
        if (pPlan)
            break;
    }
    aPlans[tKey] = pPlan;
    return pPlan ? &pPlan->tPlan : nullptr;
}

// A monster killed in level nLevelId: the monster.drop behaviour its place names, if any (server side; 0089). 1 when
// the behaviour gave the drop, written into *pDrop.
extern "C" int IBLIS_ModMonsterDrop(int nLevelId, IblisMonsterDrop* pDrop)
{
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if (tPlace.sDrop.empty() || LevelIdByName(tPlace.sLevel) != nLevelId)
                continue;
            const auto itBehaviour = Behaviours().find(tPlace.sDrop);
            if (itBehaviour == Behaviours().end())
                return 0;
            const std::string sWas = Initialising();
            Initialising() = itBehaviour->second.sMod;
            const int bTaken = reinterpret_cast<IblisMonsterDropFn>(itBehaviour->second.pfn)(pDrop);
            Initialising() = sWas;
            if (State().bLog && bTaken)
                AppendFile(State().sBase + "ModLog.txt", "  " + std::string(pDrop->szMonster ? pDrop->szMonster : "?") + " (level "
                    + std::to_string(pDrop->nLevel) + ") dropped by " + tPlace.sDrop + ": " + std::to_string(pDrop->nGold) + " gold, "
                    + (pDrop->szItem ? pDrop->szItem : "no item") + " quality " + std::to_string(pDrop->nQuality)
                    + (pDrop->szPrefix ? std::string(" ") + pDrop->szPrefix : "") + (pDrop->szSuffix ? std::string(" ") + pDrop->szSuffix : "")
                    + (pDrop->szUnique ? std::string(" ") + pDrop->szUnique : "")
                    + (pDrop->szChargedSkill ? std::string(", ") + std::to_string(pDrop->nCharges) + " charges of level " + std::to_string(pDrop->nChargedLevel) + " " + pDrop->szChargedSkill : "") + "\r\n");
            return bTaken;
        }
    }
    return 0;
}

// Whether level nLevelId's place names a monster.drop behaviour: asked before anything is rolled, so every other
// level's drops stay 1.14d's to the seed (0089).
extern "C" int IBLIS_ModHasMonsterDrop(int nLevelId)
{
    for (const auto& pMod : State().aMods)
        for (const ModPlace& tPlace : pMod->aPlaces)
            if (!tPlace.sDrop.empty() && LevelIdByName(tPlace.sLevel) == nLevelId)
                return 1;
    return 0;
}

// The same for D2Game, which doesn't see the mod header: the request's fields in, the result's out (0089).
extern "C" int IBLIS_ModMonsterDropFlat(int nLevelId, const char* szMonster, int nLevel, int nBaseLevel, int nDifficulty, int bUnique,
    unsigned int nSeed, int* pnGold, const char** pszItem, int* pnItemLevel, int* pnQuality, const char** pszPrefix,
    const char** pszSuffix, const char** pszUnique, const char** pszChargedSkill, int* pnChargedLevel, int* pnCharges,
    unsigned int nKillerId)
{
    IblisMonsterDrop tDrop = {};
    tDrop.nSize = sizeof(tDrop);
    tDrop.szMonster = szMonster;
    tDrop.nLevel = nLevel;
    tDrop.nBaseLevel = nBaseLevel;
    tDrop.nDifficulty = nDifficulty;
    tDrop.bUnique = bUnique;
    tDrop.nLevelId = nLevelId;
    tDrop.nSeed = nSeed;
    tDrop.nPlayerId = nKillerId;   // 0338
    if (!IBLIS_ModMonsterDrop(nLevelId, &tDrop))
        return 0;
    *pnGold = tDrop.nGold;
    *pszItem = tDrop.szItem;
    *pnItemLevel = tDrop.nItemLevel;
    *pnQuality = tDrop.nQuality;
    *pszPrefix = tDrop.szPrefix;
    *pszSuffix = tDrop.szSuffix;
    *pszUnique = tDrop.szUnique;
    *pszChargedSkill = tDrop.szChargedSkill;
    *pnChargedLevel = tDrop.nChargedLevel;
    *pnCharges = tDrop.nCharges;
    return 1;
}

// A player has come into level nLevelId: the place.enter behaviour its place names, if any (server side).
extern "C" void IBLIS_ModPlaceEnter(int nLevelId, int nPreviousLevelId, unsigned int nPlayerId, const char* szPlayerName)
{
    if (nLevelId <= 136 || !State().bActive)
        return;
    for (const auto& pMod : State().aMods)
    {
        for (const ModPlace& tPlace : pMod->aPlaces)
        {
            if (tPlace.sOnEnter.empty() || LevelIdByName(tPlace.sLevel) != nLevelId)
                continue;
            const auto it = Behaviours().find(tPlace.sOnEnter);
            if (it == Behaviours().end())
                return;
            Initialising() = it->second.sMod;   // its Log lines go under its mod
            IblisPlaceEvent tEvent = {};
            tEvent.nSize = sizeof(tEvent);
            tEvent.nLevelId = nLevelId;
            tEvent.nPreviousLevelId = nPreviousLevelId;
            tEvent.nPlayerId = nPlayerId;
            tEvent.szPlayerName = szPlayerName ? szPlayerName : "";
            tEvent.szLevelName = tPlace.sLevel.c_str();
            reinterpret_cast<IblisPlaceEnterFn>(it->second.pfn)(&tEvent);
            Initialising().clear();
            return;
        }
    }
}

// Whether any mod registered a quest.event behaviour: the game asks before it gathers an event, so a game without one
// does nothing more than 1.14d (docs/QUESTS.md Q2; engine/patches/0117).
extern "C" int IBLIS_ModHasQuestEvents()
{
    static int nHas = -1;   // the natives register at start-up, before any game
    if (nHas < 0)
    {
        if (!State().bActive)
            return 0;
        nHas = 0;
        for (const auto& tEntry : Behaviours())
            nHas |= tEntry.second.sKind == "quest.event";
    }
    return nHas;
}

// An event for the quest.event behaviours, from D2Game, which doesn't see the mod header: its fields, flat (0117). Each
// behaviour runs in its mod's load order.
extern "C" void IBLIS_ModQuestEventFlat(int nEvent, unsigned int nPlayerId, const char* szPlayerName, int nDifficulty, int nLevelId,
    int nPreviousLevelId, int nExit, const char* szMonster, int bUnique, int nSuperUnique, unsigned int nUnitId, const char* szItem,
    const char* szObject, int nX, int nY, int nOriginX, int nOriginY)
{
    if (!IBLIS_ModHasQuestEvents())
        return;
    IblisQuestEvent tEvent = {};
    tEvent.nSize = sizeof(tEvent);
    tEvent.nEvent = nEvent;
    tEvent.nPlayerId = nPlayerId;
    tEvent.szPlayerName = szPlayerName ? szPlayerName : "";
    tEvent.nDifficulty = nDifficulty;
    tEvent.nLevelId = nLevelId;
    tEvent.nPreviousLevelId = nPreviousLevelId;
    tEvent.nExit = nExit;
    tEvent.szMonster = szMonster ? szMonster : "";
    tEvent.bUnique = bUnique;
    tEvent.nSuperUnique = nSuperUnique;
    tEvent.nUnitId = nUnitId;
    tEvent.szItem = szItem ? szItem : "";
    tEvent.szObject = szObject ? szObject : "";
    tEvent.nX = nX;
    tEvent.nY = nY;
    tEvent.nOriginX = nOriginX;
    tEvent.nOriginY = nOriginY;
    tEvent.szPlayerClass = gpQuestSide && gpQuestSide->szPlayerClass ? gpQuestSide->szPlayerClass : "";
    tEvent.nPlayerLevel = gpQuestSide ? gpQuestSide->nPlayerLevel : 0;
    tEvent.nGameSeed = gpQuestSide ? gpQuestSide->nGameSeed : 0;   // 0161
    tEvent.nTargetX = gbQuestTarget ? gnQuestTargetX : nX;   // 0339
    tEvent.nTargetY = gbQuestTarget ? gnQuestTargetY : nY;
    gbQuestTarget = 0;
    gbQuestTalkTaken = 0;
    gbQuestItemRemove = 0;
    QuestRetryDrops();   // 0342
    QuestRetryItems();   // 0345
    QuestRetryObjects();   // 0348
    const int nOuterEvent = gnQuestEvent;
    gnQuestEvent = nEvent;
    // the ItemUser and User commands act on the event's player (0176), as for an item he uses or an object he operates
    const IblisItemUseSide* pOuterUser = gpItemUseSide;
    if (gpQuestSide && gpQuestSide->pUserSide)
        gpItemUseSide = static_cast<const IblisItemUseSide*>(gpQuestSide->pUserSide);
    static const char* const aszNames[] = { "?", "enter", "kill", "pickup", "drop", "use", "object", "talk", "join", "menu" };
    const std::string sWas = Initialising();
    for (const auto& pMod : State().aMods)   // load order
    {
        for (const auto& tEntry : Behaviours())
        {
            if (tEntry.second.sKind != "quest.event" || tEntry.second.sMod != pMod->sId)
                continue;
            if (State().bLog)
                AppendFile(State().sBase + "ModLog.txt", "  quest.event " + std::string(aszNames[nEvent >= 1 && nEvent <= 9 ? nEvent : 0])
                    + " -> " + tEntry.first + "\r\n");
            Initialising() = tEntry.second.sMod;
            reinterpret_cast<IblisQuestEventFn>(tEntry.second.pfn)(&tEvent);
        }
    }
    Initialising() = sWas;
    gpItemUseSide = pOuterUser;
    gnQuestEvent = nOuterEvent;
}

// A line for ModLog.txt (-modlog), from the game's side of a mod feature.
extern "C" void IBLIS_ModLogLine(const char* szLine)
{
    if (State().bLog && szLine)
        AppendFile(State().sBase + "ModLog.txt", std::string("  ") + szLine + "\r\n");
}

// The record number of the first row a mod added to the table being parsed, or -1 (IBLIS_ModMergeTable sets it,
// Fog's Excel.cpp reads it, engine/patches/0026). A name column's index is the count of names seen so far, so in a table
// with a name twice (1.14d's monstats.txt has cr_lancer8 twice) every row after the second lags its record by one;
// 1.14d's own rows keep that, and rows a mod adds take their own record number, so a skill's "summon" or a row's
// BaseId naming them reaches them, not the row before.
static int gnIblisLinkAlignFrom = -1;
extern "C" int IBLIS_ModLinkAlignFrom()
{
    return gnIblisLinkAlignFrom;
}

// ---- Row numbers kept per profile (0414) ----
//
// A row's number in itemstatcost, skills, uniqueitems, setitems, magicprefix, magicsuffix and runes is its place in
// the merged table, and a character's save keeps those numbers (an item's stats and affixes, its unique or set
// index, its skills). The rows mods add come after 1.14d's, in load order, so adding a mod or reordering the profile
// moved them, and a saved item then named another mod's stat. A profile keeps the place each added row got, by
// name, in Profiles\<profile>.ids: each later start puts every added row back at its place, a row whose mod is gone
// leaves a blank row ("iblis-unused-<n>") so nothing after it moves, and rows new to the profile take the next places.
// Without a profile nothing is kept, and 1.14d's own rows never move.
namespace
{
const char* const kKeptTables[] = { "itemstatcost", "skills", "uniqueitems", "setitems", "magicprefix", "magicsuffix", "runes" };

struct RowRegistry
{
    bool bLoaded = false;
    std::map<std::string, std::vector<std::string>> aPlaces;   // a table's added rows by place: name, a tab, its count
    std::string sLayout;                                        // what the lock takes: every kept table's places
    std::vector<std::pair<std::string, std::string>> aLayouts;  // its parts, a table's each, in the order they were first loaded
};

RowRegistry& Registry()
{
    static RowRegistry sRegistry;
    return sRegistry;
}

std::string RegistryPath()
{
    const ModState& tState = State();
    return tState.sProfile.empty() ? std::string() : tState.sBase + "Profiles\\" + tState.sProfile + ".ids";
}

void LoadRegistry()
{
    RowRegistry& tRegistry = Registry();
    if (tRegistry.bLoaded)
        return;
    tRegistry.bLoaded = true;
    const std::string sPath = RegistryPath();
    if (sPath.empty() || !IsFile(sPath))
        return;
    std::vector<std::string>* pPlaces = nullptr;
    for (const std::string& sLine : SplitLines(ReadDiskFile(sPath)))
    {
        if (sLine.empty() || sLine[0] == '#')
            continue;
        if (sLine[0] == '[' && sLine.back() == ']')
        {
            pPlaces = &tRegistry.aPlaces[Lower(sLine.substr(1, sLine.size() - 2))];
            continue;
        }
        const std::vector<std::string> aCells = SplitTabs(sLine);
        if (!pPlaces || aCells.size() < 3)
            Fail(sPath + ": \"" + sLine + "\" isn't a [table] line or a place, a row's name and which of the rows with that name.");
        const size_t nPlace = static_cast<size_t>(std::atoi(aCells[0].c_str()));
        if (nPlace != pPlaces->size())
            Fail(sPath + ": the places in a table go 0, 1, 2 and on (\"" + sLine + "\").");
        pPlaces->push_back(Lower(aCells[1]) + "\t" + aCells[2]);
    }
}

void SaveRegistry()
{
    const std::string sPath = RegistryPath();
    if (sPath.empty())
        return;
    std::string sText = "# Iblis Engine: where the rows this profile's mods add are kept, so a character's items keep their\r\n"
                        "# stats, affixes and skills when mods are added or reordered (docs/MODDING.md, \"Row numbers\").\r\n"
                        "# Each line is a place after 1.14d's last row, the name of the row kept there, and which of the\r\n"
                        "# added rows with that name it is (1 the first; magicprefix has names twice). Written by the game.\r\n";
    for (const auto& tTable : Registry().aPlaces)
    {
        sText += "[" + tTable.first + "]\r\n";
        for (size_t i = 0; i < tTable.second.size(); ++i)
            sText += std::to_string(i) + "\t" + tTable.second[i] + "\r\n";
    }
    if (!WriteDiskFile(sPath, sText))
        Fail("Can't write " + sPath + ".");
}
}

// Puts the rows mods added to a kept table at the places the profile's registry gives them ("Row numbers kept per
// profile" above).
// aBaseKeys are 1.14d's rows' keys in order (renamed rows stay in place; only a removed one moves the rest). Returns true when it changed the table (a blank row in a gone row's place
// counts), so the merged table is used even when no mod patched it now.
static bool KeepRowNumbers(const std::string& sTable, const std::vector<std::string>& aBaseKeys, const std::vector<std::string>& aHeader,
                           std::vector<std::vector<std::string>>& aRows, std::string& sNotes)
{
    if (RegistryPath().empty() || std::find(std::begin(kKeptTables), std::end(kKeptTables), sTable) == std::end(kKeptTables))
        return false;
    LoadRegistry();
    RowRegistry& tRegistry = Registry();
    std::vector<std::string>& aPlaces = tRegistry.aPlaces[sTable];
    const size_t nBase = aBaseKeys.size();
    if (gbIblisBaseRowRemoved || aRows.size() < nBase)
    {
        // a patch removed one of 1.14d's rows (*remove), so the rows after it moved: places can't be kept here
        sNotes += "  " + sTable + ".txt: a patch removed one of 1.14d's rows, so its added rows' numbers aren't kept\r\n";
        return false;
    }
    // the added rows' keys: their name, a tab (no name has one) and which of the added rows with that name it is,
    // 1 the first, for a name that comes again (magicprefix's)
    std::map<std::string, size_t> aByKey;
    std::map<std::string, int> aSeen;
    std::vector<std::string> aKeys;
    for (size_t i = nBase; i < aRows.size(); ++i)
    {
        const std::string sName = aRows[i].empty() ? std::string() : Lower(aRows[i][0]);
        const std::string sKey = sName + "\t" + std::to_string(++aSeen[sName]);
        aKeys.push_back(sKey);
        aByKey[sKey] = i;
    }
    std::vector<std::vector<std::string>> aTail;
    std::vector<bool> aPlaced(aRows.size(), false);
    bool bChanged = false, bBlank = false;
    for (size_t nPlace = 0; nPlace < aPlaces.size(); ++nPlace)
    {
        const auto it = aByKey.find(aPlaces[nPlace]);
        if (it != aByKey.end() && !aPlaced[it->second])
        {
            aTail.push_back(aRows[it->second]);
            aPlaced[it->second] = true;
            continue;
        }
        std::vector<std::string> aBlank(aHeader.size());
        if (!aBlank.empty())
            aBlank[0] = "iblis-unused-" + std::to_string(nBase + nPlace);
        aTail.push_back(aBlank);
        bBlank = true;
    }
    for (size_t i = nBase; i < aRows.size(); ++i)
    {
        if (aPlaced[i])
            continue;
        aTail.push_back(aRows[i]);
        aPlaces.push_back(aKeys[i - nBase]);
        bChanged = true;
    }
    aRows.resize(nBase);
    aRows.insert(aRows.end(), aTail.begin(), aTail.end());
    std::string sLayout = sTable + ":";
    for (const std::string& sKey : aPlaces)
        sLayout += sKey + ",";
    // the tables load again for each game: a table's part takes the place of its last. It was added once more, so the lock
    // changed with every game and a player's second one was refused by a host in his first ("different mods")
    const auto itPart = std::find_if(tRegistry.aLayouts.begin(), tRegistry.aLayouts.end(), [&](const auto& tPart) { return tPart.first == sTable; });
    if (itPart == tRegistry.aLayouts.end())
        tRegistry.aLayouts.emplace_back(sTable, sLayout);
    else
        itPart->second = sLayout;
    tRegistry.sLayout.clear();
    for (const auto& tPart : tRegistry.aLayouts)
        tRegistry.sLayout += tPart.second + ";";
    if (bChanged)
        SaveRegistry();
    return bChanged || bBlank || !aPlaces.empty();
}

// (0645) With a mod's loot filter, each .wav in LootSounds beside the game is a sounds.txt row after all others, a copy
// of the rune's: "file:x.wav", played through the game's own mixer and volume. The names' length is SoundHdr.cpp's limit.
static bool LootSoundRows(const ModState& tState, const std::vector<std::string>& aHeader, std::vector<std::vector<std::string>>& aRows)
{
    gaLootSoundFiles.clear();
    bool bFilter = false;
    for (const auto& pMod : tState.aMods)
        bFilter = bFilter || pMod->pLootFilter;
    size_t nFile = 0;
    while (nFile < aHeader.size() && Lower(aHeader[nFile]) != "filename")
        ++nFile;
    std::vector<std::string> aLike;
    for (const auto& aRow : aRows)
        if (!aRow.empty() && Lower(aRow[0]) == "item_rune")
            aLike = aRow;
    if (!bFilter || nFile >= aLike.size())
        return false;
    ListFolder(ExeFolder() + "LootSounds\\", "", gaLootSoundFiles, 16);
    gaLootSoundFiles.erase(std::remove_if(gaLootSoundFiles.begin(), gaLootSoundFiles.end(), [](const std::string& s) {
        return s.size() < 5 || s.size() > 48 || s.compare(s.size() - 4, 4, ".wav") || s.find_first_of("\t\"") != std::string::npos;
    }), gaLootSoundFiles.end());
    std::sort(gaLootSoundFiles.begin(), gaLootSoundFiles.end());
    if (gaLootSoundFiles.size() > 64)
        gaLootSoundFiles.resize(64);
    while (!aRows.empty() && (aRows.back().empty() || aRows.back()[0].empty()))
        aRows.pop_back();
    for (const std::string& sName : gaLootSoundFiles)
    {
        aLike[0] = "file:" + sName;
        aLike[nFile] = "LootSounds\\" + sName;
        aRows.push_back(aLike);
    }
    return !gaLootSoundFiles.empty();
}

extern "C" void* IBLIS_ModMergeTable(const char* szTable, const void* pBase, int nBaseSize, int* pnSize)
{
    ModState& tState = const_cast<ModState&>(State());
    gnIblisLinkAlignFrom = -1;
    if (pnSize)
        *pnSize = 0;
    if (!tState.bActive || !szTable || !pBase || nBaseSize <= 0)
        return nullptr;
    const std::string sTable = Lower(szTable);
    std::vector<std::string> aLines = SplitLines(std::string(static_cast<const char*>(pBase), static_cast<size_t>(nBaseSize)));
    if (aLines.empty())
        return nullptr;
    std::vector<std::string> aHeader = SplitTabs(aLines[0]);
    std::vector<std::vector<std::string>> aRows;
    aRows.reserve(aLines.size());
    for (size_t i = 1; i < aLines.size(); ++i)
        aRows.push_back(SplitTabs(aLines[i]));
    std::map<std::string, FieldSet> aSet;
    std::string sConflicts, sApplied;
    gnIblisBaseRows = aRows.size();
    gbIblisBaseRowRemoved = false;
    for (const char* szStage : kStages)
    {
        for (auto& pMod : tState.aMods)
        {
            const std::string sPatch = ReadModFile(*pMod, PatchPath(szStage, sTable));
            if (sPatch.empty())
                continue;
            ApplyPatch(*pMod, szStage, sTable, sPatch, aHeader, aRows, aSet, sConflicts);
            sApplied += (sApplied.empty() ? "" : ", ") + pMod->sId + " (" + szStage + ")";
        }
    }
    {
        std::vector<std::string> aBaseKeys;
        for (size_t i = 1; i < aLines.size(); ++i)
        {
            aBaseKeys.push_back(Lower(FirstCell(aLines[i])));
        }
        if (KeepRowNumbers(sTable, aBaseKeys, aHeader, aRows, sConflicts) && sApplied.empty())
            sApplied = "the profile's kept row numbers (" + RegistryPath() + ")";
    }
    if (sTable == "sounds" && LootSoundRows(tState, aHeader, aRows))
        sApplied += (sApplied.empty() ? "" : ", ") + std::string("LootSounds");
    NumberAddedRows(sTable, aHeader, aRows);
    if (sTable == "soundenviron")
    {
        // (0310) the rows' Handles, and a sound named in place of its number (Song, the ambiences and events) as its
        // sounds.txt row: the client parses sounds.txt, mods' rows included, before this table (IBLIS_ModSoundNames)
        gaSoundEnvironByName.clear();
        gaModSongs.clear();
        std::set<std::string> aBaseNames;
        for (size_t i = 1; i < aLines.size(); ++i)
        {
            aBaseNames.insert(Lower(FirstCell(aLines[i])));
        }
        int nSongColumn = -1;
        for (size_t nColumn = 0; nColumn < aHeader.size(); ++nColumn)
        {
            const std::string sName = Lower(aHeader[nColumn]);
            if (sName == "song")
                nSongColumn = (int)nColumn;
            if (sName != "song" && sName != "day ambience" && sName != "night ambience" && sName != "day event" && sName != "night event")
                continue;
            for (auto& aRow : aRows)
            {
                if (nColumn >= aRow.size() || aRow[nColumn].empty())
                    continue;
                const std::string& sValue = aRow[nColumn];
                if (sValue.find_first_not_of("0123456789-") == std::string::npos)
                    continue;
                const auto it = gaSoundByName.find(Lower(sValue));
                if (it == gaSoundByName.end())
                    Fail("soundenviron.txt: the row \"" + aRow[0] + "\" names the sound \"" + sValue + "\" in \"" + aHeader[nColumn] + "\", which sounds.txt hasn't.");
                aRow[nColumn] = std::to_string(it->second);
            }
        }
        int nRecord = 0;
        for (const auto& aRow : aRows)
        {
            if (aRow.empty() || aRow[0].empty())
                continue;
            gaSoundEnvironByName.emplace(Lower(aRow[0]), nRecord++);
            if (nSongColumn >= 0 && (size_t)nSongColumn < aRow.size() && !aBaseNames.count(Lower(aRow[0])))
            {
                const int nSong = std::atoi(aRow[(size_t)nSongColumn].c_str());
                if (nSong > 0)
                    gaModSongs.insert(nSong);
            }
        }
    }
    if (sApplied.empty())
        return nullptr;
    if (sTable == "treasureclassex")
    {
        // 1.14d's treasureclassex.txt ends with a row whose name is empty, and its loader stops at the first such row
        // (DATATBLS_CompileTreasureClassExTxt), so rows a mod adds go before it (engine/patches/0057)
        std::stable_partition(aRows.begin(), aRows.end(), [](const std::vector<std::string>& aRow) { return !aRow.empty() && !aRow[0].empty(); });
    }
    {
        // The first row whose name the table didn't have: its record number, "Expansion" lines not counted.
        std::set<std::string> aBaseNames;
        for (size_t i = 1; i < aLines.size(); ++i)
        {
            aBaseNames.insert(Lower(FirstCell(aLines[i])));
        }
        int nRecord = 0;
        for (const auto& aRow : aRows)
        {
            if (!aRow.empty() && aRow[0] == "Expansion")
                continue;
            if (!aRow.empty() && !aRow[0].empty() && !aBaseNames.count(Lower(aRow[0])))
            {
                gnIblisLinkAlignFrom = nRecord;
                break;
            }
            ++nRecord;
        }
    }
    // properties.txt's codes and skills.txt's names by record, for D2R's property groups (PropertyGroups below)
    if (sTable == "itemstatcost")   // (0225) the stats by name, for kStrColumns that name one
    {
        auto& aNames = StatNames();
        aNames.clear();
        for (const auto& aRow : aRows)
            if (!aRow.empty() && aRow[0] != "Expansion")
                aNames.push_back(Lower(aRow[0]));
    }
    if (sTable == "skills")
    {
        auto& aNames = SkillNames();
        aNames.clear();
        for (const auto& aRow : aRows)
            if (!aRow.empty() && aRow[0] != "Expansion")
                aNames.push_back(Lower(aRow[0]));
    }
    if (sTable == "properties")
    {
        auto& aCodes = PropertyCodes();
        aCodes.clear();
        for (const auto& aRow : aRows)
            if (!aRow.empty() && aRow[0] != "Expansion")
                aCodes.push_back(Lower(aRow[0]));
    }
    if (sTable == "monstats")   // each record's Id, for a combat.hit behaviour (0316)
    {
        auto& aIds = MonsterIds();
        aIds.clear();
        for (const auto& aRow : aRows)
            if (!aRow.empty() && aRow[0] != "Expansion")
                aIds.push_back(aRow[0]);
    }
    // The engine's own columns (IsEngineColumn): kept by row, then left out of what the game parses.
    const size_t nTableColumns = SplitTabs(aLines[0]).size();
    // kStrColumns: likewise, as text (0225)
    for (int nId = 0; nId < knStrColumns; ++nId)
    {
        if (sTable != kStrColumns[nId][0])
            continue;
        std::vector<std::string>& aValues = StrColumnValues()[nId];
        aValues.clear();
        for (size_t nColumn = sTable == "hireling" ? 0 : nTableColumns; nColumn < aHeader.size(); ++nColumn)   // hireling.txt's are 1.14d's own (0537)
        {
            if (Lower(aHeader[nColumn]) != kStrColumns[nId][1])
                continue;
            for (const auto& aRow : aRows)
            {
                if (!aRow.empty() && aRow[0] == "Expansion")
                    continue;
                std::string sValue = nColumn < aRow.size() ? aRow[nColumn] : std::string();
                if (sValue.size() >= 2 && sValue.front() == '"' && sValue.back() == '"')
                    sValue = sValue.substr(1, sValue.size() - 2);
                aValues.push_back(sValue);
            }
        }
    }
    // kIntColumns: by record ("Expansion" lines not counted), cleared for a table loaded without them
    for (int nId = 0; nId < knIntColumns; ++nId)
    {
        if (sTable != kIntColumns[nId][0])
            continue;
        std::vector<int>& aValues = IntColumnValues()[nId];
        aValues.clear();
        IntColumnPresent()[(size_t)nId] = false;
        for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
        {
            if (Lower(aHeader[nColumn]) != kIntColumns[nId][1])
                continue;
            IntColumnPresent()[(size_t)nId] = true;
            for (const auto& aRow : aRows)
            {
                if (!aRow.empty() && aRow[0] == "Expansion")
                    continue;
                aValues.push_back(nColumn < aRow.size() && !aRow[nColumn].empty() ? std::atoi(aRow[nColumn].c_str()) : 0);
            }
        }
    }
    if (aHeader.size() > nTableColumns)
    {
        if (sTable == "monstats" || sTable == "superuniques")
        {
            // the Terror Zone treasure columns, by record ("Expansion" lines not counted)
            const bool bSuper = sTable == "superuniques";
            std::vector<size_t> aRecords;
            for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                if (aRows[nRow].empty() || aRows[nRow][0] != "Expansion")
                    aRecords.push_back(nRow);
            if (bSuper)
                SuperUniqueTerrorTreasure().assign(aRecords.size(), std::array<std::string, 3>{});
            else
                MonsterTerrorTreasure().assign(aRecords.size(), std::array<std::string, 12>{});
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                const std::string sName = Lower(aHeader[nColumn]);
                int nSlot = -1;
                const int nDifficulty = sName.find("(n)") != std::string::npos ? 1 : sName.find("(h)") != std::string::npos ? 2 : 0;
                if (bSuper && sName.find("desecrated") != std::string::npos)
                    nSlot = nDifficulty;
                else if (!bSuper && sName.compare(0, 23, "treasureclassdesecrated") == 0)
                    nSlot = nDifficulty * 4 + (sName.find("champ") != std::string::npos ? 1 : sName.find("unique") != std::string::npos ? 2 : 0);
                else if (!bSuper && sName.compare(0, 19, "treasureclassherald") == 0)
                    nSlot = nDifficulty * 4 + 3;
                if (nSlot < 0)
                    continue;
                for (size_t nRecord = 0; nRecord < aRecords.size(); ++nRecord)
                {
                    const auto& aRow = aRows[aRecords[nRecord]];
                    if ((size_t)nColumn >= aRow.size() || aRow[nColumn].empty())
                        continue;
                    std::string sValue = aRow[nColumn];
                    if (sValue.size() >= 2 && sValue.front() == '"' && sValue.back() == '"')
                        sValue = sValue.substr(1, sValue.size() - 2);
                    if (bSuper)
                        SuperUniqueTerrorTreasure()[nRecord][(size_t)nSlot] = sValue;
                    else
                        MonsterTerrorTreasure()[nRecord][(size_t)nSlot] = sValue;
                }
            }
        }
        if (sTable == "monstats")
        {
            auto& aBound = MonsterBoundMaxHp();
            aBound.clear();
            for (const auto& aRow : aRows)
                if (aRow.empty() || aRow[0] != "Expansion")
                    aBound.push_back(std::make_pair(0, 0));
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                const std::string sName = Lower(aHeader[nColumn]);
                if (sName != "boundmaxhp" && sName != "boundmaxhpplayer")
                    continue;
                size_t nRecord = 0;
                for (const auto& aRow : aRows)
                {
                    if (!aRow.empty() && aRow[0] == "Expansion")
                        continue;
                    if (nColumn < aRow.size() && !aRow[nColumn].empty())
                        (sName == "boundmaxhp" ? aBound[nRecord].first : aBound[nRecord].second) = std::atoi(aRow[nColumn].c_str());
                    ++nRecord;
                }
            }
            auto& aBindHp = MonsterBindHp();
            aBindHp.clear();
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
                if (Lower(aHeader[nColumn]) == "bindhp")
                    for (const auto& aRow : aRows)
                    {
                        if (!aRow.empty() && aRow[0] == "Expansion")
                            continue;
                        const bool bSet = nColumn < aRow.size() && !aRow[nColumn].empty();
                        aBindHp.push_back(bSet ? std::atoi(aRow[nColumn].c_str()) : -1);
                    }
        }
        if (sTable == "treasureclassex")
        {
            auto& aConditions = TcConditions();
            aConditions.clear();
            for (const auto& aRow : aRows)
                if (aRow.empty() || aRow[0] != "Expansion")
                    aConditions.push_back(std::string());
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                if (Lower(aHeader[nColumn]) != "conditioncalc")
                    continue;
                size_t nRecord = 0;
                for (const auto& aRow : aRows)
                {
                    if (!aRow.empty() && aRow[0] == "Expansion")
                        continue;
                    if (nColumn < aRow.size())
                    {
                        std::string sValue = aRow[nColumn];
                        if (sValue.size() >= 2 && sValue.front() == '"' && sValue.back() == '"')
                            sValue = sValue.substr(1, sValue.size() - 2);
                        aConditions[nRecord] = sValue;
                    }
                    ++nRecord;
                }
            }
        }
        if (sTable == "itemstatcost")
        {
            auto& aDisplay = StatAdvDisplay();
            aDisplay.clear();
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                if (Lower(aHeader[nColumn]) != "advdisplay")
                    continue;
                aDisplay.assign(aRows.size(), 0);
                for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                    if (nColumn < aRows[nRow].size() && !aRows[nRow][nColumn].empty())
                        aDisplay[nRow] = std::atoi(aRows[nRow][nColumn].c_str());
            }
        }
        if (sTable == "hireling")
        {
            static const char* const kClassCodes[] = { "ama", "sor", "nec", "pal", "bar", "dru", "ass", "war" };
            auto& aExtra = HirelingExtra();
            aExtra.clear();
            for (const auto& aRow : aRows)
                if (aRow.empty() || aRow[0] != "Expansion")
                    aExtra.push_back(std::make_pair(-1, -1));
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                const std::string sName = Lower(aHeader[nColumn]);
                if (sName != "hiringmaxleveldifference" && sName != "equivalentcharclass")
                    continue;
                size_t nRecord = 0;
                for (const auto& aRow : aRows)
                {
                    if (!aRow.empty() && aRow[0] == "Expansion")
                        continue;
                    if (nColumn < aRow.size() && !aRow[nColumn].empty())
                    {
                        if (sName == "hiringmaxleveldifference")
                            aExtra[nRecord].first = std::atoi(aRow[nColumn].c_str());
                        else
                            for (int nClass = 0; nClass < 8; ++nClass)
                                if (Lower(aRow[nColumn]) == kClassCodes[nClass])
                                    aExtra[nRecord].second = nClass;
                    }
                    ++nRecord;
                }
            }
        }
        if (sTable == "uniqueitems")
        {
            auto& aSpawnable = UniqueSpawnable();
            aSpawnable.clear();
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                if (Lower(aHeader[nColumn]) != "spawnable")
                    continue;
                for (const auto& aRow : aRows)
                    if (aRow.empty() || aRow[0] != "Expansion")
                        aSpawnable.push_back(nColumn >= aRow.size() || aRow[nColumn].empty() || std::atoi(aRow[nColumn].c_str()) != 0);
            }
        }
        if (sTable == "uniqueitems" || sTable == "weapons" || sTable == "armor" || sTable == "misc")
        {
            auto& aWeights = CloneWeights()[sTable];
            aWeights.clear();
            for (const auto& aRow : aRows)
                if (aRow.empty() || aRow[0] != "Expansion")
                    aWeights.push_back(0);
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                if (Lower(aHeader[nColumn]) != "diablocloneweight")
                    continue;
                size_t nRecord = 0;
                for (const auto& aRow : aRows)
                {
                    if (!aRow.empty() && aRow[0] == "Expansion")
                        continue;
                    if (nColumn < aRow.size())
                        aWeights[nRecord] = std::atoi(aRow[nColumn].c_str());
                    ++nRecord;
                }
            }
        }
        if (sTable == "states")
        {
            auto& aFlags = StateSunderFlags();
            aFlags.clear();
            for (const auto& aRow : aRows)
                if (aRow.empty() || aRow[0] != "Expansion")
                    aFlags.push_back(0);
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                const std::string sName = Lower(aHeader[nColumn]);
                const int nBit = sName == "sunderfull" ? 1 : sName == "sunder-res-reduce" ? 2 : sName == "showitems" ? 4 : 0;
                if (!nBit)
                    continue;
                size_t nState = 0;
                for (const auto& aRow : aRows)
                {
                    if (!aRow.empty() && aRow[0] == "Expansion")
                        continue;
                    if (nColumn < aRow.size() && std::atoi(aRow[nColumn].c_str()) != 0)
                        aFlags[nState] |= nBit;
                    ++nState;
                }
            }
        }
        if (sTable == "missiles")
        {
            auto& aRadius = MissileRadius();
            aRadius.assign(aRows.size(), std::string());
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
                if (Lower(aHeader[nColumn]) == "radius")
                    for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                        if (nColumn < aRows[nRow].size())
                        {
                            std::string sValue = aRows[nRow][nColumn];
                            if (sValue.size() >= 2 && sValue.front() == '"' && sValue.back() == '"')
                                sValue = sValue.substr(1, sValue.size() - 2);
                            aRadius[nRow] = sValue;
                        }
        }
        if (sTable == "skills")
        {
            auto& aParams = SkillExtraParams();
            aParams.assign(aRows.size(), std::array<int, 12>{});
            auto& aCalcs = SkillExtraCalcs();
            aCalcs.assign(aRows.size(), std::array<std::string, 6>{});
            auto& aRestrict = SkillItemUseRestrict();
            aRestrict.assign(aRows.size(), 0);
            auto& aRequirements = SkillRequirements();
            aRequirements.assign(aRows.size(), 0);
            auto& aCounts = SkillPassiveReqWeaponCount();
            aCounts.assign(aRows.size(), 0);
            auto& aPassives = SkillExtraPassives();
            aPassives.assign(aRows.size(), std::array<std::string, 18>{});
            auto& aEvents4 = SkillAuraEvent4();
            aEvents4.assign(aRows.size(), std::array<std::string, 2>{});
            for (size_t nColumn = nTableColumns; nColumn < aHeader.size(); ++nColumn)
            {
                const std::string sLower = Lower(aHeader[nColumn]);
                if (sLower == "auraevent4" || sLower == "auraeventfunc4")
                {
                    for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                        if (nColumn < aRows[nRow].size())
                            aEvents4[nRow][sLower == "auraeventfunc4" ? 1 : 0] = aRows[nRow][nColumn];
                    continue;
                }
                if (sLower.compare(0, 11, "passivestat") == 0 || sLower.compare(0, 11, "passivecalc") == 0)
                {
                    const int nPassive = std::atoi(sLower.c_str() + 11);
                    const int bCalc = sLower[7] == 'c';
                    for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                        if (nColumn < aRows[nRow].size() && nPassive >= 6 && nPassive <= 14)
                        {
                            std::string sValue = aRows[nRow][nColumn];
                            if (sValue.size() >= 2 && sValue.front() == '"' && sValue.back() == '"')
                                sValue = sValue.substr(1, sValue.size() - 2);
                            aPassives[nRow][static_cast<size_t>((nPassive - 6) * 2 + bCalc)] = sValue;
                        }
                    continue;
                }
                if (Lower(aHeader[nColumn]) == "passivereqweaponcount")
                {
                    for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                        if (nColumn < aRows[nRow].size())
                            aCounts[nRow] = (unsigned char)(std::atoi(aRows[nRow][nColumn].c_str()) & 3);
                    continue;
                }
                const int nRequirement = Lower(aHeader[nColumn]) == "requiresweapon" ? 1 : Lower(aHeader[nColumn]) == "requirespettype" ? 2
                    : Lower(aHeader[nColumn]) == "periodicclearaura" ? 4 : 0;
                if (nRequirement)
                {
                    for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                        if (nColumn < aRows[nRow].size() && std::atoi(aRows[nRow][nColumn].c_str()) != 0)
                            aRequirements[nRow] |= (unsigned char)nRequirement;
                    continue;
                }
                if (Lower(aHeader[nColumn]) == "itemuserestrict")
                {
                    for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                        if (nColumn < aRows[nRow].size())
                            aRestrict[nRow] = std::atoi(aRows[nRow][nColumn].c_str()) != 0;
                    continue;
                }
                if (Lower(aHeader[nColumn]).compare(0, 4, "calc") == 0)
                {
                    const int nCalc = std::atoi(aHeader[nColumn].c_str() + 4);
                    for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                        if (nColumn < aRows[nRow].size() && nCalc >= 5 && nCalc <= 10)
                        {
                            std::string sValue = aRows[nRow][nColumn];
                            if (sValue.size() >= 2 && sValue.front() == '"' && sValue.back() == '"')
                                sValue = sValue.substr(1, sValue.size() - 2);
                            aCalcs[nRow][static_cast<size_t>(nCalc - 5)] = sValue;
                        }
                    continue;
                }
                const int nParam = std::atoi(aHeader[nColumn].c_str() + 5);
                for (size_t nRow = 0; nRow < aRows.size(); ++nRow)
                    if (nColumn < aRows[nRow].size())
                        aParams[nRow][static_cast<size_t>(nParam - 9)] = std::atoi(aRows[nRow][nColumn].c_str());
            }
        }
        for (auto& aRow : aRows)
            if (aRow.size() > nTableColumns)
                aRow.resize(nTableColumns);
    }
    std::string sText = aLines[0] + "\r\n";
    for (const auto& aRow : aRows)
    {
        for (size_t i = 0; i < aRow.size(); ++i)
            sText += (i ? "\t" : "") + aRow[i];
        sText += "\r\n";
    }
    if (tState.bLog)
    {
        // The merged table as the game reads it, for checking a patch: ModMerged\<table>.txt next to the exe.
        const std::string sMerged = tState.sBase + "ModMerged\\" + sTable + ".txt";
        CreateDirectoryA((tState.sBase + "ModMerged").c_str(), nullptr);
        HANDLE hMerged = CreateFileA(sMerged.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (hMerged != INVALID_HANDLE_VALUE)
        {
            DWORD nWritten = 0;
            WriteFile(hMerged, sText.data(), static_cast<DWORD>(sText.size()), &nWritten, nullptr);
            CloseHandle(hMerged);
        }
        AppendFile(tState.sBase + "ModLog.txt", "  table " + sTable + ".txt  <-  patched by " + sApplied + " (merged: " + sMerged + ")\r\n");
    }
    if (HasFlag("modreport"))
        AppendFile(tState.sBase + "ModReport.txt", "\r\nTable " + sTable + ".txt, patched by " + sApplied + "; fields set by more than one mod:\r\n" + (sConflicts.empty() ? std::string("  none\r\n") : sConflicts));
    char* pOut = static_cast<char*>(std::malloc(sText.size() + 1));
    if (!pOut)
        return nullptr;
    std::memcpy(pOut, sText.data(), sText.size());
    pOut[sText.size()] = 0;
    if (pnSize)
        *pnSize = static_cast<int>(sText.size());
    return pOut;
}

extern "C" void IBLIS_ModFree(void* p)
{
    std::free(p);
}

// The multiplayer content lock (E6, docs/MODDING.md "Multiplayer"). A game's players must have the same gameplay
// mods: the same ids, versions and file contents, in the same load order. Visual mods may differ per player, and
// server mods run only on the host, so neither is in the lock. The lock is a text, one line per gameplay mod
// ("id version hash"), and a 32-bit token from its hash, which a client sends in the join packet (0x68) in the
// constant 1.14d's server never reads (nKey2), and checks with CCMD_CanClientJoinGame (engine/patches/0094).
// Without a profile nothing changes: the packet is 1.14d's and the host answers as 1.14d does.
namespace
{
const unsigned int kStockJoinKey = 0x91A519B6;    // nKey2 as 1.14d's client sends it
const unsigned int kNoLockToken = 0x1B115000;     // an engine client with a profile and no gameplay mods
const unsigned int kSameProcessToken = 0x1B115001;   // (0415) a single-player client: its host is its own process
const int kStockVersion = 0xE;
const int kLockedVersion = 0x4900000E;            // a client with gameplay mods: 1.14d's hosts refuse it (0x10)
const unsigned int IBLIS_LOCK_ERROR = 0x30;       // the server error code for "different mods" (1.14d uses 1 to 26)

std::uint64_t Fnv64(const void* pData, size_t nSize, std::uint64_t nHash)
{
    const unsigned char* p = static_cast<const unsigned char*>(pData);
    for (size_t i = 0; i < nSize; ++i)
    {
        nHash ^= p[i];
        nHash *= 0x100000001B3ull;
    }
    return nHash;
}

// The CRC-32 a zip file gives its entries (polynomial 0xEDB88320), for the content lock: a folder or .mpq mod's file is
// read and summed; a .zip mod's is taken from its central directory, so the same files lock alike however packed
std::uint32_t Crc32(const void* pData, size_t nSize)
{
    static std::uint32_t aTable[256];
    static bool bTable = false;
    if (!bTable)
    {
        for (std::uint32_t i = 0; i < 256; ++i)
        {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            aTable[i] = c;
        }
        bTable = true;
    }
    const unsigned char* p = static_cast<const unsigned char*>(pData);
    std::uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < nSize; ++i)
        c = aTable[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

struct ContentLock
{
    bool bReady = false;
    bool bEmpty = true;       // no gameplay mods: the join packet keeps 1.14d's version
    std::string sText;        // the lock's lines
    std::string sExempt;      // the visual and server mods, for the report
    unsigned int nToken = 0;
    std::string sModsText;    // the mods' lines alone, and their hash, before the row numbers' line (0414)
    std::uint64_t nModsHash = 0;
    std::string sLayout;      // the kept row numbers the token was made with
};

std::string Hex(std::uint64_t n, int nDigits)
{
    static const char* kDigits = "0123456789abcdef";
    std::string s(static_cast<size_t>(nDigits), '0');
    for (int i = nDigits - 1; i >= 0; --i, n >>= 4)
        s[static_cast<size_t>(i)] = kDigits[n & 15];
    return s;
}

void LockToken(ContentLock& tLock);

const ContentLock& Lock()
{
    static ContentLock sLock;
    if (sLock.bReady)
    {
        // (0414) the tables merged since: the token takes the row numbers they kept
        if (sLock.sLayout != Registry().sLayout)
            LockToken(sLock);
        return sLock;
    }
    sLock.bReady = true;
    ModState& tState = const_cast<ModState&>(State());
    std::uint64_t nAll = 0xCBF29CE484222325ull;
    for (const auto& pMod : tState.aMods)
    {
        // A classic mod (no manifest) changes whatever its files change, so it is locked as gameplay.
        const std::string sKind = pMod->bManifest ? pMod->sKind : std::string("gameplay");
        const std::string sVersion = pMod->bManifest ? pMod->sVersion : std::string("-");
        if (sKind != "gameplay")
        {
            sLock.sExempt += "  " + pMod->sId + " " + sVersion + ", " + sKind + "\r\n";
            continue;
        }
        // The mod's files by name, each name, size and CRC-32; manifest.json too (the rules and the version). A .zip
        // mod's sizes and sums come from its central directory, unread: summing its bytes meant unpacking the whole
        // mod into the cache on the first join, which with a big mod outlasted the join's wait.
        std::vector<std::string> aFiles = ModFiles(*pMod);
        if (pMod->bManifest)
            aFiles.push_back("manifest.json");
        for (std::string& sFile : aFiles)
            sFile = Lower(sFile);
        std::sort(aFiles.begin(), aFiles.end());
        aFiles.erase(std::unique(aFiles.begin(), aFiles.end()), aFiles.end());
        std::uint64_t nHash = 0xCBF29CE484222325ull;
        for (const std::string& sFile : aFiles)
        {
            std::uint64_t nSize = 0;
            std::uint32_t nCrc = 0;
            const auto itZip = pMod->eKind == Mod::Zip && sFile != "manifest.json" ? pMod->aZip.find(sFile) : pMod->aZip.end();
            if (itZip != pMod->aZip.end())
            {
                nSize = itZip->second.nSize;
                nCrc = itZip->second.nCrc;
            }
            else
            {
                const std::string sBytes = sFile == "manifest.json" ? ManifestText(*pMod) : ReadModFile(*pMod, sFile);
                nSize = sBytes.size();
                nCrc = Crc32(sBytes.data(), sBytes.size());
            }
            nHash = Fnv64(sFile.data(), sFile.size() + 1, nHash);
            nHash = Fnv64(&nSize, sizeof(nSize), nHash);
            nHash = Fnv64(&nCrc, sizeof(nCrc), nHash);
        }
        const std::string sLine = pMod->sId + " " + sVersion + " " + Hex(nHash, 16);
        sLock.sText += sLine + "\r\n";
        nAll = Fnv64(sLine.data(), sLine.size() + 1, nAll);
        sLock.bEmpty = false;
    }
    sLock.sModsText = sLock.sText;
    sLock.nModsHash = nAll;
    LockToken(sLock);
    return sLock;
}

// The lock's token from the mods' lines and, with a profile that keeps row numbers, those numbers (0414): two
// profiles with the same mods can number their added rows differently, and then their saves and tables disagree.
void LockToken(ContentLock& tLock)
{
    std::uint64_t nAll = tLock.nModsHash;
    tLock.sText = tLock.sModsText;
    tLock.sLayout = Registry().sLayout;
    if (!tLock.bEmpty && !tLock.sLayout.empty())
    {
        const std::string sLine = "row numbers " + Hex(Fnv64(tLock.sLayout.data(), tLock.sLayout.size(), 0xCBF29CE484222325ull), 16);
        tLock.sText += sLine + "\r\n";
        nAll = Fnv64(sLine.data(), sLine.size() + 1, nAll);
    }
    if (tLock.bEmpty)
        tLock.nToken = kNoLockToken;
    else
    {
        tLock.nToken = static_cast<unsigned int>(nAll ^ (nAll >> 32));
        if (tLock.nToken == kStockJoinKey || tLock.nToken == kNoLockToken || tLock.nToken == kSameProcessToken)
            tLock.nToken ^= 2;
    }
}

std::string TokenText(unsigned int nToken)
{
    return Hex(nToken, 8);
}

// (0415) Whether the game the client is joining is single player, whose host is this same process with these same
// mods (INV_SendGameLogon sets it from 1.14d's game type before each join). The lock then isn't made: making it reads
// and hashes every file of every gameplay mod, which with big mods was most of entering a game.
bool gbIblisSameProcessGame = false;

// Whether the profile has a gameplay mod (a classic mod counts): the lock's bEmpty, without reading the mods' files.
bool HasGameplayMods()
{
    for (const auto& pMod : State().aMods)
        if (!pMod->bManifest || pMod->sKind == "gameplay")
            return true;
    return false;
}
}

extern "C" void IBLIS_ModLockSameProcess(int bSameProcess)
{
    gbIblisSameProcessGame = bSameProcess != 0;
}

// The join packet's version (client, INV_SendGameLogon): 1.14d's 0xE, or kLockedVersion with gameplay mods.
extern "C" int IBLIS_ModLockVersion(int nVersion)
{
    if (!State().bActive || !HasGameplayMods())
        return nVersion;
    return kLockedVersion;
}

// The join packet's nKey2 (client): 1.14d's constant without a profile, else the lock's token; in a single-player
// game, whose host is this process with these mods, kSameProcessToken (0415).
extern "C" unsigned int IBLIS_ModLockKey(unsigned int nKey)
{
    if (!State().bActive)
        return nKey;
    if (gbIblisSameProcessGame)
        return HasGameplayMods() ? kSameProcessToken : kNoLockToken;
    return Lock().nToken;
}

// The host's answer to a join (CCMD_CanClientJoinGame, in place of 1.14d's version check): 0 to let it go on,
// 0x10 (1.14d's "different version") for a client that isn't the engine, IBLIS_LOCK_ERROR for an engine client
// whose gameplay mods differ.
extern "C" unsigned int IBLIS_ModLockCheck(int nVersion, unsigned int nKey, const char* szClientName)
{
    // (0415) a single-player game's own client: the same process, so the same mods. Only while this process is in a
    // single-player game: a player joining a multiplayer host with this token is checked as below and refused.
    if (gbIblisSameProcessGame && nKey == kSameProcessToken && State().bActive)
    {
        if (State().bLog)
            AppendFile(State().sBase + "ModLog.txt", std::string("Join from \"") + (szClientName ? szClientName : "") + "\": single player, the same process: joined\r\n");
        return 0;
    }
    const bool bEngineClient = nKey != kStockJoinKey;
    const bool bHostEmpty = !State().bActive || Lock().bEmpty;
    const unsigned int nWanted = bHostEmpty ? kNoLockToken : Lock().nToken;
    unsigned int nResult = 0;
    if (!bEngineClient)
        nResult = (nVersion == kStockVersion && bHostEmpty) ? 0 : 0x10;
    else if (nVersion != kStockVersion && nVersion != kLockedVersion)
        nResult = 0x10;   // neither 1.14d's version nor a lock's: another program
    else
        nResult = nKey == nWanted ? 0 : IBLIS_LOCK_ERROR;
    if (State().bActive && State().bLog)
        AppendFile(State().sBase + "ModLog.txt", std::string("Join from \"") + (szClientName ? szClientName : "") + "\": "
            + (bEngineClient ? "lock " + TokenText(nKey) : std::string("1.14d's client")) + ", this game's lock " + TokenText(nWanted) + ": "
            + (nResult == 0 ? "joined" : nResult == 0x10 ? "refused (different version)" : "refused (different mods)") + "\r\n");
    return nResult;
}

// The text an engine client shows when the host refuses it for its mods (GAME_DrawLoadingText, engine/patches/0094).
extern "C" const wchar_t* IBLIS_ModLockRefusedText()
{
    static IblisWideString sText;
    const std::string sMine = State().bActive && !Lock().bEmpty ? "lock " + TokenText(Lock().nToken) : std::string("no gameplay mods");
    sText = Widen("This game's gameplay mods differ from yours (" + sMine + "). Every player needs the host's gameplay mods, at the same versions; see ModReport.txt.");
    return IblisWidePtr(sText);
}

// Crossroads' realms (C10, docs/CROSSROADS.md): the lock as the realm compares it. A client sends it with its realm
// logon (MCP_STARTUP, engine/patches/0105-realm-mod-lock.patch), a game server with its link; the realm answers the
// logon with its game servers' lock, kept here, so a client it refuses can name the mods that differ.
namespace
{
std::string& RealmLock()
{
    static std::string s;
    return s;
}

bool gbRealmTakesOwn = false;   // an open realm: the player's own characters, kept on his computer (C11)
}

int __fastcall FOG_GetSavePath(char* szPath, int nSize);   // the profile's save folder (engine/patches/0001-mod-hooks.patch)

// The lock's token as the join packet carries it (IBLIS_ModLockKey of 1.14d's constant) and its lines, "" with no
// gameplay mods.
extern "C" unsigned int IBLIS_ModLockToken()
{
    return IBLIS_ModLockKey(kStockJoinKey);
}

extern "C" const char* IBLIS_ModLockLines()
{
    return State().bActive && !Lock().bEmpty ? Lock().sText.c_str() : "";
}

// What the realm said its games run (its MCP_STARTUP answer, after the result): "" when it said nothing.
extern "C" void IBLIS_CrossroadsSetRealmLock(const char* pText, int nSize)
{
    RealmLock().assign(pText ? pText : "", pText && nSize > 0 ? static_cast<size_t>(nSize) : 0);
    const size_t nEnd = RealmLock().find('\0');
    // After the lock's text, whether the realm is open (C11).
    gbRealmTakesOwn = nEnd != std::string::npos && nEnd + 1 < RealmLock().size() && RealmLock()[nEnd + 1] == 1;
    if (nEnd != std::string::npos)
        RealmLock().resize(nEnd);
}

// C11: the player's own characters on an open realm. After the realm logon each character of his save folder (his
// profile's) is listed to the realm (Crossroads' kMcpLocalCharacter, 0x50: the name, the size, its save's header,
// which says its class, level and flags), at most 18; pfnSend sends one MCP message (its id first). The save itself
// stays here until a game asks for it.
extern "C" void IBLIS_CrossroadsSendOwnCharacters(int(__cdecl* pfnSend)(const unsigned char* pData, int nSize))
{
    if (!gbRealmTakesOwn || !pfnSend)
        return;
    char szFolder[MAX_PATH] = {};
    FOG_GetSavePath(szFolder, sizeof(szFolder));
    WIN32_FIND_DATAA tFind;
    HANDLE hFind = FindFirstFileA((std::string(szFolder) + "*.d2s").c_str(), &tFind);
    if (hFind == INVALID_HANDLE_VALUE)
        return;
    int nSent = 0;
    do
    {
        std::string sName = tFind.cFileName;
        sName.resize(sName.size() - 4);
        const std::string sSave = ReadDiskFile(std::string(szFolder) + tFind.cFileName);
        if (sName.empty() || sName.size() > 15 || sSave.size() < 0x14F || sSave.size() > 0x3F00)
            continue;
        std::string sPacket(1, '\x50');
        sPacket += sName;
        sPacket += '\0';
        const unsigned int nSize = 0x14F;   // D2SaveHeaderStrc
        sPacket.append(reinterpret_cast<const char*>(&nSize), 4);
        sPacket += sSave.substr(0, nSize);
        pfnSend(reinterpret_cast<const unsigned char*>(sPacket.data()), static_cast<int>(sPacket.size()));
    } while (++nSent < 18 && FindNextFileA(hFind, &tFind));
    FindClose(hFind);
}

// C11: an open realm (the player's own characters, kept here): in its games the client sends its save to the game
// server when it joins, as in a TCP/IP game (GAME_InitGameState, engine/patches/0111-open-realm.patch).
extern "C" int IBLIS_CrossroadsRealmOpen()
{
    return gbRealmTakesOwn ? 1 : 0;
}

// The refusal a realm game gives a client whose gameplay mods differ (its MCP code 0x30): each mod that differs,
// from the realm's lines and this client's.
extern "C" const wchar_t* IBLIS_CrossroadsLockRefusedText()
{
    auto Parse = [](const std::string& sText) {
        std::map<std::string, std::string> a;   // id -> "version hash"
        size_t nStart = 0;
        while (nStart < sText.size())
        {
            size_t nEnd = sText.find('\n', nStart);
            if (nEnd == std::string::npos)
                nEnd = sText.size();
            std::string sLine = sText.substr(nStart, nEnd - nStart);
            if (!sLine.empty() && sLine.back() == '\r')
                sLine.pop_back();
            const size_t nSpace = sLine.find(' ');
            if (nSpace != std::string::npos)
                a[sLine.substr(0, nSpace)] = sLine.substr(nSpace + 1);
            nStart = nEnd + 1;
        }
        return a;
    };
    auto Version = [](const std::string& s) { return s.substr(0, s.find(' ')); };
    const std::map<std::string, std::string> aRealm = Parse(RealmLock());
    const std::map<std::string, std::string> aMine = Parse(IBLIS_ModLockLines());
    std::string sText = "This realm's games run other gameplay mods than yours.";
    std::string sDiff;
    for (const auto& t : aRealm)
    {
        const auto it = aMine.find(t.first);
        if (it == aMine.end())
            sDiff += " Missing: " + t.first + " " + Version(t.second) + ".";
        else if (it->second != t.second)
            sDiff += " " + t.first + ": the realm's is " + Version(t.second) + (Version(t.second) == Version(it->second) ? " (other files)" : ", yours " + Version(it->second)) + ".";
    }
    for (const auto& t : aMine)
        if (!aRealm.count(t.first))
            sDiff += " Not on the realm: " + t.first + " " + Version(t.second) + ".";
    static IblisWideString sWide;
    sWide = Widen(sText + (sDiff.empty() ? std::string(" See ModReport.txt.") : sDiff));
    return IblisWidePtr(sWide);
}

namespace   // with the declaration near the top of the file
{
// For -modreport: the lock, as another player compares it.
void WriteLockReport(ModState& tState)
{
    const ContentLock& tLock = Lock();
    std::string sText = "\r\nMultiplayer lock (every player in a game needs the same): ";
    sText += tLock.bEmpty ? std::string("no gameplay mods; 1.14d's players can join") : TokenText(tLock.nToken);
    sText += "\r\n" + (tLock.bEmpty ? std::string() : tLock.sText);
    sText += "Not in the lock (visual and server mods):\r\n" + (tLock.sExempt.empty() ? std::string("  none\r\n") : tLock.sExempt);
    AppendFile(tState.sBase + "ModReport.txt", sText);
}
}

// ---------------------------------------------------------------------------------------------------------------------
// The Mods screen (engine/patches/0120-mod-menu.patch, docs/MODDING.md, "The Mods screen"): every mod in Mods\, the
// profiles in Profiles\, a profile's mods turned on and off and put in order, each mod's details and icon, and Apply,
// which saves the profile, makes it IblisEngine.ini's, and starts the game again with it. The screen's own state lives
// here; the patch only draws it. Nothing here runs unless the player opens the screen.

int __stdcall SFileCloseArchive(void* hArchive);

namespace
{
const char kMenuNoMods[] = "No mods";   // profile 0: vanilla, no -profile
const int kIconMax = 96;                // an icon is shown at most this wide and tall (a larger PNG is scaled down)

struct MenuMod
{
    std::unique_ptr<Mod> pMod;
    std::string sProblem;    // its manifest's problem, or that it isn't in Mods\ ("" when it reads cleanly)
    bool bMissing = false;   // named by a profile, not in Mods\ (kept so the player can turn it off)
    bool bIconRead = false;
    std::string sIcon;       // its icon as a DC6 file, for the palette it was made for
    std::string sIconProblem;
};

struct MenuProfile
{
    std::string sName;
    std::vector<std::string> aMods;   // ids, in the profile's order
    std::vector<std::string> aSaved;  // as on disk (empty for a new one)
    bool bNew = false;
};

struct MenuCharacter
{
    std::string folder, name, label;
};

struct MenuState
{
    std::vector<MenuCharacter> aCharacters;
    std::string sDestination;
    std::string sBase;
    std::vector<MenuMod> aMods;            // by id, alphabetical
    std::vector<MenuProfile> aProfiles;    // [0] is "No mods"
    int nProfile = 0;
    std::vector<int> aRows;                // aMods indices, as the list shows them: the profile's mods in order, then the rest
    std::string sText;                     // the last string handed out
    std::string sIconPalette;              // the palette the icons were made for
    std::map<std::string, int> aSettings;  // the settings turned on or off here, not yet applied ("mod:id" -> 0 or 1)
};

MenuState& Menu()
{
    static MenuState sMenu;
    return sMenu;
}

std::vector<std::string> ProfileIds(const std::string& sText)
{
    std::vector<std::string> aIds;
    size_t nStart = 0;
    while (nStart < sText.size())
    {
        size_t nEnd = sText.find('\n', nStart);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        std::string sLine = sText.substr(nStart, nEnd - nStart);
        nStart = nEnd + 1;
        const size_t nHash = sLine.find('#');
        if (nHash != std::string::npos)
            sLine.resize(nHash);
        const size_t nFirst = sLine.find_first_not_of(" \t\r");
        if (nFirst == std::string::npos)
            continue;
        sLine = sLine.substr(nFirst, sLine.find_last_not_of(" \t\r") - nFirst + 1);
        bool bTwice = false;
        for (const std::string& sId : aIds)
            bTwice = bTwice || _stricmp(sId.c_str(), sLine.c_str()) == 0;
        if (ValidName(sLine) && !bTwice)
            aIds.push_back(sLine);
    }
    return aIds;
}

int MenuFind(const std::string& sId)
{
    MenuState& tMenu = Menu();
    for (size_t i = 0; i < tMenu.aMods.size(); ++i)
    {
        if (_stricmp(tMenu.aMods[i].pMod->sId.c_str(), sId.c_str()) == 0)
            return static_cast<int>(i);
    }
    return -1;
}

void MenuAddMod(const std::string& sId, Mod::Kind eKind, const std::string& sPath)
{
    MenuMod tEntry;
    tEntry.pMod = std::make_unique<Mod>();
    tEntry.pMod->sId = sId;
    tEntry.pMod->eKind = eKind;
    tEntry.pMod->sPath = sPath;
    MenuChecking() = true;
    try
    {
        if (eKind == Mod::Zip)
            ReadZip(*tEntry.pMod);
        ReadManifest(*tEntry.pMod);
    }
    catch (const ModProblem& tProblem)
    {
        tEntry.sProblem = tProblem.sMessage;
    }
    MenuChecking() = false;
    // An .mpq mod's archive was opened to read its manifest; a mod that isn't loaded mustn't stay in Storm's search.
    if (tEntry.pMod->hArchive)
    {
        SFileCloseArchive(tEntry.pMod->hArchive);
        tEntry.pMod->hArchive = nullptr;
        tEntry.pMod->bOpened = false;
    }
    Menu().aMods.push_back(std::move(tEntry));
}

void MenuScanMods()
{
    MenuState& tMenu = Menu();
    tMenu.aMods.clear();
    const std::string sMods = tMenu.sBase + "Mods\\";
    WIN32_FIND_DATAA tData;
    HANDLE hFind = FindFirstFileA((sMods + "*").c_str(), &tData);
    std::map<std::string, std::pair<Mod::Kind, std::string>> aFound;   // lower-case id -> how and where
    std::set<std::string> aTwice;
    if (hFind != INVALID_HANDLE_VALUE)
    {
        do
        {
            std::string sName = tData.cFileName;
            if (sName == "." || sName == "..")
                continue;
            Mod::Kind eKind = Mod::Folder;
            std::string sPath = sMods + sName;
            if (tData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                sPath += "\\";
            else
            {
                const std::string sLower = Lower(sName);
                if (sLower.size() > 4 && sLower.compare(sLower.size() - 4, 4, ".mpq") == 0)
                    eKind = Mod::Mpq;
                else if (sLower.size() > 4 && sLower.compare(sLower.size() - 4, 4, ".zip") == 0)
                    eKind = Mod::Zip;
                else
                    continue;
                sName.resize(sName.size() - 4);
            }
            if (!ValidName(sName))
                continue;
            const std::string sKey = Lower(sName);
            if (aFound.count(sKey))
                aTwice.insert(sKey);
            aFound[sKey] = std::make_pair(eKind, sPath);
            if (aFound.size() > 1000)
                break;
        } while (FindNextFileA(hFind, &tData));
        FindClose(hFind);
    }
    for (const auto& t : aFound)
    {
        // the folder's or file's own name is the id
        std::string sId = t.second.second.substr(sMods.size());
        if (t.second.first == Mod::Folder)
            sId.resize(sId.size() - 1);
        else
            sId.resize(sId.size() - 4);
        MenuAddMod(sId, t.second.first, t.second.second);
        if (aTwice.count(t.first))
            tMenu.aMods.back().sProblem = "This mod is in Mods\\ more than once (as a folder, an .mpq or a .zip): keep one.";
    }
    std::sort(tMenu.aMods.begin(), tMenu.aMods.end(), [](const MenuMod& a, const MenuMod& b) { return _stricmp(a.pMod->sId.c_str(), b.pMod->sId.c_str()) < 0; });
}

void MenuScanProfiles()
{
    MenuState& tMenu = Menu();
    tMenu.aProfiles.clear();
    MenuProfile tNone;
    tNone.sName = kMenuNoMods;
    tMenu.aProfiles.push_back(tNone);
    WIN32_FIND_DATAA tData;
    HANDLE hFind = FindFirstFileA((tMenu.sBase + "Profiles\\*.txt").c_str(), &tData);
    if (hFind != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (tData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                continue;
            std::string sName = tData.cFileName;
            sName.resize(sName.size() - 4);
            if (!ValidName(sName))
                continue;
            MenuProfile tProfile;
            tProfile.sName = sName;
            tProfile.aMods = ProfileIds(ReadDiskFile(tMenu.sBase + "Profiles\\" + sName + ".txt"));
            tProfile.aSaved = tProfile.aMods;
            tMenu.aProfiles.push_back(tProfile);
        } while (FindNextFileA(hFind, &tData) && tMenu.aProfiles.size() < 200);
        FindClose(hFind);
    }
    std::sort(tMenu.aProfiles.begin() + 1, tMenu.aProfiles.end(), [](const MenuProfile& a, const MenuProfile& b) { return _stricmp(a.sName.c_str(), b.sName.c_str()) < 0; });
    // A mod a profile names that isn't in Mods\ gets a row of its own, so it can be turned off.
    for (const MenuProfile& tProfile : tMenu.aProfiles)
    {
        for (const std::string& sId : tProfile.aMods)
        {
            if (MenuFind(sId) >= 0)
                continue;
            MenuMod tEntry;
            tEntry.pMod = std::make_unique<Mod>();
            tEntry.pMod->sId = sId;
            tEntry.bMissing = true;
            tEntry.sProblem = "Not in Mods\\: a profile names this mod, but there is no folder, .mpq or .zip for it.";
            tMenu.aMods.push_back(std::move(tEntry));
        }
    }
}

MenuProfile& MenuCurrent()
{
    MenuState& tMenu = Menu();
    return tMenu.aProfiles[static_cast<size_t>(tMenu.nProfile)];
}

bool MenuEnabled(const std::string& sId)
{
    for (const std::string& s : MenuCurrent().aMods)
    {
        if (_stricmp(s.c_str(), sId.c_str()) == 0)
            return true;
    }
    return false;
}

void MenuLayRows()
{
    MenuState& tMenu = Menu();
    tMenu.aRows.clear();
    for (const std::string& sId : MenuCurrent().aMods)
    {
        const int n = MenuFind(sId);
        if (n >= 0)
            tMenu.aRows.push_back(n);
    }
    std::vector<int> aRest;
    for (size_t i = 0; i < tMenu.aMods.size(); ++i)
    {
        if (!MenuEnabled(tMenu.aMods[i].pMod->sId) && !tMenu.aMods[i].bMissing)
            aRest.push_back(static_cast<int>(i));
    }
    std::sort(aRest.begin(), aRest.end(), [&](int a, int b) {
        const Mod& ta = *tMenu.aMods[a].pMod;
        const Mod& tb = *tMenu.aMods[b].pMod;
        return _stricmp((ta.sName.empty() ? ta.sId : ta.sName).c_str(), (tb.sName.empty() ? tb.sId : tb.sName).c_str()) < 0;
    });
    tMenu.aRows.insert(tMenu.aRows.end(), aRest.begin(), aRest.end());
}

const MenuMod* MenuRow(int nRow)
{
    MenuState& tMenu = Menu();
    if (nRow < 0 || nRow >= static_cast<int>(tMenu.aRows.size()))
        return nullptr;
    return &tMenu.aMods[static_cast<size_t>(tMenu.aRows[static_cast<size_t>(nRow)])];
}

int MenuRowOf(const std::string& sId)
{
    MenuState& tMenu = Menu();
    for (size_t i = 0; i < tMenu.aRows.size(); ++i)
    {
        if (_stricmp(tMenu.aMods[static_cast<size_t>(tMenu.aRows[i])].pMod->sId.c_str(), sId.c_str()) == 0)
            return static_cast<int>(i);
    }
    return -1;
}

// The current profile's load order checked as loading checks it: "" when it loads.
std::string MenuCheck(std::vector<std::string>* classOwners = nullptr)
{
    MenuState& tMenu = Menu();
    const MenuProfile& tProfile = MenuCurrent();
    if (tMenu.nProfile == 0)
        return std::string();
    ModState tState;
    tState.sProfile = tProfile.sName;
    for (const std::string& sId : tProfile.aMods)
    {
        const int n = MenuFind(sId);
        if (n < 0)
            return "The mod \"" + sId + "\" isn't in Mods\\.";
        const MenuMod& tEntry = tMenu.aMods[static_cast<size_t>(n)];
        if (!tEntry.sProblem.empty())
            return tEntry.sProblem;
        auto pCopy = std::make_unique<Mod>(*tEntry.pMod);
        pCopy->hArchive = nullptr;
        pCopy->bOpened = false;
        tState.aMods.push_back(std::move(pCopy));
    }
    std::string sProblem;
    MenuChecking() = true;
    try
    {
        SortMods(tState);
        if (classOwners)
            for (const auto& mod : tState.aMods)
                classOwners->insert(classOwners->end(), mod->aClasses.size(), mod->sId);
    }
    catch (const ModProblem& tProblem)
    {
        sProblem = tProblem.sMessage;
    }
    MenuChecking() = false;
    // Loading's advice is about the profile's file; on the screen the profile is the one shown.
    const std::string sFileAdvice = " Add it to Profiles\\" + tProfile.sName + ".txt.";
    if (sProblem.size() > sFileAdvice.size() && sProblem.compare(sProblem.size() - sFileAdvice.size(), sFileAdvice.size(), sFileAdvice) == 0)
        sProblem.replace(sProblem.size() - sFileAdvice.size(), sFileAdvice.size(), " Add it to this profile.");
    return sProblem;
}

// A file inside a mod, whole, or "" when it hasn't one.
std::string MenuModFile(Mod& tMod, const std::string& sName)
{
    const std::string sKey = Lower(sName);
    if (tMod.eKind == Mod::Folder)
        return ReadDiskFile(tMod.sPath + sKey);
    if (tMod.eKind == Mod::Mpq)
    {
        if (!SFileOpenArchive(tMod.sPath.c_str(), 1, 0, &tMod.hArchive))
            return std::string();
        tMod.bOpened = true;
        std::string sData = ReadMpqFile(tMod, sKey.c_str());
        SFileCloseArchive(tMod.hArchive);
        tMod.hArchive = nullptr;
        tMod.bOpened = false;
        return sData;
    }
    const auto it = tMod.aZip.find(sKey);
    if (it == tMod.aZip.end())
        return std::string();
    const std::string sPath = Unpack(tMod, sKey, it->second);
    return sPath.empty() ? std::string() : ReadDiskFile(sPath);
}

std::uint32_t BigEndian32(const unsigned char* p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) | (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}

// A PNG file as 8-bit RGBA rows, top row first. Every colour type and bit depth the format has, not interlaced.
bool DecodePng(const std::string& sFile, int& nWidth, int& nHeight, std::vector<unsigned char>& aRgba, std::string& sError)
{
    const unsigned char* p = reinterpret_cast<const unsigned char*>(sFile.data());
    const size_t nSize = sFile.size();
    static const unsigned char kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (nSize < 8 || std::memcmp(p, kSignature, 8) != 0)
    {
        sError = "isn't a PNG file";
        return false;
    }
    int nDepth = 0, nType = -1, nInterlace = 0;
    std::vector<unsigned char> aData, aPalette, aTrans;
    nWidth = nHeight = 0;
    size_t nAt = 8;
    bool bEnd = false;
    while (nAt + 12 <= nSize && !bEnd)
    {
        const std::uint32_t nLength = BigEndian32(p + nAt);
        if (nLength > nSize - nAt - 12)
            break;
        const unsigned char* pType = p + nAt + 4;
        const unsigned char* pData = p + nAt + 8;
        if (std::memcmp(pType, "IHDR", 4) == 0 && nLength >= 13)
        {
            nWidth = static_cast<int>(BigEndian32(pData));
            nHeight = static_cast<int>(BigEndian32(pData + 4));
            nDepth = pData[8];
            nType = pData[9];
            nInterlace = pData[12];
        }
        else if (std::memcmp(pType, "PLTE", 4) == 0)
            aPalette.assign(pData, pData + nLength);
        else if (std::memcmp(pType, "tRNS", 4) == 0)
            aTrans.assign(pData, pData + nLength);
        else if (std::memcmp(pType, "IDAT", 4) == 0)
            aData.insert(aData.end(), pData, pData + nLength);
        else if (std::memcmp(pType, "IEND", 4) == 0)
            bEnd = true;
        nAt += 12 + nLength;
    }
    if (nWidth <= 0 || nHeight <= 0 || nWidth > 1024 || nHeight > 1024)
    {
        sError = "is larger than 1024x1024, or has no size";
        return false;
    }
    if (nInterlace)
    {
        sError = "is interlaced (save it without interlacing)";
        return false;
    }
    int nChannels = 0;
    switch (nType)
    {
    case 0: nChannels = 1; break;
    case 2: nChannels = 3; break;
    case 3: nChannels = 1; break;
    case 4: nChannels = 2; break;
    case 6: nChannels = 4; break;
    default: break;
    }
    const bool bDepthOk = nType == 3 ? (nDepth == 1 || nDepth == 2 || nDepth == 4 || nDepth == 8)
                        : nType == 0 ? (nDepth == 1 || nDepth == 2 || nDepth == 4 || nDepth == 8 || nDepth == 16)
                                     : (nDepth == 8 || nDepth == 16);
    if (!nChannels || !bDepthOk || (nType == 3 && aPalette.size() < 3))
    {
        sError = "has a colour type or bit depth that isn't valid PNG";
        return false;
    }
    const size_t nStride = (static_cast<size_t>(nWidth) * nChannels * nDepth + 7) / 8;
    const size_t nBpp = std::max<size_t>(1, static_cast<size_t>(nChannels) * nDepth / 8);
    std::vector<unsigned char> aRaw((nStride + 1) * static_cast<size_t>(nHeight));
    stormzlib::z_stream tStream = {};
    tStream.next_in = aData.data();
    tStream.avail_in = static_cast<unsigned int>(aData.size());
    tStream.next_out = aRaw.data();
    tStream.avail_out = static_cast<unsigned int>(aRaw.size());
    tStream.zalloc = ZAlloc;
    tStream.zfree = ZFree;
    if (aData.empty() || inflateInit2_(&tStream, 15, "1.2.8", static_cast<int>(sizeof(tStream))) != 0)
    {
        sError = "has no image data";
        return false;
    }
    const int nResult = inflate(&tStream, 4);   // Z_FINISH
    inflateEnd(&tStream);
    if ((nResult != 1 && nResult != 0) || tStream.total_out != aRaw.size())   // Z_STREAM_END, or Z_OK with the image whole
    {
        sError = "has damaged image data";
        return false;
    }
    // Undo each row's filter, in place.
    std::vector<unsigned char> aPrior(nStride, 0);
    for (int y = 0; y < nHeight; ++y)
    {
        unsigned char* pRow = &aRaw[static_cast<size_t>(y) * (nStride + 1)];
        const int nFilter = pRow[0];
        unsigned char* pLine = pRow + 1;
        for (size_t x = 0; x < nStride; ++x)
        {
            const int a = x >= nBpp ? pLine[x - nBpp] : 0;
            const int b = aPrior[x];
            const int c = x >= nBpp ? aPrior[x - nBpp] : 0;
            int nAdd = 0;
            switch (nFilter)
            {
            case 0: break;
            case 1: nAdd = a; break;
            case 2: nAdd = b; break;
            case 3: nAdd = (a + b) / 2; break;
            case 4:
            {
                const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
                nAdd = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                break;
            }
            default:
                sError = "has damaged image data";
                return false;
            }
            pLine[x] = static_cast<unsigned char>(pLine[x] + nAdd);
        }
        std::memcpy(aPrior.data(), pLine, nStride);
    }
    // To RGBA.
    aRgba.assign(static_cast<size_t>(nWidth) * nHeight * 4, 0);
    auto Sample = [&](const unsigned char* pLine, int nIndex) -> int {   // sample nIndex of a row, scaled to 0..255 (palette: the index)
        if (nDepth == 8)
            return pLine[nIndex];
        if (nDepth == 16)
            return pLine[nIndex * 2];
        const int nPerByte = 8 / nDepth;
        const int nShift = 8 - nDepth * (1 + nIndex % nPerByte);
        const int nValue = (pLine[nIndex / nPerByte] >> nShift) & ((1 << nDepth) - 1);
        return nType == 3 ? nValue : nValue * 255 / ((1 << nDepth) - 1);
    };
    const int nGreyKey = (nType == 0 && aTrans.size() >= 2) ? ((aTrans[0] << 8) | aTrans[1]) : -1;
    for (int y = 0; y < nHeight; ++y)
    {
        const unsigned char* pLine = &aRaw[static_cast<size_t>(y) * (nStride + 1) + 1];
        for (int x = 0; x < nWidth; ++x)
        {
            unsigned char* pOut = &aRgba[(static_cast<size_t>(y) * nWidth + x) * 4];
            switch (nType)
            {
            case 0:
            {
                const int v = Sample(pLine, x);
                pOut[0] = pOut[1] = pOut[2] = static_cast<unsigned char>(v);
                int nRaw = nDepth == 16 ? ((pLine[x * 2] << 8) | pLine[x * 2 + 1]) : (nDepth == 8 ? v : v * ((1 << nDepth) - 1) / 255);
                pOut[3] = nRaw == nGreyKey ? 0 : 255;
                break;
            }
            case 2:
                pOut[0] = static_cast<unsigned char>(Sample(pLine, x * 3));
                pOut[1] = static_cast<unsigned char>(Sample(pLine, x * 3 + 1));
                pOut[2] = static_cast<unsigned char>(Sample(pLine, x * 3 + 2));
                pOut[3] = 255;
                if (aTrans.size() >= 6 && nDepth == 8 && pOut[0] == aTrans[1] && pOut[1] == aTrans[3] && pOut[2] == aTrans[5])
                    pOut[3] = 0;
                break;
            case 3:
            {
                const int i = Sample(pLine, x);
                if (static_cast<size_t>(i) * 3 + 2 < aPalette.size())
                {
                    pOut[0] = aPalette[i * 3];
                    pOut[1] = aPalette[i * 3 + 1];
                    pOut[2] = aPalette[i * 3 + 2];
                }
                pOut[3] = static_cast<size_t>(i) < aTrans.size() ? aTrans[i] : 255;
                break;
            }
            case 4:
                pOut[0] = pOut[1] = pOut[2] = static_cast<unsigned char>(Sample(pLine, x * 2));
                pOut[3] = static_cast<unsigned char>(Sample(pLine, x * 2 + 1));
                break;
            default:
                for (int c = 0; c < 4; ++c)
                    pOut[c] = static_cast<unsigned char>(Sample(pLine, x * 4 + c));
                break;
            }
        }
    }
    return true;
}

// RGBA scaled down to fit nMax x nMax, each pixel the average of the pixels it covers (by their alpha).
void FitRgba(int& nWidth, int& nHeight, std::vector<unsigned char>& aRgba, int nMax)
{
    if (nWidth <= nMax && nHeight <= nMax)
        return;
    const double fScale = static_cast<double>(std::max(nWidth, nHeight)) / nMax;
    const int nNewWidth = std::max(1, static_cast<int>(nWidth / fScale + 0.5));
    const int nNewHeight = std::max(1, static_cast<int>(nHeight / fScale + 0.5));
    std::vector<unsigned char> aOut(static_cast<size_t>(nNewWidth) * nNewHeight * 4, 0);
    for (int y = 0; y < nNewHeight; ++y)
    {
        const int y0 = y * nHeight / nNewHeight, y1 = std::max(y0 + 1, (y + 1) * nHeight / nNewHeight);
        for (int x = 0; x < nNewWidth; ++x)
        {
            const int x0 = x * nWidth / nNewWidth, x1 = std::max(x0 + 1, (x + 1) * nWidth / nNewWidth);
            double r = 0, g = 0, b = 0, a = 0;
            int nCount = 0;
            for (int sy = y0; sy < y1; ++sy)
            {
                for (int sx = x0; sx < x1; ++sx)
                {
                    const unsigned char* p = &aRgba[(static_cast<size_t>(sy) * nWidth + sx) * 4];
                    r += p[0] * p[3];
                    g += p[1] * p[3];
                    b += p[2] * p[3];
                    a += p[3];
                    ++nCount;
                }
            }
            unsigned char* pOut = &aOut[(static_cast<size_t>(y) * nNewWidth + x) * 4];
            if (a > 0)
            {
                pOut[0] = static_cast<unsigned char>(r / a + 0.5);
                pOut[1] = static_cast<unsigned char>(g / a + 0.5);
                pOut[2] = static_cast<unsigned char>(b / a + 0.5);
            }
            pOut[3] = static_cast<unsigned char>(a / nCount + 0.5);
        }
    }
    nWidth = nNewWidth;
    nHeight = nNewHeight;
    aRgba.swap(aOut);
}

void PutLe32(std::string& s, std::uint32_t n)
{
    for (int i = 0; i < 4; ++i)
        s += static_cast<char>((n >> (8 * i)) & 0xFF);
}

// RGBA as a one-frame DC6 file in the given palette (256 entries of red, green, blue). A pixel
// less than half opaque is see-through; the rest take the nearest colour, leaving out index 0 (see-through in DC6).
std::string RgbaToDc6(int nWidth, int nHeight, const std::vector<unsigned char>& aRgba, const unsigned char* pPalette)
{
    std::map<std::uint32_t, unsigned char> aNearest;
    auto Nearest = [&](int r, int g, int b) -> unsigned char {
        const std::uint32_t nKey = (static_cast<std::uint32_t>(r) << 16) | (g << 8) | b;
        const auto it = aNearest.find(nKey);
        if (it != aNearest.end())
            return it->second;
        int nBest = 1;
        long nBestDistance = 0x7FFFFFFF;
        for (int i = 1; i < 256; ++i)
        {
            const int dr = pPalette[i * 3] - r, dg = pPalette[i * 3 + 1] - g, db = pPalette[i * 3 + 2] - b;
            // weighted for how the eye sees red, green and blue
            const long nDistance = 2L * dr * dr + 4L * dg * dg + 3L * db * db;
            if (nDistance < nBestDistance)
            {
                nBestDistance = nDistance;
                nBest = i;
            }
        }
        aNearest[nKey] = static_cast<unsigned char>(nBest);
        return static_cast<unsigned char>(nBest);
    };
    std::string sData;
    for (int y = nHeight - 1; y >= 0; --y)   // DC6 rows run bottom to top
    {
        int x = 0;
        while (x < nWidth)
        {
            int nRun = 0;
            while (x + nRun < nWidth && nRun < 127 && aRgba[(static_cast<size_t>(y) * nWidth + x + nRun) * 4 + 3] < 128)
                ++nRun;
            if (nRun)
            {
                if (x + nRun >= nWidth)
                {
                    x += nRun;
                    break;   // the end of the row is see-through: the end-of-row byte covers it
                }
                sData += static_cast<char>(0x80 | nRun);
                x += nRun;
                continue;
            }
            while (x + nRun < nWidth && nRun < 127 && aRgba[(static_cast<size_t>(y) * nWidth + x + nRun) * 4 + 3] >= 128)
                ++nRun;
            sData += static_cast<char>(nRun);
            for (int i = 0; i < nRun; ++i)
            {
                const unsigned char* p = &aRgba[(static_cast<size_t>(y) * nWidth + x + i) * 4];
                sData += static_cast<char>(Nearest(p[0], p[1], p[2]));
            }
            x += nRun;
        }
        sData += static_cast<char>(0x80);
    }
    std::string sFile;
    PutLe32(sFile, 6);            // version
    PutLe32(sFile, 1);            // flags
    PutLe32(sFile, 0);            // encoding
    PutLe32(sFile, 0xEEEEEEEE);   // termination
    PutLe32(sFile, 1);            // directions
    PutLe32(sFile, 1);            // frames per direction
    PutLe32(sFile, 28);           // the frame's offset
    PutLe32(sFile, 0);            // flip: rows bottom to top
    PutLe32(sFile, static_cast<std::uint32_t>(nWidth));
    PutLe32(sFile, static_cast<std::uint32_t>(nHeight));
    PutLe32(sFile, 0);            // offset x
    PutLe32(sFile, 0);            // offset y
    PutLe32(sFile, 0);            // unknown
    PutLe32(sFile, 0);            // next block
    PutLe32(sFile, static_cast<std::uint32_t>(sData.size()));
    sFile += sData;
    sFile += "\xEE\xEE\xEE";
    return sFile;
}

void MenuReadIcon(MenuMod& tEntry, const unsigned char* pPalette)
{
    tEntry.bIconRead = true;
    tEntry.sIcon.clear();
    tEntry.sIconProblem.clear();
    Mod& tMod = *tEntry.pMod;
    if (tEntry.bMissing || tMod.sIcon.empty())
        return;
    const std::string sFile = MenuModFile(tMod, tMod.sIcon);
    if (sFile.empty())
    {
        tEntry.sIconProblem = "Its icon, " + tMod.sIcon + ", isn't in the mod.";
        return;
    }
    const std::string sLower = Lower(tMod.sIcon);
    if (sLower.compare(sLower.size() - 4, 4, ".dc6") == 0)
    {
        const unsigned char* p = reinterpret_cast<const unsigned char*>(sFile.data());
        if (sFile.size() < 60 || U32(p) != 6 || U32(p + 16) != 1 || U32(p + 20) != 1 || U32(p + 24) != 28)
        {
            tEntry.sIconProblem = "Its icon, " + tMod.sIcon + ", isn't a DC6 file of one frame.";
            return;
        }
        const std::uint32_t nWidth = U32(p + 32), nHeight = U32(p + 36), nLength = U32(p + 56);
        if (!nWidth || !nHeight || nWidth > static_cast<std::uint32_t>(kIconMax) || nHeight > static_cast<std::uint32_t>(kIconMax) || nLength > sFile.size() - 60)
        {
            tEntry.sIconProblem = "Its icon, " + tMod.sIcon + ", is larger than " + std::to_string(kIconMax) + "x" + std::to_string(kIconMax) + " (a PNG is scaled down; a DC6 isn't).";
            return;
        }
        tEntry.sIcon = sFile;
        return;
    }
    int nWidth = 0, nHeight = 0;
    std::vector<unsigned char> aRgba;
    std::string sError;
    if (!DecodePng(sFile, nWidth, nHeight, aRgba, sError))
    {
        tEntry.sIconProblem = "Its icon, " + tMod.sIcon + ", " + sError + ".";
        return;
    }
    FitRgba(nWidth, nHeight, aRgba, kIconMax);
    tEntry.sIcon = RgbaToDc6(nWidth, nHeight, aRgba, pPalette);
}

std::string IniPath()
{
    return Menu().sBase + "IblisEngine.ini";
}

// Every -NAME VALUE (szFlag: profile, modsetting) taken out of a line of flags.
std::string WithoutFlag(const std::string& sFlags, const char* szFlag)
{
    std::string sOut;
    size_t i = 0;
    while (i < sFlags.size())
    {
        const size_t nStart = sFlags.find_first_not_of(" \t", i);
        if (nStart == std::string::npos)
        {
            sOut += sFlags.substr(i);
            break;
        }
        sOut += sFlags.substr(i, nStart - i);
        size_t nEnd = nStart;
        if (sFlags[nStart] == '"')
        {
            nEnd = sFlags.find('"', nStart + 1);
            nEnd = nEnd == std::string::npos ? sFlags.size() : nEnd + 1;
        }
        else
            nEnd = sFlags.find_first_of(" \t", nStart);
        if (nEnd == std::string::npos)
            nEnd = sFlags.size();
        const std::string sToken = sFlags.substr(nStart, nEnd - nStart);
        if ((sToken[0] == '-' || sToken[0] == '/') && _stricmp(sToken.c_str() + 1, szFlag) == 0)
        {
            // drop it and the name after it
            const size_t nName = sFlags.find_first_not_of(" \t", nEnd);
            if (nName == std::string::npos)
                i = sFlags.size();
            else
            {
                const size_t nNameEnd = sFlags.find_first_of(" \t", nName);
                i = nNameEnd == std::string::npos ? sFlags.size() : nNameEnd;
            }
            continue;
        }
        sOut += sToken;
        i = nEnd;
    }
    return sOut;
}

// Every -profile NAME taken out of a line of flags.
std::string WithoutProfile(const std::string& sFlags)
{
    return WithoutFlag(sFlags, "profile");
}

bool WriteDiskFile(const std::string& sPath, const std::string& sText)
{
    const std::string sTemp = sPath + ".part";
    HANDLE hOut = CreateFileA(sTemp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (hOut == INVALID_HANDLE_VALUE)
        return false;
    DWORD nWritten = 0;
    const bool bWritten = sText.empty() || (WriteFile(hOut, sText.data(), static_cast<DWORD>(sText.size()), &nWritten, nullptr) && nWritten == sText.size());
    CloseHandle(hOut);
    if (!bWritten || !MoveFileExA(sTemp.c_str(), sPath.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        DeleteFileA(sTemp.c_str());
        return false;
    }
    return true;
}

// IblisEngine.ini with its -profile set to sProfile (taken out for "No mods") and its -modsetting flags the lines of
// sSettings (0435); its other lines and comments kept.
bool WriteIniProfile(const std::string& sProfile, const std::string& sSettings)
{
    const std::string sOld = ReadDiskFile(IniPath());
    std::string sNew;
    size_t nStart = 0;
    while (nStart < sOld.size())
    {
        size_t nEnd = sOld.find('\n', nStart);
        nEnd = nEnd == std::string::npos ? sOld.size() : nEnd + 1;
        std::string sLine = sOld.substr(nStart, nEnd - nStart);
        nStart = nEnd;
        const size_t nHash = sLine.find('#');
        const std::string sFlags = sLine.substr(0, nHash);
        const std::string sKept = WithoutFlag(WithoutProfile(sFlags), "modsetting");
        if (sKept != sFlags)
        {
            const bool bOnlyProfile = sKept.find_first_not_of(" \t\r\n") == std::string::npos;
            if (bOnlyProfile && nHash == std::string::npos)
                continue;   // the line held only the -profile
            if (bOnlyProfile && sLine.compare(nHash, 9, "# the mod") == 0)
                continue;   // the line this screen wrote
            sLine = sKept + (nHash == std::string::npos ? std::string() : sLine.substr(nHash));
        }
        sNew += sLine;
    }
    if (!sProfile.empty())
    {
        if (!sNew.empty() && sNew.back() != '\n')
            sNew += "\r\n";
        sNew += "-profile " + sProfile + "   # the mods to play with (set by the Mods screen)\r\n";
    }
    if (!sSettings.empty())
    {
        if (!sNew.empty() && sNew.back() != '\n')
            sNew += "\r\n";
        sNew += sSettings;
    }
    if (sNew == sOld)
        return true;
    return WriteDiskFile(IniPath(), sNew);
}
}   // namespace

namespace
{
// A requirement of a mod, as the Mods screen shows it.
enum RequirementState
{
    kRequirementOk,           // installed, the version fits, in the profile
    kRequirementNotInProfile, // installed and the version fits, but the profile doesn't load it
    kRequirementMissing,      // not in Mods\ (or only named by a profile)
    kRequirementVersion,      // installed at a version the range doesn't take, or with no manifest to give one
    kRequirementBroken,       // installed, but its manifest doesn't read
};

RequirementState MenuRequirementState(const Requirement& tRequirement, std::string* psVersion)
{
    const int n = MenuFind(tRequirement.sId);
    if (n < 0 || Menu().aMods[static_cast<size_t>(n)].bMissing)
        return kRequirementMissing;
    const MenuMod& tOther = Menu().aMods[static_cast<size_t>(n)];
    if (psVersion)
        *psVersion = tOther.pMod->bManifest ? tOther.pMod->sVersion : std::string();
    if (!tOther.sProblem.empty())
        return kRequirementBroken;
    if (!tRequirement.sRange.empty())
    {
        bool bBad = false;
        if (!tOther.pMod->bManifest || !VersionInRange(tOther.pMod->sVersion, tRequirement.sRange, &bBad) || bBad)
            return kRequirementVersion;
    }
    return MenuEnabled(tRequirement.sId) ? kRequirementOk : kRequirementNotInProfile;
}

// Whether a mod needs a mod adding it can't bring: one missing, broken or at a version that doesn't fit.
bool MenuLacksRequirement(const Mod& tMod)
{
    for (const Requirement& tRequirement : tMod.aRequires)
    {
        const RequirementState eState = MenuRequirementState(tRequirement, nullptr);
        if (eState != kRequirementOk && eState != kRequirementNotInProfile)
            return true;
    }
    return false;
}

// Puts a mod's installed requirements that fit (and theirs) into the profile before it, each once.
void MenuAddRequirements(const Mod& tMod, std::vector<std::string>& aMods, std::set<std::string>& aSeen, std::string& sAdded)
{
    for (const Requirement& tRequirement : tMod.aRequires)
    {
        if (!aSeen.insert(Lower(tRequirement.sId)).second || MenuRequirementState(tRequirement, nullptr) != kRequirementNotInProfile)
            continue;
        const MenuMod& tOther = Menu().aMods[static_cast<size_t>(MenuFind(tRequirement.sId))];
        MenuAddRequirements(*tOther.pMod, aMods, aSeen, sAdded);
        if (!MenuEnabled(tOther.pMod->sId))
        {
            aMods.push_back(tOther.pMod->sId);
            sAdded += (sAdded.empty() ? std::string() : ", ") + (tOther.pMod->sName.empty() ? tOther.pMod->sId : tOther.pMod->sName);
        }
    }
}

std::string& MenuNote()   // what the last action did besides what was asked (the requirements Add brought in)
{
    static std::string sNote;
    return sNote;
}
}   // namespace

// Whether the main menu has a Mods button: with a Mods folder next to the exe, or a profile, and no -nomodmenu.
extern "C" int IBLIS_ModMenuAvailable()
{
    if (HasFlag("nomodmenu"))
        return 0;
    return IsFolder(ExeFolder() + "Mods") || !ProfileArgument().empty();
}

// Reads Mods\ and Profiles\ for the screen. The profile shown first is the one the game is running with.
extern "C" int IBLIS_ModMenuOpen()
{
    MenuNote().clear();
    MenuState& tMenu = Menu();
    tMenu.sBase = ExeFolder();
    tMenu.aSettings.clear();   // settings turned and not applied are forgotten (Cancel)
    MenuScanMods();
    MenuScanProfiles();
    tMenu.nProfile = 0;
    const std::string sRunning = ProfileArgument();
    for (size_t i = 1; i < tMenu.aProfiles.size(); ++i)
    {
        if (_stricmp(tMenu.aProfiles[i].sName.c_str(), sRunning.c_str()) == 0)
            tMenu.nProfile = static_cast<int>(i);
    }
    MenuLayRows();
    return static_cast<int>(tMenu.aRows.size());
}

// List saves independently of the installed profiles. A deleted .txt must not hide its characters.
extern "C" int IBLIS_ModMenuCharacters()
{
    MenuState& menu = Menu();
    menu.aCharacters.clear();
    menu.sDestination.clear();
    char path[MAX_PATH] = {};
    if (!FOG_GetSavePath(path, sizeof(path)) || !*path)
        return 0;
    std::string root = path;
    if (!State().sProfile.empty())
    {
        const std::string suffix = "Profiles\\" + State().sProfile + "\\";
        if (root.size() <= suffix.size() || root.compare(root.size() - suffix.size(), suffix.size(), suffix))
            return 0;
        root.resize(root.size() - suffix.size());
    }
    const std::string profiles = root + "Profiles\\";
    menu.sDestination = menu.nProfile ? profiles + MenuCurrent().sName + "\\" : root;
    auto scan = [&](const std::string& folder, const std::string& profile) {
        if (!_stricmp(folder.c_str(), menu.sDestination.c_str()))
            return;
        WIN32_FIND_DATAA file;
        HANDLE find = FindFirstFileA((folder + "*.d2s").c_str(), &file);
        if (find == INVALID_HANDLE_VALUE)
            return;
        do
        {
            std::string name = file.cFileName;
            if ((file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || name.size() <= 4 || name.size() > 19)
                continue;
            name.resize(name.size() - 4);
            if (ValidName(name) && name.find('.') == std::string::npos)
                menu.aCharacters.push_back({folder, name, name + "  (" + profile + ")"});
        } while (FindNextFileA(find, &file));
        FindClose(find);
    };
    scan(root, kMenuNoMods);
    WIN32_FIND_DATAA dir;
    HANDLE find = FindFirstFileA((profiles + "*").c_str(), &dir);
    if (find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if ((dir.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ValidName(dir.cFileName))
                scan(profiles + dir.cFileName + "\\", dir.cFileName);
        } while (FindNextFileA(find, &dir));
        FindClose(find);
    }
    return static_cast<int>(menu.aCharacters.size());
}

extern "C" const char* IBLIS_ModMenuCharacter(int row)
{
    const auto& chars = Menu().aCharacters;
    return row >= 0 && row < (int)chars.size() ? chars[row].label.c_str() : "";
}

int __stdcall FOG_ComputeChecksum(unsigned char* pData, int nSize);

// Keep the source .mods record for the normal compatibility check on first load.
// Publish the .d2s last, and on failure remove only files created by this import.
extern "C" const char* IBLIS_ModMenuImport(int row)
{
    MenuState& menu = Menu();
    if (row < 0 || row >= (int)menu.aCharacters.size() || menu.sDestination.empty())
        return "Select a character first.";
    const auto& target = MenuCurrent();
    if (target.bNew || target.aMods != target.aSaved)
        return "Apply the profile changes first, then reopen Characters.";
    std::vector<std::string> classOwners;
    if (!MenuCheck(&classOwners).empty() || (menu.nProfile && !IsFile(menu.sBase + "Profiles\\" + target.sName + ".txt")))
        return "Fix the destination profile before importing.";
    const auto& source = menu.aCharacters[row];
    const std::string from = source.folder + source.name;
    const std::string to = menu.sDestination + source.name;
    if (to.size() + 9 >= MAX_PATH || !MakeFolders(to))
        return "Cannot create the destination save folder.";
    WIN32_FIND_DATAA file;
    HANDLE find = FindFirstFileA((to + ".*").c_str(), &file);
    if (find != INVALID_HANDLE_VALUE)
    {
        FindClose(find);
        return "That name is already in use here. No files changed.";
    }
    std::string save = ReadDiskFile(from + ".d2s");
    auto* data = reinterpret_cast<unsigned char*>(&save[0]);
    if (save.size() < 0x14F || save.size() > 0x3F00 || U32(data) != 0xAA55AA55 || U32(data + 8) != save.size()
        || U32(data + 4) < 92 || U32(data + 4) > 96 || save[0x14 + source.name.size()]
        || _stricmp(save.c_str() + 0x14, source.name.c_str()))
        return "Invalid or unsupported character save.";
    const auto checksum = U32(data + 12);
    std::memset(data + 12, 0, 4);
    if ((unsigned int)FOG_ComputeChecksum(data, (int)save.size()) != checksum)
        return "The character save failed its checksum.";
    std::memcpy(data + 12, &checksum, 4);
    // Custom class numbers depend on the order of the mods that add them.
    if (data[0x28] >= 7)
    {
        std::vector<std::string> savedOwners;
        for (const auto& saved : ParseModsFile(ReadDiskFile(from + ".mods")))
        {
            const int index = MenuFind(saved.first);
            if (index < 0 || !menu.aMods[index].sProblem.empty())
                return "Install the original class mods before copying this character.";
            const Mod& mod = *menu.aMods[index].pMod;
            savedOwners.insert(savedOwners.end(), mod.aClasses.size(), mod.sId);
        }
        if (savedOwners != classOwners || data[0x28] - 7u >= classOwners.size())
            return "The destination needs the same custom classes in the same order.";
    }

    std::vector<std::string> created;
    auto writeNew = [&](const std::string& suffix, const std::string& bytes) {
        const std::string path = to + suffix;
        if (path.size() >= MAX_PATH)
            return false;
        HANDLE out = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (out == INVALID_HANDLE_VALUE)
            return false;
        created.push_back(path);
        DWORD written = 0;
        const bool ok = bytes.empty() || (WriteFile(out, bytes.data(), (DWORD)bytes.size(), &written, nullptr) && written == bytes.size());
        return CloseHandle(out) && ok;
    };
    find = FindFirstFileA((from + ".*").c_str(), &file);
    if (find == INVALID_HANDLE_VALUE)
        return "Cannot read the source folder.";
    bool ok = true;
    do
    {
        const std::string name = file.cFileName;
        if (file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || name.size() <= source.name.size())
            continue;
        const std::string suffix = Lower(name.substr(source.name.size()));
        if (suffix != ".key" && suffix != ".map" && suffix != ".mods"
            && !(suffix.size() == 4 && (suffix.compare(0, 3, ".ma") == 0 || suffix.compare(0, 3, ".mb") == 0) && suffix[3] >= '0' && suffix[3] <= '9')
            && !(suffix.size() > 7 && suffix.compare(suffix.size() - 6, 6, ".state") == 0)
            && !(suffix.size() > 9 && suffix.compare(suffix.size() - 8, 8, ".automap") == 0))
            continue;
        const std::string bytes = ReadDiskFile(source.folder + name);
        ok = !file.nFileSizeHigh && bytes.size() == file.nFileSizeLow && writeNew(name.substr(source.name.size()), bytes);
    } while (ok && FindNextFileA(find, &file));
    ok = ok && GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(find);
    if (ok && writeNew(".d2s.part", save) && MoveFileExA((to + ".d2s.part").c_str(), (to + ".d2s").c_str(), 0))
        return nullptr;
    bool cleaned = true;
    for (const auto& path : created)
        if (!DeleteFileA(path.c_str()))
            cleaned = false;
    if (!cleaned)
        return "Copy failed. Some new files remain in the destination folder.";
    return "Copy failed. Check available space and file permissions.";
}

extern "C" void IBLIS_ModMenuClose()
{
    MenuState& tMenu = Menu();
    tMenu.aMods.clear();
    tMenu.aProfiles.clear();
    tMenu.aCharacters.clear();
    tMenu.aRows.clear();
}

extern "C" int IBLIS_ModMenuProfileCount()
{
    return static_cast<int>(Menu().aProfiles.size());
}

extern "C" int IBLIS_ModMenuProfile()
{
    return Menu().nProfile;
}

// The profile's name for the screen (UTF-8): "No mods" for profile 0.
extern "C" const char* IBLIS_ModMenuProfileName(int nProfile)
{
    MenuState& tMenu = Menu();
    if (nProfile < 0 || nProfile >= static_cast<int>(tMenu.aProfiles.size()))
        return "";
    return tMenu.aProfiles[static_cast<size_t>(nProfile)].sName.c_str();
}

extern "C" void IBLIS_ModMenuSetProfile(int nProfile)
{
    MenuNote().clear();
    MenuState& tMenu = Menu();
    if (tMenu.aProfiles.empty())
        return;
    const int nCount = static_cast<int>(tMenu.aProfiles.size());
    tMenu.aCharacters.clear();
    tMenu.nProfile = ((nProfile % nCount) + nCount) % nCount;
    MenuLayRows();
}

// A new, empty profile ("Profile1", "Profile2", ...), made the current one. Written to Profiles\ by Apply.
extern "C" int IBLIS_ModMenuNewProfile()
{
    MenuNote().clear();
    MenuState& tMenu = Menu();
    for (int n = 1; n < 1000; ++n)
    {
        const std::string sName = "Profile" + std::to_string(n);
        bool bTaken = IsFile(tMenu.sBase + "Profiles\\" + sName + ".txt");
        for (const MenuProfile& tProfile : tMenu.aProfiles)
            bTaken = bTaken || _stricmp(tProfile.sName.c_str(), sName.c_str()) == 0;
        if (bTaken)
            continue;
        MenuProfile tProfile;
        tProfile.sName = sName;
        tProfile.bNew = true;
        tMenu.aProfiles.push_back(tProfile);
        tMenu.nProfile = static_cast<int>(tMenu.aProfiles.size()) - 1;
        MenuLayRows();
        return tMenu.nProfile;
    }
    return tMenu.nProfile;
}

extern "C" int IBLIS_ModMenuRowCount()
{
    return static_cast<int>(Menu().aRows.size());
}

// Bit 1: the current profile loads the mod. Bit 2: the mod has a problem (its manifest, or it's missing). Bit 4: it
// requires a mod that isn't installed, doesn't read, or is at a version that doesn't fit.
extern "C" int IBLIS_ModMenuRowState(int nRow)
{
    const MenuMod* pEntry = MenuRow(nRow);
    if (!pEntry)
        return 0;
    return (MenuEnabled(pEntry->pMod->sId) ? 1 : 0) | (pEntry->sProblem.empty() ? 0 : 2) | (MenuLacksRequirement(*pEntry->pMod) ? 4 : 0);
}

extern "C" int IBLIS_ModMenuRequirementCount(int nRow)
{
    const MenuMod* pEntry = MenuRow(nRow);
    return pEntry ? static_cast<int>(pEntry->pMod->aRequires.size()) : 0;
}

// A row's requirement nIndex as a line for the screen (UTF-8), and its colour in *pnColor: 2 green (in the profile),
// 4 gold (installed, not in the profile), 1 red (missing, broken or the wrong version).
extern "C" const char* IBLIS_ModMenuRequirement(int nRow, int nIndex, int* pnColor)
{
    std::string& sText = Menu().sText;
    sText.clear();
    const MenuMod* pEntry = MenuRow(nRow);
    if (!pEntry || nIndex < 0 || nIndex >= static_cast<int>(pEntry->pMod->aRequires.size()))
        return sText.c_str();
    const Requirement& tRequirement = pEntry->pMod->aRequires[static_cast<size_t>(nIndex)];
    std::string sVersion;
    const RequirementState eState = MenuRequirementState(tRequirement, &sVersion);
    const int n = MenuFind(tRequirement.sId);
    std::string sName = tRequirement.sId;
    if (n >= 0 && !Menu().aMods[static_cast<size_t>(n)].pMod->sName.empty())
        sName = Menu().aMods[static_cast<size_t>(n)].pMod->sName;
    sText = "Requires " + sName + (tRequirement.sRange.empty() ? std::string() : " " + tRequirement.sRange) + ": ";
    int nColor = 1;
    switch (eState)
    {
    case kRequirementOk: sText += "in this profile"; nColor = 2; break;
    case kRequirementNotInProfile: sText += "installed, not in this profile"; nColor = 4; break;
    case kRequirementMissing: sText += "not installed (Mods\\" + tRequirement.sId + ")"; break;
    case kRequirementVersion: sText += sVersion.empty() ? std::string("installed with no version (no manifest.json)") : "version " + sVersion + " is installed"; break;
    case kRequirementBroken: sText += "installed, but its manifest doesn't read"; break;
    }
    if (pnColor)
        *pnColor = nColor;
    return sText.c_str();
}

// What the last Add brought in besides the mod ("" when nothing), for the screen's status (UTF-8).
extern "C" const char* IBLIS_ModMenuNote()
{
    return MenuNote().c_str();
}

// Turns a row's mod on (last in the load order, after the installed mods it requires, which come in with it) or off.
// On "No mods", turning a mod on makes a new profile for it. Returns the mod's row afterwards.
extern "C" int IBLIS_ModMenuToggle(int nRow)
{
    MenuState& tMenu = Menu();
    const MenuMod* pEntry = MenuRow(nRow);
    if (!pEntry)
        return nRow;
    const std::string sId = pEntry->pMod->sId;
    if (tMenu.nProfile == 0)
        IBLIS_ModMenuNewProfile();
    std::vector<std::string>& aMods = MenuCurrent().aMods;
    bool bRemoved = false;
    for (size_t i = 0; i < aMods.size(); ++i)
    {
        if (_stricmp(aMods[i].c_str(), sId.c_str()) == 0)
        {
            aMods.erase(aMods.begin() + static_cast<std::ptrdiff_t>(i));
            bRemoved = true;
            break;
        }
    }
    MenuNote().clear();
    if (!bRemoved)
    {
        // its installed requirements first, so the profile loads as it stands
        std::set<std::string> aSeen;
        aSeen.insert(Lower(sId));
        std::string sAdded;
        MenuAddRequirements(*pEntry->pMod, aMods, aSeen, sAdded);
        aMods.push_back(sId);
        if (!sAdded.empty())
            MenuNote() = "Also added what it requires: " + sAdded + ".";
    }
    MenuLayRows();
    const int nNew = MenuRowOf(sId);
    return nNew >= 0 ? nNew : std::min(nRow, static_cast<int>(tMenu.aRows.size()) - 1);
}

// Moves a loaded mod one place earlier (-1) or later (+1) in the load order. Returns its row afterwards.
extern "C" int IBLIS_ModMenuMove(int nRow, int nDelta)
{
    MenuNote().clear();
    const MenuMod* pEntry = MenuRow(nRow);
    if (!pEntry || Menu().nProfile == 0)
        return nRow;
    const std::string sId = pEntry->pMod->sId;
    std::vector<std::string>& aMods = MenuCurrent().aMods;
    for (size_t i = 0; i < aMods.size(); ++i)
    {
        if (_stricmp(aMods[i].c_str(), sId.c_str()) != 0)
            continue;
        const long nTo = static_cast<long>(i) + nDelta;
        if (nTo >= 0 && nTo < static_cast<long>(aMods.size()))
            std::swap(aMods[i], aMods[static_cast<size_t>(nTo)]);
        break;
    }
    MenuLayRows();
    return MenuRowOf(sId);
}

// A row's text for the screen (UTF-8, "" when there is none): "name" (its name, or its id), "version", "author",
// "description", "requires", "kind", "order" (its place in the load order), "problem".
extern "C" const char* IBLIS_ModMenuText(int nRow, const char* szWhat)
{
    MenuState& tMenu = Menu();
    std::string& sText = tMenu.sText;
    sText.clear();
    const MenuMod* pEntry = MenuRow(nRow);
    if (!pEntry || !szWhat)
        return sText.c_str();
    const Mod& tMod = *pEntry->pMod;
    const std::string sWhat = szWhat;
    if (sWhat == "name")
        sText = tMod.sName.empty() ? tMod.sId : tMod.sName;
    else if (sWhat == "id")
        sText = tMod.sId;
    else if (sWhat == "version")
        sText = pEntry->bMissing || (!tMod.bManifest && !pEntry->sProblem.empty()) ? std::string() : tMod.bManifest ? "Version " + tMod.sVersion : std::string("Classic mod (no manifest.json)");
    else if (sWhat == "author")
        sText = tMod.sAuthor.empty() ? std::string() : "By " + tMod.sAuthor;
    else if (sWhat == "description")
        sText = tMod.sDescription;
    else if (sWhat == "kind")
        sText = !tMod.bManifest ? std::string() : tMod.sKind == "visual" ? "Visual: art, sound and interface only" : tMod.sKind == "server" ? "Server: runs on the host only" : "Gameplay";
    else if (sWhat == "incompatible")
    {
        for (const std::string& sOther : tMod.aIncompatible)
            sText += (sText.empty() ? std::string("Can't load with ") : ", ") + sOther;
    }
    else if (sWhat == "order")
    {
        const std::vector<std::string>& aMods = MenuCurrent().aMods;
        for (size_t i = 0; i < aMods.size(); ++i)
        {
            if (_stricmp(aMods[i].c_str(), tMod.sId.c_str()) == 0)
                sText = "Load order: " + std::to_string(i + 1) + " of " + std::to_string(aMods.size());
        }
        if (sText.empty())
            sText = "Not in this profile";
    }
    else if (sWhat == "problem")
        sText = !pEntry->sProblem.empty() ? pEntry->sProblem : pEntry->bIconRead ? pEntry->sIconProblem : std::string();
    return sText.c_str();
}

// The current profile checked as loading would check it: "" when it would load, else what stops it (UTF-8).
extern "C" const char* IBLIS_ModMenuStatus()
{
    std::string& sText = Menu().sText;
    sText = MenuCheck();
    return sText.c_str();
}

// A row's icon as a one-frame DC6 file in pPalette (the screen's palette: 256 entries of red, green, blue), or null when it has none: the
// mod's manifest "icon", a PNG (scaled down to fit 96x96) or a DC6 (at most 96x96). Made once per palette.
extern "C" const void* IBLIS_ModMenuIcon(int nRow, const unsigned char* pPalette, int* pnSize)
{
    MenuState& tMenu = Menu();
    MenuMod* pEntry = const_cast<MenuMod*>(MenuRow(nRow));
    if (pnSize)
        *pnSize = 0;
    if (!pEntry || !pPalette)
        return nullptr;
    const std::string sPalette(reinterpret_cast<const char*>(pPalette), 768);
    if (sPalette != tMenu.sIconPalette)
    {
        tMenu.sIconPalette = sPalette;
        for (MenuMod& tEntry : tMenu.aMods)
            tEntry.bIconRead = false;
    }
    if (!pEntry->bIconRead)
        MenuReadIcon(*pEntry, pPalette);
    if (pEntry->sIcon.empty())
        return nullptr;
    if (pnSize)
        *pnSize = static_cast<int>(pEntry->sIcon.size());
    return pEntry->sIcon.data();
}

// ---- The chosen mod's settings (0435) ----

namespace
{
const Mod::Setting* MenuSetting(int nRow, int nIndex, const Mod** ppMod)
{
    const MenuMod* pEntry = MenuRow(nRow);
    if (!pEntry || pEntry->bMissing || nIndex < 0 || nIndex >= static_cast<int>(pEntry->pMod->aSettings.size()))
        return nullptr;
    *ppMod = pEntry->pMod.get();
    return &pEntry->pMod->aSettings[static_cast<size_t>(nIndex)];
}

bool MenuSettingOn(const Mod& tMod, const Mod::Setting& tSetting)
{
    if (SettingLacking(tMod, tSetting))
        return false;
    const auto it = Menu().aSettings.find(SettingKey(tMod, tSetting));
    return it != Menu().aSettings.end() ? it->second != 0 : SettingOn(tMod, tSetting);
}
}   // namespace

// How many settings the mod on row nRow has (its manifest's "settings").
extern "C" int IBLIS_ModMenuSettingCount(int nRow)
{
    const MenuMod* pEntry = MenuRow(nRow);
    return pEntry && !pEntry->bMissing ? static_cast<int>(pEntry->pMod->aSettings.size()) : 0;
}

// A setting's button: "Hellfire: on". Its about, for the details: its name, what it does and why it is off when what it
// needs isn't found. szWhat "label" or "about".
extern "C" const char* IBLIS_ModMenuSettingText(int nRow, int nIndex, const char* szWhat)
{
    std::string& sText = Menu().sText;
    sText.clear();
    const Mod* pMod = nullptr;
    const Mod::Setting* pSetting = MenuSetting(nRow, nIndex, &pMod);
    if (!pSetting || !szWhat)
        return sText.c_str();
    const bool bOn = MenuSettingOn(*pMod, *pSetting);
    if (std::string(szWhat) == "label")
        sText = pSetting->sName + (bOn ? ": on" : ": off");
    else
    {
        sText = pSetting->sName + " (" + (bOn ? "on" : "off") + ")" + (pSetting->sAbout.empty() ? std::string() : ": " + pSetting->sAbout);
        if (SettingLacking(*pMod, *pSetting))
            sText += " Off: " + pSetting->sNeeds + " isn't to be found.";
    }
    return sText.c_str();
}

// Turns a setting on or off on the screen (Apply keeps it); 1 when it changed, 0 when it can't (what it needs is missing).
extern "C" int IBLIS_ModMenuSettingToggle(int nRow, int nIndex)
{
    const Mod* pMod = nullptr;
    const Mod::Setting* pSetting = MenuSetting(nRow, nIndex, &pMod);
    if (!pSetting || SettingLacking(*pMod, *pSetting))
        return 0;
    Menu().aSettings[SettingKey(*pMod, *pSetting)] = MenuSettingOn(*pMod, *pSetting) ? 0 : 1;
    return 1;
}

// Saves the current profile (Profiles\NAME.txt) and makes it IblisEngine.ini's. When it isn't what the game is running
// with, starts the game again with it and ends this process (it doesn't return). 0: saved, nothing to restart.
// -1: not done; *pszProblem says why.
extern "C" int IBLIS_ModMenuApply(const char** pszProblem)
{
    MenuState& tMenu = Menu();
    static std::string sProblem;
    sProblem.clear();
    if (pszProblem)
        *pszProblem = sProblem.c_str();
    if (tMenu.aProfiles.empty())
        return 0;
    sProblem = MenuCheck();
    if (!sProblem.empty())
    {
        if (pszProblem)
            *pszProblem = sProblem.c_str();
        return -1;
    }
    MenuProfile& tProfile = MenuCurrent();
    const std::string sName = tMenu.nProfile == 0 ? std::string() : tProfile.sName;
    if (!sName.empty() && (tProfile.bNew || tProfile.aMods != tProfile.aSaved))
    {
        std::string sText = "# Iblis Engine profile " + sName + ": the mods to load, one id per line, in load order.\r\n"
                            "# Written by the Mods screen; the ids are the names of the mods' folders, .mpq or .zip files in Mods\\.\r\n";
        for (const std::string& sId : tProfile.aMods)
            sText += sId + "\r\n";
        if (!MakeFolders(tMenu.sBase + "Profiles\\" + sName + ".txt") || !WriteDiskFile(tMenu.sBase + "Profiles\\" + sName + ".txt", sText))
        {
            sProblem = "Can't write Profiles\\" + sName + ".txt.";
            if (pszProblem)
                *pszProblem = sProblem.c_str();
            return -1;
        }
        tProfile.aSaved = tProfile.aMods;
        tProfile.bNew = false;
    }
    // the settings: every one not at its default, as -modsetting lines; the running game follows them at once (0435)
    std::string sSettings;
    for (const MenuMod& tEntry : tMenu.aMods)
    {
        if (tEntry.bMissing)
            continue;
        for (const Mod::Setting& tSetting : tEntry.pMod->aSettings)
        {
            const std::string sKey = SettingKey(*tEntry.pMod, tSetting);
            const auto it = tMenu.aSettings.find(sKey);
            const bool bOn = it != tMenu.aSettings.end() ? it->second != 0 : SettingOn(*tEntry.pMod, tSetting);
            if (bOn != tSetting.bDefault && !SettingLacking(*tEntry.pMod, tSetting))
                sSettings += "-modsetting " + tEntry.pMod->sId + ":" + tSetting.sId + "=" + (bOn ? "on" : "off")
                    + "   # the mods' settings (set by the Mods screen)\r\n";
        }
    }
    if (!WriteIniProfile(sName, sSettings))
    {
        sProblem = "Can't write IblisEngine.ini.";
        if (pszProblem)
            *pszProblem = sProblem.c_str();
        return -1;
    }
    for (const auto& tChoice : tMenu.aSettings)   // written: the running game follows them now
        SettingChoices()[tChoice.first] = tChoice.second;
    tMenu.aSettings.clear();
    // The game reads its mods once, at start: the same profile listing the same mods in the same order needs no restart.
    bool bSame = _stricmp(State().sProfile.c_str(), sName.c_str()) == 0;
    if (bSame && !sName.empty())
    {
        const std::vector<std::string>& aStarted = State().aListed;
        bSame = aStarted.size() == tProfile.aMods.size();
        for (size_t i = 0; bSame && i < aStarted.size(); ++i)
            bSame = _stricmp(aStarted[i].c_str(), tProfile.aMods[i].c_str()) == 0;
    }
    if (bSame)
        return 0;
    // Start again: this process's command line without its -profile, and the chosen one after it.
    std::string sLine = WithoutFlag(WithoutProfile(GetCommandLineA()), "modsetting");   // the settings are the ini's now
    if (!sName.empty())
        sLine += " -profile " + sName;
    STARTUPINFOA tStartup = {};
    tStartup.cb = sizeof(tStartup);
    PROCESS_INFORMATION tProcess = {};
    std::vector<char> aLine(sLine.begin(), sLine.end());
    aLine.push_back(0);
    if (!CreateProcessA(nullptr, aLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &tStartup, &tProcess))
    {
        sProblem = "Saved. Start the game again to play with it (it couldn't restart itself).";
        if (pszProblem)
            *pszProblem = sProblem.c_str();
        return -1;
    }
    CloseHandle(tProcess.hThread);
    CloseHandle(tProcess.hProcess);
    // The new game refuses to start while a window of the game's class exists ("Only one copy of Diablo II may run at a
    // time"): this process's windows go first, then the process, before the new one is far enough to look.
    EnumThreadWindows(GetCurrentThreadId(), [](HWND hWnd, LPARAM) -> BOOL { DestroyWindow(hWnd); return TRUE; }, 0);
    ExitProcess(0);
}

// ---- Component roles, the equip lock and dual wielding (docs/MODDING.md, "Component roles", "Equip lock") ----
//
// A class drawn from art made for another body (the Scions' mercenary sprites) lists, per animation (mode and weapon
// class) and component, where the component's token comes from: "art" "components" names a tab-separated table,
// Mode, WClass, Component, Role, Tokens. Roles: body (the body armour's look: Tokens lists its light, medium and heavy
// tokens, a missing heavier one taking the one before), weapon (the weapon held, either hand), right and left (the
// weapon in that hand), shield, none (not drawn); and, with Component "*", mode: the animation is drawn and timed with
// the mode in Tokens (a kick with the attack). Read once, at first use, under a lock: the server's thread asks too.
namespace
{
std::mutex gArtLock;

std::string ArtToken(unsigned int dwToken)   // a game token (four bytes, padded with spaces or zeros) in upper case
{
    std::string s;
    for (int i = 0; i < 4; ++i)
    {
        const char c = (char)((dwToken >> (8 * i)) & 0xFF);
        if (!c || c == ' ')
            break;
        s += (char)toupper((unsigned char)c);
    }
    return s;
}

const ModClass* ClassWithArt(int nClass)
{
    if (nClass < 7)
        return nullptr;
    int n = 7;
    for (const auto& pMod : State().aMods)
        for (const ModClass& tClass : pMod->aClasses)
            if (n++ == nClass)
            {
                const auto itFile = tClass.aArt.find("components");
                if (itFile == tClass.aArt.end())
                    return nullptr;
                std::lock_guard<std::mutex> tGuard(gArtLock);
                if (!tClass.bArtLoaded)
                {
                    static const char* const kComponents[16] = {"HD", "TR", "LG", "RA", "LA", "RH", "LH", "SH",
                                                                 "S1", "S2", "S3", "S4", "S5", "S6", "S7", "S8"};
                    static const char* const kRoles[] = {"none", "body", "weapon", "right", "left", "shield"};
                    std::string sFile = itFile->second;
                    std::replace(sFile.begin(), sFile.end(), '/', '\\');
                    const std::string sText = ReadModFile(*pMod, Lower(sFile));
                    if (sText.empty())
                        Fail("The mod \"" + pMod->sId + "\": the class \"" + tClass.sName + "\"'s components table " + itFile->second + " isn't in the mod.");
                    const std::vector<std::string> aLines = SplitLines(sText);
                    for (size_t nLine = 1; nLine < aLines.size(); ++nLine)
                    {
                        const std::vector<std::string> aCells = SplitTabs(aLines[nLine]);
                        if (aCells.size() < 4 || aCells[0].empty())
                            continue;
                        const std::string sWhere = itFile->second + " line " + std::to_string(nLine + 1);
                        std::string sKey = aCells[0] + aCells[1];
                        for (char& c : sKey)
                            c = (char)toupper((unsigned char)c);
                        auto itAnim = tClass.aAnims.find(sKey);
                        if (itAnim == tClass.aAnims.end())
                        {
                            ModClass::Anim tNew;
                            memset(tNew.aRole, -1, sizeof(tNew.aRole));
                            itAnim = tClass.aAnims.emplace(sKey, tNew).first;
                        }
                        const std::string sRole = Lower(aCells[3]);
                        if (aCells[2] == "*")
                        {
                            if (sRole != "mode" || aCells.size() < 5 || aCells[4].size() != 2)
                                Fail("The mod \"" + pMod->sId + "\": " + sWhere + ": a \"*\" row is Mode, WClass, *, mode, and the mode to use.");
                            std::string sMode = aCells[4];
                            for (char& c : sMode)
                                c = (char)toupper((unsigned char)c);
                            itAnim->second.sMode = sMode;
                            continue;
                        }
                        int nComponent = -1, nRole = -1;
                        for (int i = 0; i < 16; ++i)
                            if (Lower(aCells[2]) == Lower(kComponents[i]))
                                nComponent = i;
                        for (int i = 0; i < 6; ++i)
                            if (sRole == kRoles[i])
                                nRole = i;
                        if (nComponent < 0 || nRole < 0)
                            Fail("The mod \"" + pMod->sId + "\": " + sWhere + ": the component is HD, TR, LG, RA, LA, RH, LH, SH or S1 to S8, and the role body, weapon, right, left, shield or none.");
                        itAnim->second.aRole[nComponent] = (signed char)nRole;
                        if (nRole == 1)
                        {
                            // "LIT,MED,HVY": by the armour's weight; "...;LIH,MEH": those with a helmet worn (0151)
                            std::vector<std::string> aSets[2];
                            const std::string sLooks = aCells.size() > 4 ? aCells[4] : std::string();
                            std::string sLook;
                            int nSet = 0;
                            for (char c : sLooks + ",")
                                if (c == ',' || c == ';')
                                {
                                    if (!sLook.empty() && nSet < 2)
                                        aSets[nSet].push_back(sLook);
                                    sLook.clear();
                                    if (c == ';')
                                        ++nSet;
                                }
                                else if (c != ' ')
                                    sLook += c;
                            if (nSet > 1 || aSets[0].empty() || aSets[0].size() > 3 || aSets[1].size() > 3 || (nSet == 1 && aSets[1].empty()))
                                Fail("The mod \"" + pMod->sId + "\": " + sWhere + ": a body row lists one to three tokens, for light, medium and heavy armour, and may add \";\" and the same with a helmet worn.");
                            if (aSets[1].empty())
                                aSets[1] = aSets[0];
                            for (int k = 0; k < 2; ++k)
                                for (int i = 0; i < 3; ++i)
                                    itAnim->second.aLooks[nComponent][3 * k + i] = Lower(aSets[k][std::min<size_t>(i, aSets[k].size() - 1)]);
                        }
                    }
                    tClass.bArtLoaded = true;
                }
                return &tClass;
            }
    return nullptr;
}

const ModClass::Anim* AnimOf(const ModClass* pClass, unsigned int dwMode, unsigned int dwWClass)
{
    const auto it = pClass->aAnims.find(ArtToken(dwMode) + ArtToken(dwWClass));
    return it == pClass->aAnims.end() ? nullptr : &it->second;
}

unsigned int AsToken(const std::string& s, unsigned int dwPadding)   // s as a game token, padded as the token it replaces
{
    unsigned int dw = dwPadding;
    for (size_t i = 0; i < s.size() && i < 4; ++i)
        dw = (dw & ~(0xFFu << (8 * i))) | ((unsigned int)(unsigned char)s[i] << (8 * i));
    return dw;
}
}

// The mode a class's animation is drawn and timed with: dwMode itself, or its "mode" row's (D2Common's
// D2Common_10884, which names both the COF and the AnimData record). 0 when it has none.
extern "C" unsigned int IBLIS_ModClassModeArt(int nClass, unsigned int dwMode, unsigned int dwWClass)
{
    const ModClass* pClass = ClassWithArt(nClass);
    const ModClass::Anim* pAnim = pClass ? AnimOf(pClass, dwMode, dwWClass) : nullptr;
    if (!pAnim || pAnim->sMode.empty())
        return 0;
    return AsToken(pAnim->sMode, dwMode & 0xFFFF0000u);
}

// A component's role in a class's animation (after its mode row): -1 when the class has no table (1.14d's tokens),
// else 0 none, 1 body (pdwLooks, six: its light, medium and heavy tokens, then those with a helmet, padded as
// dwPadding), 2 weapon, 3 right,
// 4 left, 5 shield; a component the animation doesn't list is none.
extern "C" int IBLIS_ModClassComponentRole(int nClass, unsigned int dwMode, unsigned int dwWClass, int nComponent,
                                           unsigned int* pdwLooks, unsigned int dwPadding)
{
    const ModClass* pClass = ClassWithArt(nClass);
    if (!pClass)
        return -1;
    const ModClass::Anim* pAnim = AnimOf(pClass, dwMode, dwWClass);
    if (!pAnim || nComponent < 0 || nComponent >= 16 || pAnim->aRole[nComponent] < 0)
        return 0;
    if (pAnim->aRole[nComponent] == 1)
        for (int i = 0; i < 6; ++i)
            pdwLooks[i] = AsToken(pAnim->aLooks[nComponent][i], dwPadding);
    return pAnim->aRole[nComponent];
}

// Whether a class may equip an item ("equip"): 1 yes, 0 no, -1 the class has no lock. dwLook is the item's gfx code;
// dwWClass the weapon class it is wielded as (two-handed or not), 0 for a shield.
extern "C" int IBLIS_ModClassEquipAllowed(int nClass, unsigned int dwLook, unsigned int dwWClass, int bShield)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (!pClass || !pClass->bEquipLock)
        return -1;
    const auto it = pClass->aEquip.find(bShield ? std::string("shield") : Lower(ArtToken(dwWClass)));
    return it != pClass->aEquip.end() && it->second.count(Lower(ArtToken(dwLook))) ? 1 : 0;
}

// A class's "weaponSets" (0430), the nIndex-th: the item type's code, and the weapon class its art holds it in; nullptr past
// the last.
extern "C" const char* IBLIS_ModClassWeaponSet(int nClass, int nIndex, const char** pszWeaponClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    if (!pClass || nIndex < 0 || nIndex >= static_cast<int>(pClass->aWeaponSets.size()))
        return nullptr;
    *pszWeaponClass = pClass->aWeaponSets[nIndex].second.c_str();
    return pClass->aWeaponSets[nIndex].first.c_str();
}

// The item type a class's off hand takes beside a throwing item ("throwOffhand"), as itemtypes.txt's code; nullptr when
// it has none (0172).
extern "C" const char* IBLIS_ModClassThrowOffhand(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && !pClass->sThrowOffhand.empty() ? pClass->sThrowOffhand.c_str() : nullptr;
}

// Whether a class keeps each hand to its kind ("fixedHands": true, 0370): a weapon only in the weapon hand (body
// locations 4 and 11), a shield only in the off hand (5 and 12), as the owner ruled for Diablo's classes (2026-12-14).
// D2Common's INVENTORY_CanEquipItemAtBodyLoc, on the client's and the server's side.
extern "C" int IBLIS_ModClassFixedHands(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bFixedHands;
}

// Whether a class holds a weapon in each hand as the Barbarian does ("dualWield": true).
extern "C" int IBLIS_ModClassDualWield(int nClass)
{
    const ModClass* pClass = ModClassAt(nClass);
    return pClass && pClass->bDualWield;
}

// ---- D2R's loot filter (engine/patches/0214) ----
// A mod's manifest "lootFilter" gives D2R's item categories (itemuicategories.txt: each [name, is equipment, parent
// row, its items' quality may be tested]) and where items go: "types", an item type's code -> its category
// (itemtypes.txt's UICategory), "items", an item's code -> its own (UICatOverride). The player's profiles, D2R's own
// "profile code" (its export, JSON: a name and its rules), are kept for every character of the profile in
// LootFilter.json beside the saves: {"selected": name, "profiles": [code, ...]}. The selected profile decides which
// items the Show Items key labels, as D2R's 0x1401C1120 and 0x1401BFE30 decide it:
// - a quest item is always labelled;
// - an item an enabled show rule matches is labelled; else one an enabled hide rule matches is not; else it is.
// The chat command /lootfilter lists, selects, imports and exports profiles (IBLIS_LootFilterCommand).
namespace
{
const LootData* LootFilterData()
{
    for (const auto& pMod : State().aMods)
        if (pMod->pLootFilter)
            return pMod->pLootFilter.get();
    return nullptr;
}

const int IBLIS_LOOT_COLORS = 13;
void ChronicleCopy(const std::string& sText, char* szOut, int nOut);   // below

struct LootRule
{
    std::string sName;
    bool bEnabled = true, bHide = false, bEthSock = false, bGold = false;
    int nGold = 0;
    std::set<int> aRarity, aTiers, aCategories, aMiscCategories;
    std::set<std::string> aCodes, aMiscCodes;
    int nColor = -1;          // the label's colour, one of the game's font's (0 white ... 12), -1 its own
    std::string sSound;       // what plays as it drops: a sounds.txt row, or "file:x.wav" for LootSounds\x.wav; "" its own
    std::string sLabel;       // the label's text, %name% the item's own; "" its own
};

struct LootProfile
{
    std::string sName;
    Json tCode;   // as imported, written back to the file and exported unchanged
    std::vector<LootRule> aRules;
};

struct LootFilterState
{
    bool bLoaded = false;
    std::string sSelected;
    std::vector<LootProfile> aProfiles;
    std::string sError;   // why the file or a profile was not read
};

LootFilterState& LootFilter()
{
    static LootFilterState tState;
    return tState;
}

std::string LootFilterFile()
{
    char szFolder[MAX_PATH] = {};
    FOG_GetSavePath(szFolder, sizeof(szFolder));
    return std::string(szFolder) + "LootFilter.json";
}

void JsonWrite(const Json& t, std::string& sOut)
{
    switch (t.eType)
    {
    case Json::Null: sOut += "null"; break;
    case Json::Bool: sOut += t.bValue ? "true" : "false"; break;
    case Json::Number:
    {
        char szNumber[64];
        if (t.fValue == (double)(long long)t.fValue)
            sprintf(szNumber, "%lld", (long long)t.fValue);
        else
            sprintf(szNumber, "%.17g", t.fValue);
        sOut += szNumber;
        break;
    }
    case Json::String:
        sOut += '"';
        for (const char c : t.sValue)
        {
            if (c == '"' || c == '\\') { sOut += '\\'; sOut += c; }
            else if (c == '\n') sOut += "\\n";
            else if (c == '\r') sOut += "\\r";
            else if (c == '\t') sOut += "\\t";
            else if ((unsigned char)c < 0x20) { char szCode[8]; sprintf(szCode, "\\u%04x", (unsigned char)c); sOut += szCode; }
            else sOut += c;
        }
        sOut += '"';
        break;
    case Json::Array:
        sOut += '[';
        for (size_t i = 0; i < t.aItems.size(); ++i)
        {
            if (i) sOut += ',';
            JsonWrite(t.aItems[i], sOut);
        }
        sOut += ']';
        break;
    case Json::Object:
        sOut += '{';
        for (size_t i = 0; i < t.aMembers.size(); ++i)
        {
            if (i) sOut += ',';
            Json tKey;
            tKey.eType = Json::String;
            tKey.sValue = t.aMembers[i].first;
            JsonWrite(tKey, sOut);
            sOut += ':';
            JsonWrite(t.aMembers[i].second, sOut);
        }
        sOut += '}';
        break;
    }
}

int LootCategoryIndex(const LootData& tData, const std::string& sName)
{
    for (size_t i = 0; i < tData.aCategories.size(); ++i)
        if (tData.aCategories[i].sName == sName)
            return (int)i;
    return -1;
}

// A profile from D2R's code (LootFilterParser.cpp): its rules' enum sets by D2R's names, its categories by the mod's.
bool LootProfileFrom(const Json& tCode, const LootData& tData, LootProfile& tOut, std::string& sError)
{
    const Json* pName = tCode.eType == Json::Object ? tCode.Get("name") : nullptr;
    if (!pName || pName->eType != Json::String || pName->sValue.empty())
        return sError = "a profile without a name", false;
    const Json* pRules = tCode.Get("rules");
    if (!pRules || pRules->eType != Json::Array)
        return sError = "the profile \"" + pName->sValue + "\" has no rules array", false;
    tOut.sName = pName->sValue;
    tOut.tCode = tCode;
    static const char* const aszRarity[] = { "lowQuality", "normal", "hiQuality", "magic", "set", "rare", "unique" };
    static const char* const aszTier[] = { "normal", "exceptional", "elite" };
    for (const Json& tRule : pRules->aItems)
    {
        if (tRule.eType != Json::Object)
            return sError = "a rule of \"" + tOut.sName + "\" is not an object", false;
        LootRule tR;
        if (const Json* p = tRule.Get("name"))
            tR.sName = p->sValue;
        if (const Json* p = tRule.Get("enabled"))
            tR.bEnabled = p->eType != Json::Bool || p->bValue;
        if (const Json* p = tRule.Get("ruleType"))
            tR.bHide = p->sValue == "hide";
        if (const Json* p = tRule.Get("filterEtherealSocketed"))
            tR.bEthSock = p->eType == Json::Bool && p->bValue;
        if (const Json* p = tRule.Get("goldFilterValue"))
        {
            if (p->eType == Json::Number)
            {
                tR.bGold = true;
                tR.nGold = (int)p->fValue;
            }
        }
        auto Names = [&](const char* szKey, const char* const* aszNames, int nNames, int nFirst, std::set<int>& aOut) -> bool
        {
            const Json* p = tRule.Get(szKey);
            if (!p)
                return true;
            if (p->eType != Json::Array)
                return sError = std::string(szKey) + " of \"" + tR.sName + "\" is not an array", false;
            for (const Json& tItem : p->aItems)
            {
                int nFound = -1;
                for (int i = 0; i < nNames; ++i)
                    if (tItem.sValue == aszNames[i])
                        nFound = nFirst + i;
                if (nFound < 0)
                    return sError = "\"" + tItem.sValue + "\" in " + szKey + " of \"" + tR.sName + "\"", false;
                aOut.insert(nFound);
            }
            return true;
        };
        auto Categories = [&](const char* szKey, std::set<int>& aOut) -> bool
        {
            const Json* p = tRule.Get(szKey);
            if (!p)
                return true;
            if (p->eType != Json::Array)
                return sError = std::string(szKey) + " of \"" + tR.sName + "\" is not an array", false;
            for (const Json& tItem : p->aItems)
            {
                const int nCategory = LootCategoryIndex(tData, tItem.sValue);
                if (nCategory < 0)
                    return sError = "the category \"" + tItem.sValue + "\" in \"" + tR.sName + "\"", false;
                aOut.insert(nCategory);
            }
            return true;
        };
        auto Codes = [&](const char* szKey, std::set<std::string>& aOut) -> bool
        {
            const Json* p = tRule.Get(szKey);
            if (!p)
                return true;
            if (p->eType != Json::Array)
                return sError = std::string(szKey) + " of \"" + tR.sName + "\" is not an array", false;
            for (const Json& tItem : p->aItems)
                aOut.insert(tItem.sValue);
            return true;
        };
        if (!Names("equipmentRarity", aszRarity, 7, 1, tR.aRarity) || !Names("equipmentQuality", aszTier, 3, 0, tR.aTiers)
            || !Categories("equipmentCategory", tR.aCategories) || !Categories("itemCategory", tR.aMiscCategories)
            || !Codes("equipmentItemCode", tR.aCodes) || !Codes("itemCode", tR.aMiscCodes))
            return false;
        if (const Json* p = tRule.Get("iblisColor"))
            if (p->eType == Json::Number && p->fValue >= 0 && p->fValue < IBLIS_LOOT_COLORS)
                tR.nColor = (int)p->fValue;
        if (const Json* p = tRule.Get("iblisSound"))
            tR.sSound = p->sValue.substr(0, 63);
        if (const Json* p = tRule.Get("iblisName"))
            tR.sLabel = p->sValue.substr(0, 63);
        tOut.aRules.push_back(tR);
    }
    return true;
}

// The mod's preset profiles (0248) not already among the player's, by name: how many were added. A preset the tables
// can't read (a category they lack) is left out, with the first such reason kept.
int LootFilterAddPresets(LootFilterState& tState, const LootData& tData)
{
    int nAdded = 0;
    for (const std::string& sText : tData.aPresets)
    {
        LootProfile tProfile;
        std::string sError;
        Json tCode;
        JsonReader tReader(sText);
        if (!tReader.Read(tCode))
            sError = tReader.sError;
        if (!sError.empty() || !LootProfileFrom(tCode, tData, tProfile, sError))
        {
            if (tState.sError.empty())
                tState.sError = "the mod's preset: " + sError;
            continue;
        }
        bool bHave = false;
        for (const LootProfile& t : tState.aProfiles)
            bHave = bHave || t.sName == tProfile.sName;
        if (!bHave)
        {
            tState.aProfiles.push_back(tProfile);
            ++nAdded;
        }
    }
    return nAdded;
}

void LootFilterLoad()
{
    LootFilterState& tState = LootFilter();
    tState = LootFilterState();
    tState.bLoaded = true;
    const LootData* pData = LootFilterData();
    if (!pData)
        return;
    const std::string sText = ReadDiskFile(LootFilterFile());
    if (sText.empty())
    {
        // no LootFilter.json yet: the mod's presets (0248), none selected, so the game labels every item until the
        // player picks one
        LootFilterAddPresets(tState, *pData);
        return;
    }
    Json tFile;
    JsonReader tReader(sText);
    if (!tReader.Read(tFile) || tFile.eType != Json::Object)
    {
        tState.sError = "LootFilter.json: " + (tReader.sError.empty() ? std::string("not an object") : tReader.sError);
        return;
    }
    if (const Json* p = tFile.Get("selected"))
        tState.sSelected = p->sValue;
    if (const Json* pProfiles = tFile.Get("profiles"))
    {
        for (const Json& tCode : pProfiles->aItems)
        {
            LootProfile tProfile;
            std::string sError;
            if (LootProfileFrom(tCode, *pData, tProfile, sError))
                tState.aProfiles.push_back(tProfile);
            else if (tState.sError.empty())
                tState.sError = "LootFilter.json: " + sError;
        }
    }
}

bool LootFilterSave()
{
    const LootFilterState& tState = LootFilter();
    std::string sOut = "{\"selected\":";
    Json tSelected;
    tSelected.eType = Json::String;
    tSelected.sValue = tState.sSelected;
    JsonWrite(tSelected, sOut);
    sOut += ",\n\"profiles\":[";
    for (size_t i = 0; i < tState.aProfiles.size(); ++i)
    {
        sOut += i ? ",\n" : "\n";
        JsonWrite(tState.aProfiles[i].tCode, sOut);
    }
    sOut += "\n]}\n";
    return WriteDiskFile(LootFilterFile(), sOut);
}

const LootProfile* LootFilterSelected()
{
    LootFilterState& tState = LootFilter();
    if (!tState.bLoaded)
        LootFilterLoad();
    for (const LootProfile& tProfile : tState.aProfiles)
        if (tProfile.sName == tState.sSelected)
            return &tProfile;
    return nullptr;
}

std::string LootCode(unsigned int dwCode)
{
    std::string s;
    for (int i = 0; i < 4; ++i)
    {
        const char c = (char)(dwCode >> (8 * i));
        if (!c || c == ' ')
            break;
        s += c;
    }
    return s;
}
}   // namespace

// What the game tells of an item on the ground (UI/showitems.cpp).
struct IblisLootItem
{
    unsigned int dwCode;       // items.txt's code
    unsigned int dwTypeCode;   // its first item type's code
    int nQuality;              // 1 low quality ... 7 unique, 8 crafted
    int bEthSock;              // ethereal, or socketed with sockets
    int nTier;                 // 0 normal, 1 exceptional, 2 elite (D2R's 0x140371D80: its code is the uber code, else the ultra code)
    int bGold;                 // a gold pile, of nGold
    int nGold;
    int bQuest;                // a quest item
};

namespace
{
// D2R's 0x1401BFE30: whether a rule matches the item.
bool LootRuleMatches(const LootRule& tRule, const LootData& tData, const IblisLootItem& tItem, int nCategory, int nParent)
{
    const bool bRarity = !tRule.aRarity.empty() || tRule.bEthSock;
    if (!bRarity && tRule.aCategories.empty() && tRule.aCodes.empty() && tRule.aTiers.empty() && tRule.aMiscCategories.empty()
        && tRule.aMiscCodes.empty() && !tRule.bGold)
        return false;
    if (nCategory == 0)
    {
        // gold piles: a show rule's above its value, a hide rule's below it
        if (!tRule.bGold || !tItem.bGold)
            return false;
        return tRule.bHide ? tItem.nGold < tRule.nGold : tItem.nGold > tRule.nGold;
    }
    const std::string sCode = LootCode(tItem.dwCode);
    const LootCategory& tCategory = tData.aCategories[nCategory];
    if (!tCategory.bEquipment)
    {
        if (!tRule.aMiscCategories.empty() && (tRule.aMiscCategories.count(nCategory) || tRule.aMiscCategories.count(nParent)))
            return true;
        return !tRule.aMiscCodes.empty() && tRule.aMiscCodes.count(sCode);
    }
    if (bRarity)
    {
        const bool bEthSock = tRule.bEthSock && tItem.nQuality >= 1 && tItem.nQuality <= 3 && tItem.bEthSock;
        if (!bEthSock && !tRule.aRarity.count(tItem.nQuality))
            return false;
    }
    if (tCategory.bQualityFilter && !tRule.aTiers.empty() && !tRule.aTiers.count(tItem.nTier))
        return false;
    if (!tRule.aCategories.empty() && (tRule.aCategories.count(nCategory) || tRule.aCategories.count(nParent)))
        return true;
    if (!tRule.aCodes.empty())
        return tRule.aCodes.count(sCode) != 0;
    if (!tRule.aCategories.empty())
        return false;
    return bRarity || (tCategory.bQualityFilter && !tRule.aTiers.empty());
}
}   // namespace

namespace
{
// An item's category (D2R's 0x140372D70): its own, else its type's, else none (0); and that one's parent.
int LootItemCategory(const LootData& tData, unsigned int dwCode, unsigned int dwTypeCode, int* pParent)
{
    const int nCategories = (int)tData.aCategories.size();
    int nCategory = 0;
    const auto itItem = tData.aItems.find(LootCode(dwCode));
    const auto itType = tData.aTypes.find(LootCode(dwTypeCode));
    if (itItem != tData.aItems.end())
        nCategory = itItem->second;
    else if (itType != tData.aTypes.end())
        nCategory = itType->second;
    if (nCategory < 0 || nCategory >= nCategories)
        nCategory = 0;
    const int nParent = tData.aCategories[nCategory].nParent;
    *pParent = nParent < 0 || nParent >= nCategories ? 0 : nParent;
    return nCategory;
}
}   // namespace

// How a rule has an item look and sound as it drops (0645); D2Client's UI/showitems.cpp has the same struct.
struct IblisLootStyle
{
    int nColor;
    char szSound[64], szLabel[64];
};

// Whether the Show Items key labels the item: 1 with no loot filter. pStyle, when given, gets the first colour, sound and
// text the show rules it matches have.
extern "C" int IBLIS_LootFilterStyle(const IblisLootItem* pItem, IblisLootStyle* pStyle)
{
    if (pStyle)
    {
        *pStyle = IblisLootStyle();
        pStyle->nColor = -1;
    }
    const LootData* pData = LootFilterData();
    const LootProfile* pProfile = pData && pItem ? LootFilterSelected() : nullptr;
    if (!pProfile || pProfile->aRules.empty())
        return 1;
    int nParent;
    const int nCategory = LootItemCategory(*pData, pItem->dwCode, pItem->dwTypeCode, &nParent);
    bool bHidden = false, bShown = false;
    for (const LootRule& tRule : pProfile->aRules)
    {
        if (!tRule.bEnabled || ((bHidden || bShown) && tRule.bHide) || !LootRuleMatches(tRule, *pData, *pItem, nCategory, nParent))
            continue;
        if (tRule.bHide)
        {
            bHidden = true;
            continue;
        }
        bShown = true;
        if (!pStyle)
            break;
        if (pStyle->nColor < 0)
            pStyle->nColor = tRule.nColor;
        if (!pStyle->szSound[0])
            ChronicleCopy(tRule.sSound, pStyle->szSound, sizeof(pStyle->szSound));
        if (!pStyle->szLabel[0])
            ChronicleCopy(tRule.sLabel, pStyle->szLabel, sizeof(pStyle->szLabel));
    }
    return bShown || !bHidden || pItem->bQuest;
}

namespace
{
// The clipboard: Windows only (the Linux build's user32 has none).
bool LootClipboardText(std::string& sOut)
{
#ifdef __linux__
    (void)sOut;
    return false;
#else
    if (!OpenClipboard(nullptr))
        return false;
    bool bRead = false;
    if (HANDLE hData = GetClipboardData(CF_UNICODETEXT))
    {
        if (const wchar_t* wszText = (const wchar_t*)GlobalLock(hData))
        {
            const int nSize = WideCharToMultiByte(CP_UTF8, 0, wszText, -1, nullptr, 0, nullptr, nullptr);
            if (nSize > 1)
            {
                sOut.assign((size_t)nSize - 1, '\0');
                WideCharToMultiByte(CP_UTF8, 0, wszText, -1, &sOut[0], nSize, nullptr, nullptr);
                bRead = true;
            }
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return bRead;
#endif
}

bool LootClipboardSet(const std::string& sText)
{
#ifdef __linux__
    (void)sText;
    return false;
#else
    const int nSize = MultiByteToWideChar(CP_UTF8, 0, sText.c_str(), -1, nullptr, 0);
    if (nSize <= 0 || !OpenClipboard(nullptr))
        return false;
    EmptyClipboard();
    bool bSet = false;
    if (HGLOBAL hData = GlobalAlloc(GMEM_MOVEABLE, (size_t)nSize * sizeof(wchar_t)))
    {
        if (wchar_t* wszText = (wchar_t*)GlobalLock(hData))
        {
            MultiByteToWideChar(CP_UTF8, 0, sText.c_str(), -1, wszText, nSize);
            GlobalUnlock(hData);
            bSet = SetClipboardData(CF_UNICODETEXT, hData) != nullptr;
        }
        if (!bSet)
            GlobalFree(hData);
    }
    CloseClipboard();
    return bSet;
#endif
}
}   // namespace

// The chat command /lootfilter (UI/chat.cpp), szArgs what follows it. Its answer, lines in UTF-8 separated by '\n', goes
// into szOut (nOut bytes):
//   /lootfilter               the profiles, and which is selected
//   /lootfilter <name or n>   select a profile;  /lootfilter off   none
//   /lootfilter import        add the profile code on the clipboard (D2R's export) and select it
//   /lootfilter export        put the selected profile's code on the clipboard (for D2R's import)
//   /lootfilter reload        read LootFilter.json again
//   /lootfilter rename <name> rename the selected profile (0217)
//   /lootfilter presets       add the mod's preset profiles the player hasn't (0248)
extern "C" int IBLIS_LootEdSelected();
extern "C" int IBLIS_LootEdRenameSelected(const char* szName);
extern "C" int IBLIS_LootEdAddPresets();
extern "C" int IBLIS_ItemFilterHas();   // the item filter's (0672), below
extern "C" int IBLIS_ItemFilterOn();
extern "C" int IBLIS_ItemFilterList(int bLevels, int i, char* szOut, int nOut);
extern "C" int IBLIS_ItemFilterGet(int nWhat);
extern "C" void IBLIS_ItemFilterSet(int nWhat, int n);
extern "C" void IBLIS_ItemFilterReload();
extern "C" int IBLIS_ItemFilterStatus(char* szOut, int nOut);
extern "C" void IBLIS_LootFilterCommand(const char* szArgs, char* szOut, int nOut)
{
    std::string sArgs(szArgs ? szArgs : "");
    while (!sArgs.empty() && sArgs.front() == ' ')
        sArgs.erase(0, 1);
    while (!sArgs.empty() && sArgs.back() == ' ')
        sArgs.pop_back();
    std::string sAnswer;
    LootFilterState& tState = LootFilter();
    const LootData* pData = LootFilterData();
    if (!pData && IBLIS_ItemFilterHas())
    {
        // a mod's item filter (0672): /lootfilter <level>, off, reload; alone what is in use. Ctrl+L opens its page
        const std::string sLower = Lower(sArgs);
        char szName[96], szStatus[512];
        if (sLower == "reload")
            IBLIS_ItemFilterReload();
        else if (sLower == "off")
            IBLIS_ItemFilterSet(0, 0);
        else if (!sArgs.empty() && sArgs.find_first_not_of("0123456789") == std::string::npos)
            IBLIS_ItemFilterSet(1, std::atoi(sArgs.c_str()));
        IBLIS_ItemFilterList(0, IBLIS_ItemFilterGet(0), szName, sizeof(szName));
        IBLIS_ItemFilterStatus(szStatus, sizeof(szStatus));
        sAnswer = std::string("Item filter: ") + szName;
        if (IBLIS_ItemFilterOn())
        {
            IBLIS_ItemFilterList(1, IBLIS_ItemFilterGet(1), szName, sizeof(szName));
            sAnswer += std::string(", level ") + szName + "\n" + szStatus;
        }
    }
    else if (!pData)
        sAnswer = "No mod of this game has a loot filter.";
    else
    {
        if (!tState.bLoaded || Lower(sArgs) == "reload")
            LootFilterLoad();
        const std::string sLower = Lower(sArgs);
        if (sLower == "off")
        {
            tState.sSelected.clear();
            LootFilterSave();
            sAnswer = "Loot filter off: every item is labelled.";
        }
        else if (sLower == "import")
        {
            std::string sText, sError;
            Json tCode;
            LootProfile tProfile;
            if (!LootClipboardText(sText))
                sAnswer = "The clipboard has no text: copy a profile code (D2R's loot filter export) first.";
            else
            {
                JsonReader tReader(sText);
                if (!tReader.Read(tCode))
                    sAnswer = "The clipboard is not a profile code: " + tReader.sError + ".";
                else if (!LootProfileFrom(tCode, *pData, tProfile, sError))
                    sAnswer = "The profile code was not taken: " + sError + ".";
                else
                {
                    bool bReplaced = false;
                    for (LootProfile& tOld : tState.aProfiles)
                        if (tOld.sName == tProfile.sName)
                            tOld = tProfile, bReplaced = true;
                    if (!bReplaced)
                        tState.aProfiles.push_back(tProfile);
                    tState.sSelected = tProfile.sName;
                    LootFilterSave();
                    sAnswer = "Loot filter \"" + tProfile.sName + "\" " + (bReplaced ? "replaced" : "imported") + " and selected ("
                        + std::to_string(tProfile.aRules.size()) + " rules).";
                }
            }
        }
        else if (sLower.compare(0, 7, "rename ") == 0)
        {
            // the loot filter screen names a new profile "Profile N"; this renames the selected one (0217)
            const int nProfile = IBLIS_LootEdSelected();
            const std::string sName = sArgs.substr(7);
            if (nProfile < 0)
                sAnswer = "No loot filter is selected.";
            else if (!IBLIS_LootEdRenameSelected(sName.c_str()))
                sAnswer = "\"" + sName + "\" is empty or taken.";
            else
                sAnswer = "Loot filter renamed \"" + tState.sSelected + "\".";
        }
        else if (sLower == "presets")
        {
            const int nAdded = IBLIS_LootEdAddPresets();
            sAnswer = nAdded ? "Added " + std::to_string(nAdded) + " preset profile" + (nAdded == 1 ? "." : "s.")
                             : std::string(pData->aPresets.empty() ? "This mod has no preset profiles." : "Every preset profile is already there.");
        }
        else if (sLower == "export")
        {
            const LootProfile* pProfile = LootFilterSelected();
            std::string sText;
            if (pProfile)
                JsonWrite(pProfile->tCode, sText);
            if (!pProfile)
                sAnswer = "No loot filter is selected.";
            else if (!LootClipboardSet(sText))
                sAnswer = "The clipboard could not be written.";
            else
                sAnswer = "Loot filter \"" + pProfile->sName + "\" copied to the clipboard.";
        }
        else if (!sArgs.empty() && sLower != "reload")
        {
            const LootProfile* pFound = nullptr;
            const int nNumber = std::atoi(sArgs.c_str());
            for (size_t i = 0; i < tState.aProfiles.size(); ++i)
                if (Lower(tState.aProfiles[i].sName) == sLower || (nNumber > 0 && std::to_string(nNumber) == sArgs && (int)i + 1 == nNumber))
                    pFound = &tState.aProfiles[i];
            if (!pFound)
                sAnswer = "No loot filter \"" + sArgs + "\": /lootfilter lists them.";
            else
            {
                tState.sSelected = pFound->sName;
                LootFilterSave();
                sAnswer = "Loot filter \"" + pFound->sName + "\" selected.";
            }
        }
        else
        {
            sAnswer = tState.aProfiles.empty() ? "No loot filters: copy a profile code and type /lootfilter import."
                                               : "Loot filters (/lootfilter <number>, off, import, export):";
            for (size_t i = 0; i < tState.aProfiles.size(); ++i)
                sAnswer += "\n" + std::to_string(i + 1) + ". " + tState.aProfiles[i].sName
                    + (tState.aProfiles[i].sName == tState.sSelected ? "  (selected)" : "");
            if (!tState.aProfiles.empty() && !LootFilterSelected())
                sAnswer += "\nNone selected: every item is labelled.";
        }
        if (!tState.sError.empty())
            sAnswer += "\n" + tState.sError;
    }
    if (szOut && nOut > 0)
    {
        const size_t nCopy = std::min(sAnswer.size(), (size_t)nOut - 1);
        memcpy(szOut, sAnswer.data(), nCopy);
        szOut[nCopy] = 0;
    }
}

// ---- D2R's Chronicle (engine/patches/0215) ----
// With a mod whose manifest has "chronicle", the game records the set items and uniques its player identifies and the
// runewords he makes, as D2R's Chronicle does (D2Game GAME/Clients.cpp tells the client; D2Client UI/text.cpp records).
// The record is kept for every character of the save folder in Chronicle.json beside the saves: {"entries": [{"type":
// 0 set item, 1 unique, 2 runeword, "key": its index name, "name": its name as shown, "foundBy": the character,
// "droppedBy": the monster, "time": seconds since 1970}, ...]}, in the order found.
namespace
{
struct ChronicleEntry
{
    int nType;
    std::string sKey, sName, sFoundBy, sDroppedBy;
    long long nTime;
};

struct ChronicleState
{
    bool bLoaded = false;
    std::vector<ChronicleEntry> aEntries;
    int nRewardsOff = 0;   // the rewards the player turned off, a bit each (0243): 1 Backlight, 2 Footsteps, 4 Town Portal
};

ChronicleState& Chronicle()
{
    static ChronicleState tState;
    return tState;
}

std::string ChronicleFile()
{
    char szFolder[MAX_PATH] = {};
    FOG_GetSavePath(szFolder, sizeof(szFolder));
    return std::string(szFolder) + "Chronicle.json";
}

const Mod* ChronicleMod()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bChronicle)
            return pMod.get();
    return nullptr;
}

const Mod* CompendiumMod()
{
    for (const auto& pMod : State().aMods)
        if (!pMod->aCompendiumTypes.empty())
            return pMod.get();
    return nullptr;
}

void ChronicleLoad()
{
    ChronicleState& tState = Chronicle();
    tState = ChronicleState();
    tState.bLoaded = true;
    const std::string sText = ReadDiskFile(ChronicleFile());
    if (sText.empty())
        return;
    Json tFile;
    JsonReader tReader(sText);
    if (!tReader.Read(tFile) || tFile.eType != Json::Object)
    {
        IBLIS_ModKeepDamaged(ChronicleFile().c_str());   // the next save writes over it
        return;
    }
    if (const Json* pOff = tFile.Get("rewardsOff"))
        if (pOff->eType == Json::Number)
            tState.nRewardsOff = (int)pOff->fValue & 7;
    const Json* pEntries = tFile.Get("entries");
    if (!pEntries || pEntries->eType != Json::Array)
        return;
    for (const Json& tEntry : pEntries->aItems)
    {
        const Json* pType = tEntry.Get("type");
        const Json* pKey = tEntry.Get("key");
        if (!pType || pType->eType != Json::Number || !pKey || pKey->eType != Json::String)
            continue;
        ChronicleEntry tOut;
        tOut.nType = (int)pType->fValue;
        tOut.sKey = pKey->sValue;
        if (const Json* p = tEntry.Get("name")) tOut.sName = p->sValue;
        if (const Json* p = tEntry.Get("foundBy")) tOut.sFoundBy = p->sValue;
        if (const Json* p = tEntry.Get("droppedBy")) tOut.sDroppedBy = p->sValue;
        const Json* pTime = tEntry.Get("time");
        tOut.nTime = pTime && pTime->eType == Json::Number ? (long long)pTime->fValue : 0;
        tState.aEntries.push_back(tOut);
    }
}

bool ChronicleSave()
{
    std::string sOut = "{\"rewardsOff\": " + std::to_string(Chronicle().nRewardsOff) + ",\n\"entries\": [";
    const auto& aEntries = Chronicle().aEntries;
    for (size_t i = 0; i < aEntries.size(); ++i)
    {
        Json tEntry;
        tEntry.eType = Json::Object;
        Json t;
        t.eType = Json::Number; t.fValue = aEntries[i].nType; tEntry.aMembers.emplace_back("type", t);
        t = Json(); t.eType = Json::String; t.sValue = aEntries[i].sKey; tEntry.aMembers.emplace_back("key", t);
        t.sValue = aEntries[i].sName; tEntry.aMembers.emplace_back("name", t);
        t.sValue = aEntries[i].sFoundBy; tEntry.aMembers.emplace_back("foundBy", t);
        t.sValue = aEntries[i].sDroppedBy; tEntry.aMembers.emplace_back("droppedBy", t);
        t = Json(); t.eType = Json::Number; t.fValue = (double)aEntries[i].nTime; tEntry.aMembers.emplace_back("time", t);
        sOut += i ? ",\n" : "\n";
        JsonWrite(tEntry, sOut);
    }
    sOut += "\n]}\n";
    return WriteDiskFile(ChronicleFile(), sOut);
}

ChronicleState& ChronicleLoaded()
{
    if (!Chronicle().bLoaded)
        ChronicleLoad();
    return Chronicle();
}
}   // namespace

// Whether a mod of the game has D2R's Chronicle.
extern "C" int IBLIS_ModChronicle()
{
    return ChronicleMod() != nullptr;
}

extern "C" int IBLIS_HolyGrail()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bHolyGrail)
            return 1;
    return 0;
}

// Whether the Chronicle leaves out a set item (0) or a unique (1), by its index name (D2R's disableChronicle).
extern "C" int IBLIS_ModChronicleExcluded(int nType, const char* szName)
{
    const Mod* pMod = ChronicleMod();
    if (IBLIS_HolyGrail())
        return !szName || !*szName || strncmp(szName, "iblis-unused-", 13) == 0;
    return pMod && szName && nType >= 0 && nType < 2 && pMod->aChronicleExcluded[nType].count(szName) != 0;
}

// Records an entry (UTF-8 texts); 1 when it is new, 0 when the Chronicle has it already.
extern "C" int IBLIS_ChronicleRecord(int nType, const char* szKey, const char* szName, const char* szFoundBy, const char* szDroppedBy)
{
    if (!ChronicleMod() || !szKey)
        return 0;
    ChronicleState& tState = ChronicleLoaded();
    for (const ChronicleEntry& tEntry : tState.aEntries)
        if (tEntry.nType == nType && tEntry.sKey == szKey)
            return 0;
    tState.aEntries.push_back({nType, szKey, szName ? szName : "", szFoundBy ? szFoundBy : "", szDroppedBy ? szDroppedBy : "",
                               (long long)time(nullptr)});
    ChronicleSave();
    return 1;
}

// The Chronicle's rewards (0243): whether the player turned one off (0 Backlight, for the uniques; 1 Footsteps, for the
// set items; 2 Town Portal, for the runewords), and turning one off or on, saved in Chronicle.json at once.
extern "C" int IBLIS_ChronicleRewardOff(int nReward)
{
    return ChronicleMod() && nReward >= 0 && nReward < 3 && (ChronicleLoaded().nRewardsOff >> nReward & 1);
}

extern "C" void IBLIS_ChronicleSetRewardOff(int nReward, int bOff)
{
    if (!ChronicleMod() || nReward < 0 || nReward >= 3)
        return;
    ChronicleState& tState = ChronicleLoaded();
    const int nOld = tState.nRewardsOff;
    tState.nRewardsOff = bOff ? nOld | 1 << nReward : nOld & ~(1 << nReward);
    if (tState.nRewardsOff != nOld)
        ChronicleSave();
}

// Whether the Chronicle has an entry.
extern "C" int IBLIS_ChronicleHas(int nType, const char* szKey)
{
    if (!ChronicleMod() || !szKey)
        return 0;
    for (const ChronicleEntry& tEntry : ChronicleLoaded().aEntries)
        if (tEntry.nType == nType && tEntry.sKey == szKey)
            return 1;
    return 0;
}

// How many entries of a type it has.
extern "C" int IBLIS_ChronicleFound(int nType)
{
    int n = 0;
    if (ChronicleMod())
        for (const ChronicleEntry& tEntry : ChronicleLoaded().aEntries)
            n += tEntry.nType == nType;
    return n;
}

// The nth newest entry as a line (UTF-8): its name, who found it, what dropped it and when; 0 past the last.
extern "C" int IBLIS_ChronicleRecent(int nIndex, char* szOut, int nOut)
{
    if (!ChronicleMod() || !szOut || nOut <= 0)
        return 0;
    const auto& aEntries = ChronicleLoaded().aEntries;
    if (nIndex < 0 || nIndex >= (int)aEntries.size())
        return 0;
    const ChronicleEntry& tEntry = aEntries[aEntries.size() - 1 - (size_t)nIndex];
    std::string sLine = tEntry.sName.empty() ? tEntry.sKey : tEntry.sName;
    if (!tEntry.sFoundBy.empty())
        sLine += ", found by " + tEntry.sFoundBy;
    if (!tEntry.sDroppedBy.empty())
        sLine += ", dropped by " + tEntry.sDroppedBy;
    if (tEntry.nTime > 0)
    {
        const time_t nTime = (time_t)tEntry.nTime;
        if (const tm* pTm = localtime(&nTime))
        {
            char szWhen[32];
            strftime(szWhen, sizeof(szWhen), "%m/%d/%Y, %H:%M", pTm);   // D2R's ChronicleEntryFoundTimestampFormat
            sLine += std::string(", ") + szWhen;
        }
    }
    const size_t nCopy = std::min(sLine.size(), (size_t)nOut - 1);
    memcpy(szOut, sLine.data(), nCopy);
    szOut[nCopy] = 0;
    return 1;
}

// ---- The Chronicle's bestiary and playtime (engine/patches/0649) ----
// Kept in Bestiary.json beside Chronicle.json, for every character of the save folder: {"played": milliseconds in games,
// "monsters": {"<monstats.txt row>": [kills, as a champion, as a unique], ...}, "superuniques": {"<superuniques.txt row>":
// [kills], ...}}. A file of its own, since it is written all through a game and an engine without it would drop its
// fields from Chronicle.json. Written at most every 30 seconds, and on leaving a game.
namespace
{
const int kBestiarySuper = 0x10000;   // added to a superunique's row (D2Client Unknown_004A6460.cpp, IBLIS_BST_SUPER)

struct BestiaryState
{
    bool bLoaded = false;
    bool bChanged = false;
    DWORD nSaved = 0;
    double fPlayed = 0;   // milliseconds
    std::map<int, std::array<int, 3>> aKills;
};

std::string BestiaryFile()
{
    const std::string sFile = ChronicleFile();
    return sFile.substr(0, sFile.size() - strlen("Chronicle.json")) + "Bestiary.json";
}

BestiaryState& Bestiary()
{
    static BestiaryState tState;
    if (tState.bLoaded)
        return tState;
    tState.bLoaded = true;
    tState.nSaved = GetTickCount();
    const std::string sText = ReadDiskFile(BestiaryFile());
    if (sText.empty())
        return tState;
    Json tFile;
    JsonReader tReader(sText);
    if (!tReader.Read(tFile) || tFile.eType != Json::Object)
    {
        IBLIS_ModKeepDamaged(BestiaryFile().c_str());   // the next save writes over it
        return tState;
    }
    if (const Json* pPlayed = tFile.Get("played"))
        if (pPlayed->eType == Json::Number && pPlayed->fValue > 0)
            tState.fPlayed = pPlayed->fValue;
    for (int bSuper = 0; bSuper < 2; ++bSuper)
    {
        const Json* pRows = tFile.Get(bSuper ? "superuniques" : "monsters");
        if (!pRows || pRows->eType != Json::Object)
            continue;
        for (const auto& tRow : pRows->aMembers)
        {
            const int nRow = atoi(tRow.first.c_str());
            if (nRow < 0 || nRow >= kBestiarySuper || tRow.second.eType != Json::Array)
                continue;
            std::array<int, 3>& aCounts = tState.aKills[bSuper ? nRow + kBestiarySuper : nRow];
            for (size_t i = 0; i < 3 && i < tRow.second.aItems.size(); ++i)
                aCounts[i] = std::max(0, (int)tRow.second.aItems[i].fValue);
        }
    }
    return tState;
}
}   // namespace

extern "C" void IBLIS_BestiarySave()
{
    BestiaryState& tState = Bestiary();
    if (!tState.bChanged)
        return;
    tState.nSaved = GetTickCount();
    std::string sOut = "{\"played\": " + std::to_string((long long)tState.fPlayed);
    for (int bSuper = 0; bSuper < 2; ++bSuper)
    {
        sOut += bSuper ? "},\n\"superuniques\": {" : ",\n\"monsters\": {";
        const char* szComma = "";
        for (const auto& tRow : tState.aKills)
        {
            if ((tRow.first >= kBestiarySuper) != (bSuper != 0))
                continue;
            const auto& a = tRow.second;
            sOut += szComma + ("\"" + std::to_string(tRow.first & (kBestiarySuper - 1))) + "\": [" + std::to_string(a[0]) + ", "
                + std::to_string(a[1]) + ", " + std::to_string(a[2]) + "]";
            szComma = ", ";
        }
    }
    sOut += "}}\n";
    if (WriteDiskFile(BestiaryFile(), sOut))
        tState.bChanged = false;
}

// Time spent in a game, added; the seconds in all.
extern "C" int IBLIS_BestiaryPlayed(unsigned int nMilliseconds)
{
    BestiaryState& tState = Bestiary();
    if (nMilliseconds)
    {
        tState.fPlayed += nMilliseconds;
        tState.bChanged = true;
        if (GetTickCount() - tState.nSaved >= 30000)
            IBLIS_BestiarySave();
    }
    return (int)(tState.fPlayed / 1000);
}

extern "C" void IBLIS_BestiaryKill(int nRow, int nRank)
{
    if (nRow < 0 || nRank < 0 || nRank >= 3)
        return;
    ++Bestiary().aKills[nRow][nRank];
    Bestiary().bChanged = true;
}

// The kills of a row (-1 for all of them) as a rank (-1 for any).
extern "C" int IBLIS_BestiaryKills(int nRow, int nRank)
{
    int n = 0;
    const auto& aKills = Bestiary().aKills;
    for (auto it = nRow < 0 ? aKills.begin() : aKills.find(nRow); it != aKills.end(); ++it)
    {
        for (int i = 0; i < 3; ++i)
            n += nRank < 0 || nRank == i ? it->second[i] : 0;
        if (nRow >= 0)
            break;
    }
    return n;
}

// ---- A mod's "itemFilter" (engine/patches/0672) ----
// Filters in Project Diablo 2's filter language (ItemFilter.cpp; docs/MODDING.md, "Item filter"): the mod's own, and the
// player's in Filters\*.filter beside the game. The player's choice is kept in ItemFilter.json beside the saves:
// {"filter": its name, "" off, "level": the strictness, "sounds": ..., "notices": ...}.
namespace
{
struct ItemFilterState
{
    bool bLoaded = false, bSounds = true, bNotices = true;
    std::vector<std::pair<std::string, std::string>> aFilters;   // the name, and its file; "" the mod's
    std::string sSelected;
    int nLevel = 1;
    ItemFilter tFilter;
    struct Made { unsigned int nKey; IblisFilterResult tResult; };
    std::map<unsigned int, Made> aMade;   // by unit: kept until what the rules see of it changes
};

Mod* ItemFilterMod()
{
    Mod* pFound = nullptr;
    for (const auto& pMod : State().aMods)
        if (!pMod->sItemFilter.empty())
            pFound = pMod.get();
    return pFound;
}

std::string ItemFilterFile()
{
    const std::string sFile = ChronicleFile();
    return sFile.substr(0, sFile.size() - strlen("Chronicle.json")) + "ItemFilter.json";
}

std::string ItemFilterName(const std::string& sPath)
{
    const std::string sName = sPath.substr(sPath.find_last_of('\\') + 1);
    return sName.substr(0, sName.find_last_of('.'));
}

void ItemFilterOpen(ItemFilterState& tState)
{
    tState.aMade.clear();
    tState.tFilter = ItemFilter();
    for (const auto& t : tState.aFilters)
        if (t.first == tState.sSelected)
            tState.tFilter = ItemFilterRead(t.second.empty() ? ReadModFile(*ItemFilterMod(), ItemFilterMod()->sItemFilter) : ReadDiskFile(t.second));
}

ItemFilterState& ItemFilters()
{
    static ItemFilterState tState;
    Mod* pMod = ItemFilterMod();
    if (tState.bLoaded || !pMod)
        return tState;
    tState.bLoaded = true;
    tState.aFilters = { { ItemFilterName(pMod->sItemFilter), "" } };
    const std::string sFolder = ExeFolder() + "Filters\\";
    WIN32_FIND_DATAA tData;
    HANDLE hFind = FindFirstFileA((sFolder + "*").c_str(), &tData);
    std::vector<std::string> aNames;
    if (hFind != INVALID_HANDLE_VALUE)
    {
        do
        {
            const std::string sName = tData.cFileName;
            if (!(tData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && sName.size() > 7 && Lower(sName.substr(sName.size() - 7)) == ".filter")
                aNames.push_back(sName);
        } while (FindNextFileA(hFind, &tData));
        FindClose(hFind);
    }
    std::sort(aNames.begin(), aNames.end());
    for (const std::string& sName : aNames)
    {
        if (ItemFilterName(sName) == tState.aFilters[0].first)
            tState.aFilters[0].second = sFolder + sName;   // the player's own copy of the mod's
        else
            tState.aFilters.push_back({ ItemFilterName(sName), sFolder + sName });
    }

    tState.sSelected = tState.aFilters[0].first;
    const std::string sFile = ItemFilterFile();
    if (IsFile(sFile))
    {
        const std::string sText = ReadDiskFile(sFile);
        Json tFile;
        JsonReader tReader(sText);
        if (tReader.Read(tFile) && tFile.eType == Json::Object)
        {
            const auto Flag = [&](const char* szKey, bool* pFlag)
            {
                const Json* p = tFile.Get(szKey);
                if (p && p->eType == Json::Bool)
                    *pFlag = p->bValue;
            };
            Flag("sounds", &tState.bSounds);
            Flag("notices", &tState.bNotices);
            if (const Json* p = tFile.Get("level"))
                if (p->eType == Json::Number && p->fValue >= 0 && p->fValue <= 12)
                    tState.nLevel = (int)p->fValue;
            if (const Json* p = tFile.Get("filter"))
                for (const auto& t : tState.aFilters)
                    if (p->eType == Json::String && (p->sValue.empty() || p->sValue == t.first))
                        tState.sSelected = p->sValue;
        }
        else
            IBLIS_ModKeepDamaged(sFile.c_str());   // the next change writes over it
    }
    ItemFilterOpen(tState);
    return tState;
}

void ItemFilterSave()
{
    ItemFilterState& tState = ItemFilters();
    tState.aMade.clear();
    Json tName;
    tName.eType = Json::String;
    tName.sValue = tState.sSelected;
    std::string sOut = "{\"filter\": ";
    JsonWrite(tName, sOut);
    sOut += ", \"level\": " + std::to_string(tState.nLevel) + ", \"sounds\": " + (tState.bSounds ? "true" : "false")
        + ", \"notices\": " + (tState.bNotices ? "true" : "false") + "}\n";
    WriteDiskFile(ItemFilterFile(), sOut);
}

int ItemFilterLevel(const ItemFilterState& tState)
{
    return std::min(tState.nLevel, (int)tState.tFilter.aLevels.size());
}
}   // namespace

// Whether a mod has a filter, and whether one is in use.
extern "C" int IBLIS_ItemFilterHas()
{
    return ItemFilterMod() != nullptr;
}
extern "C" int IBLIS_ItemFilterOn()
{
    return ItemFilterMod() && !ItemFilters().sSelected.empty();
}

// What the filter makes of a unit: as it was made with the same nKey, 0 when it has to be made again.
extern "C" const IblisFilterResult* IBLIS_ItemFilterMade(unsigned int nUnitId, unsigned int nKey)
{
    const auto& aMade = ItemFilters().aMade;
    const auto it = aMade.find(nUnitId);
    return it != aMade.end() && it->second.nKey == nKey ? &it->second.tResult : nullptr;
}
extern "C" const IblisFilterResult* IBLIS_ItemFilterMake(unsigned int nUnitId, unsigned int nKey, const IblisFilterItem* pItem)
{
    ItemFilterState& tState = ItemFilters();
    if (tState.aMade.size() > 4096)
        tState.aMade.clear();
    ItemFilterState::Made& t = tState.aMade[nUnitId];
    t.nKey = nKey;
    ItemFilterRun(tState.tFilter, ItemFilterLevel(tState), *pItem, t.tResult);
    if (!tState.bSounds)
        t.tResult.nSound = 0;
    if (!tState.bNotices)
        t.tResult.bNotify = 0;
    return &t.tResult;
}

// The page's lists (D2Client IblisModUi.inl): the filters, and the filter's levels; the choices, kept at once.
extern "C" int IBLIS_ItemFilterList(int bLevels, int i, char* szOut, int nOut)   // the i-th's name; how many
{
    ItemFilterState& tState = ItemFilters();
    const int nCount = bLevels ? (int)tState.tFilter.aLevels.size() + 1 : (int)tState.aFilters.size() + 1;
    if (szOut && i >= 0 && i < nCount)
        ChronicleCopy(bLevels ? (i ? std::to_string(i) + " - " + tState.tFilter.aLevels[i - 1] : "0 - Show All Items") : i ? tState.aFilters[i - 1].first : "Off", szOut, nOut);
    return nCount;
}
extern "C" int IBLIS_ItemFilterGet(int nWhat)   // 0 the filter, 1 the level, 2 the sounds, 3 the notices
{
    ItemFilterState& tState = ItemFilters();
    for (size_t i = 0; nWhat == 0 && i < tState.aFilters.size(); ++i)
        if (tState.aFilters[i].first == tState.sSelected)
            return (int)i + 1;
    return nWhat == 1 ? ItemFilterLevel(tState) : nWhat == 2 ? tState.bSounds : nWhat == 3 ? tState.bNotices : 0;
}
extern "C" void IBLIS_ItemFilterSet(int nWhat, int n)
{
    ItemFilterState& tState = ItemFilters();
    if (nWhat == 0 && n >= 0 && n <= (int)tState.aFilters.size())
    {
        tState.sSelected = n ? tState.aFilters[n - 1].first : "";
        ItemFilterOpen(tState);
    }
    else if (nWhat == 1 && n >= 0 && n <= (int)tState.tFilter.aLevels.size())
        tState.nLevel = n;
    else if (nWhat == 2)
        tState.bSounds = n != 0;
    else if (nWhat == 3)
        tState.bNotices = n != 0;
    else
        return;
    ItemFilterSave();
}
// The files are read again, as they are now.
extern "C" void IBLIS_ItemFilterReload()
{
    ItemFilters().bLoaded = false;
    ItemFilters();
}
// Its rules, and the first lines that weren't understood; how many weren't.
extern "C" int IBLIS_ItemFilterStatus(char* szOut, int nOut)
{
    const ItemFilterState& tState = ItemFilters();
    const size_t nErrors = tState.tFilter.aErrors.size();
    std::string s = tState.sSelected.empty() ? "" : std::to_string(tState.tFilter.nRules) + " rules";
    if (nErrors)
        s += ", " + std::to_string(nErrors) + (nErrors == 1 ? " line" : " lines") + " left out";
    for (size_t i = 0; i < nErrors && i < 3; ++i)
        s += "\n" + tState.tFilter.aErrors[i];
    ChronicleCopy(s, szOut, nOut);
    return (int)nErrors;
}

// The difficulty a character starts in without being asked ("lastDifficulty"; engine/patches/0673): the one its save was
// last played in, 0 to 2. -1 asks, as 1.14d does: without such a mod, on touch, which has no Shift to ask with, or when
// the save doesn't tell.
extern "C" int IBLIS_TouchEnabled();   // TouchControls.cpp
extern "C" int IBLIS_LastDifficulty(const char* szCharacter)
{
    bool bHas = false;
    for (const auto& pMod : State().aMods)
        bHas = bHas || pMod->bLastDifficulty;
    if (!bHas || IBLIS_TouchEnabled())
        return -1;
    char szDir[1024] = {};
    FOG_GetSavePath(szDir, sizeof(szDir));
    const std::string sSave = ReadDiskFile(std::string(szDir) + szCharacter + ".d2s");
    for (int i = 0; i < 3 && sSave.size() > 0xAA; ++i)
        if (sSave[0xA8 + i] & 0x80)   // D2SaveHeaderStrc.nTown: the act, marked in the difficulty of the save
            return i;
    return -1;
}

// How many kinds have been killed.
extern "C" int IBLIS_BestiaryFound()
{
    return (int)Bestiary().aKills.size();
}

// ---- A mod's "statistics" (engine/patches/0661) ----
// Kept in Statistics.json beside the saves: {"<character>": {"played": [milliseconds, ...], "games": [...], "deaths": [...],
// "monsters": {"<monstats.txt row>": [kills, as a champion, as a unique, runs, the fastest, all of them together, ...], ...},
// "superuniques": {...}}, ...}, each list by difficulty. A run is a game the monster died in, its time the time played in
// that game until its first kill. Written at most every 30 seconds, and on leaving a game.
extern "C" int IBLIS_ModStatistics()
{
    for (const auto& pMod : State().aMods)
        if (pMod->bStatistics)
            return 1;
    return 0;
}

namespace
{
struct KillStats
{
    int aKills[3] = {};
    int nRuns = 0;
    double fBest = 0, fTotal = 0;   // milliseconds
};

struct CharacterStats
{
    double afPlayed[3] = {}, afGames[3] = {}, afDeaths[3] = {};
    std::map<int, std::array<KillStats, 3>> aKills;   // by row, as the bestiary's
};

struct StatisticsState
{
    bool bLoaded = false, bChanged = false;
    DWORD nSaved = 0;
    double fGame = 0;         // played in this game
    std::set<int> aRun;       // what has died in it
    std::map<std::string, CharacterStats> aCharacters;
};

std::string StatisticsFile()
{
    const std::string sFile = ChronicleFile();
    return sFile.substr(0, sFile.size() - strlen("Chronicle.json")) + "Statistics.json";
}

double JsonCount(const Json& tList, size_t i)
{
    return i < tList.aItems.size() && tList.aItems[i].eType == Json::Number ? std::max(0.0, tList.aItems[i].fValue) : 0;
}

StatisticsState& Statistics()
{
    static StatisticsState tState;
    if (tState.bLoaded)
        return tState;
    tState.bLoaded = true;
    tState.nSaved = GetTickCount();
    const std::string sFile = StatisticsFile();
    if (!IsFile(sFile))
        return tState;
    const std::string sText = ReadDiskFile(sFile);
    Json tFile;
    JsonReader tReader(sText);
    if (!tReader.Read(tFile) || tFile.eType != Json::Object)
    {
        IBLIS_ModKeepDamaged(sFile.c_str());   // the next save writes over it
        return tState;
    }
    for (const auto& tCharacter : tFile.aMembers)
    {
        CharacterStats& tStats = tState.aCharacters[tCharacter.first];
        const std::pair<const char*, double*> aLists[] = { { "played", tStats.afPlayed }, { "games", tStats.afGames }, { "deaths", tStats.afDeaths } };
        for (const auto& tList : aLists)
            if (const Json* pList = tCharacter.second.Get(tList.first))
                for (size_t i = 0; i < 3; ++i)
                    tList.second[i] = JsonCount(*pList, i);
        for (int bSuper = 0; bSuper < 2; ++bSuper)
        {
            const Json* pRows = tCharacter.second.Get(bSuper ? "superuniques" : "monsters");
            for (size_t n = 0; pRows && n < pRows->aMembers.size(); ++n)
            {
                const int nRow = atoi(pRows->aMembers[n].first.c_str());
                const Json& tList = pRows->aMembers[n].second;
                if (nRow < 0 || nRow >= kBestiarySuper)
                    continue;
                for (size_t i = 0; i < 3; ++i)
                {
                    KillStats& t = tStats.aKills[bSuper ? nRow + kBestiarySuper : nRow][i];
                    for (size_t k = 0; k < 3; ++k)
                        t.aKills[k] = (int)JsonCount(tList, i * 6 + k);
                    t.nRuns = (int)JsonCount(tList, i * 6 + 3);
                    t.fBest = JsonCount(tList, i * 6 + 4);
                    t.fTotal = JsonCount(tList, i * 6 + 5);
                }
            }
        }
    }
    return tState;
}

void StatisticsSave()
{
    StatisticsState& tState = Statistics();
    if (!tState.bChanged)
        return;
    tState.nSaved = GetTickCount();
    std::string sOut = "{";
    const auto Number = [&sOut](double f, const char* szAfter) { sOut += std::to_string((long long)f) + szAfter; };
    for (const auto& tCharacter : tState.aCharacters)
    {
        const CharacterStats& t = tCharacter.second;
        sOut += (sOut.size() > 1 ? ",\n\"" : "\n\"") + tCharacter.first + "\": {";
        const std::pair<const char*, const double*> aLists[] = { { "played", t.afPlayed }, { "games", t.afGames }, { "deaths", t.afDeaths } };
        for (const auto& tList : aLists)
        {
            sOut += std::string("\"") + tList.first + "\": [";
            for (int i = 0; i < 3; ++i)
                Number(tList.second[i], i < 2 ? ", " : "], ");
        }
        for (int bSuper = 0; bSuper < 2; ++bSuper)
        {
            sOut += bSuper ? "}, \"superuniques\": {" : "\"monsters\": {";
            const char* szComma = "";
            for (const auto& tRow : t.aKills)
            {
                if ((tRow.first >= kBestiarySuper) != (bSuper != 0))
                    continue;
                sOut += szComma + ("\"" + std::to_string(tRow.first & (kBestiarySuper - 1))) + "\": [";
                for (int i = 0; i < 3; ++i)
                {
                    const KillStats& k = tRow.second[i];
                    for (const double f : { (double)k.aKills[0], (double)k.aKills[1], (double)k.aKills[2], (double)k.nRuns, k.fBest })
                        Number(f, ", ");
                    Number(k.fTotal, i < 2 ? ", " : "]");
                }
                szComma = ", ";
            }
        }
        sOut += "}}";
    }
    if (WriteDiskFile(StatisticsFile(), sOut + "\n}\n"))
        tState.bChanged = false;
}
}   // namespace

// The game is left: the next frame played starts another.
extern "C" void IBLIS_StatisticsLeave()
{
    if (!IBLIS_ModStatistics())
        return;
    StatisticsSave();
    Statistics().fGame = 0;
    Statistics().aRun.clear();
}

extern "C" void IBLIS_StatisticsPlayed(const char* szCharacter, int nDifficulty, unsigned int nMilliseconds, int bDied)
{
    if (!nMilliseconds || nDifficulty < 0 || nDifficulty > 2)
        return;
    StatisticsState& tState = Statistics();
    CharacterStats& t = tState.aCharacters[szCharacter];
    t.afGames[nDifficulty] += tState.fGame == 0;
    t.afDeaths[nDifficulty] += bDied != 0;
    t.afPlayed[nDifficulty] += nMilliseconds;
    tState.fGame += nMilliseconds;
    tState.bChanged = true;
    if (GetTickCount() - tState.nSaved >= 30000)
        StatisticsSave();
}

extern "C" void IBLIS_StatisticsKill(const char* szCharacter, int nDifficulty, int nRow, int nRank)
{
    if (nRow < 0 || nRank < 0 || nRank > 2 || nDifficulty < 0 || nDifficulty > 2)
        return;
    StatisticsState& tState = Statistics();
    KillStats& t = tState.aCharacters[szCharacter].aKills[nRow][nDifficulty];
    ++t.aKills[nRank];
    tState.bChanged = true;
    if (!tState.aRun.insert(nRow).second)
        return;
    t.fBest = t.nRuns++ ? std::min(t.fBest, tState.fGame) : tState.fGame;
    t.fTotal += tState.fGame;
}

// A character's (0: all of them together) numbers in a difficulty (-1: all three): the seconds played, the games and the
// deaths, and the seconds of the game being played.
extern "C" void IBLIS_StatisticsTotals(const char* szCharacter, int nDifficulty, int* pTotals)
{
    double af[3] = {};
    for (const auto& tCharacter : Statistics().aCharacters)
        for (int i = 0; i < 3; ++i)
            if ((!szCharacter || tCharacter.first == szCharacter) && (nDifficulty < 0 || nDifficulty == i))
            {
                af[0] += tCharacter.second.afPlayed[i] / 1000;
                af[1] += tCharacter.second.afGames[i];
                af[2] += tCharacter.second.afDeaths[i];
            }
    for (int i = 0; i < 3; ++i)
        pTotals[i] = (int)af[i];
    pTotals[3] = (int)(Statistics().fGame / 1000);
}

// The same for each kind killed, the most killed first: its row, kills, those as a champion and as a unique, runs, and the
// fastest and average run in seconds. How many were written.
extern "C" int IBLIS_StatisticsRows(const char* szCharacter, int nDifficulty, int (*paRows)[7], int nMax)
{
    std::map<int, KillStats> aSum;
    for (const auto& tCharacter : Statistics().aCharacters)
        for (const auto& tRow : tCharacter.second.aKills)
            for (int i = 0; i < 3; ++i)
            {
                const KillStats& t = tRow.second[i];
                if ((szCharacter && tCharacter.first != szCharacter) || (nDifficulty >= 0 && nDifficulty != i) || !t.nRuns)
                    continue;
                KillStats& tSum = aSum[tRow.first];
                for (int k = 0; k < 3; ++k)
                    tSum.aKills[k] += t.aKills[k];
                tSum.fBest = tSum.nRuns ? std::min(tSum.fBest, t.fBest) : t.fBest;
                tSum.nRuns += t.nRuns;
                tSum.fTotal += t.fTotal;
            }
    std::vector<std::array<int, 7>> aRows;
    for (const auto& tRow : aSum)
    {
        const KillStats& t = tRow.second;
        aRows.push_back({ tRow.first, t.aKills[0] + t.aKills[1] + t.aKills[2], t.aKills[1], t.aKills[2], t.nRuns,
                          (int)(t.fBest / 1000), (int)(t.fTotal / t.nRuns / 1000) });
    }
    std::stable_sort(aRows.begin(), aRows.end(), [](const std::array<int, 7>& a, const std::array<int, 7>& b) { return a[1] > b[1]; });
    const int nRows = std::min((int)aRows.size(), nMax);
    for (int i = 0; i < nRows; ++i)
        std::copy(aRows[i].begin(), aRows[i].end(), paRows[i]);
    return nRows;
}

// ---- D2R's Chronicle screen's lists (engine/patches/0216) ----
namespace
{
void ChronicleCopy(const std::string& sText, char* szOut, int nOut)
{
    if (!szOut || nOut <= 0)
        return;
    const size_t nCopy = std::min(sText.size(), (size_t)nOut - 1);
    memcpy(szOut, sText.data(), nCopy);
    szOut[nCopy] = 0;
}
}   // namespace

// The level a superunique's or a boss's row names in "IblisArea" (engine/patches/0661), 0 without one.
extern "C" int IBLIS_ModBossArea(int bSuperUnique, int nRow)
{
    static const int anColumn[2] = { IBLIS_ModTextColumnId("monstats", "iblisarea"), IBLIS_ModTextColumnId("superuniques", "iblisarea") };
    const std::string sLevel = IBLIS_ModColumnText(anColumn[bSuperUnique != 0], nRow);
    if (sLevel.empty())
        return 0;
    const int nLevel = LevelIdByName(sLevel);
    if (nLevel <= 0)
        Fail(std::string(bSuperUnique ? "superuniques.txt" : "monstats.txt") + ": the IblisArea \"" + sLevel + "\" is no level's Name in levels.txt.");
    return nLevel;
}

// The map (its place in "maps") that opens nLevel, -1 for none.
extern "C" int IBLIS_ModMapOfLevel(int nLevel)
{
    if (const Mod* pMod = nLevel > 0 ? MapsMod() : 0)
        for (size_t i = 0; i < pMod->aMaps.size(); ++i)
            for (const std::string& sLevel : pMod->aMaps[i].aLevels)
                if (LevelIdByName(sLevel) == nLevel)
                    return (int)i;
    return -1;
}

// The item types of the stash's compendium, a mod's "stashCompendium" (engine/patches/0661): how many, 0 without one; and a
// type's name (nCode -1) or its itemtypes.txt codes, 0 past the last.
extern "C" int IBLIS_ModCompendiumTypes()
{
    const Mod* pMod = CompendiumMod();
    return pMod ? (int)pMod->aCompendiumTypes.size() : 0;
}

extern "C" int IBLIS_ModCompendiumType(int nType, int nCode, char* szOut, int nOut)
{
    if (nType < 0 || nType >= IBLIS_ModCompendiumTypes())
        return 0;
    const auto& tType = CompendiumMod()->aCompendiumTypes[nType];
    if (nCode >= (int)tType.second.size())
        return 0;
    ChronicleCopy(nCode < 0 ? tType.first : tType.second[nCode], szOut, nOut);
    return 1;
}

// The loot filter category an item goes in (as the loot filter places it: its own, else its type's), -1 for none, and
// its parent's row; the Uniques list is grouped by them.
extern "C" int IBLIS_ChronicleItemCategory(unsigned int dwCode, unsigned int dwTypeCode, int* pParent)
{
    const LootData* pData = LootFilterData();
    if (pParent)
        *pParent = -1;
    if (!pData)
        return -1;
    int nCategory = -1;
    const auto itItem = pData->aItems.find(LootCode(dwCode));
    const auto itType = pData->aTypes.find(LootCode(dwTypeCode));
    if (itItem != pData->aItems.end())
        nCategory = itItem->second;
    else if (itType != pData->aTypes.end())
        nCategory = itType->second;
    if (nCategory <= 0 || nCategory >= (int)pData->aCategories.size())
        return -1;
    if (pParent)
        *pParent = pData->aCategories[nCategory].nParent > 0 ? pData->aCategories[nCategory].nParent : -1;
    return nCategory;
}

// A loot filter category's name (UTF-8) by its row: the Chronicle's categoryNames, else its code.
extern "C" int IBLIS_ChronicleCategoryName(int nCategory, char* szOut, int nOut)
{
    const LootData* pData = LootFilterData();
    const Mod* pMod = ChronicleMod();
    if (!pData || nCategory < 0 || nCategory >= (int)pData->aCategories.size())
        return 0;
    const std::string& sCode = pData->aCategories[nCategory].sName;
    std::string sName = sCode;
    if (pMod)
    {
        const auto it = pMod->aChronicleCategoryNames.find(sCode);
        if (it != pMod->aChronicleCategoryNames.end())
            sName = it->second;
    }
    ChronicleCopy(sName, szOut, nOut);
    return 1;
}

// The Runewords list's categories: how many, each one's name (UTF-8), and whether a runeword (runes.txt's Name) is in one.
extern "C" int IBLIS_ChronicleRunewordCategoryCount()
{
    const Mod* pMod = ChronicleMod();
    return pMod ? (int)pMod->aChronicleRunewordCategories.size() : 0;
}

extern "C" int IBLIS_ChronicleRunewordCategoryName(int nCategory, char* szOut, int nOut)
{
    const Mod* pMod = ChronicleMod();
    if (!pMod || nCategory < 0 || nCategory >= (int)pMod->aChronicleRunewordCategories.size())
        return 0;
    ChronicleCopy(pMod->aChronicleRunewordCategories[nCategory].second, szOut, nOut);
    return 1;
}

extern "C" int IBLIS_ChronicleRunewordIn(const char* szRuneword, int nCategory)
{
    const Mod* pMod = ChronicleMod();
    if (!pMod || !szRuneword)
        return 0;
    const auto it = pMod->aChronicleRunewords.find(szRuneword);
    if (it == pMod->aChronicleRunewords.end())
        return 0;
    return std::find(it->second.begin(), it->second.end(), nCategory) != it->second.end();
}

// An entry's record: 1 when found, with when (seconds since 1970) and a line saying when, by whom and from what (UTF-8;
// D2R's ChronicleEntryFoundTimestampFormat).
extern "C" int IBLIS_ChronicleEntry(int nType, const char* szKey, long long* pTime, char* szOut, int nOut)
{
    if (!ChronicleMod() || !szKey)
        return 0;
    for (const ChronicleEntry& tEntry : ChronicleLoaded().aEntries)
    {
        if (tEntry.nType != nType || tEntry.sKey != szKey)
            continue;
        if (pTime)
            *pTime = tEntry.nTime;
        std::string sLine;
        if (tEntry.nTime > 0)
        {
            const time_t nTime = (time_t)tEntry.nTime;
            if (const tm* pTm = localtime(&nTime))
            {
                char szWhen[32];
                strftime(szWhen, sizeof(szWhen), "%m/%d/%Y, %H:%M", pTm);
                sLine = szWhen;
            }
        }
        if (!tEntry.sFoundBy.empty())
            sLine += (sLine.empty() ? "" : ", ") + std::string("by ") + tEntry.sFoundBy;
        if (!tEntry.sDroppedBy.empty())
            sLine += (sLine.empty() ? "" : ", ") + std::string("dropped by ") + tEntry.sDroppedBy;
        ChronicleCopy(sLine, szOut, nOut);
        return 1;
    }
    return 0;
}

// The parts of an entry the Chronicle screen shows (0244), each UTF-8: when it was first found (D2R's format,
// "%m/%d/%Y, %H:%M"), by whom and what dropped it; empty where the record has none. 1 when the Chronicle has it.
extern "C" int IBLIS_ChronicleEntryParts(int nType, const char* szKey, char* szWhen, char* szBy, char* szFrom, int nOut)
{
    if (!ChronicleMod() || !szKey || nOut <= 0)
        return 0;
    for (const ChronicleEntry& tEntry : ChronicleLoaded().aEntries)
    {
        if (tEntry.nType != nType || tEntry.sKey != szKey)
            continue;
        std::string sWhen;
        if (tEntry.nTime > 0)
        {
            const time_t nTime = (time_t)tEntry.nTime;
            if (const tm* pTm = localtime(&nTime))
            {
                char szText[32];
                strftime(szText, sizeof(szText), "%m/%d/%Y, %H:%M", pTm);
                sWhen = szText;
            }
        }
        if (szWhen) ChronicleCopy(sWhen, szWhen, nOut);
        if (szBy) ChronicleCopy(tEntry.sFoundBy, szBy, nOut);
        if (szFrom) ChronicleCopy(tEntry.sDroppedBy, szFrom, nOut);
        return 1;
    }
    return 0;
}

// A part of a DC6 file's frame (nX, nY, nWidth x nHeight from its top left; 0 wide for the whole frame) made to fit
// nMax x nMax (0 for no limit), as a one-frame DC6 (0244: the Chronicle screen's item pictures, which D2R shows shrunk
// to its rows, and its stone, a piece of the quest log's). Each pixel is the source pixel nearest its centre; none is
// made larger. nMirror: 1 flips it left to right, 2 top to bottom (0247: mirrored tiles of the stone meet without seams). Writes the file to pOut and gives its size, or 0 when the input isn't a DC6 or pOut is too small.
extern "C" int IBLIS_Dc6Part(const unsigned char* pIn, int nIn, int nFrameIndex, int nX, int nY, int nWidth, int nHeight, int nMax,
                             unsigned char* pOut, int nOutMax, int nMirror)
{
    auto Le32 = [&](long long nAt) -> unsigned int {
        return nAt >= 0 && nAt + 4 <= nIn ? (unsigned int)pIn[nAt] | (unsigned int)pIn[nAt + 1] << 8 | (unsigned int)pIn[nAt + 2] << 16 | (unsigned int)pIn[nAt + 3] << 24 : 0;
    };
    if (!pIn || nIn < 28 || Le32(0) != 6 || nFrameIndex < 0 || (unsigned int)nFrameIndex >= Le32(16) * Le32(20))
        return 0;
    const unsigned int nFrame = Le32(24 + 4LL * nFrameIndex);
    if (nIn < 32 || nFrame > (unsigned int)nIn - 32)
        return 0;
    const int nFullWidth = (int)Le32(nFrame + 4), nFullHeight = (int)Le32(nFrame + 8);
    const unsigned int nLength = Le32(nFrame + 28);
    if (nFullWidth <= 0 || nFullHeight <= 0 || nFullWidth > 1024 || nFullHeight > 1024 || nLength > (unsigned int)nIn - nFrame - 32)
        return 0;
    std::vector<int> aPixels(static_cast<size_t>(nFullWidth) * nFullHeight, -1);   // -1 see-through
    {
        const unsigned char* p = pIn + nFrame + 32;
        const unsigned char* pEnd = p + nLength;
        int x = 0, y = nFullHeight - 1;
        while (p < pEnd && y >= 0)
        {
            const unsigned char c = *p++;
            if (c == 0x80) { x = 0; --y; }
            else if (c & 0x80) x += c & 0x7F;
            else
                for (int i = 0; i < c && p < pEnd; ++i, ++x, ++p)
                    if (x < nFullWidth) aPixels[static_cast<size_t>(y) * nFullWidth + x] = *p;
        }
    }
    if (nWidth <= 0 || nHeight <= 0)
        nX = nY = 0, nWidth = nFullWidth, nHeight = nFullHeight;
    nX = std::max(0, std::min(nX, nFullWidth - 1));
    nY = std::max(0, std::min(nY, nFullHeight - 1));
    nWidth = std::min(nWidth, nFullWidth - nX);
    nHeight = std::min(nHeight, nFullHeight - nY);
    int nNewWidth = nWidth, nNewHeight = nHeight;
    if (nMax > 0 && (nWidth > nMax || nHeight > nMax))
    {
        if (nWidth >= nHeight) { nNewWidth = nMax; nNewHeight = std::max(1, nHeight * nMax / nWidth); }
        else { nNewHeight = nMax; nNewWidth = std::max(1, nWidth * nMax / nHeight); }
    }
    std::string sData;
    for (int y = nNewHeight - 1; y >= 0; --y)
    {
        const int my = (nMirror & 2) ? nNewHeight - 1 - y : y;
        const int sy = nY + (2 * my + 1) * nHeight / (2 * nNewHeight);
        auto At = [&](int nx) {
            const int mx = (nMirror & 1) ? nNewWidth - 1 - nx : nx;
            return aPixels[static_cast<size_t>(sy) * nFullWidth + nX + (2 * mx + 1) * nWidth / (2 * nNewWidth)];
        };
        int x = 0;
        while (x < nNewWidth)
        {
            int nRun = 0;
            while (x + nRun < nNewWidth && nRun < 127 && At(x + nRun) < 0)
                ++nRun;
            if (nRun)
            {
                x += nRun;
                if (x >= nNewWidth)
                    break;
                sData += static_cast<char>(0x80 | nRun);
                continue;
            }
            while (x + nRun < nNewWidth && nRun < 127 && At(x + nRun) >= 0)
                ++nRun;
            sData += static_cast<char>(nRun);
            for (int i = 0; i < nRun; ++i)
                sData += static_cast<char>(At(x + i));
            x += nRun;
        }
        sData += static_cast<char>(0x80);
    }
    std::string sFile;
    for (unsigned int n : { 6u, 1u, 0u, 0xEEEEEEEEu, 1u, 1u, 28u, 0u, (unsigned int)nNewWidth, (unsigned int)nNewHeight, 0u, 0u, 0u, 0u,
                            (unsigned int)sData.size() })
        PutLe32(sFile, n);
    sFile += sData;
    sFile += "\xEE\xEE\xEE";
    if ((int)sFile.size() > nOutMax || !pOut)
        return 0;
    memcpy(pOut, sFile.data(), sFile.size());
    return (int)sFile.size();
}

// ---- D2R's loot filter screen's edits (engine/patches/0217) ----
// The screen (D2Client Unknown_004A6460.cpp) edits the profiles of LootFilter.json (0214): each edit rebuilds the
// profile's code from its rules, in D2R's names, and saves the file. A rule as the screen sees it:
struct IblisLootRuleView
{
    int bEnabled, bHide, bEthSock, bGold, nGold;
    unsigned int nRarity;                 // bit q: quality q (1 low ... 7 unique)
    unsigned int nTiers;                  // bit t: 0 normal, 1 exceptional, 2 elite
    unsigned long long nCategories;       // bit c: equipmentCategory has category c
    unsigned long long nMiscCategories;   // bit c: itemCategory has category c
    int nCodes, nMiscCodes;               // equipmentItemCode's and itemCode's counts (kept, not edited here)
};

namespace
{
const char* const gaszLootRarity[] = { "lowQuality", "normal", "hiQuality", "magic", "set", "rare", "unique" };
const char* const gaszLootTier[] = { "normal", "exceptional", "elite" };

Json LootJsonString(const std::string& s)
{
    Json t;
    t.eType = Json::String;
    t.sValue = s;
    return t;
}

// The profile's code from its rules, in D2R's names (LootFilterParser.cpp's keys).
void LootProfileRewrite(LootProfile& tProfile, const LootData& tData)
{
    Json tCode;
    tCode.eType = Json::Object;
    tCode.aMembers.emplace_back("name", LootJsonString(tProfile.sName));
    Json tRules;
    tRules.eType = Json::Array;
    for (const LootRule& tRule : tProfile.aRules)
    {
        Json tR;
        tR.eType = Json::Object;
        Json t;
        tR.aMembers.emplace_back("name", LootJsonString(tRule.sName));
        t.eType = Json::Bool; t.bValue = tRule.bEnabled; tR.aMembers.emplace_back("enabled", t);
        tR.aMembers.emplace_back("ruleType", LootJsonString(tRule.bHide ? "hide" : "show"));
        t.bValue = tRule.bEthSock; tR.aMembers.emplace_back("filterEtherealSocketed", t);
        auto List = [&](const char* szKey, const std::vector<std::string>& aValues)
        {
            if (aValues.empty())
                return;
            Json tList;
            tList.eType = Json::Array;
            for (const std::string& s : aValues)
                tList.aItems.push_back(LootJsonString(s));
            tR.aMembers.emplace_back(szKey, tList);
        };
        std::vector<std::string> aValues;
        for (int q : tRule.aRarity) aValues.push_back(gaszLootRarity[q - 1]);
        List("equipmentRarity", aValues);
        aValues.clear();
        for (int q : tRule.aTiers) aValues.push_back(gaszLootTier[q]);
        List("equipmentQuality", aValues);
        aValues.clear();
        for (int c : tRule.aCategories) aValues.push_back(tData.aCategories[c].sName);
        List("equipmentCategory", aValues);
        List("equipmentItemCode", std::vector<std::string>(tRule.aCodes.begin(), tRule.aCodes.end()));
        aValues.clear();
        for (int c : tRule.aMiscCategories) aValues.push_back(tData.aCategories[c].sName);
        List("itemCategory", aValues);
        List("itemCode", std::vector<std::string>(tRule.aMiscCodes.begin(), tRule.aMiscCodes.end()));
        if (tRule.bGold)
        {
            Json tGold;
            tGold.eType = Json::Number;
            tGold.fValue = tRule.nGold;
            tR.aMembers.emplace_back("goldFilterValue", tGold);
        }
        if (tRule.nColor >= 0)
        {
            Json tColor;
            tColor.eType = Json::Number;
            tColor.fValue = tRule.nColor;
            tR.aMembers.emplace_back("iblisColor", tColor);
        }
        if (!tRule.sSound.empty())
            tR.aMembers.emplace_back("iblisSound", LootJsonString(tRule.sSound));
        if (!tRule.sLabel.empty())
            tR.aMembers.emplace_back("iblisName", LootJsonString(tRule.sLabel));
        tRules.aItems.push_back(tR);
    }
    tCode.aMembers.emplace_back("rules", tRules);
    tProfile.tCode = tCode;
}

LootProfile* LootEdProfile(int nProfile)
{
    LootFilterState& tState = LootFilter();
    if (!tState.bLoaded)
        LootFilterLoad();
    return nProfile >= 0 && nProfile < (int)tState.aProfiles.size() ? &tState.aProfiles[nProfile] : nullptr;
}

LootRule* LootEdRule(int nProfile, int nRule)
{
    LootProfile* pProfile = LootEdProfile(nProfile);
    return pProfile && nRule >= 0 && nRule < (int)pProfile->aRules.size() ? &pProfile->aRules[nRule] : nullptr;
}

void LootEdSave(int nProfile)
{
    const LootData* pData = LootFilterData();
    if (LootProfile* pProfile = LootEdProfile(nProfile))
        if (pData)
            LootProfileRewrite(*pProfile, *pData);
    LootFilterSave();
}

std::string LootEdFreeName(const char* szStem, const std::vector<std::string>& aTaken)
{
    for (int n = 1;; ++n)
    {
        const std::string sName = std::string(szStem) + " " + std::to_string(n);
        if (std::find(aTaken.begin(), aTaken.end(), sName) == aTaken.end())
            return sName;
    }
}
}   // namespace

// Whether the screen can be used: a mod of the game has the loot filter.
extern "C" int IBLIS_LootEdOn()
{
    return LootFilterData() != nullptr;
}

extern "C" int IBLIS_LootEdProfileCount()
{
    LootEdProfile(0);
    return (int)LootFilter().aProfiles.size();
}

extern "C" int IBLIS_LootEdProfileName(int nProfile, char* szOut, int nOut)
{
    const LootProfile* pProfile = LootEdProfile(nProfile);
    if (!pProfile)
        return 0;
    ChronicleCopy(pProfile->sName, szOut, nOut);
    return 1;
}

// The selected profile's index, -1 for none; selecting -1 turns the filter off.
extern "C" int IBLIS_LootEdSelected()
{
    LootEdProfile(0);
    const LootFilterState& tState = LootFilter();
    for (size_t i = 0; i < tState.aProfiles.size(); ++i)
        if (tState.aProfiles[i].sName == tState.sSelected)
            return (int)i;
    return -1;
}

extern "C" void IBLIS_LootEdSelect(int nProfile)
{
    const LootProfile* pProfile = LootEdProfile(nProfile);
    LootFilter().sSelected = pProfile ? pProfile->sName : std::string();
    LootFilterSave();
}

// A new empty profile, "Profile N", selected; its index.
extern "C" int IBLIS_LootEdNewProfile()
{
    LootFilterState& tState = LootFilter();
    if (!tState.bLoaded)
        LootFilterLoad();
    std::vector<std::string> aTaken;
    for (const LootProfile& t : tState.aProfiles)
        aTaken.push_back(t.sName);
    LootProfile tProfile;
    tProfile.sName = LootEdFreeName("Profile", aTaken);
    tState.aProfiles.push_back(tProfile);
    tState.sSelected = tProfile.sName;
    LootEdSave((int)tState.aProfiles.size() - 1);
    return (int)tState.aProfiles.size() - 1;
}

// The screen's Presets button and /lootfilter presets (0248): adds the mod's presets the player hasn't, and saves.
extern "C" int IBLIS_LootEdAddPresets()
{
    LootFilterState& tState = LootFilter();
    if (!tState.bLoaded)
        LootFilterLoad();
    const LootData* pData = LootFilterData();
    const int nAdded = pData ? LootFilterAddPresets(tState, *pData) : 0;
    if (nAdded)
        LootFilterSave();
    return nAdded;
}

// How many presets the mod has.
extern "C" int IBLIS_LootEdPresetCount()
{
    const LootData* pData = LootFilterData();
    return pData ? (int)pData->aPresets.size() : 0;
}

extern "C" void IBLIS_LootEdDeleteProfile(int nProfile)
{
    LootFilterState& tState = LootFilter();
    if (!LootEdProfile(nProfile))
        return;
    if (tState.aProfiles[nProfile].sName == tState.sSelected)
        tState.sSelected.clear();
    tState.aProfiles.erase(tState.aProfiles.begin() + nProfile);
    LootFilterSave();
}

// Renames the selected profile (/lootfilter rename); 0 when the name is empty or taken.
extern "C" int IBLIS_LootEdRenameSelected(const char* szName)
{
    LootFilterState& tState = LootFilter();
    const int nProfile = IBLIS_LootEdSelected();
    std::string sName(szName ? szName : "");
    while (!sName.empty() && sName.front() == ' ') sName.erase(0, 1);
    while (!sName.empty() && sName.back() == ' ') sName.pop_back();
    if (nProfile < 0 || sName.empty())
        return 0;
    for (const LootProfile& t : tState.aProfiles)
        if (t.sName == sName)
            return 0;
    tState.aProfiles[nProfile].sName = sName;
    tState.sSelected = sName;
    LootEdSave(nProfile);
    return 1;
}

extern "C" int IBLIS_LootEdRuleCount(int nProfile)
{
    const LootProfile* pProfile = LootEdProfile(nProfile);
    return pProfile ? (int)pProfile->aRules.size() : 0;
}

extern "C" int IBLIS_LootEdRuleName(int nProfile, int nRule, char* szOut, int nOut)
{
    const LootRule* pRule = LootEdRule(nProfile, nRule);
    if (!pRule)
        return 0;
    ChronicleCopy(pRule->sName, szOut, nOut);
    return 1;
}

extern "C" int IBLIS_LootEdRuleGet(int nProfile, int nRule, IblisLootRuleView* pView)
{
    const LootRule* pRule = LootEdRule(nProfile, nRule);
    if (!pRule || !pView)
        return 0;
    *pView = IblisLootRuleView();
    pView->bEnabled = pRule->bEnabled;
    pView->bHide = pRule->bHide;
    pView->bEthSock = pRule->bEthSock;
    pView->bGold = pRule->bGold;
    pView->nGold = pRule->nGold;
    for (int q : pRule->aRarity) pView->nRarity |= 1u << q;
    for (int t : pRule->aTiers) pView->nTiers |= 1u << t;
    for (int c : pRule->aCategories) if (c < 64) pView->nCategories |= 1ull << c;
    for (int c : pRule->aMiscCategories) if (c < 64) pView->nMiscCategories |= 1ull << c;
    pView->nCodes = (int)pRule->aCodes.size();
    pView->nMiscCodes = (int)pRule->aMiscCodes.size();
    return 1;
}

extern "C" void IBLIS_LootEdRuleSet(int nProfile, int nRule, const IblisLootRuleView* pView)
{
    LootRule* pRule = LootEdRule(nProfile, nRule);
    const LootData* pData = LootFilterData();
    if (!pRule || !pView || !pData)
        return;
    pRule->bEnabled = pView->bEnabled != 0;
    pRule->bHide = pView->bHide != 0;
    pRule->bEthSock = pView->bEthSock != 0;
    pRule->bGold = pView->bGold != 0;
    pRule->nGold = pView->nGold;
    pRule->aRarity.clear();
    for (int q = 1; q <= 7; ++q) if (pView->nRarity & (1u << q)) pRule->aRarity.insert(q);
    pRule->aTiers.clear();
    for (int t = 0; t < 3; ++t) if (pView->nTiers & (1u << t)) pRule->aTiers.insert(t);
    pRule->aCategories.clear();
    pRule->aMiscCategories.clear();
    for (int c = 0; c < (int)pData->aCategories.size() && c < 64; ++c)
    {
        if (pView->nCategories & (1ull << c)) pRule->aCategories.insert(c);
        if (pView->nMiscCategories & (1ull << c)) pRule->aMiscCategories.insert(c);
    }
    LootEdSave(nProfile);
}

// A base item as the screen lists it: items.txt's code and its first item type's code.
struct IblisLootBase
{
    unsigned int dwCode, dwTypeCode;
};

namespace
{
// The rule's two sets the category's items are in: D2R's equipmentCategory and equipmentItemCode, or itemCategory and itemCode.
struct LootSets
{
    std::set<int>& aCategories;
    std::set<std::string>& aCodes;
};

LootSets LootRuleSets(LootRule& tRule, const LootData& tData, int nCategory)
{
    if (tData.aCategories[nCategory].bEquipment)
        return { tRule.aCategories, tRule.aCodes };
    return { tRule.aMiscCategories, tRule.aMiscCodes };
}

// 0 not in the rule, 1 named by its code, 2 with its category
int LootItemOn(LootRule& tRule, const LootData& tData, const IblisLootBase& tBase)
{
    int nParent;
    const int nCategory = LootItemCategory(tData, tBase.dwCode, tBase.dwTypeCode, &nParent);
    if (!nCategory)
        return 0;
    const LootSets t = LootRuleSets(tRule, tData, nCategory);
    return t.aCategories.count(nCategory) || (nParent && t.aCategories.count(nParent)) ? 2 : (int)t.aCodes.count(LootCode(tBase.dwCode));
}

// Writes a whole parent category (Weapons) as its subcategories, so that one of them can be changed.
void LootSplitParent(LootSets t, const LootData& tData, int nParent, const IblisLootBase* aAll, int nAll)
{
    if (!nParent || !t.aCategories.erase(nParent))
        return;
    for (int c = 1; c < (int)tData.aCategories.size(); ++c)
        if (tData.aCategories[c].nParent == nParent)
            t.aCategories.insert(c);
    for (int i = 0; i < nAll; ++i)
    {
        int nUp;
        if (LootItemCategory(tData, aAll[i].dwCode, aAll[i].dwTypeCode, &nUp) == nParent)
            t.aCodes.insert(LootCode(aAll[i].dwCode));
    }
}
}   // namespace

// An item's category, 0 for none.
extern "C" int IBLIS_LootEdItemCategory(const IblisLootBase* pBase)
{
    const LootData* pData = LootFilterData();
    int nParent;
    return pData ? LootItemCategory(*pData, pBase->dwCode, pBase->dwTypeCode, &nParent) : 0;
}

extern "C" int IBLIS_LootEdItemOn(int nProfile, int nRule, const IblisLootBase* pBase)
{
    LootRule* pRule = LootEdRule(nProfile, nRule);
    const LootData* pData = LootFilterData();
    return pRule && pData ? LootItemOn(*pRule, *pData, *pBase) : 0;
}

// Ticks or unticks one base item. One that is on with its category leaves the category's others on, each by its code;
// once all of a category's are on by code, the category itself is.
extern "C" void IBLIS_LootEdToggleItem(int nProfile, int nRule, const IblisLootBase* pBase, const IblisLootBase* aAll, int nAll)
{
    LootRule* pRule = LootEdRule(nProfile, nRule);
    const LootData* pData = LootFilterData();
    int nParent;
    const int nCategory = pRule && pData ? LootItemCategory(*pData, pBase->dwCode, pBase->dwTypeCode, &nParent) : 0;
    if (!nCategory)
        return;
    const LootSets t = LootRuleSets(*pRule, *pData, nCategory);
    std::set<std::string> aCategoryCodes;
    for (int i = 0; i < nAll; ++i)
    {
        int nUp;
        if (LootItemCategory(*pData, aAll[i].dwCode, aAll[i].dwTypeCode, &nUp) == nCategory)
            aCategoryCodes.insert(LootCode(aAll[i].dwCode));
    }
    if (LootItemOn(*pRule, *pData, *pBase))
    {
        LootSplitParent(t, *pData, nParent, aAll, nAll);
        if (t.aCategories.erase(nCategory))
            t.aCodes.insert(aCategoryCodes.begin(), aCategoryCodes.end());
        t.aCodes.erase(LootCode(pBase->dwCode));
    }
    else
    {
        t.aCodes.insert(LootCode(pBase->dwCode));
        if (std::includes(t.aCodes.begin(), t.aCodes.end(), aCategoryCodes.begin(), aCategoryCodes.end()))
        {
            t.aCategories.insert(nCategory);
            for (const std::string& sCode : aCategoryCodes)
                t.aCodes.erase(sCode);
        }
    }
    LootEdSave(nProfile);
}

// Ticks a whole category, its subcategories with it, or unticks it when all of it is on.
extern "C" void IBLIS_LootEdToggleCategory(int nProfile, int nRule, int nCategory, const IblisLootBase* aAll, int nAll)
{
    LootRule* pRule = LootEdRule(nProfile, nRule);
    const LootData* pData = LootFilterData();
    if (!pRule || !pData || nCategory <= 0 || nCategory >= (int)pData->aCategories.size())
        return;
    const LootSets t = LootRuleSets(*pRule, *pData, nCategory);
    bool bAll = true;
    std::set<std::string> aCodes;
    for (int i = 0; i < nAll; ++i)
    {
        int nUp;
        const int c = LootItemCategory(*pData, aAll[i].dwCode, aAll[i].dwTypeCode, &nUp);
        if (c != nCategory && nUp != nCategory)
            continue;
        aCodes.insert(LootCode(aAll[i].dwCode));
        bAll = bAll && LootItemOn(*pRule, *pData, aAll[i]);
    }
    const bool bOn = !(bAll && !aCodes.empty()) && !t.aCategories.count(nCategory);
    LootSplitParent(t, *pData, pData->aCategories[nCategory].nParent, aAll, nAll);
    t.aCategories.erase(nCategory);
    for (int c = 1; c < (int)pData->aCategories.size(); ++c)
        if (pData->aCategories[c].nParent == nCategory)
            t.aCategories.erase(c);
    for (const std::string& sCode : aCodes)
        t.aCodes.erase(sCode);
    if (bOn)
        t.aCategories.insert(nCategory);
    LootEdSave(nProfile);
}

extern "C" void IBLIS_LootEdRenameRule(int nProfile, int nRule, const char* szName)
{
    if (LootRule* pRule = LootEdRule(nProfile, nRule))
    {
        pRule->sName = szName;
        LootEdSave(nProfile);
    }
}

// A copy of the rule after it; its index.
extern "C" int IBLIS_LootEdCopyRule(int nProfile, int nRule)
{
    if (!LootEdRule(nProfile, nRule))
        return nRule;
    LootProfile* pProfile = LootEdProfile(nProfile);
    LootRule tRule = pProfile->aRules[nRule];
    std::vector<std::string> aTaken;
    for (const LootRule& t : pProfile->aRules)
        aTaken.push_back(t.sName);
    tRule.sName = LootEdFreeName((tRule.sName + " copy").c_str(), aTaken);
    pProfile->aRules.insert(pProfile->aRules.begin() + nRule + 1, tRule);
    LootEdSave(nProfile);
    return nRule + 1;
}

// The rule's colour, sound and text; with bSet they are taken from *pStyle and saved.
extern "C" int IBLIS_LootEdRuleStyle(int nProfile, int nRule, IblisLootStyle* pStyle, int bSet)
{
    LootRule* pRule = LootEdRule(nProfile, nRule);
    if (!pRule)
        return 0;
    if (bSet)
    {
        pRule->nColor = pStyle->nColor;
        pRule->sSound = pStyle->szSound;
        pRule->sLabel = pStyle->szLabel;
        LootEdSave(nProfile);
        return 1;
    }
    pStyle->nColor = pRule->nColor;
    ChronicleCopy(pRule->sSound, pStyle->szSound, sizeof(pStyle->szSound));
    ChronicleCopy(pRule->sLabel, pStyle->szLabel, sizeof(pStyle->szLabel));
    return 1;
}

// The sounds a rule can play: some of the game's own, then the .wav files in LootSounds beside the game, which
// LootSoundRows added to sounds.txt as the game started. An index's key and shown name; 0 past the last.
extern "C" int IBLIS_LootSoundAt(int nIndex, char* szKey, char* szName, int nOut)
{
    static const char* const kSounds[][2] = { { "item_rune", "Rune" }, { "item_gem", "Gem" }, { "item_ring", "Ring" }, { "item_amulet", "Amulet" },
        { "item_jewel", "Jewel" }, { "item_charm", "Charm" }, { "item_gold", "Gold" }, { "cursor_questdone", "Quest done" },
        { "cursor_level_up", "Level up" }, { "cursor_hostile", "Hostile" }, { "cursor_convert_item", "Transmute" }, { "cursor_identify_item", "Identify" },
        { "object_shrine_holy", "Shrine" }, { "object_chest_special", "Sparkling chest" }, { "object_arcanerune", "Arcane rune" },
        { "quest_tainted_sun_flash_1", "Sun flash" }, { "quest_horadric_staff_light", "Horadric light" } };
    const int nStock = (int)(sizeof(kSounds) / sizeof(kSounds[0]));
    if (nIndex < 0 || nIndex >= nStock + (int)gaLootSoundFiles.size())
        return 0;
    ChronicleCopy(nIndex < nStock ? kSounds[nIndex][0] : "file:" + gaLootSoundFiles[nIndex - nStock], szKey, nOut);
    ChronicleCopy(nIndex < nStock ? kSounds[nIndex][1] : gaLootSoundFiles[nIndex - nStock], szName, nOut);
    return 1;
}

// A key's row in the client's sounds.txt; 0 for none (a file that is gone, sound off).
extern "C" int IBLIS_LootSoundRow(const char* szKey)
{
    const auto it = gaSoundByName.find(Lower(szKey));
    return it == gaSoundByName.end() ? 0 : it->second;
}

// A new rule at the end, "Rule N": shown, enabled, testing nothing yet; its index.
extern "C" int IBLIS_LootEdNewRule(int nProfile)
{
    LootProfile* pProfile = LootEdProfile(nProfile);
    if (!pProfile)
        return -1;
    std::vector<std::string> aTaken;
    for (const LootRule& t : pProfile->aRules)
        aTaken.push_back(t.sName);
    LootRule tRule;
    tRule.sName = LootEdFreeName("Rule", aTaken);
    pProfile->aRules.push_back(tRule);
    LootEdSave(nProfile);
    return (int)pProfile->aRules.size() - 1;
}

extern "C" void IBLIS_LootEdDeleteRule(int nProfile, int nRule)
{
    LootProfile* pProfile = LootEdProfile(nProfile);
    if (!LootEdRule(nProfile, nRule))
        return;
    pProfile->aRules.erase(pProfile->aRules.begin() + nRule);
    LootEdSave(nProfile);
}

// Moves a rule up (-1) or down (1); its new index.
extern "C" int IBLIS_LootEdMoveRule(int nProfile, int nRule, int nBy)
{
    LootProfile* pProfile = LootEdProfile(nProfile);
    if (!LootEdRule(nProfile, nRule) || !LootEdRule(nProfile, nRule + nBy))
        return nRule;
    std::swap(pProfile->aRules[nRule], pProfile->aRules[nRule + nBy]);
    LootEdSave(nProfile);
    return nRule + nBy;
}

// The loot filter's categories: how many, and each one's name (UTF-8, the Chronicle's names), whether it is equipment,
// and its parent.
extern "C" int IBLIS_LootEdCategoryCount()
{
    const LootData* pData = LootFilterData();
    return pData ? (int)std::min<size_t>(pData->aCategories.size(), 64) : 0;
}

extern "C" int IBLIS_LootEdCategory(int nCategory, char* szOut, int nOut, int* pEquipment, int* pParent)
{
    const LootData* pData = LootFilterData();
    if (!pData || nCategory < 0 || nCategory >= (int)pData->aCategories.size())
        return 0;
    if (!IBLIS_ChronicleCategoryName(nCategory, szOut, nOut))
        ChronicleCopy(pData->aCategories[nCategory].sName, szOut, nOut);
    if (pEquipment)
        *pEquipment = pData->aCategories[nCategory].bEquipment;
    if (pParent)
        *pParent = pData->aCategories[nCategory].nParent;
    return 1;
}
