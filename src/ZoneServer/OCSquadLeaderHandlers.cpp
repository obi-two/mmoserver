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
#include "OCCommonHandlers.h"
#include "PlayerObject.h"
#include "SkillEnums.h"
#include "StateManager.h"
#include "WorldManager.h"
#include "GroupManager.h"
#include "GroupObject.h"

#include "DatabaseManager/Database.h"
#include "DatabaseManager/DataBinding.h"
#include "DatabaseManager/DatabaseResult.h"
#include "NetworkManager/MessageFactory.h"
#include "NetworkManager/Message.h"

#include <algorithm>
#include <string>
#include <vector>

// Squad Leader (docs/COMBAT.md, "Squad Leader"). Each command reaches the
// leader's group members within rules.SQUAD_RANGE, the leader included,
// for the command's costs (command_table). Rally and Boost Morale are not
// in yet: no source we have says what they did.

namespace {

// The leader and the members the command reaches; empty (and told) if the
// command can't be used or its costs can't be paid.
std::vector<PlayerObject*> squadFor(Object* object, ObjectControllerCmdProperties* cmdProperties)
{
    std::vector<PlayerObject*> none;
    PlayerObject* leader = dynamic_cast<PlayerObject*>(object);
    if (!leader || !gCombatManager || leader->isIncapacitated() || leader->isDead())
    {
        return none;
    }
    if (!leader->getGroupId())
    {
        gMessageLib->SendSystemMessage(L"You must be in a group to lead a squad.", leader);
        return none;
    }
    Ham* ham = leader->getHam();
    if (!ham->checkMainPools(cmdProperties->mHealthCost, cmdProperties->mActionCost, cmdProperties->mMindCost))
    {
        gMessageLib->SendSystemMessage(::common::OutOfBand("error_message", "wrong_state"), leader);
        return none;
    }
    if (cmdProperties->mHealthCost) ham->updatePropertyValue(HamBar_Health, HamProperty_CurrentHitpoints, -cmdProperties->mHealthCost);
    if (cmdProperties->mActionCost) ham->updatePropertyValue(HamBar_Action, HamProperty_CurrentHitpoints, -cmdProperties->mActionCost);
    if (cmdProperties->mMindCost) ham->updatePropertyValue(HamBar_Mind, HamProperty_CurrentHitpoints, -cmdProperties->mMindCost);
    return gCombatManager->squad(leader);
}

void tellSquad(const std::vector<PlayerObject*>& members, const std::wstring& text)
{
    for (size_t i = 0; i < members.size(); ++i)
    {
        gMessageLib->SendSystemMessage(text, members[i]);
    }
}

std::wstring nameOf(PlayerObject* player)
{
    std::string name = player->getFirstName().getAnsi();
    return std::wstring(name.begin(), name.end());
}

}



//=============================================================================================================================
//
// sysgroup
//

void ObjectController::_handleSysGroup(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    PlayerObject* leader = dynamic_cast<PlayerObject*>(mObject);
    if (!leader || !gCombatManager)
    {
        return;
    }
    BString text;
    message->getStringUnicode16(text);
    if (!text.getLength())
    {
        gMessageLib->SendSystemMessage(L"Usage: /sysgroup <message>", leader);
        return;
    }
    text.convert(BSTRType_ANSI);
    std::string ansi(text.getAnsi());
    if (!leader->getGroupId())
    {
        gMessageLib->SendSystemMessage(L"You must be in a group to lead a squad.", leader);
        return;
    }
    // Every member of the group on this zone, whatever the distance.
    std::vector<PlayerObject*> members = gCombatManager->squad(leader);
    if (GroupObject* group = gGroupManager->getGroupObject(leader->getGroupId()))
    {
        members.clear();
        for (uint64 id : *group->getPlayerList())
        {
            if (PlayerObject* member = dynamic_cast<PlayerObject*>(gWorldManager->getObjectById(id)))
            {
                members.push_back(member);
            }
        }
    }
    tellSquad(members, L"[Squad] " + nameOf(leader) + L": " + std::wstring(ansi.begin(), ansi.end()));
}

//=============================================================================================================================
//
// steadyaim
//

