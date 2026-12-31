# Mob classes and zone autobalance

*For zone builders and admins: how to tune `lib/cfg/mob_classes.xml`, turn on zone autobalance and
assign roles to mobs.*

A **mob class** is a table the engine uses to recalculate a mob's parameters for a given level and
number of remorts: base stats, savings, resistances, combat stats, skills, spell charges and feats.
Which table a mob is calculated by is decided by its **roles** (tank, healer, boss and so on), set in
medit.

The tables live in `cfg/mob_classes.xml`, with the Vedun scheme next to it in
`cfg/mob_classes.scheme`. The Russian class names are in `cfg/messages/ru/entity_names.xml` (the
`<mob_classes>` section); `mob_classes.xml` holds only the English name of a class.

---

## 1. Where classes apply

The class recalculation works in two places, and works differently in each:

| Where | When it is recalculated | What is touched |
|---|---|---|
| **Dungeon** (zone number 30000 and up) | by the `пересчитатьзону` command, the DG field `%world.recalczone(...)%` or Lua `zone:recalc` | everything, exactly by the table; skills and spells are wiped first; plus hard-coded changes (§5) |
| **Regular zone with autobalance** | by itself, when the world loads and on every edit that makes the copies stale (§6.4) | only the groups in `<regular_zone_groups>`, in their mode; nothing is wiped |
| Regular zone without autobalance | never | nothing: the mob stays as its author wrote it |

In a regular zone the mob prototype itself is **not changed**: a balanced copy is kept in memory next
to it, and loaded mobs are made from that copy (see §6).

---

## 2. How a mob gets its class

### 2.1. Roles

Roles are set in medit, item **"Р) Роли моба"** (mob roles): the menu lists the roles, and a number
toggles a role. A mob can have several roles. A role is named by its class's token — the same in
medit, `stat`, `liblist`, the DG field `%mob.role%` and Lua `ch.roles`:

| Role = class (`<mobclass id>`) | `<name eng>` | Russian class name (entity_names.xml) |
|---|---|---|
| `kBoss` | Boss | босс |
| `kTrash` | Trash | треш |
| `kTank` | Tank | танк |
| `kMeleeDmg` | MeleeDmg | физ.дамаг |
| `kArcher` | Archer | лучник |
| `kRogue` | Rogue | разбойник |
| `kMageDmg` | MageDmg | маг.дамаг |
| `kMageBuff` | MageBuff | маг.ассист |
| `kHealer` | Healer | хилер |
| `kFighterMage` | FighterMage | боец-маг |
| `kMageFighter` | MageFighter | маг-боец |
| — (no role): `kUndefined` | Undefined | не.определён |

`show mobclass` looks a class up by its Russian name ("физ.дамаг", "разбойник") or by the English
one (`MeleeDmg`, `Rogue`).

Some roles are set automatically:

* in medit, turning on the "игн.строй" flag (`kIgnoresFormation`) gives the mob the `kRogue` role;
* in a dungeon, a mob with the backstab skill (`kBackstab`) gets the `kRogue` role;
* a mob with no roles at all is calculated by the `kTrash` class. In a dungeon the `kTrash` role is
  actually set on it; in a regular zone the mob's roles are not touched, and `kTrash` is only used
  for the calculation.

### 2.2. Several roles: the best value

With several roles, each parameter takes the **best value over all roles**: stats, resistances,
combat stats, skill share and charges take the highest; savings take the lowest (for a saving, lower
is better). A feat is given if any role gives it. A parameter that no class of the mob's roles sets
stays as the mob has it.

### 2.3. The fallback class `kUndefined`

A role is calculated by its own class only if that class is in the file and enabled
(`mode="kEnabled"`). A class with `kDisabled` or `kTesting`, or one that failed to load because of
an error, is replaced by the fallback `kUndefined`. If that is missing too, the role is not
calculated at all. A mob none of whose roles found a class is left completely untouched, and the
recalculation writes one line per zone to the error log:

```
Mob class recalc: zone 123, 4 mob(s) left unchanged, no available mob class for roles kTank (mobs 12301, 12305, ...).
```

### 2.4. The boss

