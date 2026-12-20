/*
---------------------------------------------------------------------------------------
This source file is part of SWG:ANH (Star Wars Galaxies - A New Hope - Server Emulator)

For more information, visit http://www.swganh.com

Copyright (c) 2006 - 2010 The SWG:ANH Team
---------------------------------------------------------------------------------------
Use of this source code is governed by the GPL v3 license that can be found
in the COPYING file or at http://www.gnu.org/licenses/gpl-3.0.html
---------------------------------------------------------------------------------------
*/

// data/script/combat/rules.lua: the maths, through its functions, and the
// C++ side that passes an attack in and reads the outcome.

#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "ScriptEngine/CombatRules.h"

extern "C"
{
#include "lua.h"
#include "lauxlib.h"
}

namespace {

const char* kRules = MMOSERVER_SOURCE_DIR "/data/script/combat/rules.lua";

// The noob CDEF pistol new characters get (An Empire Divided p. 392).
CombatWeapon noobCdef() {
    CombatWeapon w;
    w.group = "pistol";
    w.damageType = "energy";
    w.minDamage = 50;
    w.maxDamage = 80;
    w.speed = 4;
    w.zeroMod = -10;
    w.midMod = 30;
    w.maxMod = -90;
    w.midRange = 15;
    w.maxRange = 64;
    return w;
}

class CombatRulesTest : public ::testing::Test {
protected:
    void SetUp() {
        ASSERT_TRUE(rules_.load(kRules));
    }

    // Evaluates a Lua expression against the loaded rules; returns a number.
    double eval(const std::string& expression) {
        lua_State* l = rules_.state();
        std::string code = "return " + expression;
        if (luaL_loadstring(l, code.c_str()) != 0 || lua_pcall(l, 0, 1, 0) != 0) {
            ADD_FAILURE() << expression << ": " << lua_tostring(l, -1);
            lua_pop(l, 1);
            return -1e9;
        }
        double value = lua_tonumber(l, -1);
        lua_pop(l, 1);
        return value;
    }

    std::string evalString(const std::string& expression) {
        lua_State* l = rules_.state();
        std::string code = "return " + expression;
        if (luaL_loadstring(l, code.c_str()) != 0 || lua_pcall(l, 0, 1, 0) != 0) {
            ADD_FAILURE() << expression << ": " << lua_tostring(l, -1);
            lua_pop(l, 1);
            return "";
        }
        std::string value = lua_tostring(l, -1) ? lua_tostring(l, -1) : "";
        lua_pop(l, 1);
        return value;
    }

    void run(const std::string& code) {
        lua_State* l = rules_.state();
        if (luaL_loadstring(l, code.c_str()) != 0 || lua_pcall(l, 0, 0, 0) != 0) {
            ADD_FAILURE() << code << ": " << lua_tostring(l, -1);
            lua_pop(l, 1);
        }
    }

