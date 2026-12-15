-- Migration 123 gave uncrafted armour a Light rating (p. 388) where the
-- examine row said '-'. Bone, chitin, composite, bounty hunter, Ithorian,
-- Kashyyykian, Mandalorian and marauder armour had an empty value instead,
-- so their examine window still showed a blank Armor Rating. Combat already
-- treated them as Light (rules.WORN_ARMOR_RATING); this fixes the examine
-- window, for the defaults and for armour already in the world. Crafted
-- armour (it has armor_effectiveness, attribute 64) keeps its own rating.

UPDATE item_family_attribute_defaults d
  JOIN item_types t ON t.id = d.item_type_id
   SET d.attribute_value = 'Light'
 WHERE d.attribute_id = 73
   AND TRIM(d.attribute_value) = ''
   AND t.object_string LIKE 'object/tangible/wearables/armor/%';

UPDATE item_attributes ia
  JOIN items i ON i.id = ia.item_id
  JOIN item_types t ON t.id = i.item_type
   SET ia.value = 'Light'
 WHERE ia.attribute_id = 73
   AND TRIM(ia.value) = ''
   AND t.object_string LIKE 'object/tangible/wearables/armor/%'
   AND NOT EXISTS (SELECT 1 FROM item_attributes c
                    WHERE c.item_id = ia.item_id AND c.attribute_id = 64);
