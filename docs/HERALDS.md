# Heralds: what D2R's code shows, and the plan (2026-12-08)

Since 0679 any mod can have Heralds, not only one with D2R's tables: docs/MODDING.md, "D2R's game mode". The rest of this page is
about D2R's.

Heralds are Reign of the Warlock's Terror Zone bosses, and in D2R 3.4 they are the only source of Sunder charms. The
Resurrected mod plays as Reign of the Warlock, so it needs them (docs/RESURRECTED.md; the owner's ruling,
2026-12-08). This page sets out:
- what D2R build 93847's code (the D2RLoader image) and 3.4's data show;
- what neither of them shows;
- how the engine will port them.

## Data (D2R 3.4)

- **`desecratedzones.json`, `rotw` block, Hell only:**
  - `max_herald_tiers` 5.
  - Five `herald_tiers`. Each tier has:
    - `zone_chance_slope`, `zone_chance_midpoint`, `zone_chance_asymptote` and `zone_chance_vertical_shift`;
    - the Herald's health and damage boost, +1,000% to +2,000% health and +50% to +150% damage;
    - `herald_treasure_class_level_boost`, 0 to 12;
    - its minions (`minion_type` 1, 6 to 14 of them) and their health and damage boosts;
    - `min_unique_mods` and `max_unique_mods`, 3 or 4;
    - a chance boost for unique mod 30.
  - Nightmare, Normal and the whole `expansion` block have `max_herald_tiers` 0.
- **monstats.txt:**
  - `CannotHerald`;
  - `TreasureClassHerald`, `(N)` and `(H)`.
- **treasureclassex.txt:**
  - "Act n (H) Herald Item A-N", "Herald Charm 1-10";
  - "Sunder Charms", which holds the six PreCrafted charms, weighted 30/30/20/12/6/3. Only Herald classes reach it.
- **missiles.txt:** `heraldspawner` (737) with server hit 49 and client do 77, plus its client sub-missiles `heraldmist`,
  `heraldbolt` and `heraldorb`. Its row's comments describe it:
  - "spawned by the herald system" (client param 4 multiplies the Herald tier into a number of lightning missiles);
  - "Monstats index of the herald to spawn as. Only works if the missile wasn't spawned by the terror zone system"
    (server hit calc 1);
  - a tier for that spawn method, where 0 means the game's current Herald tier (server hit param 3).

## Code in the image (build 93847)

D2R keeps two counters on the game (D2R offsets):

| Game field | What | Evidence |
|---|---|---|
| +0x1a5c0 | Herald tokens (the cheat `heraldsettokens`), at most `max_herald_tiers` | `0x14035BCE0` returns the version block's `max_herald_tiers` |
| +0x1a5c4 | The Herald tier the next Herald spawns at (`setheraldtier`) | `0x140498810`; D2RLoader's `HitSpawnHerald` overrides it for one spawn |

The functions:

| Address | What it does |
|---|---|
| `0x140498770` | Gain check, given a seed and a chance in percent. It succeeds when tiers are on, the token count is under the maximum, and a roll in [0,100) is under the chance. |
| `0x140498470` | Gains a token, up to the maximum, and sends every client event message 0x5a/0x18. Guides quote that message as "You draw the Ire of a Herald!". |
| `0x1404986C0` | Conversion check: succeeds when there is a token and a roll in [0,100) is under the chance. Its chance comes from the level's Terror Zone region, `0x1405090F0`, region +0x308. A second getter, `0x140509140`, reads region +0x304. |
| `0x140498590` | Whether a new monster can become a Herald. It must be a monster and alive, with spawn flag 0x10 and without bit 10 or 0x1300. It must be in the Terror Zone state (0xbd), of alignment 0, and not a boss. Its monstats flag byte at +0x3f must be clear, which is presumably `CannotHerald`; the code tests the flag but doesn't name the column. Two further checks are on the class. |
| `0x140493CC0` (spawn core) | After a new monster's unique mods: if the game has a token, the monster can become a Herald, and the conversion roll succeeds, it calls `0x140498CE0`. |
| `0x140498CE0` | Spends a token and spawns a Herald of the monster's class at its position, with `0x140498810`. |
| `0x140498810` | Spawns the Herald (about 1,200 bytes): the Terror Zone tier entry for the level, the tier counter +0x1a5c4, the unique-monster path with minions and mods, the boss state, and the tier's boosts. |

## What neither shows

1. **When tokens are gained.** Nothing in the image calls the gain check `0x140498770` or the gain `0x140498470`,
   except the cheat.
2. **What sets the per-level chances** at region +0x304 and +0x308. No code in the image was found writing them.
3. **Where `heraldspawner` is made, and its hit 49.** D2RLoader redirected that slot to its own `HitSpawnHerald`.
   The rebuild of D2RLoader on the owner's PC (`d2rloader-rebuild`) has it decompiled: it reads the missile's server
   hit calc 1 as the monster and its Param as a tier, and calls `0x140498810`. That is D2RLoader's code, but it
   matches the row's comments. Nothing in the image names or makes missile 737.

