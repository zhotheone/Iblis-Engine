# The Warlock against D2R 3.4 (audit, 2026-12-14)

This audit compares every D2R function the Warlock mod reaches, and the engine's other D2R function ports, with D2R
3.4's own code: the retail `D2R.exe` of build 95032, decoded and read on the owner's machine (never committed). That
is the build Iblis 2R reconstructs. docs/D2R_AUDIT.md (2026-12-08) did the same against build 93847 (Iblis-Resurrected's
image). This page adds 3.4, which 93847 lacked in its D2RLoader slots, and is the reference now.

The owner asked for the audit. Claude made it.

## Iblis 2R's part

Iblis 2R has matched 6 of the 78 functions in this set:

- server start 67;
- missile hit 60;
- client do 97 and 103;
- missile client hit 5 and 65.

It has also matched server do 78 (MonLeapAttack's, a 1.14d number that D2R's Korlic rows use). Two more are submitted:
client start 54 and 55. None of the Warlock's server skill functions is matched there yet. So
2R cannot serve as a verified source for the Warlock today. Most of the engine's ports come from Iblis-Resurrected's
verified 93847 sources, and the comparison below is with 3.4's code itself (the briefs of 2R's tools, read by hand). The
matched functions are compared under "Iblis 2R's matched functions".

## Summary

- 78 function slots: the server and client start and do functions and the missile do, hit and damage functions past
  1.14d's numbers that D2R's 3.4 rows use, and the skill event functions those rows name. Each slot was mapped to its
  3.4 address from 3.4's own function tables ("The tables").
