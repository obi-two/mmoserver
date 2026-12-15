-- The flame thrower (rifle_flame_thrower) was in the rifle group (16), but
-- the commando's flame specials (flameSingle1/2, flameCone1/2) need the
-- flamethrower group (128, command_table.requiredWeaponGroup), so nobody
-- could use them. Moves the default and any flame thrower already made.

UPDATE item_family_attribute_defaults d
  JOIN item_types t ON t.id = d.item_type_id
   SET d.attribute_value = '128'
 WHERE d.attribute_id = 1268
   AND t.object_string = 'object/weapon/ranged/rifle/shared_rifle_flame_thrower.iff';

UPDATE item_attributes ia
  JOIN items i ON i.id = ia.item_id
  JOIN item_types t ON t.id = i.item_type
   SET ia.value = '128'
 WHERE ia.attribute_id = 1268
   AND t.object_string = 'object/weapon/ranged/rifle/shared_rifle_flame_thrower.iff';