Blizzard's patch notes for 3.2 say that Heralds spawn and hunt the players as soon as they kill any monster in a
Terror Zone. They also say the chance grows with each monster killed in the same terrorized zone. The four
`zone_chance` numbers per tier are what such a growing chance needs. Guides describe the 3.0 rules instead: 2% a
token per elite kill and 1% conversion for each new monster. Those are no longer the rules the patch notes give.

## The port (decided by Claude, 2026-12-08)

The parts the image shows are ported from its code:
- the token cap;
- the conversion check;
- the eligibility test;
- the spawn, with tiers, boosts, minions, unique mods and the Herald treasure class.

The parts it does not show are rebuilt from the data and the patch notes. Each is marked as a reconstruction in the
code and in docs/DIFFERENCES.md:

- **The kill trigger:** each monster killed in a Hell Terrorized zone, in a Reign of the Warlock game, adds to that
  zone's kill count. That count gives the current tier's chance through the `zone_chance` curve:
  `asymptote / (1 + e^(-slope × (kills - midpoint))) + vertical_shift`, in percent, at least 0. If the roll succeeds,
  a `heraldspawner` is made beside the player who made the kill.
- **The spawner's hit:** it spawns a Herald of a monster class from the zone at the current tier, through the port of
  `0x140498810`. This is what D2RLoader's `HitSpawnHerald` does.
- **Defeating a Herald** raises the tier by one, up to `max_herald_tiers`, as the patch notes and guides describe. The
  image has no code for this either.

The curve's formula is the least certain part. The four parameter names fit a logistic curve. With 3.4's numbers the chance stays at 0 until about 52 kills in the zone at tier 1, 43 at tiers 2 and 3, 30 at tier
4 and 6 at tier 5. It then levels off at 5.4% a kill at tier 1, 3.6% at tiers 2 and 3, 2.8% at tier 4 and 2.4% at
tier 5. If D2R's own
code turns up, for instance in the retail executable, the curve and the trigger will be replaced by a port of it.

## Steps (one PR each)

1. The spawn (`0x140498810`), reachable with a test switch: done (engine/patches/0142). The eligibility test,
   conversion check and token cap move to step 2, with the trigger that uses them.
2. The kill trigger, the zone kill count and the curve, the `heraldspawner` missile and its hit, and the tier rising:
   done (engine/patches/0143). D2R's Herald tokens are left out: nothing in the image gains one, so its conversion of
   new monsters never happens in the code there is.
3. The Herald treasure classes and the 3.4 Sunder charms: done (engine/patches/0147). A Herald drops by its class's
   `TreasureClassHerald` in the terrorized zone, upgraded by its level plus the tier's
   `herald_treasure_class_level_boost` (D2R's `0x140441300`, which adds the value the tier code stored in the monster
   data at +0x98 for a monster with flag 0x200 or 0x400; the port reads it from the tier, for the state herald). The
   conditions `cond('MonsterTestElite', herald)` and `stat('heraldtier'.accr)` work, so "Sunder Charms" (the six
   PreCrafted charms) and the tier's extra items come from Heralds only. D2R's `spawnable` is carried: the season-2
   charms, the Colossal Jewels and the Crafted charms come only from what names them, and the six recipes make the
   Crafted charms (cs2) from the PreCrafted ones. The PreCrafted charms are `spawnable` in D2R's table, so a unique
   Grand Charm rolled at item level 75 or more can also be one, as in D2R.
4. The unique-mod pool and the unique mod 30 boost in Hell Terror Zones: done (engine/patches/0150).
   - `always_unique_mod_pool`: D2R picks one mod from it once a game (`0x1404885F0` through `0x14035BFF0`, game
     +0x1a5c8). Each new monster of a terrorized level that is not a boss, a summon or already special gets it
     (`0x14049A7E0`, from the monster level set-up `0x140543120`). This is 3.4's Terror Zone affix.
   - `unique_mod_chance_boosts`: D2R keeps a map from unique mod to boost (`0x14049BB30`). Behavior 0 adds the boost
     to the mod's weight, 1 makes it always picked, 2 never. Its pick (`0x14049E470`) uses the map.
     - The defaults' boosts (mod 30 +6) apply to unique packs (`0x140499880`) and superuniques (`0x140499BA0`) in the
       terrorized zone.
     - A Herald gets those and then its tier's (mod 30 always, `0x140498810`).

## The ire message and the sounds (2026-12-11, engine/patches/0254)

D2R's token gain (`0x140498470`) sends every client event message 0x5A/0x18; D2R's client shows the string
`DesecratedZoneUniqueTokenGained` ("You draw the ire of a Herald!") as a Terror Zone notification and plays sound 4840,
`desecrated_zone_unique_chance_gained` (`0x14013A393`). The reconstructed trigger has no token stage, so the engine
sends its own type 116 when the `heraldspawner` is made: the client prints the line in the chat (red) and plays the
sound. The spawner's own `OnDiedSound`, `desecrated_zone_unique_spawned`, plays where it ends, with the Herald.