- **Read against 3.4 and found to match, or to match apart from small points:**
  - server start 64, 66 and 68;
  - server do 153, 157, 158, 160, 164, 166 (apart from finding 2) and 167;
  - event 33;
  - missile do 4 and 41, and do 43 in part;
  - missile hit 34 and 60;
  - missile damage 16 and 17;
  - client start 55 and client hit 65 (through 2R's sources).
- **Spot-checked against the 93847 source they were ported from:** server do 154, 155, 156 and 161 have the same
  calls, record fields and constants in 3.4.
- **Read against 3.4 and found to differ in play:** six findings, below. Two of them were found and fixed this session:
  - the Sigils' do 157 (engine/patches/0256, PR #560);
  - Bind Demon's start and channel (0257 and 0258, PRs #562 and #563).

  The other four were fixed later: Psychic Ward (0259), Echoing Strike (0260, 0263, 0268), Cleave's swing rate (0261)
  and Miasma's hit (0262); then Cleave's arc (0269) and Blood Boil (0270), 2026-12-14.
- **Not read against 3.4 (as of 2026-12-14):** most client functions (client start 54, client do 98-109, client
  missile do 67, 71 and 73-77), which change only what is drawn; and missile damage 15, whose 3.4 rows it cannot change
  (see its row). Every server function in the tables below has been read; the rows say what each read found. Where this audit spot-checked a 3.4 function against its
  93847 source, the two had the same shape. RETAIL_95032.md in Iblis-Resurrected found that 3.4 is a data patch for the
  tables; its code nonetheless changed in places (missile hit 34 and client start 59 below), so "not read" stays an
  open risk, smallest for the verified-source ports.

## Findings that change play

All four are fixed in the next patches (2026-12-14):

| Finding | Fixed in |
|---|---|
| 1, Psychic Ward | 0259 (#566) |
| 2, Echoing Strike | 0260 (#567) |
| 3, Cleave's client rate | 0261 (#568) |
| 4, Miasma hit 41 | 0262 (#569), traced |


1. **Psychic Ward does nothing (gameplay, large).** Its rows name aura events 40 (`absorbdamage`) and 37
   (`damagedinmelee`), and the engine has neither function.
   - 3.4's event 40 (`0x140454040`): while the Warlock has the skill's aura state with `psychicwardmax` (stat 362)
     above 0, a hit's physical damage (damage +0x18) is taken from the pool `psychicward` (stat 361) first, and the
     pool is written back. At 0 the state goes off and its list is freed. When something was absorbed, the skill's
     overlay (skills +0x162) plays at the attacker's bearing.
   - 3.4's event 37 (`0x140453E70`): a melee attacker (unit flag +0x124 & 4) takes a hit of calc1 (`dm12`) from the
     Warlock, with result flags 0x24 and the event's cast id, through 1.14d's damage pair
     (`SUNITDMG_ExecuteEvents` and `ExecuteMissileDamage`).

   In the engine, Psychic Ward gives its state and its two stats, which nothing reads.
2. **Echoing Strike's blades lack calc1's enhanced damage (gameplay).** 3.4's fan (`0x1404587F0`, under server do
   166) adds calc1 to each blade's `damagepercent` (stat 25, `0x1402DCDD0`). 93847's parked source does the same
   (`0x140523370`, its `nProjectileEffectCalc`). Echoing Strike's calc1 is `ln12+clc0`: Param1 30 plus Param2 5 for
   each level past the first. The engine's do 166 applies calc6's scale but never calc1.
3. **Cleave's client swing rate is the wrong value (gameplay timing).** 3.4's client start 59 (`0x1401FE840`) queues
   the swing in the client's effect list with a random variant. It then runs client start 28's function
   (`0x1401CF860`, submitted in 2R; client start 27's function, 1.14d's `SKILLS_EvaluateClientSkillCalc`), which sets
   `cltcalc1` as the attack rate: `clc3`, the same value as the server's
   start 68 (`dm34`).
   - engine/patches/0255 gave start 59 start 55's function, which sets Param9 as the rate (10). That was read from
     93847, where both slots hold one function.
   - In 3.4, start 55 (Impale) is `0x1401F8DA0` (Param9) and start 59 is a different function.

   So the engine's client swings Cleave at another rate than its server.
4. **Miasma Chains and Miasma Bolt never jump between targets (gameplay, to confirm).** 3.4's missile hit 41
   (`0x140403790`) does two things:
   - like the engine, it drops HitSubMissile1 at the hit unit;
   - unlike the engine, it then runs `0x1403F9E60`. While the missile's data +0x30 count is above 1, that function
     sends a copy of the missile from the hit unit to the nearest other unit, with the count one less. The search
     range is the row's +0x70, else the skill's aura range, at least 1; the unit filter is 0x88583. It returns 3.

   The engine had no jump and returned 2, so its missile flew on after the hit.

   **Traced for 0262:** no Warlock missile ever gets the count, so nothing jumps in 3.4 either. D2R's +0x30 is a shared
   field: elsewhere it holds a unit type, Fire Wall's count-down, or Echoing Strike's return flag. Only other
   missiles' functions and the step itself write it. 0262 returns 3 as 3.4 does.

## Smaller differences (open)

- **Server do 166, the fan:**
  - 3.4 scales a close aim point up before halving it into the side step (×4 under 2 subtiles, ×2 under 4), so a
    close target still spreads the blades. Done in 0260 (#567).
  - 3.4 gives each blade its index in the missile data (+0x3C, flag 0x40000 at +0x40) and +0x44 = 1 after the first.
  - 3.4 gives each blade a fresh cast id when Param12 is set (Echoing Strike), else the caster's. The engine has no
    cast ids, so each missile hits as in 1.14d.
- **Server do 166, the melee path (Mirrored Blades, `0x140458D00`):**
  - each hit after the first installs a callback on the attacker's combat entry for the target (functor
    `0x141733EA0`), ported in 0263 (#571);
  - 3.4 resolves each hit before the next (`0x14039B150` per hit; only the first wears items). The engine queued
    them all and resolved only the newest, so one hit landed: fixed in 0263 (#571).
- **Server do 164 (Cleave):** 3.4 works out the arc in D2's 64 directions (`0x14028BD30`); the engine used atan2 and
  radians, so units on the arc's edge could fall differently. Fixed in 0269 (2026-12-14), from 93847's verified
  `0x1403C4C50` and `0x1403C4CE0` (3.4's arc helper not compared byte for byte: the decoded image was not in that
  session).
- **Server do 160 (Blood Boil):** 3.4 spares a demon whose life after the cost would be under one whole point. The
  engine spares one whose life would be under 1/256 of a point.
  Settled (2026-12-14, from the decoded image): 3.4's pet callback `0x1404552B0` spares the demon when life minus
  the cost is under 0x100, and rolls each demon's damage on its own. Fixed in 0270.
- **Server do 158 (Bind Demon's roll):** 3.4 evaluates monpet's `bindchancecalc` itself, each do, against
  `seed % 100`. The engine writes that formula by hand and rolls a twelfth of it, its reading of the calc's
  every-12th-tick gate. The two match in expectation, not roll by roll. 93847's console override and roll log are gone
  in 3.4.
- **Missile do 45 (miasmachains):** in 3.4 it flies (do 1, re-aimed at its unit) only while its data +0x3C is 1, and
  otherwise runs do 4, staying on its bound unit like Bind Demon's channel. The engine always re-aims and flies, which
  is the same for 3.4's rows: do 43 sets +0x3C to 1 (param type 9) when the maker's Param4 is above 0, and
  miasmachainsmaker's is 1.
- **Server do 166's later blades and Mirrored Blades' later hits** carry an on-hit callback in 3.4 (`0x1403EFDF0`
  through `0x141733EA0` → `0x140459340`). It stands in for the attacker's crushing blow (event function 16,
  `0x1403C7F40`): `0x1403C8020` is 3.4's crushing blow with its divisors as arguments, and the callback passes the
  hit skill's calc7 (melee) or calc8 (missile) for monsters and calc9 for players and hirelings, where event 16 passes
  4, 10 and 10. Echoing Strike has none of those calcs, so its later blades never crush. Ported in 0263 (#571).
- **Missile client hit 5 (echoingstrike):** 3.4's (matched in 2R, `0x1401257E0`) turns the client's blade copy with
  the same helper the server's hit 34 uses (`0x1402D8770`). The engine's slot 5 is empty (visual). Ported in 0268 (#576).
- **Bind Demon:**
  - 3.4 makes the channel's maker at the target, with the target's type and GUID in its missile data, which its do 43
    reads through the row's anchor type. The engine makes it at the caster toward the target.
  - 3.4 rewinds the caster to frame 8 on each renewal (`0x140379390`). The engine does not, as the client would have
    to do the same (WARLOCK_PORT.md, 0257 and 0258).

## Fixed this session (from 3.4)

| What | 3.4 | Patch |
|---|---|---|
| The Sigils: aimed spot, missile limit, the `sigil` state | server do 157 `0x140451500` | 0256 (#560) |
| Echoing Strike's turn, client missiles 74-76 and hit 65 | missile hit 34 `0x1403FD360`, damage 16 `0x140401010` | 0255 (#559) |
| Bind Demon: a superunique's own monpet row only | target test `0x140296EC0`, monpet loader `0x1402BB710` | 0257 (#562) |
| Bind Demon's channel missile: kept, lengthened, remade, ended | `0x1403B7810`, do 43's callback `0x1404035E0`, `0x1403B7730` | 0258 (#563) |
| Mirrored Blades' hits each resolved; later hits' and blades' crushing blow | `0x140458D00`, `0x140459340`, `0x1403C8020`, `0x1403EFDF0` | 0263 (#571) |
| Health Link: the caster's link limit and list, the sharing range | `0x140456180`, `0x140456AB0`, `0x140457120` | 0264 (#572) |
| Eldritch Blast's hit, Sigil Death's calc2, Blood Oath's share, Blade Warp's later blades | `0x140457FF0`, `0x1404517E0`, `0x1404535B0`, `0x1403FDC50` | 0265 (#573) |
| Health Link shares once per cast (keyed on the attacker within the frame) | `0x140456D30` | 0266 (#574) |
| Bind Demon: a superunique's own monpet calc4 divisor (25-50) | monpet.txt calc4 | 0267 (#575) |
| Echoing Strike's client blade turns at walls | client hit 5 `0x1401257E0` | 0268 (#576) |

## The tables

3.4's function tables (pointers in `.rdata`, slot 0 empty):

| List | Address | Read from |
|---|---|---|
| skill server start | `0x14164C710` | |
| skill server do | `0x14164C9F0` | |
| skill event | `0x14164C5B0` | |
| skill client start | `0x141626620` | the client's dispatch at `0x1401B9D70` (index ≤ 0x45, skills +0x148) |
| skill client do | `0x141628850` | the client's dispatch at `0x1401BAA8A` (index ≤ 0x81, skills +0x14C) |
| missile server do | `0x14164D980` | |
| missile server hit | `0x14164DB40` | |
| missile server damage | `0x14164DDA0` | |
| missile client do | `0x141611EF0` | |
| missile client hit | `0x1416121D0` | |

## Every function

The 3.4 address is the table entry; "2R" is Iblis 2R's queue state. "Read" means read against 3.4 in this audit or
in this session's patches. "Same shape" means spot-checked against the 93847 source the engine was ported from: the
same calls, record fields and constants. "Not read" means not compared with 3.4.

### Skill server functions

| Slot | Used by | 3.4 | 2R | Engine | Against 3.4 |
|---|---|---|---|---|---|
| start 64 | Bind Demon | `0x140452F50` | - | 0170, 0257, 0258 | read: matches (maker placement and rewind left) |
| start 66 | Blood Oath | `0x1403B0910` | - | event 35 from the damage code | read: 3.4 registers the aura events on the passive state's list; same effect by another route |
| start 67 | Goatman Frenzy | `0x140470F50` | matched | none | matched in 2R: zeroes two counters only D2R's do 9 reads (D2R_AUDIT item 7) |
| start 68 | Cleave, Mirrored Blades, Double Swing | `0x14046F800` | - | 0045, 0179 | read: calc3 as the attack rate, then the swing's events timed again from frame 0 (`0x140379610`); matches |
| start 69 | Consume | `0x140454860` | - | verified 93847 source | read: matches |
| start 70 | Health Link | `0x140456180` | - | 0264 (#572) | read: differed (a limit of calc2 links on the caster's list); fixed in 0264 |
| do 153 | Sigil Death Explosion | `0x140451AE0` | - | verified source | read: the corpse explosion on a monster target; matches |
| do 154 | Ring of Fire | `0x140451BA0` | - | verified source | same shape |
| do 155 | Death Mark | `0x1404520A0` | - | verified source | same shape |
| do 156 | Flame Wave | `0x1404543D0` | - | verified source | same shape |
| do 157 | the Sigils | `0x140451500` | - | 0033, 0256 | read: matches since 0256 |
| do 158 | Bind Demon | `0x140453050` | - | parked source | read: roll differs in form (above) |
| do 159 | Consume | `0x140454A90` | - | parked source | read: matches apart from the cast id stat (202) on its list |
| do 160 | Blood Boil | `0x1404556C0` | - | verified source, 0270 | read: the life floor (256) and the damage per demon, as the engine's since 0270 |
| do 161 | Engorge | `0x140455B80` | - | verified source | same shape |
| do 162 | Health Link | `0x140456AB0` | - | 0264 (#572) | read: fixed in 0264 |
| do 163 | (no 3.4 row) | `0x140457810` | - | verified source | not read |
| do 164 | Cleave, Goatman Cleave | `0x140457CE0` | - | parked source, 0269 | read: the arc in 64 directions, as the engine's since 0269 |
| do 165 | Eldritch Blast | `0x140458340` | - | 0265 (#573) | read: its hit skips block and dodge; fixed in 0265 |
| do 166 | Echoing Strike, Blade Warp, Mirrored Blades | `0x140459040` | - | parked sources, 0260 | read: matches since 0263 apart from the blade index and cast ids |
| do 167 | Miasma Chains | `0x140459A50` | - | verified source | read: matches (the engine adds the target unit for its do 43) |
| do 168 | Talic's Whirlwind | `0x140472250` | - | verified source | read (2026-12-14): calc3's chance against the unit's seed % 100, calc6's skill at calc2's level (`0x140472120`), then Whirlwind's do; matches |
| do 169 | UberAncientsHeal | `0x140478CE0` | - | verified source | read (2026-12-14): life to calc1 percent of the maximum (at least 1, at most the maximum), never lowered; matches |
| do 170 | Korlic's Leap Attack | `0x140474FF0` | - | verified source | read (2026-12-14): Leap Attack's do, then calc5's skill at calc6's level (`0x140472120`); matches |
| do 171 | Charged Bolt Disk | `0x14047C830` | - | verified source | read (2026-12-14): calc1 missiles in the pattern (`0x1403B49C0`); matches |

### Skill event functions

| Event | Used by | 3.4 | 2R | Engine | Against 3.4 |
|---|---|---|---|---|---|
| 33 | Sigil Death (killed) | `0x1403B72B0` | - | written from what it calls | read: 3.4 is generic (aurastatcalc1-4 choose chance, swap, caster, animation); Sigil Death's values take the engine's path |
| 34 | Sigil Death | `0x1404517E0` | - | 0265 (#573) | read: calc2 for superunique, champion and unique, not bosses; fixed in 0265 |
| 35 | Blood Oath | `0x140453730` | - | 0265 (#573) | read: the share is raw life loss; fixed in 0265 |
| 36 | the Hexes | `0x140453AD0` | - | parked source | read: matches; 3.4 also registers hextrigger (15) on Hex Purge's target, which never fires in the engine |
| 37 | Psychic Ward (damagedinmelee) | `0x140453E70` | - | 0259 | read: matches since 0259 (no cast id) |
| 38 | Health Link | `0x140457120` | - | 0264 (#572), 0266 (#574) | read: range is aurarangecalc, not calc2; fixed in 0264; once per cast in 0266 |
| 39 | Hex Purge | `0x1404595D0` | - | verified source | read: matches (no cast id) |
| 40 | Psychic Ward (absorbdamage) | `0x140454040` | - | 0259 | read: matches since 0259 |

### Skill client functions

| Slot | Used by | 3.4 | 2R | Engine | Against 3.4 |
|---|---|---|---|---|---|
| start 54 | FetishInferno and others | `0x1401C3510` | submitted | 0204 | not read |
| start 55 | Impale | `0x1401F8DA0` | submitted | 0204 (Param9 rate) | 2R's source: Param9 as the rate; matches |
| start 56 | Consume | `0x1401FE190` | - | 0167 | read in part: the pet test by pet type or group; same shape |
| start 57 | Mirrored Blades | `0x1401FE910` | - | 0278 | read: up to cltcalc2 (4) mirror images (calc5 less one) through D2R's client effect list with a seed bit picking the swing, then client start 27 (cltcalc1, clc3, as the attack rate). Ported in 0278 (2026-12-19): the count and swing kept by unit for the drawing (`mirrorModes`, components S5-S8), then start 27's function, the server's start 68 rate. The effect list is not ported; the unit check 0x1402D7410 (verified in 2R: the unit holds a bow or crossbow) is, in 0281 |
| start 59 | Cleave, Goatman Cleave | `0x1401FE840` | - | 0255, 0261 | read: matches since 0261 (start 27's function); effect list not ported |
| start 60 | Eldritch Blast | `0x1401BD640` | - | none | read: stamps the client's copy of the skill with the frame (for its periodic visual, client do 109); cancels the cast when the unit lacks the skill |
| start 61 | Bind Demon | `0x1401FF960` | - | none | read: the server's bind test (`0x140296EC0`) on the client; a bindable target runs client start 58 (prgoverlay on the caster and a client copy of state 216), any other plays the can't sound (`0x140143630`, 0x14) and cancels the animation. Not ported (the server refuses, engine/patches/0257) |
| do 97 | Volcano, Colossal Volcano | `0x1402008B0` | matched | ported | not compared in depth |
| do 98 | Sigil Death Explosion | `0x1401FDBA0` | matched (2R) | 0281 | read from 2R's verified source: a monster path target gets the corpse explosion's client missiles (the body do 32 shares); ported in 0281 (2026-12-22) |
| do 99 | Ring of Fire | `0x1401FDC50` | - | ported | not read |
| do 100 | Flame Wave | `0x1401FDF20` | - | ported | not read |
| do 101 | the Sigils | `0x1401FD9C0` | - | ported (parked) | not read |
| do 102 | Engorge | `0x1401FE4B0` | - | ported (parked) | not read |
| do 103 | Cleave | `0x1401FE8F0` | matched | none | matched in 2R: sets flag 0x40 only |
| do 104 | Echoing Strike, Blade Warp, Mirrored Blades | `0x1401FEE80` | - | none | not read |
| do 105 | Blood Boil | `0x1401FF520` | - | ported | not read |
| do 106 | Bind Demon | `0x1401BD3E0` | - | none | not read |
| do 108 | Charged Bolt Disk | `0x1401FC1E0` | - | ported | not read |
| do 109 | Eldritch Blast | `0x1401FF7E0` | matched (2R) | ported, 0284 | read from 2R's verified source (2026-12-22): on the periodic run, the cltmissilea ring (its velocity plus cltcalc1, as do 25), then the unit's flag 0x40 put back as it was (0284); matches |

### Missile functions

| Slot | Used by | 3.4 | 2R | Engine | Against 3.4 |
|---|---|---|---|---|---|
| server do 4 | binddemonchannel | `0x140402880` | - | 0170, 0258 | read: matches since 0258 (life from the start and the state's end) |
| server do 37 | miasmaboltcloudmaker | `0x140401BB0` | - | verified source | read: matches |
| server do 38 | flamewave | `0x140402210` | - | verified source | read: matches (its layout `0x1402D82E0`: the 9x9 linger table at `0x14163DB90` is the engine's, same indexing, velocity, flags 0x8001); 3.4 also copies the lane's data +0x30 to each fire, which nothing read here uses |
| server do 39 | abysscenter, abyssexplode | `0x140404410` | - | verified source | read: matches (same calls, period, filter 0xA783, first-pulse flag) |
| server do 41 | miasma clouds | `0x140402640` | - | 93847 source | read: period InitSteps, Param1 link or area pulse; matches |
| server do 42 | flamewaveunveiling | `0x140402010` | - | verified source | read in part: same calls and constants (layout `0x1402D7D50`) |
| server do 43 | the makers | `0x140402F00` | - | parked source, 0258 | read in part: one sub-missile, then the callback hands it to the channel list (0258) |
| server do 44 | echoingstrike | `0x140404870` | - | verified source, 0255 | read with hit 34 (0255) |
| server do 45 | miasmachains | `0x140404B70` | - | parked source | read: matches for 3.4's rows (it flies while its data +0x3C is 1, set by do 43 when Param4 > 0, as miasmachainsmaker's) |
| server hit 34 | echoingstrike | `0x1403FD360` | - | 0165, 0255 | read: matches since 0255 |
| server hit 41 | miasmabolt, miasmachains | `0x140403790` | - | written from what it creates, 0262 | read: matches since 0262 (the jump never runs for these rows; Param1's attach not ported, unused) |
| server hit 42 | bladewarp | `0x1403FDC50` | - | 0265 (#573) | read: later blades don't warp; fixed in 0265 |
| server hit 49 | heraldspawner | `0x1403FF9B0` | - | the engine's own (docs/HERALDS.md) | read in 0255: the Terror Zone queue not ported |
| server hit 60 | colossal throwing axe | `0x1403FD9A0` | matched | 0152 | matched in 2R: hit 38's burst with result bit 2; matches |
| damage 15 | holybolt, fistoftheheavensbolt | `0x140400D00` | - | 0200 (from 93847 `0x1404544C0`) | not read in full (420 instructions, a fresh roll of the element inlined); no effect on 3.4's rows: their DmgParam1 is 0, and hit 7 passes those targets by |
| damage 16 | echoingstrike | `0x140401010` | - | 0165, 0255 | read in 0255: nothing new needed |
| damage 17 | ringoffire | `0x1404012B0` | - | verified source | read: matches (float against integer rounding) |
| client do 67 | miasmaboltcloudmaker | `0x140119AF0` | - | 1.14d's do 67 | not read |
| client do 71, 73 | flamewave, flamewaveunveiling | `0x14012ED00`, `0x14012EA30` | - | ported | not read |
| client do 74 | binddemonchannel, miasmachainscloud | `0x14012F310` | - | 0255 | not read in 3.4 (verified 93847 source) |
| client do 75 | echoingstrike | `0x14012F3B0` | - | 0255 | not read in 3.4 |
| client do 76 | miasmachains | `0x14012F610` | - | 0255 (its follow) | not read |
| client do 77 | heraldspawner | `0x14012F750` | - | none | not read |
| client hit 5 | echoingstrike | `0x1401257E0` | matched | 0268 (#576) | matched in 2R; ported: the client blade turns at walls as the server's |
| client hit 65 | miasmachains | `0x14012F5E0` | matched | 0255 | matched in 2R: binds the chain to the hit unit; matches |

## Iblis 2R's matched functions

| Function | 2R's source | Engine |
|---|---|---|
| client hit 65 `0x14012F5E0` | writes the hit unit's type and GUID into the missile data (+0x28, +0x2C) | `MISSILE_CltHit65_HomeOnUnit` sets the same unit as home: matches |
| client hit 5 `0x1401257E0` | runs the blade-turn helper on a client hit | ported in 0268 (#576) |
| client do 103 `0x1401FE8F0` | sets the unit's flag 0x40 | none |
| server start 67 `0x140470F50` | zeroes the used skill's two counters | none (nothing reads them) |
| missile hit 60 `0x1403FD9A0` | `0x1403FD730() \| 2` | 0152: matches |
| client do 97 `0x1402008B0` | record, a point from `0x140200DF0`, then `0x1401BCA80` | ported, not compared in depth |
| server do 78 `0x140474FE0` | a jump to `0x140475170` | 1.14d's do 78 |

## How it was checked, and its limits

- The 3.4 image is the owner's decoded retail exe, staged from his machine and used read-only. Iblis 2R's `brief.py`
  wrote each function's annotated disassembly, and Claude read the briefs by hand against the engine's source
  (x64/tree, with patches up to 0258). Callee names are Claude's reading of their code; 2R has few names yet.
- An automatic comparison with the 93847 sources (literal constants, record offsets, call and assert counts) was
  tried as a first pass. Retail's link-time inlining made it too noisy to judge by, so only reading counts here.
- The D2R tables used are Iblis-Resurrected's `data/excel/`: 3.4's, per that repo's docs/TABLES_3_4.md.
- Nothing was run: there were no Wine or game files in the session, and no replays were run. Findings 1-4 are from the
  code; none was checked in play.

## Suggested next steps (one PR each)

1. Psychic Ward's events 40 and 37.
2. Echoing Strike's calc1 on its blades (and the close-target spread).
3. Client start 59 as 3.4's: cltcalc1 as the rate, through client start 28's function.
4. Trace where missile data +0x30 is set for Miasma Chains and Miasma Bolt, then port hit 41's jump (`0x1403F9E60`).
5. Read the "not read" rows, verified-source ports first by gameplay weight: events 34-36, 38 and 39; server do 159,
   162 and 165; then the client functions.

## Cast ids (survey, 2026-12-14)

3.4 keeps a cast id at unit +0x12c, handed out from a game counter (+0x16c); about 80 functions write it, damage
carries it (+0x12c), and state lists record it as stat 202 (modifierlist_castid). The only Warlock behaviour found to
depend on it is Health Link's once-per-cast sharing, ported in 0266 without cast ids (keyed on the attacker within the
frame, which is what 3.4's read of the attacker's current id amounts to). Echoing Strike's fresh id per blade (Param12)
changes nothing in the engine, where every missile hits on its own. No general "one hit per cast" rule was found.
