-- Medicine with no Uses Remaining: the cure, state, enhancement and revive
-- packs and the fire blanket had a blank counter_uses_remaining (or none),
-- so a use never used them up (Medicine::ConsumeUse read 0 and counted
-- down past it). Gives their defaults 10 uses, as the A stimpack and wound
-- packs have; a reconstruction, crafted packs take theirs from crafting.
-- Packs already made with a blank count get 10 too.

-- Defaults with a blank value.
UPDATE item_family_attribute_defaults
   SET attribute_value = '10'
 WHERE family_id = 22 AND attribute_id = 23 AND TRIM(attribute_value) = '';

-- Defaults with none: the cure, state, enhancement and revive packs and the
-- fire blanket (medicine/crafted, not the pet, droid or grenade items).
INSERT INTO item_family_attribute_defaults
       (family_id, item_type_id, attribute_id, attribute_value, attribute_value_max, attribute_order, attribute_type)
SELECT 22, t.id, 23, '10', '', 3, 0
  FROM item_types t
 WHERE t.object_string LIKE 'object/tangible/medicine/crafted/shared_med%'
   AND EXISTS (SELECT 1 FROM item_family_attribute_defaults d
                WHERE d.family_id = 22 AND d.item_type_id = t.id)
   AND NOT EXISTS (SELECT 1 FROM item_family_attribute_defaults d
                    WHERE d.family_id = 22 AND d.item_type_id = t.id AND d.attribute_id = 23);

-- Packs already made with a blank count.
UPDATE item_attributes ia
  JOIN items i ON i.id = ia.item_id
   SET ia.value = '10'
 WHERE ia.attribute_id = 23 AND TRIM(ia.value) = ''
   AND i.item_family = 22;
