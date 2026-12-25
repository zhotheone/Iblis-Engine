/* The item filter (engine/platform/ItemFilter.cpp; docs/MODDING.md, "Item filter"): what the game's client tells of an
 * item, and what the filter's rules make of it. Included by the game's sources, so no library headers. Text is UTF-16. */
#pragma once

enum   /* IblisFilterItem.nFlags */
{
    IBLIS_IF_ID = 1, IBLIS_IF_ETH = 2, IBLIS_IF_RW = 4, IBLIS_IF_GEMMED = 8, IBLIS_IF_TWOHAND = 16
};
enum   /* IblisFilterItem.nWhere */
{
    IBLIS_IF_GROUND, IBLIS_IF_INVENTORY, IBLIS_IF_CUBE, IBLIS_IF_STASH, IBLIS_IF_EQUIPPED, IBLIS_IF_MERC, IBLIS_IF_SHOP,
    IBLIS_IF_ELSEWHERE
};
enum { IBLIS_IF_NAME = 128, IBLIS_IF_DESC = 512, IBLIS_IF_TYPES = 104 };

struct IblisFilterItem
{
    char szCode[8];
    int nQuality;               /* 1 low quality ... 8 crafted, 9 tempered */
    int nFlags, nWhere;
    unsigned char aTypes[IBLIS_IF_TYPES];   /* by itemtypes.txt row: the item is one */
    int nTier;                  /* 0 normal, 1 exceptional, 2 elite, -1 neither armour nor weapon */
    int nItemLevel, nBaseLevel, nMagicLevel;
    int nClass, nCharLevel, nDifficulty, nArea;
    int nMaxSockets, nWidth, nHeight, nSpeed, nRange, nBlock;
    int nReqLevel, nReqStr, nReqDex, nUpLevel, nUpStr, nUpDex;
    int anPrefix[3], anSuffix[3], nAutoAffix;
    int nMinDamage, nMaxDamage;             /* what the item's own properties add */
    int anBase[6];              /* items.txt's damage: one hand least and most, two hands, thrown */
    const unsigned short* wszName;          /* as the game shows it, a runeword's name on a line of its own */
    const unsigned short* wszBaseName;
    void* pItem;
    int (*Stat)(void* pItem, int nStat, int nLayer);   /* pItem 0: the player's */
    int (*Price)(void* pItem);
};

struct IblisFilterMark { int nSize, nColor; };   /* on the automap: size 1 to 4, a palette colour */

struct IblisFilterResult
{
    unsigned short wszName[IBLIS_IF_NAME];   /* empty: not labelled. Its lines go upwards, as the game's popups */
    unsigned short wszDesc[IBLIS_IF_DESC];   /* for the popup, "" none */
    int nMarks;
    struct IblisFilterMark aMarks[4];        /* the largest first */
    int bNotify, nNotifyColor;               /* a line of chat as it drops; the text colour, -1 the item's */
    int nSound;                              /* a sounds.txt row as it drops, 0 none */
};
