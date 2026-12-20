// Link in place of replay/cases.o and pass the same --mpq arguments as the tables replay.
#define main iblis_replay_cases_main
#include "../tools/replay/cases.cpp"
#undef main
#include "D2Txt.h"
#include "D2MonsterIds.h"
#include <cassert>

extern "C" int IBLIS_GrailDrop(unsigned short nClass, int nItem);
int __stdcall DATATBLS_GetItemIdFromItemCode(unsigned int dwCode);

static void CheckDrops()
{
    if (!Level2(gFunctions))
        abort();
    gFunctions.DATATBLS_LoadAllTxts(0, 0, 0);
    const auto* monsters = gFunctions.sgtDataTables->pMonStatsTxt;
    const auto normal = monsters[MONSTER_ANDARIEL].wTreasureClass[0][0];
    const auto hell = monsters[MONSTER_BAALCRAB].wTreasureClass[2][0];
    const int axe = DATATBLS_GetItemIdFromItemCode(' xah');
    const int zod = DATATBLS_GetItemIdFromItemCode(' 33r');
    assert(axe >= 0 && zod >= 0);
    assert(IBLIS_GrailDrop(normal, axe));
    assert(!IBLIS_GrailDrop(normal, zod));
    assert(IBLIS_GrailDrop(hell, zod));
    assert(!IBLIS_GrailDrop(0, axe));
}

int main(int argc, char** argv)
{
    for (int i = 1; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--mpq"))
            gMpqs.push_back(argv[i + 1]);
    if (!replay::Bind(&gFunctions, argc, argv))
        return 1;
    return replay::Start(1, CheckDrops);
}
