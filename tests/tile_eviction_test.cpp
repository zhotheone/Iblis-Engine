// Link with the x64 game objects in place of the replay runner's main.
#include "D2LRUNode.h"
#include "D2TileLibraryEntry.h"
#include <cassert>

void __fastcall D2CMPTileCacheReleaseTile(D2LRUNodeStrc*);

int main()
{
    D2TileLibraryEntryStrc tile = {};
    D2LRUNodeStrc node = {};
    node.pOwner = &tile;
    tile.pNode = &node;
    tile.pBlocks = reinterpret_cast<D2GlideTileStrc*>(&node);
    const char path[] = "tile.dt1";
    tile.szFilePath = path;
    D2CMPTileCacheReleaseTile(&node);
    assert(!tile.pNode && !tile.pBlocks && tile.szFilePath == path);
}