The `kBoss` role is more than a table. A mob with this role gets `boss_add_remorts` extra remorts
(in a dungeon and in a regular zone alike), and in an autobalanced zone a boss always takes the top
of the zone's remort range (§6.2).

---

## 3. The parameter formula

Every parameter except skills and feats (that is, `stat`, `saving`, `resistance`, `param`, `spell`,
`other_spells`) is calculated by one formula. For a mob of level **L** with **R** remorts, with
`T` = `low_level_threshold`:

```
low  = min(L, T) - 1
high = max(0, L - T)

value = base
      + low_level_increment  * low
      + high_level_increment * high
      + R * (remort_increment + low_level_remort_increment * low + high_level_remort_increment * high)
```

At level 1 with no remorts this is exactly `base`. Levels 2 to `T` add `low_level_increment` each,
levels above `T` add `high_level_increment`. A remort adds `remort_increment`, plus
`low_level_remort_increment` for every "low" level and `high_level_remort_increment` for every
"high" one.

Then, in order:

1. **Rounding.** Base stats (`<base_stats>`) round down, as for players; everything else rounds to
   nearest (halves away from zero). Fractions such as 0.7 are taken as written.
2. **Deviation** (`deviation`, `deviation_type`) — random, rolled anew on every recalculation
   (§4.5).
3. **The class cap** `max`, if set: the value is no higher than it.
4. **Mob limits**: the value is clipped to what the field allows (for example stats 1–100, MR/PR/AR
   0–100, spell charges 0–200, remorts 0–150).

### 3.1. A worked example from the shipped file

A tank (`kTank`) at level 30 with 10 remorts, `low_level_threshold` = 25. Then `low` = 24,
`high` = 5.

```xml
<stat id="kStr" base="23" remort_increment="1.4" max="75"/>
<param id="kHitPoints" base="60" low_level_increment="60" high_level_increment="60"
       remort_increment="2" low_level_remort_increment="2" high_level_remort_increment="2"/>
<param id="kDamNoDice" base="0.133" low_level_increment="0.133" high_level_increment="0.133"
       remort_increment="0.017" low_level_remort_increment="0.017" high_level_remort_increment="0.017"/>
```

| Parameter | Calculation | Result |
|---|---|---|
| strength `kStr` | 23 + 10 · 1.4 = 37 (down), no higher than 75 | **37** |
| hit points `kHitPoints` | 60 + 60·24 + 60·5 = 1800; 10 · (2 + 2·24 + 2·5) = 600 | **2400** |
| damage dice `kDamNoDice` | 0.133 · 30 = 3.99; 10 · 0.017 · 30 = 5.1; 9.09 | **9** |
| charges of other spells `other_spells` | 0.1 · 30 = 3; 10 · 0.013 · 30 = 3.9; 6.9 | **7** |
| parry skill (`cap_percent="100"`) | cap (80 + 5·10) · 30 / 30 = 130; 100 % | **130** |
| air magic (`cap_percent="50"`) | 50 % of 130 | **65** |
| feats (`min_level="130"`) | effective level 30 + 10 · 1 = 40 < 130 | **none** |

Experience for the mob (`kExp`, dungeons only) at player level 30 with no remorts:
3333.333 · 30 = 99 999.99, rounded to **100 000**.

### 3.2. Effective level

A mob's **effective level** = level + remorts · `remort_weight_in_levels` (the product rounded to a
whole number). It is what the mob gets its feats by (`<feats min_level>`), and what its skills and
defences are calculated by in combat (backstab, kick, bash, critical hit, dodge and so on) — a player
uses their real level for this. Without remorts a balanced mob, whose level is capped at 30 (§6.2),
would weaken along with its level; the zone's remorts keep its strength.

---

## 4. File reference

The root `<mob_classes>` holds three settings sections and one `<mobclass>` per class:

```xml
<mob_classes>
    <global_vars> ... </global_vars>
    <regular_zone_groups> ... </regular_zone_groups>
    <cleaning_rules> ... </cleaning_rules>
    <mobclass id="kUndefined" mode="kEnabled"> ... </mobclass>
    <mobclass id="kBoss" mode="kEnabled"> ... </mobclass>
    ...
</mob_classes>
```

### 4.1. `<global_vars>` — general recalculation settings

