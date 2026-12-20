-- Combat rules: what an attack does. The zone calls rules.attack for every
-- attack, by players and by creatures, and uses what it returns: whether
-- it hit, the damage, the pool it lands on and the time to the next attack.
--
-- Communities can rebalance combat here without rebuilding the server: the
-- numbers are at the top, the formulas below them. A zone reads this file
-- when it starts.
--
-- Sources (docs/SOURCES.md, docs/COMBAT.md): Prima's An Empire Divided
-- (2003), ch. 5 and the weapons appendix. The guide gives the rules in
-- words and the weapon and armour figures, but not the numbers behind
-- accuracy. Numbers marked "reconstructed" are ours, chosen to fit the
-- rules, and are the ones to tune.
--
-- What the zone passes (rules.attack(a)):
--   a.distance              metres between attacker and defender
--   a.damage_multiplier     the command's (specials), 1 for the default attack
--   a.delay_multiplier      the command's, 1 for the default attack
--   a.pool                  "health", "action" or "mind" if the command names
--                           one, nil for the default attack
--   a.special               true for a special move, false for the default attack
--   a.accuracy_bonus        the special's to-hit modifier
--   a.cost_multipliers      { health, action, mind }: the special's HAM cost
--                           modifiers (x the weapon's costs)
--   a.effects               effect -> { chance, duration }: "knockdown",
--                           "posture_down", "posture_up", "stun", "dizzy",
--                           "blind", "intimidate"
--   a.attacker, a.defender  sides:
--     kind                  "player", "creature" or "object" (lairs, debris)
--     posture               "standing", "kneeling", "prone" or "other"
--     skill_mods            name -> value (players)
--     armor_rating          0 none, 1 light, 2 medium, 3 heavy
--     armor                 damage type -> effectiveness in percent
--     to_hit                creature to-hit in percent, if known
--     specials              creatures: their special attacks' names
--     worn                  players only: the armour they wear, a list of
--                           { kind, locations, armor_rating, effectiveness,
--                           special_effectiveness } (rules.wornArmor)
--   a.weapon:
--     group                 "pistol", "carbine", "rifle", "unarmed",
--                           "onehandmelee", "twohandmelee", "polearm",
--                           "flamethrower", "saber", "launcher"
--     min_damage, max_damage, damage_type ("energy", "kinetic", ...)
--     speed                 seconds per attack
--     zero_mod, mid_mod, max_mod   accuracy at point blank, ideal and max range
--     mid_range, max_range  metres
--     armor_piercing        0-3, the weapon's armour rating
--     health_cost, action_cost, mind_cost   the weapon's attack costs
--
-- What it returns: { hit, chance, damage, pool, location, delay, effects }
-- (location: the body part a hit on a player landed on, armor: the kind
-- of armour worn there or "none"; delay in
-- seconds; effects: a list of { name, duration } that landed).
-- rules.costs(a) returns the health, action and mind a special costs.

local rules = {}

-- Accuracy -------------------------------------------------------------------

-- Chance to hit with an accuracy modifier of 0, in percent. The target
-- window shows the modifier; the guide: "the higher the number, the
-- better" (p. 73). Reconstructed.
rules.BASE_TO_HIT = 50
-- Each point of accuracy modifier adds this much to the chance. Reconstructed.
rules.TO_HIT_PER_POINT = 1
-- Bounds on the chance to hit. Reconstructed.
rules.MIN_TO_HIT = 5
rules.MAX_TO_HIT = 95

-- Posture (p. 73): kneeling is a bonus to your accuracy, prone a
-- significant one; against a kneeling or prone target, ranged attackers
-- have a penalty, melee attackers a bonus. Sizes reconstructed.
rules.ATTACKER_POSTURE = { standing = 0, kneeling = 10, prone = 20, other = 0 }
rules.DEFENDER_POSTURE_RANGED = { standing = 0, kneeling = -10, prone = -20, other = 0 }
rules.DEFENDER_POSTURE_MELEE = { standing = 0, kneeling = 10, prone = 20, other = 0 }

-- Skill mods that add to accuracy, speed and defence, by weapon group.
-- The names are the ones in skills_skillmods (Novice Marksman: +10
-- pistol_accuracy, +5 pistol_speed; p. 145).
rules.ACCURACY_MODS = {
  pistol = { "pistol_accuracy", "ranged_accuracy" },
  carbine = { "carbine_accuracy", "ranged_accuracy" },
  rifle = { "rifle_accuracy", "ranged_accuracy" },
  launcher = { "ranged_accuracy" },
  flamethrower = { "ranged_accuracy" },
  unarmed = { "unarmed_accuracy", "melee_accuracy" },
  onehandmelee = { "onehandmelee_accuracy", "melee_accuracy" },
  twohandmelee = { "twohandmelee_accuracy", "melee_accuracy" },
  polearm = { "polearm_accuracy", "melee_accuracy" },
  saber = { "melee_accuracy" },
  thrown = { "thrown_accuracy" },
}
rules.SPEED_MODS = {
  pistol = { "pistol_speed", "ranged_speed" },
  carbine = { "carbine_speed", "ranged_speed" },
  rifle = { "rifle_speed", "ranged_speed" },
  launcher = { "ranged_speed" },
  flamethrower = { "ranged_speed" },
  unarmed = { "unarmed_speed", "melee_speed" },
  onehandmelee = { "onehandmelee_speed", "melee_speed" },
  twohandmelee = { "twohandmelee_speed", "melee_speed" },
  polearm = { "polearm_speed", "melee_speed" },
  saber = { "melee_speed" },
  thrown = { "thrown_speed" },
}
-- A weapon's own skill mods, by its template's name (weapon.kind): the
-- commando's heavy weapons and the flame thrower and acid rifle (skills_
-- skillmods: Novice Commando +10 heavy_flame_thrower_accuracy...). The
-- name gets _accuracy and _speed; they add to the group's.
rules.WEAPON_MODS = {
  rifle_flame_thrower = "heavy_flame_thrower",
  rifle_acid_beam = "heavy_rifle_acid",
  heavy_rocket_launcher = "heavy_rocket_launcher",
  heavy_particle_beam = "heavy_particle_beam",
  heavy_acid_beam = "heavy_acid_beam",
  heavy_lightning_beam = "heavy_lightning_beam",
  rifle_lightning = "heavy_rifle_lightning",
}
rules.RANGED_DEFENSE_MODS = { "ranged_defense" }
rules.MELEE_DEFENSE_MODS = { "melee_defense" }

rules.RANGED = { pistol = true, carbine = true, rifle = true, launcher = true, flamethrower = true, thrown = true }

