/*
---------------------------------------------------------------------------------------
This source file is part of SWG:ANH (Star Wars Galaxies - A New Hope - Server Emulator)

For more information, visit http://www.swganh.com

Copyright (c) 2006 - 2010 The SWG:ANH Team
---------------------------------------------------------------------------------------
Use of this source code is governed by the GPL v3 license that can be found
in the COPYING file or at http://www.gnu.org/licenses/gpl-3.0.html

This library is free software; you can redistribute it and/or
modify it under the terms of the GNU Lesser General Public
License as published by the Free Software Foundation; either
version 2.1 of the License, or (at your option) any later version.

This library is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
Lesser General Public License for more details.

You should have received a copy of the GNU Lesser General Public
License along with this library; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
---------------------------------------------------------------------------------------
*/

#ifndef ANH_ZONESERVER_COMBATMANAGER_H
#define ANH_ZONESERVER_COMBATMANAGER_H

#define gCombatManager	CombatManager::getSingletonPtr()

#include "Utils/bstring.h"
#include "Utils/typedefs.h"
#include "DatabaseManager/DatabaseCallback.h"
#include "ScriptEngine/CombatRules.h"
#include "CreatureEnums.h"

#include <string>
#include <vector>


//=========================================================================================

class Database;
class DatabaseCallback;
class DatabaseResult;
class Weapon;
class CreatureObject;
class CMWeaponGroup;
class ObjectControllerCmdProperties;
class PlayerObject;

typedef	std::vector<CMWeaponGroup*>	WeaponGroups;

//=========================================================================================

class CombatManager : public DatabaseCallback
{
public:

    static CombatManager*	Init(Database* database);
    static CombatManager*	getSingletonPtr() {
        return mSingleton;
    }

    void					handleDatabaseJobComplete(void* ref,DatabaseResult* result);

    uint32					getDefaultAttackAnimation(uint32 weaponGroup);
    BString					getDefaultSpam(uint32 weaponGroup);

    // delayMs, if given, gets the time to the attacker's next attack, from
    // the combat rules (data/script/combat/rules.lua).
    bool					handleAttack(CreatureObject*  attacker,uint64 targetId,ObjectControllerCmdProperties* cmdProperties, uint64* delayMs = 0);
    // Intimidate, Warcry and Taunt (rules.MOVES): their HAM cost, then a roll
    // against each target. False if the move could not be used.
    bool					handleBrawlerMove(PlayerObject* attacker, uint64 targetId, ObjectControllerCmdProperties* cmdProperties);
    // Berserk, Center of Being, Aim and Take Cover: the rules decide
    // (rules.selfBuff).
    bool					handleSelfBuff(PlayerObject* player, ObjectControllerCmdProperties* cmdProperties);
    // Ends the creature's self buffs at once, without messages (cloning).
    void					clearSelfBuffs(CreatureObject* creature);
    // A dizzy creature changing posture may fall (rules.dizzyFall): true if
    // it fell (knocked down, and told); false if it may change posture.
    bool					checkDizzyFall(CreatureObject* creature);

    // Squad Leader: the leader's group members within rules.SQUAD_RANGE
    // (the leader first; just the leader without a group).
    std::vector<PlayerObject*>	squad(PlayerObject* leader);
    // Steady Aim: the aim bonus for the creature's next attack.
    void					grantAim(CreatureObject* creature, float strength);
    // Sets an action state on the creature and removes it after the seconds
    // (Mask Scent, Conceal); a state already timed is timed again.
    void					timeState(CreatureObject* creature, CreatureState state, float seconds);
    // Mask Scent / Conceal: hides the creature from creatures that have not
    // seen it yet, for the rules' time plus the skill points'. False (and a
    // message to the user) in combat.
    bool					hideFromCreatures(PlayerObject* user, CreatureObject* hidden, int32 skillPoints);
    // Rescue: each creature fighting the ally may turn on the rescuer
    // (rules.RESCUE_CHANCE plus the rescue skill points); how many did.
    int						rescue(PlayerObject* rescuer, CreatureObject* ally, int32 skillPoints);

    // The combat rules script, shared with NpcManager.
    CombatRules&			rules() { return mRules; }

    // An attack as the rules see it, from the zone's objects.
    CombatSide				buildSide(CreatureObject* creature);
    CombatWeapon			buildWeapon(Weapon* weapon);

    // Tells the player's client the range data of the weapon in hand, for
    // the target window's accuracy display.
    void					sendWeaponRanges(PlayerObject* player);

    // Logs where a hit on a player landed and the armour there.
    void					logHit(CreatureObject* defender, const CombatOutcome& outcome);
    // The states a hit's effects put the defender in (stun, knockdown...).
    void					applyEffects(CreatureObject* defender, const CombatOutcome& outcome) { _applyEffects(defender, outcome); }
    // The poison or disease a creature's special leaves (rules.dot).
    void					applyDot(CreatureObject* defender, const CombatOutcome& outcome);
    // Whether the creature is poisoned or diseased; cure ends it (false if
    // it was not).
    bool					hasDot(CreatureObject* creature, const std::string& kind) const;
    bool					cureDot(CreatureObject* creature, const std::string& kind);
    // Applies a hit's damage to the pool the rules chose.
    void					applyDamage(CreatureObject* defender, const std::string& pool, int32 damage);
    // The wound and battle fatigue a hit leaves (rules.wound, FATIGUE_PER_HIT).
    void					applyWounds(CreatureObject* defender, const CombatOutcome& outcome);
    // Whether the creature is bleeding; stopBleeding cures it (First Aid)
    // and returns false if it was not bleeding.
    bool					isBleeding(CreatureObject* creature) const;
    bool					stopBleeding(CreatureObject* creature);

