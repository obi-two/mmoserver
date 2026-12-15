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

#include "WornArmor.h"

#include "CombatManager.h"
#include "CreatureObject.h"
#include "EquipManager.h"
#include "Ham.h"
#include "PlayerObject.h"

#include "Utils/logger.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

namespace {

const char kArmorFolder[] = "wearables/armor/";

// Where an item worn in a slot protects (rules.HIT_LOCATIONS).
struct SlotLocation { uint64 slot; const char* location; };
const SlotLocation kSlotLocations[] = {
    { CreatureEquipSlot_Hat,                    "head" },
    { CreatureEquipSlot_Chest1,                 "chest" },
    { CreatureEquipSlot_Chest2,                 "chest" },
    { CreatureEquipSlot_Bicep_Left,             "bicep_l" },
    { CreatureEquipSlot_Bicep_Right,            "bicep_r" },
    { CreatureEquipSlot_Bracer_Lower_Left,      "bracer_l" },
    { CreatureEquipSlot_Bracer_Upper_Left,      "bracer_l" },
    { CreatureEquipSlot_Bracer_Lower_Right,     "bracer_r" },
    { CreatureEquipSlot_Bracer_Upper_Right,     "bracer_r" },
    { CreatureEquipSlot_Gloves,                 "hands" },
    { CreatureEquipSlot_Pants1,                 "legs" },
    { CreatureEquipSlot_Pants2,                 "legs" },
    { CreatureEquipSlot_Shoes,                  "feet" },
};

// Where a piece protects, by its name: the item's slots in the database
// are not always right (a padded helmet without the hat slot), the names
// are the client's.
struct NameLocation { const char* part; const char* location; };
const NameLocation kNameLocations[] = {
    { "helmet", "head" },
    { "chest_plate", "chest" }, { "shirt", "chest" }, { "jacket", "chest" },
    { "bicep_l", "bicep_l" }, { "bicep_r", "bicep_r" },
    { "bracer_l", "bracer_l" }, { "bracer_r", "bracer_r" },
    { "gloves", "hands" },
    { "leggings", "legs" }, { "pants", "legs" },
    { "boots", "feet" }, { "shoes", "feet" },
};

std::string lower(std::string s)
{
    for (size_t i = 0; i < s.size(); ++i)
    {
        s[i] = static_cast<char>(tolower(static_cast<unsigned char>(s[i])));
    }
    return s;
}

// A number attribute; 0 when missing or not a number ("-" on an item
// nobody crafted).
float number(Object* object, const char* key)
{
    if (!object->hasAttribute(key))
    {
        return 0;
    }
    return static_cast<float>(atof(object->getAttribute<std::string>(key).c_str()));
}

// The first of the keys the item has a number for.
float firstNumber(Object* object, const char* a, const char* b)
{
    float value = number(object, a);
    return value != 0 ? value : number(object, b);
}

int ratingOf(Object* object)
{
    if (!object->hasAttribute("armor_rating"))
    {
        return 0;
    }
    std::string rating = lower(object->getAttribute<std::string>("armor_rating"));
    if (rating == "light") return 1;
    if (rating == "medium") return 2;
    if (rating == "heavy") return 3;
    return atoi(rating.c_str());
}

} // namespace

std::string armorKindOf(const std::string& model)
{
    std::string m = lower(model);
    size_t at = m.find(kArmorFolder);
    if (at == std::string::npos)
    {
        return "";
    }
    at += sizeof(kArmorFolder) - 1;
    size_t end = m.find('/', at);
    if (end == std::string::npos)
    {
        return "";
    }
    return m.substr(at, end - at);
}

static bool armorPieceOf(Object* object, uint64 slotMask, WornArmorPiece& piece)
{
    std::string kind = armorKindOf(object->getModelString().getAnsi());
    if (kind.empty())
    {
        return false;
    }
    piece.object = object;
    piece.combat.kind = kind;
    std::string model = lower(object->getModelString().getAnsi());
    std::string name = model.substr(model.rfind('/') + 1);
    for (size_t i = 0; i < sizeof(kNameLocations) / sizeof(kNameLocations[0]); ++i)
    {
        if (name.find(kNameLocations[i].part) != std::string::npos)
        {
            piece.combat.locations.push_back(kNameLocations[i].location);
            break;
        }
    }
    const bool byName = !piece.combat.locations.empty();
    for (size_t i = 0; !byName && i < sizeof(kSlotLocations) / sizeof(kSlotLocations[0]); ++i)
    {
        if ((slotMask & kSlotLocations[i].slot) == kSlotLocations[i].slot)
        {
            const std::string location = kSlotLocations[i].location;
            if (std::find(piece.combat.locations.begin(), piece.combat.locations.end(), location) == piece.combat.locations.end())
            {
                piece.combat.locations.push_back(location);
            }
        }
    }
    piece.combat.armorRating = ratingOf(object);
    // Crafted armour: armor_effectiveness and armor_special_effectiveness
    // (the armour schematics). Encumbrance: the schematics' names, else the
    // examine category's.
    piece.combat.effectiveness = number(object, "armor_effectiveness");
    piece.combat.specialEffectiveness = number(object, "armor_special_effectiveness");
    piece.healthEncumbrance = static_cast<int>(firstNumber(object, "armor_health_encumbrance", "cat_armor_encumbrance.armor_health_encumbrance"));
    piece.actionEncumbrance = static_cast<int>(firstNumber(object, "armor_action_encumbrance", "cat_armor_encumbrance.armor_action_encumbrance"));
    piece.mindEncumbrance = static_cast<int>(firstNumber(object, "armor_mind_encumbrance", "cat_armor_encumbrance.armor_mind_encumbrance"));
    // Armour nobody crafted has no encumbrance of its own: the rules'
    // estimate for its kind, by where it is worn.
    if (!object->hasAttribute("armor_effectiveness")
        && piece.healthEncumbrance == 0 && piece.actionEncumbrance == 0 && piece.mindEncumbrance == 0
        && gCombatManager)
    {
        for (size_t i = 0; i < piece.combat.locations.size(); ++i)
        {
            int health = 0, action = 0, mind = 0;
            gCombatManager->rules().armorEncumbrance(kind, piece.combat.locations[i], health, action, mind);
            piece.healthEncumbrance += health;
            piece.actionEncumbrance += action;
            piece.mindEncumbrance += mind;
        }
    }
    return true;
}