-- A weapon without range data (items made before the weapon data was
-- added) gets these, from the guide's typical weapon of the group
-- (pp. 390-393): the CDEF pistol, carbine and rifle, a melee weapon.
rules.DEFAULT_RANGES = {
  pistol = { mid_range = 15, max_range = 64 },
  carbine = { mid_range = 30, max_range = 64 },
  rifle = { mid_range = 50, max_range = 64 },
  launcher = { mid_range = 50, max_range = 64 },
  flamethrower = { mid_range = 10, max_range = 20 },
  thrown = { mid_range = 15, max_range = 32 },
  melee = { mid_range = 3, max_range = 5 },
}

-- Distances are measured between centres; the client measures about this
-- much less, for the bodies (target window, docs/COMBAT.md: the CDEF's
-- range curve shows 2 m further out, and the target stays in range 2 m
-- past the max range). Ranges and range modifiers use the same, so the
-- chance rolled matches the one shown.
rules.RANGE_ALLOWANCE = 2

-- Damage ---------------------------------------------------------------------

-- Armour rating (p. 388): a weapon rated above the armour does 25% more
-- damage per level, below it 50% less per level (100 becomes 156 for two
-- levels above, 25 for two below).
rules.ARMOR_PIERCE_BONUS = 0.25
rules.ARMOR_PIERCE_PENALTY = 0.5

-- Where a default attack lands. The guide shows damage on one pool or
-- more (p. 85) but not how often each; reconstructed.
rules.POOL_WEIGHTS = { { "health", 50 }, { "action", 30 }, { "mind", 20 } }

-- A hit shows where it landed over the target ("+Body Hit+", a 2003-05
-- screenshot: swgemu.tafirehawk.com/ScreenShots/screenShot0028silverth):
-- the part hit on a player, else body for health, a leg for action, head
-- for mind. 0 turns it off. Client ids (combat_effects.stf, checked on the
-- VM): hit_body, hit_head, hit_larm, hit_rarm, hit_lleg, hit_rleg.
rules.HIT_FLY_TEXT = 1

-- Players' worn armour --------------------------------------------------------

-- A hit on a player lands on one part of the body, picked at random among
-- the parts of the pool it hits, and only the armour worn there protects
-- against it. Hits to the head take mind, to the body and arms health, to
-- the legs action (players' descriptions from the time; neither guide says
-- how hits are placed). Which parts belong to which pool, and that each is
-- as likely, are reconstructed. The zone names a piece's parts from the
-- slots it is worn in: head (hat), chest, bicep_l, bicep_r, bracer_l,
-- bracer_r, hands (gloves), legs, feet.
rules.HIT_LOCATIONS = {
  health = { "chest", "bicep_l", "bicep_r", "bracer_l", "bracer_r", "hands" },
  action = { "legs", "feet" },
  mind = { "head" },
}

-- Each kind of armour (An Empire Divided p. 394; transcribed in
-- mmoserverdb/reference/prima_ed/armor.csv): its generic effectiveness, the
-- percentage of damage it absorbs, and for each damage type a number that
-- replaces it (special protection) or 0 (no protection: a vulnerability).
-- A type not listed takes the generic value (the table's "+", p. 395). The
-- zone names a piece's kind by its folder in the client
-- (object/tangible/wearables/armor/<kind>/). Crafted armour carries its
-- own effectiveness (armor_effectiveness), which replaces the generic
-- value, and may carry a special effectiveness (armor_special_effectiveness),
-- which replaces the special protections.
rules.ARMOR_KINDS = {
  bone = { generic = 10, elemental_heat = 0, elemental_cold = 0, elemental_acid = 0, blast = 0, energy = 20, kinetic = 0, stun = 0 },
  chitin = { generic = 15, elemental_heat = 0, elemental_cold = 0, elemental_electrical = 0, kinetic = 25, stun = 0 },
  composite = { generic = 20, stun = 0 },
  mandalorian = { generic = 25, elemental_cold = 0, blast = 35, stun = 0 },
  marauder = { generic = 15, elemental_cold = 0, elemental_electrical = 0, kinetic = 25, stun = 0 },
  marine = { generic = 30, elemental_heat = 0, elemental_acid = 0, stun = 0 },
  padded = { generic = 15, elemental_heat = 0, elemental_acid = 0, blast = 25, stun = 0 },
  stormtrooper = { generic = 30, elemental_cold = 0, elemental_electrical = 0, stun = 0 },
  tantel = { generic = 10, elemental_electrical = 0, elemental_acid = 0, blast = 0, energy = 20, stun = 0 },
  ubese = { generic = 15, elemental_heat = 0, elemental_cold = 0, kinetic = 20, stun = 0 },
  zam = { generic = 10, elemental_heat = 20, elemental_acid = 0, blast = 5, energy = 0, stun = 0 },
}
-- Kinds the table does not list (bounty hunter, RIS, Ithorian, Kashyyykian,
-- ...): the generic value against everything but stun, as every kind in
-- the table. Reconstructed, until their figures are found.
rules.DEFAULT_ARMOR_KIND = { generic = 15, stun = 0 }
-- Encumbrance of armour nobody crafted (crafted armour carries its own,
-- armor_*_encumbrance). Each value lowers that pool's two secondary
-- attributes (Ham::setArmorEncumbrance). ESTIMATES, chosen 2026-12-13
-- because no source at hand gives them. A full composite suit is set so its
-- chest plate sits in the middle of the crafted composite chest's range
-- (150-250 health, 39-66 action, 15-25 mind); the other kinds weigh a share
-- of composite, heavier kinds more. Swap in real figures when found.
rules.ARMOR_SUIT_ENCUMBRANCE = { health = 650, action = 175, mind = 65 }
rules.ARMOR_WEIGHT = {
  bone = 0.35, padded = 0.45, tantel = 0.45, zam = 0.45,
  ubese = 0.55, nightsister = 0.55, singing_mountain_clan = 0.55,
  ithorian_defender = 0.55, ithorian_guardian = 0.55, ithorian_sentinel = 0.55,
  kashyyykian_black_mtn = 0.55, kashyyykian_ceremonial = 0.55, kashyyykian_hunting = 0.55,
  chitin = 0.65, marauder = 0.65, ris = 0.75,
  bounty_hunter = 0.9, stormtrooper = 0.9,
  composite = 1, marine = 1, mandalorian = 1.1,
}
rules.DEFAULT_ARMOR_WEIGHT = 0.55
-- The share of the suit's encumbrance each piece carries, by where it
-- protects (rules.HIT_LOCATIONS); the shares add up to 1.
rules.ARMOR_ENCUMBRANCE_SHARE = {
  chest = 0.30, legs = 0.20, head = 0.10,
  bicep_l = 0.075, bicep_r = 0.075, bracer_l = 0.05, bracer_r = 0.05,
  hands = 0.075, feet = 0.075,
}

-- Player-crafted armour is rated 1, light (p. 388); a piece without a
-- rating of its own gets this.
rules.WORN_ARMOR_RATING = 1

-- Commando's Ranged Damage Mitigation 1-3 (abilities; the zone passes the
-- highest as ranged_damage_mitigation): the % taken off damage from a
-- ranged weapon, after armour. ESTIMATES, 2026-12-13; no source at hand.
rules.RANGED_MITIGATION = { [1] = 10, [2] = 20, [3] = 30 }
-- Melee Damage Mitigation 1-3 (smuggler...), the same for melee hits.
-- ESTIMATES, 2026-12-14.
rules.MELEE_MITIGATION = { [1] = 10, [2] = 20, [3] = 30 }

