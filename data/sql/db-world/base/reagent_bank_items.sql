-- Items the reagent bank takes besides every stackable Trade Goods item and
-- gem: materials that recipes use but that are filed under another type.
--
-- To add your own, insert a row and use `.reload config` (or restart). The
-- item has to stack and have no timer. `category` is where it's listed:
--   1 Parts, 2 Explosives, 3 Devices, 4 Jewelcrafting, 5 Cloth, 6 Leather,
--   7 Metal & Stone, 8 Meat, 9 Herb, 10 Elemental, 11 Other, 12 Enchanting,
--   13 Nether Material, 14 Armor Vellum, 15 Weapon Vellum

CREATE TABLE IF NOT EXISTS `reagent_bank_item` (
    `item_entry` INT UNSIGNED NOT NULL,
    `category` TINYINT UNSIGNED NOT NULL DEFAULT 11,
    `comment` VARCHAR(100) NOT NULL DEFAULT '',
    PRIMARY KEY (`item_entry`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

INSERT IGNORE INTO `reagent_bank_item` (`item_entry`, `category`, `comment`) VALUES
(15423, 6, 'Chimera Leather'),
(15422, 6, 'Frostsaber Leather'),
(25703, 6, 'Zhevra Leather'),
(7428, 6, 'Shadowcat Hide'),
(8368, 6, 'Thick Wolfhide'),
(7287, 6, 'Red Whelp Scale'),
(12607, 6, 'Brilliant Chromatic Scale'),
(12753, 6, 'Skin of Shadow'),
(11754, 4, 'Black Diamond'),
(18335, 4, 'Pristine Black Diamond'),
(11184, 7, 'Blue Power Crystal'),
(11185, 7, 'Green Power Crystal'),
(11186, 7, 'Red Power Crystal'),
(11188, 7, 'Yellow Power Crystal'),
(6522, 8, 'Deviate Fish'),
(13893, 8, 'Large Raw Mightfish'),
(13755, 8, 'Winter Squid'),
(5051, 8, 'Dig Rat'),
(11040, 9, 'Morrowgrain'),
(39970, 9, 'Fire Leaf'),
(4096, 11, 'Coarse Gorilla Hair'),
(8146, 11, 'Wicked Claw'),
(15420, 11, 'Ironfeather'),
(25719, 11, 'Arakkoa Feather'),
(12938, 11, 'Blood of Heroes'),
(5373, 11, 'Lucky Charm'),
(18255, 11, 'Runn Tum Tuber'),
(17194, 11, 'Holiday Spices'),
(5173, 11, 'Deathweed'),
(2928, 11, 'Dust of Decay'),
(8924, 11, 'Dust of Deterioration'),
(8923, 11, 'Essence of Agony'),
(2930, 11, 'Essence of Pain'),
(2931, 11, 'Maiden''s Anguish');
