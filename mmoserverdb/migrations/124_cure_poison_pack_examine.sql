-- The single-target poison cure packs (medic_cure_poison_a, item type 1781)
-- said "Condition Cured: Disease" in the examine window; the b and c packs
-- and the area packs already say Poison. Fixes the default and any pack
-- already made.

UPDATE item_family_attribute_defaults
   SET attribute_value = 'Poison'
 WHERE family_id = 22 AND item_type_id = 1781 AND attribute_id = 342;

UPDATE item_attributes ia
  JOIN items i ON i.id = ia.item_id
   SET ia.value = 'Poison'
 WHERE i.item_type = 1781 AND ia.attribute_id = 342;