Each value is a separate tag with a `val` attribute:

```xml
<global_vars>
    <low_level_threshold val="25"/>
    <remorts_per_dungeon_difficulty val="1"/>
    <boss_add_remorts val="1"/>
    <remort_weight_in_levels val="1"/>
</global_vars>
```

| Tag | Type, minimum | What it sets |
|---|---|---|
| `low_level_threshold` | integer, ≥ 1 | the last "low" level `T` of the formula: up to and including it parameters grow by `low_level_*`, above it by `high_level_*` |
| `remorts_per_dungeon_difficulty` | integer, ≥ 0 | how many remorts one step of dungeon difficulty adds |
| `boss_add_remorts` | integer, ≥ 0 | how many extra remorts a mob with the `kBoss` role gets |
| `remort_weight_in_levels` | decimal, ≥ 0 | how many levels one remort is worth in the effective level |

A missing tag or an unreadable value keeps the previous value and logs an error. A value below the
minimum is raised to the minimum. The old format (`<global_vars lvl_per_difficulty=... boss_add_lvl=...>`,
the tags `lvl_per_dungeon_difficulty`, `boss_add_lvl`) is no longer read, and that is logged too.

### 4.2. `<regular_zone_groups>` — what to touch in a regular zone

The list of groups the recalculation changes in an autobalanced zone. A group is the `<mobclass>`
section with the same name.

```xml
<regular_zone_groups>
    <group id="base_stats"/>
    <group id="resistances" mode="floor"/>
    <group id="skills" mode="exact"/>
    <group id="spells" mode="floor"/>
    <group id="heal_efficiency"/>
</regular_zone_groups>
```

| Attribute | Values |
|---|---|
| `id` | `base_stats`, `savings`, `resistances`, `npc_resistances`, `combat_stats`, `skills`, `spells`, `feats`, `heal_efficiency` |
| `mode` | `floor` (default) — **no worse than the table**: the mob's own value stays if it is better; `exact` — **exactly by the table** (with deviation) |

* A group not in the list is not touched in a regular zone at all.
* Without the section, no group is touched in a regular zone.
* An unknown group or mode skips that group and logs it (a typo in the mode does not silently become
  `floor`).
* The section has no effect in dungeons: there every group is recalculated, exactly by the table.

How the mode works for each group:

