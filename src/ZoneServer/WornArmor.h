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

#ifndef ANH_ZONESERVER_WORN_ARMOR_H
#define ANH_ZONESERVER_WORN_ARMOR_H

#include <string>
#include <vector>

#include "ScriptEngine/CombatRules.h"

class CreatureObject;
class Object;
class PlayerObject;

// The armour a creature wears (docs/COMBAT.md, "Players' worn armour"):
// each equipped item from object/tangible/wearables/armor/<kind>/, with the
// body parts it covers, its crafted figures and its encumbrance.
struct WornArmorPiece
{
    WornArmorPiece() : object(0), healthEncumbrance(0), actionEncumbrance(0), mindEncumbrance(0) {}

    Object*             object;
    CombatArmorPiece    combat;
    int                 healthEncumbrance;
    int                 actionEncumbrance;
    int                 mindEncumbrance;
};

// "composite" for object/tangible/wearables/armor/composite/..., "" if the
// model is not armour.
std::string armorKindOf(const std::string& model);

std::vector<WornArmorPiece> wornArmor(CreatureObject* creature);

// Whether putting the armour piece on would leave the player a secondary
// attribute (strength, constitution...) of 0 or less; its name in stat.
bool armorTooHeavy(PlayerObject* player, Object* object, std::string& stat);

// Sums the worn armour's encumbrance into the player's HAM (Ham::setArmorEncumbrance).
void updateArmorEncumbrance(PlayerObject* player, bool sendUpdate = true);

#endif
