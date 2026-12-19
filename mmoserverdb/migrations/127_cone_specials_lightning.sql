-- Cone specials stored as single-target: flameCone1/2, fireAcidCone1/2,
-- fireLightningCone1/2 (commando, bounty hunter) and fanShot had a cone
-- angle but area_shape 'single', so they only ever hit the target. They
-- become cones as long as the weapon's reach, as wide at the far end as
-- their angle gives (2 x length x tan(angle / 2)): flame thrower 20 m,
-- acid and lightning rifles and pistols 64 m.
UPDATE command_table SET area_shape = 'cone', area_length = 20, area_width = 11
 WHERE commandname IN ('flameCone1', 'flameCone2');
UPDATE command_table SET area_shape = 'cone', area_length = 64, area_width = 34
 WHERE commandname IN ('fireAcidCone1', 'fireAcidCone2');
UPDATE command_table SET area_shape = 'cone', area_length = 64, area_width = 74
 WHERE commandname IN ('fireLightningCone1', 'fireLightningCone2', 'fanShot');

-- The lightning rifle is in the rifle group (16), but its specials asked for
-- the launcher group (512), so the bounty hunter could never fire them. The
-- rules now name the lightning rifle for them (rules.SPECIAL_WEAPONS).
UPDATE command_table SET requiredWeaponGroup = 0
 WHERE commandname IN ('fireLightningSingle1', 'fireLightningSingle2', 'fireLightningCone1', 'fireLightningCone2');