| Group | `floor` | `exact` |
|---|---|---|
| `base_stats` | sets the table value if it is above the mob's inborn stat | sets the table value |
| `savings` | sets it if the table gives a lower (better) saving than the current one | sets the table value |
| `resistances`, `npc_resistances`, `combat_stats`, `heal_efficiency` | sets it if the table gives more | sets the table value |
| `skills` | only raises | sets the table value (may lower the author's skill) |
| `spells` | only raises the number of charges | sets the table's charges (may lower them) |
| `feats` | only adds | only adds |

In any mode **nothing is removed** in a regular zone: the author's skills, spells and feats stay
(except what the cleaning rules remove, §4.3). The experience for the mob (`kExp`) never changes in a
regular zone, even with `combat_stats` on.

### 4.3. `<cleaning_rules>` — cleaning rules

Once skills and spells are recalculated, the rules remove combinations that are too strong.

```xml
<cleaning_rules>
    <everywhere>
    </everywhere>
    <dungeon>
        <!-- long hold: 7 rounds held is certain death -->
        <rule remove_spells="kPowerHold"/>
        <!-- other stuns on top of hold are too much -->
        <rule if_spell="kHold|kMassHold" remove_skills="kHammer|kOverwhelm|kChopoff|kBash"/>
        <!-- other heals on top of group heal are too much -->
        <rule if_spell="kGroupHeal" remove_spells="kGreatHeal|kHeal|kCureCritic|kCureLight"/>
        <rule cap_skills="kPunctual" val="10"/>
    </dungeon>
    <regular_zone>
    </regular_zone>
</cleaning_rules>
```

(The comments in the shipped file are in Russian; they are translated here.)

A dungeon mob gets the `<everywhere>` rules, then `<dungeon>`; a regular-zone mob gets
`<everywhere>`, then `<regular_zone>`. Rules run in order, and each one sees the mob as the previous
ones left it.

| `<rule>` attribute | What it does |
|---|---|
| `if_skill` | condition: the mob has at least one of the listed skills |
| `if_spell` | condition: the mob has charges of at least one of the listed spells |
| `remove_skills` | remove skills |
| `remove_spells` | remove spells |
| `cap_skills` + `val` | lower skills to `val` (never raises) |

Lists are separated with `|`. If both conditions are given, both must hold; with no condition the
rule always fires. A rule with no action, `cap_skills` without a valid `val`, and a rule with an
unknown skill or spell name are skipped, and the error is logged.

### 4.4. `<mobclass>` — a class

```xml
<mobclass id="kTank" mode="kEnabled">
    <name eng="Tank"/>
    <base_stats> ... </base_stats>
    <savings> ... </savings>
    <skills own_min_percent="100"> ... </skills>
    <spells> ... </spells>
    <resistances> ... </resistances>
    <npc_resistances> ... </npc_resistances>
    <combat_stats> ... </combat_stats>
    <heal_efficiency base="-323.08" low_level_increment="38.4615" high_level_increment="80"/>
    <feats> ... </feats>
</mobclass>
```

| Attribute / tag | What it sets |
|---|---|
| `id` | the class, an `EMobClass` token (`kUndefined`, `kBoss`, `kTrash`, `kTank`, …); read-only in Vedun |
| `mode` | `kEnabled` — in use; `kDisabled`, `kTesting` — not used, the role falls back to `kUndefined` |
| `<name eng>` | the English name (for `show mobclass` and admins); the Russian one is in `entity_names.xml` |

Any section may be left out: then the class does not set that group, and the mob keeps its own (unless
another role sets it). One `<mobclass>` per class: a duplicate keeps Vedun from saving the file.

In the shipped file all classes are identical in savings, resistances, combat stats, spell charges
and feats; they differ in base stats and skills.

### 4.5. Parameter attributes

The same for `<stat>`, `<saving>`, `<resistance>`, `<param>`, `<spell>` and `<other_spells>`:

| Attribute | Required | What it sets |
|---|---|---|
| `id` | yes (except `other_spells`) | which parameter |
| `base` | yes | the value at level 1 with no remorts |
| `low_level_increment` | no (0) | gain per level up to and including `low_level_threshold` |
| `high_level_increment` | no (0) | gain per level above `low_level_threshold` |
| `remort_increment` | no (0) | gain per remort |
| `low_level_remort_increment` | no (0) | gain per remort for every "low" level |
| `high_level_remort_increment` | no (0) | gain per remort for every "high" level |
| `deviation_type` | no (0) | `0` — a random whole number from `-deviation` to `+deviation` is added; `1` — the value is multiplied by a random percentage from `100 - deviation` to `100 + deviation` |
| `deviation` | no (0) | the size of the deviation; read as a whole number, the fraction is dropped |
| `max` | no | the cap: with deviation the value is no higher than it |

Any other attribute is an error, and the class does not load. That way old names (`low_increment`,
`threshold_mort`, `increment`) are not silently read as zeros.

### 4.6. Stats, savings, resistances

| Section | Tag | `id` | Note |
|---|---|---|---|
| `<base_stats>` | `<stat>` | `kStr`, `kDex`, `kCon`, `kWis`, `kInt`, `kCha` | rounds down; result 1–100 |
| `<savings>` | `<saving>` | `kReflex`, `kWill`, `kStability`, `kCritical` | the mob's **total** saving (lower is better): the engine picks the modifier so that the full saving equals the table value |
| `<resistances>` | `<resistance>` | `kFire`, `kAir`, `kWater`, `kEarth`, `kVitality`, `kMind`, `kImmunity`, `kDark` | result −100…100 |
| `<npc_resistances>` | `<resistance>` | `kMagicResist`, `kPhysicResist`, `kAffectResist` (MR, PR, AR) | result 0–100; these three in `<resistances>` are an error |

### 4.7. `<combat_stats>` — combat stats

| `id` | What it is on the mob |
|---|---|
| `kArmour` | armour (0–100) |
| `kAbsorb` | absorb |
| `kDamNoDice`, `kDamSizeDice` | number and size of the hit dice (at least 1). For a breathing mob (fire, gas, frost, acid or lightning breath flags) both are cut to 80 % |
| `kHitroll`, `kDamroll` | hitroll and damroll |
| `kLuck` | luck |
| `kInitiative` | initiative |
| `kCastSuccess` | cast success |
| `kHitPoints` | the hit-point bonus — the number after the HP dice in medit (`XdY+N`); the HP dice themselves are not touched by the recalculation |
| `kSize` | size |
| `kExp` | experience for the mob — **dungeons only**, calculated by the **player's** level and remorts (the recalculation parameters with difficulty, without the boss bonus and without the level-15 floor) |
| `kLikesWork` | how readily the mob uses its skills in combat (`like_work`, 0–100): it decides, for example, whether it parries or blocks with a shield |
| `kPhysDamage`, `kSpellPower` | percentage bonus to physical damage and spell power |

The old name of luck, `kMorale`, is no longer read.

#### `<heal_efficiency>` — incoming heal efficiency

How much of a heal reaches the mob, in percent (issue #4486). A player has 100 %; the mob's value is
the formula of the element itself (the attributes of §4.5, no `id`), never below 100 % and not above
10 000 %. Affects add to it through the `kHealEfficiency` apply: lacerations take 50 points off.
It scales spell heals (overheal included), first aid and bandaging, not natural regeneration.

The shipped file gives every class the same curve: 100 % up to level 12 (the formula is below 100 %
there), 600 % at level 25 and 1000 % at level 30. High-level mobs have an order of magnitude more hit
points than players and are healed by one caster against a whole group, so their heals are scaled the
same way instead of an inflated `kLifeMagic`.

The group is in `<regular_zone_groups>` (`floor`), so autobalanced zones get it too; a zone without
autobalance keeps 100 %. Gods see the value in `stat` ("Исцеление"); players do not see it.

### 4.8. `<skills>` — skills

A skill is set not as a number but as a **share of the skill cap** at the mob's level and remorts.
The cap is the player's one, without the wisdom correction (the `<skill_cap>` block of
`cfg/skills.xml`, now `start="80" remort_increment="5" full_level="30"`):

```
cap   = (80 + 5 * R) * min(L, 30) / 30
skill = cap * cap_percent / 100      (to nearest, no higher than the skill's own cap)
```

```xml
<skills own_min_percent="100">
    <skill id="kParry" cap_percent="100"/>
    <skill id="kAirMagic" cap_percent="50"/>
</skills>
```

| Attribute | Where | What it sets |
|---|---|---|
| `cap_percent` | `<skill>`, required | the share of the cap, in percent |
| `deviation` | `<skill>` | deviation in **percentage points**: `cap_percent="70" deviation="5"` means 65 to 75 % |
| `other_cap_percent` | `<skills>` | the share for skills the mob has but the class does not list. Without it such skills stay as the author gave them in a regular zone, and are wiped in a dungeon |
| `other_deviation` | `<skills>` | deviation of `other_cap_percent` in percentage points (an error without `other_cap_percent`) |
| `own_min_percent` | `<skills>` | a floor for skills the mob had before the recalculation **that the class does not list**: a weak one is raised to this share, a strong one is left alone |

Worth knowing:

* A skill listed in the class is given to **every mob with that role**, even one that did not have
  it (in dungeons, and in regular zones with the `skills` group).
* `own_min_percent` works in any mode, `exact` and dungeons included, and is applied **after**
  `other_cap_percent`. It leaves the class's listed skills alone: they follow `cap_percent` in the
  group's mode (`exact` sets it, `floor` keeps the mob's own value if higher). With the shipped `exact`, a tank that had air magic gets it at 50 % of the
  cap, as in the table. A skill of the mob's own that the table does not list is raised to the floor;
  in a dungeon such skills survive the wipe. In the shipped file `own_min_percent="100"` is set on every
  class except `kUndefined` and `kTrash`.
