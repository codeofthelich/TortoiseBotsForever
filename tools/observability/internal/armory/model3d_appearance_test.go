package armory

import (
	"os"
	"path/filepath"
	"reflect"
	"testing"

	"tortoise-observability/internal/foreveritems"
	"tortoise-observability/internal/model"
)

// itemCatalog builds a temporary ForeverCore item file for the tests.
func itemCatalog(t *testing.T, entries string) *foreveritems.Store {
	t.Helper()
	path := filepath.Join(t.TempDir(), "items.json")
	if err := os.WriteFile(path, []byte(`{"items":[`+entries+`]}`), 0o644); err != nil {
		t.Fatal(err)
	}
	return foreveritems.New(path)
}

func TestEquippedItemsPerCharacter(t *testing.T) {
	items := itemCatalog(t, `
		{"id":100,"inv_type":1,"display_id":500},
		{"id":101,"inv_type":5,"display_id":501},
		{"id":102,"inv_type":2,"display_id":502},
		{"id":103,"inv_type":16,"display_id":503},
		{"id":104,"inv_type":13,"display_id":504},
		{"id":105,"inv_type":13,"display_id":505},
		{"id":106,"inv_type":14,"display_id":506},
		{"id":107,"inv_type":15,"display_id":507},
		{"id":108,"inv_type":4,"display_id":0},
		{"id":109,"inv_type":3,"display_id":509}`)
	rows := []equippedRow{
		{guid: 1, slot: 0, entry: 100},  // head -> viewer slot 1
		{guid: 1, slot: 1, entry: 102},  // neck: no visual slot
		{guid: 1, slot: 4, entry: 101},  // chest -> 5
		{guid: 1, slot: 14, entry: 103}, // back -> 16
		{guid: 1, slot: 15, entry: 104}, // main hand sword -> 21
		{guid: 1, slot: 15, entry: 105}, // the same viewer slot: first wins
		{guid: 1, slot: 16, entry: 106}, // shield keeps 14
		{guid: 2, slot: 17, entry: 107}, // bow -> 15
		{guid: 2, slot: 3, entry: 108},  // display id 0: nothing to draw
		{guid: 2, slot: 3, entry: 999},  // not in the catalog
	}

	got := equippedItemsPerCharacter(rows, items)
	want := map[uint32][]model.View3DItem{
		1: {{Slot: 1, DisplayID: 500}, {Slot: 5, DisplayID: 501}, {Slot: 16, DisplayID: 503}, {Slot: 21, DisplayID: 504}, {Slot: 14, DisplayID: 506}},
		2: {{Slot: 15, DisplayID: 507}},
	}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("equipped items:\n got %+v\nwant %+v", got, want)
	}
}

func TestEquippedItemsPerCharacterKeepsARobeDistinct(t *testing.T) {
	items := itemCatalog(t, `
		{"id":200,"inv_type":5,"display_id":600},
		{"id":201,"inv_type":20,"display_id":601}`)
	got := equippedItemsPerCharacter([]equippedRow{
		{guid: 1, slot: 4, entry: 200},
		{guid: 1, slot: 4, entry: 201},
	}, items)
	want := map[uint32][]model.View3DItem{1: {{Slot: 5, DisplayID: 600}, {Slot: 20, DisplayID: 601}}}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("robe: got %+v, want %+v", got, want)
	}
}
