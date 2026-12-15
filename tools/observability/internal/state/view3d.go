package state

import (
	"sort"
	"strconv"
	"time"

	"tortoise-observability/internal/model"
)

// MaxView3DUnits caps one live 3D frame. A scene draws capsules, not a census:
// the cap keeps the nearest units around the focus and says how many it left
// out, so a capital full of bots never turns one poll into a multi-megabyte
// answer.
const MaxView3DUnits = 200

// View3DSlot is one map or instance copy that currently holds units, for the
// 3D view's picker. The roster carries the zone id, not a name; the page names
// a slot from its own area table. Units lets the component's own picker offer
// a bot to follow as well as the whole slot.
type View3DSlot struct {
	MapID    uint32
	Instance uint32
	Count    int
	Units    []View3DUnitRef
}

// View3DUnitRef is one pickable unit of a slot: the identity and the words a
// picker shows, with no position or health (the live frame carries those).
type View3DUnitRef struct {
	GUID   uint32
	Name   string
	Level  uint32
	Class  string
	Player bool
}

// View3DSlots groups the published roster by map and instance copy, lowest
// map first. It reads the same snapshot the dashboard already holds, so a
// picker refresh adds no work on the game server.
func (s *Store) View3DSlots() []View3DSlot {
	s.mu.RLock()
	defer s.mu.RUnlock()

	byKey := make(map[[2]uint32]*View3DSlot)
	for _, entry := range s.bots {
		snap := entry.snap
		key := [2]uint32{snap.MapID, positionInstance(snap.Instance)}
		slot := byKey[key]
		if slot == nil {
			slot = &View3DSlot{MapID: key[0], Instance: key[1]}
			byKey[key] = slot
		}
		slot.Count++
		name := snap.Name
		if snap.Surname != "" {
			name += " " + snap.Surname
		}
		slot.Units = append(slot.Units, View3DUnitRef{GUID: snap.GUID, Name: name, Level: snap.Level, Class: snap.Class, Player: snap.Player})
	}
	slots := make([]View3DSlot, 0, len(byKey))
	for _, slot := range byKey {
		sort.Slice(slot.Units, func(i, j int) bool {
			if slot.Units[i].Name != slot.Units[j].Name {
				return slot.Units[i].Name < slot.Units[j].Name
			}
			return slot.Units[i].GUID < slot.Units[j].GUID
		})
		slots = append(slots, *slot)
	}
	sort.Slice(slots, func(i, j int) bool {
		if slots[i].MapID != slots[j].MapID {
			return slots[i].MapID < slots[j].MapID
		}
		return slots[i].Instance < slots[j].Instance
	})
	return slots
}

// View3DFrame projects the last published roster onto one map and instance
// copy for GET /api/view3d/live. The focus unit is the one the camera follows:
// the requested guid when it stands there, else the lowest guid, so the set
// stays put between polls. The frame keeps the nearest limit units to the
// focus and reports how many were left out.
func (s *Store) View3DFrame(mapID, instance, focus uint32, limit int) model.View3DFrame {
	if limit <= 0 || limit > MaxView3DUnits {
		limit = MaxView3DUnits
	}

	s.mu.RLock()
	defer s.mu.RUnlock()

	now := s.now()
	inst := instance
	out := model.View3DFrame{
		Mode:     "live",
		MapID:    mapID,
		Instance: &inst,
		Seq:      s.lastSeq,
		Units:    []model.View3DUnit{},
	}
	if !s.lastSnapshotAt.IsZero() {
		out.At = s.lastSnapshotAt.UTC().Format(time.RFC3339)
		out.AgeMs = now.Sub(s.lastSnapshotAt).Milliseconds()
		if out.AgeMs < 0 {
			out.AgeMs = 0
		}
	}
	if s.lastSnapshotAt.IsZero() || s.lastSeq == 0 {
		out.State = "waiting"
		out.Reason = "the roster has not arrived yet"
		return out
	}
	if age := now.Sub(s.lastSnapshotAt); age > s.cfg.BotTTL {
		out.State = "no-serve"
		out.Reason = "the roster is stale (" + strconv.Itoa(int(age.Seconds())) + "s)"
		return out
	}

	matched := make([]model.BotSnapshot, 0, len(s.bots))
	for _, entry := range s.bots {
		snap := entry.snap
		if snap.MapID != mapID || positionInstance(snap.Instance) != instance {
			continue
		}
		matched = append(matched, snap)
	}
	out.Total = len(matched)
	if len(matched) == 0 {
		out.State = "live"
		out.Note = "No units on this map or instance copy right now."
		return out
	}

	focusIdx := -1
	for i := range matched {
		if matched[i].GUID == focus {
			focusIdx = i
			break
		}
	}
	if focusIdx < 0 {
		focusIdx = 0
		for i := 1; i < len(matched); i++ {
			if matched[i].GUID < matched[focusIdx].GUID {
				focusIdx = i
			}
		}
	}
	fx, fy := matched[focusIdx].X, matched[focusIdx].Y
	focusGUID := matched[focusIdx].GUID
	out.Focus = strconv.FormatUint(uint64(focusGUID), 10)
	sort.SliceStable(matched, func(i, j int) bool {
		di := squaredDistance(matched[i].X, matched[i].Y, fx, fy)
		dj := squaredDistance(matched[j].X, matched[j].Y, fx, fy)
		if di != dj {
			return di < dj
		}
		return matched[i].GUID < matched[j].GUID
	})
	if len(matched) > limit {
		matched = matched[:limit]
		out.Note = "Showing the nearest " + strconv.Itoa(limit) + " of " + strconv.Itoa(out.Total) + " units."
	}

	out.State = "live"
	out.Shown = len(matched)
	for _, snap := range matched {
		race := s.races[snap.GUID]
		gender := s.genders[snap.GUID]
		faction := factionFromRace(race)
		kind := "neutral"
		switch {
		case snap.GUID == focusGUID:
			kind = "agent"
		case faction == "alliance":
			kind = "party"
		case faction == "horde":
			kind = "hostile"
		}
		out.Units = append(out.Units, view3DUnit(snap, kind, faction, race, gender, s.appearanceForLocked(snap.GUID, race, gender)))
	}
	// A bot's target is the unit's name on the wire; the renderer matches
	// units by guid, so translate the ones that are in this frame.
	byName := make(map[string]string, len(out.Units))
	for _, u := range out.Units {
		byName[u.Name] = u.ID
	}
	for i := range out.Units {
		if id, ok := byName[out.Units[i].Target]; ok {
			out.Units[i].Target = id
		}
	}
	return out
}

