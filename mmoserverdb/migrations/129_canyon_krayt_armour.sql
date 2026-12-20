-- The canyon krayt dragon's armour, from its examine window in a 2003-05
-- screenshot (swgemu.tafirehawk.com/ScreenShots/, screenShot0128): Armor
-- Rating Heavy; Effectiveness 60% against kinetic, energy, blast, stun,
-- restraint, heat, acid and electricity; Special Protection cold 20%. It
-- had none here (An Empire Divided's table gives no creature armour).
-- Combat reads these (CombatManager: the special protection replaces the
-- effectiveness for cold). Only the canyon krayt dragon (5004, migration
-- 039) is shown; the giant and juvenile krayts keep none until a source
-- turns up.

DELETE na FROM swganh.non_persistent_npc_attributes na
  JOIN swganh.attributes a ON a.id = na.attribute_id
 WHERE na.npc_id = 5004
   AND (a.name = 'armor_rating'
        OR a.name LIKE 'cat\_armor\_effectiveness.%'
        OR a.name LIKE 'cat\_armor\_special\_protection.%'
        OR a.name LIKE 'cat\_armor\_vulnerability.%');

INSERT IGNORE INTO swganh.non_persistent_npc_attributes (npc_id, attribute_id, value, `order`)
  SELECT v.npc_id, a.id, v.value, 0 FROM (
    SELECT 5004 AS npc_id, 'armor_rating' AS name, 'Heavy' AS value
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_kinetic', '60'
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_energy', '60'
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_blast', '60'
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_stun', '60'
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_restraint', '60'
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_elemental_heat', '60'
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_elemental_acid', '60'
    UNION ALL SELECT 5004, 'cat_armor_effectiveness.armor_eff_elemental_electrical', '60'
    UNION ALL SELECT 5004, 'cat_armor_special_protection.armor_eff_elemental_cold', '20'
  ) v JOIN swganh.attributes a ON a.name = v.name;
