-- Uncrafted armour shows its protection (docs/COMBAT.md, "Players' worn
-- armour and encumbrance"). Armour nobody crafted (looted, spawned, given by
-- a CSR) carried "-" for its rating, protections, vulnerabilities and
-- encumbrance, and "###/###" for its condition: the placeholders of the item
-- defaults. The combat rules already protect with the armour table (An
-- Empire Divided p. 394, rules.ARMOR_KINDS) for such pieces; this shows the
-- same in the examine window. Each piece keeps only the rows that apply:
-- Effectiveness for the types at the kind's generic value, Special
-- Protection for its other numbers, Vulnerability for the types it does not
-- protect against. Its rating is Light (p. 388). Kinds the table lacks get
-- rules.DEFAULT_ARMOR_KIND (15, nothing against stun; reconstructed). The
-- encumbrance rows go (no source gives them for these pieces: none), and so
-- does the "###/###" condition row, so the window shows the item's real
-- condition. Crafted armour (with armor_effectiveness) is left alone.

CREATE TEMPORARY TABLE armor_kind_rows (
  kind VARCHAR(64) NOT NULL,
  attribute_id INT UNSIGNED NOT NULL,
  value VARCHAR(16) NOT NULL,
  PRIMARY KEY (kind, attribute_id)
);
INSERT INTO armor_kind_rows (kind, attribute_id, value) VALUES
  ('bone', 2028, '0%'),
  ('bone', 2020, '20%'),
  ('bone', 2030, '0%'),
  ('bone', 2031, '0%'),
  ('bone', 2032, '0%'),
  ('bone', 2033, '0%'),
  ('bone', 2034, '0%'),
  ('bone', 2017, '10%'),
  ('bone', 2018, '10%'),
  ('chitin', 2019, '25%'),
  ('chitin', 2011, '15%'),
  ('chitin', 2012, '15%'),
  ('chitin', 2031, '0%'),
  ('chitin', 2032, '0%'),
  ('chitin', 2033, '0%'),
  ('chitin', 2016, '15%'),
  ('chitin', 2035, '0%'),
  ('chitin', 2018, '15%'),
  ('composite', 2010, '20%'),
  ('composite', 2011, '20%'),
  ('composite', 2012, '20%'),
  ('composite', 2031, '0%'),
  ('composite', 2014, '20%'),
  ('composite', 2015, '20%'),
  ('composite', 2016, '20%'),
  ('composite', 2017, '20%'),
  ('composite', 2018, '20%'),
  ('mandalorian', 2010, '25%'),
  ('mandalorian', 2011, '25%'),
  ('mandalorian', 2021, '35%'),
  ('mandalorian', 2031, '0%'),
  ('mandalorian', 2014, '25%'),
  ('mandalorian', 2033, '0%'),
  ('mandalorian', 2016, '25%'),
  ('mandalorian', 2017, '25%'),
  ('mandalorian', 2018, '25%'),
  ('marauder', 2019, '25%'),
  ('marauder', 2011, '15%'),
  ('marauder', 2012, '15%'),
  ('marauder', 2031, '0%'),
  ('marauder', 2014, '15%'),
  ('marauder', 2033, '0%'),
  ('marauder', 2016, '15%'),
  ('marauder', 2035, '0%'),
  ('marauder', 2018, '15%'),
  ('marine', 2010, '30%'),
  ('marine', 2011, '30%'),
  ('marine', 2012, '30%'),
  ('marine', 2031, '0%'),
  ('marine', 2032, '0%'),
  ('marine', 2015, '30%'),
  ('marine', 2034, '0%'),
  ('marine', 2017, '30%'),
  ('marine', 2018, '30%'),
  ('padded', 2010, '15%'),
  ('padded', 2011, '15%'),
  ('padded', 2021, '25%'),
  ('padded', 2031, '0%'),
  ('padded', 2032, '0%'),
  ('padded', 2015, '15%'),
  ('padded', 2034, '0%'),
  ('padded', 2017, '15%'),
  ('padded', 2018, '15%'),
  ('stormtrooper', 2010, '30%'),
  ('stormtrooper', 2011, '30%'),
  ('stormtrooper', 2012, '30%'),
  ('stormtrooper', 2031, '0%'),
  ('stormtrooper', 2014, '30%'),
  ('stormtrooper', 2033, '0%'),
  ('stormtrooper', 2016, '30%'),
  ('stormtrooper', 2035, '0%'),
  ('stormtrooper', 2018, '30%'),
  ('tantel', 2010, '10%'),
  ('tantel', 2020, '20%'),
  ('tantel', 2030, '0%'),
  ('tantel', 2031, '0%'),
  ('tantel', 2014, '10%'),
  ('tantel', 2015, '10%'),
  ('tantel', 2034, '0%'),
  ('tantel', 2035, '0%'),
  ('tantel', 2018, '10%'),
  ('ubese', 2019, '20%'),
  ('ubese', 2011, '15%'),
  ('ubese', 2012, '15%'),
  ('ubese', 2031, '0%'),
  ('ubese', 2032, '0%'),
  ('ubese', 2033, '0%'),
  ('ubese', 2016, '15%'),
  ('ubese', 2017, '15%'),
  ('ubese', 2018, '15%'),
  ('zam', 2010, '10%'),
  ('zam', 2029, '0%'),
  ('zam', 2021, '5%'),
  ('zam', 2031, '0%'),
  ('zam', 2023, '20%'),
  ('zam', 2015, '10%'),
  ('zam', 2034, '0%'),
  ('zam', 2017, '10%'),
  ('zam', 2018, '10%'),
  ('', 2010, '15%'),
  ('', 2011, '15%'),
  ('', 2012, '15%'),
  ('', 2031, '0%'),
  ('', 2014, '15%'),
  ('', 2015, '15%'),
  ('', 2016, '15%'),
  ('', 2017, '15%'),
  ('', 2018, '15%');

