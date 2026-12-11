-- Patrons for Tatooine's other cantinas (ambient life; docs/ROADMAP.md).
--
-- Mos Eisley's cantina (building 1082874) is full: Wuher, Talon Karrde,
-- Muftak, and 28 generic patrons in its main room (commoners, nobles, a
-- Chiss pair, an Ithorian, two Chadra-Fans, a Devaronian, a Nikto, a Quarren
-- and others at the bar, at tables and seated in the booths). The other
-- three (Bestine's 1028644, 1134557 and 1256055) had a few NPCs or none.
-- All four are the same building (object/building/tatooine/
-- shared_cantina_tatooine.iff, one portal layout), so a spot in a room of
-- one is the same spot in the same room of another: the main room is each
-- building's cell 3 (its id + 3, as the snapshot numbers them).
--
-- Each of the three gets Mos Eisley's generic patrons (not its named
-- characters) at their spots, facings and postures, leaving out any spot
-- within 1.5 m of an NPC the cantina has already. RECONSTRUCTED: copied
-- from Mos Eisley's placements, not from the three cantinas' own.
-- Commoners among them wander a little (WanderManager); the seated stay put.
SET @next = (SELECT MAX(id) FROM swganh.persistent_npcs);

INSERT INTO swganh.persistent_npcs
  (id, parentId, family, type, firstName, lastName, posture, moodId, state, cl, faction,
   oX, oY, oZ, oW, x, y, z, planet_id, stf_variable_id, stf_file_id, scale)
SELECT (@next := @next + 1), t.cell, p.family, p.type, p.firstName, p.lastName, p.posture, p.moodId, p.state,
       p.cl, p.faction, p.oX, p.oY, p.oZ, p.oW, p.x, p.y, p.z, p.planet_id, p.stf_variable_id, p.stf_file_id,
       p.scale
  FROM swganh.persistent_npcs p
  JOIN (SELECT 1028647 AS cell UNION ALL SELECT 1134560 UNION ALL SELECT 1256058) t
  WHERE p.parentId = 1082877
    AND p.firstName IS NULL
    AND (p.type LIKE 'object/mobile/shared_dressed_commoner_%'
         OR p.type LIKE 'object/mobile/shared_dressed_noble_%'
         OR p.type LIKE 'object/mobile/shared_dressed_patron_%'
         OR p.type IN ('object/mobile/shared_ithorian_male.iff', 'object/mobile/shared_chadra_fan_male.iff',
                       'object/mobile/shared_chadra_fan_female.iff'))
    AND NOT EXISTS (SELECT 1 FROM swganh.persistent_npcs q
                    WHERE q.parentId = t.cell AND POW(q.x - p.x, 2) + POW(q.z - p.z, 2) < 2.25)
  ORDER BY t.cell, p.id;