* The old `<skill id="kUndefined" .../>` line for "other skills" is no longer read; `other_cap_percent`
  replaced it.

### 4.9. `<spells>` — spell charges

```xml
<spells>
    <other_spells base="0.1" low_level_increment="0.1" high_level_increment="0.1"
                  remort_increment="0.013" low_level_remort_increment="0.013" high_level_remort_increment="0.013"/>
</spells>
```

* `<spell id="...">` — charges of a particular spell by the §3 formula. As with skills, every mob of
  the role gets a spell listed in the class; zero charges are not set.
* `<other_spells>` (at most one, no `id`) — charges for spells the mob has but the class does not
  list. Without it such spells stay as the author gave them in a regular zone, and are wiped in a
  dungeon.
* The old `<spell id="kUndefined" .../>` line is no longer read; `<other_spells>` replaced it.

In the shipped file no class has a `<spell>`: all of a mob's spells get charges by `other_spells`
(3 at level 30 with no remorts).

### 4.10. `<feats>` — feats

```xml
<feats>
    <feat id="kBerserker" min_level="130"/>
</feats>
```

`min_level` is the **effective** level (§3.2) from which the mob gets the feat. If the effective
level is lower, the feat is removed in a dungeon (only feats listed in the role classes — the mob's
other feats are not touched), and never removed in a regular zone. The old threshold
`threshold_mort` (in remorts) is no longer read.

