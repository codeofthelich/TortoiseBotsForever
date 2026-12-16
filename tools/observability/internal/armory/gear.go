package armory

import (
	"tortoise-observability/internal/model"
)

// Equipment slots that carry no gear value: the shirt (EQUIPMENT_SLOT_BODY)
// and the tabard. Every other filled slot 0-18 counts, weapons/offhand/ranged
// included.
const (
	slotShirt  = 3
	slotTabard = 18
)

// GearRollup returns the equipped-gear summary the level bands and the Bots
// tab read. It is a diagnostic snapshot the daemon runs on a slow timer
// (minutes), never per tick.
func (s *Service) GearRollup() (map[uint32]model.BotGear, error) {
	return s.gearRollupForever()
}

// ExistingCharacters returns the guid of every character that still exists,
// so the activity rollup can forget the ones a pool reset deleted, plus the
// race and gender ids the 3D view colours and sizes markers by. The roster
// carries neither, so they are read here in the same slow sweep (minutes,
// never per tick) instead of another query over the character table.
func (s *Service) ExistingCharacters() (map[uint32]struct{}, map[uint32]uint8, map[uint32]uint8, error) {
	rows, err := s.db.Query(`SELECT guid, race, gender FROM characters WHERE deleteDate IS NULL`)
	if err != nil {
		return nil, nil, nil, err
	}
	defer rows.Close()

	existing := make(map[uint32]struct{})
	races := make(map[uint32]uint8)
	genders := make(map[uint32]uint8)
	for rows.Next() {
		var guid uint32
		var race, gender uint8
		if err := rows.Scan(&guid, &race, &gender); err != nil {
			return nil, nil, nil, err
		}
		existing[guid] = struct{}{}
		races[guid] = race
		genders[guid] = gender
	}
	if err := rows.Err(); err != nil {
		return nil, nil, nil, err
	}
	return existing, races, genders, nil
}

// CompletedQuestsRollup returns the lifetime completed quest count for every pool bot.
func (s *Service) CompletedQuestsRollup() (map[uint32]uint64, error) {
	return s.completedQuestsRollupForever()
}

// SpellsLearnedRollup returns the lifetime known spell count for every pool bot.
func (s *Service) SpellsLearnedRollup() (map[uint32]uint64, error) {
	return s.spellsLearnedRollupForever()
}

// OpenQuestsRollup returns the currently active (in progress or ready to hand in) quests for every pool bot.
func (s *Service) OpenQuestsRollup() (map[uint32][]uint32, error) {
	return s.openQuestsRollupForever()
}