void ObjectController::_handleSteadyAim(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    std::vector<PlayerObject*> members = squadFor(mObject, cmdProperties);
    if (members.empty())
    {
        return;
    }
    float bonus = 10;
    gCombatManager->rules().constant("AIM_BONUS", bonus);
    bonus += static_cast<float>(members[0]->getSkillModValue(SMod_steadyaim));
    for (size_t i = 0; i < members.size(); ++i)
    {
        gCombatManager->grantAim(members[i], bonus);
    }
    tellSquad(members, nameOf(members[0]) + L" orders a steady aim: your next shot is more accurate.");
    LOG(INFO) << "Steady aim by " << members[0]->getId() << ": +" << bonus << " for " << members.size() << " members";
}

//=============================================================================================================================
//
// volleyfire
//

void ObjectController::_handleVolleyFire(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    PlayerObject* leader = dynamic_cast<PlayerObject*>(mObject);
    if (!leader)
    {
        return;
    }
    uint64 target = targetId ? targetId : leader->getTargetId();
    CreatureObject* defender = dynamic_cast<CreatureObject*>(gWorldManager->getObjectById(target));
    if (!defender || defender == leader)
    {
        gMessageLib->SendSystemMessage(L"You need a target to direct the volley at.", leader);
        return;
    }
    CmdPropertyMap::iterator attack = gObjControllerCmdPropertyMap.find(opOCattack);
    if (attack == gObjControllerCmdPropertyMap.end())
    {
        return;
    }
    std::vector<PlayerObject*> members = squadFor(mObject, cmdProperties);
    if (members.empty())
    {
        return;
    }
    // Each member fires once at the target, the leader's volley mod added
    // to the to-hit (the default attack, its accuracy raised).
    ObjectControllerCmdProperties volley = *attack->second;
    volley.mAccuracyBonus += leader->getSkillModValue(SMod_volley);
    tellSquad(members, nameOf(leader) + L" orders a volley!");
    size_t fired = 0;
    for (size_t i = 0; i < members.size(); ++i)
    {
        if (gCombatManager->handleAttack(members[i], target, &volley))
        {
            ++fired;
        }
    }
    LOG(INFO) << "Volley fire by " << leader->getId() << " at " << target << ": " << fired << " of " << members.size() << " fired";
}

//=============================================================================================================================
//
// formup
//

void ObjectController::_handleFormup(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    std::vector<PlayerObject*> members = squadFor(mObject, cmdProperties);
    if (members.empty())
    {
        return;
    }
    for (size_t i = 0; i < members.size(); ++i)
    {
        if (members[i]->states.checkState(CreatureState_Dizzy))
        {
            gStateManager.removeActionState(members[i], CreatureState_Dizzy);
        }
        if (members[i]->states.checkState(CreatureState_Stunned))
        {
            gStateManager.removeActionState(members[i], CreatureState_Stunned);
        }
    }
    tellSquad(members, nameOf(members[0]) + L" orders the squad to form up.");
}

//=============================================================================================================================
//
// boostmorale
//

void ObjectController::_handleBoostMorale(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    if (PlayerObject* leader = dynamic_cast<PlayerObject*>(mObject))
    {
        gMessageLib->SendSystemMessage(L"Boost Morale is not in yet.", leader);
    }
}

//=============================================================================================================================
//
// rally
//

void ObjectController::_handleRally(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    if (PlayerObject* leader = dynamic_cast<PlayerObject*>(mObject))
    {
        gMessageLib->SendSystemMessage(L"Rally is not in yet.", leader);
    }
}

//=============================================================================================================================
//
// retreat
//

void ObjectController::_handleRetreat(uint64 targetId,Message* message,ObjectControllerCmdProperties* cmdProperties)
{
    std::vector<PlayerObject*> members = squadFor(mObject, cmdProperties);
    if (members.empty())
    {
        return;
    }
    CmdPropertyMap::iterator burst = gObjControllerCmdPropertyMap.find(opOCburstrun);
    if (burst == gObjControllerCmdPropertyMap.end())
    {
        return;
    }
    tellSquad(members, nameOf(members[0]) + L" orders a retreat!");
    // A member already running or still tired is told so by the burst run.
    for (size_t i = 0; i < members.size(); ++i)
    {
        HandleBurstRun(members[i], NULL, message, burst->second);
    }
}

//=============================================================================================================================