    ~CombatManager();

private:

    CombatManager(Database* database);

    // bool					_verifyCombatState(CreatureObject* attacker,CreatureObject* defender);
    bool					_verifyCombatState(CreatureObject* attacker, uint64 defenderId);

    // secondary: another target of an area or cone special, which costs and
    // delays nothing more. Returns 0 hit, 1 miss, kNotPaid if the attacker
    // could not pay for the special.
    static const uint8		kNotPaid = 2;
    uint8					_executeAttack(CreatureObject* attacker,CreatureObject* defender,ObjectControllerCmdProperties *cmdProperties,Weapon* weapon, uint64* delayMs, bool secondary = false);
    // An area or cone special also hits every other target it reaches.
    void					_attackArea(CreatureObject* attacker, CreatureObject* defender, ObjectControllerCmdProperties* cmdProperties, Weapon* weapon);
    // A thrown grenade: its blast hits the others around the target, then
    // the grenade is gone (one use, unless it counts its uses).
    void					_grenadeBlast(CreatureObject* attacker, CreatureObject* defender, ObjectControllerCmdProperties* cmdProperties, Weapon* weapon);
    void					_spendThrown(CreatureObject* attacker, Weapon* weapon);
    // The posture a special leaves the attacker in (Dive Shot: prone...).
    void					_setAttackerEndPosture(CreatureObject* attacker, ObjectControllerCmdProperties* cmdProperties);
    // Whether the attacker may fight this creature: alive, and an attackable
    // creature or a player duelling the attacker.
    bool					_canFight(CreatureObject* attacker, CreatureObject* target);
    // The attack as the rules see it: the sides, the weapon and the command.
    CombatAttack			_buildAttack(CreatureObject* attacker, CreatureObject* defender, ObjectControllerCmdProperties* cmdProperties, Weapon* weapon);
    // Charges a special's HAM costs; false (nothing charged) if the attacker
    // cannot pay them.
    bool					_payCosts(CreatureObject* attacker, const CombatAttack& attack);
    // Applies the effects that landed; timed states are removed again later.
    void					_applyEffects(CreatureObject* defender, const CombatOutcome& outcome);
    // Scheduler callback: removes timed states whose time is up.
    bool					_expireStates(uint64 callTime, void* ref);

    struct TimedState
    {
        uint64	creatureId;
        uint64	state;
        uint64	expires;	// ms, Clock local time
    };
    std::vector<TimedState>	mTimedStates;
    // Self buffs (berserk, Center of Being) and when they end.
    struct TimedBuff
    {
        uint64		creatureId;
        std::string	name;
        float		strength;
        uint64		expires;	// ms, Clock local time
    };
    std::vector<TimedBuff>	mBuffs;
    // Ends one self buff: its state, and a message to a player if told.
    void					_endSelfBuff(CreatureObject* creature, const std::string& name, bool tell);
    // Bleeding: one per creature and pool.
    // Damage over time: bleeding, poison, disease (one per creature, kind
    // and pool).
    struct Bleed
    {
        uint64		creatureId;
        std::string	kind;		// "bleed", "poison", "disease"
        bool		wound;		// wounds the pool rather than damaging it
        uint8		bar;		// HamBar_Health, _Action, _Mind
        int32		perTick;
        uint64		interval;	// ms
        uint64		nextTick;	// ms, Clock local time
        uint64		expires;	// ms, Clock local time
    };
    std::vector<Bleed>		mBleeds;
    // Each player's battle fatigue not yet whole (the rules give fractions).
    std::map<uint64, float>	mFatigueCarry;
    void					_startBleeding(CreatureObject* creature, uint8 bar, int32 perTick, float interval, float duration);
    void					_startDot(CreatureObject* creature, const std::string& kind, bool wound, uint8 bar,
                                      int32 perTick, float interval, float duration);
    void					_tickBleeding(uint64 now);
    // Removes the kind's state (Bleeding, Poisoned, Diseased) and tells a
    // player, once nothing of that kind is left.
    void					_dotEnded(uint64 creatureId, const std::string& kind);
    // Charges a command's flat HAM costs; false (nothing charged) if the
    // creature cannot pay them.
    bool					_payFlatCosts(CreatureObject* creature, ObjectControllerCmdProperties* cmdProperties);

    // A TimedState that stands a creature back up instead of ending a state.
    static const uint64		kStandUp = 0;
    void					_timeStandUp(CreatureObject* creature, uint64 when);

    static bool				mInsFlag;
    static CombatManager*	mSingleton;
    Database*				mDatabase;
    WeaponGroups			mWeaponGroups;
    CombatRules				mRules;
};

//=========================================================================================

#endif