-- Armour item types and their kind ('' when not in the table).
CREATE TEMPORARY TABLE armor_types AS
  SELECT t.id AS item_type_id,
         IF(k.kind IS NULL, '', k.kind) AS kind
  FROM swganh.item_types t
  LEFT JOIN (SELECT DISTINCT kind FROM armor_kind_rows WHERE kind <> '') k
    ON k.kind = SUBSTRING_INDEX(SUBSTRING_INDEX(t.object_string, 'wearables/armor/', -1), '/', 1)
  WHERE t.object_string LIKE 'object/tangible/wearables/armor/%';

-- The item defaults: values for the rows that apply, the rest removed.
UPDATE swganh.item_family_attribute_defaults d
  JOIN armor_types a ON a.item_type_id = d.item_type_id
  JOIN armor_kind_rows r ON r.kind = a.kind AND r.attribute_id = d.attribute_id
  SET d.attribute_value = r.value;
DELETE d FROM swganh.item_family_attribute_defaults d
  JOIN armor_types a ON a.item_type_id = d.item_type_id
  LEFT JOIN armor_kind_rows r ON r.kind = a.kind AND r.attribute_id = d.attribute_id
  WHERE r.kind IS NULL
    AND (d.attribute_id BETWEEN 2010 AND 2036 OR d.attribute_id IN (198, 2082, 2083, 2084));
UPDATE swganh.item_family_attribute_defaults d
  JOIN armor_types a ON a.item_type_id = d.item_type_id
  SET d.attribute_value = 'Light'
  WHERE d.attribute_id = 73 AND d.attribute_value = '-';

-- Armour already in the world that nobody crafted.
CREATE TEMPORARY TABLE armor_items AS
  SELECT i.id AS item_id, a.kind
  FROM swganh.items i
  JOIN armor_types a ON a.item_type_id = i.item_type
  WHERE NOT EXISTS (SELECT 1 FROM swganh.item_attributes c
                    WHERE c.item_id = i.id AND c.attribute_id = 64);
UPDATE swganh.item_attributes ia
  JOIN armor_items a ON a.item_id = ia.item_id
  JOIN armor_kind_rows r ON r.kind = a.kind AND r.attribute_id = ia.attribute_id
  SET ia.value = r.value;
DELETE ia FROM swganh.item_attributes ia
  JOIN armor_items a ON a.item_id = ia.item_id
  LEFT JOIN armor_kind_rows r ON r.kind = a.kind AND r.attribute_id = ia.attribute_id
  WHERE r.kind IS NULL
    AND (ia.attribute_id BETWEEN 2010 AND 2036 OR ia.attribute_id IN (198, 2082, 2083, 2084));
UPDATE swganh.item_attributes ia
  JOIN armor_items a ON a.item_id = ia.item_id
  SET ia.value = 'Light'
  WHERE ia.attribute_id = 73 AND ia.value = '-';

DROP TEMPORARY TABLE armor_items;
DROP TEMPORARY TABLE armor_types;
DROP TEMPORARY TABLE armor_kind_rows;