In the shipped file every feat has `min_level="130"`: a balanced mob (level 30 at most) needs at
least 100 remorts for them.

---

## 5. Dungeons and regular zones: exactly what changes

| | Dungeon | Regular zone with autobalance |
|---|---|---|
| What is changed | the mob prototypes of the dungeon copy, in place | a balanced copy; the prototype is not touched |
| Level | for **all** mobs of the zone — the level from the recalculation parameters, but no lower than 15 | the prototype's level, but no higher than 30 |
| Remorts | from the parameters + difficulty · `remorts_per_dungeon_difficulty` (+ `boss_add_remorts` for a boss) | the prototype's remorts, moved into the zone's range; a boss — the top of the range + `boss_add_remorts` |
| Groups | all, exactly by the table | only those in `<regular_zone_groups>`, in their mode |
| Skills and spells | all wiped first | nothing wiped |
| Feats below `min_level` | removed | kept |
| Experience `kExp` | set | not touched |
| Roles | `kRogue` for backstab, `kTrash` for no roles — set on the mob | not touched |
| Cleaning rules | `<everywhere>` + `<dungeon>` | `<everywhere>` + `<regular_zone>` |
| Hard-coded changes | yes (below) | none |

**Hard-coded changes — dungeons only**, before the table recalculation:

* one attack per round (`extra_attack` = 1), a large `MaxFactor` (100);
* the shield affects are removed: `kFireShield`, `kIceShield`, `kAirShield`, `kMagicGlass`,
  `kGodsShield`;
* the flags `kNotKillPunctual`, `kNoBash`, `kNoBattleExp`, `kNoBlind`, `kNoFight`, `kNoHammer`,
  `kNoHold`, `kNoOverwhelm`, `kNoSilence`, `kNoUndercut`, `kAware`, `kProtect` are removed;
* armour, absorb and initiative are reset to zero (the class then sets them);
* the `kRogue` role for a mob with backstab, `kTrash` for a mob with no roles.

**Never touched in a regular zone**, whatever the file says: flags, affects, number of attacks, HP
dice, roles, experience for the mob, and anything the author gave the mob beyond the table (skills,
spells and feats are not removed — except by the `<everywhere>`/`<regular_zone>` rules). Groups not
in `<regular_zone_groups>` stay as in the prototype.

With the shipped file, in a regular zone the following change: base stats, resistances and spell
charges (no worse than the table), skills (exactly by the table).

---

## 6. Zone autobalance

### 6.1. Turning it on

In zedit, in the zone menu:

```
J) Автобаланс мобов           : Нет
K) Перевоплощения автобаланса : 0..0
```

* **J** — "Recalculate the zone's mobs by class when they load (y/n)".
* **K** — the remort range: two numbers from 0 to 150, the second no less than the first.

On leaving zedit with save, the zone's balanced mob copies are recalculated at once. The zone header
goes to disk as usual, by saving the zone.

In a YAML world these are three keys in `zone.yaml` (written only when autobalance is on or the range
is not zero):

```yaml
autobalance: 1
autobalance_remort_min: 5
autobalance_remort_max: 10
```

