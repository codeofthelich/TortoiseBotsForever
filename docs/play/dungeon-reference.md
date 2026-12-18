---
id: play-dungeon-reference
title: ForeverCore 5-Man Dungeon Reference
category: play
summary: The dungeon plans the run leader uses on ForeverCore, with each plan's map and boss order, and the dungeons that have no plan yet.
tags: [dungeon, reference, bosses, instances, plans]
relates_to:
  - play-dungeons-and-raids
  - play-dungeon-run-leader
  - play-known-limitations
---

# ForeverCore 5-Man Dungeon Reference

Companion bots follow you through a dungeon; they do not explore or clear it on their own. The exception is the [dungeon run leader](dungeon-run-leader.md) (`.tb run`, a GameMaster command, on by default but still work in progress): it walks a stored dungeon route by itself ([settings](../server/settings/dungeons-raids.md#aiplayerbotdungeonselfclear)).

- Every route is a plan in the world database; the table below lists the plans the Forever install ships.
- Creature entries are Forever world-database entries, not Turtle WoW entries.
- Boss order is the order of the plan's boss steps. An optional or event boss the plan does not mark as a step is not listed.
- The plan rows' own `comment` column records their export state: `shadowfang_keep` is marked `live-checked`, `ragefire_chasm` and `wailing_caverns` are `mapped (not live-checked)`, and the rest are `draft`. Treat a draft plan as likely to get stuck.
- The run status column also carries the proof state. `Proven` means a full self-driven run finished every step and killed every listed boss the run does not waive (a waived boss is named in the row), at the level and date shown; such a plan can still carry a `draft` comment until it is exported again.
- At load the module refuses a plan this world cannot run — a map, creature, object or item the world database does not have, or a unit row standing away from its creature's spawn — with one server-log line (`ai_dungeon_plan: plan '<name>' refused: ...`). The rest of the plans load normally.

For general pulling, crowd control, and wipe recovery tactics, see the [Dungeon & Raid Tactics Guide](dungeons-and-raids.md).

## Shipped plans

| Dungeon | Map | Plan | Bosses in plan order | Run status |
| :--- | :---: | :--- | :--- | :--- |
| Ragefire Chasm | 389 | `ragefire_chasm` | Oggleflint (11517), Taragaman the Hungerer (11520), Jergosh the Invoker (11518), Bazzalan (11519) | Mapped (not live-checked) |
| Wailing Caverns | 43 | `wailing_caverns` | Kresh (3653), Lord Cobrahn (3669), Lord Pythas (3670), Skum (3674), Lord Serpentis (3673), Verdan the Everliving (5775), Mutanus the Devourer (3654) | Mapped (not live-checked) |
| The Deadmines | 36 | `deadmines` | Rhahk'Zor (644), Sneed's Shredder (642), Gilnid (1763), Mr. Smite (646), Captain Greenskin (647), Edwin VanCleef (639) | Draft (not mapped, not live-checked) |
| Blackfathom Deeps | 48 | `blackfathom_deeps` | Ghamoo-ra (4887), Lady Sarevess (4831), Gelihast (6243), Old Serra'kis (4830), Twilight Lord Kelris (4832), Aku'mai (4829) | Proven: full run, level 26, 2026-12-15 (Old Serra'kis left alone); the party starts at the instance entrance, walks the cave route to the first pool and pulls the packs on it; the 40 rows that stand in deep water (the entrance pool, the Ghamoo-ra basin and Old Serra'kis's pools) carry the swim flag, so the swim mode is on for this map whatever `AiPlayerbot.DungeonRunSwim` says (a flagged boss row is swum to too; Old Serra'kis stands in 19 yd of water that no straight swim or navmesh hop from the north pool reaches, so after the north pool the plan walks back along three ledge rows to the middle pool and swims a 15-point route of flagged rows (about 175 yd, west around the rock bands and through a ridge opening) to 8 yd from him, and he is pulled from the water; if a swim fails the run takes the stand search as before) |
| Blackrock Depths | 230 | `blackrock_depths` | High Interrogator Gerstahn (9018), Houndmaster Grebmar (9319), Bael'Gar (9016), General Angerforge (9033), Golem Lord Argelmach (8983), Lord Incendius (9017), Fineous Darkvire (9056), Ambassador Flamelash (9156), Magmus (9938), Emperor Dagran Thaurissan (9019) | Draft (not mapped, not live-checked) |
| Blackmaw Hold | 2974 | `blackmaw_hold` | Impaan (247206), Tunnelweb Matriarch (250034), Withermaw (247195), Bonesnout (247198), Unbound Spirit (247231), Elder Shaman Bloodmane (247209), Blackmaw Behemoth with Clawbert (247207, 247996), Varrox (247234) | Offline only. For an assembled bot party, use `.tb tele party <leader> 2974 3372.760 3810.514 308.379 4.788` to start on the first stand. With server area triggers enabled, `.tb enter party map 2974` lands near the exit. Move the leader to the first stand before gathering followers. Defend Elder Bramblesnap through Purify. After Behemoth the bot-led run brings the living party to the cave and verifies every landing. No player crossing is provided. |
| City of Dalaran | 2959 | `city_of_dalaran` | Atrexis (247126), Lyn the Ignored (247032), Unstable Sentinel (246017), Arcanic Enigma (246016), Arcane Anomaly (245999), Mana Devourer (246008), Fel Ancient (246003), Shade of the Archmage (246020) | Offline only. Bring the Sewer Key and put the Tome on a bot. [Enter through the grate](dungeon-run-leader.md#dungeon-run-leader) before starting. |
| Dire Maul (East) | 429 | `dire_maul_east` | Zevrim Thornhoof (11490), Hydrospawn (13280), Lethtendris (14327), Alzzin the Wildshaper (11492) | Proven: full run, level 58, 2026-12-13 |
| Dire Maul (North) | 429 | `dire_maul_north` | Guard Mol'dar (14326), Guard Fengus (14321), Guard Slip'kik (14323), Captain Kromcrush (14325), King Gordok (11501) | Draft (not mapped, not live-checked) |
| Gnomeregan | 90 | `gnomeregan` | Viscous Fallout (7079), Electrocutioner 6000 (6235), Crowd Pummeler 9-60 (6229), Mekgineer Thermaplugg (7800) | Proven: full run, level 34, 2026-12-10 |
| Krol'dok Stronghold | 3039 | `kroldok_stronghold` | Slavecrusher Grox (258966), Twilight Commander Zarmok (258972), Nar'gurk (258964), War Handler Ashka (259281, with Snarlfang 259283 and Terrorhowl 259285 as first adds), Bossman Toof (264773), Overlord Mugg (258968) | Proven: full run, level 45, 2026-12-14 |
| The Hall of Thanes | 3065 | `hall_of_thanes` | Faldrim Anvilmar (261306), Magmatus (261316), Plunder (261311), Durgen Dirgehammer (261319) | Proven: full run, level 16, 2026-12-15 |
| Lower Blackrock Spire | 229 | `lower_blackrock_spire` | Highlord Omokk (9196), Shadow Hunter Vosh'gajin (9236), War Master Voone (9237), Mother Smolderweb (10596), Quartermaster Zigris (9736), Halycon (10220), Overlord Wyrmthalak (9568) | Draft (not mapped, not live-checked) |
| Maraudon (orange side) | 349 | `maraudon_orange` | Noxxion (13282), Razorlash (12258), Celebras the Cursed (12225), Landslide (12203), Tinkerer Gizlock (13601), Princess Theradras (12201) | Proven: full run, level 52, 2026-12-14 (Rotgrip left alone) |
| Maraudon (purple side) | 349 | `maraudon_purple` | Lord Vyletongue (12236), Celebras the Cursed (12225), Landslide (12203), Tinkerer Gizlock (13601), Princess Theradras (12201) | Proven: full run, level 50, 2026-12-15 (Rotgrip left alone) |
| Razorfen Downs | 129 | `razorfen_downs` | Mordresh Fire Eye (7357), Glutton (8567), Amnennar the Coldbringer (7358) | Proven: full run, level 40, 2026-12-09 |
| Razorfen Kraul | 47 | `razorfen_kraul` | Roogug (6168), Aggem Thorncurse (4424), Death Speaker Jargba (4428), Overlord Ramtusk (4420), Agathelos the Raging (4422), Charlga Razorflank (4421) | Proven: full run, level 30, 2026-12-10 |
| Scarlet Monastery (Armory) | 189 | `scarlet_armory` | Herod (3975) | Draft (not mapped, not live-checked) |
| Scarlet Monastery (Graveyard) | 189 | `scarlet_graveyard` | Interrogator Vishas (3983), Bloodmage Thalnos (4543) | Draft (not mapped, not live-checked) |
| Scarlet Monastery (Library) | 189 | `scarlet_library` | Houndmaster Loksey (3974), Arcanist Doan (6487) | Draft (not mapped, not live-checked) |
| Scholomance | 289 | `scholomance` | Instructor Malicia (10505), The Ravenian (10507), Lorekeeper Polkelt (10901), Lady Illucia Barov (10502), Jandice Barov (10503), Rattlegore (11622), Vectus (10432), Ras Frostwhisper (10508), Doctor Theolen Krastinov (11261), Lord Alexei Barov (10504) | Draft (not mapped, not live-checked) |
| The Stockade | 34 | `stormwind_stockade` | Targorr the Dread (1696), Dextren Ward (1663), Kam Deepfury (1666), Hamhock (1717), Bazil Thredd (1716) | Draft (not mapped, not live-checked) |
| Stratholme (live side) | 329 | `stratholme_live` | Archivist Galford (10811), Balnazzar (10813), Cannon Master Willey (10997) | Draft (not mapped, not live-checked) |
| Shadowfang Keep | 33 | `shadowfang_keep` | Rethilgore (3914), Razorclaw the Butcher (3886), Baron Silverlaine (3887), Commander Springvale (4278), Odo the Blindwatcher (4279), Fenrus the Devourer (4274), Wolf Master Nandos (3927), Archmage Arugal (4275) | Live-checked |
| Uldaman | 70 | `uldaman` | Baelog (6906), Revelosh (6910), Ironaya (7228), Obsidian Sentinel (7023), Ancient Stone Keeper (7206), Galgann Firehammer (7291), Grimlok (4854), Archaedas (2748, event hold) | Proven: full run, level 44, 2026-12-10 |
| Sunken Temple | 109 | `sunken_temple` | Jammal'an the Prophet (5710), Weaver (5720), Dreamscythe (5721), Morphaz (5719), Shade of Eranikus (5709); Atal'alarion (8580) is a statue event hold | Proven: full run, level 54, 2026-12-16 (cleared; one member died at the Shade) |
| Dire Maul (West) | 429 | `dire_maul_west` | Tendris Warpwood (11489), Illyanna Ravenoak (11488), Magister Kalendris (11487), Immol'thar (11496), Prince Tortheldrin (11486) | Proven: full run, level 60, 2026-12-15 (cleared; the tank died once at step 230) |
| Stratholme (undead side) | 329 | `stratholme_undead` | Magistrate Barthilas (10435), Nerub'enkan (10437), Maleki the Pallid (10438), Baroness Anastari (10436), Baron Rivendare (10440) | Draft (not live-checked) |
| Scarlet Monastery (Cathedral) | 189 | `scarlet_cathedral` | High Inquisitor Fairbanks (4542) cannot be attacked in this world (his spawn flags hold him) and is waived; Mograine and Whitemane are the plan's event hold; the nave's packs that leg 0's route passes are pulled on the way in, one pack at a time | Draft (not live-checked) |
| Zul'Farrak | 209 | `zulfarrak` | Antu'sul (8127), Theka the Martyr (7272), Hydromancer Velratha (7795), Gahz'rilla (7273), Witch Doctor Zum'rah (7271), Sandfury Executioner (7274), Shadowpriest Sezz'ziz (7275), Chief Ukorz Sandscalp (7267) | Proven: full run, level 48, 2026-12-10 (Gahz'rilla waived) |

A plan also carries its own walk points, pull groups, doors, loot, object use and waits. The [dungeon run leader](dungeon-run-leader.md) explains which steps the run can perform.

## Raid plans

The same tables carry raid routes; a raid group runs one only with `AiPlayerbot.DungeonRunRaid = 1` (see the [run leader](dungeon-run-leader.md#raids)). Every raid plan is a draft and none is live-checked: the route loads and its steps are stored, while the boss fights are the bots' own combat AI.

| Raid | Map | Plan | Bosses in plan order | Run status |
| :--- | :---: | :--- | :--- | :--- |
| Molten Core | 409 | `molten_core` | Lucifron (12118), Magmadar (11982), Gehennas (12259), Garr (12057), Shazzrah (12264), Baron Geddon (12056), Sulfuron Harbinger (12098), Golemagg the Incinerator (11988), Majordomo Executus (12018), Ragnaros (11502) | Draft (not live-checked) |
| Blackwing Lair | 469 | `blackwing_lair` | Razorgore the Untamed (12435), Vaelastrasz the Corrupt (13020, event hold), Broodlord Lashlayer (12017), Firemaw (11983), Ebonroc (14601), Flamegor (11981), Chromaggus (14020), Nefarian (11583, event hold) | Draft (not live-checked) |
| Onyxia's Lair | 249 | `onyxias_lair` | Onyxia (10184) | Draft (not live-checked) |
| Naxxramas | 533 | `naxxramas` | Anub'Rekhan (15956), Grand Widow Faerlina (15953), Maexxna (15952), Noth the Plaguebringer (15954), Heigan the Unclean (15936), Loatheb (16011), Instructor Razuvious (16061), Gothik the Harvester (16060), the Four Horsemen (16064 with 16062, 16063, 16065 first), Patchwerk (16028), Grobbulus (15931), Gluth (15932), Thaddius (15928), Sapphiron (15989), Kel'Thuzad (15990) | Draft (not live-checked) |
| Ruins of Ahn'Qiraj | 509 | `ruins_of_ahnqiraj` | Kurinnaxx (15348), General Rajaxx (15341, event hold), Moam (15340), Buru the Gorger (15370), Ayamiss the Hunter (15369), Ossirian the Unscarred (15339) | Draft (not live-checked) |
| Temple of Ahn'Qiraj | 531 | `temple_of_ahnqiraj` | The Prophet Skeram (15263), Vem (15544 with Lord Kri 15511 and Princess Yauj 15543 first), Battleguard Sartura (15516), Fankriss the Unyielding (15510), Viscidus (15299), Princess Huhuran (15509), Emperor Vek'lor (15276 with Vek'nilash 15275 first), C'Thun (15727); Ouro (15517) is a hold | Draft (not live-checked) |
| Zul'Gurub | 309 | `zul_gurub` | High Priestess Jeklik (14517), High Priest Venoxis (14507), High Priestess Mar'li (14510), High Priest Thekal (14509), High Priestess Arlokk (14515), Bloodlord Mandokir (11382), Jin'do the Hexxer (11380), Hakkar (14834) | Draft (not live-checked) |

## Dungeons with no plan yet

- Upper Blackrock Spire: its rows are a raid plan, not a dungeon plan.

A dungeon with no plan can still be cleared by a human leader with companion bots; only the self-driving run leader needs one.

## Not on ForeverCore yet

These Turtle WoW dungeons are **not on ForeverCore yet**: Crescent Grove, Dragonmaw Retreat, Emerald Sanctum, Frostmane Hollow, Gilneas City, Hateforge Quarry, Karazhan Crypt, Lower Karazhan Halls, Upper Karazhan Halls, Stormwind Vault, Stormwrought Ruins, Timbermaw Hold and Windhorn Canyon.