std::vector<WornArmorPiece> wornArmor(CreatureObject* creature)
{
    std::vector<WornArmorPiece> pieces;
    EquipManager* equip = creature ? creature->getEquipManager() : 0;
    if (!equip)
    {
        return pieces;
    }

    // An item is in the slot map once per slot it takes.
    std::map<Object*, uint64> slots;
    SlotMap* map = equip->getSlotMap();
    for (SlotMap::iterator it = map->begin(); it != map->end(); ++it)
    {
        if (it->second)
        {
            slots[it->second] |= static_cast<uint64>(it->first);
        }
    }

    for (std::map<Object*, uint64>::iterator it = slots.begin(); it != slots.end(); ++it)
    {
        WornArmorPiece piece;
        if (armorPieceOf(it->first, it->second, piece))
        {
            pieces.push_back(piece);
        }
    }
    return pieces;
}

bool armorTooHeavy(PlayerObject* player, Object* object, std::string& stat)
{
    WornArmorPiece added;
    if (!player || !armorPieceOf(object, object->getEquipSlotMask(), added))
    {
        return false;
    }
    int totals[3] = { added.healthEncumbrance, added.actionEncumbrance, added.mindEncumbrance };
    std::vector<WornArmorPiece> pieces = wornArmor(player);
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        // A piece in the same slot comes off for the new one.
        if (pieces[i].object == object || (pieces[i].object->getEquipSlotMask() & object->getEquipSlotMask()))
        {
            continue;
        }
        totals[0] += std::max(0, pieces[i].healthEncumbrance);
        totals[1] += std::max(0, pieces[i].actionEncumbrance);
        totals[2] += std::max(0, pieces[i].mindEncumbrance);
    }
    // The two secondaries each pool's encumbrance lowers (Ham::setArmorEncumbrance).
    static const struct { uint8 bar; const char* name; } kBars[3][2] = {
        { { HamBar_Strength, "strength" }, { HamBar_Constitution, "constitution" } },
        { { HamBar_Quickness, "quickness" }, { HamBar_Stamina, "stamina" } },
        { { HamBar_Focus, "focus" }, { HamBar_Willpower, "willpower" } },
    };
    Ham* ham = player->getHam();
    for (int pool = 0; pool < 3; ++pool)
    {
        for (int j = 0; j < 2; ++j)
        {
            int room = ham->getPropertyValue(kBars[pool][j].bar, HamProperty_MaxHitpoints)
                     - ham->getPropertyValue(kBars[pool][j].bar, HamProperty_Wounds);
            if (totals[pool] >= room)
            {
                stat = kBars[pool][j].name;
                return true;
            }
        }
    }
    return false;
}

void updateArmorEncumbrance(PlayerObject* player, bool sendUpdate)
{
    if (!player)
    {
        return;
    }
    int health = 0, action = 0, mind = 0;
    std::vector<WornArmorPiece> pieces = wornArmor(player);
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        health += std::max(0, pieces[i].healthEncumbrance);
        action += std::max(0, pieces[i].actionEncumbrance);
        mind += std::max(0, pieces[i].mindEncumbrance);
    }
    Ham* ham = player->getHam();
    if (ham->getArmorEncumbrance(0) != health || ham->getArmorEncumbrance(1) != action || ham->getArmorEncumbrance(2) != mind)
    {
        LOG(INFO) << "Armour encumbrance " << player->getId() << ": health " << health
                  << ", action " << action << ", mind " << mind << " (" << pieces.size() << " pieces)";
    }
    ham->setArmorEncumbrance(health, action, mind, sendUpdate);
    LOG(INFO) << "Secondaries " << player->getId() << " now (current/max): str "
              << ham->getPropertyValue(HamBar_Strength, HamProperty_CurrentHitpoints) << "/" << ham->getPropertyValue(HamBar_Strength, HamProperty_MaxHitpoints)
              << ", con " << ham->getPropertyValue(HamBar_Constitution, HamProperty_CurrentHitpoints) << "/" << ham->getPropertyValue(HamBar_Constitution, HamProperty_MaxHitpoints)
              << ", qui " << ham->getPropertyValue(HamBar_Quickness, HamProperty_CurrentHitpoints) << "/" << ham->getPropertyValue(HamBar_Quickness, HamProperty_MaxHitpoints)
              << ", sta " << ham->getPropertyValue(HamBar_Stamina, HamProperty_CurrentHitpoints) << "/" << ham->getPropertyValue(HamBar_Stamina, HamProperty_MaxHitpoints)
              << ", foc " << ham->getPropertyValue(HamBar_Focus, HamProperty_CurrentHitpoints) << "/" << ham->getPropertyValue(HamBar_Focus, HamProperty_MaxHitpoints)
              << ", wil " << ham->getPropertyValue(HamBar_Willpower, HamProperty_CurrentHitpoints) << "/" << ham->getPropertyValue(HamBar_Willpower, HamProperty_MaxHitpoints)
              << (sendUpdate ? " (sent)" : " (not sent)");
}