-- A thrown grenade also hits everyone this close to its target (metres).
-- ESTIMATE, 2026-12-13.
rules.THROWN_BLAST_RADIUS = 5

-- Specials that need one weapon, by its template's name. The flame specials
-- need the flamethrower group (command_table); the acid ones have no group
-- of their own, so the acid rifle is named here.
rules.SPECIAL_WEAPONS = {
  fireacidsingle1 = { rifle_acid_beam = true },
  fireacidsingle2 = { rifle_acid_beam = true },
  fireacidcone1 = { rifle_acid_beam = true },
  fireacidcone2 = { rifle_acid_beam = true },
  firelightningsingle1 = { rifle_lightning = true },
  firelightningsingle2 = { rifle_lightning = true },
  firelightningcone1 = { rifle_lightning = true },
  firelightningcone2 = { rifle_lightning = true },
}

-- Specials that make the target bleed even without a wound (Bounty
-- Hunter's Bleeding Shot): the bleed per tick as a fraction of the hit's
-- damage, at least 1. ESTIMATE, 2026-12-14.
rules.SPECIAL_BLEEDS = { bleedingshot = 0.1 }

-- Hiding from creatures (scout's Mask Scent, ranger's Conceal): seconds it
-- lasts, plus seconds per point of mask_scent / camouflage. Rescue (ranger):
-- the % chance each creature on the ally turns on the ranger, plus 1 per
-- point of rescue. ESTIMATES, 2026-12-14.
rules.HIDE_SECONDS = 60
rules.HIDE_SECONDS_PER_POINT = 3
rules.RESCUE_CHANCE = 50

-- Specials -------------------------------------------------------------------

-- Each point of the defender's defence mod takes this much off the chance
-- of the matching effect (Knockdown Defense, Stun Defense...). Reconstructed.
rules.EFFECT_DEFENSE_PER_POINT = 1
rules.EFFECT_DEFENSE_MODS = {
  knockdown = { "knockdown_defense" },
  posture_down = { "posture_change_down_defense" },
  posture_up = { "posture_change_up_defense" },
  stun = { "stun_defense" },
  dizzy = { "dizzy_defense" },
  blind = { "blind_defense" },
  intimidate = { "intimidate_defense" },
}
-- An effect the table gives no duration for lasts this long, in seconds:
-- the table's usual duration.
rules.DEFAULT_EFFECT_DURATION = 30
-- A posture change the table gives no duration for: how long, in seconds,
-- a creature stays down before it gets up. Players get up themselves.
-- Reconstructed.
rules.POSTURE_EFFECT_DURATION = 5
rules.POSTURE_EFFECTS = { knockdown = true, posture_down = true, posture_up = true }
-- What a special costs with a weapon that has no attack costs: bare hands
-- (the server's default weapon has no attributes). The guide's only
-- unarmed weapon, the vibroknuckler (p. 390), stands in. Reconstructed.
rules.DEFAULT_ATTACK_COSTS = {
  unarmed = { health = 15, action = 25, mind = 15 },
}
-- The order effects are tried in (the posture changes first).
rules.EFFECT_ORDER = { "knockdown", "posture_down", "posture_up", "stun", "dizzy", "blind", "intimidate" }

-- Brawler moves: Intimidate, Warcry, Taunt -------------------------------------

-- An intimidated creature is easier to hit (p. 47 of the 2004 guide); how
-- much easier is reconstructed. Added to the attacker's to-hit.
rules.DEFENDER_STATE_MODS = { intimidated = 10, stunned = 10, blinded = 10 }
-- Each move: what it does ("intimidate" or "taunt"), its chance in percent
-- (Intimidate's is the command table's intimidate_chance, 25 and 40), the
-- attacker's skill mod that adds to it and the defender's that takes from
-- it, and its reach: range to the target, or radius around the attacker for
-- Warcry, which intimidates every enemy around. The guide describes none of
-- the three moves; Warcry's and Taunt's chances and reaches are
-- reconstructed, Intimidate's 15 m is the command table's.
rules.MOVES = {
  intimidate1 = { kind = "intimidate", chance = 25, mod = "intimidate", defense = "intimidate_defense", range = 15 },
  intimidate2 = { kind = "intimidate", chance = 40, mod = "intimidate", defense = "intimidate_defense", range = 15 },
  warcry1 = { kind = "intimidate", chance = 25, mod = "warcry", defense = "intimidate_defense", radius = 15 },
  warcry2 = { kind = "intimidate", chance = 40, mod = "warcry", defense = "intimidate_defense", radius = 20 },
  taunt = { kind = "taunt", chance = 50, mod = "taunt", range = 15 },
}
-- How long an intimidation lasts, in seconds (the effects' usual duration).
rules.INTIMIDATE_DURATION = 30
-- No move is certain, nor hopeless. Reconstructed.
rules.MIN_MOVE_CHANCE = 5
rules.MAX_MOVE_CHANCE = 95


-- Self buffs: Berserk and Center of Being -------------------------------------

-- Berserk: to hit, speed and damage up, defence down (p. 46 of the 2004
-- guide; states, p. 84). Its strength is the level's own plus the brawler's
-- berserk skill mod (Master Brawler +20); duration in seconds. The guide
-- gives no numbers: all reconstructed.
rules.BERSERK = {
  berserk1 = { strength = 10, duration = 20 },
  berserk2 = { strength = 20, duration = 30 },
}
-- Per point of strength: to-hit gained, to-hit attackers gain against the
-- berserker, damage added (fraction) and attack time taken off (fraction).
rules.BERSERK_TO_HIT = 1
rules.BERSERK_DEFENSE_PENALTY = 1
rules.BERSERK_DAMAGE = 0.01
rules.BERSERK_SPEED = 0.01
-- Center of Being: defence up while fighting bare-handed or with a melee
-- weapon. Its strength is the <group>_center_of_being_efficacy mod of the
-- weapon held, its duration the center_of_being_duration_<group> mod times
-- this many seconds. Not in the guide; the duration scale and the defence
-- per point are reconstructed.
rules.CENTER_OF_BEING_GROUPS = { unarmed = true, onehandmelee = true, twohandmelee = true, polearm = true }
rules.CENTER_OF_BEING_SECONDS_PER_POINT = 3
rules.CENTER_OF_BEING_DEFENSE = 1

-- States (p. 84) --------------------------------------------------------------

-- The guide's states in words: stunned, "defense down"; blinded, "offense
-- and defense down" (so the defender's mods above, and this for the
-- attacker); dizzy, "may fall when changing posture". How much is
-- reconstructed.
rules.ATTACKER_STATE_MODS = { blinded = -20 }
-- A dizzy creature that stands up or kneels falls (is knocked down) with
-- this chance in percent, less its dizzy_defense mod. Reconstructed.
rules.DIZZY_FALL_CHANCE = 50

-- Aim (Marksman): "aiming: bonus to hit on the next attack" (p. 84). The
-- bonus is AIM_BONUS plus the aim skill mods (Marksman's support boxes
-- +10, +10, +5, +5 aim; Rifleman +15 rifle_aim per box...); it lasts until
-- the next attack, or AIM_DURATION seconds. Ranged weapons only. The sizes
-- are reconstructed.
rules.AIM_BONUS = 10
rules.AIM_DURATION = 10
rules.AIM_MODS = { pistol = "pistol_aim", carbine = "carbine_aim", rifle = "rifle_aim" }

-- Take Cover (Marksman): "taking cover: defense up" (p. 84). The marksman
-- kneels; while not standing, ranged attackers take TAKE_COVER_DEFENSE plus
-- the take_cover mod (Rifleman's speed boxes +20 each, Bothans +10) off
-- their to-hit, for TAKE_COVER_DURATION seconds. Reconstructed.
rules.TAKE_COVER_DEFENSE = 10
rules.TAKE_COVER_DURATION = 30

-- Prone: "you can't attack at point blank range" (p. 73). Point blank is
-- this close, in metres between the bodies, with a ranged weapon; the
-- guide gives no distance: reconstructed.
rules.POINT_BLANK_RANGE = 5

-- Squad Leader. The commands reach the leader's group members within
-- SQUAD_RANGE metres (the leader too). Steady Aim gives each the aim bonus
-- (AIM_BONUS plus the leader's steadyaim mod, +10 at Offense II) for their
-- next attack or AIM_DURATION seconds; Volley Fire has each fire once at
-- the leader's target, the leader's volley mod (+10 at Offense IV) added
-- to their to-hit; Form Up clears dizzy and stun; Retreat sends them all
-- into a burst run. The passive group_melee_defense and
-- group_ranged_defense mods (Defense, Support boxes, master) add to the
-- melee and ranged defence of every member within range, the best of the
-- group's leaders counting. Players' accounts of the commands, no numbers;
-- the range is reconstructed.
rules.SQUAD_RANGE = 64

-- Creatures' special attacks, poison and disease --------------------------------

-- The creature tables name up to two special attacks for each creature
-- (both guides; the zone passes them as attacker.specials, from the
-- spec_atk_1 and spec_atk_2 attributes, "Stun Attack", "Mild Poison"...).
-- A creature uses one on CREATURE_SPECIAL_CHANCE percent of its attacks;
-- on a hit, its effect lands with CREATURE_EFFECT_CHANCE percent less the
-- defender's defence mod (stun_defense...), as a player's special. Neither
-- guide gives either chance: reconstructed.
rules.CREATURE_SPECIAL_CHANCE = 25
rules.CREATURE_EFFECT_CHANCE = 50
rules.CREATURE_SPECIALS = {
  ["Stun"] = { effect = "stun" },
  ["Dizzy"] = { effect = "dizzy" },
  ["Blind"] = { effect = "blind" },
  ["Intimidation"] = { effect = "intimidate" },
  ["Knockdown"] = { effect = "knockdown" },
  ["Posture Down"] = { effect = "posture_down" },
  ["Mild Poison"] = { dot = "poison", strength = 10 },
  ["Medium Poison"] = { dot = "poison", strength = 25 },
  ["Strong Poison"] = { dot = "poison", strength = 50 },
  ["Mild Disease"] = { dot = "disease", strength = 10 },
  ["Medium Disease"] = { dot = "disease", strength = 25 },
  ["Strong Disease"] = { dot = "disease", strength = 50 },
}
-- Poison and disease: damage over time (the strength each tick), like
-- bleeding. Poison drains health; disease wounds a pool at random (it
-- lowers the pool's maximum until a medic heals it). Neither guide
-- describes them beyond their names; all of this is reconstructed. A new
-- dose keeps the stronger and the longer. Both end at incapacitation or
-- death.
rules.DOTS = {
  poison = { pool = "health", interval = 5, duration = 60, wound = false },
  disease = { interval = 10, duration = 120, wound = true },
}

-- A hit wounds with the weapon's wound chance (p. 389: "Wound%"); a wound
-- lowers the pool's maximum until healed (p. 86). The guide gives no wound
-- size: a tenth of the damage, at least 1. Reconstructed.
rules.WOUND_FRACTION = 0.1
-- The wound chance of a weapon without one, by group, in percent: bare
-- hands use the vibroknuckler's 8% (p. 390). Reconstructed.
rules.DEFAULT_WOUND_CHANCE = { unarmed = 8 }
-- Battle fatigue is gained through combat; it does not affect combat but
-- hampers the healing of wounds (p. 86). The guide gives no rate: each hit
-- taken adds FATIGUE_PER_HIT (a quarter: four hits make 1, out of 1000)
-- times FATIGUE_MODIFIER. The server keeps the fractions. Reconstructed;
-- FATIGUE_MODIFIER is the knob for a server that wants it faster (2) or
-- slower (0.5), 0 turns it off.
rules.FATIGUE_PER_HIT = 0.25
rules.FATIGUE_MODIFIER = 1
-- Every wound makes the wounded pool bleed ("All moves that cause Health,
-- Action, or Mind wounds also cause bleeding to the affected stat", p. 75).
-- Bleeding slowly drains the pool until it is cured or runs its course,
-- and can incapacitate (p. 85). The guide gives no amounts: every
-- BLEED_INTERVAL seconds for BLEED_DURATION seconds the pool loses
-- BLEED_FRACTION of the wound, at least 1. Reconstructed.
rules.BLEED_FRACTION = 0.5
rules.BLEED_INTERVAL = 5
rules.BLEED_DURATION = 30


-- Three incaps within any 10 minutes kill (p. 85).
rules.INCAP_WINDOW = 600     -- seconds
rules.INCAP_DEATH = 3        -- the incap in the window that kills
-- How long each incap in the window lasts, in seconds; past the end of the
-- list the last entry repeats. The guide's picture of the incap timer
-- (p. 85) reads 52 s, so it is not a fixed 30 s; how it grows is
-- reconstructed: the first incap is short, the next one longer.
rules.INCAP_TIMES = { 30, 60 }

-- Attack time ----------------------------------------------------------------

-- Each point of speed mod takes this fraction off the weapon's attack
-- time. Reconstructed.
rules.SPEED_PER_POINT = 0.01
-- No attack comes sooner than this, in seconds. Reconstructed.
rules.MIN_DELAY = 1.0
-- Attack time for a weapon without one, in seconds (the old fixed 2 s).
rules.DEFAULT_SPEED = 2.0

-- Formulas -------------------------------------------------------------------

local function sumMods(side, names)
  local total = 0
  local mods = side and side.skill_mods
  if mods and names then
    for _, name in ipairs(names) do
      total = total + (mods[name] or 0)
    end
  end
  return total
end

-- The weapon's own mod with the suffix ("_accuracy", "_speed"), as a list
-- for sumMods; nil if it has none.
function rules.weaponMods(weapon, suffix)
  local base = weapon and rules.WEAPON_MODS[weapon.kind or ""]
  if not base then
    return nil
  end
  return { base .. suffix }
end

function rules.isRanged(weapon)
  return weapon ~= nil and rules.RANGED[weapon.group] == true
end

-- The weapon's range data, with the group's defaults where it has none.
function rules.ranges(weapon)
  local defaults = rules.DEFAULT_RANGES[weapon.group] or rules.DEFAULT_RANGES.melee
  local mid = weapon.mid_range
  local max = weapon.max_range
  if not mid or mid <= 0 then mid = defaults.mid_range end
  if not max or max <= 0 then max = defaults.max_range end
  if max < mid then max = mid end
  return mid, max
end

-- Whether a target this far away can be attacked with the weapon.
function rules.inRange(weapon, distance)
  local _, max = rules.ranges(weapon)
  return distance <= max + rules.RANGE_ALLOWANCE
end

-- The weapon's accuracy modifier at a distance: from the point blank
-- modifier at 0 m to the ideal one at the ideal range, then to the max
-- one at the max range, in straight lines (p. 66). Beyond max range, the
-- max modifier.
function rules.rangeMod(weapon, distance)
  local zero = weapon.zero_mod or 0
  local mid = weapon.mid_mod or 0
  local max = weapon.max_mod or 0
  local midRange, maxRange = rules.ranges(weapon)
  if distance <= 0 then
    return zero
  end
  if distance <= midRange then
    return zero + (mid - zero) * distance / midRange
  end
  if distance >= maxRange or maxRange <= midRange then
    return max
  end
  return mid + (max - mid) * (distance - midRange) / (maxRange - midRange)
end

-- The attack's accuracy modifier: what the target window would show.
function rules.accuracy(a)
  local weapon = a.weapon
  local attacker = a.attacker or {}
  local defender = a.defender or {}
  local total = 0
  if weapon then
    total = total + rules.rangeMod(weapon, math.max((a.distance or 0) - rules.RANGE_ALLOWANCE, 0))
    total = total + sumMods(attacker, rules.ACCURACY_MODS[weapon.group])
    total = total + sumMods(attacker, rules.weaponMods(weapon, "_accuracy"))
  end
  -- The ranger's and scout's creature_hit_bonus, against creatures only.
  if defender.kind == "creature" then
    total = total + sumMods(attacker, { "creature_hit_bonus" })
  end
  total = total + (rules.ATTACKER_POSTURE[attacker.posture or "standing"] or 0)
  local ranged = rules.isRanged(weapon)
  local byPosture = ranged and rules.DEFENDER_POSTURE_RANGED or rules.DEFENDER_POSTURE_MELEE
  total = total + (byPosture[defender.posture or "standing"] or 0)
  total = total - sumMods(defender, ranged and rules.RANGED_DEFENSE_MODS or rules.MELEE_DEFENSE_MODS)
  -- A special's to-hit modifier (the special moves table, pp. 76-83).
  total = total + (a.accuracy_bonus or 0)
  -- The defender's and the attacker's states (intimidated, stunned,
  -- blinded...).
  for state in pairs(defender.states or {}) do
    total = total + (rules.DEFENDER_STATE_MODS[state] or 0)
  end
  for state in pairs(attacker.states or {}) do
    total = total + (rules.ATTACKER_STATE_MODS[state] or 0)
  end
  -- Self buffs: the attacker's berserk; the defender's berserk and Center
  -- of Being.
  local attackerBuffs = attacker.buffs or {}
  local defenderBuffs = defender.buffs or {}
  total = total + (attackerBuffs.berserk or 0) * rules.BERSERK_TO_HIT
  total = total + (defenderBuffs.berserk or 0) * rules.BERSERK_DEFENSE_PENALTY
  total = total - (defenderBuffs.center_of_being or 0) * rules.CENTER_OF_BEING_DEFENSE
  -- Aim and Take Cover (Marksman).
  total = total + (attackerBuffs.aim or 0)
  if ranged and defender.posture ~= "standing" then
    total = total - (defenderBuffs.take_cover or 0)
  end
  return total
end

-- Chance to hit in percent.
function rules.hitChance(a)
  local defender = a.defender or {}
  if defender.kind == "object" then
    -- Lairs and debris do not dodge.
    return rules.MAX_TO_HIT
  end
  local base = rules.BASE_TO_HIT
  local attacker = a.attacker or {}
  if attacker.to_hit then
    base = attacker.to_hit
  end
  local chance = base + rules.accuracy(a) * rules.TO_HIT_PER_POINT
  if chance < rules.MIN_TO_HIT then chance = rules.MIN_TO_HIT end
  if chance > rules.MAX_TO_HIT then chance = rules.MAX_TO_HIT end
  return chance
end

-- Damage multiplier from the weapon's and the armour's ratings (p. 388).
function rules.armorRatingFactor(pierce, armor)
  pierce = pierce or 0
  armor = armor or 0
  if pierce > armor then
    return (1 + rules.ARMOR_PIERCE_BONUS) ^ (pierce - armor)
  elseif pierce < armor then
    return (1 - rules.ARMOR_PIERCE_PENALTY) ^ (armor - pierce)
  end
  return 1
end

-- The part of the damage the defender's armour lets through: its
-- effectiveness for the damage type, in percent (pp. 394-395).
function rules.armorPassThrough(defender, damageType)
  local armor = defender and defender.armor
  local effectiveness = armor and damageType and armor[damageType] or 0
  if effectiveness < 0 then effectiveness = 0 end
  if effectiveness > 100 then effectiveness = 100 end
  return 1 - effectiveness / 100
end

-- The body part a hit on this pool lands on; roll in [0, 1). Nil for a
-- pool without parts.
function rules.hitLocation(pool, roll)
  local parts = rules.HIT_LOCATIONS[pool]
  if not parts or #parts == 0 then
    return nil
  end
  return parts[math.min(#parts, math.floor(roll * #parts) + 1)]
end

-- One worn piece's effectiveness against a damage type, in percent.
-- piece: { kind, effectiveness, special_effectiveness } (the last two
-- crafted, absent or 0 for none).
-- The encumbrance (health, action, mind) of a piece of a kind nobody
-- crafted, worn over the location.
function rules.armorEncumbrance(kind, location)
  local weight = rules.ARMOR_WEIGHT[kind or ""] or rules.DEFAULT_ARMOR_WEIGHT
  local share = (rules.ARMOR_ENCUMBRANCE_SHARE[location or ""] or 0) * weight
  local suit = rules.ARMOR_SUIT_ENCUMBRANCE
  return math.floor(suit.health * share + 0.5), math.floor(suit.action * share + 0.5),
         math.floor(suit.mind * share + 0.5)
end

function rules.pieceEffectiveness(piece, damageType)
  local kind = rules.ARMOR_KINDS[piece.kind or ""] or rules.DEFAULT_ARMOR_KIND
  local generic = kind.generic or 0
  if piece.effectiveness and piece.effectiveness > 0 then
    generic = piece.effectiveness
  end
  local value = damageType and kind[damageType]
  if value == nil then
    return generic
  end
  if value == 0 then
    return 0
  end
  if piece.special_effectiveness and piece.special_effectiveness > 0 then
    return piece.special_effectiveness
  end
  -- A crafted piece better than the table's generic value keeps its
  -- special protection at least as far above it.
  return math.max(value, generic)
end

-- The armour a player wears where a hit lands: its rating and
-- effectiveness by damage type, as a creature's (armor_rating, armor). The
-- best piece over that part counts. Nil when nothing covers it.
function rules.wornArmor(defender, location, damageType)
  local worn = defender and defender.worn
  if not worn or not location then
    return nil
  end
  local best
  for _, piece in ipairs(worn) do
    for _, part in ipairs(piece.locations or {}) do
      if part == location then
        local e = rules.pieceEffectiveness(piece, damageType)
        if not best or e > best.effectiveness then
          local rating = piece.armor_rating
          if not rating or rating <= 0 then
            rating = rules.WORN_ARMOR_RATING
          end
          best = { effectiveness = e, rating = rating, kind = piece.kind }
        end
      end
    end
  end
  if not best then
    return nil
  end
  local armor = {}
  if damageType then
    armor[damageType] = best.effectiveness
  end
  return { armor_rating = best.rating, armor = armor, kind = best.kind }
end

-- Damage of a hit; roll in [0, 1) picks it within the weapon's range.
-- location: where it lands on a player (rules.hitLocation); the armour
-- worn there replaces the defender's own.
function rules.damage(a, roll, location)
  local weapon = a.weapon or {}
  local min = weapon.min_damage or 1
  local max = weapon.max_damage or min
  if max < min then max = min end
  local damage = min + (max - min) * roll
  damage = damage * (a.damage_multiplier or 1)
  local buffs = a.attacker and a.attacker.buffs or {}
  damage = damage * (1 + (buffs.berserk or 0) * rules.BERSERK_DAMAGE)
  local defender = a.defender or {}
  if defender.worn then
    defender = rules.wornArmor(defender, location, weapon.damage_type) or {}
  end
  damage = damage * rules.armorRatingFactor(weapon.armor_piercing, defender.armor_rating)
  damage = damage * rules.armorPassThrough(defender, weapon.damage_type)
  if rules.isRanged(weapon) then
    local level = sumMods(a.defender, { "ranged_damage_mitigation" })
    damage = damage * (1 - (rules.RANGED_MITIGATION[level] or 0) / 100)
  else
    local level = sumMods(a.defender, { "melee_damage_mitigation" })
    damage = damage * (1 - (rules.MELEE_MITIGATION[level] or 0) / 100)
  end
  damage = math.floor(damage + 0.5)
  if damage < 1 then damage = 1 end
  return damage
end

-- The pool a hit lands on; roll in [0, 1).
function rules.pool(a, roll)
  if a.pool then
    return a.pool
  end
  local total = 0
  for _, entry in ipairs(rules.POOL_WEIGHTS) do
    total = total + entry[2]
  end
  local pick = roll * total
  for _, entry in ipairs(rules.POOL_WEIGHTS) do
    if pick < entry[2] then
      return entry[1]
    end
    pick = pick - entry[2]
  end
  return rules.POOL_WEIGHTS[#rules.POOL_WEIGHTS][1]
end

-- Seconds until the attacker's next attack: the weapon's attack speed,
-- less its speed mods, times the command's delay multiplier.
function rules.delay(a)
  local weapon = a.weapon
  local speed = weapon and weapon.speed
  if not speed or speed <= 0 then
    speed = rules.DEFAULT_SPEED
  end
  if weapon then
    local mods = sumMods(a.attacker, rules.SPEED_MODS[weapon.group])
    + sumMods(a.attacker, rules.weaponMods(weapon, "_speed"))
    speed = speed * (1 - mods * rules.SPEED_PER_POINT)
  end
  speed = speed * (a.delay_multiplier or 1)
  local buffs = a.attacker and a.attacker.buffs or {}
  speed = speed * (1 - (buffs.berserk or 0) * rules.BERSERK_SPEED)
  if speed < rules.MIN_DELAY then
    speed = rules.MIN_DELAY
  end
  return speed
end

-- What the server tells the client about the weapon (WeaponRanges, object
-- controller 0x140), for the accuracy the target window shows. The wiki
-- gives the message as five INTs without names; worked out against the
-- target window (docs/COMBAT.md): the ideal and max range in metres
-- (floats), then the point blank, ideal and max modifiers (integers).
-- Return nothing to send no message.
--
-- The first value is the layout: one letter per field, "i" a 4-byte
-- integer, "f" a 4-byte float (at most 8 fields).

function rules.clientRanges(weapon)
  local midRange, maxRange = rules.ranges(weapon)
  return "ffiii", midRange, maxRange, weapon.zero_mod or 0, weapon.mid_mod or 0, weapon.max_mod or 0
end

-- What a special costs: its cost modifiers x the weapon's attack costs
-- (p. 389). Default attacks cost nothing.
function rules.costs(a)
  if not a.special then
    return 0, 0, 0
  end
  local weapon = a.weapon or {}
  local m = a.cost_multipliers or {}
  local function cost(base, multiplier)
    return math.floor((base or 0) * (multiplier or 0) + 0.5)
  end
  local h, ac, mi = weapon.health_cost or 0, weapon.action_cost or 0, weapon.mind_cost or 0
  local default = rules.DEFAULT_ATTACK_COSTS[weapon.group]
  if h == 0 and ac == 0 and mi == 0 and default then
    h, ac, mi = default.health, default.action, default.mind
  end
  return cost(h, m.health), cost(ac, m.action), cost(mi, m.mind)
end

-- An effect's chance against this defender, in percent.
function rules.effectChance(a, effect, chance)
  local defence = sumMods(a.defender, rules.EFFECT_DEFENSE_MODS[effect])
  chance = chance - defence * rules.EFFECT_DEFENSE_PER_POINT
  if chance < 0 then chance = 0 end
  if chance > 100 then chance = 100 end
  return chance
end

-- The effects a hit applies; roll() gives numbers in [0, 1).
function rules.effects(a, roll)
  local landed = {}
  local effects = a.effects or {}
  for _, name in ipairs(rules.EFFECT_ORDER) do
    local effect = effects[name]
    if effect and (effect.chance or 0) > 0 then
      if roll() * 100 < rules.effectChance(a, name, effect.chance) then
        local duration = effect.duration
        if (not duration or duration <= 0) and rules.POSTURE_EFFECTS[name] then
          duration = rules.POSTURE_EFFECT_DURATION
        elseif not duration or duration <= 0 then
          duration = rules.DEFAULT_EFFECT_DURATION
        end
        landed[#landed + 1] = { name = name, duration = duration }
      end
    end
  end
  return landed
end

-- The special a creature with these specials uses on this attack, given
-- two rolls in [0, 1): its name ("Mild Poison"), or nil for a plain attack.
function rules.creatureSpecial(specials, roll, pick)
  if not specials or #specials == 0 or roll * 100 >= rules.CREATURE_SPECIAL_CHANCE then
    return nil
  end
  local name = specials[math.min(#specials, math.floor(pick * #specials) + 1)]
  name = string.gsub(name or "", " Attack$", "")
  if not rules.CREATURE_SPECIALS[name] then
    return nil
  end
  return name
end

-- The poison or disease a creature special leaves: kind, pool ("" for a
-- random one), per tick, interval and duration in seconds, wound or damage.
function rules.dot(special, poolRoll)
  local s = rules.CREATURE_SPECIALS[special or ""]
  local dot = s and s.dot and rules.DOTS[s.dot]
  if not dot then
    return nil
  end
  local pool = dot.pool
  if not pool then
    local pools = { "health", "action", "mind" }
    pool = pools[math.min(3, math.floor(poolRoll * 3) + 1)]
  end
  return { kind = s.dot, pool = pool, per_tick = s.strength, interval = dot.interval,
           duration = dot.duration, wound = dot.wound }
end

function rules.attack(a)
  -- A creature may use one of its special attacks (rules.CREATURE_SPECIALS).
  local special
  if a.attacker and a.attacker.specials then
    special = rules.creatureSpecial(a.attacker.specials, math.random(), math.random())
    local s = special and rules.CREATURE_SPECIALS[special]
    if s and s.effect then
      a.effects = a.effects or {}
      a.effects[s.effect] = { chance = rules.CREATURE_EFFECT_CHANCE, duration = 0 }
    end
  end
  local chance = rules.hitChance(a)
  local result = { chance = chance, delay = rules.delay(a), special = special }
  result.hit = math.random() * 100 < chance
  if result.hit and special then
    result.dot = rules.dot(special, math.random())
  end
  if result.hit then
    local damageRoll = math.random()
    result.pool = rules.pool(a, math.random())
    if a.defender and a.defender.worn then
      result.location = rules.hitLocation(result.pool, math.random())
      local worn = rules.wornArmor(a.defender, result.location, a.weapon and a.weapon.damage_type)
      result.armor = worn and worn.kind or "none"
    end
    result.damage = rules.damage(a, damageRoll, result.location)
    result.effects = rules.effects(a, math.random)
    result.wound = rules.wound(a, result.damage, math.random())
    result.bleed, result.bleed_interval, result.bleed_duration = rules.bleed(a, result.pool, result.wound, result.damage)
    result.fatigue = rules.FATIGUE_PER_HIT * rules.FATIGUE_MODIFIER
  else
    result.damage = 0
  end
  return result
end

-- The wound a hit for this much damage leaves, given a roll in [0, 1).
function rules.wound(a, damage, roll)
  local weapon = a.weapon or {}
  local chance = weapon.wound_chance or 0
  if chance <= 0 then
    chance = rules.DEFAULT_WOUND_CHANCE[weapon.group] or 0
  end
  if damage <= 0 or roll * 100 >= chance then
    return 0
  end
  return math.max(1, math.floor(damage * rules.WOUND_FRACTION))
end

-- A brawler move's kind ("intimidate", "taunt"), its range to the target
-- and its radius around the attacker, in metres; nil for an unknown move.
function rules.moveReach(name)
  local move = rules.MOVES[name]
  if not move then
    return nil
  end
  return move.kind, move.range or 0, move.radius or 0
end

-- Whether a brawler move lands on a.defender, given a roll in [0, 1); its
-- chance in percent; and how long, in seconds, its state lasts. a.base_chance
-- (the command table's) replaces the move's own chance when set.
function rules.move(name, a, roll)
  local move = rules.MOVES[name]
  if not move then
    return false, 0, 0
  end
  local chance = (a.base_chance and a.base_chance > 0) and a.base_chance or move.chance
  chance = chance + sumMods(a.attacker, move.mod and { move.mod })
  chance = chance - sumMods(a.defender, move.defense and { move.defense })
  chance = math.max(rules.MIN_MOVE_CHANCE, math.min(rules.MAX_MOVE_CHANCE, chance))
  local duration = move.kind == "intimidate" and rules.INTIMIDATE_DURATION or 0
  return roll * 100 < chance, chance, duration
end

-- The bleeding a wound causes: what the pool loses per tick, the seconds
-- between ticks and how long it lasts. No wound, no bleeding.
function rules.bleed(a, pool, wound, damage)
  local forced = rules.SPECIAL_BLEEDS[(a and a.command) or ""]
  if forced and damage and damage > 0 and (not wound or wound <= 0) then
    return math.max(1, math.floor(damage * forced)), rules.BLEED_INTERVAL, rules.BLEED_DURATION
  end
  if not wound or wound <= 0 then
    return 0, 0, 0
  end
  return math.max(1, math.floor(wound * rules.BLEED_FRACTION)), rules.BLEED_INTERVAL, rules.BLEED_DURATION
end

-- Scout harvesting ------------------------------------------------------------

-- A corpse yields the creature table's quantity of the meat, hide or bone
-- picked (both guides' tables; mmoserverdb/reference/). Each point of the
-- scout's creature_harvesting skill mod adds HARVEST_PER_POINT of it (Novice
-- Scout has 15); a harvest earns HARVEST_XP_PER_UNIT scout XP per unit, at
-- most HARVEST_XP_MAX. The skill rate is reconstructed. The XP: in 2003-05
-- screenshots (swgemu.tafirehawk.com/ScreenShots/, 0125 and 0126) a krayt
-- corpse gave 2000 Scouting XP for 348 units of meat and for 400 of bone,
-- so a big harvest is capped at 2000; 6 per unit is the smallest rate that
-- reaches the cap for both. The rate is still a guess until a small
-- creature's harvest turns up.
rules.HARVEST_PER_POINT = 0.01
rules.HARVEST_XP_PER_UNIT = 6
rules.HARVEST_XP_MAX = 2000

-- How many units a harvest of a table quantity gives, and the scout XP.
function rules.harvest(quantity, skill)
  if not quantity or quantity <= 0 then
    return 0, 0
  end
  local amount = math.floor(quantity * (1 + (skill or 0) * rules.HARVEST_PER_POINT))
  amount = math.max(1, amount)
  return amount, math.min(amount * rules.HARVEST_XP_PER_UNIT, rules.HARVEST_XP_MAX)
end

-- Credits on a corpse ---------------------------------------------------------

-- Each corpse carries between CREDITS_PER_LEVEL_MIN and CREDITS_PER_LEVEL_MAX
-- credits per level of the creature (at least level 1). From Jawa corpses in
-- a 2003-05 screenshot (swgemu.tafirehawk.com/ScreenShots/, 0131): a Jawa
-- (level 6) 26 and 41, a Jawa healer (level 10) 94, a Jawa warlord (level 8)
-- 166. The range is the narrowest that holds all four; reconstructed, to
-- tune as more drops are found.
rules.CREDITS_PER_LEVEL_MIN = 4
rules.CREDITS_PER_LEVEL_MAX = 21

-- Credits for a creature of this level; roll in [0, 1).
function rules.credits(level, roll)
  level = math.max(1, level or 1)
  local min = level * rules.CREDITS_PER_LEVEL_MIN
  local max = level * rules.CREDITS_PER_LEVEL_MAX
  return math.floor(min + (max - min) * (roll or 0) + 0.5)
end

-- A self buff (Berserk, Center of Being) for a.attacker holding a.weapon:
-- the buff ("berserk", "center_of_being"), its strength and its duration in
-- seconds; or nil and why not ("melee": Center of Being needs bare hands or
-- a melee weapon; "skill": no skill mods for it; "unknown").
function rules.selfBuff(name, a)
  local berserk = rules.BERSERK[name]
  if berserk then
    return "berserk", berserk.strength + sumMods(a.attacker, { "berserk" }), berserk.duration
  end
  if name == "aim" then
    local group = a.weapon and a.weapon.group or "unarmed"
    if not rules.isRanged(a.weapon) then
      return nil, "ranged"
    end
    return "aim", rules.AIM_BONUS + sumMods(a.attacker, { "aim", rules.AIM_MODS[group] }), rules.AIM_DURATION
  end
  if name == "takecover" then
    return "take_cover", rules.TAKE_COVER_DEFENSE + sumMods(a.attacker, { "take_cover" }), rules.TAKE_COVER_DURATION
  end
  if name == "centerofbeing" then
    local group = a.weapon and a.weapon.group or "unarmed"
    if not rules.CENTER_OF_BEING_GROUPS[group] then
      return nil, "melee"
    end
    local mods = a.attacker and a.attacker.skill_mods or {}
    local efficacy = mods[group .. "_center_of_being_efficacy"] or 0
    local duration = (mods["center_of_being_duration_" .. group] or 0) * rules.CENTER_OF_BEING_SECONDS_PER_POINT
    if efficacy <= 0 or duration <= 0 then
      return nil, "skill"
    end
    return "center_of_being", efficacy, duration
  end
  return nil, "unknown"
end

-- Why a.attacker may not attack a.defender now, or nil: "prone_point_blank"
-- when prone with a ranged weapon at point blank range (p. 73).
function rules.refusal(a)
  local attacker = a.attacker or {}
  local distance = math.max((a.distance or 0) - rules.RANGE_ALLOWANCE, 0)
  if attacker.posture == "prone" and rules.isRanged(a.weapon) and distance < rules.POINT_BLANK_RANGE then
    return "prone_point_blank"
  end
  local needs = rules.SPECIAL_WEAPONS[a.command or ""]
  if needs and not needs[(a.weapon or {}).kind or ""] then
    return "wrong_weapon"
  end
  return nil
end

-- Whether a dizzy creature changing posture falls; roll in [0, 1). Its
-- chance in percent as the second value.
function rules.dizzyFall(side, roll)
  local chance = rules.DIZZY_FALL_CHANCE - sumMods(side, { "dizzy_defense" })
  chance = math.max(0, math.min(100, chance))
  return roll * 100 < chance, chance
end

-- The count-th incap within the window (1 for the first): whether it kills,
-- and if not, how many seconds it lasts.
function rules.incap(count)
  if count >= rules.INCAP_DEATH then
    return true, 0
  end
  local times = rules.INCAP_TIMES
  return false, times[math.min(count, #times)] or 30
end

-- How long, in seconds, incaps are counted for before the count starts again.
function rules.incapWindow()
  return rules.INCAP_WINDOW
end

return rules