func view3DUnit(snap model.BotSnapshot, kind, faction string, race, gender uint8, appearance *model.View3DAppearance) model.View3DUnit {
	name := snap.Name
	if snap.Surname != "" {
		name += " " + snap.Surname
	}
	action := snap.LastAction
	if action == "" {
		action = snap.State
	}
	if appearance != nil {
		race, gender = appearance.Race, appearance.Gender
	}
	raceValue, genderValue := race, gender
	role := view3DRoleWord(snap.Role)
	if snap.Player {
		role = ""
	}
	return model.View3DUnit{
		ID:         strconv.FormatUint(uint64(snap.GUID), 10),
		Name:       name,
		Kind:       kind,
		Faction:    faction,
		Class:      snap.Class,
		Level:      snap.Level,
		Player:     snap.Player,
		Race:       &raceValue,
		Gender:     &genderValue,
		Appearance: appearance,
		Action:     action,
		X:          snap.X,
		Y:          snap.Y,
		Z:          snap.Z,
		Facing:     snap.O,
		HP:         snap.HP,
		MaxHP:      snap.MaxHP,
		Power:      snap.Power,
		MaxPower:   snap.MaxPower,
		PowerType:  snap.PowerType,
		Target:     snap.Target,
		Dead:       snap.State == "dead",
		Role:       role,
	}
}

// appearanceForLocked builds the viewer's character spec: the module's
// reported look when it has one (race, gender, class, saved choices), else the
// race/gender from the character sweep, plus the equipped display items from
// the armory sweep. A GUID the sweep has not seen has no race to build a body
// from, so it gets no appearance and the viewer draws its plain marker.
func (s *Store) appearanceForLocked(guid uint32, race, gender uint8) *model.View3DAppearance {
	reported, seen := s.appearances[guid]
	if seen {
		race, gender = reported.Race, reported.Gender
	}
	items := s.appearanceItems[guid]
	if race == 0 {
		return nil
	}
	app := &model.View3DAppearance{
		Race:           race,
		Gender:         gender,
		Customizations: []model.AppearanceCustomization{},
		Items:          []model.View3DItem{},
	}
	if seen {
		app.Class = reported.Class
		if reported.Customizations != nil {
			app.Customizations = reported.Customizations
		}
	}
	if items != nil {
		app.Items = items
	}
	return app
}

func squaredDistance(x, y, fx, fy float64) float64 {
	dx, dy := x-fx, y-fy
	return dx*dx + dy*dy
}

// factionFromRace maps the character race ids of both client generations to
// the two factions. A race the table does not name reads neutral rather than
// guessing from the class.
func factionFromRace(race uint8) string {
	switch race {
	case 1, 3, 4, 7, 11: // human, dwarf, night elf, gnome, draenei
		return "alliance"
	case 2, 5, 6, 8, 10: // orc, undead, tauren, troll, blood elf
		return "horde"
	}
	return ""
}

// view3DRoleWord maps the roster's role onto the component's tank, heal or dps; an unknown word stays unknown.
func view3DRoleWord(role string) string {
	switch role {
	case "tank":
		return "tank"
	case "healer", "heal":
		return "heal"
	case "dps":
		return "dps"
	}
	return ""
}
