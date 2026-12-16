package armory

import (
	"fmt"
	"strings"

	"tortoise-observability/internal/foreveritems"
	"tortoise-observability/internal/model"
)

// ModelCustomization is one saved appearance option for the 3D viewer.
type ModelCustomization struct {
	OptionID uint32 `json:"optionId"`
	ChoiceID uint32 `json:"choiceId"`
}

// ModelAppearance is what the optional 3D character preview needs: the race's
// viewer model id, the saved customization choices and the equipped items as
// [inventory type, item display id] pairs (the viewer's own item format).
type ModelAppearance struct {
	Race           uint8                `json:"race"`
	Gender         uint8                `json:"gender"`
	Class          uint8                `json:"class"`
	Model          uint32               `json:"model"`
	Approximate    bool                 `json:"approximate"`
	Customizations []ModelCustomization `json:"customizations"`
	Items          [][2]uint32          `json:"items"`
}

// Character equipment slots the preview reads.
const (
	slotMainHand uint8 = 15
	slotOffHand  uint8 = 16
	slotRanged   uint8 = 17
)

// modelEquipSlots maps armour and accessory slots to the viewer's inventory
// types. Neck, fingers and trinkets have no visual slot. The weapon slots read
// the item instead: the viewer derives the hand and the shield forearm from
// the inventory type it receives (see modelItemFor).
var modelEquipSlots = map[uint8]uint32{
	0: 1, 2: 3, 3: 4, 4: 5, 5: 6, 6: 7, 7: 8, 8: 9, 9: 10,
	14: 16, 18: 19,
}

// modelItem is one equipped piece on its way to the viewer.
type modelItem struct {
	slot    uint8
	invType uint32
	display uint32
}

// modelItemFor reads one equipped piece: armour through the slot table, a
// weapon through its own inventory type so the viewer draws it on the right
// attachment. The off-hand slot keeps its hand explicit — the viewer reads
// inventory type 13 as a main-hand weapon, so a one-hander in the left hand
// must arrive as an off-hand weapon — except for a shield, which has its own
// forearm attachment.
func modelItemFor(slot uint8, invType, display uint32) (modelItem, bool) {
	switch slot {
	case slotMainHand:
		invType = 21
	case slotOffHand:
		if invType != 14 {
			invType = 22
		}
	case slotRanged:
		// The bow, gun or thrown weapon's own type: the viewer puts a bow
		// (15) in the left hand and a ranged-right weapon (26) in the right.
	default:
		mapped, ok := modelEquipSlots[slot]
		if !ok {
			return modelItem{}, false
		}
		if invType == 20 { // a robe replaces the chest visual
			mapped = 20
		}
		invType = mapped
	}
	return modelItem{slot: slot, invType: invType, display: display}, true
}

// modelIDForRace maps a race/gender to Wowhead's ChrModelId. Forever's custom
// races 95/96 have no third-party model; they use the race-10 body and the
// preview says it is approximate.
func modelIDForRace(race, gender uint8) (uint32, bool, bool) {
	g := uint32(gender & 1)
	switch {
	case race >= 1 && race <= 9:
		return uint32(race-1)*2 + g + 1, false, true
	case race == 10:
		return 19 + g, false, true
	case race == 11:
		return 21 + g, false, true
	case race == 95 || race == 96:
		return 19 + g, true, true
	}
	return 0, false, false
}

// ModelAppearance returns the appearance payload for guid. It is nil when the
// character does not exist.
func (s *Service) ModelAppearance(guid uint32) (*ModelAppearance, error) {
	var out ModelAppearance
	err := s.db.QueryRow(
		`SELECT race, gender, class FROM characters WHERE guid = ? AND deleteDate IS NULL`, guid,
	).Scan(&out.Race, &out.Gender, &out.Class)
	if err != nil {
		return nil, fmt.Errorf("bot %d not found", guid)
	}
	model, approximate, ok := modelIDForRace(out.Race, out.Gender)
	if !ok {
		return nil, fmt.Errorf("race %d has no model", out.Race)
	}
	out.Model, out.Approximate = model, approximate
	out.Customizations = []ModelCustomization{}
	out.Items = [][2]uint32{}

	// The race-10 fallback body has different option ids, so the custom race's
	// saved choices would all fall back to defaults anyway; send the model's own
	// defaults instead of a half-matching set.
	if !approximate {
		rows, err := s.db.Query(
			`SELECT chrCustomizationOptionID, chrCustomizationChoiceID
			   FROM character_customizations WHERE guid = ? ORDER BY chrCustomizationOptionID`, guid)
		if err != nil {
			return nil, err
		}
		defer rows.Close()
		for rows.Next() {
			var c ModelCustomization
			if err := rows.Scan(&c.OptionID, &c.ChoiceID); err != nil {
				return nil, err
			}
			out.Customizations = append(out.Customizations, c)
		}
		if err := rows.Err(); err != nil {
			return nil, err
		}
	}

	if s.cfg.Items == nil {
		return &out, nil
	}
	rows, err := s.db.Query(fmt.Sprintf(
		`SELECT ci.slot, ii.itemEntry
		   FROM character_inventory ci JOIN item_instance ii ON ii.guid = ci.item
		  WHERE ci.guid = ? AND ci.bag = 0 AND ci.slot >= 0 AND ci.slot < %d
		  ORDER BY ci.slot`, EquipmentSlotEnd), guid)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	seen := map[uint32]bool{}
	var items []modelItem
	for rows.Next() {
		var slot uint8
		var entry uint32
		if err := rows.Scan(&slot, &entry); err != nil {
			return nil, err
		}
		item, ok := s.cfg.Items.Get(entry)
		if !ok || item.DisplayID == 0 {
			continue
		}
		piece, ok := modelItemFor(slot, item.InvType, item.DisplayID)
		if !ok || seen[piece.invType] {
			continue
		}
		seen[piece.invType] = true
		items = append(items, piece)
	}
	if err := rows.Err(); err != nil {
		return nil, err
	}
	out.Items = previewItems(out.Class, items)
	return &out, nil
}