A range outside 0–150 is clipped at load, with a `SYSERR` in the log. The zone has the same fields
(`autobalance`, `autobalance_remort_min`, `autobalance_remort_max`) in the Admin API; changing them
there also recalculates the copies. Autobalance, when on, shows in `show zones <number>`:
`Автобаланс мобов: перевоплощения 5..10`.

A dungeon copy does not inherit autobalance: it is always off there, even if the original zone has it
on — the dungeon's mobs are recalculated by the trigger.

### 6.2. How the copy is calculated

The copy is calculated **once per prototype**, not for every loaded mob:

* level — the prototype's level, but no higher than 30 (the last mortal player level);
* remorts — the prototype's remorts moved into the zone's range (below the bottom — the bottom,
  above the top — the top);
* a boss (`kBoss`) — always the top of the range, plus `boss_add_remorts`;
* no difficulty;
* the random deviation is rolled once too: all mobs of this vnum get the same numbers.

Everything a mob takes from its prototype — loading, affect restore, after-combat restore, spell
restore — it takes from the copy. Raised undead and other player allies always use the regular
prototype.

### 6.3. Manual balance: `kManualBalance`

The **"ручной баланс"** (manual balance) mob flag (`kManualBalance`, in the medit mob flags menu)
says "leave this mob alone". No copy is built for it, and it loads exactly as the prototype, even in
an autobalanced zone. The flag has no effect on the dungeon recalculation.

### 6.4. When copies are rebuilt

| Event | What is rebuilt |
|---|---|
| world load | all copies |
| `reload mobclasses` or a save in `vedun mobclass` | all copies |
| saving a mob in medit (and through the Admin API) | that mob's copy (or it is removed if the zone has no autobalance or the mob has `kManualBalance`) |
| changing autobalance or the range in zedit or the Admin API | the zone's mob copies |
| `reload zone <number> применить` (apply) | the zone's mob copies |
| `перебалансировать <zone>` | the zone's mob copies |

**Mobs already standing in the world do not change** — only those loaded afterwards are new. To
refresh them all at once there is a command:

```
перебалансировать <zone>        (English: rebalance <zone>)
```

It removes every mob of that zone wherever it is (except player charmies and followers),
recalculates the copies by the current table (with a fresh deviation roll) and resets the zone.
Players stay where they are. The command refuses a dungeon — that needs `пересчитатьзону`.

### 6.5. Dungeon recalculation

```
пересчитатьзону <zone> <remorts> <level> <difficulty>
```

In triggers the same is done by the DG field `%world.recalczone(zone,remorts,level,difficulty)%` and
Lua `zone:recalc(remort, level, difficulty)` (see
[LUA_SCRIPTS_FOR_BUILDERS_RU.md](LUA_SCRIPTS_FOR_BUILDERS_RU.md)). All four parameters are whole
numbers; remorts 0–150, level 1–100. The zone must be a dungeon (number 30000 and up), otherwise the
call refuses and the zone is not touched. The command has no English alias.

The recalculation sets the level on all of the zone's mobs, recalculates their prototypes, then
clears the zone's rooms and resets it, so the mobs already standing there are replaced with new ones.
Difficulty may be negative: it subtracts remorts, but not below zero.

Example: `пересчитатьзону 30001 10 30 2` — every mob of zone 30001 gets level 30 and
10 + 2 · 1 = 12 remorts, a boss 12 + 5 = 17; the experience for the mob is calculated by level 30 and
12 remorts.

---

## 7. Editing and checking

### 7.1. Vedun

```
vedun mobclass                    list of elements
vedun mobclass global_vars        general settings
vedun mobclass regular_zone_groups
vedun mobclass cleaning_rules
vedun mobclass kTank              a class by its token
```

The root sections and every `<mobclass>` are separate elements. Saving validates **the whole file**:
any error the loader would log (an unknown group or mode, a broken cleaning rule, an extra attribute,
MR in `<resistances>`, a duplicate class) gives `Vedun: save refused -- mob_classes: ...`, and the
file is not changed. A successful save reloads the table at once and rebuilds all balanced copies.
Access to the set is `mobclass` in the god's `<vedun list=...>` privilege (see
[VEDUN_RU.md](VEDUN_RU.md)).

