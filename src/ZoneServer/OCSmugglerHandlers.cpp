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
#include "StateManager.h"
#include "WorldManager.h"
#include "Utils/rand.h"
#include "Utils/logger.h"

#include <algorithm>

#include "DatabaseManager/Database.h"
#include "DatabaseManager/DataBinding.h"
#include "DatabaseManager/DatabaseResult.h"
#include "NetworkManager/MessageFactory.h"
#include "NetworkManager/Message.h"



//=============================================================================================================================
//
// feigndeath
//

// In combat, the smuggler drops as if dead: a roll against the feign_death
// skill mod (Smuggler Combat I gives 45). It works: the creatures fighting
// them lose interest (AttackableCreature skips the feigning) and they lie
// prone until they stand or kneel. It fails: they stay up, the creatures
// keep at them.

void ObjectController::_handleFeignDeath(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    PlayerObject* player = dynamic_cast<PlayerObject*>(mObject);
    if (!player || player->isDead() || player->isIncapacitated())
    {
        return;
    }
    if (!player->states.checkState(CreatureState_Combat))
    {
        gMessageLib->SendSystemMessage(L"You can only feign death in combat.", player);
        return;
    }
    int32 chance = player->getSkillModValue(SMod_feign_death);
    chance = std::max(0, std::min(95, chance));
    int32 roll = static_cast<int32>(gRandom->getRand() % 100);
    if (roll >= chance)
    {
        gMessageLib->SendSystemMessage(L"Your attempt to feign death fails.", player);
        LOG(INFO) << "Feign death by " << player->getId() << " failed (" << roll << " vs " << chance << ")";
        return;
    }
    gStateManager.setCurrentPostureState(player, CreaturePosture_Prone);
    gStateManager.setCurrentActionState(player, CreatureState_FeignDeath);
    gMessageLib->SendSystemMessage(L"You feign death.", player);
    LOG(INFO) << "Feign death by " << player->getId() << " worked (" << roll << " vs " << chance << ")";
}

//=============================================================================================================================