// previewItems turns the equipped pieces into the viewer's [inventory type,
// display id] pairs and applies its one-item-per-hand limit: the viewer draws
// one item per hand and the ranged slot shares the main-hand attachment with a
// main-hand weapon, so the later item (the ranged one) would replace the
// sword. Every class but a hunter therefore keeps only its melee pair; a
// hunter with a ranged weapon keeps only that, the way it fights.
func previewItems(class uint8, items []modelItem) [][2]uint32 {
	const classHunter = 3
	hasRanged := false
	for _, it := range items {
		if it.slot == slotRanged {
			hasRanged = true
			break
		}
	}
	out := make([][2]uint32, 0, len(items))
	for _, it := range items {
		switch {
		case it.slot == slotRanged && class != classHunter:
			continue
		case hasRanged && class == classHunter && it.slot != slotRanged:
			continue
		}
		out = append(out, [2]uint32{it.invType, it.display})
	}
	return out
}

// equippedRow is one equipped item as the character tables hold it.
type equippedRow struct {
	guid  uint32
	slot  uint8
	entry uint32
}

// equippedItemsPerCharacter maps each character's pieces to the viewer's
// inventory types. One piece per viewer slot: the same visual slot twice (a
// shirt under a chest piece both map near the torso) would only fight in the
// exporter, so the lower equipment slot wins, as it does in the preview.
func equippedItemsPerCharacter(rows []equippedRow, items *foreveritems.Store) map[uint32][]model.View3DItem {
	out := make(map[uint32][]model.View3DItem)
	seen := make(map[uint32]map[uint32]bool)
	for _, row := range rows {
		item, ok := items.Get(row.entry)
		if !ok || item.DisplayID == 0 {
			continue
		}
		piece, ok := modelItemFor(row.slot, item.InvType, item.DisplayID)
		if !ok {
			continue
		}
		slots := seen[row.guid]
		if slots == nil {
			slots = make(map[uint32]bool)
			seen[row.guid] = slots
		}
		if slots[piece.invType] {
			continue
		}
		slots[piece.invType] = true
		out[row.guid] = append(out[row.guid], model.View3DItem{Slot: piece.invType, DisplayID: piece.display})
	}
	return out
}

// EquippedItems returns the equipped visual pieces of the given characters,
// keyed by GUID. It is the bulk form of ModelAppearance's item half for the
// live 3D frame: one query for the whole roster instead of one per unit, run
// on a slow timer, never per request. Non-Forever cores and a daemon without
// the item catalog answer an empty map (the viewer still draws the body).
func (s *Service) EquippedItems(guids []uint32) (map[uint32][]model.View3DItem, error) {
	out := make(map[uint32][]model.View3DItem)
	if len(guids) == 0 || s.cfg.Items == nil {
		return out, nil
	}
	// A packet's worth of guids per query keeps the placeholder list and the
	// packet size bounded; the roster is at most a few thousand characters.
	const batch = 400
	for start := 0; start < len(guids); start += batch {
		end := start + batch
		if end > len(guids) {
			end = len(guids)
		}
		args := make([]any, 0, end-start)
		for _, guid := range guids[start:end] {
			args = append(args, guid)
		}
		rows, err := s.db.Query(fmt.Sprintf(
			`SELECT ci.guid, ci.slot, ii.itemEntry
			   FROM character_inventory ci JOIN item_instance ii ON ii.guid = ci.item
			  WHERE ci.bag = 0 AND ci.slot >= 0 AND ci.slot < %d
			    AND ci.guid IN (%s)
			  ORDER BY ci.guid, ci.slot`,
			EquipmentSlotEnd, strings.TrimSuffix(strings.Repeat("?,", len(args)), ",")), args...)
		if err != nil {
			return out, err
		}
		var parsed []equippedRow
		for rows.Next() {
			var row equippedRow
			if err := rows.Scan(&row.guid, &row.slot, &row.entry); err != nil {
				rows.Close()
				return out, err
			}
			parsed = append(parsed, row)
		}
		err = rows.Err()
		rows.Close()
		if err != nil {
			return out, err
		}
		for guid, items := range equippedItemsPerCharacter(parsed, s.cfg.Items) {
			out[guid] = items
		}
	}
	return out, nil
}
