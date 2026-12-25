# The game server's security fixes (F5)

docs/ARCHITECTURE.md's F5 sorts 1.14d's bugs into two kinds. **Gameplay bugs stay**: they are part of playing like
1.14d. **Security bugs** get a server-side fix behind one setting. These are what a client can do to the server or
to other players: a crash it can trigger, duplication, the server trusting what it sends.

| Setting | Effect |
|---|---|
| (default) | The fixes are on wherever the server takes packets from the network: a TCP/IP game's host, or a Crossroads game server (`Game -server`). They are off in single player, so it and the replay cases stay 1.14d's. |
| `-securityfixes` | On everywhere, single player too |
| `-nosecurityfixes` | Off everywhere: 1.14d's server as it was |

The flags can also be in `IblisEngine.ini`. `engine/platform/Security.cpp` reads them (`IBLIS_SecurityFixes`). A
fix asks with D2Net's `NET_IsLocalConnection()`, which is true in single player.

## The fixes

| # | What a client could do | The fix | Patch |
|---|---|---|---|
| S1 | **Crash the server with one party packet.** 0x5D (squelch, hostile) and 0x5E (invite, accept, leave) let a command through up to 10, one past the last of the party command table's 10 entries. The server then called whatever pointer follows the table, with the sender and a player of the game. Here, a monster's death routine ran on the player and crashed in its free. | A command outside 0-9 is refused (0x5D drops the client, as for a command above 10) | engine/patches/0118-security-party-command.patch |
| S2 | **Halt the server, or write past a buffer, with a save file's parts.** 0x6C sends a character's save in parts, each saying the whole file's size. A size of 8 KB or more halted the server (`D2_ASSERT` in `CCMD_ProcessClientSystemMessage`). The buffer is allocated for the first part's size, so a later part saying a bigger size wrote past its end. A part going past its own size halted the server too (`CLIENTS_AttachSaveFile`). | A part saying 16 KB or more is ignored (8 KB before engine/patches/0531, which sends the state mods keep behind the save). The buffer holds the largest file a part may announce (16 KB), and a part going past its file's size is refused. | engine/patches/0119-security-save-parts.patch |
| S3 | **Halt the server with a skill aimed at a missile.** The skill-on-unit packets (0x06, 0x07, 0x09, 0x0A, 0x0D, 0x0E, 0x10, 0x11) take any unit type, missiles too. A melee skill then asks whether its target is moving, and D2Common's `UNITS_IsInMovingMode` halts on a missile. | A skill aimed at a missile is refused. | engine/patches/0122-security-missile-target.patch |
| S4 | **Halt the server by buying from an NPC who sells nothing.** 0x32 (buy) looks for the item in the NPC's inventory. Kashya, for one, has none, and `ITEMS_IsInPlayersInventory` halts on that. A client only has to be talking to her. | A buy from an NPC without an inventory fails as a buy from the wrong NPC does. | engine/patches/0124-security-npc-buy.patch |
| S5 | **Stop the server with an object told to move as an NPC.** 0x59 (make an NPC move, a quest NPC following the player) takes any unit type. It reads monstats.txt with the unit's class id, so an object whose class id is an NPC's row gets a monster's AI event and parameters written over its own data. A well then divides by zero when it regenerates. | 0x59 on anything but a monster is refused. | engine/patches/0123-security-entity-move.patch |

## Finding them: the packet fuzzer

`tools/fuzz/server_fuzz.cpp` is built with the Linux build (`engine/linux.sh` adds it to `TOOLS`; it comes out as
`fuzz_server`). It makes a server game as the replay cases do, has a player of each class in turn join it, and
spawns monsters beside the player. A second player of another class is in the game too, and every other game both
start outside the town (the Blood Moor), among the act's monsters and objects. It then sends the packets a client
may send, a fifth of them from the second player:

- **In-game packets** (0x01-0x65), at the lengths D2Net lets through, to `D2GAME_PACKET_Handler`, with a game
  frame run after every fourth packet (frames are deterministic, so a report replays);
- **System packets** a joined client sends: 0x6B, 0x6C, 0x6D and 0x70.

Their fields are drawn from what the server's code looks at:

- the GUIDs of the units in the game (players, monsters and NPCs, objects, missiles, items), gathered as it runs,
  each with its unit type;
- unit types, positions near the player, skills and table rows;
- edge values.

A crash, an assertion or a halt is reported with the seed, the game's world (class, town or outside, seed) and all
of that game's packets, each marked with its client and whether the server refused it; `--replay FILE` sends them
again in the same world. The fixes are on in the fuzzer, as online; `--stock` runs 1.14d's server. `--skip` leaves
out packets whose bug is known, so a `--stock` run gets past them to new ones.

```
fuzz_server --mpq PATH... [--seed N] [--packets N] [--only 0xNN] [--skip 0xNN,...] [--log FILE] [--replay FILE]
            [--stock] [--verbose]
```

Each fix is checked both ways. With `--stock` the fuzzer finds the bug; with the fixes on, the same packets are
handled and the fuzzer runs on. The replay cases stay identical against stock 1.14d, as single player has the
fixes off.
