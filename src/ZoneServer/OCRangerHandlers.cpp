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

#include "ObjectController.h"
#include "ObjectControllerOpcodes.h"
#include "ObjectControllerCommandMap.h"
#include "MessageLib/MessageLib.h"
#include "CombatManager.h"
#include "PlayerObject.h"
#include "SkillEnums.h"
#include "WorldManager.h"
#include "AttackableCreature.h"

#include "DatabaseManager/Database.h"
#include "DatabaseManager/DataBinding.h"
#include "DatabaseManager/DatabaseResult.h"
#include "NetworkManager/MessageFactory.h"
#include "NetworkManager/Message.h"



//=============================================================================================================================
//
// areatrack
//

void ObjectController::_handleAreaTrack(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
}

//=============================================================================================================================
//
// conceal
//

// Hides the ranger, or the player they target, from creatures for a while
// (camouflage skill mod; CombatManager::hideFromCreatures). The camouflage
// kit the guides mention is not asked for yet.
void ObjectController::_handleConceal(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    PlayerObject* ranger = dynamic_cast<PlayerObject*>(mObject);
    if (!ranger || ranger->isDead() || ranger->isIncapacitated())
    {
        return;
    }
    PlayerObject* target = dynamic_cast<PlayerObject*>(gWorldManager->getObjectById(targetId));
    if (!target || target->isDead() || target->isIncapacitated())
    {
        target = ranger;
    }
    if (gCombatManager->hideFromCreatures(ranger, target, ranger->getSkillModValue(SMod_camouflage)))
    {
        gMessageLib->SendSystemMessage(L"You blend into your surroundings.", target);
        if (target != ranger)
        {
            gMessageLib->SendSystemMessage(L"You conceal your companion.", ranger);
        }
    }
}

//=============================================================================================================================
//
// rescue
//

// Draws the creatures fighting the targeted ally onto the ranger (rescue
// skill mod; CombatManager::rescue).
void ObjectController::_handleRescue(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    PlayerObject* ranger = dynamic_cast<PlayerObject*>(mObject);
    if (!ranger || ranger->isDead() || ranger->isIncapacitated())
    {
        return;
    }
    CreatureObject* ally = dynamic_cast<CreatureObject*>(gWorldManager->getObjectById(targetId));
    if (!ally || ally == ranger || dynamic_cast<AttackableCreature*>(ally))
    {
        gMessageLib->SendSystemMessage(L"Target an ally to rescue.", ranger);
        return;
    }
    int turned = gCombatManager->rescue(ranger, ally, ranger->getSkillModValue(SMod_rescue));
    gMessageLib->SendSystemMessage(turned ? L"You draw the attack onto yourself." : L"Your rescue attempt fails.", ranger);
}

//=============================================================================================================================