    CombatRules rules_;
};

const char* kCdefLua =
    "cdef = { group = 'pistol', damage_type = 'energy', min_damage = 50, max_damage = 80,"
    " speed = 4, zero_mod = -10, mid_mod = 30, max_mod = -90, mid_range = 15, max_range = 64 }";

TEST_F(CombatRulesTest, RangeModFollowsTheWeaponsCurve) {
    run(kCdefLua);
    EXPECT_DOUBLE_EQ(-10, eval("rules.rangeMod(cdef, 0)"));
    EXPECT_DOUBLE_EQ(10, eval("rules.rangeMod(cdef, 7.5)"));
    EXPECT_DOUBLE_EQ(30, eval("rules.rangeMod(cdef, 15)"));
    EXPECT_DOUBLE_EQ(-30, eval("rules.rangeMod(cdef, 39.5)"));
    EXPECT_DOUBLE_EQ(-90, eval("rules.rangeMod(cdef, 64)"));
    EXPECT_DOUBLE_EQ(-90, eval("rules.rangeMod(cdef, 100)"));
}

TEST_F(CombatRulesTest, WeaponsWithoutRangeDataUseTheGroupDefaults) {
    run("old = { group = 'pistol', zero_mod = 0, mid_mod = 30, max_mod = -80 }");
    EXPECT_DOUBLE_EQ(30, eval("rules.rangeMod(old, 15)"));
    EXPECT_DOUBLE_EQ(1, eval("rules.inRange(old, 64) and 1 or 0"));
    EXPECT_DOUBLE_EQ(0, eval("rules.inRange(old, 70) and 1 or 0"));
    run("knife = { group = 'onehandmelee' }");
    EXPECT_DOUBLE_EQ(1, eval("rules.inRange(knife, 6.5) and 1 or 0"));
    EXPECT_DOUBLE_EQ(0, eval("rules.inRange(knife, 7.5) and 1 or 0"));
}

TEST_F(CombatRulesTest, AccuracyAddsSkillModsAndPostures) {
    run(kCdefLua);
    // Novice Marksman: +10 pistol accuracy (p. 145).
    // 17 m apart: 15 m once the bodies are allowed for, the ideal range.
    run("a = { weapon = cdef, distance = 17,"
        " attacker = { posture = 'standing', skill_mods = { pistol_accuracy = 10 } },"
        " defender = { posture = 'standing' } }");
    EXPECT_DOUBLE_EQ(40, eval("rules.accuracy(a)"));
    EXPECT_DOUBLE_EQ(90, eval("rules.hitChance(a)"));

    run("a.attacker.posture = 'kneeling'");
    EXPECT_DOUBLE_EQ(50, eval("rules.accuracy(a)"));
    // Ranged attacks against a prone target are harder.
    run("a.defender.posture = 'prone'");
    EXPECT_DOUBLE_EQ(30, eval("rules.accuracy(a)"));
    // Melee attacks against a prone target are easier.
    run("a.weapon = { group = 'onehandmelee' }; a.distance = 1; a.attacker.posture = 'standing'");
    EXPECT_DOUBLE_EQ(20, eval("rules.accuracy(a)"));
}

// The target window with the noob CDEF, a marksman standing against a womp
// rat (docs/COMBAT.md): -15 at 2 m, +3 at 8 m, +23 at 16 m, -31 at 40 m,
// the client adding its own -5. The rules' modifier at the same distances.
TEST_F(CombatRulesTest, RangeModMatchesTheTargetWindow) {
    run(kCdefLua);
    run("function at(d) return rules.accuracy({ weapon = cdef, distance = d, attacker = {}, defender = {} }) - 5 end");
    EXPECT_NEAR(-15, eval("at(2)"), 2);
    EXPECT_NEAR(3, eval("at(8)"), 2);
    EXPECT_NEAR(23, eval("at(16)"), 2);
    EXPECT_NEAR(-31, eval("at(40)"), 2);
}

TEST_F(CombatRulesTest, DefenceModsLowerTheChance) {
    run(kCdefLua);
    run("a = { weapon = cdef, distance = 17, attacker = {},"
        " defender = { skill_mods = { ranged_defense = 25, melee_defense = 100 } } }");
    EXPECT_DOUBLE_EQ(5, eval("rules.accuracy(a)"));
}

TEST_F(CombatRulesTest, HitChanceIsBounded) {
    run(kCdefLua);
    run("far = { weapon = cdef, distance = 64, attacker = {}, defender = {} }");
    EXPECT_DOUBLE_EQ(5, eval("rules.hitChance(far)"));
    run("near = { weapon = cdef, distance = 17, attacker = { posture = 'prone',"
        " skill_mods = { pistol_accuracy = 100 } }, defender = {} }");
    EXPECT_DOUBLE_EQ(95, eval("rules.hitChance(near)"));
    // A creature's own to-hit replaces the base chance.
    run("bite = { weapon = { group = 'unarmed' }, distance = 1,"
        " attacker = { kind = 'creature', to_hit = 28 }, defender = {} }");
    EXPECT_DOUBLE_EQ(28, eval("rules.hitChance(bite)"));
}

TEST_F(CombatRulesTest, ArmourRatingFollowsTheGuide) {
    // p. 388: 100 damage becomes 156 two levels above, 25 two levels below.
    EXPECT_NEAR(1.5625, eval("rules.armorRatingFactor(2, 0)"), 1e-9);
    EXPECT_DOUBLE_EQ(1.25, eval("rules.armorRatingFactor(3, 2)"));
    EXPECT_DOUBLE_EQ(1, eval("rules.armorRatingFactor(1, 1)"));
    EXPECT_DOUBLE_EQ(0.5, eval("rules.armorRatingFactor(0, 1)"));
    EXPECT_DOUBLE_EQ(0.25, eval("rules.armorRatingFactor(0, 2)"));
}

TEST_F(CombatRulesTest, UncraftedArmourEncumbranceSplitsTheSuit) {
    // A composite chest plate carries 30% of the suit: 195 health, 20 mind,
    // inside the crafted composite chest's range.
    EXPECT_DOUBLE_EQ(195, eval("(rules.armorEncumbrance('composite', 'chest'))"));
    EXPECT_DOUBLE_EQ(20, eval("select(3, rules.armorEncumbrance('composite', 'chest'))"));
    // Unknown kinds take the default weight; unknown places carry nothing.
    EXPECT_DOUBLE_EQ(36, eval("(rules.armorEncumbrance('nosuchkind', 'head'))"));
    EXPECT_DOUBLE_EQ(0, eval("(rules.armorEncumbrance('composite', 'tail'))"));
    // The shares make up one whole suit.
    run("total = 0 for _, v in pairs(rules.ARMOR_ENCUMBRANCE_SHARE) do total = total + v end");
    EXPECT_NEAR(1, eval("total"), 1e-9);
}

TEST_F(CombatRulesTest, CommandoWeaponsUseTheirOwnMods) {
    // Novice Commando: +10 heavy_flame_thrower_accuracy, on top of the group's.
    run("ft = { group = 'flamethrower', kind = 'rifle_flame_thrower', min_damage = 100, max_damage = 100 }"
        " a = { weapon = ft, distance = 10, attacker = { posture = 'standing',"
        " skill_mods = { ranged_accuracy = 5, heavy_flame_thrower_accuracy = 10 } },"
        " defender = { posture = 'standing' } }");
    run("b = { weapon = { group = 'flamethrower', min_damage = 100, max_damage = 100 }, distance = 10,"
        " attacker = a.attacker, defender = a.defender }");
    EXPECT_DOUBLE_EQ(10, eval("rules.accuracy(a) - rules.accuracy(b)"));
    EXPECT_DOUBLE_EQ(0, eval("rules.weaponMods({ kind = 'cdef_pistol' }, '_speed') == nil and 0 or 1"));
    // Grenades are thrown, ranged weapons.
    EXPECT_DOUBLE_EQ(1, eval("rules.isRanged({ group = 'thrown' }) and 1 or 0"));
}

TEST_F(CombatRulesTest, RangedDamageMitigationAndAcidSpecials) {
    run("a = { weapon = { group = 'rifle', min_damage = 100, max_damage = 100 },"
        " attacker = {}, defender = { skill_mods = { ranged_damage_mitigation = 2 } } }");
    EXPECT_DOUBLE_EQ(80, eval("rules.damage(a, 0)"));
    run("a.weapon.group = 'onehandmelee'");
    EXPECT_DOUBLE_EQ(100, eval("rules.damage(a, 0)"));
    run("a.defender.skill_mods.melee_damage_mitigation = 1");
    EXPECT_DOUBLE_EQ(90, eval("rules.damage(a, 0)"));
    // The acid specials need the acid rifle.
    run("s = { command = 'fireacidsingle1', weapon = { group = 'rifle', kind = 't21' }, attacker = {} }");
    EXPECT_EQ("wrong_weapon", evalString("rules.refusal(s)"));
    run("s.weapon.kind = 'rifle_acid_beam'");
    EXPECT_DOUBLE_EQ(1, eval("rules.refusal(s) == nil and 1 or 0"));
}

TEST_F(CombatRulesTest, BountyHunterLightningAndBleedingShot) {
    run("s = { command = 'firelightningcone1', weapon = { group = 'rifle', kind = 'rifle_acid_beam' }, attacker = {} }");
    EXPECT_EQ("wrong_weapon", evalString("rules.refusal(s)"));
    run("s.weapon.kind = 'rifle_lightning'");
    EXPECT_DOUBLE_EQ(1, eval("rules.refusal(s) == nil and 1 or 0"));
    EXPECT_EQ("heavy_rifle_lightning_accuracy", evalString("rules.weaponMods({ kind = 'rifle_lightning' }, '_accuracy')[1]"));
    // Bleeding Shot bleeds without a wound: 10% of the damage a tick.
    EXPECT_DOUBLE_EQ(12, eval("(rules.bleed({ command = 'bleedingshot' }, 'health', 0, 120))"));
    EXPECT_DOUBLE_EQ(0, eval("(rules.bleed({ command = 'torsoshot' }, 'health', 0, 120))"));
}

TEST_F(CombatRulesTest, CreatureHitBonusOnlyAgainstCreatures) {
    run(kCdefLua);
    run("a = { weapon = cdef, distance = 17, attacker = { skill_mods = { creature_hit_bonus = 10 } },"
        " defender = { kind = 'creature' } }"
        " b = { weapon = cdef, distance = 17, attacker = a.attacker, defender = { kind = 'player' } }");
    EXPECT_DOUBLE_EQ(10, eval("rules.accuracy(a) - rules.accuracy(b)"));
}

TEST_F(CombatRulesTest, DamageSpansTheWeaponAndAppliesArmour) {
    run(kCdefLua);
    run("a = { weapon = cdef, attacker = {}, defender = {} }");
    EXPECT_DOUBLE_EQ(50, eval("rules.damage(a, 0)"));
    EXPECT_DOUBLE_EQ(65, eval("rules.damage(a, 0.5)"));
    EXPECT_DOUBLE_EQ(80, eval("rules.damage(a, 1)"));
    // A special's damage multiplier.
    run("a.damage_multiplier = 2");
    EXPECT_DOUBLE_EQ(130, eval("rules.damage(a, 0.5)"));
    // Light armour against an unrated weapon: half; 40% energy effectiveness.
    run("a.damage_multiplier = 1; a.defender = { armor_rating = 1, armor = { energy = 40, kinetic = 90 } }");
    EXPECT_DOUBLE_EQ(20, eval("rules.damage(a, 0.5)"));
    // Never less than 1.
    run("a.defender = { armor = { energy = 100 } }");
    EXPECT_DOUBLE_EQ(1, eval("rules.damage(a, 0.5)"));
}

TEST_F(CombatRulesTest, HitsOnPlayersLandOnABodyPartOfThePool) {
    EXPECT_EQ("head", evalString("rules.hitLocation('mind', 0)"));
    EXPECT_EQ("head", evalString("rules.hitLocation('mind', 0.9999)"));
    EXPECT_EQ("legs", evalString("rules.hitLocation('action', 0)"));
    EXPECT_EQ("feet", evalString("rules.hitLocation('action', 0.5)"));
    EXPECT_EQ("chest", evalString("rules.hitLocation('health', 0)"));
    EXPECT_EQ("hands", evalString("rules.hitLocation('health', 0.9999)"));
    EXPECT_EQ("nil", evalString("tostring(rules.hitLocation('force', 0.5))"));
}

TEST_F(CombatRulesTest, ArmourKindsFollowTheGuidesTable) {
    // An Empire Divided p. 394: composite 20 generic, nothing against stun.
    EXPECT_DOUBLE_EQ(20, eval("rules.pieceEffectiveness({ kind = 'composite' }, 'energy')"));
    EXPECT_DOUBLE_EQ(0, eval("rules.pieceEffectiveness({ kind = 'composite' }, 'stun')"));
    // Bone: 20 against energy (special), 0 against kinetic, 10 against electricity.
    EXPECT_DOUBLE_EQ(20, eval("rules.pieceEffectiveness({ kind = 'bone' }, 'energy')"));
    EXPECT_DOUBLE_EQ(0, eval("rules.pieceEffectiveness({ kind = 'bone' }, 'kinetic')"));
    EXPECT_DOUBLE_EQ(10, eval("rules.pieceEffectiveness({ kind = 'bone' }, 'elemental_electrical')"));
    // Crafted: its effectiveness replaces the generic value, its special
    // effectiveness the special protections; vulnerabilities stay.
    EXPECT_DOUBLE_EQ(35, eval("rules.pieceEffectiveness({ kind = 'composite', effectiveness = 35 }, 'kinetic')"));
    EXPECT_DOUBLE_EQ(0, eval("rules.pieceEffectiveness({ kind = 'composite', effectiveness = 35 }, 'stun')"));
    EXPECT_DOUBLE_EQ(35, eval("rules.pieceEffectiveness({ kind = 'chitin', effectiveness = 35 }, 'kinetic')"));
    EXPECT_DOUBLE_EQ(50, eval("rules.pieceEffectiveness({ kind = 'chitin', effectiveness = 35, special_effectiveness = 50 }, 'kinetic')"));
    // Kinds the table lacks.
    EXPECT_DOUBLE_EQ(15, eval("rules.pieceEffectiveness({ kind = 'ris' }, 'energy')"));
}

TEST_F(CombatRulesTest, WornArmourProtectsWhereItIsWorn) {
    run(kCdefLua);
    run("a = { weapon = cdef, attacker = {}, defender = { kind = 'player', worn = {"
        " { kind = 'composite', locations = { 'chest' }, armor_rating = 0, effectiveness = 40 },"
        " { kind = 'bone', locations = { 'head' }, armor_rating = 0 } } } }");
    // Nothing on the legs: the full 65.
    EXPECT_DOUBLE_EQ(65, eval("rules.damage(a, 0.5, 'legs')"));
    // The chest plate: light (half against an unrated weapon), 40% energy: 19.5.
    EXPECT_DOUBLE_EQ(20, eval("rules.damage(a, 0.5, 'chest')"));
    // The bone helmet: light, 20% energy: 26.
    EXPECT_DOUBLE_EQ(26, eval("rules.damage(a, 0.5, 'head')"));
    // A player wearing nothing takes the full damage, wherever it lands.
    run("a.defender = { kind = 'player', worn = {} }");
    EXPECT_DOUBLE_EQ(65, eval("rules.damage(a, 0.5, 'chest')"));
}

TEST_F(CombatRulesTest, WornArmourFromCpp) {
    CombatAttack attack;
    attack.attacker.kind = "creature";
    attack.attacker.toHit = 95;
    attack.defender.kind = "player";
    attack.defender.hasWorn = true;
    CombatArmorPiece helmet;
    helmet.kind = "composite";
    helmet.locations.push_back("head");
    helmet.effectiveness = 50;
    attack.defender.worn.push_back(helmet);
    attack.weapon = noobCdef();
    attack.weapon.damageType = "kinetic";
    attack.pool = "mind";
    attack.distance = 10;

    for (int i = 0; i < 50; ++i) {
        CombatOutcome outcome = rules_.attack(attack);
        ASSERT_TRUE(outcome.ok);
        if (outcome.hit) {
            EXPECT_EQ("head", outcome.location);
            EXPECT_EQ("composite", outcome.armor);
            // 50-80, light armour halves it, 50% kinetic: 13-20.
            EXPECT_GE(outcome.damage, 12);
            EXPECT_LE(outcome.damage, 20);
        }
    }

    // Creatures have no body parts.
    attack.defender = CombatSide();
    CombatOutcome outcome = rules_.attack(attack);
    ASSERT_TRUE(outcome.ok);
    EXPECT_EQ("", outcome.location);
}

TEST_F(CombatRulesTest, StunnedAndBlindedChangeTheOdds) {
    run(kCdefLua);
    run("a = { weapon = cdef, distance = 17, attacker = {}, defender = {} }");
    double base = eval("rules.accuracy(a)");
    run("a.defender.states = { stunned = true }");
    EXPECT_DOUBLE_EQ(base + 10, eval("rules.accuracy(a)"));
    run("a.defender.states = { blinded = true }");
    EXPECT_DOUBLE_EQ(base + 10, eval("rules.accuracy(a)"));
    run("a.defender.states = {}; a.attacker.states = { blinded = true }");
    EXPECT_DOUBLE_EQ(base - 20, eval("rules.accuracy(a)"));
}

TEST_F(CombatRulesTest, AimNeedsARangedWeaponAndAddsToTheNextAttack) {
    run(kCdefLua);
    // Two Marksman support boxes (+10 aim each), Pistoleer (+3 pistol_aim).
    run("a = { weapon = cdef, attacker = { skill_mods = { aim = 20, pistol_aim = 3 } } }");
    run("buff, strength, duration = rules.selfBuff('aim', a)");
    EXPECT_EQ("aim", evalString("buff"));
    EXPECT_DOUBLE_EQ(33, eval("strength"));
    EXPECT_DOUBLE_EQ(10, eval("duration"));
    run("a.weapon = { group = 'unarmed' }; buff, reason = rules.selfBuff('aim', a)");
    EXPECT_EQ("nil", evalString("tostring(buff)"));
    EXPECT_EQ("ranged", evalString("reason"));
    run("a = { weapon = cdef, distance = 17, attacker = {}, defender = {} }");
    double base = eval("rules.accuracy(a)");
    run("a.attacker.buffs = { aim = 33 }");
    EXPECT_DOUBLE_EQ(base + 33, eval("rules.accuracy(a)"));
}

TEST_F(CombatRulesTest, TakeCoverDefendsAgainstRangedWhileDown) {
    run(kCdefLua);
    run("a = { attacker = { skill_mods = { take_cover = 20 } } }");
    run("buff, strength, duration = rules.selfBuff('takecover', a)");
    EXPECT_EQ("take_cover", evalString("buff"));
    EXPECT_DOUBLE_EQ(30, eval("strength"));
    EXPECT_DOUBLE_EQ(30, eval("duration"));
    run("a = { weapon = cdef, distance = 17, attacker = {}, defender = { posture = 'kneeling' } }");
    double base = eval("rules.accuracy(a)");
    run("a.defender.buffs = { take_cover = 30 }");
    EXPECT_DOUBLE_EQ(base - 30, eval("rules.accuracy(a)"));
    // Standing up leaves cover.
    run("a.defender.posture = 'standing'; a.defender.buffs = {}");
    base = eval("rules.accuracy(a)");
    run("a.defender.buffs = { take_cover = 30 }");
    EXPECT_DOUBLE_EQ(base, eval("rules.accuracy(a)"));
    // No cover against melee.
    run("a.weapon = { group = 'onehandmelee' }; a.defender.posture = 'kneeling'; a.defender.buffs = {}");
    base = eval("rules.accuracy(a)");
    run("a.defender.buffs = { take_cover = 30 }");
    EXPECT_DOUBLE_EQ(base, eval("rules.accuracy(a)"));
}

TEST_F(CombatRulesTest, NoPointBlankAttacksWhileProne) {
    CombatAttack attack;
    attack.attacker.posture = "prone";
    attack.weapon = noobCdef();
    attack.distance = 4;
    EXPECT_EQ("prone_point_blank", rules_.refusal(attack));
    attack.distance = 10;
    EXPECT_EQ("", rules_.refusal(attack));
    attack.distance = 4;
    attack.attacker.posture = "kneeling";
    EXPECT_EQ("", rules_.refusal(attack));
    attack.attacker.posture = "prone";
    attack.weapon.group = "onehandmelee";
    EXPECT_EQ("", rules_.refusal(attack));
}

TEST_F(CombatRulesTest, DizzyCreaturesMayFall) {
    EXPECT_TRUE(eval("rules.dizzyFall({}, 0.49) and 1 or 0") == 1);
    EXPECT_TRUE(eval("rules.dizzyFall({}, 0.5) and 1 or 0") == 0);
    EXPECT_DOUBLE_EQ(20, eval("select(2, rules.dizzyFall({ skill_mods = { dizzy_defense = 30 } }, 0))"));

    CombatSide side;
    side.skillMods["dizzy_defense"] = 100;
    float chance = -1;
    EXPECT_FALSE(rules_.dizzyFall(side, chance));
    EXPECT_FLOAT_EQ(0, chance);

    float seconds = 0;
    EXPECT_TRUE(rules_.constant("POSTURE_EFFECT_DURATION", seconds));
    EXPECT_FLOAT_EQ(5, seconds);
    EXPECT_FALSE(rules_.constant("NO_SUCH_NUMBER", seconds));
}

TEST_F(CombatRulesTest, CreaturesUseTheirSpecialsSometimes) {
    run("sp = { 'Stun Attack', 'Mild Poison' }");
    EXPECT_EQ("Stun", evalString("rules.creatureSpecial(sp, 0, 0)"));
    EXPECT_EQ("Mild Poison", evalString("rules.creatureSpecial(sp, 0.2, 0.9)"));
    // Three attacks in four are plain.
    EXPECT_EQ("nil", evalString("tostring(rules.creatureSpecial(sp, 0.25, 0))"));
    EXPECT_EQ("nil", evalString("tostring(rules.creatureSpecial({}, 0, 0))"));
    EXPECT_EQ("nil", evalString("tostring(rules.creatureSpecial({ 'Ranged Spit' }, 0, 0))"));
}

TEST_F(CombatRulesTest, PoisonDrainsHealthAndDiseaseWounds) {
    run("d = rules.dot('Medium Poison', 0.9)");
    EXPECT_EQ("poison", evalString("d.kind"));
    EXPECT_EQ("health", evalString("d.pool"));
    EXPECT_DOUBLE_EQ(25, eval("d.per_tick"));
    EXPECT_DOUBLE_EQ(5, eval("d.interval"));
    EXPECT_DOUBLE_EQ(60, eval("d.duration"));
    EXPECT_DOUBLE_EQ(0, eval("d.wound and 1 or 0"));
    run("d = rules.dot('Mild Disease', 0.9)");
    EXPECT_EQ("disease", evalString("d.kind"));
    EXPECT_EQ("mind", evalString("d.pool"));
    EXPECT_DOUBLE_EQ(1, eval("d.wound and 1 or 0"));
    EXPECT_EQ("nil", evalString("tostring(rules.dot('Stun', 0))"));
}

TEST_F(CombatRulesTest, CreatureSpecialsFromCpp) {
    CombatAttack attack;
    attack.attacker.kind = "creature";
    attack.attacker.toHit = 95;
    attack.attacker.specials.push_back("Strong Poison");
    attack.defender.kind = "player";
    attack.defender.hasWorn = true;
    attack.weapon.minDamage = 10;
    attack.weapon.maxDamage = 20;
    int specials = 0, poisoned = 0;
    for (int i = 0; i < 400; ++i) {
        CombatOutcome outcome = rules_.attack(attack);
        ASSERT_TRUE(outcome.ok);
        if (!outcome.special.empty()) {
            ++specials;
            EXPECT_EQ("Strong Poison", outcome.special);
            if (outcome.hit) {
                ++poisoned;
                EXPECT_EQ("poison", outcome.dotKind);
                EXPECT_EQ(50, outcome.dotPerTick);
                EXPECT_FALSE(outcome.dotWound);
            }
        } else {
            EXPECT_EQ("", outcome.dotKind);
        }
    }
    EXPECT_GT(specials, 60);
    EXPECT_LT(specials, 140);
    EXPECT_GT(poisoned, 0);

    // A stun special lands its effect sometimes.
    attack.attacker.specials.clear();
    attack.attacker.specials.push_back("Stun Attack");
    int stuns = 0;
    for (int i = 0; i < 400; ++i) {
        CombatOutcome outcome = rules_.attack(attack);
        for (size_t j = 0; j < outcome.effects.size(); ++j) {
            if (outcome.effects[j].first == "stun") ++stuns;
        }
    }
    EXPECT_GT(stuns, 15);
    EXPECT_LT(stuns, 90);
}

TEST_F(CombatRulesTest, PoolsFollowTheWeights) {
    run("a = {}");
    EXPECT_EQ("health", evalString("rules.pool(a, 0)"));
    EXPECT_EQ("health", evalString("rules.pool(a, 0.49)"));
    EXPECT_EQ("action", evalString("rules.pool(a, 0.5)"));
    EXPECT_EQ("mind", evalString("rules.pool(a, 0.8)"));
    EXPECT_EQ("mind", evalString("rules.pool(a, 0.9999)"));
    run("a.pool = 'mind'");
    EXPECT_EQ("mind", evalString("rules.pool(a, 0)"));
}

TEST_F(CombatRulesTest, DelayIsTheWeaponsSpeedLessSpeedMods) {
    run(kCdefLua);
    run("a = { weapon = cdef, attacker = {} }");
    EXPECT_DOUBLE_EQ(4, eval("rules.delay(a)"));
    // Novice Marksman: +5 pistol speed (p. 145).
    run("a.attacker.skill_mods = { pistol_speed = 5 }");
    EXPECT_NEAR(3.8, eval("rules.delay(a)"), 1e-9);
    run("a.delay_multiplier = 2");
    EXPECT_NEAR(7.6, eval("rules.delay(a)"), 1e-9);
    run("a.weapon = { group = 'unarmed' }; a.delay_multiplier = 0.1");
    EXPECT_DOUBLE_EQ(1, eval("rules.delay(a)"));
}

TEST_F(CombatRulesTest, AttackFromCpp) {
    CombatAttack attack;
    attack.attacker.kind = "player";
    attack.attacker.skillMods["pistol_accuracy"] = 10;
    attack.attacker.skillMods["pistol_speed"] = 5;
    attack.defender.kind = "creature";
    attack.weapon = noobCdef();
    attack.distance = 17;

    int hits = 0;
    for (int i = 0; i < 1000; ++i) {
        CombatOutcome outcome = rules_.attack(attack);
        ASSERT_TRUE(outcome.ok);
        EXPECT_FLOAT_EQ(90, outcome.chance);
        EXPECT_FLOAT_EQ(3.8f, outcome.delay);
        if (outcome.hit) {
            ++hits;
            EXPECT_GE(outcome.damage, 50);
            EXPECT_LE(outcome.damage, 80);
            EXPECT_TRUE(outcome.pool == "health" || outcome.pool == "action" || outcome.pool == "mind")
                << outcome.pool;
        } else {
            EXPECT_EQ(0, outcome.damage);
        }
    }
    EXPECT_GT(hits, 850);
    EXPECT_LT(hits, 950);

    // A special naming its pool.
    attack.pool = "action";
    attack.distance = 0;
    attack.attacker.posture = "prone";
    attack.attacker.skillMods["pistol_accuracy"] = 200;
    CombatOutcome outcome = rules_.attack(attack);
    ASSERT_TRUE(outcome.ok);
    if (outcome.hit) {
        EXPECT_EQ("action", outcome.pool);
    }
}

TEST_F(CombatRulesTest, MaxRangeFromCpp) {
    // Area specials reach the weapon's max range: the CDEF's 64 m, bare
    // hands the group default.
    float range = 0;
    ASSERT_TRUE(rules_.maxRange(noobCdef(), range));
    EXPECT_FLOAT_EQ(64, range);
    CombatWeapon hands;
    hands.group = "unarmed";
    ASSERT_TRUE(rules_.maxRange(hands, range));
    EXPECT_GT(range, 0);
}

TEST_F(CombatRulesTest, InRangeFromCpp) {
    CombatWeapon cdef = noobCdef();
    EXPECT_TRUE(rules_.inRange(cdef, 64));
    EXPECT_TRUE(rules_.inRange(cdef, 66));
    EXPECT_FALSE(rules_.inRange(cdef, 67));
}

TEST_F(CombatRulesTest, ClientRangesFromCpp) {
    std::string layout;
    std::vector<double> values;
    ASSERT_TRUE(rules_.clientRanges(noobCdef(), layout, values));
    EXPECT_EQ("ffiii", layout);
    ASSERT_EQ(5u, values.size());
    EXPECT_DOUBLE_EQ(15, values[0]);
    EXPECT_DOUBLE_EQ(64, values[1]);
    EXPECT_DOUBLE_EQ(-10, values[2]);
    EXPECT_DOUBLE_EQ(30, values[3]);
    EXPECT_DOUBLE_EQ(-90, values[4]);

    // A weapon without ranges in metres gets its group's.
    CombatWeapon old = noobCdef();
    old.midRange = 0;
    old.maxRange = 0;
    ASSERT_TRUE(rules_.clientRanges(old, layout, values));
    EXPECT_DOUBLE_EQ(15, values[0]);
    EXPECT_DOUBLE_EQ(64, values[1]);

    lua_State* l = rules_.state();
    // Any layout of i and f, as long as it matches the values.
    ASSERT_EQ(0, luaL_dostring(l, "rules.clientRanges = function() return 'ifi', 1, 2.5, 3 end"));
    ASSERT_TRUE(rules_.clientRanges(noobCdef(), layout, values));
    EXPECT_EQ("ifi", layout);
    EXPECT_DOUBLE_EQ(2.5, values[1]);
    // A layout that does not match, or other letters: nothing sent.
    ASSERT_EQ(0, luaL_dostring(l, "rules.clientRanges = function() return 'ii', 1 end"));
    EXPECT_FALSE(rules_.clientRanges(noobCdef(), layout, values));
    ASSERT_EQ(0, luaL_dostring(l, "rules.clientRanges = function() return 'iq', 1, 2 end"));
    EXPECT_FALSE(rules_.clientRanges(noobCdef(), layout, values));
    // A script that returns nothing turns the message off.
    ASSERT_EQ(0, luaL_dostring(l, "rules.clientRanges = function() end"));
    EXPECT_FALSE(rules_.clientRanges(noobCdef(), layout, values));
    EXPECT_EQ(0, lua_gettop(l));
}

TEST_F(CombatRulesTest, SpecialsCostTheWeaponsCostsTimesTheirModifiers) {
    // Overcharge Shot 1 with the noob CDEF (10/20/10 costs, p. 392):
    // modifiers 0.5, 0.5, 0.5 (p. 80).
    CombatAttack attack;
    attack.weapon = noobCdef();
    attack.weapon.healthCost = 10;
    attack.weapon.actionCost = 20;
    attack.weapon.mindCost = 10;
    attack.healthCostMultiplier = 0.5f;
    attack.actionCostMultiplier = 0.5f;
    attack.mindCostMultiplier = 0.5f;
    int health = -1, action = -1, mind = -1;

    // The default attack costs nothing (p. 389).
    ASSERT_TRUE(rules_.costs(attack, health, action, mind));
    EXPECT_EQ(0, health + action + mind);

    attack.special = true;
    ASSERT_TRUE(rules_.costs(attack, health, action, mind));
    EXPECT_EQ(5, health);
    EXPECT_EQ(10, action);
    EXPECT_EQ(5, mind);
}

TEST_F(CombatRulesTest, BareHandsCostTheDefaultUnarmedCosts) {
    // Unarmed Lunge 1 (1, 1, 1; p. 82) with bare hands, which have no
    // attack costs: the vibroknuckler's 15/25/15 (p. 390) stand in.
    CombatAttack attack;
    attack.weapon.group = "unarmed";
    attack.special = true;
    attack.healthCostMultiplier = 1;
    attack.actionCostMultiplier = 1;
    attack.mindCostMultiplier = 1;
    int health = -1, action = -1, mind = -1;
    ASSERT_TRUE(rules_.costs(attack, health, action, mind));
    EXPECT_EQ(15, health);
    EXPECT_EQ(25, action);
    EXPECT_EQ(15, mind);
}

TEST_F(CombatRulesTest, PostureChangesLastFiveSeconds) {
    run("a = { defender = {}, effects = { posture_down = { chance = 100, duration = 0 } } }");
    run("landed = rules.effects(a, function() return 0.5 end)");
    EXPECT_DOUBLE_EQ(1, eval("#landed"));
    EXPECT_DOUBLE_EQ(5, eval("landed[1].duration"));
}

TEST_F(CombatRulesTest, HitsWoundWithTheWeaponsWoundChance) {
    // A dagger's 9% (p. 390): a roll under it wounds a tenth of the damage.
    run("a = { weapon = { group = 'onehandmelee', wound_chance = 9 } }");
    EXPECT_DOUBLE_EQ(5, eval("rules.wound(a, 50, 0.05)"));
    EXPECT_DOUBLE_EQ(0, eval("rules.wound(a, 50, 0.5)"));
    EXPECT_DOUBLE_EQ(1, eval("rules.wound(a, 4, 0.05)"));
    EXPECT_DOUBLE_EQ(0, eval("rules.wound(a, 0, 0.05)"));
    // Bare hands have no wound chance: the vibroknuckler's 8% (p. 390).
    run("b = { weapon = { group = 'unarmed' } }");
    EXPECT_DOUBLE_EQ(3, eval("rules.wound(b, 30, 0.07)"));
    EXPECT_DOUBLE_EQ(0, eval("rules.wound(b, 30, 0.09)"));
}

TEST_F(CombatRulesTest, WoundsAndFatigueReachCpp) {
    CombatAttack attack;
    attack.weapon.group = "rifle";
    attack.weapon.minDamage = 100;
    attack.weapon.maxDamage = 100;
    attack.weapon.woundChance = 100;
    attack.accuracyBonus = 1000;
    run("math.random = function(a) if a then return a end return 0 end");
    CombatOutcome outcome = rules_.attack(attack);
    ASSERT_TRUE(outcome.ok);
    ASSERT_TRUE(outcome.hit);
    EXPECT_EQ(outcome.damage / 10, outcome.wound);
    EXPECT_GT(outcome.wound, 0);
    EXPECT_FLOAT_EQ(0.25f, outcome.fatigue);
    // The wound makes the pool bleed: half the wound every 5 s for 30 s.
    EXPECT_EQ(outcome.wound / 2, outcome.bleed);
    EXPECT_FLOAT_EQ(5, outcome.bleedInterval);
    EXPECT_FLOAT_EQ(30, outcome.bleedDuration);
}

TEST_F(CombatRulesTest, OnlyWoundsBleed) {
    run("a = {}");
    run("bleed, interval, duration = rules.bleed(a, 'health', 0)");
    EXPECT_DOUBLE_EQ(0, eval("bleed"));
    run("bleed, interval, duration = rules.bleed(a, 'mind', 1)");
    EXPECT_DOUBLE_EQ(1, eval("bleed"));
    EXPECT_DOUBLE_EQ(5, eval("interval"));
    EXPECT_DOUBLE_EQ(30, eval("duration"));
}

TEST_F(CombatRulesTest, IntimidatedDefendersAreEasierToHit) {
    run("a = { attacker = {}, defender = {} }");
    double plain = eval("rules.accuracy(a)");
    run("a.defender.states = { intimidated = true }");
    EXPECT_DOUBLE_EQ(plain + 10, eval("rules.accuracy(a)"));
}

TEST_F(CombatRulesTest, BrawlerMovesRollTheirChance) {
    // Intimidate 1: the command table's 25%, + the brawler's intimidate mod,
    // - the defender's intimidate_defense.
    run("a = { base_chance = 25, attacker = { skill_mods = { intimidate = 20 } },"
        " defender = { skill_mods = { intimidate_defense = 5 } } }");
    run("landed, chance, duration = rules.move('intimidate1', a, 0.39)");
    EXPECT_DOUBLE_EQ(40, eval("chance"));
    EXPECT_DOUBLE_EQ(1, eval("landed and 1 or 0"));
    EXPECT_DOUBLE_EQ(30, eval("duration"));
    run("landed = rules.move('intimidate1', a, 0.41)");
    EXPECT_DOUBLE_EQ(0, eval("landed and 1 or 0"));
    // Taunt has no state; no move is certain.
    run("b = { attacker = { skill_mods = { taunt = 100 } }, defender = {} }");
    run("landed, chance, duration = rules.move('taunt', b, 0)");
    EXPECT_DOUBLE_EQ(95, eval("chance"));
    EXPECT_DOUBLE_EQ(0, eval("duration"));

    std::string kind;
    float range = 0, radius = 0;
    ASSERT_TRUE(rules_.moveReach("warcry1", kind, range, radius));
    EXPECT_EQ("intimidate", kind);
    EXPECT_FLOAT_EQ(15, radius);
    EXPECT_FALSE(rules_.moveReach("berserk1", kind, range, radius));

    CombatAttack attack;
    bool landed = false;
    float chance = 0, duration = 0;
    ASSERT_TRUE(rules_.move("intimidate2", attack, 40, landed, chance, duration));
    EXPECT_FLOAT_EQ(40, chance);
}

TEST_F(CombatRulesTest, BerserkHitsHarderFasterAndIsEasierToHit) {
    // Berserk 1: strength 10, + the berserk mod (Master Brawler 20).
    run("a = { attacker = { skill_mods = { berserk = 20 } } }");
    run("buff, strength, duration = rules.selfBuff('berserk1', a)");
    EXPECT_EQ(1, eval("buff == 'berserk' and 1 or 0"));
    EXPECT_DOUBLE_EQ(30, eval("strength"));
    EXPECT_DOUBLE_EQ(20, eval("duration"));

    run(kCdefLua);
    run("b = { weapon = cdef, attacker = {}, defender = {} }");
    double accuracy = eval("rules.accuracy(b)");
    double delay = eval("rules.delay(b)");
    double damage = eval("rules.damage(b, 1)");
    run("b.attacker.buffs = { berserk = 30 }");
    EXPECT_DOUBLE_EQ(accuracy + 30, eval("rules.accuracy(b)"));
    EXPECT_NEAR(delay * 0.7, eval("rules.delay(b)"), 1e-9);
    EXPECT_GT(eval("rules.damage(b, 1)"), damage);
    // A berserk defender is easier to hit.
    run("b.attacker.buffs = nil; b.defender.buffs = { berserk = 10 }");
    EXPECT_DOUBLE_EQ(accuracy + 10, eval("rules.accuracy(b)"));
}

TEST_F(CombatRulesTest, CenterOfBeingNeedsMeleeAndRaisesDefence) {
    // Novice Brawler: unarmed efficacy 10, duration 5.
    run("a = { weapon = { group = 'unarmed' }, attacker = { skill_mods ="
        " { unarmed_center_of_being_efficacy = 10, center_of_being_duration_unarmed = 5 } } }");
    run("buff, strength, duration = rules.selfBuff('centerofbeing', a)");
    EXPECT_EQ(1, eval("buff == 'center_of_being' and 1 or 0"));
    EXPECT_DOUBLE_EQ(10, eval("strength"));
    EXPECT_DOUBLE_EQ(15, eval("duration"));
    run("a.weapon.group = 'pistol'");
    run("buff, reason = rules.selfBuff('centerofbeing', a)");
    EXPECT_EQ(1, eval("buff == nil and reason == 'melee' and 1 or 0"));

    run("b = { attacker = {}, defender = { buffs = { center_of_being = 10 } } }");
    double centered = eval("rules.accuracy(b)");
    run("b.defender.buffs = nil");
    EXPECT_DOUBLE_EQ(centered + 10, eval("rules.accuracy(b)"));

    CombatAttack attack;
    attack.weapon.group = "unarmed";
    std::string buff, reason;
    float strength = 0, duration = 0;
    EXPECT_FALSE(rules_.selfBuff("centerofbeing", attack, buff, strength, duration, reason));
    EXPECT_EQ("skill", reason);
    attack.attacker.skillMods["berserk"] = 5;
    ASSERT_TRUE(rules_.selfBuff("berserk2", attack, buff, strength, duration, reason));
    EXPECT_EQ("berserk", buff);
    EXPECT_FLOAT_EQ(25, strength);
    // Buffs reach the rules from C++.
    attack.weapon = noobCdef();
    attack.distance = 15;
    CombatOutcome plain = rules_.attack(attack);
    attack.defender.buffs["center_of_being"] = 10;
    CombatOutcome withBuff = rules_.attack(attack);
    ASSERT_TRUE(plain.ok && withBuff.ok);
    EXPECT_FLOAT_EQ(plain.chance - 10, withBuff.chance);
}

TEST_F(CombatRulesTest, HarvestGivesTheTableQuantityPlusSkill) {
    int amount = 0, xp = 0;
    // Womp rat meat (4) by a Novice Scout (creature_harvesting 15).
    ASSERT_TRUE(rules_.harvest(4, 15, amount, xp));
    EXPECT_EQ(4, amount);
    EXPECT_EQ(24, xp);
    // Bantha meat (450) by a master (+80 or so).
    ASSERT_TRUE(rules_.harvest(450, 80, amount, xp));
    EXPECT_EQ(810, amount);
    // A big harvest's XP is capped (krayt corpses gave 2000 for 348 and 400 units).
    EXPECT_EQ(2000, xp);
    // Nothing in the table, nothing harvested.
    ASSERT_TRUE(rules_.harvest(0, 15, amount, xp));
    EXPECT_EQ(0, amount);
    EXPECT_EQ(0, xp);
}

TEST_F(CombatRulesTest, IncapsGrowLongerAndTheThirdKills) {
    bool dies = true;
    int seconds = 0;
    ASSERT_TRUE(rules_.incap(1, dies, seconds));
    EXPECT_FALSE(dies);
    EXPECT_EQ(30, seconds);
    ASSERT_TRUE(rules_.incap(2, dies, seconds));
    EXPECT_FALSE(dies);
    EXPECT_EQ(60, seconds);
    ASSERT_TRUE(rules_.incap(3, dies, seconds));
    EXPECT_TRUE(dies);
    // Three incaps within any 10-minute span kill.
    ASSERT_TRUE(rules_.incapWindow(seconds));
    EXPECT_EQ(600, seconds);
}

TEST_F(CombatRulesTest, AccuracyBonusAddsToTheModifier) {
    run(kCdefLua);
    run("a = { weapon = cdef, distance = 17, attacker = {}, defender = {}, accuracy_bonus = 15 }");
    EXPECT_DOUBLE_EQ(45, eval("rules.accuracy(a)"));
}

TEST_F(CombatRulesTest, EffectsRollTheirChanceLessDefence) {
    run("a = { defender = { skill_mods = { stun_defense = 30 } },"
        " effects = { stun = { chance = 85, duration = 45 }, dizzy = { chance = 100, duration = 0 } } }");
    EXPECT_DOUBLE_EQ(55, eval("rules.effectChance(a, 'stun', 85)"));
    EXPECT_DOUBLE_EQ(100, eval("rules.effectChance(a, 'dizzy', 100)"));
    // A roll of 0.5 lands both (50 < 55, 50 < 100); no duration means 30 s.
    run("landed = rules.effects(a, function() return 0.5 end)");
    EXPECT_DOUBLE_EQ(2, eval("#landed"));
    EXPECT_EQ("stun", evalString("landed[1].name"));
    EXPECT_DOUBLE_EQ(45, eval("landed[1].duration"));
    EXPECT_DOUBLE_EQ(30, eval("landed[2].duration"));
    // A roll of 0.6 misses the stun (60 >= 55).
    run("landed = rules.effects(a, function() return 0.6 end)");
    EXPECT_DOUBLE_EQ(1, eval("#landed"));
    EXPECT_EQ("dizzy", evalString("landed[1].name"));
}

TEST_F(CombatRulesTest, EffectsReachCpp) {
    CombatAttack attack;
    attack.weapon = noobCdef();
    attack.distance = 17;
    attack.special = true;
    attack.accuracyBonus = 200;     // always hits (95%)...
    attack.effects["knockdown"] = CombatEffect(100, 0);
    int knockdowns = 0, hits = 0;
    for (int i = 0; i < 100; ++i) {
        CombatOutcome outcome = rules_.attack(attack);
        ASSERT_TRUE(outcome.ok);
        if (outcome.hit) {
            ++hits;
            ASSERT_EQ(1u, outcome.effects.size());
            EXPECT_EQ("knockdown", outcome.effects[0].first);
            ++knockdowns;
        } else {
            EXPECT_TRUE(outcome.effects.empty());
        }
    }
    EXPECT_EQ(hits, knockdowns);
    EXPECT_GT(hits, 80);
}

TEST(CombatRulesLoadTest, MissingScriptFallsBack) {
    CombatRules rules;
    EXPECT_FALSE(rules.load("no/such/rules.lua"));
    EXPECT_FALSE(rules.isLoaded());
    CombatOutcome outcome = rules.attack(CombatAttack());
    EXPECT_FALSE(outcome.ok);
    CombatWeapon pistol;
    pistol.group = "pistol";
    EXPECT_TRUE(rules.inRange(pistol, 30));
    EXPECT_FALSE(rules.inRange(pistol, 40));
    std::string layout;
    std::vector<double> values;
    EXPECT_FALSE(rules.clientRanges(pistol, layout, values));
}

} // namespace

TEST_F(CombatRulesTest, CreditsScaleWithLevelAndHoldTheJawaDrops) {
    int low = 0, high = 0;
    // Level 6 Jawas dropped 26 and 41, a level 10 healer 94, a level 8 warlord 166.
    ASSERT_TRUE(rules_.credits(6, 0.0f, low));
    ASSERT_TRUE(rules_.credits(6, 0.9999f, high));
    EXPECT_LE(low, 26);
    EXPECT_GE(high, 41);
    ASSERT_TRUE(rules_.credits(10, 0.0f, low));
    ASSERT_TRUE(rules_.credits(10, 0.9999f, high));
    EXPECT_LE(low, 94);
    EXPECT_GE(high, 94);
    ASSERT_TRUE(rules_.credits(8, 0.0f, low));
    ASSERT_TRUE(rules_.credits(8, 0.9999f, high));
    EXPECT_LE(low, 166);
    EXPECT_GE(high, 166);
    // Level 0 counts as 1.
    ASSERT_TRUE(rules_.credits(0, 0.0f, low));
    EXPECT_EQ(4, low);
}