Without Vedun the file is reloaded by `reload mobclasses`. Unlike Vedun, it does not check the file
first. If some class is broken, the file is applied **half-way**: the `global_vars`,
`regular_zone_groups` and `cleaning_rules` sections come from the new file, while all classes stay as
they were. The error log then has the line `mob_classes.xml перечитан наполовину: из-за сломанных
классов (...)`. At server start a broken class is simply not loaded, its roles fall back to
`kUndefined`, and the rest is applied; the log line is `mob_classes.xml применён не целиком: сломанные
классы (...)`.

### 7.2. What to look at

* `show mobclass <name>` — the class table, by the Russian name from `entity_names.xml` or the
  English one (`show mobclass танк`, `show mobclass Tank`). The columns `Base`, `LowLvl`, `HighLvl`,
  `Rem`, `LowLvlRem`, `HighLvlRem` are the formula attributes, `Grad` the deviation type (`add` or
  `mul%`), then `Deviation`, `Max`. Skills show `CapPercent` and `Deviation`, plus the
  `(other skills)` and `(own skills, at least)` rows.
* `stat <mob>` (or `stat mob <name>`) on a **loaded** mob — its roles, level, remorts, stats,
  skills, charges. The prototype in medit shows what the author wrote, not the copy.
* `show zones <number>` — whether autobalance is on, and the range.
* The log: on world load and class reload — `Autobalance: N balanced mob prototypes.`; parse errors
  in the file go to the error log prefixed `mob_classes.xml:` or `Mob class parsing error`.

### 7.3. The converter

`tools/converter/convert_mob_classes.py` converts `mob_classes.xml` from the old formats to the
current one: the old formula (`low_increment`, `threshold_mort`, `* L / 30`), skills as a share of the
cap, `<npc_resistances>`, `other_cap_percent` / `<other_spells>`, `kMorale` → `kLuck`. Only needed by
someone who still has their own file in an old format; the shipped one is already converted.

```
tools/converter/convert_mob_classes.py <file> [-o <output>] [--decimals N]
```

---

## 8. Common mistakes

| What you see | Why |
|---|---|
| a mob in an autobalanced zone did not change | it was loaded before autobalance was turned on or before the table was edited; run `перебалансировать <zone>` |
| a mob never changes at all | it has the manual balance flag (`kManualBalance`), or its roles have no enabled class and there is no `kUndefined` (a line in the error log) |
| a class seems to have no effect, the mob is calculated "by default" | the class has `mode="kTesting"` or `kDisabled`, or it failed to load — the role fell back to `kUndefined` |
| all mobs of a role suddenly have new skills | the skill is listed in the class — every mob of the role gets it |
| after the recalculation the mob kept a skill of its own that the class does not list, at the full cap | the class has `own_min_percent="100"`, and the floor raised that skill |
| the experience for a mob in a regular zone does not change | `kExp` is recalculated only in dungeons |
| combat stats do not change in a regular zone | the `combat_stats` group is not in `<regular_zone_groups>` (it is not in the shipped file) |
| `deviation="0.5"` gives no spread | the deviation is read as a whole number, 0.5 becomes 0 |
| `пересчитатьзону` refuses | the zone is not a dungeon (number below 30000), does not exist, or the parameters are out of range |
| `перебалансировать` refuses | the zone is a dungeon |
| a class vanished after editing an old file | old attributes (`low_increment`, `threshold_mort`, `kUndefined` in skills or spells, `kMorale`) are errors; run the converter |
| `save refused` in Vedun | an error somewhere in the file, not necessarily in the element being edited: the whole file is validated |
| `show mobclass тать` says "Неизвестное название" (unknown name) | the lookup is by the Russian class names from `entity_names.xml` ("разбойник") or the English one (`Rogue`), not by the medit role names |

---

*This file is maintained by hand. The source of truth is the code
(`src/gameplay/classes/mob_classes_info.cpp`, `recalc_mob_params_by_vnum.cpp`, `mob_autobalance.cpp`,
`mob_cleaning_rules.cpp`) and the comments in `cfg/mob_classes.xml` and `cfg/mob_classes.scheme`.*
